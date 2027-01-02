// SPDX-FileCopyrightText: OxCAM contributors
// SPDX-License-Identifier: GPL-3.0-or-later
//
// 2D pockets with open sides, or with a radius or chamfer at the foot of their walls: see
// docs/design-log/0152.

#include "PocketRoom.hpp"

#include "ocam/strategies/Surface.hpp"

#include <ocam/geom2d/Clip.hpp>
#include <ocam/geom2d/PathOps.hpp>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <limits>
#include <numeric>

namespace ocam::strategies::detail {
namespace {

using geom2d::Polyline;
using geom2d::Region;
using geom2d::Regions;

constexpr double kSlack = 0.01;      ///< Two tracings of one edge lie closer [mm].
constexpr double kPastStock = 0.1;   ///< Of the tool's diameter: how far the centre goes past it.
constexpr double kBesideStock = 1.0; ///< Between the tool and the stock where it goes down [mm].

double cross(const Vec2& a, const Vec2& b) {
    return a.x() * b.y() - a.y() * b.x();
}

Vec2 turned(const Vec2& v, double angle) {
    const double c = std::cos(angle);
    const double s = std::sin(angle);
    return {c * v.x() - s * v.y(), s * v.x() + c * v.y()};
}

/// The part of a triangle above `z`, seen from above; empty when that is none.
std::vector<Vec2> clippedPlan(const std::array<Vec3, 3>& tri, double z) {
    std::vector<Vec2> out;
    for (std::size_t k = 0; k < 3; ++k) {
        const Vec3& a = tri[k];
        const Vec3& b = tri[(k + 1) % 3];
        const double da = a.z() - z;
        const double db = b.z() - z;
        if (da >= 0.0) {
            out.push_back(a.head<2>());
        }
        if ((da > 0.0 && db < 0.0) || (da < 0.0 && db > 0.0)) {
            out.push_back((a + (b - a) * (da / (da - db))).head<2>());
        }
    }
    return out;
}

/// Polygons as one area, hairline gaps between them closed.
Regions united(const std::vector<std::vector<Vec2>>& polygons, const geom2d::ClipOptions& clip) {
    Regions pieces;
    for (const std::vector<Vec2>& points : polygons) {
        if (points.size() < 3) {
            continue;
        }
        Polyline outline = Polyline::fromPoints(points, true);
        const double area = outline.signedArea();
        if (std::abs(area) < 1e-10) {
            continue;
        }
        if (area < 0.0) {
            outline.reverse();
        }
        pieces.push_back({std::move(outline), {}});
    }
    if (pieces.empty()) {
        return {};
    }
    return geom2d::offset(geom2d::offset(geom2d::unite(pieces, {}, clip), kSlack, clip), -kSlack,
                          clip);
}

/// The part of a face that leans upwards below `z`, seen from above, hairline gaps closed: inside
/// the edges only one of its triangles has (a curved face can have tens of thousands of them).
Regions planBelow(const geom3d::Mesh& mesh, double z, const geom2d::ClipOptions& clip) {
    // A corner of a clipped triangle: a vertex (twice), or the place on an edge where it is cut.
    using Key = std::pair<std::uint32_t, std::uint32_t>;
    std::map<Key, Vec2> places;
    std::map<std::pair<Key, Key>, int> edges;
    for (const auto& tri : mesh.triangles) {
        std::vector<Key> corners;
        for (std::size_t k = 0; k < 3; ++k) {
            const auto i = static_cast<std::uint32_t>(tri[k]);
            const auto j = static_cast<std::uint32_t>(tri[(k + 1) % 3]);
            const Vec3& a = mesh.vertices[i];
            const Vec3& b = mesh.vertices[j];
            if (a.z() <= z) {
                corners.push_back({i, i});
                places.emplace(corners.back(), a.head<2>());
            }
            if ((a.z() < z && b.z() > z) || (a.z() > z && b.z() < z)) {
                corners.push_back({std::min(i, j), std::max(i, j)});
                places.emplace(corners.back(),
                               (a + (b - a) * ((z - a.z()) / (b.z() - a.z()))).head<2>());
            }
        }
        for (std::size_t k = 0; corners.size() >= 3 && k < corners.size(); ++k) {
            const Key& from = corners[k];
            const Key& to = corners[(k + 1) % corners.size()];
            const auto back = edges.find({to, from});
            if (back == edges.end()) {
                ++edges[{from, to}];
            } else if (--back->second == 0) {
                edges.erase(back);
            }
        }
    }
    std::multimap<Key, Key> next;
    for (const auto& [edge, count] : edges) {
        for (int k = 0; k < count; ++k) {
            next.emplace(edge.first, edge.second);
        }
    }
    // As many edges end at a corner as start there, so every walk comes back.
    Regions loops;
    while (!next.empty()) {
        const Key start = next.begin()->first;
        Key at = start;
        std::vector<Vec2> points;
        do {
            const auto step = next.find(at);
            if (step == next.end()) {
                break;
            }
            points.push_back(places.at(at));
            at = step->second;
            next.erase(step);
        } while (at != start);
        if (points.size() >= 3) {
            loops.push_back({Polyline::fromPoints(points, true), {}});
        }
    }
    if (loops.empty()) {
        return {};
    }
    return geom2d::offset(geom2d::offset(geom2d::unite(loops, {}, clip), kSlack, clip), -kSlack,
                          clip);
}

/// An area without the slivers where two tracings of one edge overlap.
Regions opened(const Regions& area, const geom2d::ClipOptions& clip) {
    return geom2d::offset(geom2d::offset(area, -kSlack, clip), kSlack, clip);
}

double distanceTo(const std::vector<std::vector<Vec2>>& lines, const Vec2& q) {
    double best = std::numeric_limits<double>::infinity();
    for (const std::vector<Vec2>& line : lines) {
        for (std::size_t k = 0; k + 1 < line.size(); ++k) {
            const Vec2 d = line[k + 1] - line[k];
            const double n = d.squaredNorm();
            const double t = n > 0.0 ? std::clamp((q - line[k]).dot(d) / n, 0.0, 1.0) : 0.0;
            best = std::min(best, (line[k] + d * t - q).norm());
        }
    }
    return best;
}

/// A run of an area's outline that is open, in the outline's direction (the area on the left).
struct OpenRun {
    std::vector<Vec2> points;
    bool closed = false;         ///< All the way round.
    Vec2 wallIn = Vec2::Zero();  ///< The direction of the wall that ends where the run starts.
    Vec2 wallOut = Vec2::Zero(); ///< Of the wall that starts where the run ends.
};

/// The direction of a path at its start: its first piece that is long enough to tell, or what the
/// first `reach` of it adds up to.
Vec2 directionAt(const std::vector<Vec2>& path) {
    constexpr double kTells = 0.05;
    constexpr double kReach = 0.5;
    double gone = 0.0;
    for (std::size_t k = 0; k + 1 < path.size(); ++k) {
        const Vec2 d = path[k + 1] - path[k];
        const double n = d.norm();
        if (n >= kTells) {
            return d / n;
        }
        gone += n;
        if (gone >= kReach || k + 2 == path.size()) {
            const Vec2 sum = path[k + 1] - path.front();
            return sum.norm() > 1e-9 ? Vec2(sum.normalized()) : Vec2(Vec2::Zero());
        }
    }
    return Vec2::Zero();
}

std::vector<OpenRun> openRuns(const Polyline& outline, const std::vector<std::vector<Vec2>>& open,
                              double tol) {
    constexpr double kOn = 2.0 * kSlack; ///< On an open edge.
    constexpr double kShort = 0.05;      ///< A run shorter than this is none.
    const std::vector<Vec2> corners = outline.discretize(tol);
    // The outline with a point wherever an open edge ends on it.
    std::vector<Vec2> pts;
    for (std::size_t k = 0; k < corners.size(); ++k) {
        const Vec2& a = corners[k];
        const Vec2 d = corners[(k + 1) % corners.size()] - a;
        const double n = d.norm();
        if (n < 1e-9) {
            continue;
        }
        std::vector<double> cuts{0.0};
        for (const std::vector<Vec2>& line : open) {
            for (const Vec2* q : {&line.front(), &line.back()}) {
                const double t = (*q - a).dot(d) / (n * n);
                if (t * n > kSlack && (1.0 - t) * n > kSlack && (a + d * t - *q).norm() < kOn) {
                    cuts.push_back(t);
                }
            }
        }
        std::sort(cuts.begin(), cuts.end());
        for (const double t : cuts) {
            pts.push_back(a + d * t);
        }
    }
    const std::size_t n = pts.size();
    if (n < 3) {
        return {};
    }
    const auto at = [&](std::size_t k) -> const Vec2& {
        return pts[k % n];
    };
    std::vector<char> isOpen(n, 0);
    for (std::size_t k = 0; k < n; ++k) {
        isOpen[k] = distanceTo(open, 0.5 * (at(k) + at(k + 1))) < kOn &&
                    distanceTo(open, at(k) + 0.1 * (at(k + 1) - at(k))) < kOn &&
                    distanceTo(open, at(k) + 0.9 * (at(k + 1) - at(k))) < kOn;
    }
    // Runs of one kind too short to be an edge go with what is round them.
    for (const char kind : {char{0}, char{1}}) {
        if (std::all_of(isOpen.begin(), isOpen.end(), [&](char c) { return c == kind; })) {
            break;
        }
        std::size_t first = 0;
        while (isOpen[first] == kind) {
            ++first;
        }
        for (std::size_t k = 0; k < n;) {
            std::size_t end = k;
            double length = 0.0;
            while (end < n && isOpen[(first + end) % n] == kind) {
                length += (at(first + end + 1) - at(first + end)).norm();
                ++end;
            }
            if (end > k && length < kShort) {
                for (std::size_t j = k; j < end; ++j) {
                    isOpen[(first + j) % n] = static_cast<char>(1 - kind);
                }
            }
            k = end + 1;
        }
    }
    if (std::all_of(isOpen.begin(), isOpen.end(), [](char c) { return c != 0; })) {
        return {{pts, true, Vec2::Zero(), Vec2::Zero()}};
    }
    std::vector<OpenRun> runs;
    for (std::size_t k = 0; k < n; ++k) {
        if (!isOpen[k] || isOpen[(k + n - 1) % n]) {
            continue;
        }
        OpenRun run;
        std::size_t end = k;
        while (isOpen[end % n]) {
            run.points.push_back(at(end));
            ++end;
        }
        run.points.push_back(at(end));
        std::vector<Vec2> before;
        for (std::size_t j = 0; j < n && !isOpen[(k + n - 1 - j) % n]; ++j) {
            before.push_back(at(k + n - j));
            if (isOpen[(k + 2 * n - 2 - j) % n] || j + 1 == n) {
                before.push_back(at(k + 2 * n - 1 - j));
            }
        }
        std::vector<Vec2> after{at(end)};
        for (std::size_t j = end; j < end + n && !isOpen[j % n]; ++j) {
            after.push_back(at(j + 1));
        }
        run.wallIn = -directionAt(before);
        run.wallOut = directionAt(after);
        runs.push_back(std::move(run));
    }
    return runs;
}

/// Everything beside an area across one open run of its outline: straight out from both of its
/// ends, in the direction of the walls there, no wider than the opening. `reach`: the tool's radius
/// and the stock to leave. `far`: past all of the stock.
std::vector<Vec2> beyond(const OpenRun& run, double reach, double far) {
    constexpr double kMostlyStraight = 75.0 * kPi / 180.0;
    constexpr double kAlike = 60.0 * kPi / 180.0;
    const std::vector<Vec2>& c = run.points;
    const auto out = [](const Vec2& along) {
        return Vec2(along.y(), -along.x());
    };
    std::vector<Vec2> reversed(c.rbegin(), c.rend());
    const Vec2 first = out(directionAt(c));
    const Vec2 last = out(-directionAt(reversed));
    double turn = 0.0; // of the run's outside, from its start to its end
    Vec2 before = first;
    for (std::size_t k = 0; k + 1 < c.size(); ++k) {
        const Vec2 d = c[k + 1] - c[k];
        if (d.norm() < 0.02) {
            continue;
        }
        const Vec2 n = out(d.normalized());
        turn += std::atan2(cross(before, n), before.dot(n));
        before = n;
    }
    turn += std::atan2(cross(before, last), before.dot(last));
    const auto between = [](const Vec2& a, const Vec2& b) {
        return std::abs(std::atan2(cross(a, b), a.dot(b)));
    };
    const Vec2 wallA = run.wallIn;
    const Vec2 wallB = -run.wallOut;
    Vec2 outA = first;
    Vec2 outB = last;
    if (std::abs(turn) < kMostlyStraight && (c.back() - c.front()).norm() > 1e-6) {
        // One side: one way out, along the walls where they say so.
        Vec2 way = out((c.back() - c.front()).normalized());
        if (between(wallA, wallB) < kAlike && between(wallA, way) < kAlike &&
            between(wallB, way) < kAlike) {
            way = (wallA + wallB).normalized();
        }
        outA = way;
        outB = way;
        turn = 0.0;
    }
    // Where the walls lean apart the tool follows each past the edge, until the corner it cannot
    // reach into lies outside the pocket.
    const auto followed = [&](const Vec2& end, const Vec2& wall, const Vec2& way, double side) {
        const double lean = side * std::atan2(cross(wall, way), wall.dot(way));
        if (lean < 1e-3) {
            return end;
        }
        const double length = std::min(reach * std::tan(0.5 * lean), 3.0 * reach) + 0.1 * reach;
        return Vec2(end + wall * length);
    };
    const Vec2 a = followed(c.front(), wallA, outA, 1.0);
    const Vec2 b = followed(c.back(), wallB, outB, -1.0);
    std::vector<Vec2> polygon = c;
    polygon.push_back(b);
    polygon.push_back(b + outB * far);
    const int steps = static_cast<int>(std::ceil(std::abs(turn) / (kPi / 12.0)));
    const Vec2 middle = 0.5 * (a + b);
    for (int k = 0; k <= steps && steps > 0; ++k) {
        polygon.push_back(middle + turned(outB, -turn * k / steps) * (2.0 * far));
    }
    polygon.push_back(a + outA * far);
    polygon.push_back(a);
    return polygon;
}

/// Whether straight moves stay in an area.
class Inside {
public:
    Inside(const Regions& area, double tol) : area_(area), tol_(tol) {
        const auto add = [&](const Polyline& loop) {
            const std::vector<Vec2> pts = loop.discretize(tol);
            for (std::size_t k = 0; k < pts.size(); ++k) {
                edges_.push_back({pts[k], pts[(k + 1) % pts.size()]});
            }
        };
        for (const Region& region : area) {
            add(region.outer);
            for (const Polyline& hole : region.holes) {
                add(hole);
            }
        }
    }

    bool holds(const Vec2& a, const Vec2& b) const {
        const Vec2 d = b - a;
        for (const auto& [p, q] : edges_) {
            const Vec2 e = q - p;
            const double denom = cross(d, e);
            if (std::abs(denom) < 1e-15) {
                continue;
            }
            const double t = cross(p - a, e) / denom;
            const double u = cross(p - a, d) / denom;
            if (t > 1e-9 && t < 1.0 - 1e-9 && u >= 0.0 && u <= 1.0) {
                return false;
            }
        }
        const auto in = [&](const Vec2& q) {
            return std::any_of(area_.begin(), area_.end(),
                               [&](const Region& region) { return region.contains(q, tol_); });
        };
        return in(a) && in(b) && in(0.5 * (a + b));
    }

private:
    const Regions& area_;
    double tol_;
    std::vector<std::pair<Vec2, Vec2>> edges_;
};

} // namespace

Regions uniteAcrossSharedEdges(const Regions& a, const Regions& b, double slack,
                               const geom2d::ClipOptions& clip) {
    const auto grownRest = [&](const Regions& of, const Regions& less) {
        // Opened: walls the two have in common leave specks that are not part of either's rest.
        Regions rest = geom2d::offset(geom2d::subtract(of, less, clip), -slack, clip);
        return geom2d::offset(rest, 2.0 * slack, clip);
    };
    Regions out = geom2d::unite(a, b, clip);
    const Regions seam = geom2d::intersect(grownRest(a, b), grownRest(b, a), clip);
    return seam.empty() ? out : geom2d::unite(out, seam, clip);
}

PocketRoom::PocketRoom(const std::vector<const PocketFloor*>& floors, const Regions& opening,
                       const PocketParams& p, const Context& ctx)
    : p_(p), ctx_(ctx), clip_{ctx.chordTolerance}, r_(ctx.tool.mill.diameter / 2.0),
      opening_(opening) {
    feetTop_ = -std::numeric_limits<double>::infinity();
    footTop_ = feetTop_;
    for (const PocketFloor* floor : floors) {
        for (const std::vector<Vec2>& line : floor->open) {
            if (line.size() >= 2) {
                open_.push_back(line);
            }
        }
        for (const PocketFloor::Foot& foot : floor->feet) {
            if (foot.floor && std::none_of(opening.begin(), opening.end(), [&](const Region& area) {
                    return area.contains(*foot.floor, ctx.chordTolerance);
                })) {
                continue; // another pocket's
            }
            feet_.push_back(foot);
            feetTop_ = std::max(feetTop_, foot.top);
            if (!foot.wall) {
                footTop_ = std::max(footTop_, foot.top);
            }
        }
    }
    // What the part has over a foot (a wall leaning in over it) stays out of reach.
    for (const PocketFloor::Foot& foot : feet_) {
        std::vector<std::vector<Vec2>> over;
        if (p_.part) {
            const geom3d::Aabb3 box = foot.mesh.bounds();
            for (std::size_t t = 0; t < p_.part->triangles.size(); ++t) {
                const auto& tri = p_.part->triangles[t];
                const Vec3& a = p_.part->vertices[tri[0]];
                const Vec3& b = p_.part->vertices[tri[1]];
                const Vec3& c = p_.part->vertices[tri[2]];
                const Vec3 low = a.cwiseMin(b).cwiseMin(c);
                const Vec3 high = a.cwiseMax(b).cwiseMax(c);
                if (low.z() < foot.top - 1e-3 || high.x() < box.min.x() || low.x() > box.max.x() ||
                    high.y() < box.min.y() || low.y() > box.max.y() ||
                    p_.part->triangleNormal(t).z() < 1e-3) {
                    continue;
                }
                over.push_back({a.head<2>(), b.head<2>(), c.head<2>()});
            }
        }
        overhang_.push_back(opened(united(over, clip_), clip_));
    }
    if (!open_.empty()) {
        // The tool can be there with its edge kBesideStock off the stock.
        around_ = geom2d::offset(p_.stockOutline, 2.0 * r_ + p_.stockToLeaveXY + 2.0 * kBesideStock,
                                 clip_);
    }
}

Regions PocketRoom::footPlan() const {
    Regions out;
    for (const PocketFloor::Foot& foot : feet_) {
        if (!foot.wall) {
            out = geom2d::unite(out, planBelow(foot.mesh, foot.top, clip_), clip_);
        }
    }
    return out;
}

const Regions& PocketRoom::partAbove(double z) const {
    const auto found = partAbove_.find(z);
    if (found != partAbove_.end()) {
        return found->second;
    }
    Regions out;
    if (p_.part) {
        // From what is above the next height up: only the triangles that reach below that.
        const auto next = partAbove_.upper_bound(z);
        const double from =
            next == partAbove_.end() ? std::numeric_limits<double>::infinity() : next->first;
        std::vector<std::vector<Vec2>> pieces;
        for (std::size_t t = 0; t < p_.part->triangles.size(); ++t) {
            const auto& tri = p_.part->triangles[t];
            const std::array<Vec3, 3> corners{p_.part->vertices[tri[0]], p_.part->vertices[tri[1]],
                                              p_.part->vertices[tri[2]]};
            const auto [low, high] = std::minmax({corners[0].z(), corners[1].z(), corners[2].z()});
            if (high <= z || low > from || p_.part->triangleNormal(t).z() < 1e-3) {
                continue;
            }
            pieces.push_back(clippedPlan(corners, z));
        }
        out = united(pieces, clip_);
        if (next != partAbove_.end()) {
            out = out.empty() ? next->second
                              : uniteAcrossSharedEdges(out, next->second, kSlack, clip_);
        }
    }
    return partAbove_.emplace(z, std::move(out)).first->second;
}

Regions PocketRoom::outside(const Regions& inside) const {
    geom2d::Aabb2 box;
    for (const Regions* regions : {&inside, &around_}) {
        for (const Region& region : *regions) {
            box.extend(region.bounds());
        }
    }
    const double far = 2.0 * (box.max - box.min).norm();
    Regions out;
    for (const Region& region : inside) {
        for (const OpenRun& run : openRuns(region.outer, open_, ctx_.chordTolerance)) {
            if (run.closed) {
                return around_;
            }
            Polyline outline = Polyline::fromPoints(beyond(run, r_ + p_.stockToLeaveXY, far), true);
            if (outline.signedArea() < 0.0) {
                outline.reverse();
            }
            out = geom2d::unite(out, {{std::move(outline), {}}}, clip_);
        }
    }
    return geom2d::intersect(out, around_, clip_);
}

PocketRoom::Area PocketRoom::areaAt(double z, double floorZ) const {
    Area area;
    area.inside = opening_;
    for (std::size_t k = 0; k < feet_.size(); ++k) {
        // Thinned: the triangles leave thousands of notches along a curved face's edge, and each
        // grows a round corner when the area is shrunk by the tool's radius (#491).
        Regions plan =
            geom2d::simplify(planBelow(feet_[k].mesh, z, clip_), 0.5 * ctx_.chordTolerance, clip_);
        if (!overhang_[k].empty()) {
            plan = geom2d::subtract(plan, overhang_[k], clip_);
        }
        if (!plan.empty()) {
            area.inside = geom2d::simplify(uniteAcrossSharedEdges(area.inside, plan, kSlack, clip_),
                                           0.5 * ctx_.chordTolerance, clip_);
        }
    }
    area.all = area.inside;
    if (!open_.empty()) {
        // Out over what the part has no higher than the bottom of the tool.
        Regions beside = outside(area.inside);
        beside = geom2d::subtract(
            beside, opened(geom2d::subtract(partAbove(floorZ + 1e-3), area.inside, clip_), clip_),
            clip_);
        if (!beside.empty()) {
            area.all = uniteAcrossSharedEdges(area.inside, beside, kSlack, clip_);
        }
    }
    return area;
}

const LevelRoom& PocketRoom::at(double z) const {
    const auto found = levels_.find(z);
    return found != levels_.end() ? found->second : levels_.emplace(z, roomAt(z)).first->second;
}

LevelRoom PocketRoom::roomAt(double z) const {
    const double floorZ = z - p_.stockToLeaveZ;
    // Rings of the tool's bottom: how far out each is, and how far above the tip. All of a flat
    // one, and of any over upright walls, is at the tip.
    struct Ring {
        double radius;
        double height;
    };
    std::vector<Ring> rings;
    const double toTop = feet_.empty() ? 0.0 : feetTop_ - floorZ;
    if (toTop > 1e-6) {
        std::optional<Cutter> cutter;
        try {
            cutter.emplace(ctx_.tool);
        } catch (const Error&) {
            // A shape without a known bottom: as if it were flat.
        }
        if (cutter && cutter->flatRadius() < r_ - 1e-9) {
            const double flat = cutter->flatRadius();
            const double corner = r_ - flat;
            const double step = std::sqrt(8.0 * ctx_.chordTolerance / corner);
            const int n = std::max(4, static_cast<int>(std::ceil(0.5 * kPi / step)));
            for (int k = 0; k <= n; ++k) {
                const double radius = k == n ? r_ : flat + corner * std::sin(0.5 * kPi * k / n);
                const double height = cutter->lo(radius);
                if (height >= toTop) {
                    break;
                }
                rings.push_back({radius, height});
            }
            if (rings.empty() || rings.back().radius < r_) {
                rings.push_back({r_, std::min(toTop, cutter->lo(r_))});
            }
        }
    }
    if (rings.empty()) {
        rings.push_back({r_, 0.0});
    }
    LevelRoom room;
    // Around the obstacles at this height (DL-0034).
    const auto keepOutOf = [&](Regions& area) {
        for (const KeepOut& k : p_.keepOut) {
            if (k.at) {
                area = geom2d::subtract(area, k.at(z), clip_);
            }
        }
    };
    Regions inner; // without the open sides
    Regions lowest;
    for (std::size_t k = 0; k < rings.size(); ++k) {
        ctx_.cancel.throwIfCancelled();
        const Area area = areaAt(floorZ + rings[k].height, floorZ);
        const double off = -(rings[k].radius + p_.stockToLeaveXY);
        const Regions centres = geom2d::offset(area.all, off, clip_);
        room.wide = k == 0 ? centres : geom2d::intersect(room.wide, centres, clip_);
        if (!open_.empty()) {
            const Regions in = geom2d::offset(area.inside, off, clip_);
            inner = k == 0 ? in : geom2d::intersect(inner, in, clip_);
        }
        if (k == 0) {
            lowest = area.inside;
        }
    }
    if (open_.empty()) {
        room.centres = std::move(room.wide);
        room.wide.clear();
        if (!p_.keepOut.empty()) {
            keepOutOf(room.centres);
            room.centres = opened(room.centres, clip_);
        }
        return room;
    }
    const Regions stock = geom2d::offset(p_.stockOutline, kPastStock * 2.0 * r_, clip_);
    room.centres =
        geom2d::intersect(room.wide, uniteAcrossSharedEdges(lowest, stock, kSlack, clip_), clip_);
    keepOutOf(room.centres);
    keepOutOf(room.wide);
    keepOutOf(inner);
    room.centres = opened(room.centres, clip_);
    // Only what the pocket needs: the pieces the tool gets to through the opening, and those that
    // reach floor it cannot reach otherwise (one narrower than the tool).
    inner = opened(inner, clip_);
    const Regions unreached = geom2d::subtract(lowest, geom2d::offset(inner, r_, clip_), clip_);
    std::erase_if(room.centres, [&](const Region& piece) {
        if (!geom2d::intersect(Regions{piece}, inner, clip_).empty()) {
            return false;
        }
        const Regions reached =
            geom2d::intersect(geom2d::offset(Regions{piece}, r_, clip_), unreached, clip_);
        return geom2d::totalArea(reached) < 0.05 * r_ * r_;
    });
    room.air = geom2d::subtract(room.wide,
                                geom2d::offset(p_.stockOutline, r_ + kBesideStock, clip_), clip_);
    std::erase_if(room.air, [](const Region& piece) { return piece.area() < 1e-3; });
    return room;
}

std::optional<std::vector<Vec2>> wayIn(const LevelRoom& room, const Polyline& loop,
                                       double toolRadius, double tol) {
    if (room.air.empty()) {
        return std::nullopt;
    }
    const geom2d::ClipOptions clip{tol};
    const Regions area = geom2d::offset(room.wide, 4.0 * tol, clip);
    const Inside inside(area, tol);
    std::vector<const Polyline*> airLoops;
    for (const Region& region : room.air) {
        airLoops.push_back(&region.outer);
        for (const Polyline& hole : region.holes) {
            airLoops.push_back(&hole);
        }
    }
    const auto sampled = [&](const Polyline& path, double step) {
        std::vector<Vec2> out;
        const std::vector<Vec2> pts = path.discretize(tol);
        for (std::size_t k = 0; k < pts.size(); ++k) {
            const Vec2 d = pts[(k + 1) % pts.size()] - pts[k];
            const int n = std::max(1, static_cast<int>(std::ceil(d.norm() / step)));
            for (int t = 0; t < n; ++t) {
                out.push_back(pts[k] + d * (static_cast<double>(t) / n));
            }
        }
        return out;
    };
    struct Leg {
        double length;
        Vec2 from;
        Vec2 to;
    };
    const auto shortest = [&](std::vector<Leg> legs, std::size_t most) -> std::optional<Leg> {
        std::sort(legs.begin(), legs.end(),
                  [](const Leg& a, const Leg& b) { return a.length < b.length; });
        for (std::size_t k = 0; k < std::min(most, legs.size()); ++k) {
            if (inside.holds(legs[k].from, legs[k].to)) {
                return legs[k];
            }
        }
        return std::nullopt;
    };
    const auto fromAir = [&](const Vec2& q, std::vector<Leg>& legs) {
        for (const Polyline* air : airLoops) {
            const geom2d::ClosestPoint p = geom2d::closestPoint(*air, q);
            legs.push_back({p.distance, p.point, q});
        }
    };
    const std::vector<Vec2> ends = sampled(loop, std::max(0.5, 0.25 * toolRadius));
    std::vector<Leg> straight;
    for (const Vec2& q : ends) {
        fromAir(q, straight);
    }
    if (const auto leg = shortest(std::move(straight), 4000)) {
        return std::vector<Vec2>{leg->from, leg->to};
    }
    // Round the corners of the area: the shortest way from the loop over those that stick into it.
    constexpr double kOff = 0.05;
    geom2d::ClipOptions sharp = clip;
    sharp.join = geom2d::JoinStyle::Miter;
    const Regions thin =
        geom2d::offset(geom2d::simplify(room.wide, 0.8 * kOff, clip), -kOff, sharp);
    std::vector<Vec2> corners;
    for (const Region& region : thin) {
        std::vector<const Polyline*> loops{&region.outer};
        for (const Polyline& hole : region.holes) {
            loops.push_back(&hole);
        }
        for (const Polyline* l : loops) {
            const std::vector<Vec2> pts = l->discretize(tol);
            for (std::size_t k = 0; k < pts.size(); ++k) {
                const Vec2& before = pts[(k + pts.size() - 1) % pts.size()];
                const Vec2& after = pts[(k + 1) % pts.size()];
                if (cross(pts[k] - before, after - pts[k]) < 0.0) {
                    corners.push_back(pts[k]);
                }
            }
        }
    }
    const std::size_t n = corners.size();
    std::vector<Vec2> airPoints;
    for (const Polyline* air : airLoops) {
        const std::vector<Vec2> pts = sampled(*air, std::max(0.5, 0.5 * toolRadius));
        airPoints.insert(airPoints.end(), pts.begin(), pts.end());
    }
    constexpr double kFar = std::numeric_limits<double>::infinity();
    std::vector<double> length(n, kFar);
    std::vector<std::optional<std::size_t>> via(n);
    std::vector<Vec2> first(n); // the loop's point, for the corners seen from it
    for (std::size_t k = 0; k < n; ++k) {
        std::vector<Leg> legs;
        for (const Vec2& q : ends) {
            legs.push_back({(q - corners[k]).norm(), corners[k], q});
        }
        if (const auto leg = shortest(std::move(legs), 64)) {
            length[k] = leg->length;
            first[k] = leg->to;
        }
    }
    std::vector<char> settled(n, 0);
    double best = kFar;
    std::vector<Vec2> path;
    for (std::size_t round = 0; round < n; ++round) {
        std::size_t at = n;
        for (std::size_t k = 0; k < n; ++k) {
            if (!settled[k] && length[k] < kFar && (at == n || length[k] < length[at])) {
                at = k;
            }
        }
        if (at == n || length[at] >= best) {
            break;
        }
        settled[at] = 1;
        std::vector<Leg> legs;
        fromAir(corners[at], legs);
        for (const Vec2& q : airPoints) {
            legs.push_back({(q - corners[at]).norm(), q, corners[at]});
        }
        if (const auto leg = shortest(std::move(legs), 64);
            leg && length[at] + leg->length < best) {
            best = length[at] + leg->length;
            path = {leg->from};
            std::size_t k = at;
            path.push_back(corners[k]);
            while (via[k]) {
                k = *via[k];
                path.push_back(corners[k]);
            }
            path.push_back(first[k]);
        }
        for (std::size_t k = 0; k < n; ++k) {
            const double there = length[at] + (corners[k] - corners[at]).norm();
            if (!settled[k] && there < length[k] && inside.holds(corners[at], corners[k])) {
                length[k] = there;
                via[k] = at;
            }
        }
    }
    if (path.empty()) {
        return std::nullopt;
    }
    return path;
}

} // namespace ocam::strategies::detail
