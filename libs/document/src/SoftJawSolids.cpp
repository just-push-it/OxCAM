// SPDX-FileCopyrightText: OxCAM contributors
// SPDX-License-Identifier: GPL-3.0-or-later
//
// The solids of soft jaws cut to a part (DL-0145), in the jaws' frame (SoftJaws.hpp).

#include "ocam/document/SoftJaws.hpp"

#include <ocam/cad/Features.hpp>
#include <ocam/cad/Primitives.hpp>
#include <ocam/cad/Section.hpp>
#include <ocam/cad/SubShape.hpp>
#include <ocam/cad/Tessellation.hpp>
#include <ocam/foundation/Error.hpp>
#include <ocam/geom2d/Clip.hpp>
#include <ocam/geom2d/PathOps.hpp>

#include <fmt/format.h>

#include <algorithm>
#include <cmath>
#include <functional>
#include <limits>
#include <map>
#include <optional>
#include <vector>

namespace ocam::document {
namespace {

using geom2d::Polyline;
using geom2d::Region;
using geom2d::Regions;

constexpr double kChord = 2e-4;  ///< Arcs cut into chords for the 2D work [mm].
constexpr double kFit = 1e-3;    ///< Arcs found again in an outline [mm].
constexpr double kSame = 5e-3;   ///< Outlines nearer than this are one [mm].
constexpr double kBeside = 1e-4; ///< A section just above or below a height [mm].
constexpr double kClear = 1e-4;  ///< A bolt no further into a pocket than this is clear [mm].
constexpr double kOver = 1.0;    ///< How far a cut runs out past the blank's open sides [mm].
constexpr double kFar = 1.0e4;
const geom2d::ClipOptions kClip{kChord, geom2d::JoinStyle::Round, 2.0};

Error userError(const std::string& message) {
    return Error(ErrorCode::InvalidArgument, message);
}

/// The areas without what they have open inside: no jaw goes into a hole or pocket of the part.
Regions filled(Regions r) {
    for (Region& region : r) {
        region.holes.clear();
    }
    return r.size() > 1 ? geom2d::unite(r, {}, kClip) : r;
}

/// Whether `a` reaches outside `grown`, by more than a sliver.
bool reachesOutside(const Regions& a, const Regions& grown) {
    return geom2d::totalArea(geom2d::subtract(a, grown, kClip)) > 1e-4;
}

geom2d::Aabb2 boundsOf(const Regions& regions) {
    geom2d::Aabb2 box;
    for (const Region& r : regions) {
        box.extend(r.bounds());
    }
    return box;
}

/// Calls `take` with the piece of each triangle below `top`, from above.
void forTrianglesBelow(const geom3d::Mesh& mesh, double top, bool facingDown,
                       const std::function<void(const std::vector<Vec3>&)>& take) {
    std::vector<Vec3> piece;
    for (std::size_t t = 0; t < mesh.triangles.size(); ++t) {
        if (facingDown && mesh.triangleNormal(t).z() > -1e-6) {
            continue;
        }
        piece.clear();
        for (std::size_t i = 0; i < 3; ++i) {
            const Vec3& a = mesh.vertices[mesh.triangles[t][i]];
            const Vec3& b = mesh.vertices[mesh.triangles[t][(i + 1) % 3]];
            if (a.z() <= top) {
                piece.push_back(a);
            }
            if ((a.z() <= top) != (b.z() <= top)) {
                piece.push_back(a + (b - a) * ((top - a.z()) / (b.z() - a.z())));
            }
        }
        if (!piece.empty()) {
            take(piece);
        }
    }
}

/// Adds the piece of a triangle as it is seen from above.
void addFlat(Regions& out, const std::vector<Vec3>& piece) {
    std::vector<Vec2> flat;
    for (const Vec3& p : piece) {
        flat.emplace_back(p.x(), p.y());
    }
    if (flat.size() < 3) {
        return;
    }
    Polyline loop = Polyline::fromPoints(flat, true);
    if (std::abs(loop.signedArea()) < 1e-9) {
        return;
    }
    if (!loop.isCounterClockwise()) {
        loop.reverse();
    }
    out.push_back({std::move(loop), {}});
}

/// The outlines of one part, seen from above, of what is below a height.
class Shadow {
public:
    Shadow(const cad::Model& part, const CancelToken& cancel)
        : part_(part), cancel_(cancel), mesh_(cad::tessellate(part, {0.002, 0.1})),
          bottom_(part.info().bounds.min.z()) {
        // An outline turns over where an edge is highest or lowest, or half way (a round bar
        // lying down is widest level with its axis).
        const int edges = cad::subShapeCount(part, cad::SubShapeType::Edge);
        for (int e = 1; e <= edges; ++e) {
            const auto [lo, hi] =
                cad::subShapeExtent(part, cad::SubShapeType::Edge, e, Vec3::UnitZ());
            for (const double z :
                 {lo - kBeside, lo + kBeside, hi - kBeside, hi + kBeside, 0.5 * (lo + hi)}) {
                heights_.push_back(z);
            }
        }
        std::sort(heights_.begin(), heights_.end(), std::greater<>());
    }

    double bottom() const { return bottom_; }

    Regions below(double top) const {
        // Level sections: their lines and arcs are exact. One is added only where it reaches
        // further than those before it.
        Regions out = filled(cad::sectionAtZ(part_, top - kBeside, kChord));
        Regions grown = geom2d::offset(out, kSame, kClip);
        const auto add = [&](const Regions& r) {
            if (reachesOutside(r, grown)) {
                out = filled(geom2d::unite(out, r, kClip));
                grown = geom2d::offset(out, kSame, kClip);
            }
        };
        double last = std::numeric_limits<double>::infinity();
        for (const double z : heights_) {
            // Both sides of an edge, but not a hundred levels of a fine curve's edges: what is
            // between them is in the triangles below.
            const double gap = last - z;
            if (z <= bottom_ || z >= top || gap < 1e-6 || (gap > 3e-4 && gap < 0.05)) {
                continue;
            }
            cancel_.throwIfCancelled();
            add(filled(cad::sectionAtZ(part_, z, kChord)));
            last = z;
        }
        // What leans or bulges out between them: the triangles that look down, without a flat level
        // with `top` (it lies on the jaw).
        Regions down;
        forTrianglesBelow(mesh_, top - kBeside, true,
                          [&](const std::vector<Vec3>& piece) { addFlat(down, piece); });
        cancel_.throwIfCancelled();
        add(filled(geom2d::unite(down, {}, kClip)));
        return out;
    }

private:
    const cad::Model& part_;
    const CancelToken& cancel_;
    geom3d::Mesh mesh_;
    double bottom_ = 0.0;
    std::vector<double> heights_;
};

/// The area swept along X from `r` to `to`, for the jaw at `side`: what the jaw must leave clear
/// to pull straight back from the part.
Regions sweptToGap(const Regions& r, double to, double side) {
    Regions quads = r;
    for (const Region& region : r) {
        const std::vector<Vec2> p = region.outer.discretize(kChord);
        for (std::size_t i = 0; i < p.size(); ++i) {
            Vec2 a = p[i];
            Vec2 b = p[(i + 1) % p.size()];
            const bool aBehind = side * (a.x() - to) <= 0.0;
            const bool bBehind = side * (b.x() - to) <= 0.0;
            if (std::abs(a.y() - b.y()) < 1e-9 || (aBehind && bBehind)) {
                continue;
            }
            // Of an edge that crosses `to`, the length on the jaw's side.
            if (aBehind != bBehind) {
                (aBehind ? a : b) =
                    Vec2(to, a.y() + (b.y() - a.y()) * (to - a.x()) / (b.x() - a.x()));
            }
            Polyline q = Polyline::fromPoints({a, b, {to, b.y()}, {to, a.y()}}, true);
            if (!q.isCounterClockwise()) {
                q.reverse();
            }
            quads.push_back({std::move(q), {}});
        }
    }
    return filled(geom2d::unite(quads, {}, kClip));
}

/// The outline with its arcs found again.
Regions withArcs(const Regions& r) {
    Regions out;
    for (const Region& region : r) {
        out.push_back({geom2d::fitArcs(region.outer.discretize(kChord), true, kFit), {}});
    }
    return out;
}

/// The pocket with its upright inside corners relieved for a cutter of radius `r`: it runs on into
/// each corner until its edge is at the corner's tip, and whatever is too narrow for the cutter is
/// widened to it. `pocket` runs far enough over the gap (`open`) for the cutter to stand there.
/// Nullopt when a corner cannot be made so.
std::optional<Regions> relieved(const Regions& pocket, double r, double open, double side,
                                const CancelToken& cancel) {
    constexpr double kShort = 5e-3; // a slot as wide as the cutter still has a middle [mm]
    Regions out = pocket;
    for (int n = 0; n < 500; ++n) {
        cancel.throwIfCancelled();
        const Regions centres = geom2d::offset(out, kShort - r, kClip);
        const Regions reach = geom2d::offset(centres, r - kShort + kSame, kClip);
        // The point furthest out of the cutter's reach.
        Vec2 tip = Vec2::Zero();
        Vec2 from = Vec2::Zero();
        double furthest = r + 2.0 * kSame;
        for (const Region& corner : geom2d::subtract(out, reach, kClip)) {
            for (const Vec2& p : corner.outer.discretize(kChord)) {
                if (side * (p.x() - open) < 1e-3) {
                    continue; // over the gap
                }
                double nearest = std::numeric_limits<double>::infinity();
                Vec2 at = p;
                for (const Region& c : centres) {
                    if (const auto c0 = geom2d::closestPoint(c.outer, p); c0.distance < nearest) {
                        nearest = c0.distance;
                        at = c0.point;
                    }
                }
                if (!std::isfinite(nearest)) {
                    return std::nullopt;
                }
                if (nearest > furthest) {
                    furthest = nearest;
                    tip = p;
                    from = at;
                }
            }
        }
        if (furthest <= r + 2.0 * kSame) {
            return filled(out);
        }
        const Vec2 end = tip + (from - tip).normalized() * r;
        out = filled(geom2d::unite(out, geom2d::sweep({{from, end}}, r, kClip), kClip));
    }
    return std::nullopt;
}

struct Pocket {
    double floor = 0.0;
    Regions area;
};

/// Whether there is more in `r` than slivers.
bool isArea(const Regions& r) {
    return !geom2d::offset(r, -kSame, kClip).empty();
}

/// Whether a pocket takes all there is of the blank above some place on its underside: seen from
/// above, an underside higher than the floor with nothing of the blank below the floor.
bool opensBottom(const geom3d::Mesh& blank, const Pocket& pocket) {
    const double floor = pocket.floor - 1e-6;
    Regions higher;
    forTrianglesBelow(blank, kFar, true, [&](const std::vector<Vec3>& piece) {
        std::vector<Vec3> above; // of the triangle, what is above the floor
        for (std::size_t i = 0; i < piece.size(); ++i) {
            const Vec3& a = piece[i];
            const Vec3& b = piece[(i + 1) % piece.size()];
            if (a.z() >= floor) {
                above.push_back(a);
            }
            if ((a.z() >= floor) != (b.z() >= floor)) {
                above.push_back(a + (b - a) * ((floor - a.z()) / (b.z() - a.z())));
            }
        }
        addFlat(higher, above);
    });
    const Regions taken = geom2d::intersect(geom2d::unite(higher, {}, kClip), pocket.area, kClip);
    if (!isArea(taken)) {
        return false;
    }
    Regions lower;
    forTrianglesBelow(blank, floor, true,
                      [&](const std::vector<Vec3>& piece) { addFlat(lower, piece); });
    return isArea(geom2d::subtract(taken, geom2d::unite(lower, {}, kClip), kClip));
}

/// Whether a pocket takes all there is of the blank in front of some place on its back, at any
/// height of the pocket.
bool opensBack(const cad::Model& blank, const Pocket& pocket, double to, double side,
               const CancelToken& cancel) {
    std::vector<double> ends{pocket.floor, blank.info().bounds.max.z()};
    const int edges = cad::subShapeCount(blank, cad::SubShapeType::Edge);
    for (int e = 1; e <= edges; ++e) {
        const auto [lo, hi] = cad::subShapeExtent(blank, cad::SubShapeType::Edge, e, Vec3::UnitZ());
        for (const double z : {lo, hi}) {
            if (z > ends[0] && z < ends[1]) {
                ends.push_back(z);
            }
        }
    }
    std::sort(ends.begin(), ends.end());
    for (std::size_t i = 0; i + 1 < ends.size(); ++i) {
        const double lo = ends[i];
        const double hi = ends[i + 1];
        if (hi - lo < 1e-2) {
            continue;
        }
        // Between two heights of its edges the blank changes evenly, or is widest half way.
        for (const double z : {lo + kBeside, 0.5 * (lo + hi), hi - kBeside}) {
            cancel.throwIfCancelled();
            const Regions section = cad::sectionAtZ(blank, z, kChord);
            const Regions taken = geom2d::intersect(section, pocket.area, kClip);
            if (!isArea(taken)) {
                continue;
            }
            const Regions left = geom2d::subtract(section, pocket.area, kClip);
            if (isArea(geom2d::subtract(taken, sweptToGap(left, to, side), kClip))) {
                return true;
            }
        }
    }
    return false;
}

/// Whether an upright side of the part (as it stands against the jaw) lies on a wall of the
/// jaw's pockets that faces the other jaw, between that pocket's floor and the jaw tops.
bool holdsUpright(const cad::Model& part, const std::vector<Pocket>& pockets, double side,
                  double open, double blankBottom, const CancelToken& cancel) {
    constexpr double kTouch = 3e-3; // off the wall [mm]
    // Over this height [mm]: a 10 mm bar's widest line is that near upright, a 1 degree lean not.
    constexpr double kUpright = 0.25;
    constexpr int kLevels = 4;
    std::map<double, Regions> sections;
    const auto sectionAt = [&](double z) -> const Regions& {
        auto it = sections.find(z);
        if (it == sections.end()) {
            cancel.throwIfCancelled();
            it = sections.emplace(z, cad::sectionAtZ(part, z, kChord)).first;
        }
        return it->second;
    };
    for (std::size_t k = 0; k < pockets.size(); ++k) {
        // The wall's points, half a millimetre apart, where it faces the other jaw.
        std::vector<Vec2> wall;
        for (const Region& r : pockets[k].area) {
            const std::vector<Vec2> p = r.outer.discretize(2e-3);
            for (std::size_t i = 0; i < p.size(); ++i) {
                const Vec2& a = p[i];
                const Vec2 along = p[(i + 1) % p.size()] - a;
                if (std::abs(along.y()) <= 0.1 * along.norm()) {
                    continue;
                }
                const int n = std::max(1, static_cast<int>(along.norm() / 0.5));
                for (int j = 0; j < n; ++j) {
                    const Vec2 at = a + along * ((j + 0.5) / n);
                    if (side * at.x() > side * open + 1e-6) {
                        wall.push_back(at);
                    }
                }
            }
        }
        const double from = std::max(pockets[k].floor, blankBottom);
        const double to = k + 1 < pockets.size() ? pockets[k + 1].floor : 0.0;
        if (to - from < 1e-3) {
            continue;
        }
        // The deepest contact is as good as the highest: from the tops down.
        const double height = std::min(kUpright, 0.8 * (to - from));
        const double step = height / (kLevels - 1);
        std::vector<int> run(wall.size(), 0);
        for (double z = to - 0.1 * std::min(1.0, to - from); z > from; z -= step) {
            const Regions& section = sectionAt(z);
            for (std::size_t i = 0; i < wall.size(); ++i) {
                const bool touches =
                    std::any_of(section.begin(), section.end(), [&](const auto& r) {
                        return geom2d::closestPoint(r.outer, wall[i]).distance <= kTouch;
                    });
                run[i] = touches ? run[i] + 1 : 0;
                if (run[i] >= kLevels) {
                    return true;
                }
            }
        }
    }
    return false;
}

/// The part's floors, lowest first, and its outline up to each next one.
struct Outlines {
    std::vector<double> floors;
    std::vector<Regions> areas;
};

Outlines outlinesOf(const cad::Model& part, Shadow& shadow, double clearance,
                    ProgressSink* progress) {
    Outlines out;
    // A floor under each flat that looks down, the lowest under the part's lowest point.
    std::vector<double>& floors = out.floors;
    const double bottom = shadow.bottom();
    floors.push_back(bottom);
    for (const cad::PlanarFace& f : cad::findPlanarFaces(part)) {
        if (!f.facingUp && f.height < -1e-6 && f.height > bottom + 1e-6) {
            floors.push_back(f.height);
        }
    }
    std::sort(floors.begin(), floors.end());
    floors.erase(
        std::unique(floors.begin(), floors.end(), [](double a, double b) { return b - a < 1e-6; }),
        floors.end());
    // The part's outline up to each next floor.
    for (std::size_t i = 0; i < floors.size(); ++i) {
        if (progress) {
            progress->report(0.6 * static_cast<double>(i) / static_cast<double>(floors.size()),
                             "Part outline");
        }
        const Regions r = shadow.below(i + 1 < floors.size() ? floors[i + 1] - kBeside : 0.0);
        out.areas.push_back(clearance > 0.0 ? geom2d::offset(r, clearance, kClip) : r);
    }
    return out;
}

/// The pockets of the jaw on `side` (-1: the first), lowest first.
std::vector<Pocket> pocketsOf(const Outlines& part, double side, double gap, double relief,
                              const std::string& name, LengthUnit unit, const CancelToken& cancel) {
    const double open = side * gap / 2.0;
    const double past = open - side * kOver;
    const Regions half{{Polyline::rectangle({std::min(past, side * kFar), -kFar},
                                            {std::max(past, side * kFar), kFar}),
                        {}}};
    std::vector<Pocket> pockets;
    for (std::size_t i = 0; i < part.floors.size(); ++i) {
        Regions r;
        if (relief > 0.0) {
            // Relieved with room for the cutter over the gap, then cut back to it.
            const double over = open - side * (relief + 2.0 * kOver);
            const Regions wide{{Polyline::rectangle({std::min(over, side * kFar), -kFar},
                                                    {std::max(over, side * kFar), kFar}),
                                {}}};
            const Regions whole =
                geom2d::intersect(sweptToGap(part.areas[i], over, side), wide, kClip);
            const std::optional<Regions> made =
                whole.empty() ? whole : relieved(whole, relief / 2.0, open, side, cancel);
            if (!made) {
                throw userError(fmt::format(
                    "the corners of the pocket in {} cannot be relieved for a cutter of {}", name,
                    lengthText(relief, unit)));
            }
            r = geom2d::intersect(*made, half, kClip);
        } else {
            r = geom2d::intersect(sweptToGap(part.areas[i], past, side), half, kClip);
        }
        if (!pockets.empty()) {
            r = filled(geom2d::unite(r, pockets.back().area, kClip)); // open above a lower one
        }
        // Slivers past the gap's edge are no pocket.
        const geom2d::Aabb2 box = boundsOf(r);
        const double depth = r.empty() ? 0.0 : side * (side > 0 ? box.max.x() : box.min.x());
        if (depth <= gap / 2.0 + 1e-6 ||
            (!pockets.empty() &&
             !reachesOutside(r, geom2d::offset(pockets.back().area, kSame, kClip)))) {
            continue; // nothing new at this height
        }
        pockets.push_back({part.floors[i], std::move(r)});
    }
    return pockets;
}

/// How far up into the pockets the solids stand that are in the jaw, whose bounds are `jaw`;
/// 0 or less: they are clear.
double reachIn(const std::vector<cad::Model>& solids, const geom3d::Aabb3& jaw,
               const std::vector<Pocket>& pockets, const CancelToken& cancel) {
    const Regions footprint{
        {Polyline::rectangle({jaw.min.x(), jaw.min.y()}, {jaw.max.x(), jaw.max.y()}), {}}};
    // One beside the wall is clear.
    std::vector<Regions> areas;
    for (const Pocket& p : pockets) {
        areas.push_back(geom2d::offset(geom2d::intersect(p.area, footprint, kClip), -kFit, kClip));
    }
    double reach = 0.0;
    for (const cad::Model& solid : solids) {
        cancel.throwIfCancelled();
        const geom3d::Aabb3 box = solid.info().bounds;
        if (box.max.z() <= pockets.front().floor || box.min.z() >= -kBeside ||
            box.max.x() <= jaw.min.x() || box.min.x() >= jaw.max.x() ||
            box.max.y() <= jaw.min.y() || box.min.y() >= jaw.max.y()) {
            continue;
        }
        if (box.max.z() > -kBeside) { // it may stand out of the jaw tops
            const Regions top = cad::sectionAtZ(solid, -kBeside, kChord);
            for (std::size_t i = 0; i < pockets.size(); ++i) {
                if (!geom2d::intersect(top, areas[i], kClip).empty()) {
                    reach = std::max(reach, -pockets[i].floor);
                }
            }
        }
        // Else what is highest of it in a pocket is on a face that looks up.
        const geom3d::Mesh mesh = cad::tessellate(solid, {0.002, 0.1});
        for (std::size_t t = 0; t < mesh.triangles.size(); ++t) {
            const Vec3 n = mesh.triangleNormal(t);
            if (n.z() < 1e-6) {
                continue;
            }
            std::vector<Vec3> corners;
            geom3d::Aabb3 at;
            for (const auto v : mesh.triangles[t]) {
                corners.push_back(mesh.vertices[v]);
                at.extend(corners.back());
            }
            if (at.min.z() > 0.0 || at.max.x() <= jaw.min.x() || at.min.x() >= jaw.max.x() ||
                at.max.y() <= jaw.min.y() || at.min.y() >= jaw.max.y()) {
                continue;
            }
            Regions flat;
            addFlat(flat, corners);
            for (std::size_t i = 0; i < pockets.size() && !flat.empty(); ++i) {
                if (at.max.z() - pockets[i].floor <= reach) {
                    continue;
                }
                for (const Region& r : geom2d::intersect(flat, areas[i], kClip)) {
                    for (const Vec2& p : r.outer.discretize(kFit)) {
                        const double z = corners[0].z() - (n.x() * (p.x() - corners[0].x()) +
                                                           n.y() * (p.y() - corners[0].y())) /
                                                              n.z();
                        if (z <= 0.0) {
                            reach = std::max(reach, z - pockets[i].floor);
                        }
                    }
                }
            }
        }
    }
    return reach;
}

/// Why jaw `j` is not cut where its pocket reaches a bolt, with the deepest grip depth that keeps
/// both jaws' pockets clear, rounded down as it is shown, when one does.
std::string boltRefusal(const SoftJawBlanks& in, std::size_t j, double gap, double clearance,
                        double relief, LengthUnit unit, const CancelToken& cancel) {
    const std::string reached = fmt::format("the pocket reaches a bolt in {}", in.names[j]);
    if (!in.partHeldAt) {
        return reached;
    }
    // How far the bolts reach up into the pockets at a depth; none when there is no such pocket.
    const auto reachAt = [&](double grip) -> std::optional<double> {
        try {
            const cad::Model part = in.partHeldAt(grip);
            Shadow shadow(part, cancel);
            const Outlines outlines = outlinesOf(part, shadow, clearance, nullptr);
            double reach = 0.0;
            for (std::size_t k = 0; k < 2; ++k) {
                const std::vector<Pocket> pockets = pocketsOf(outlines, k == 0 ? -1.0 : 1.0, gap,
                                                              relief, in.names[k], unit, cancel);
                if (!pockets.empty()) {
                    reach = std::max(
                        reach, reachIn(in.others, in.blanks[k].info().bounds, pockets, cancel));
                }
            }
            return reach;
        } catch (const OperationCancelled&) {
            throw;
        } catch (const Error&) {
            return std::nullopt;
        }
    };
    // Up by as much as they reach in, the floors are clear of them.
    double deep = -in.part.info().bounds.min.z();
    double clear = deep;
    for (int n = 0;; ++n) {
        const std::optional<double> reach = reachAt(clear);
        if (reach && *reach <= kClear) {
            break;
        }
        deep = clear;
        clear -= reach ? *reach : 0.5 * clear;
        if (clear < 1e-3 || n == 20) {
            return reached;
        }
    }
    // A shallower pocket may also be narrower, and clear of them deeper than that.
    double next = clear + 20.0 * kClear;
    while (deep - clear > 20.0 * kClear) {
        const std::optional<double> reach = reachAt(next);
        (reach && *reach <= kClear ? clear : deep) = next;
        next = 0.5 * (clear + deep);
    }
    const double step = unit == LengthUnit::Inch ? 0.0254 : 0.001; // the last decimal shown
    for (double grip = std::floor(clear / step + 1e-3) * step, tries = 0; grip > 0.0 && tries < 2;
         grip -= step, ++tries) {
        try {
            SoftJawBlanks held = in;
            held.part = in.partHeldAt(grip);
            held.partHeldAt = {};
            NullProgress quiet;
            (void)cutSoftJaws(held, gap, clearance, relief, unit, cancel, quiet);
            return fmt::format("{}: the grip depth must be less than {}", reached,
                               lengthText(grip, unit));
        } catch (const OperationCancelled&) {
            throw;
        } catch (const Error&) {
            // not at that depth
        }
    }
    return reached;
}

} // namespace

geom3d::Aabb3 boundsBelow(const cad::Model& model, double top) {
    geom3d::Aabb3 box;
    // A flat level with `top` lies on the jaw.
    forTrianglesBelow(cad::tessellate(model, {0.002, 0.1}), top - kBeside, false,
                      [&](const std::vector<Vec3>& piece) {
                          for (const Vec3& p : piece) {
                              box.extend(p);
                          }
                      });
    return box;
}

std::array<cad::Model, 2> cutSoftJaws(const SoftJawBlanks& in, double gap, double clearance,
                                      double relief, LengthUnit unit, const CancelToken& cancel,
                                      ProgressSink& progress) {
    if (clearance < 0.0 || relief < 0.0) {
        throw userError("the soft jaws' clearance and corner relief are 0 or more");
    }
    if (!(gap > 2.0 * clearance)) {
        throw userError(fmt::format(
            "the soft jaws' gap must be more than twice the clearance ({}): the jaws would touch "
            "each other before they hold the part",
            lengthText(2.0 * clearance, unit)));
    }
    Shadow shadow(in.part, cancel);
    const double bottom = shadow.bottom();
    if (!(bottom < -1e-6)) {
        throw userError("the grip depth must be more than 0 for soft jaws");
    }
    std::array<geom3d::Aabb3, 2> boxes;
    for (std::size_t j = 0; j < 2; ++j) {
        boxes[j] = in.blanks[j].info().bounds;
        // Past the middle of the gap it is also what the other jaw stands on.
        if (j == 0 ? boxes[j].max.x() > 1e-3 : boxes[j].min.x() < -1e-3) {
            throw userError(fmt::format(
                "soft jaws need each jaw as a solid of its own, and {} is not", in.names[j]));
        }
        if (bottom <= boxes[j].min.z() + 1e-6) {
            throw userError(fmt::format("the pocket goes through the bottom of {}: the grip depth "
                                        "is {}, and the jaw is {} deep",
                                        in.names[j], lengthText(-bottom, unit),
                                        lengthText(-boxes[j].min.z(), unit)));
        }
    }
    const Outlines outlines = outlinesOf(in.part, shadow, clearance, &progress);

    std::array<cad::Model, 2> out;
    for (std::size_t j = 0; j < 2; ++j) {
        cancel.throwIfCancelled();
        progress.report(0.6 + 0.2 * static_cast<double>(j), "Jaws");
        const double side = j == 0 ? -1.0 : 1.0;
        const double open = side * gap / 2.0;
        const double past = open - side * kOver;
        std::vector<Pocket> pockets =
            pocketsOf(outlines, side, gap, relief, in.names[j], unit, cancel);
        const std::string noHold = fmt::format(
            "{} has no upright side of the part to hold below the jaw tops", in.names[j]);
        if (pockets.empty()) {
            throw userError(noHold);
        }
        const geom2d::Aabb2 widest = boundsOf(pockets.back().area);
        if (widest.min.y() <= boxes[j].min.y() + 1e-6 ||
            widest.max.y() >= boxes[j].max.y() - 1e-6) {
            throw userError(fmt::format(
                "the part reaches past the end of {}: its pocket is {} wide, and the jaw is {}",
                in.names[j], lengthText(widest.max.y() - widest.min.y(), unit),
                lengthText(boxes[j].max.y() - boxes[j].min.y(), unit)));
        }
        const double deep = side * (side > 0 ? widest.max.x() : widest.min.x()) - gap / 2.0;
        const double thick = side * (side > 0 ? boxes[j].max.x() : boxes[j].min.x()) - gap / 2.0;
        if (deep >= thick - 1e-6) {
            throw userError(fmt::format("the pocket goes through the back of {}: it is {} deep, "
                                        "and the jaw is {} thick",
                                        in.names[j], lengthText(deep, unit),
                                        lengthText(thick, unit)));
        }
        if (reachIn(in.others, boxes[j], pockets, cancel) > kClear) {
            throw userError(boltRefusal(in, j, gap, clearance, relief, unit, cancel));
        }
        const double above = std::max(boxes[j].max.z(), 0.0) + kOver;
        out[j] = in.blanks[j];
        for (Pocket& p : pockets) {
            cancel.throwIfCancelled();
            p.area = withArcs(p.area);
            for (const Region& r : p.area) {
                out[j] = cad::subtracted(out[j], cad::regionSolid(r, p.floor, above));
            }
        }
        if (out[j].info().solids != in.blanks[j].info().solids) {
            throw userError(fmt::format("the pocket cuts {} in pieces", in.names[j]));
        }
        // The blank may be hollow below or behind.
        const geom3d::Mesh mesh = cad::tessellate(in.blanks[j], {0.002, 0.1});
        for (const Pocket& p : pockets) {
            if (opensBottom(mesh, p)) {
                throw userError(fmt::format(
                    "the pocket goes through the bottom of {}, which is hollow below it",
                    in.names[j]));
            }
            if (opensBack(in.blanks[j], p, past, side, cancel)) {
                throw userError(
                    fmt::format("the pocket goes through the back of {}, which is hollow behind it",
                                in.names[j]));
            }
        }
        // The jaw is in by the clearance when it holds the part.
        Transform3 against = Transform3::Identity();
        against.translation() = Vec3(side * clearance, 0.0, 0.0);
        if (!holdsUpright(clearance > 0.0 ? cad::transformed(in.part, against) : in.part, pockets,
                          side, open, boxes[j].min.z(), cancel)) {
            throw userError(noHold);
        }
    }
    progress.report(1.0, "Jaws");
    return out;
}

} // namespace ocam::document
