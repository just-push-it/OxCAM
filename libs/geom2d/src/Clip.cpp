// SPDX-FileCopyrightText: OxCAM contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#include "ocam/geom2d/Clip.hpp"

#include <clipper2/clipper.h>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <limits>
#include <utility>
#include <vector>

namespace ocam::geom2d {
namespace {

namespace c2 = Clipper2Lib;

// Fixed-point precision used by Clipper2: 1e-6 mm resolution.
constexpr int kDecimals = 6;
constexpr double kRounding = 1e-6;

c2::PathD toPath(const Polyline& loop, double chordTolerance) {
    c2::PathD path;
    for (const Vec2& p : loop.discretize(chordTolerance)) {
        path.emplace_back(p.x(), p.y());
    }
    return path;
}

c2::PathsD toPaths(const Regions& regions, double chordTolerance) {
    c2::PathsD paths;
    for (const auto& r : regions) {
        paths.push_back(toPath(r.outer, chordTolerance));
        for (const auto& h : r.holes) {
            paths.push_back(toPath(h, chordTolerance));
        }
    }
    return paths;
}

Polyline fromPath(const c2::PathD& path) {
    std::vector<Vec2> pts;
    pts.reserve(path.size());
    for (const auto& p : path) {
        pts.emplace_back(p.x, p.y);
    }
    return Polyline::fromPoints(pts, true);
}

// Walks a PolyTree: each outer polygon becomes a region, its direct children are holes, and
// grandchildren (islands) start new regions.
void collect(const c2::PolyPathD& node, Regions& out) {
    for (std::size_t i = 0; i < node.Count(); ++i) {
        const c2::PolyPathD& outer = *node.Child(i);
        Region region{fromPath(outer.Polygon()), {}};
        if (!region.outer.isCounterClockwise()) {
            region.outer.reverse();
        }
        for (std::size_t j = 0; j < outer.Count(); ++j) {
            const c2::PolyPathD& hole = *outer.Child(j);
            Polyline h = fromPath(hole.Polygon());
            if (h.isCounterClockwise()) {
                h.reverse();
            }
            region.holes.push_back(std::move(h));
            collect(hole, out);
        }
        out.push_back(std::move(region));
    }
}

// Loops of this area or less [mm²] are slivers: their orientation tells nothing.
constexpr double kSliverArea = 1e-6;

// Whether each loop of the tree lies at a depth its orientation agrees with: outer polygons
// (anticlockwise: Clipper2's solutions have positive outers) at even depths, holes at odd ones.
bool nestingAgrees(const c2::PolyPathD& node, int depth) {
    for (std::size_t i = 0; i < node.Count(); ++i) {
        const c2::PolyPathD& child = *node.Child(i);
        const double area = c2::Area(child.Polygon());
        if (std::abs(area) > kSliverArea && (area > 0.0) != (depth % 2 == 0)) {
            return false;
        }
        if (!nestingAgrees(child, depth + 1)) {
            return false;
        }
    }
    return true;
}

void gather(const c2::PolyPathD& node, std::vector<const c2::PathD*>& out) {
    for (std::size_t i = 0; i < node.Count(); ++i) {
        out.push_back(&node.Child(i)->Polygon());
        gather(*node.Child(i), out);
    }
}

// Whether `inner` (a loop that does not cross `outer`) lies inside `outer`: at its first
// vertex not on `outer`.
bool insideLoop(const c2::PathD& inner, const c2::PathD& outer) {
    for (const c2::PointD& p : inner) {
        const c2::PointInPolygonResult at = c2::PointInPolygon(p, outer);
        if (at != c2::PointInPolygonResult::IsOn) {
            return at == c2::PointInPolygonResult::IsInside;
        }
    }
    return true;
}

// The regions of the tree's loops nested by their orientation, not by the tree: each hole in
// the smallest outer polygon around it. Clipper2's tree has been seen to put a ring under the
// wrong parent (the offset of a ring of tool centres round a post inside a pocket, #370): its
// outer loop came out as a hole of the pocket's region and its hole as a region, so the keep-out
// around the post became an area the tool may go.
Regions nestByOrientation(const c2::PolyTreeD& tree) {
    std::vector<const c2::PathD*> loops;
    gather(tree, loops);
    struct Outer {
        const c2::PathD* path;
        double area;
        c2::RectD bounds;
    };
    std::vector<Outer> outers;
    std::vector<const c2::PathD*> holes;
    for (const c2::PathD* loop : loops) {
        const double area = c2::Area(*loop);
        if (area > kSliverArea) {
            outers.push_back({loop, area, c2::GetBounds(*loop)});
        } else if (area < -kSliverArea) {
            holes.push_back(loop);
        }
    }
    Regions out;
    for (const Outer& outer : outers) {
        Region region{fromPath(*outer.path), {}};
        if (!region.outer.isCounterClockwise()) {
            region.outer.reverse();
        }
        out.push_back(std::move(region));
    }
    std::vector<std::size_t> bySize(outers.size());
    for (std::size_t k = 0; k < bySize.size(); ++k) {
        bySize[k] = k;
    }
    std::sort(bySize.begin(), bySize.end(),
              [&](std::size_t a, std::size_t b) { return outers[a].area < outers[b].area; });
    for (const c2::PathD* hole : holes) {
        const double area = -c2::Area(*hole);
        const c2::RectD hb = c2::GetBounds(*hole);
        for (const std::size_t k : bySize) {
            const Outer& outer = outers[k];
            if (outer.area < area || hb.left < outer.bounds.left || hb.right > outer.bounds.right ||
                hb.top < outer.bounds.top || hb.bottom > outer.bounds.bottom ||
                !insideLoop(*hole, *outer.path)) {
                continue;
            }
            Polyline h = fromPath(*hole);
            if (h.isCounterClockwise()) {
                h.reverse();
            }
            out[k].holes.push_back(std::move(h));
            break;
        }
    }
    return out;
}

Regions toRegions(const c2::PolyTreeD& tree) {
    if (!nestingAgrees(tree, 0)) {
        return nestByOrientation(tree);
    }
    Regions out;
    collect(tree, out);
    return out;
}

c2::JoinType toJoin(JoinStyle j) {
    switch (j) {
    case JoinStyle::Miter:
        return c2::JoinType::Miter;
    case JoinStyle::Square:
        return c2::JoinType::Square;
    case JoinStyle::Round:
        break;
    }
    return c2::JoinType::Round;
}

// A path's area on Clipper2's grid: its sign is the way Clipper2 takes the path to run.
double gridArea(const c2::PathD& path) {
    int error = 0;
    const auto onGrid = c2::ScalePath<std::int64_t, double>(path, 1.0 / kRounding, error);
    return c2::Area(onGrid) * kRounding * kRounding;
}

// Whether the loop is nowhere thicker than the tolerance: made that much thinner, nothing is left
// of it. (Where it crosses itself, only the parts that run the way it does as a whole count.)
bool isHairline(const c2::PathD& path, double chordTolerance) {
    const double inset = 0.5 * chordTolerance + kRounding;
    return c2::InflatePaths({path}, -inset, c2::JoinType::Miter, c2::EndType::Polygon, 2.0,
                            kDecimals)
        .empty();
}

// The regions' loops, each in the direction of what it is: outer loops anticlockwise, holes
// clockwise. Hairlines stay as they are: which way they run is down to rounding and to arcs cut
// into chords, and there is next to nothing in them. Where all the loops run the wrong way none is
// turned, as Clipper2 can offset those too, and the second value is true.
std::pair<c2::PathsD, bool> directedPaths(const Regions& regions, double chordTolerance) {
    c2::PathsD paths;
    std::vector<double> areas; // negative where the loop runs the wrong way
    const auto add = [&](const Polyline& loop, bool hole) {
        paths.push_back(toPath(loop, chordTolerance));
        areas.push_back(gridArea(paths.back()) * (hole ? -1.0 : 1.0));
    };
    for (const Region& region : regions) {
        add(region.outer, false);
        for (const Polyline& hole : region.holes) {
            add(hole, true);
        }
    }
    const bool allWrong = std::ranges::any_of(areas, [](double a) { return a < 0.0; }) &&
                          std::ranges::none_of(areas, [](double a) { return a > 0.0; });
    for (std::size_t k = 0; k < paths.size() && !allWrong; ++k) {
        if (areas[k] < 0.0 && !isHairline(paths[k], chordTolerance)) {
            std::reverse(paths[k].begin(), paths[k].end());
        }
    }
    return {std::move(paths), allWrong};
}

Regions boolean(c2::ClipType type, const Regions& a, const Regions& b, const ClipOptions& o) {
    c2::PolyTreeD tree;
    c2::BooleanOp(type, c2::FillRule::NonZero, toPaths(a, o.chordTolerance),
                  toPaths(b, o.chordTolerance), tree, kDecimals);
    return toRegions(tree);
}

} // namespace

Regions offset(const Regions& regions, double delta, const ClipOptions& options) {
    auto [paths, allWrong] = directedPaths(regions, options.chordTolerance);
    const c2::RectD box = c2::GetBounds(paths);
    if (!box.IsValid()) {
        return {}; // not a single point
    }
    // Clipper2 takes the direction of the topmost loop for that of the whole set. Where that is a
    // hairline that rounding has reversed, every shape comes out inside out: what should shrink a
    // little vanishes. So a square of our own goes on top, out of reach of the rest, and what
    // becomes of it is left out. It runs the way the loops do.
    const double top = box.bottom; // (Clipper2's y runs down.)
    const double reach = std::max(options.miterLimit, 2.0) * std::abs(delta) + 1.0;
    const double y = top + 2.0 * reach;
    c2::PathD square{{0.0, y}, {1.0, y}, {1.0, y + 1.0}, {0.0, y + 1.0}};
    if (allWrong) {
        std::reverse(square.begin(), square.end());
    }
    paths.push_back(std::move(square));
    c2::PathsD inflated = c2::InflatePaths(paths, delta, toJoin(options.join), c2::EndType::Polygon,
                                           options.miterLimit, kDecimals, options.chordTolerance);
    std::erase_if(inflated, [&](const c2::PathD& path) { return path.front().y > top + reach; });
    // Rebuild nesting (and merge anything that grew together).
    c2::PolyTreeD tree;
    c2::BooleanOp(c2::ClipType::Union, c2::FillRule::NonZero, inflated, {}, tree, kDecimals);
    return toRegions(tree);
}

std::vector<Vec2> thinLoop(const std::vector<Vec2>& loop, double eps) {
    if (loop.size() < 4) {
        return loop;
    }
    std::vector<Vec2> pts = loop;
    pts.push_back(loop.front());
    std::vector<char> keep(pts.size(), 0);
    keep.front() = keep.back() = 1;
    // The point farthest from the first splits the loop in two runs: a run whose ends are the
    // same point has no line to measure from.
    std::size_t far = 1;
    for (std::size_t i = 1; i + 1 < pts.size(); ++i) {
        if ((pts[i] - pts[0]).squaredNorm() > (pts[far] - pts[0]).squaredNorm()) {
            far = i;
        }
    }
    keep[far] = 1;
    std::vector<std::pair<std::size_t, std::size_t>> runs{{0, far}, {far, pts.size() - 1}};
    while (!runs.empty()) {
        const auto [a, c] = runs.back();
        runs.pop_back();
        if (c <= a + 1) {
            continue;
        }
        // Distance to the segment, not the line through it: a spur's tip beyond the segment's
        // end can lie near the line and far from the loop that is left.
        const Vec2 d = pts[c] - pts[a];
        const double len2 = d.squaredNorm();
        double worst = 0.0;
        std::size_t at = a;
        for (std::size_t i = a + 1; i < c; ++i) {
            const Vec2 v = pts[i] - pts[a];
            const double t = len2 > 1e-24 ? std::clamp(v.dot(d) / len2, 0.0, 1.0) : 0.0;
            const double dist = (v - t * d).norm();
            if (dist > worst) {
                worst = dist;
                at = i;
            }
        }
        if (worst > eps) {
            keep[at] = 1;
            runs.emplace_back(a, at);
            runs.emplace_back(at, c);
        }
    }
    std::vector<Vec2> out;
    for (std::size_t i = 0; i + 1 < pts.size(); ++i) {
        if (keep[i]) {
            out.push_back(pts[i]);
        }
    }
    return out;
}

// Not Clipper2's SimplifyPaths: it drops a vertex near the line through its neighbours as they
// are at that moment, so a run of drops along a gentle curve can cut the corner by several
// epsilons, and a pocket's loops, each thinned from the one before, drifted (#491).
Regions simplify(const Regions& regions, double epsilon, const ClipOptions& options) {
    c2::PathsD simple;
    for (const c2::PathD& path : toPaths(regions, options.chordTolerance)) {
        std::vector<Vec2> loop;
        loop.reserve(path.size());
        for (const c2::PointD& p : path) {
            loop.emplace_back(p.x, p.y);
        }
        // thinLoop keeps the first point: start at one it would keep anyway, the farthest from
        // the middle of the loop's box.
        if (!loop.empty()) {
            Vec2 lo = loop.front();
            Vec2 hi = loop.front();
            for (const Vec2& p : loop) {
                lo = lo.cwiseMin(p);
                hi = hi.cwiseMax(p);
            }
            const Vec2 mid = 0.5 * (lo + hi);
            const auto far =
                std::max_element(loop.begin(), loop.end(), [&](const Vec2& a, const Vec2& b) {
                    return (a - mid).squaredNorm() < (b - mid).squaredNorm();
                });
            std::rotate(loop.begin(), far, loop.end());
        }
        c2::PathD thin;
        for (const Vec2& p : thinLoop(loop, epsilon)) {
            thin.emplace_back(p.x(), p.y());
        }
        simple.push_back(std::move(thin));
    }
    c2::PolyTreeD tree;
    c2::BooleanOp(c2::ClipType::Union, c2::FillRule::NonZero, simple, {}, tree, kDecimals);
    return toRegions(tree);
}

Regions sweep(const std::vector<std::vector<Vec2>>& paths, double radius,
              const ClipOptions& options) {
    c2::PathsD open;
    for (const auto& path : paths) {
        c2::PathD p;
        for (const Vec2& v : path) {
            p.emplace_back(v.x(), v.y());
        }
        if (p.size() == 1) {
            p.push_back(p.front()); // a single point sweeps a disk
        }
        if (!p.empty()) {
            open.push_back(std::move(p));
        }
    }
    const c2::PathsD inflated =
        c2::InflatePaths(open, radius, c2::JoinType::Round, c2::EndType::Round, options.miterLimit,
                         kDecimals, options.chordTolerance);
    c2::PolyTreeD tree;
    c2::BooleanOp(c2::ClipType::Union, c2::FillRule::NonZero, inflated, {}, tree, kDecimals);
    return toRegions(tree);
}

std::vector<std::vector<Vec2>> clipPaths(const std::vector<std::vector<Vec2>>& paths,
                                         const Regions& regions, bool inside,
                                         const ClipOptions& options) {
    c2::PathsD subjects;
    for (const auto& path : paths) {
        c2::PathD p;
        for (const Vec2& v : path) {
            p.emplace_back(v.x(), v.y());
        }
        if (p.size() >= 2) {
            subjects.push_back(std::move(p));
        }
    }
    if (subjects.empty()) {
        return {};
    }
    c2::ClipperD clipper(kDecimals);
    clipper.AddOpenSubject(subjects);
    clipper.AddClip(toPaths(regions, options.chordTolerance));
    c2::PathsD closed;
    c2::PathsD open;
    clipper.Execute(inside ? c2::ClipType::Intersection : c2::ClipType::Difference,
                    c2::FillRule::NonZero, closed, open);
    // Clipper does not promise the direction of open results: compare each piece with the
    // nearest segment of the inputs and turn it around when it runs the other way.
    std::vector<std::vector<Vec2>> out;
    for (const c2::PathD& piece : open) {
        std::vector<Vec2> pts;
        for (const auto& q : piece) {
            pts.emplace_back(q.x, q.y);
        }
        if (pts.size() < 2) {
            continue;
        }
        std::size_t k = 0;
        while (k + 2 < pts.size() && (pts[k + 1] - pts[k]).squaredNorm() < 1e-12) {
            ++k;
        }
        const Vec2 mid = 0.5 * (pts[k] + pts[k + 1]);
        const Vec2 dir = pts[k + 1] - pts[k];
        double best = std::numeric_limits<double>::infinity();
        double sense = 1.0;
        for (const auto& path : paths) {
            for (std::size_t i = 0; i + 1 < path.size(); ++i) {
                const Vec2 a = path[i];
                const Vec2 ab = path[i + 1] - a;
                const double len2 = ab.squaredNorm();
                if (len2 < 1e-18) {
                    continue;
                }
                const double t = std::clamp((mid - a).dot(ab) / len2, 0.0, 1.0);
                const double d = (a + t * ab - mid).squaredNorm();
                if (d < best) {
                    best = d;
                    sense = dir.dot(ab);
                }
            }
        }
        if (sense < 0.0) {
            std::reverse(pts.begin(), pts.end());
        }
        out.push_back(std::move(pts));
    }
    return out;
}

Regions unite(const Regions& a, const Regions& b, const ClipOptions& options) {
    return boolean(c2::ClipType::Union, a, b, options);
}

Regions intersect(const Regions& a, const Regions& b, const ClipOptions& options) {
    return boolean(c2::ClipType::Intersection, a, b, options);
}

Regions subtract(const Regions& a, const Regions& b, const ClipOptions& options) {
    return boolean(c2::ClipType::Difference, a, b, options);
}

} // namespace ocam::geom2d
