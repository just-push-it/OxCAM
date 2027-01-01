// SPDX-FileCopyrightText: OxCAM contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#include "ProfileDepth.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <limits>
#include <queue>
#include <span>
#include <utility>
#include <vector>

namespace ocam::sim {
namespace {

constexpr double kAccuracy = 1e-4; ///< Of the distance found [mm].

struct Edge {
    Vec2 a, b;
};

std::vector<Edge> edgesOf(const geom2d::Regions& regions, double chordTolerance) {
    std::vector<Edge> edges;
    auto add = [&](const geom2d::Polyline& loop) {
        const std::vector<Vec2> pts = loop.discretize(chordTolerance);
        for (std::size_t k = 0; k < pts.size(); ++k) {
            edges.push_back({pts[k], pts[(k + 1) % pts.size()]});
        }
    };
    for (const geom2d::Region& r : regions) {
        add(r.outer);
        for (const geom2d::Polyline& hole : r.holes) {
            add(hole);
        }
    }
    return edges;
}

double squaredDistance(const Vec2& p, const Edge& e) {
    const Vec2 ab = e.b - e.a;
    const double len2 = ab.squaredNorm();
    const double t = len2 > 0.0 ? std::clamp((p - e.a).dot(ab) / len2, 0.0, 1.0) : 0.0;
    return (p - (e.a + t * ab)).squaredNorm();
}

double squaredDistance(const Vec2& p, const geom2d::Aabb2& box) {
    return (p - p.cwiseMax(box.min).cwiseMin(box.max)).squaredNorm();
}

/// The part's surface, its edges in a tree of boxes. They follow one another along the outline, so
/// halving their list keeps near ones together.
class Surface {
public:
    explicit Surface(std::vector<Edge> edges) : edges_(std::move(edges)) {
        boxes_.resize(edges_.empty() ? 0 : 4 * edges_.size());
        if (!edges_.empty()) {
            build(0, 0, edges_.size());
        }
    }

    bool isEmpty() const noexcept { return edges_.empty(); }

    struct Near {
        double squared = std::numeric_limits<double>::infinity();
        std::size_t edge = 0;
    };

    /// The edge whose farthest of `points` is nearest, and that squared distance. For one point:
    /// its distance from the surface. For the corners of a convex cell: no place in the cell is
    /// farther from the surface, as the distance to an edge is largest at a corner.
    Near nearest(std::span<const Vec2> points) const {
        Near best;
        search(0, 0, edges_.size(), points, best);
        return best;
    }

    double distance(const Vec2& p) const { return std::sqrt(nearest({&p, 1}).squared); }

    const Edge& edge(std::size_t k) const { return edges_[k]; }

private:
    static constexpr std::size_t kLeaf = 4;

    void build(std::size_t node, std::size_t lo, std::size_t hi) {
        for (std::size_t k = lo; k < hi; ++k) {
            boxes_[node].extend(edges_[k].a);
            boxes_[node].extend(edges_[k].b);
        }
        if (hi - lo > kLeaf) {
            const std::size_t mid = (lo + hi) / 2;
            build(2 * node + 1, lo, mid);
            build(2 * node + 2, mid, hi);
        }
    }

    template <class Shape>
    static double farthest(std::span<const Vec2> points, const Shape& shape) {
        double d = 0.0;
        for (const Vec2& p : points) {
            d = std::max(d, squaredDistance(p, shape));
        }
        return d;
    }

    void search(std::size_t node, std::size_t lo, std::size_t hi, std::span<const Vec2> points,
                Near& best) const {
        if (hi - lo <= kLeaf) {
            for (std::size_t k = lo; k < hi; ++k) {
                const double d = farthest(points, edges_[k]);
                if (d < best.squared) {
                    best = {d, k};
                }
            }
            return;
        }
        const std::size_t mid = (lo + hi) / 2;
        const double left = farthest(points, boxes_[2 * node + 1]);
        const double right = farthest(points, boxes_[2 * node + 2]);
        for (const bool takeLeft : {left <= right, left > right}) {
            if ((takeLeft ? left : right) < best.squared) {
                takeLeft ? search(2 * node + 1, lo, mid, points, best)
                         : search(2 * node + 2, mid, hi, points, best);
            }
        }
    }

    std::vector<Edge> edges_;
    std::vector<geom2d::Aabb2> boxes_;
};

/// A convex piece of the area, its corners in order round it.
using Cell = std::array<Vec2, 4>;

/// The area cut at every corner's z into trapezoids.
std::vector<Cell> trapezoids(const geom2d::Regions& area, double chordTolerance) {
    std::vector<Edge> edges = edgesOf(area, chordTolerance);
    std::vector<double> cuts;
    for (const Edge& e : edges) {
        cuts.push_back(e.a.x());
    }
    std::sort(cuts.begin(), cuts.end());
    cuts.erase(std::unique(cuts.begin(), cuts.end()), cuts.end());

    // Left to right; an edge square to the axis bounds no trapezoid above or below.
    for (Edge& e : edges) {
        if (e.b.x() < e.a.x()) {
            std::swap(e.a, e.b);
        }
    }
    std::erase_if(edges, [](const Edge& e) { return e.a.x() == e.b.x(); });
    std::sort(edges.begin(), edges.end(),
              [](const Edge& e, const Edge& f) { return e.a.x() < f.a.x(); });

    auto at = [](const Edge& e, double x) {
        const double t = (x - e.a.x()) / (e.b.x() - e.a.x());
        return Vec2(x, std::lerp(e.a.y(), e.b.y(), t));
    };
    std::vector<Cell> cells;
    std::vector<Edge> here;
    std::size_t next = 0;
    for (std::size_t k = 0; k + 1 < cuts.size(); ++k) {
        const double x0 = cuts[k], x1 = cuts[k + 1];
        std::erase_if(here, [&](const Edge& e) { return e.b.x() <= x0; });
        while (next < edges.size() && edges[next].a.x() <= x0) {
            here.push_back(edges[next++]);
        }
        const double middle = 0.5 * (x0 + x1);
        std::sort(here.begin(), here.end(), [&](const Edge& e, const Edge& f) {
            return at(e, middle).y() < at(f, middle).y();
        });
        for (std::size_t i = 0; i + 1 < here.size(); i += 2) {
            cells.push_back(
                {at(here[i], x0), at(here[i], x1), at(here[i + 1], x1), at(here[i + 1], x0)});
        }
    }
    return cells;
}

/// A cell still to be looked into: nothing in it is farther than `bound`.
struct Open {
    double bound = 0.0;
    Cell cell;
    std::size_t edge = 0; ///< The part's edge the bound comes from.
    int depth = 0;

    bool operator<(const Open& other) const noexcept { return bound < other.bound; }
};

/// The cell in two halves, across the way the distance to the bound's edge changes most: between
/// two walls that is towards them, however long the cell. Every third time across its longer
/// side, so every cell gets small in the end.
std::pair<Cell, Cell> halves(const Open& open, const Edge& edge) {
    const auto& [a, b, c, d] = open.cell;
    double along = std::max((b - a).norm(), (c - d).norm());
    double across = std::max((d - a).norm(), (c - b).norm());
    if (open.depth % 3 != 2) {
        std::array<double, 4> far{};
        for (std::size_t k = 0; k < far.size(); ++k) {
            far[k] = std::sqrt(squaredDistance(open.cell[k], edge));
        }
        const double alongChange = std::max(std::abs(far[1] - far[0]), std::abs(far[2] - far[3]));
        const double acrossChange = std::max(std::abs(far[3] - far[0]), std::abs(far[2] - far[1]));
        if (std::abs(alongChange - acrossChange) > 1e-9) {
            along = alongChange;
            across = acrossChange;
        }
    }
    if (along >= across) {
        const Vec2 ab = 0.5 * (a + b), cd = 0.5 * (c + d);
        return {Cell{a, ab, cd, d}, Cell{ab, b, c, cd}};
    }
    const Vec2 ad = 0.5 * (a + d), bc = 0.5 * (b + c);
    return {Cell{a, b, bc, ad}, Cell{ad, bc, c, d}};
}

} // namespace

double farthestFromPart(const geom2d::Regions& area, const geom2d::Regions& part,
                        double chordTolerance) {
    std::vector<Edge> outline = edgesOf(part, chordTolerance);
    std::erase_if(outline,
                  [&](const Edge& e) { return std::max(e.a.y(), e.b.y()) <= chordTolerance; });
    const Surface surface(std::move(outline));
    if (surface.isEmpty()) {
        return 0.0;
    }
    const std::vector<Cell> cells = trapezoids(area, chordTolerance);
    double farthest = 0.0;
    auto measure = [&](const Cell& cell) {
        for (const Vec2& p : cell) {
            farthest = std::max(farthest, surface.distance(p));
        }
    };
    for (const Cell& cell : cells) {
        measure(cell);
    }
    // The cell that could hold the farthest place first: once it can't add to what is found, none
    // of the others can.
    std::priority_queue<Open> open;
    auto consider = [&](const Cell& cell, int depth) {
        const Surface::Near near = surface.nearest(cell);
        const double bound = std::sqrt(near.squared);
        if (bound > farthest + kAccuracy) {
            open.push({bound, cell, near.edge, depth});
        }
    };
    for (const Cell& cell : cells) {
        consider(cell, 0);
    }
    while (!open.empty() && open.top().bound > farthest + kAccuracy) {
        const Open top = open.top();
        open.pop();
        const auto [one, two] = halves(top, surface.edge(top.edge));
        measure(one);
        measure(two);
        consider(one, top.depth + 1);
        consider(two, top.depth + 1);
    }
    return farthest;
}

} // namespace ocam::sim
