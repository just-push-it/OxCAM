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
#include <memory>
#include <numbers>
#include <numeric>
#include <optional>
#include <set>
#include <utility>
#include <vector>

namespace ocam::document {
namespace {

using geom2d::Polyline;
using geom2d::Region;
using geom2d::Regions;

constexpr double kChord = 2e-4;  ///< Arcs cut into chords for the 2D work [mm].
constexpr double kFit = 1e-3;    ///< Arcs found again in an outline [mm].
constexpr double kSame = 5e-3;   ///< Outlines nearer than this are one [mm].
constexpr double kCut = 1.0;     ///< What is cut out is right within this [mm3].
constexpr double kMeet = 0.2;    ///< How far on two outlines meet that come that near [mm].
constexpr double kBeside = 1e-4; ///< A section just above or below a height [mm].
constexpr double kClear = 1e-4;  ///< A bolt no further into a pocket than this is clear [mm].
constexpr double kNotch = 3.0;   ///< No jaw goes into a notch in the underside this narrow [mm].
/// A stop faces along the jaws at least this much: the sine of 1 degree.
constexpr double kAlong = 0.01745;
constexpr double kOver = 1.0; ///< How far a cut runs out past the blank's open sides [mm].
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

/// Whether there is more in `r` than slivers.
bool isArea(const Regions& r) {
    return !geom2d::offset(r, -kSame, kClip).empty();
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
        findSlopes();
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

    /// The outline of what is below the flats at `next`, the next floor up, with all of each
    /// chamfer, round or lean that starts lower, so that no ledge is left under it.
    Regions belowFloor(double next) const {
        Regions out = below(next - kBeside);
        Regions slopes;
        for (std::size_t f = 0; f < faces_.size(); ++f) {
            if (sloped_[f] && foot_[f] < next - kSame) {
                forTrianglesBelow(faces_[f], -kBeside, true,
                                  [&](const std::vector<Vec3>& piece) { addFlat(slopes, piece); });
            }
        }
        if (slopes.empty()) {
            return out;
        }
        cancel_.throwIfCancelled();
        slopes = geom2d::unite(slopes, {}, kClip);
        if (reachesOutside(slopes, geom2d::offset(out, kSame, kClip))) {
            out = filled(geom2d::unite(out, slopes, kClip));
            // Needles between the triangles and the exact outline.
            std::erase_if(out, [](const Region& r) { return geom2d::totalArea({r}) < 1e-4; });
        }
        return out;
    }

    /// A face of the part (1-based), as triangles.
    const geom3d::Mesh& face(int index) const {
        return faces_.at(static_cast<std::size_t>(index - 1));
    }

    /// The part's flats that look down at a height.
    Regions flatsAt(double height) const {
        Regions out;
        for (const auto& [f, z] : flats_) {
            if (std::abs(z - height) < 1e-6) {
                forTrianglesBelow(faces_[f], kFar, true,
                                  [&](const std::vector<Vec3>& piece) { addFlat(out, piece); });
            }
        }
        return geom2d::unite(out, {}, kClip);
    }

    /// The heights of the flats that look down, above the lowest point and below the jaw tops.
    std::vector<double> flatHeights() const {
        std::vector<double> out;
        for (const auto& [f, z] : flats_) {
            if (z < -1e-6 && z > bottom_ + 1e-6) {
                out.push_back(z);
            }
        }
        std::sort(out.begin(), out.end());
        out.erase(
            std::unique(out.begin(), out.end(), [](double a, double b) { return b - a < 1e-6; }),
            out.end());
        return out;
    }

private:
    /// The faces that look down without being flat, and the height each comes down to: its foot,
    /// or that of the walls under it, down to a flat or the end of the part.
    void findSlopes() {
        faces_ = cad::tessellateEachFace(part_, {0.002, 0.1});
        for (const cad::PlanarFace& f : cad::findPlanarFaces(part_)) {
            if (!f.facingUp) {
                flats_.emplace(static_cast<std::size_t>(f.face - 1), f.height);
            }
        }
        sloped_.assign(faces_.size(), false);
        for (std::size_t f = 0; f < faces_.size(); ++f) {
            for (std::size_t t = 0; t < faces_[f].triangles.size() && !sloped_[f]; ++t) {
                sloped_[f] = faces_[f].triangleNormal(t).z() < -1e-6 && !flats_.contains(f);
            }
        }
        foot_.assign(faces_.size(), std::numeric_limits<double>::quiet_NaN());
        for (std::size_t f = 0; f < faces_.size(); ++f) {
            if (sloped_[f] && faces_[f].bounds().min.z() < 0.0) {
                cancel_.throwIfCancelled();
                footOf(f);
            }
        }
    }

    double footOf(std::size_t f) {
        if (!std::isnan(foot_[f])) {
            return foot_[f];
        }
        const double low = faces_[f].bounds().min.z();
        double foot = low;
        for (const int e : cad::faceEdges(part_, static_cast<int>(f) + 1)) {
            if (cad::subShapeExtent(part_, cad::SubShapeType::Edge, e, Vec3::UnitZ()).first >
                low + kSame) {
                continue;
            }
            for (const int beside : cad::facesAround(part_, cad::SubShapeType::Edge, e)) {
                const auto g = static_cast<std::size_t>(beside - 1);
                if (const auto flat = flats_.find(g); flat != flats_.end()) {
                    if (std::abs(flat->second - low) <= kSame) {
                        return foot_[f] = low;
                    }
                } else if (g != f && faces_[g].bounds().min.z() < low - kSame) {
                    foot = std::min(foot, footOf(g));
                }
            }
        }
        return foot_[f] = foot;
    }

    const cad::Model& part_;
    const CancelToken& cancel_;
    geom3d::Mesh mesh_;
    double bottom_ = 0.0;
    std::vector<double> heights_;
    std::vector<geom3d::Mesh> faces_;
    std::map<std::size_t, double> flats_; ///< Face (from 0) and height.
    std::vector<bool> sloped_;
    std::vector<double> foot_; ///< Of the sloped faces.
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

/// The loop without the specks fitting leaves at the end of an arc: a line shorter than a cutter
/// ever shows, taken into the line or arc beside it where that stays within the fit.
Polyline withoutSpecks(const Polyline& loop) {
    constexpr double kSpeck = 0.03; // [mm]
    std::vector<geom2d::Vertex> v = loop.vertices();
    // The line or arc from `a` through `middle` to `b`, for the segments from `i` on, if it fits.
    const auto joined = [&](std::size_t i) -> std::optional<double> {
        const geom2d::Vertex& a = v[i];
        const geom2d::Vertex& corner = v[(i + 1) % v.size()];
        const Vec2& b = v[(i + 2) % v.size()].p;
        const bool first = std::abs(a.bulge) > 1e-9;
        const auto arc = first ? geom2d::arcFromBulge(a.p, corner.p, a.bulge)
                               : geom2d::arcFromBulge(corner.p, b, corner.bulge);
        double bulge = 0.0;
        if (arc) {
            const Vec2 u = a.p - arc->pointAt(0.5);
            const Vec2 w = b - arc->pointAt(0.5);
            const double angle = std::atan2(std::abs(u.x() * w.y() - u.y() * w.x()), u.dot(w));
            bulge = std::copysign(std::tan(0.5 * (std::numbers::pi - angle)), arc->sweep);
        }
        const Polyline one({{a.p, bulge}, {b, 0.0}}, false);
        const Polyline two({a, corner, {b, 0.0}}, false);
        for (const Vec2& p : two.discretize(kChord)) {
            if (geom2d::closestPoint(one, p).distance > 1.5 * kFit) {
                return std::nullopt;
            }
        }
        return bulge;
    };
    const auto isSpeck = [&](std::size_t i) {
        return std::abs(v[i].bulge) <= 1e-9 && (v[(i + 1) % v.size()].p - v[i].p).norm() < kSpeck;
    };
    for (std::size_t i = 0; i < v.size() && v.size() > 3;) {
        const std::size_t next = (i + 1) % v.size();
        if (isSpeck(i) || isSpeck(next)) {
            if (const auto bulge = joined(i)) {
                v[i].bulge = *bulge;
                v.erase(v.begin() + static_cast<std::ptrdiff_t>(next));
                i = 0;
                continue;
            }
        }
        ++i;
    }
    return {std::move(v), true};
}

/// The outline with its arcs found again.
Regions withArcs(const Regions& r) {
    Regions out;
    for (const Region& region : r) {
        // From its longest line on: an arc the loop starts in the middle of would be two.
        std::vector<Vec2> p = region.outer.discretize(kChord);
        std::size_t longest = 0;
        double length = 0.0;
        for (std::size_t i = 0; i < p.size(); ++i) {
            if (const double l = (p[(i + 1) % p.size()] - p[i]).norm(); l > length) {
                length = l;
                longest = i;
            }
        }
        std::rotate(p.begin(), p.begin() + static_cast<std::ptrdiff_t>(longest), p.end());
        out.push_back({withoutSpecks(geom2d::fitArcs(p, true, kFit)), {}});
    }
    return out;
}

/// The part of a closed loop from one of its points on to another, without the last point.
void addAlong(std::vector<geom2d::Vertex>& out, const Polyline& loop, const geom2d::ClosestPoint& a,
              const geom2d::ClosestPoint& b) {
    const auto& v = loop.vertices();
    const auto piece = [&](std::size_t i, double from, double to) {
        return geom2d::bulgeFromSweep(4.0 * std::atan(v[i].bulge) * (to - from));
    };
    if (a.segment == b.segment && b.t > a.t) {
        out.push_back({a.point, piece(a.segment, a.t, b.t)});
        return;
    }
    if (a.t < 1.0) {
        out.push_back({a.point, piece(a.segment, a.t, 1.0)});
    }
    for (std::size_t i = (a.segment + 1) % v.size(); i != b.segment; i = (i + 1) % v.size()) {
        out.push_back(v[i]);
    }
    if (b.t > 0.0) {
        out.push_back({v[b.segment].p, piece(b.segment, 0.0, b.t)});
    }
}

/// The outline of a lower pocket with its arcs found again. Where it runs along the pocket above it
/// takes that one's lines and arcs, so that one wall goes down past both: two walls a hair apart
/// leave needles.
Regions alongUpper(const Regions& lower, const Regions& upper) {
    const auto nearest = [&](const Vec2& p) {
        std::pair<std::size_t, geom2d::ClosestPoint> best;
        best.second.distance = std::numeric_limits<double>::infinity();
        for (std::size_t k = 0; k < upper.size(); ++k) {
            if (const auto c = geom2d::closestPoint(upper[k].outer, p);
                c.distance < best.second.distance) {
                best = {k, c};
            }
        }
        // At the end of a line or arc: that corner itself.
        auto& [k, c] = best;
        const auto& v = upper[k].outer.vertices();
        for (const double end : {0.0, 1.0}) {
            const Vec2& corner = v[(c.segment + (end > 0.0 ? 1 : 0)) % v.size()].p;
            if ((corner - c.point).norm() < kSame) {
                c.point = corner;
                c.t = end;
                break;
            }
        }
        return best;
    };
    Regions out;
    for (const Region& region : lower) {
        // With the upper one's corners in it: a line may run along that one for part of its length.
        std::vector<Vec2> p = region.outer.discretize(kChord);
        for (const Region& over : upper) {
            for (const geom2d::Vertex& corner : over.outer.vertices()) {
                const auto c = geom2d::closestPoint(Polyline::fromPoints(p, true), corner.p);
                if (c.distance <= kSame && (c.point - p[c.segment]).norm() > kSame &&
                    (c.point - p[(c.segment + 1) % p.size()]).norm() > kSame) {
                    p.insert(p.begin() + static_cast<std::ptrdiff_t>(c.segment + 1), c.point);
                }
            }
        }
        const std::size_t n = p.size();
        std::vector<std::pair<std::size_t, geom2d::ClosestPoint>> at;
        for (const Vec2& q : p) {
            at.push_back(nearest(q));
        }
        // Whether each point's segment to the next runs along the upper one, and no detour of it.
        std::vector<bool> on(n);
        for (std::size_t i = 0; i < n; ++i) {
            const auto& [loop, a] = at[i];
            const auto& [other, b] = at[(i + 1) % n];
            on[i] = loop == other && a.distance <= kSame && b.distance <= kSame;
            if (on[i] && (a.point - b.point).norm() > 1e-9) {
                std::vector<geom2d::Vertex> along;
                addAlong(along, upper[loop].outer, a, b);
                along.push_back({b.point, 0.0});
                on[i] = Polyline(std::move(along), false).length() <
                        (p[(i + 1) % n] - p[i]).norm() + 4.0 * kSame;
            }
        }
        // An arc that runs into the upper one is near it before it ends: off it up to where they
        // are as near as they get.
        const std::vector<bool> runs = on;
        const auto trim = [&](std::size_t from, bool forward) {
            const auto step = [&](std::size_t k) {
                return forward ? (k + 1) % n : (k + n - 1) % n;
            };
            // The points of the run, as far as they may be moved.
            std::vector<std::size_t> points{from};
            for (std::size_t k = from; points.size() < n; k = step(k)) {
                if (!runs[forward ? k : step(k)] || (p[step(k)] - p[from]).norm() > kMeet) {
                    break;
                }
                points.push_back(step(k));
            }
            double least = kSame;
            for (const std::size_t k : points) {
                least = std::min(least, at[k].second.distance);
            }
            for (std::size_t k = 0; at[points[k]].second.distance > least + kChord; ++k) {
                on[forward ? points[k] : points[k + 1]] = false;
            }
        };
        for (std::size_t i = 0; i < n; ++i) {
            if (runs[i] != runs[(i + n - 1) % n]) {
                trim(i, runs[i]);
            }
        }
        const auto first = std::find(on.begin(), on.end(), false);
        if (first == on.end()) {
            out.push_back(upper[at[0].first]);
            continue;
        }
        // Runs on and off it, from the start of one that is off.
        std::size_t start = static_cast<std::size_t>(first - on.begin());
        while (!on[(start + n - 1) % n] && (start + n - 1) % n != 0) {
            start = (start + n - 1) % n;
        }
        std::vector<geom2d::Vertex> v;
        for (std::size_t done = 0; done < n;) {
            const std::size_t i = (start + done) % n;
            std::size_t length = 1;
            while (done + length < n && on[(i + length) % n] == on[i]) {
                ++length;
            }
            const std::size_t j = (i + length) % n;
            if (on[i]) {
                if ((at[i].second.point - at[j].second.point).norm() > 1e-9) {
                    addAlong(v, upper[at[i].first].outer, at[i].second, at[j].second);
                }
            } else {
                std::vector<Vec2> points;
                for (std::size_t k = 0; k <= length; ++k) {
                    points.push_back(p[(i + k) % n]);
                }
                // The ends where it leaves the upper one and comes back to it.
                if (on[(i + n - 1) % n]) {
                    points.front() = at[i].second.point;
                }
                if (on[j]) {
                    points.back() = at[j].second.point;
                }
                const Polyline fitted = geom2d::fitArcs(points, false, kFit);
                v.insert(v.end(), fitted.vertices().begin(), fitted.vertices().end() - 1);
            }
            done += length;
        }
        out.push_back({withoutSpecks(Polyline(std::move(v), true)), {}});
    }
    return out;
}

/// A lower pocket, straight past the narrow notches in the part's underside that it would leave
/// jaw standing in. `whole` is the pocket at the jaw tops: a slot that goes all the way up is not
/// in it, and stays. `box` is what both are cut out of.
Regions pastNotches(const Regions& lower, const Regions& whole, const Regions& box) {
    const Regions jaw = geom2d::subtract(box, lower, kClip);
    const Regions wide =
        geom2d::offset(geom2d::offset(jaw, -kNotch / 2.0, kClip), kNotch / 2.0,
                       geom2d::ClipOptions{kChord, geom2d::JoinStyle::Miter, 10.0});
    Regions out = lower;
    for (const Region& r : geom2d::intersect(geom2d::subtract(jaw, wide, kClip), whole, kClip)) {
        if (isArea({r})) {
            out.push_back(r);
        }
    }
    return out.size() == lower.size() ? lower : filled(geom2d::unite(out, {}, kClip));
}

/// The pocket with its upright inside corners relieved for a cutter of radius `r`: it runs on into
/// each corner until its edge is at the corner's tip, and whatever is too narrow for the cutter is
/// widened to it. `pocket` runs far enough over the gap (`open`) for the cutter to stand there.
/// Nullopt when a corner cannot be made so.
/// With `only`, just the places it takes; `tips` gets each corner's.
std::optional<Regions> relieved(const Regions& pocket, double r, double open, double side,
                                const CancelToken& cancel, std::vector<Vec2>* tips = nullptr,
                                const std::function<bool(const Vec2&)>& only = {}) {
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
                if (only && !only(p)) {
                    continue;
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
        if (tips) {
            tips->push_back(tip);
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
    std::vector<Regions> areas; ///< The clearance larger.
    std::vector<Regions> sizes; ///< The part's own.
};

/// A stop's upright piece of the part: the line it is seen from above, and the way it faces.
struct StopLine {
    Vec2 a, b;
    Vec2 out;
    std::vector<Vec3> piece; ///< All of it.
    /// It looks at the other jaw, and this one stays solid behind it (SoftJawStop::keepSolid).
    bool solid = false;
};
struct StopFace {
    int face = 0; ///< Of the part (1-based).
    std::vector<StopLine> lines;
};

/// What an upright face of the part has below the jaw tops.
std::vector<StopLine> linesOf(const geom3d::Mesh& mesh) {
    std::vector<StopLine> lines;
    for (std::size_t t = 0; t < mesh.triangles.size(); ++t) {
        const Vec2 n = mesh.triangleNormal(t).head<2>().normalized();
        const Vec2 across(-n.y(), n.x());
        geom3d::Mesh one;
        for (const auto v : mesh.triangles[t]) {
            one.vertices.push_back(mesh.vertices[v]);
        }
        one.triangles.push_back({0, 1, 2});
        forTrianglesBelow(one, -kBeside, false, [&](const std::vector<Vec3>& piece) {
            StopLine line;
            line.out = n;
            line.piece = piece;
            double low = piece.front().z();
            double high = low;
            double from = std::numeric_limits<double>::infinity();
            double to = -from;
            for (const Vec3& p : piece) {
                const double at = across.dot(p.head<2>());
                if (at < from) {
                    from = at;
                    line.a = p.head<2>();
                }
                if (at > to) {
                    to = at;
                    line.b = p.head<2>();
                }
                low = std::min(low, p.z());
                high = std::max(high, p.z());
            }
            if (to - from > 1e-6 && high - low > 1e-6) {
                lines.push_back(line);
            }
        });
    }
    return lines;
}

bool isUpright(const geom3d::Mesh& mesh) {
    for (std::size_t t = 0; t < mesh.triangles.size(); ++t) {
        if (!(std::abs(mesh.triangleNormal(t).z()) < 1e-3)) {
            return false;
        }
    }
    return true;
}

/// The same by the surface: a freeform wall's triangles lean a little.
bool isUpright(const cad::Model& part, int face, const geom3d::Mesh& mesh) {
    return isUpright(mesh) || !cad::wallCourse(part, face, Vec3::UnitZ()).empty();
}

/// The stops below the jaw tops, in the order of SoftJawBlanks::stops. Refuses one that cannot set
/// the part along the jaws.
std::vector<StopFace> stopFaces(const Shadow& shadow, const std::vector<int>& stops) {
    std::vector<StopFace> out;
    for (const int face : stops) {
        const geom3d::Mesh& mesh = shadow.face(face);
        if (!isUpright(mesh)) {
            throw SoftJawStopError(
                fmt::format("Face {} cannot be a stop, because it is not upright in the vise: pick "
                            "an upright face of the part",
                            face),
                face);
        }
        std::vector<StopLine> lines = linesOf(mesh);
        const bool along = std::ranges::any_of(
            lines, [](const StopLine& line) { return std::abs(line.out.y()) > kAlong; });
        if (lines.empty()) {
            throw SoftJawStopError(
                fmt::format("Face {} cannot be a stop, because it is above the jaw tops: pick a "
                            "face that reaches below them",
                            face),
                face);
        }
        if (!along) {
            throw SoftJawStopError(
                fmt::format("Face {} cannot be a stop, because it faces straight across the jaws, "
                            "where the vise already sets the part: pick a face at the part's end",
                            face),
                face);
        }
        out.push_back({face, std::move(lines)});
    }
    return out;
}

double distanceTo(const std::vector<StopLine>& lines, const Vec2& p) {
    double nearest = std::numeric_limits<double>::infinity();
    for (const StopLine& line : lines) {
        const Vec2 along = line.b - line.a;
        const double t = std::clamp((p - line.a).dot(along) / along.squaredNorm(), 0.0, 1.0);
        nearest = std::min(nearest, (line.a + t * along - p).norm());
    }
    return nearest;
}

/// An upright corner of the part: an edge two walls meet at, or a round between them.
struct Corner {
    cad::SubShapeType type = cad::SubShapeType::Edge;
    int index = 0;          ///< In the part (1-based).
    Vec2 at = Vec2::Zero(); ///< An edge's place; the middle of a round.
    std::vector<StopLine> round;
    std::vector<int> faces; ///< The walls beside it.
    std::vector<Vec2> outs; ///< An edge's: the way each of them faces there.
    /// The part goes in there, and the jaw has a point.
    bool inside = false;

    double distance(const Vec2& p) const {
        return type == cad::SubShapeType::Edge ? (at - p).norm() : distanceTo(round, p);
    }
};

/// The corner at an upright edge of the part, by its two faces and what is seen of them from above.
/// Nullopt when one wall runs on into the other.
std::optional<Corner> edgeCorner(const cad::Model& part, int edge, const std::vector<int>& faces,
                                 const std::array<const geom3d::Mesh*, 2>& meshes,
                                 const std::array<const std::vector<StopLine>*, 2>& lines) {
    const Vec2 at = cad::subShapeGeometry(part, cad::SubShapeType::Edge, edge).point.head<2>();
    std::array<Vec2, 2> outs{Vec2::Zero(), Vec2::Zero()};
    for (std::size_t i = 0; i < 2; ++i) {
        double nearest = 1e-2;
        for (const StopLine& line : *lines[i]) {
            if (const double d = distanceTo({line}, at); d < nearest) {
                nearest = d;
                outs[i] = line.out;
            }
        }
    }
    if (!(outs[0].norm() > 0.5 && outs[1].norm() > 0.5 && outs[0].dot(outs[1]) < std::cos(0.15))) {
        return std::nullopt;
    }
    Corner corner{cad::SubShapeType::Edge, edge, at, {}, faces, {outs[0], outs[1]}, false};
    // Which way the one goes from the other. Only by a triangle with a side on this edge: above or
    // below it the face may go on past.
    const auto [low, high] =
        cad::subShapeExtent(part, cad::SubShapeType::Edge, edge, Vec3::UnitZ());
    for (std::size_t i = 0; i < 2; ++i) {
        const geom3d::Mesh& mesh = *meshes[i];
        for (const auto& triangle : mesh.triangles) {
            std::vector<double> on;
            Vec2 away = Vec2::Zero();
            for (const auto v : triangle) {
                const Vec3& p = mesh.vertices[v];
                if ((p.head<2>() - at).norm() < 1e-4 && p.z() > low - 1e-4 && p.z() < high + 1e-4) {
                    on.push_back(p.z());
                } else {
                    away = p.head<2>() - at;
                }
            }
            if (on.size() == 2 && std::abs(on[1] - on[0]) > 1e-6 && away.norm() > 1e-6) {
                corner.inside = away.normalized().dot(outs[1 - i]) > 1e-6;
                return corner;
            }
        }
    }
    return corner;
}

/// The part's corners below the jaw tops, one for those above each other.
class Corners {
public:
    explicit Corners(const cad::Model& part, const Shadow& shadow) {
        using T = cad::SubShapeType;
        using Kind = cad::SubShapeGeometry::Kind;
        const int faces = cad::subShapeCount(part, T::Face);
        for (int f = 0; f <= faces; ++f) {
            lines_.push_back(f > 0 && isUpright(part, f, shadow.face(f)) ? linesOf(shadow.face(f))
                                                                         : std::vector<StopLine>{});
        }
        std::map<int, std::vector<int>> beside; // a round's walls
        for (int e = 1; e <= cad::subShapeCount(part, T::Edge); ++e) {
            const auto g = cad::subShapeGeometry(part, T::Edge, e);
            if (g.kind != Kind::Line || std::abs(g.direction.z()) < 1.0 - 1e-9) {
                continue;
            }
            if (cad::subShapeExtent(part, T::Edge, e, Vec3::UnitZ()).first > -kBeside) {
                above_.insert({T::Edge, e});
                continue;
            }
            const std::vector<int> walls = cad::facesAround(part, T::Edge, e);
            if (walls.size() != 2 || walls[0] == walls[1]) {
                continue;
            }
            beside[walls[0]].push_back(walls[1]);
            beside[walls[1]].push_back(walls[0]);
            if (auto corner =
                    edgeCorner(part, e, walls, {&shadow.face(walls[0]), &shadow.face(walls[1])},
                               {&lines(walls[0]), &lines(walls[1])})) {
                add(std::move(*corner));
            }
        }
        for (int f = 1; f <= faces; ++f) {
            if (lines(f).empty()) {
                if (isUpright(part, f, shadow.face(f))) {
                    above_.insert({T::Face, f});
                }
                continue;
            }
            const auto g = cad::subShapeGeometry(part, T::Face, f);
            const StopLine& one = lines(f).front();
            if (g.kind != Kind::Cylinder ||
                (0.5 * (one.a + one.b) - g.point.head<2>()).dot(one.out) < 0.0) {
                continue; // or a hole, or an inside round
            }
            Vec2 middle = Vec2::Zero();
            for (const StopLine& line : lines(f)) {
                middle += line.out * (line.b - line.a).norm();
            }
            const Vec2 out = middle.norm() > 1e-6 ? Vec2(middle.normalized()) : Vec2(Vec2::UnitX());
            add({T::Face, f, g.point.head<2>() + g.radius * out, lines(f), beside[f], {}, false});
        }
    }

    const std::vector<StopLine>& lines(int face) const {
        return lines_.at(static_cast<std::size_t>(face));
    }
    int faces() const { return static_cast<int>(lines_.size()) - 1; }
    const Corner& operator[](std::size_t i) const { return all_[i]; }
    std::size_t size() const { return all_.size(); }

    /// The corner a place in the pocket's outline is of, `within` this far.
    std::optional<std::size_t> nearest(const Vec2& p, double within) const {
        constexpr double kRound = 0.01; // a round's ends are edges of the part too [mm]
        std::optional<std::size_t> found;
        double least = within;
        for (std::size_t i = 0; i < all_.size(); ++i) {
            const bool round = all_[i].type == cad::SubShapeType::Face;
            // One the part goes in at, above or below, is not what the pocket's corner is of.
            const double after = round ? kRound : all_[i].inside ? 1e-6 : 0.0;
            if (const double d = all_[i].distance(p) + after; d < least) {
                least = d;
                found = i;
            }
        }
        return found;
    }

    /// The corner that names a place at none, and is not one of `others`: where a wall ends at the
    /// line along which the jaw is cleared behind another one, the corner of the two; otherwise the
    /// closest one within 1 mm.
    std::optional<std::size_t> beside(const Vec2& p, double side, double within,
                                      const std::set<std::size_t>& others) const {
        constexpr double kReach = 1.0;   // [mm]
        const auto isHere = [&](int f) { // the wall, on the jaw's side
            return std::ranges::any_of(lines(f), [&](const StopLine& line) {
                return side * line.out.x() > 1e-3 && distanceTo({line}, p) < kReach;
            });
        };
        const auto isClearedAt = [&](int f) { // behind it, up to where it reaches along the jaw
            double low = std::numeric_limits<double>::infinity();
            double high = -low;
            for (const StopLine& line : lines(f)) {
                if (side * line.out.x() >= 0.0) {
                    return false;
                }
                low = std::min({low, line.a.y(), line.b.y()});
                high = std::max({high, line.a.y(), line.b.y()});
            }
            return std::min(std::abs(p.y() - low), std::abs(p.y() - high)) <= within;
        };
        std::optional<std::size_t> found;
        std::pair<bool, double> least{true, kReach};
        for (std::size_t i = 0; i < all_.size(); ++i) {
            const std::vector<int>& walls = all_[i].faces;
            const bool cleared =
                walls.size() == 2 && ((isHere(walls[0]) && isClearedAt(walls[1])) ||
                                      (isHere(walls[1]) && isClearedAt(walls[0])));
            const std::pair<bool, double> at{!cleared, all_[i].distance(p)};
            if (at < least && !others.contains(i)) {
                least = at;
                found = i;
            }
        }
        return found;
    }

    /// The two walls a place without a corner is at, on the side the jaw is on: walls that cross
    /// seen from above, one over the other.
    std::vector<int> wallsAt(const Vec2& p, double side) const {
        std::vector<int> out;
        Vec2 first = Vec2::Zero();
        for (int k = 0; k < 2; ++k) {
            double least = std::numeric_limits<double>::infinity();
            int face = 0;
            Vec2 way = Vec2::Zero();
            for (int f = 1; f <= faces(); ++f) {
                for (const StopLine& line : lines(f)) {
                    if (side * line.out.x() < -1e-3 ||
                        (k == 1 && (f == out[0] || first.dot(line.out) > std::cos(0.15)))) {
                        continue;
                    }
                    if (const double d = distanceTo({line}, p); d < least) {
                        least = d;
                        face = f;
                        way = line.out;
                    }
                }
            }
            if (face == 0) {
                break;
            }
            out.push_back(face);
            first = way;
        }
        return out;
    }

    /// The corner with this edge or round, or one above or below it.
    std::optional<std::size_t> find(cad::SubShapeType type, int index) const {
        const auto it = same_.find({type, index});
        return it == same_.end() ? std::nullopt : std::optional(it->second);
    }
    bool aboveJaws(cad::SubShapeType type, int index) const {
        return above_.contains({type, index});
    }

private:
    void add(Corner corner) {
        std::size_t i = 0;
        while (i < all_.size() && (all_[i].type != corner.type || all_[i].inside != corner.inside ||
                                   (all_[i].at - corner.at).norm() > 1e-3)) {
            ++i;
        }
        same_[{corner.type, corner.index}] = i;
        if (i == all_.size()) {
            all_.push_back(std::move(corner));
        }
    }

    std::vector<std::vector<StopLine>> lines_; ///< Of each upright face; the first is no face.
    std::vector<Corner> all_;
    std::map<std::pair<cad::SubShapeType, int>, std::size_t> same_;
    std::set<std::pair<cad::SubShapeType, int>> above_; ///< Upright, but over the jaw tops.
};

/// An upright face of the part seen from above, from end to end.
struct WallLine {
    struct At {
        Vec2 p;
        Vec2 out;
        double s = 0.0; ///< Along it [mm].
    };
    int face = 0;
    std::vector<At> at;
    bool closed = false; ///< All the way round.

    double length() const { return at.back().s; }
    /// The place `s` along it.
    At operator()(double s) const {
        const auto next = std::ranges::upper_bound(at, s, {}, &At::s);
        const std::size_t i =
            std::clamp<std::size_t>(static_cast<std::size_t>(next - at.begin()), 1, at.size() - 1);
        const At& a = at[i - 1];
        const At& b = at[i];
        const double t = (s - a.s) / (b.s - a.s);
        return {a.p + t * (b.p - a.p), ((1.0 - t) * a.out + t * b.out).normalized(), s};
    }
};

/// All of an upright face, starting at the end nearest `start`; one that goes all the way round
/// starts there, counter-clockwise from above.
WallLine wallLine(const cad::Model& part, int face, const geom3d::Mesh& mesh, const Vec2& start) {
    using Kind = cad::SubShapeGeometry::Kind;
    const cad::SubShapeGeometry g = cad::subShapeGeometry(part, cad::SubShapeType::Face, face);
    WallLine out;
    out.face = face;
    if (g.kind == Kind::Plane) {
        const Vec2 n = g.direction.head<2>().normalized();
        const Vec2 along(-n.y(), n.x());
        const auto [low, high] = std::ranges::minmax(
            mesh.vertices, {}, [&](const Vec3& v) { return along.dot(v.head<2>()); });
        out.at = {{low.head<2>(), n, 0.0}, {high.head<2>(), n, 0.0}};
    } else if (g.kind == Kind::Cylinder) {
        constexpr double kRound = 2.0 * std::numbers::pi;
        const Vec2 centre = g.point.head<2>();
        double outward = 0.0;
        std::vector<std::pair<double, double>> spans; // each triangle's angles, from and to
        for (std::size_t t = 0; t < mesh.triangles.size(); ++t) {
            const auto angle = [&](std::size_t i) {
                const Vec2 d = mesh.vertices[mesh.triangles[t][i]].head<2>() - centre;
                return std::atan2(d.y(), d.x());
            };
            const double first = angle(0);
            double low = 0.0;
            double high = 0.0;
            for (const std::size_t i : {1U, 2U}) {
                const double by = std::remainder(angle(i) - first, kRound);
                low = std::min(low, by);
                high = std::max(high, by);
            }
            if (high - low > 1e-9) {
                spans.emplace_back(first + low, first + high);
            }
            outward += mesh.triangleNormal(t).head<2>().dot(
                mesh.vertices[mesh.triangles[t][0]].head<2>() - centre);
        }
        // It is open from the one end no other triangle covers round to the start of one.
        const auto isCovered = [&](std::size_t of, double angle, double beside) {
            for (std::size_t k = 0; k < spans.size(); ++k) {
                double by = std::fmod(angle + beside - spans[k].first, kRound);
                by = by < 0.0 ? by + kRound : by;
                if (k != of && by < spans[k].second - spans[k].first) {
                    return true;
                }
            }
            return false;
        };
        double from = 0.0;
        std::optional<double> to;
        for (std::size_t k = 0; k < spans.size(); ++k) {
            if (!isCovered(k, spans[k].first, -1e-6)) {
                from = spans[k].first;
            }
            if (!isCovered(k, spans[k].second, 1e-6)) {
                to = spans[k].second;
            }
        }
        double sweep = to ? std::fmod(*to - from + kRound, kRound) : 0.0;
        out.closed = sweep == 0.0;
        if (out.closed) {
            const Vec2 d = start - centre;
            from = std::atan2(d.y(), d.x());
            sweep = kRound;
        }
        const int n = std::max(2, static_cast<int>(std::ceil(sweep / 0.02)));
        for (int i = 0; i <= n; ++i) {
            const double a = from + sweep * i / n;
            const Vec2 d(std::cos(a), std::sin(a));
            out.at.push_back({centre + g.radius * d, outward < 0.0 ? Vec2(-d) : d, 0.0});
        }
    } else if (const auto course = cad::wallCourse(part, face, Vec3::UnitZ()); course.size() > 1) {
        for (const auto& [p, n] : course) {
            out.at.push_back({p.head<2>(), n.head<2>().normalized(), 0.0});
        }
        out.closed = out.at.size() > 3 && (out.at.back().p - out.at.front().p).norm() < 1e-4;
        if (out.closed) {
            out.at.pop_back();
            double area = 0.0;
            for (std::size_t i = 0; i < out.at.size(); ++i) {
                const Vec2& a = out.at[i].p;
                const Vec2& b = out.at[(i + 1) % out.at.size()].p;
                area += a.x() * b.y() - a.y() * b.x();
            }
            if (area < 0.0) {
                std::ranges::reverse(out.at);
            }
            // From the place on it nearest the start.
            std::size_t after = 0;
            WallLine::At first = out.at.front();
            double least = (first.p - start).norm();
            for (std::size_t i = 0; i < out.at.size(); ++i) {
                const WallLine::At& a = out.at[i];
                const WallLine::At& b = out.at[(i + 1) % out.at.size()];
                const Vec2 e = b.p - a.p;
                const double t = std::clamp((start - a.p).dot(e) / e.squaredNorm(), 0.0, 1.0);
                if (const double d = (a.p + t * e - start).norm(); d < least) {
                    least = d;
                    after = i;
                    first = {a.p + t * e, ((1.0 - t) * a.out + t * b.out).normalized(), 0.0};
                }
            }
            std::rotate(out.at.begin(), out.at.begin() + static_cast<std::ptrdiff_t>(after) + 1,
                        out.at.end());
            std::erase_if(out.at,
                          [&](const WallLine::At& o) { return (o.p - first.p).norm() < 1e-6; });
            out.at.insert(out.at.begin(), first);
            out.at.push_back(first);
        }
    } else {
        // Its points one after another, on from either end to the one nearest.
        std::vector<WallLine::At> left;
        for (std::size_t t = 0; t < mesh.triangles.size(); ++t) {
            const Vec2 n = mesh.triangleNormal(t).head<2>().normalized();
            for (const auto v : mesh.triangles[t]) {
                const Vec2 p = mesh.vertices[v].head<2>();
                const auto had = std::ranges::find_if(
                    left, [&](const WallLine::At& o) { return (o.p - p).norm() < 1e-6; });
                if (had == left.end()) {
                    left.push_back({p, n, 0.0});
                } else {
                    had->out += n;
                }
            }
        }
        std::vector<WallLine::At> before; // on from the first one, the other way
        out.at.push_back(left.back());
        left.pop_back();
        while (!left.empty()) {
            const auto nearest = [&](const Vec2& p) {
                return std::ranges::min_element(
                    left, {}, [&](const WallLine::At& o) { return (o.p - p).norm(); });
            };
            const Vec2 first = before.empty() ? out.at.front().p : before.back().p;
            const auto a = nearest(first);
            const auto b = nearest(out.at.back().p);
            const bool ahead = (b->p - out.at.back().p).norm() <= (a->p - first).norm();
            const auto taken = ahead ? b : a;
            (ahead ? out.at : before).push_back(*taken);
            left.erase(taken);
        }
        std::ranges::reverse(before);
        out.at.insert(out.at.begin(), before.begin(), before.end());
        for (WallLine::At& at : out.at) {
            at.out.normalize();
        }
    }
    if (!out.closed && (out.at.back().p - start).norm() < (out.at.front().p - start).norm()) {
        std::ranges::reverse(out.at);
    }
    for (std::size_t i = 1; i < out.at.size(); ++i) {
        const double chord = (out.at[i].p - out.at[i - 1].p).norm();
        out.at[i].s = out.at[i - 1].s +
                      (g.kind == Kind::Cylinder
                           ? 2.0 * g.radius * std::asin(std::min(1.0, chord / (2.0 * g.radius)))
                           : chord);
    }
    return out;
}

/// How one jaw is cut.
struct SoftJawCut {
    double side = -1.0; ///< -1: the first jaw.
    double gap = 0.0;
    double clearance = 0.0;
    double relief = 0.0;
    std::vector<StopFace> stops; ///< Of the fixed jaw.
    /// A flat jaw, and from where to where it is along Y.
    bool flat = false;
    double yFrom = 0.0;
    double yTo = 0.0;
    /// The flat wall is off the part by the clearance along X, not all round.
    bool alongX = false;
    /// Faces without a stop that it stays solid behind.
    std::vector<StopLine> solid;
    /// The corners relieved otherwise than `relief` says.
    struct Changed {
        std::size_t corner = 0;
        double size = 0.0;
        int into = 0;
    };
    std::vector<Changed> changed;
    /// Points of the jaw cut off straight, `size` along each wall.
    std::vector<Changed> points;
    /// Walls cut deeper from one place along them to another.
    struct Wall {
        std::size_t index = 0; ///< In SoftJawBlanks::walls.
        double depth = 0.0;
        double from = 0.0;
        double to = 0.0;
        WallLine line;
    };
    std::vector<Wall> walls;
    std::shared_ptr<const Corners> corners; ///< Of the part, when needed.

    double open() const { return side * gap / 2.0; }
    double largestRelief() const {
        double most = relief;
        for (const Changed& c : changed) {
            most = std::max(most, c.size);
        }
        return most;
    }
    bool isRelieved() const { return largestRelief() > 0.0 || !points.empty() || !walls.empty(); }
    bool isChanged() const { return !changed.empty() || !points.empty() || !walls.empty(); }
    SoftJawCut withoutChanges() const {
        SoftJawCut out = *this;
        out.changed.clear();
        out.points.clear();
        out.walls.clear();
        return out;
    }
    SoftJawCut withoutRelief() const {
        SoftJawCut out = withoutChanges();
        out.relief = 0.0;
        return out;
    }
};

/// A corner relieved in one pocket.
struct FoundCorner {
    Vec2 tip;
    std::optional<std::size_t> corner; ///< Of the part.
    bool beside = false;               ///< Not at that corner (Corners::beside).
};

/// How far beyond a stop's line the clearance can have opened the pocket.
double beyondStop(const SoftJawCut& jaw) {
    return 2.0 * jaw.clearance + kSame;
}

/// The strip from `a` to `b` and `deep` on along `way`.
Region strip(const Vec2& a, const Vec2& b, const Vec2& way) {
    Polyline q = Polyline::fromPoints({a, b, b + way, a + way}, true);
    if (!q.isCounterClockwise()) {
        q.reverse();
    }
    return Region{std::move(q), {}};
}

/// sweptToGap without what it clears behind an overhang where the jaw stays solid: all of a spot
/// that such a stop is on, outside the part's whole outline `whole`: a recess in the underside may
/// open into it, and no jaw goes in there.
Regions clearedToGap(const Regions& r, const Regions& whole, double to, const SoftJawCut& jaw) {
    const Regions all = sweptToGap(r, to, jaw.side);
    Regions at;
    for (const StopFace& stop : jaw.stops) {
        for (const StopLine& line : stop.lines) {
            if (line.solid) {
                at.push_back(strip(line.a, line.b, beyondStop(jaw) * line.out));
            }
        }
    }
    for (const StopLine& line : jaw.solid) {
        at.push_back(strip(line.a, line.b, beyondStop(jaw) * line.out));
    }
    if (at.empty()) {
        return all;
    }
    at = geom2d::unite(at, {}, kClip);
    Regions out = r;
    for (Region& spot : geom2d::subtract(all, r, kClip)) {
        if (geom2d::totalArea(geom2d::intersect({spot}, at, kClip)) <= 1e-7) {
            out.push_back(std::move(spot));
        } else {
            std::ranges::move(geom2d::intersect({spot}, whole, kClip), std::back_inserter(out));
        }
    }
    return filled(geom2d::unite(out, {}, kClip));
}

/// Everywhere the part is as the jaw comes in by `in` to hold it.
Regions movedThrough(const Regions& size, const Vec2& in) {
    Regions out = size;
    for (const Region& r : size) {
        const std::vector<Vec2> p = r.outer.discretize(kChord);
        for (std::size_t i = 0; i < p.size(); ++i) {
            const Vec2& a = p[i];
            const Vec2& b = p[(i + 1) % p.size()];
            if (std::abs(a.y() - b.y()) > 1e-9) {
                out.push_back(strip(a, b, in));
            }
        }
    }
    return filled(geom2d::unite(out, {}, kClip));
}

/// The pocket with the jaw up against the part at the stops: without what the clearance opens
/// beyond them. `size` is the part's own outline there, and `to` as in sweptToGap. The jaw comes in
/// by the clearance to hold the part, so the part is that much further in it than when it is cut.
/// Behind an overhang that takes it off the wall, which so has the part's size where it is cut.
Regions againstStops(const Regions& pocket, const Regions& size, const Regions& whole,
                     const SoftJawCut& jaw, double to) {
    if (jaw.stops.empty() || !(jaw.clearance > 0.0) || pocket.empty()) {
        return pocket;
    }
    const Vec2 in(jaw.side * jaw.clearance, 0.0);
    Regions held = size;
    for (Region& r : held) {
        std::vector<geom2d::Vertex> v = r.outer.vertices();
        for (geom2d::Vertex& p : v) {
            p.p += in;
        }
        r.outer = Polyline(std::move(v), true);
        r.holes.clear();
    }
    const bool solid = std::ranges::any_of(jaw.stops, [](const StopFace& stop) {
        return std::ranges::any_of(stop.lines, &StopLine::solid);
    });
    const Regions beyond = geom2d::subtract(
        pocket,
        solid ? clearedToGap(movedThrough(size, in), movedThrough(whole, in), to, jaw)
              : sweptToGap(held, to, jaw.side),
        kClip);
    // Beyond each line of the stop, as far as the clearance reaches; on past its ends too, until
    // the wall runs into the one beside it, or it would have a notch there.
    const double deep = beyondStop(jaw);
    Regions at;
    Regions along;
    for (const StopFace& face : jaw.stops) {
        for (const StopLine& line : face.lines) {
            const Vec2 t = (line.b - line.a).normalized();
            const Vec2 a = line.solid ? line.a : Vec2(line.a + in);
            const Vec2 b = line.solid ? line.b : Vec2(line.b + in);
            at.push_back(strip(a, b, deep * line.out));
            along.push_back(strip(a - kFar * t, b + kFar * t, deep * line.out));
        }
    }
    at = geom2d::unite(at, {}, kClip);
    Regions taken;
    for (const Region& piece : geom2d::intersect(beyond, geom2d::unite(along, {}, kClip), kClip)) {
        if (geom2d::totalArea(geom2d::intersect({piece}, at, kClip)) > 1e-7) {
            taken.push_back(piece);
        }
    }
    if (taken.empty()) {
        return pocket;
    }
    // Where the stop turns to face across the jaws there is no clearance to take, and the two
    // outlines leave slivers on either side of the wall that would fold it.
    const geom2d::ClipOptions sharp{kChord, geom2d::JoinStyle::Miter, 10.0};
    const Regions left = geom2d::offset(
        geom2d::offset(geom2d::subtract(pocket, taken, kClip), -kFit, sharp), 2.0 * kFit, sharp);
    return filled(geom2d::offset(left, -kFit, sharp));
}

/// A pocket's corner at `tip` relieved into one wall only, for a cutter of radius `r`: the cutter
/// goes along the other wall until level with the corner. Nullopt when the walls there are not the
/// ones asked for.
std::optional<Regions> intoOneWall(const Regions& pocket, const Vec2& tip, double r,
                                   const std::vector<int>& walls, int into, const Corners& corners,
                                   double within, bool beside) {
    constexpr double kShort = 0.03; // [mm]
    const Regions loops = withArcs(pocket);
    const Polyline* loop = nullptr;
    geom2d::ClosestPoint c;
    c.distance = kMeet;
    for (const Region& region : loops) {
        if (const auto at = geom2d::closestPoint(region.outer, tip); at.distance < c.distance) {
            c = at;
            loop = &region.outer;
        }
    }
    if (!loop) {
        return std::nullopt;
    }
    const auto& v = loop->vertices();
    const std::size_t n = v.size();
    const auto arcOf = [&](std::size_t i) {
        return std::abs(v[i].bulge) > 1e-9
                   ? geom2d::arcFromBulge(v[i].p, v[(i + 1) % n].p, v[i].bulge)
                   : std::nullopt;
    };
    // From the corner's rounding, tighter than the cutter, to where each wall starts.
    const auto isWall = [&](std::size_t i) {
        const auto arc = arcOf(i);
        return (v[(i + 1) % n].p - v[i].p).norm() > kShort &&
               !(arc && v[i].bulge > 0.0 && arc->radius < r - kSame);
    };
    struct Wall {
        std::size_t segment = 0;
        Vec2 start;  ///< At the corner.
        Vec2 inward; ///< Square to it there, into the pocket.
        Vec2 on;     ///< A little way along it.
    };
    const auto wallOf = [&](bool forward) -> std::optional<Wall> {
        std::size_t i = c.segment;
        const Vec2 end = v[(forward ? i + 1 : i) % n].p;
        if ((end - c.point).norm() < kShort) {
            i = (i + (forward ? 1 : n - 1)) % n;
        }
        for (std::size_t k = 0; k < n; ++k, i = (i + (forward ? 1 : n - 1)) % n) {
            if (!isWall(i)) {
                continue;
            }
            const Vec2 a = v[i].p;
            const Vec2 b = v[(i + 1) % n].p;
            const double part = std::min(0.5, 0.25 / (b - a).norm());
            Wall w{i, forward ? a : b, Vec2::Zero(), Vec2::Zero()};
            const auto arc = arcOf(i);
            Vec2 way = (b - a).normalized();
            if (arc) {
                const Vec2 out = (w.start - arc->center).normalized();
                way = std::copysign(1.0, arc->sweep) * Vec2(-out.y(), out.x());
                w.on = arc->pointAt(forward ? part : 1.0 - part);
            } else {
                w.on = a + (b - a) * (forward ? part : 1.0 - part);
            }
            w.inward = Vec2(-way.y(), way.x()); // the loop has the pocket on its left
            return w;
        }
        return std::nullopt;
    };
    const auto before = wallOf(false);
    const auto after = wallOf(true);
    if (!before || !after || before->segment == after->segment) {
        return std::nullopt;
    }
    // The wall along each face; the other one may be where the jaw is cleared to pull back.
    const auto along = [&](const Wall& w, int face) {
        double most = -1.0;
        for (const StopLine& line : corners.lines(face)) {
            if (distanceTo({line}, w.on) <= within) {
                most = std::max(most, -line.out.dot(w.inward));
            }
        }
        return most;
    };
    const Wall* kept = nullptr;
    std::vector<int> faces{into}; // which may be above or below the walls listed
    if (std::ranges::find(walls, into) != walls.end()) {
        faces.insert(faces.end(), walls.begin(), walls.end());
    }
    for (const int face : faces) {
        if (kept) {
            break;
        }
        const double b = along(*before, face);
        const double a = along(*after, face);
        if (std::max(a, b) < 0.95 || std::abs(a - b) < 1e-3) {
            continue;
        }
        const bool isAfter = a > b;
        kept = (isAfter == (face == into)) ? &*before : &*after;
    }
    if (!kept && beside && walls.size() == 2 && std::ranges::find(walls, into) != walls.end()) {
        // The walls are not along the faces there: the one closer to each.
        const auto off = [&](const Wall& w, int face) {
            return distanceTo(corners.lines(face), w.on);
        };
        const int other = walls[into == walls[0] ? 1 : 0];
        kept = off(*before, into) + off(*after, other) < off(*after, into) + off(*before, other)
                   ? &*after
                   : &*before;
    }
    if (!kept) {
        return std::nullopt;
    }
    const Vec2 to = kept->start + r * kept->inward;
    std::optional<Vec2> from;
    double nearest = std::numeric_limits<double>::infinity();
    for (const Region& region : geom2d::offset(pocket, -r, kClip)) {
        if (const auto at = geom2d::closestPoint(region.outer, to); at.distance < nearest) {
            nearest = at.distance;
            from = at.point;
        }
    }
    if (!from) {
        return std::nullopt;
    }
    if (nearest < 1e-6) {
        return pocket;
    }
    return filled(geom2d::unite(pocket, geom2d::sweep({{*from, to}}, r, kClip), kClip));
}

/// The corners of a pocket that a cutter of radius `r` does not reach into.
std::vector<FoundCorner> cornersIn(const Regions& pocket, double r, const SoftJawCut& jaw,
                                   const std::vector<Vec2>& tips) {
    constexpr double kShort = 5e-3; // as in relieved
    const double within = 4.0 * jaw.clearance + 0.05;
    const double open = jaw.open();
    const Regions centres = geom2d::offset(pocket, kShort - r, kClip);
    std::map<std::size_t, std::pair<double, Vec2>> furthest;
    const Regions reach = geom2d::offset(centres, r - kShort + kSame, kClip);
    for (const Region& left : geom2d::subtract(pocket, reach, kClip)) {
        struct Point {
            Vec2 p;
            std::optional<std::size_t> corner;
            double nearest;
        };
        std::vector<Point> points;
        for (const Vec2& p : left.outer.discretize(kChord)) {
            Point at{p,
                     jaw.side * (p.x() - open) < 1e-3 ? std::nullopt
                                                      : jaw.corners->nearest(p, within),
                     std::numeric_limits<double>::infinity()};
            for (const Region& c : centres) {
                at.nearest = std::min(at.nearest, geom2d::closestPoint(c.outer, p).distance);
            }
            points.push_back(at);
        }
        std::map<std::size_t, std::size_t> here;
        for (std::size_t i = 0; i < points.size(); ++i) {
            if (points[i].corner && points[i].nearest > r + 2.0 * kSame) {
                const auto [it, added] = here.try_emplace(*points[i].corner, i);
                if (!added && points[i].nearest > points[it->second].nearest) {
                    it->second = i;
                }
            }
        }
        for (const auto& [corner, i] : here) {
            // A wide round that goes up to a corner is out of reach only near that corner.
            const auto isOf = [&, of = corner, least = points[i].nearest](std::size_t k) {
                const Point& beside = points[k % points.size()];
                return beside.corner && *beside.corner != of && beside.nearest > least;
            };
            if (isOf(i + 1) || isOf(i + points.size() - 1)) {
                continue;
            }
            const auto [it, added] = furthest.try_emplace(corner, points[i].nearest, points[i].p);
            if (!added && points[i].nearest > it->second.first) {
                it->second = {points[i].nearest, points[i].p};
            }
        }
    }
    std::vector<FoundCorner> out;
    for (const auto& [corner, at] : furthest) {
        out.push_back({at.second, corner});
    }
    // Where the part has no corner, unless it is what is left between two that are near.
    std::set<std::size_t> taken;
    for (const FoundCorner& f : out) {
        taken.insert(*f.corner);
    }
    const std::size_t known = out.size();
    for (const Vec2& tip : tips) {
        if (!jaw.corners->nearest(tip, within) &&
            std::none_of(out.begin(), out.begin() + static_cast<std::ptrdiff_t>(known),
                         [&](const FoundCorner& f) { return (f.tip - tip).norm() < 2.0 * r; })) {
            const auto corner = jaw.corners->beside(tip, jaw.side, within, taken);
            if (corner) {
                taken.insert(*corner);
            }
            out.push_back({tip, corner, corner.has_value()});
        }
    }
    return out;
}

/// Whether some of the pocket that a cutter of radius `r` does not reach is at none of `corners`.
bool isShortElsewhere(const Regions& pocket, double r, const SoftJawCut& jaw,
                      const std::vector<Vec2>& corners) {
    constexpr double kShort = 5e-3; // as in relieved
    const Regions centres = geom2d::offset(pocket, kShort - r, kClip);
    const Regions reach = geom2d::offset(centres, r - kShort + kSame, kClip);
    return std::ranges::any_of(geom2d::subtract(pocket, reach, kClip), [&](const Region& left) {
        const auto isShort = [&](const Vec2& p) {
            return jaw.side * (p.x() - jaw.open()) >= 1e-3 &&
                   std::ranges::all_of(centres, [&](const Region& c) {
                       return geom2d::closestPoint(c.outer, p).distance > r + 2.0 * kSame;
                   });
        };
        return std::ranges::none_of(corners,
                                    [&](const Vec2& at) {
                                        return geom2d::closestPoint(left.outer, at).distance < 1e-3;
                                    }) &&
               std::ranges::any_of(left.outer.discretize(kChord), isShort);
    });
}

/// The points and walls (SoftJawCut) that some pocket has.
struct Placed {
    std::set<std::size_t> points; ///< By their corner.
    std::set<std::size_t> beside; ///< Changed corners relieved beside where they are.
    std::set<std::size_t> walls;  ///< By SoftJawBlanks::walls.
    std::set<std::size_t> cut;    ///< Those of `walls` that take something off the jaw.
};

/// The pocket with each corner relieved as set, where it is; `found` gets those relieved, and the
/// changed ones that are sharp.
std::optional<Regions> relievedAsSet(const Regions& pocket, const SoftJawCut& jaw,
                                     const CancelToken& cancel, std::vector<FoundCorner>* found,
                                     Placed* placed) {
    const double open = jaw.open();
    if (jaw.changed.empty() && !found) {
        return relieved(pocket, jaw.relief / 2.0, open, jaw.side, cancel);
    }
    std::vector<double> sizes;
    if (jaw.relief > 0.0) {
        sizes.push_back(jaw.relief);
    }
    // A size of a corner that is not in this pocket may not fit in it.
    const auto isHere = [&](const SoftJawCut::Changed& c) {
        const double within = 4.0 * jaw.clearance + 1.05; // Corners::beside
        const Vec2& at = (*jaw.corners)[c.corner].at;
        return jaw.side * (at.x() - open) > -within &&
               std::ranges::any_of(pocket, [&](const Region& r) {
                   return r.contains(at) || geom2d::closestPoint(r.outer, at).distance < within;
               });
    };
    for (const SoftJawCut::Changed& c : jaw.changed) {
        if (c.size > 0.0 && std::ranges::find(sizes, c.size) == sizes.end() && isHere(c)) {
            sizes.push_back(c.size);
        }
    }
    Regions out = pocket;
    for (const double size : sizes) {
        const double r = size / 2.0;
        std::vector<Vec2> tips;
        const auto all = relieved(pocket, r, open, jaw.side, cancel, &tips);
        if (!all && jaw.changed.empty()) {
            return std::nullopt;
        }
        const std::vector<FoundCorner> corners = cornersIn(pocket, r, jaw, tips);
        std::vector<bool> take;
        for (const FoundCorner& f : corners) {
            const auto own = std::ranges::find_if(
                jaw.changed, [&](const SoftJawCut::Changed& c) { return f.corner == c.corner; });
            const bool changed = own != jaw.changed.end();
            const bool mine = changed ? own->size == size : size == jaw.relief;
            if (found && (mine || (changed && own->size == 0.0 && size == jaw.relief))) {
                found->push_back(f);
            }
            take.push_back(mine);
            if (placed && changed && f.beside) {
                placed->beside.insert(*f.corner);
            }
            if (mine && changed && own->into > 0) {
                const Corner& corner = (*jaw.corners)[*f.corner];
                if (const auto one =
                        intoOneWall(pocket, f.tip, r, corner.faces, own->into, *jaw.corners,
                                    2.0 * jaw.clearance + 0.02, f.beside)) {
                    out = geom2d::unite(out, *one, kClip);
                    take.back() = false;
                } else if (!found) {
                    throw userError(
                        fmt::format("the corner relief at {} {} cannot be cut into "
                                    "Face {} only",
                                    corner.type == cad::SubShapeType::Edge ? "Edge" : "Face",
                                    corner.index, own->into));
                }
            }
        }
        if (!all && size == jaw.relief) {
            // It does not fit everywhere: only corners with their own size may be short of it.
            std::vector<Vec2> known;
            for (const FoundCorner& f : corners) {
                known.push_back(f.tip);
            }
            if (isShortElsewhere(pocket, r, jaw, known)) {
                return std::nullopt;
            }
        }
        if (std::ranges::all_of(take, std::identity())) {
            if (!all && !take.empty()) {
                return std::nullopt;
            }
            out = all ? geom2d::unite(out, *all, kClip) : out;
        } else if (std::ranges::any_of(take, std::identity())) {
            const auto some =
                relieved(pocket, r, open, jaw.side, cancel, nullptr, [&](const Vec2& p) {
                    const auto nearest = std::ranges::min_element(
                        corners, {}, [&](const FoundCorner& f) { return (f.tip - p).norm(); });
                    return static_cast<bool>(
                        take[static_cast<std::size_t>(nearest - corners.begin())]);
                });
            if (!some) {
                return std::nullopt;
            }
            out = geom2d::unite(out, *some, kClip);
        }
    }
    return filled(out);
}

/// A jaw's point at a corner of the part, `size` along each wall from its tip, cut off straight.
/// Empty where this pocket has none.
Regions pointCut(const Regions& pocket, const SoftJawCut& jaw, const Corner& corner, double size) {
    constexpr double kBesides = 0.03; // each side of the tip, to see it turn [mm]
    const double within = 4.0 * jaw.clearance + 0.05;
    std::vector<Vec2> loop;
    std::size_t tip = 0;
    // On along the loop until this reach from its point `i`.
    const auto onFrom = [](const std::vector<Vec2>& p, std::size_t i, bool forward,
                           double reach) -> std::optional<Vec2> {
        const std::size_t n = p.size();
        Vec2 last = p[i];
        for (std::size_t k = 1; k < n; ++k) {
            const Vec2& next = p[(forward ? i + k : i + n - k) % n];
            if ((next - p[i]).norm() >= reach) {
                double low = 0.0;
                double high = 1.0;
                for (int b = 0; b < 40; ++b) {
                    const double t = 0.5 * (low + high);
                    ((last + t * (next - last) - p[i]).norm() < reach ? low : high) = t;
                }
                return last + high * (next - last);
            }
            last = next;
        }
        return std::nullopt;
    };
    double most = 0.1; // [rad]
    for (const Region& r : pocket) {
        const std::vector<Vec2> p = r.outer.discretize(kChord);
        for (std::size_t i = 0; i < p.size(); ++i) {
            if ((p[i] - corner.at).norm() > within || jaw.side * (p[i].x() - jaw.open()) < 1e-3) {
                continue;
            }
            const auto before = onFrom(p, i, false, kBesides);
            const auto after = onFrom(p, i, true, kBesides);
            if (!before || !after) {
                continue;
            }
            const Vec2 u = p[i] - *before;
            const Vec2 v = *after - p[i];
            // The loop has the pocket on its left: it turns right round a point of the jaw.
            const double turn = std::atan2(u.y() * v.x() - u.x() * v.y(), u.dot(v));
            if (turn > most) {
                most = turn;
                tip = i;
                loop = p;
            }
        }
    }
    if (loop.empty()) {
        return {};
    }
    const Vec2 at = loop[tip];
    const auto a = onFrom(loop, tip, false, size);
    const auto b = onFrom(loop, tip, true, size);
    if (!a || !b || (*b - *a).norm() < 1e-6) {
        return {};
    }
    const Vec2 t = (*b - *a).normalized();
    Vec2 way(-t.y(), t.x());
    if (way.dot(at - *a) < 0.0) {
        way = -way;
    }
    const Regions side{strip(*a - 2.0 * size * t, *b + 2.0 * size * t, 2.0 * size * way)};
    Regions out;
    for (Region& piece : geom2d::subtract(geom2d::sweep({{at, at + Vec2(1e-6, 0.0)}}, size, kClip),
                                          pocket, kClip)) {
        if (geom2d::closestPoint(piece.outer, at).distance < 1e-3) {
            std::ranges::move(geom2d::intersect({std::move(piece)}, side, kClip),
                              std::back_inserter(out));
        }
    }
    return out;
}

/// What a wall relief takes out of the jaw where the jaw has one wall.
struct Strip {
    Regions area;
    std::vector<Vec2> floor; ///< Places just short of its depth.
    std::size_t wall = 0;    ///< In SoftJawBlanks::walls.
};

/// The strips of a wall relief beside `pocket`: its depth square off the wall, from one place along
/// the part's face to the other, sharp.
std::vector<Strip> wallStrips(const Regions& pocket, const SoftJawCut& jaw,
                              const SoftJawCut::Wall& wall) {
    constexpr double kBack = 0.05; // from inside the part [mm]
    constexpr double kInto = 0.02; // the pocket [mm]
    constexpr double kStep = 0.25; // [mm]
    constexpr double kTurn = 0.02; // or this much round [rad]
    const double within = 4.0 * jaw.clearance + 0.05;
    std::vector<std::vector<Vec2>> loops;
    for (const Region& r : pocket) {
        loops.push_back(r.outer.discretize(kChord));
    }
    // How far off the part's face the jaw's wall along it is.
    const auto offAt = [&](const WallLine::At& on) -> std::optional<double> {
        const Vec2 from = on.p - kBack * on.out;
        double least = kBack + within;
        bool along = false;
        for (const std::vector<Vec2>& p : loops) {
            for (std::size_t i = 0; i < p.size(); ++i) {
                const Vec2 a = p[i] - from;
                const Vec2 e = p[(i + 1) % p.size()] - p[i];
                const double across = on.out.x() * e.y() - on.out.y() * e.x();
                if (std::abs(across) < 1e-12) {
                    continue;
                }
                const double t = (a.x() * e.y() - a.y() * e.x()) / across;
                const double u = (a.x() * on.out.y() - a.y() * on.out.x()) / across;
                if (t > 0.0 && t < least && u >= 0.0 && u <= 1.0) {
                    least = t;
                    along = across > 0.99 * e.norm(); // out of the pocket, square to its edge
                }
            }
        }
        return along ? std::optional(least - kBack) : std::nullopt;
    };
    const double from = std::max(0.0, wall.from);
    const double to = std::min(wall.line.length(), wall.to);
    if (!(to - from > 1e-6)) {
        return {};
    }
    struct Off {
        WallLine::At on;
        double off = 0.0;
    };
    std::vector<std::vector<Off>> runs;
    // The end of a wall between a place that has one and a place that has not.
    const auto endOf = [&](double has, double none) {
        Off last{wall.line(has), *offAt(wall.line(has))};
        while (std::abs(none - has) > 1e-6) {
            const double s = 0.5 * (has + none);
            const WallLine::At on = wall.line(s);
            if (const auto off = offAt(on)) {
                has = s;
                last = {on, *off};
            } else {
                none = s;
            }
        }
        // Into the open, for no step a hair wide where the pocket goes on.
        const Vec2 on = wall.line(none).p - wall.line(has).p;
        const Vec2 way(-last.on.out.y(), last.on.out.x());
        last.on.p += (way.dot(on) < 0.0 ? -kSame : kSame) * way;
        return last;
    };
    double turn = 0.0;
    for (std::size_t i = 1; i < wall.line.at.size(); ++i) {
        turn += std::acos(std::clamp(wall.line.at[i - 1].out.dot(wall.line.at[i].out), -1.0, 1.0));
    }
    const int steps = std::clamp(
        static_cast<int>(std::ceil(std::max((to - from) / kStep, turn / kTurn))), 8, 4000);
    std::optional<double> before; // the last place without a wall
    double last = from;           // the last one with
    for (int i = 0; i <= steps; ++i) {
        const double inset = 1e-4 * std::min(1.0, to - from); // off a corner's own point
        const double s = std::clamp(from + (to - from) * i / steps, from + inset, to - inset);
        const WallLine::At on = wall.line(s);
        const auto off = offAt(on);
        const bool had = i > 0 && !before;
        if (off) {
            if (!had) {
                runs.emplace_back();
                if (before) {
                    runs.back().push_back(endOf(s, *before));
                }
            }
            runs.back().push_back({on, *off});
            last = s;
            before.reset();
        } else {
            if (had) {
                runs.back().push_back(endOf(last, s));
            }
            before = s;
        }
    }
    // At a corner of the part the jaw's walls go on, round it, to where the two would meet: how
    // far, and the way the other wall faces.
    struct Beyond {
        double by = 0.0;
        Vec2 other = Vec2::Zero();
    };
    const auto beyond = [&](const WallLine::At& end) -> std::optional<Beyond> {
        for (std::size_t i = 0; jaw.clearance > 0.0 && i < jaw.corners->size(); ++i) {
            const Corner& c = (*jaw.corners)[i];
            // By its walls' ways: a face above or below may be the corner's too.
            if (c.type == cad::SubShapeType::Edge && !c.inside && (c.at - end.p).norm() < 1e-2 &&
                std::max(c.outs[0].dot(end.out), c.outs[1].dot(end.out)) > 0.995) {
                const double cosine = c.outs[0].dot(c.outs[1]);
                if (cosine < -0.9) {
                    return std::nullopt; // a knife edge: they meet far off
                }
                const bool first = c.outs[0].dot(end.out) > c.outs[1].dot(end.out);
                return Beyond{jaw.clearance * std::sqrt((1.0 - cosine) / (1.0 + cosine)),
                              c.outs[first ? 1 : 0]};
            }
        }
        return std::nullopt;
    };
    std::vector<Strip> out;
    for (std::vector<Off>& run : runs) {
        if (std::ranges::none_of(
                run, [&](const Off& o) { return jaw.side * o.on.p.x() > jaw.gap / 2.0 + 1e-3; })) {
            continue; // over the gap
        }
        Regions cut;
        const auto atEnd = [&](const Off& o, double s, bool atTo) {
            // The ends set, exactly; and on past the part's corner.
            Off end = o;
            const Vec2 way(-o.on.out.y(), o.on.out.x());
            const WallLine::At set = wall.line(s);
            if (std::abs(o.on.s - s) > 2e-4) {
                return end;
            }
            end.on = set;
            // As near as a length is shown.
            const bool isEnd =
                !wall.line.closed && (atTo ? s >= wall.line.length() - kSame : s <= kSame);
            if (isEnd) {
                const Vec2 inner = wall.line(atTo ? s - 1e-3 : s + 1e-3).p;
                const double on = way.dot(set.p - inner) > 0.0 ? 1.0 : -1.0;
                if (const auto more = beyond(set)) {
                    end.on.p += on * more->by * way;
                    Polyline corner = Polyline::fromPoints({set.p, set.p + o.off * set.out,
                                                            end.on.p + o.off * set.out,
                                                            set.p + jaw.clearance * more->other},
                                                           true);
                    if (!corner.isCounterClockwise()) {
                        corner.reverse();
                    }
                    cut.push_back({std::move(corner), {}});
                }
            }
            return end;
        };
        run.front() = atEnd(run.front(), from, false);
        run.back() = atEnd(run.back(), to, true);
        for (std::size_t i = 0; i + 1 < run.size(); ++i) {
            const auto at = [&](const Off& o, double deep) {
                return Vec2(o.on.p + (o.off + deep) * o.on.out);
            };
            Polyline q = Polyline::fromPoints({at(run[i], -kInto), at(run[i + 1], -kInto),
                                               at(run[i + 1], wall.depth), at(run[i], wall.depth)},
                                              true);
            if (!q.isCounterClockwise()) {
                q.reverse();
            }
            cut.push_back({std::move(q), {}});
        }
        const double deep = wall.depth - std::min(2.0 * kSame, 0.1 * wall.depth);
        Strip strip{geom2d::unite(cut, {}, kClip), {}, wall.index};
        for (const Off& o : run) {
            strip.floor.push_back(o.on.p + (o.off + deep) * o.on.out);
        }
        out.push_back(std::move(strip));
    }
    return out;
}

/// The strips of the wall reliefs as a cutter for `relief` leaves them, all cut together, their
/// inside corners round; one too short for it as the largest that goes in does. `placed` gets the
/// walls that are cut, further than `relieved` has the pocket or most of it there.
Regions roundedStrips(const Regions& pocket, const Regions& relieved,
                      const std::vector<Strip>& strips, double relief, Placed* placed) {
    const auto place = [&](const Strip& strip, const Regions& made) {
        if (!placed) {
            return;
        }
        const auto beyond = [](const Regions& r, const Regions& from) {
            return geom2d::totalArea(geom2d::subtract(r, from, kClip));
        };
        const double all = beyond(strip.area, pocket);
        if (beyond(made, relieved) > 1e-3 * all || beyond(strip.area, relieved) < 0.5 * all) {
            placed->cut.insert(strip.wall);
        }
    };
    Regions all;
    for (const Strip& strip : strips) {
        all.insert(all.end(), strip.area.begin(), strip.area.end());
    }
    if (!(relief > 0.0) || all.empty()) {
        for (const Strip& strip : strips) {
            place(strip, strip.area);
        }
        return all;
    }
    const Regions open = geom2d::unite(pocket, geom2d::unite(all, {}, kClip), kClip);
    Regions out;
    for (const Strip& strip : strips) {
        const Vec2 margin = Vec2::Constant(2.0 * relief + 1.0);
        const geom2d::Aabb2 box = boundsOf(strip.area);
        const Regions about = geom2d::intersect(
            open, {{Polyline::rectangle(box.min - margin, box.max + margin), {}}}, kClip);
        // Where the cutter gets to in it from the pocket: the strip may narrow on the way.
        const auto reached = [&](double r) {
            Regions in = geom2d::offset(geom2d::offset(about, -r, kClip), r, kClip);
            std::erase_if(in, [&](const Region& piece) {
                return geom2d::totalArea(geom2d::subtract({piece}, strip.area, kClip)) < 1e-3;
            });
            return geom2d::intersect(in, strip.area, kClip);
        };
        const auto goesIn = [&](const Regions& area) {
            return std::ranges::any_of(strip.floor, [&](const Vec2& p) {
                return std::ranges::any_of(area, [&](const Region& r) { return r.contains(p); });
            });
        };
        Regions made = reached(0.5 * relief);
        if (!goesIn(made)) {
            double low = 0.0;
            double high = 0.5 * relief;
            for (int n = 0; n < 16; ++n) {
                const double r = 0.5 * (low + high);
                (goesIn(reached(r)) ? low : high) = r;
            }
            made = low > 1e-3 ? reached(low) : strip.area;
        }
        place(strip, made);
        std::ranges::move(made, std::back_inserter(out));
    }
    return out;
}

Outlines outlinesOf(const Shadow& shadow, double clearance, ProgressSink* progress) {
    Outlines out;
    // The lowest floor is under the part's lowest point.
    out.floors.push_back(shadow.bottom());
    const auto addOutline = [&](const Regions& r) {
        out.areas.push_back(clearance > 0.0 ? geom2d::offset(r, clearance, kClip) : r);
        out.sizes.push_back(r);
    };
    // One more under each flat that looks down, but for those inside the outline of what is
    // below them: no jaw goes in there.
    const std::vector<double> flats = shadow.flatHeights();
    for (std::size_t i = 0; i < flats.size(); ++i) {
        if (progress) {
            progress->report(0.6 * static_cast<double>(i) / static_cast<double>(flats.size() + 1),
                             "Part outline");
        }
        const Regions r = shadow.belowFloor(flats[i]);
        if (isArea(geom2d::subtract(shadow.flatsAt(flats[i]), geom2d::offset(r, kSame, kClip),
                                    kClip))) {
            addOutline(r);
            out.floors.push_back(flats[i]);
        }
    }
    addOutline(shadow.below(0.0));
    return out;
}

/// The pockets of a flat jaw, lowest first: each one's wall goes straight across where the part is
/// widest between the jaw's ends.
std::vector<Pocket> flatPockets(const Outlines& part, const SoftJawCut& jaw) {
    const Regions between{{Polyline::rectangle({-kFar, jaw.yFrom}, {kFar, jaw.yTo}), {}}};
    const double past = jaw.open() - jaw.side * kOver;
    std::vector<Pocket> pockets;
    for (std::size_t i = 0; i < part.floors.size(); ++i) {
        const Regions r =
            geom2d::intersect(jaw.alongX ? part.sizes[i] : part.areas[i], between, kClip);
        const geom2d::Aabb2 box = boundsOf(r);
        const double wall = r.empty() ? 0.0
                                      : (jaw.side > 0 ? box.max.x() : box.min.x()) +
                                            (jaw.alongX ? jaw.side * jaw.clearance : 0.0);
        if (jaw.side * wall <= jaw.gap / 2.0 + 1e-6) {
            continue;
        }
        Regions area{{Polyline::rectangle({std::min(past, wall), jaw.yFrom - kOver},
                                          {std::max(past, wall), jaw.yTo + kOver}),
                      {}}};
        if (!pockets.empty() &&
            !reachesOutside(area, geom2d::offset(pockets.back().area, kSame, kClip))) {
            continue; // the same wall
        }
        pockets.push_back({part.floors[i], std::move(area)});
    }
    return pockets;
}

/// The jaw's pockets, lowest first.
std::vector<Pocket> pocketsOf(const Outlines& part, const SoftJawCut& jaw, const std::string& name,
                              LengthUnit unit, const CancelToken& cancel,
                              std::vector<FoundCorner>* found = nullptr, Placed* placed = nullptr) {
    if (jaw.flat) {
        return flatPockets(part, jaw);
    }
    const double side = jaw.side;
    const double gap = jaw.gap;
    const double relief = jaw.largestRelief();
    const double open = jaw.open();
    const double past = open - side * kOver;
    const Regions half{{Polyline::rectangle({std::min(past, side * kFar), -kFar},
                                            {std::max(past, side * kFar), kFar}),
                        {}}};
    std::vector<Pocket> pockets;
    const auto swept = [&](std::size_t i, double to, const Regions& box) {
        const auto one = [&](std::size_t k) {
            return geom2d::intersect(
                againstStops(clearedToGap(part.areas[k], part.areas.back(), to, jaw), part.sizes[k],
                             part.sizes.back(), jaw, to),
                box, kClip);
        };
        const Regions r = one(i);
        return i + 1 < part.areas.size() ? pastNotches(r, one(part.areas.size() - 1), box) : r;
    };
    for (std::size_t i = 0; i < part.floors.size(); ++i) {
        Regions r;
        if (jaw.isRelieved()) {
            // Relieved with room for the cutter over the gap, then cut back to it.
            const double over = open - side * (relief + 2.0 * kOver);
            const Regions wide{{Polyline::rectangle({std::min(over, side * kFar), -kFar},
                                                    {std::max(over, side * kFar), kFar}),
                                {}}};
            const Regions whole = swept(i, over, wide);
            std::optional<Regions> made = whole.empty() || !(relief > 0.0)
                                              ? whole
                                              : relievedAsSet(whole, jaw, cancel, found, placed);
            if (!made) {
                throw userError(fmt::format(
                    "the corners of the pocket in {} cannot be relieved for a cutter of {}", name,
                    lengthText(relief, unit)));
            }
            // What is added is where the walls are without the corners' reliefs.
            Regions added;
            for (const SoftJawCut::Changed& point : jaw.points) {
                Regions cut = pointCut(whole, jaw, (*jaw.corners)[point.corner], point.size);
                if (placed && !cut.empty()) {
                    placed->points.insert(point.corner);
                }
                std::ranges::move(cut, std::back_inserter(added));
            }
            std::vector<Strip> strips;
            for (const SoftJawCut::Wall& wall : jaw.walls) {
                cancel.throwIfCancelled();
                std::vector<Strip> of = wallStrips(whole, jaw, wall);
                if (placed && !of.empty()) {
                    placed->walls.insert(wall.index);
                }
                std::ranges::move(of, std::back_inserter(strips));
            }
            std::ranges::move(roundedStrips(whole, *made, strips, jaw.relief, placed),
                              std::back_inserter(added));
            if (!added.empty()) {
                made = filled(geom2d::unite(*made, geom2d::unite(added, {}, kClip), kClip));
            }
            r = geom2d::intersect(*made, half, kClip);
        } else {
            r = swept(i, past, half);
        }
        if (!pockets.empty()) {
            r = filled(geom2d::unite(r, pockets.back().area, kClip)); // open above a lower one
        }
        // Slivers are no pocket, and a solid of one can take the whole jaw.
        if (r.size() > 1) {
            std::erase_if(r, [](const Region& piece) { return !isArea({piece}); });
        }
        // Nor are those past the gap's edge.
        const geom2d::Aabb2 box = boundsOf(r);
        const double depth = r.empty() ? 0.0 : side * (side > 0 ? box.max.x() : box.min.x());
        if (depth <= gap / 2.0 + 1e-6) {
            continue;
        }
        if (!pockets.empty() &&
            !reachesOutside(r, geom2d::offset(pockets.back().area, kSame, kClip))) {
            pockets.back().area = std::move(r); // nothing new at this height
            continue;
        }
        pockets.push_back({part.floors[i], std::move(r)});
    }
    for (std::size_t i = pockets.size(); i-- > 0;) {
        pockets[i].area = i + 1 < pockets.size() ? alongUpper(pockets[i].area, pockets[i + 1].area)
                                                 : withArcs(pockets[i].area);
    }
    return pockets;
}

/// What is cut out of the jaw for its pockets, up to `above`, in one or more pieces: the highest
/// one's outline down to the lowest floor, less the steps under the higher floors. Cut one by one,
/// the pockets would leave a line round the walls at each floor.
std::vector<cad::Model> cutOut(const std::vector<Pocket>& pockets, double above) {
    const double bottom = pockets.front().floor;
    std::vector<cad::Model> steps;
    for (std::size_t i = 1; i < pockets.size(); ++i) {
        for (const Region& r : pockets[i].area) {
            cad::Model step = cad::regionSolid(r, bottom, pockets[i].floor);
            for (const Region& lower : pockets[i - 1].area) {
                step = cad::subtracted(step, cad::regionSolid(lower, bottom, pockets[i].floor));
            }
            if (step.info().solids > 0) {
                steps.push_back(std::move(step));
            }
        }
    }
    std::vector<cad::Model> out;
    for (const Region& r : pockets.back().area) {
        cad::Model solid = cad::regionSolid(r, bottom, above);
        for (const cad::Model& step : steps) {
            solid = cad::subtracted(solid, step);
        }
        out.push_back(std::move(solid));
    }
    return out;
}

/// The outline with its arcs of up to that radius as lines within the fit.
Polyline withoutRounds(const Polyline& loop, double radius) {
    const auto& v = loop.vertices();
    std::vector<geom2d::Vertex> out;
    for (std::size_t i = 0; i < v.size(); ++i) {
        const Vec2& end = v[(i + 1) % v.size()].p;
        const auto arc = geom2d::arcFromBulge(v[i].p, end, v[i].bulge);
        if (!arc || arc->radius > radius) {
            out.push_back(v[i]);
            continue;
        }
        std::vector<Vec2> p = Polyline({v[i], {end, 0.0}}, false).discretize(kFit);
        p.pop_back();
        for (const Vec2& q : p) {
            out.push_back({q, 0.0});
        }
    }
    return {std::move(out), true};
}

/// The solids of cutOut, as large as the outlines have them. Where a round as small as the
/// clearance runs into a round of the part, a cut between solids can take nothing away and not say
/// so (#643); with that round as short lines it does.
std::vector<cad::Model> pocketSolids(std::vector<Pocket> pockets, double above, double clearance) {
    double volume = 0.0;
    for (std::size_t i = 0; i < pockets.size(); ++i) {
        const double top = i + 1 < pockets.size() ? pockets[i + 1].floor : above;
        volume += geom2d::totalArea(pockets[i].area) * (top - pockets[i].floor);
    }
    std::vector<cad::Model> out = cutOut(pockets, above);
    const auto off = [&](const std::vector<cad::Model>& solids) {
        double all = 0.0;
        for (const cad::Model& solid : solids) {
            all += solid.info().volume;
        }
        return std::abs(all - volume);
    };
    if (off(out) > kCut) {
        for (std::size_t i = 0; i + 1 < pockets.size(); ++i) {
            for (Region& r : pockets[i].area) {
                r.outer = withoutRounds(r.outer, std::max(1.0, clearance + 0.01));
            }
        }
        std::vector<cad::Model> other = cutOut(pockets, above);
        if (off(other) < off(out)) {
            return other;
        }
    }
    return out;
}

/// A floor of the finished jaw that is not where its pocket has it: how deep it is, and how deep it
/// should be. Both are meshes, looked at from above in many places on each floor.
std::optional<std::pair<double, double>> wrongFloor(const geom3d::Mesh& finished,
                                                    const geom3d::Mesh& blank,
                                                    const std::vector<Pocket>& pockets) {
    constexpr double kIn = 0.05;  // off the walls [mm]
    constexpr double kOff = 0.01; // [mm]
    constexpr double kAcross = 40.0;
    // Where a line straight up at `p` goes through the mesh: how high, and whether out of it.
    const auto heightsAt = [](const geom3d::Mesh& mesh, const Vec2& p) {
        std::vector<std::pair<double, bool>> out;
        for (std::size_t t = 0; t < mesh.triangles.size(); ++t) {
            const auto& [i, j, k] = mesh.triangles[t];
            const Vec3& a = mesh.vertices[i];
            const Vec3& b = mesh.vertices[j];
            const Vec3& c = mesh.vertices[k];
            const auto turn = [&p](const Vec3& from, const Vec3& to) {
                return (to.x() - from.x()) * (p.y() - from.y()) -
                       (to.y() - from.y()) * (p.x() - from.x());
            };
            const double u = turn(b, c);
            const double v = turn(c, a);
            const double w = turn(a, b);
            const double all = u + v + w;
            if (std::abs(all) > 1e-12 &&
                ((u >= 0.0 && v >= 0.0 && w >= 0.0) || (u <= 0.0 && v <= 0.0 && w <= 0.0))) {
                out.emplace_back((u * a.z() + v * b.z() + w * c.z()) / all, all > 0.0);
            }
        }
        return out;
    };
    // Only there is a floor: a pocket goes on past the blank.
    geom2d::Aabb2 bounds;
    for (const Vec3& v : blank.vertices) {
        bounds.extend(Vec2(v.x(), v.y()));
    }
    const Regions within{{Polyline::rectangle(bounds.min, bounds.max), {}}};
    for (std::size_t i = 0; i < pockets.size(); ++i) {
        const double floor = pockets[i].floor;
        Regions area = geom2d::intersect(pockets[i].area, within, kClip);
        if (i > 0) {
            area = geom2d::subtract(area, pockets[i - 1].area, kClip);
        }
        area = geom2d::offset(area, -kIn, kClip);
        for (const Region& r : area) {
            std::vector<Vec2> places{geom2d::interiorPoint(r)};
            const geom2d::Aabb2 box = r.bounds();
            const Vec2 apart = ((box.max - box.min) / kAcross).cwiseMax(0.1);
            for (double x = box.min.x() + 0.37 * apart.x(); x < box.max.x(); x += apart.x()) {
                for (double y = box.min.y() + 0.41 * apart.y(); y < box.max.y(); y += apart.y()) {
                    if (r.outer.contains({x, y}) &&
                        std::ranges::none_of(
                            r.holes, [&](const Polyline& h) { return h.contains({x, y}); })) {
                        places.emplace_back(x, y);
                    }
                }
            }
            for (const Vec2& p : places) {
                const auto cut = heightsAt(finished, p);
                if (cut.empty()) {
                    continue;
                }
                const auto [top, up] = std::ranges::max(cut);
                if (!up) {
                    continue; // the mesh has a face missing here
                }
                if (top > floor + kOff) {
                    return std::pair(-top, -floor);
                }
                if (top >= floor - kOff) {
                    continue;
                }
                // Lower is right only where the blank has nothing there: the next face up, if any,
                // is not one out of it.
                auto over = heightsAt(blank, p);
                std::erase_if(over, [&](const auto& at) { return at.first <= floor - 0.5 * kOff; });
                if (!over.empty() && std::ranges::min(over).second) {
                    return std::pair(-top, -floor);
                }
            }
        }
    }
    return std::nullopt;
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

/// Whether an upright side of the part (as it stands against the jaw) lies on the wall of a flat
/// jaw, between that pocket's floor and the jaw tops. With `finished`, the jaw as it was cut, only
/// where the blank has no notch or hole.
bool holdsFlat(const cad::Model& part, const std::vector<Pocket>& pockets, const SoftJawCut& jaw,
               double blankBottom, const cad::Model* finished, const CancelToken& cancel) {
    constexpr double kTouch = 3e-3; // as in holdsUpright
    constexpr double kUpright = 0.25;
    constexpr int kLevels = 4;
    const Regions between{{Polyline::rectangle({-kFar, jaw.yFrom}, {kFar, jaw.yTo}), {}}};
    // Moved on by a little more than kTouch, what touches the wall is in it.
    Transform3 into = Transform3::Identity();
    into.translation() = Vec3(jaw.side * (kTouch + 2e-3), 0.0, 0.0);
    const cad::Model pressed = finished ? cad::transformed(part, into) : part;
    const auto walled = [&](double z) {
        return !finished ||
               geom2d::totalArea(geom2d::intersect(cad::sectionAtZ(pressed, z, kChord),
                                                   cad::sectionAtZ(*finished, z, kChord), kClip)) >
                   1e-5;
    };
    for (std::size_t k = 0; k < pockets.size(); ++k) {
        const geom2d::Aabb2 area = boundsOf(pockets[k].area);
        const double wall = jaw.side > 0 ? area.max.x() : -area.min.x();
        const double from = std::max(pockets[k].floor, blankBottom);
        const double to = k + 1 < pockets.size() ? pockets[k + 1].floor : 0.0;
        if (to - from < 1e-3) {
            continue;
        }
        const double step = std::min(kUpright, 0.8 * (to - from)) / (kLevels - 1);
        int run = 0;
        for (double z = to - 0.1 * std::min(1.0, to - from); z > from; z -= step) {
            cancel.throwIfCancelled();
            const Regions r = geom2d::intersect(cad::sectionAtZ(part, z, kChord), between, kClip);
            const geom2d::Aabb2 box = boundsOf(r);
            const double reach = jaw.side > 0 ? box.max.x() : -box.min.x();
            run = !r.empty() && reach >= wall - kTouch && walled(z) ? run + 1 : 0;
            if (run >= kLevels) {
                return true;
            }
        }
    }
    return false;
}

/// The heights from and to that an upright piece has at `s` along `way`; none: the first is more.
std::pair<double, double> heightsAt(const std::vector<Vec3>& piece, const Vec2& way, double s) {
    std::pair<double, double> out{kFar, -kFar};
    for (std::size_t i = 0; i < piece.size(); ++i) {
        const Vec3& a = piece[i];
        const Vec3& b = piece[(i + 1) % piece.size()];
        const double from = way.dot(a.head<2>()) - s;
        const double to = way.dot(b.head<2>()) - s;
        if ((from < 0.0) != (to < 0.0)) {
            const double z = a.z() + (b.z() - a.z()) * from / (from - to);
            out = {std::min(out.first, z), std::max(out.second, z)};
        }
    }
    return out;
}

/// Whether the finished jaw, in by the clearance, is up against the part somewhere on a stop: on a
/// wall of its pocket, where the blank has no notch or hole. `finished` null: only the pocket.
bool reachesStop(const StopFace& stop, const std::vector<Pocket>& pockets, const SoftJawCut& jaw,
                 const geom3d::Mesh* finished) {
    constexpr double kTouch = 3e-3; // off the wall [mm]
    const Vec2 in(jaw.side * jaw.clearance, 0.0);
    std::vector<Vec3> corners(3);
    // The jaw's wall at `at`, between two heights, that faces against `out`.
    const auto walled = [&](const Vec2& at, const Vec2& out, double from, double to) {
        if (!finished) {
            return true;
        }
        const Vec2 way(-out.y(), out.x());
        for (std::size_t t = 0; t < finished->triangles.size(); ++t) {
            const Vec3 n = finished->triangleNormal(t);
            for (std::size_t i = 0; i < 3; ++i) {
                corners[i] = finished->vertices[finished->triangles[t][i]];
            }
            if (std::abs(n.z()) > 1e-3 || n.head<2>().dot(out) > -0.9 ||
                std::abs(n.head<2>().dot(corners[0].head<2>() - at)) > kSame) {
                continue;
            }
            const auto [low, high] = heightsAt(corners, way, way.dot(at));
            if (std::min(high, to) - std::max(low, from) > 1e-3) {
                return true;
            }
        }
        return false;
    };
    for (const StopLine& line : stop.lines) {
        const double length = (line.b - line.a).norm();
        const int n = std::max(1, static_cast<int>(length / 0.2));
        const Vec2 way = (line.b - line.a) / length;
        for (std::size_t k = 0; k < pockets.size(); ++k) {
            if (std::abs(line.out.y()) <= kAlong) {
                continue;
            }
            for (int i = 0; i < n; ++i) {
                const Vec2 on = line.a + (line.b - line.a) * ((i + 0.5) / n);
                const Vec2 at = line.solid ? on : Vec2(on + in);
                const Vec2 beyond = at + 0.02 * line.out;
                const auto [low, high] = heightsAt(line.piece, way, way.dot(on));
                const double from = std::max(pockets[k].floor, low);
                const double to =
                    std::min(k + 1 < pockets.size() ? pockets[k + 1].floor : 0.0, high);
                if (to - from < 1e-3 || jaw.side * at.x() <= jaw.gap / 2.0) {
                    continue;
                }
                bool touches = false;
                bool clear = false;
                for (const Region& r : pockets[k].area) {
                    touches = touches || geom2d::closestPoint(r.outer, at).distance <= kTouch;
                    clear = clear || r.contains(beyond);
                }
                if (touches && !clear && walled(at, line.out, from, to)) {
                    return true;
                }
            }
        }
    }
    return false;
}

/// The jaw with the spots at stop `s` left solid.
SoftJawCut withSolid(SoftJawCut jaw, std::size_t s) {
    for (StopLine& line : jaw.stops[s].lines) {
        line.solid = jaw.side * line.out.x() < 0.0;
    }
    return jaw;
}

std::string nameOf(const Corner& corner) {
    std::string out;
    for (const int face : corner.faces) {
        out += fmt::format("{}Face {}", out.empty() ? "" : " / ", face);
    }
    return out.empty() ? fmt::format("Face {}", corner.index) : out;
}

/// Why stop `s` has no wall in the finished jaw.
SoftJawStopError noWallAt(std::size_t s, const Outlines& part, const std::vector<Pocket>& pockets,
                          const SoftJawCut& jaw, bool bothMove, const std::string& name,
                          LengthUnit unit, const CancelToken& cancel) {
    const StopFace& stop = jaw.stops[s];
    const auto error = [&](const std::string& why, bool overhang = false) {
        return SoftJawStopError(fmt::format(fmt::runtime(why), stop.face, name), stop.face,
                                overhang);
    };
    const auto all = [&](const auto& test) {
        return std::ranges::all_of(stop.lines, [&](const StopLine& line) {
            return test(line.a, line) && test(line.b, line);
        });
    };
    if (all([&](const Vec2& p, const StopLine&) {
            return jaw.side * p.x() + jaw.clearance <= jaw.gap / 2.0;
        })) {
        return error("Face {} cannot be a stop, because it does not reach into {}, the jaw that "
                     "has the stops: pick a face on that side of the part");
    }
    if (std::ranges::all_of(stop.lines, [&](const StopLine& line) {
            const Vec2 out = 0.5 * (line.a + line.b) + 0.02 * line.out;
            return std::ranges::any_of(part.sizes.back(),
                                       [&](const Region& r) { return r.contains(out); });
        })) {
        return error("Face {} cannot be a stop, because it is inside the part's outline, where "
                     "there is no jaw: pick a face on the outside of the part");
    }
    if (reachesStop(stop, pockets, jaw, nullptr)) {
        return error("Face {} cannot be a stop, because {} has a notch or a hole there and no "
                     "wall is left: pick another face of the part");
    }
    // With another way to cut it, is there a wall?
    const auto walled = [&](const SoftJawCut& other) {
        try {
            return reachesStop(other.stops[s], pocketsOf(part, other, name, unit, cancel), other,
                               nullptr);
        } catch (const OperationCancelled&) {
            throw;
        } catch (const Error&) {
            return false;
        }
    };
    const SoftJawCut solid = withSolid(jaw, s);
    const bool overhangs = std::ranges::any_of(solid.stops[s].lines, &StopLine::solid) &&
                           std::ranges::none_of(stop.lines, &StopLine::solid);
    if (overhangs && bothMove) {
        if (walled(solid.withoutRelief())) {
            return error("Face {} cannot be a stop, because both jaws of this vise move, so {} is "
                         "cleared there to pull straight back past the part: pick another face");
        }
    } else if (overhangs && walled(solid)) {
        return error("{1} is cleared at Face {0} so it can pull straight back past the part", true);
    }
    for (std::size_t c = 0; c < jaw.changed.size(); ++c) {
        SoftJawCut other = jaw;
        other.changed[c].size = 0.0;
        if (jaw.changed[c].size > 0.0 && walled(other)) {
            return error(
                "Face {} cannot be a stop, because the corner relief at " +
                nameOf((*jaw.corners)[jaw.changed[c].corner]) +
                " leaves no wall there: make it smaller, or pick another face of the part");
        }
    }
    for (std::size_t c = 0; c < jaw.points.size(); ++c) {
        SoftJawCut other = jaw;
        other.points.erase(other.points.begin() + static_cast<std::ptrdiff_t>(c));
        if (walled(other)) {
            return error(
                "Face {} cannot be a stop, because the corner relief at " +
                nameOf((*jaw.corners)[jaw.points[c].corner]) +
                " leaves no wall there: make it smaller, or pick another face of the part");
        }
    }
    for (std::size_t w = 0; w < jaw.walls.size(); ++w) {
        SoftJawCut other = jaw;
        other.walls.erase(other.walls.begin() + static_cast<std::ptrdiff_t>(w));
        if (walled(other)) {
            return error(
                fmt::format("Face {{}} cannot be a stop, because the wall relief at Face {} leaves "
                            "no wall there: make it shorter, or pick another face of the part",
                            jaw.walls[w].line.face));
        }
    }
    if (jaw.isRelieved() && (walled(jaw.withoutRelief()) ||
                             (overhangs && !bothMove && walled(solid.withoutRelief())))) {
        return error("Face {} cannot be a stop, because the corner relief leaves no wall there: "
                     "make it smaller, or pick another face of the part");
    }
    return error("Face {} cannot be a stop, because {} has no wall there: pick another face of "
                 "the part");
}

/// Whether the part can move in by the clearance and goes straight up out of the jaw.
bool leavesRoom(const Outlines& part, const std::vector<Pocket>& pockets, const SoftJawCut& jaw) {
    const double past = jaw.open();
    const Regions half{{Polyline::rectangle({std::min(past, jaw.side * kFar), -kFar},
                                            {std::max(past, jaw.side * kFar), kFar}),
                        {}}};
    for (std::size_t k = 0; k < pockets.size(); ++k) {
        const Regions wide = geom2d::offset(pockets[k].area, kSame, kClip);
        // What the pocket holds up to the next one's floor, and all of the ones below it.
        const double to = k + 1 < pockets.size() ? pockets[k + 1].floor : 0.0;
        for (std::size_t i = 0; i < part.floors.size() && (i == 0 || part.floors[i] < to); ++i) {
            const Regions there = geom2d::intersect(
                movedThrough(part.sizes[i], {jaw.side * jaw.clearance, 0.0}), half, kClip);
            if (reachesOutside(there, wide)) {
                return false;
            }
        }
    }
    return true;
}

/// Sets where the jaw has its stops, solid spots and changed corners on the part as `shadow` has
/// it.
void setOnPart(SoftJawCut& jaw, std::size_t j, const SoftJawBlanks& in, const cad::Model& part,
               const Shadow& shadow, bool listed = false) {
    if (!in.reliefs.empty() || !in.walls.empty() || listed) {
        jaw.corners = std::make_shared<const Corners>(part, shadow);
        jaw.changed.clear();
        jaw.points.clear();
        jaw.walls.clear();
        for (const SoftJawsSpec::Relief& r : in.reliefs) {
            // One that is not below the jaw tops now has no corner there.
            if (const auto corner = jaw.corners->find(r.type, r.index)) {
                const bool point = (*jaw.corners)[*corner].inside;
                const auto isThis = [&](const auto& c) {
                    return c.corner == *corner;
                };
                std::erase_if(jaw.changed, isThis);
                std::erase_if(jaw.points, isThis);
                // A point the jaw is cleared at, to pull straight back, may leave a corner beside
                // it.
                jaw.changed.push_back({*corner, r.size, r.into});
                if (point && r.size > 0.0) {
                    jaw.points.push_back(jaw.changed.back());
                }
            }
        }
        for (std::size_t i = 0; i < in.walls.size(); ++i) {
            const SoftJawBlanks::Wall& w = in.walls[i];
            if (!(w.depth > 0.0) || jaw.corners->lines(w.face).empty()) {
                continue;
            }
            const Vec2 middle =
                cad::signatureOf(part, cad::SubShapeType::Face, w.face).centroid.head<2>();
            WallLine line = wallLine(part, w.face, shadow.face(w.face), middle + w.start);
            const double to = w.to.value_or(line.length());
            jaw.walls.push_back({i, w.depth, w.from, to, std::move(line)});
        }
    }
    if (j != in.fixed) {
        return;
    }
    jaw.stops = stopFaces(shadow, in.stops);
    for (std::size_t s = 0; s < in.stops.size(); ++s) {
        if (std::ranges::find(in.solidStops, in.stops[s]) != in.solidStops.end()) {
            jaw = withSolid(std::move(jaw), s);
        }
    }
    jaw.solid.clear();
    for (const int face : in.solidStops) {
        if (!isUpright(shadow.face(face))) {
            throw userError(
                fmt::format("Face {}, where the jaw is to stay solid, is not upright", face));
        }
        if (std::ranges::find(in.stops, face) == in.stops.end()) {
            for (const StopLine& line : linesOf(shadow.face(face))) {
                if (jaw.side * line.out.x() < 0.0) {
                    jaw.solid.push_back(line);
                }
            }
        }
    }
}

/// Why jaw `j` is not cut where its pocket reaches a bolt, with the deepest grip depth that keeps
/// both jaws' pockets clear, rounded down as it is shown, when one does.
std::string boltRefusal(const SoftJawBlanks& in, std::size_t j,
                        const std::array<SoftJawCut, 2>& how, LengthUnit unit,
                        const CancelToken& cancel) {
    const double gap = how[j].gap;
    const double clearance = how[j].clearance;
    const double relief = how[j].relief;
    const std::string reached = fmt::format("the pocket reaches a bolt in {}", in.names[j]);
    if (!in.partHeldAt) {
        return reached;
    }
    // How far the bolts reach up into the pockets at a depth; none when there is no such pocket.
    const auto reachAt = [&](double grip) -> std::optional<double> {
        try {
            const cad::Model part = in.partHeldAt(grip);
            Shadow shadow(part, cancel);
            const Outlines outlines = outlinesOf(shadow, clearance, nullptr);
            double reach = 0.0;
            for (std::size_t k = 0; k < 2; ++k) {
                SoftJawCut jaw = how[k];
                setOnPart(jaw, k, in, part, shadow);
                const std::vector<Pocket> pockets =
                    pocketsOf(outlines, jaw, in.names[k], unit, cancel);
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

std::array<SoftJawCut, 2> cutsOf(const SoftJawBlanks& in, double gap, double clearance,
                                 double relief) {
    std::array<SoftJawCut, 2> how;
    for (std::size_t j = 0; j < 2; ++j) {
        const geom3d::Aabb3 box = in.blanks[j].info().bounds;
        how[j].side = j == 0 ? -1.0 : 1.0;
        how[j].gap = gap;
        how[j].clearance = clearance;
        how[j].relief = relief;
        how[j].flat = in.flat && j != in.fixed;
        how[j].yFrom = box.min.y();
        how[j].yTo = box.max.y();
    }
    return how;
}

/// The spots the jaw is cleared behind an overhang, or could be.
std::vector<SoftJawReliefRow> overhangsOf(const Outlines& part, const SoftJawCut& jaw,
                                          std::size_t j, bool canKeep) {
    const double past = jaw.open() - jaw.side * kOver;
    const Regions half{{Polyline::rectangle({std::min(jaw.open(), jaw.side * kFar), -kFar},
                                            {std::max(jaw.open(), jaw.side * kFar), kFar}),
                        {}}};
    std::vector<SoftJawReliefRow> out;
    for (std::size_t i = part.areas.size(); i-- > 0;) {
        const bool top = i + 1 == part.areas.size();
        const Regions& r = part.areas[i];
        Regions spots = geom2d::subtract(sweptToGap(r, past, jaw.side), r, kClip);
        if (!top) { // under the part, where no jaw can stay
            spots = geom2d::intersect(spots, part.areas.back(), kClip);
        }
        for (const Region& spot : spots) {
            if (!isArea(geom2d::intersect({spot}, half, kClip))) {
                continue;
            }
            std::vector<std::pair<double, int>> along;
            for (int f = 1; f <= jaw.corners->faces(); ++f) {
                double area = 0.0;
                for (const StopLine& line : jaw.corners->lines(f)) {
                    if (jaw.side * line.out.x() < -kAlong) {
                        area += geom2d::totalArea(geom2d::intersect(
                            {spot}, {strip(line.a, line.b, beyondStop(jaw) * line.out)}, kClip));
                    }
                }
                if (area > 1e-3 * beyondStop(jaw)) {
                    along.emplace_back(area, f);
                }
            }
            std::ranges::sort(along, std::greater<>());
            SoftJawReliefRow row;
            row.kind = SoftJawReliefRow::Kind::Overhang;
            row.jaw = j;
            for (const auto& [area, f] : along) {
                row.faces.push_back(f);
            }
            row.canKeep = canKeep && top && !along.empty();
            const auto on = [&](const StopLine& line) {
                return geom2d::totalArea(geom2d::intersect(
                           {spot}, {strip(line.a, line.b, beyondStop(jaw) * line.out)}, kClip)) >
                       1e-7;
            };
            row.solid = top && (std::ranges::any_of(jaw.solid, on) ||
                                std::ranges::any_of(jaw.stops, [&](const StopFace& stop) {
                                    return std::ranges::any_of(stop.lines, [&](const auto& line) {
                                        return line.solid && on(line);
                                    });
                                }));
            if (std::ranges::none_of(out, [&](const SoftJawReliefRow& o) {
                    return !row.faces.empty() && o.faces == row.faces;
                })) {
                out.push_back(std::move(row));
            }
        }
    }
    return out;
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
                                      ProgressSink& progress, std::vector<std::string>* warnings) {
    if (clearance < 0.0 || relief < 0.0 ||
        std::ranges::any_of(in.reliefs, [](const auto& r) { return r.size < 0.0; }) ||
        std::ranges::any_of(in.walls,
                            [](const auto& w) { return w.depth < 0.0 || w.from < 0.0; })) {
        throw userError("the soft jaws' clearance and reliefs are 0 or more");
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
    std::array<SoftJawCut, 2> how = cutsOf(in, gap, clearance, relief);
    setOnPart(how[0], 0, in, in.part, shadow);
    setOnPart(how[1], 1, in, in.part, shadow);
    for (const SoftJawsSpec::Relief& r : in.reliefs) {
        const Corners& corners = *how[0].corners;
        if (r.size > 0.0 && !corners.find(r.type, r.index) && !corners.aboveJaws(r.type, r.index)) {
            throw userError(fmt::format("the corner relief at {} {} is not at an upright corner of "
                                        "the part",
                                        r.type == cad::SubShapeType::Edge ? "Edge" : "Face",
                                        r.index));
        }
    }
    for (const SoftJawBlanks::Wall& w : in.walls) {
        if (!isUpright(in.part, w.face, shadow.face(w.face))) {
            throw userError(fmt::format("the wall relief at Face {} is not at an upright face of "
                                        "the part",
                                        w.face));
        }
    }
    for (const SoftJawCut::Wall& w : how[0].walls) {
        if (!(w.to > w.from)) {
            throw userError(fmt::format("the wall relief at Face {} goes from {} to {}: To must be "
                                        "more than From",
                                        w.line.face, lengthText(w.from, unit),
                                        lengthText(w.to, unit)));
        }
    }
    if (in.bothMove && !in.solidStops.empty()) {
        throw SoftJawStopError(
            fmt::format("{} cannot stay solid at Face {}, because both jaws of this vise move "
                        "and each pulls straight back past the part",
                        in.names[in.fixed], in.solidStops.front()),
            in.solidStops.front());
    }
    const Outlines outlines = outlinesOf(shadow, clearance, &progress);

    std::array<cad::Model, 2> out;
    Placed placed;
    for (std::size_t j = 0; j < 2;) {
        cancel.throwIfCancelled();
        progress.report(0.6 + 0.2 * static_cast<double>(j), "Jaws");
        const double side = how[j].side;
        const double open = how[j].open();
        const double past = open - side * kOver;
        std::vector<Pocket> pockets =
            pocketsOf(outlines, how[j], in.names[j], unit, cancel, nullptr, &placed);
        const std::string noHold = fmt::format(
            "{} has no upright side of the part to hold below the jaw tops", in.names[j]);
        if (pockets.empty()) {
            throw userError(noHold);
        }
        const geom2d::Aabb2 widest = boundsOf(pockets.back().area);
        const auto pastEnd = [&](const geom2d::Aabb2& box) {
            return !how[j].flat && (box.min.y() <= boxes[j].min.y() + 1e-6 ||
                                    box.max.y() >= boxes[j].max.y() - 1e-6);
        };
        if (pastEnd(widest)) {
            for (std::size_t w = 0; w < how[j].walls.size(); ++w) {
                SoftJawCut other = how[j];
                other.walls = {how[j].walls[w]};
                if (pastEnd(boundsOf(
                        pocketsOf(outlines, other, in.names[j], unit, cancel).back().area)) &&
                    !pastEnd(boundsOf(
                        pocketsOf(outlines, how[j].withoutChanges(), in.names[j], unit, cancel)
                            .back()
                            .area))) {
                    throw userError(
                        fmt::format("the wall relief at Face {} goes past the end of {}",
                                    how[j].walls[w].line.face, in.names[j]));
                }
            }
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
            throw userError(boltRefusal(in, j, how, unit, cancel));
        }
        const double above = std::max(boxes[j].max.z(), 0.0) + kOver;
        out[j] = in.blanks[j];
        double least = out[j].info().volume;
        for (const cad::Model& solid : pocketSolids(pockets, above, clearance)) {
            cancel.throwIfCancelled();
            least -= solid.info().volume;
            out[j] = cad::subtracted(out[j], solid);
        }
        if (out[j].info().volume < least - 1.0) {
            throw userError(fmt::format("the pocket in {} cannot be cut", in.names[j]));
        }
        if (out[j].info().solids != in.blanks[j].info().solids) {
            throw userError(fmt::format("the pocket cuts {} in pieces", in.names[j]));
        }
        const geom3d::Mesh mesh = cad::tessellate(in.blanks[j], {0.002, 0.1});
        if (const auto wrong = wrongFloor(cad::tessellate(out[j], {0.002, 0.1}), mesh, pockets)) {
            throw userError(fmt::format("the pocket in {} comes out {} deep instead of {}",
                                        in.names[j], lengthText(wrong->first, unit),
                                        lengthText(wrong->second, unit)));
        }
        // The blank may be hollow below or behind.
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
        const cad::Model held = clearance > 0.0 ? cad::transformed(in.part, against) : in.part;
        const auto touches = [&](const cad::Model* finished) {
            return holdsFlat(held, pockets, how[j], boxes[j].min.z(), finished, cancel);
        };
        if (how[j].flat && clearance > 0.0 && !how[j].alongX &&
            !(touches(nullptr) && touches(&out[j]))) {
            // A part that slopes on past the jaw's end: the clearance all round it opens the wall
            // further than the jaw comes in. Cut again with the wall where it touches.
            how[j].alongX = true;
            continue;
        }
        const auto holds = [&](const std::vector<Pocket>& cut) {
            return holdsUpright(held, cut, side, open, boxes[j].min.z(), cancel);
        };
        if (how[j].flat ? !touches(nullptr) : !holds(pockets)) {
            if (how[j].flat || !how[j].isChanged() ||
                !holds(pocketsOf(outlines, how[j].withoutChanges(), in.names[j], unit, cancel))) {
                throw userError(noHold);
            }
            if (warnings) {
                warnings->push_back(
                    fmt::format("the changed reliefs leave {} no upright wall that holds the part",
                                in.names[j]));
            }
        }
        if (how[j].flat && !touches(&out[j])) {
            throw userError(
                fmt::format("{} has no wall left where the part touches it", in.names[j]));
        }
        if (!how[j].stops.empty()) {
            const geom3d::Mesh cut = cad::tessellate(out[j], {0.002, 0.1});
            for (std::size_t s = 0; s < how[j].stops.size(); ++s) {
                if (!reachesStop(how[j].stops[s], pockets, how[j], &cut)) {
                    throw noWallAt(s, outlines, pockets, how[j], in.bothMove, in.names[j], unit,
                                   cancel);
                }
            }
            for (const StopFace& stop : how[j].stops) {
                if (std::ranges::any_of(stop.lines, &StopLine::solid) &&
                    !leavesRoom(outlines, pockets, how[j])) {
                    throw SoftJawStopError(
                        fmt::format("{} cannot stay solid at Face {}: the part would not go "
                                    "straight up out of it",
                                    in.names[j], stop.face),
                        stop.face);
                }
            }
        }
        if (!how[j].solid.empty() && !leavesRoom(outlines, pockets, how[j])) {
            throw userError(fmt::format(
                "{} cannot stay solid behind the part's overhang: the part would not go "
                "straight up out of it",
                in.names[j]));
        }
        ++j;
    }
    for (const SoftJawsSpec::Relief& r : in.reliefs) {
        const auto corner = how[0].corners->find(r.type, r.index);
        if (r.into > 0 && corner && (*how[0].corners)[*corner].inside &&
            !placed.beside.contains(*corner)) {
            throw userError(fmt::format("the corner relief at Edge {} cannot be cut into Face {} "
                                        "only: the jaw has a point there, which is cut off",
                                        r.index, r.into));
        }
    }
    // What the user added that neither jaw has a place for.
    for (std::size_t i = 0; warnings && i < in.reliefs.size(); ++i) {
        const SoftJawsSpec::Relief& r = in.reliefs[i];
        const auto corner = how[0].corners->find(r.type, r.index);
        if (r.size > 0.0 && !corner && how[0].corners->aboveJaws(r.type, r.index)) {
            warnings->push_back(
                fmt::format("the corner relief at {} {} is not in the jaws: it is above them",
                            r.type == cad::SubShapeType::Edge ? "Edge" : "Face", r.index));
        }
        if (r.size > 0.0 && corner && (*how[0].corners)[*corner].inside &&
            !placed.points.contains(*corner) && !placed.beside.contains(*corner)) {
            warnings->push_back(fmt::format(
                "the corner relief at Edge {} is not in the jaws: they have no point there",
                r.index));
        }
    }
    for (std::size_t i = 0; warnings && i < in.walls.size(); ++i) {
        if (in.walls[i].depth > 0.0 && !placed.walls.contains(i)) {
            warnings->push_back(fmt::format(
                "the wall relief at Face {} is not in the jaws: they have no wall there",
                in.walls[i].face));
        } else if (in.walls[i].depth > 0.0 && !placed.cut.contains(i)) {
            warnings->push_back(
                fmt::format("the wall relief at Face {} is not in the jaws: nothing is cut there",
                            in.walls[i].face));
        }
    }
    progress.report(1.0, "Jaws");
    return out;
}

SoftJawReliefRow softJawReliefAt(const cad::Model& turned, SoftJawReliefRow::Kind kind,
                                 cad::SubShapeType type, int index, const Vec3& start) {
    using T = cad::SubShapeType;
    using Row = SoftJawReliefRow;
    // All of the part, as if it were in the jaws.
    Transform3 down = Transform3::Identity();
    down.translation().z() = -turned.info().bounds.max.z() - 1.0;
    const cad::Model part = cad::transformed(turned, down);
    const auto meshOf = [&](int face) {
        return cad::tessellateFaces(part, {face}, {0.002, 0.1});
    };
    Row row;
    row.kind = kind;
    row.type = type;
    row.index = index;
    if (kind == Row::Kind::Wall) {
        const geom3d::Mesh mesh = type == T::Face ? meshOf(index) : geom3d::Mesh{};
        if (mesh.triangles.empty() || !isUpright(part, index, mesh)) {
            throw userError("a wall relief is at an upright face of the part");
        }
        const WallLine line = wallLine(part, index, mesh, start.head<2>());
        row.length = line.length();
        const Vec3 middle = cad::signatureOf(turned, type, index).centroid;
        const Vec2 end = line.closed ? line.at.front().p : line.at.back().p;
        row.start = Vec3(line.at.front().p.x(), line.at.front().p.y(), middle.z());
        row.end = Vec3(end.x(), end.y(), middle.z());
        return row;
    }
    if (kind == Row::Kind::Corner && type == T::Edge) {
        const auto g = cad::subShapeGeometry(part, type, index);
        const std::vector<int> walls = cad::facesAround(part, type, index);
        if (g.kind == cad::SubShapeGeometry::Kind::Line && std::abs(g.direction.z()) > 1.0 - 1e-9 &&
            walls.size() == 2 && walls[0] != walls[1]) {
            const geom3d::Mesh a = meshOf(walls[0]);
            const geom3d::Mesh b = meshOf(walls[1]);
            if (isUpright(part, walls[0], a) && isUpright(part, walls[1], b)) {
                const std::vector<StopLine> ofA = linesOf(a);
                const std::vector<StopLine> ofB = linesOf(b);
                if (const auto corner = edgeCorner(part, index, walls, {&a, &b}, {&ofA, &ofB})) {
                    row.at = corner->at;
                    row.faces = walls;
                    row.point = corner->inside;
                    return row;
                }
            }
        }
    } else if (kind == Row::Kind::Corner && type == T::Face) {
        const auto g = cad::subShapeGeometry(part, type, index);
        const geom3d::Mesh mesh = meshOf(index);
        if (g.kind == cad::SubShapeGeometry::Kind::Cylinder && isUpright(mesh) &&
            (mesh.vertices[mesh.triangles[0][0]] - g.point)
                    .head<2>()
                    .dot(mesh.triangleNormal(0).head<2>()) > 0.0) {
            row.at = g.point.head<2>();
            for (const int e : cad::faceEdges(part, index)) {
                const auto edge = cad::subShapeGeometry(part, T::Edge, e);
                if (edge.kind != cad::SubShapeGeometry::Kind::Line) {
                    continue;
                }
                for (const int f : cad::facesAround(part, T::Edge, e)) {
                    if (f != index && std::ranges::find(row.faces, f) == row.faces.end()) {
                        row.faces.push_back(f);
                    }
                }
            }
            return row;
        }
    }
    throw userError("a corner relief is at an upright edge of the part where two walls meet, or at "
                    "an outside round between them");
}

std::vector<SoftJawReliefRow> softJawReliefs(const SoftJawBlanks& given, double gap,
                                             double clearance, double relief, LengthUnit unit,
                                             const CancelToken& cancel) {
    SoftJawBlanks in = given;
    const Shadow shadow(in.part, cancel);
    std::erase_if(in.stops, [&](int face) {
        try {
            (void)stopFaces(shadow, {face});
            return false;
        } catch (const SoftJawStopError&) {
            return true;
        }
    });
    std::erase_if(in.solidStops,
                  [&](int face) { return in.bothMove || !isUpright(shadow.face(face)); });
    const Outlines outlines = outlinesOf(shadow, clearance, nullptr);
    std::vector<SoftJawReliefRow> out;
    std::array<Placed, 2> placed;
    std::array<SoftJawCut, 2> how = cutsOf(in, gap, clearance, relief);
    for (std::size_t j = 0; j < 2; ++j) {
        setOnPart(how[j], j, in, in.part, shadow, true);
        if (how[j].flat) {
            continue;
        }
        std::vector<FoundCorner> found;
        (void)pocketsOf(outlines, how[j], in.names[j], unit, cancel, &found, &placed[j]);
        const std::size_t first = out.size();
        std::vector<FoundCorner> listed;
        for (const FoundCorner& f : found) {
            if (std::ranges::any_of(listed, [&](const FoundCorner& l) {
                    return f.corner ? l.corner == f.corner
                                    : !l.corner && (l.tip - f.tip).norm() < kMeet;
                })) {
                continue; // on another floor
            }
            listed.push_back(f);
            SoftJawReliefRow row;
            row.jaw = j;
            row.size = relief;
            if (f.corner) {
                const Corner& corner = (*how[j].corners)[*f.corner];
                row.faces = corner.faces;
                row.type = corner.type;
                row.index = corner.index;
                for (const SoftJawsSpec::Relief& r : in.reliefs) {
                    if (how[j].corners->find(r.type, r.index) == f.corner) {
                        row.type = r.type;
                        row.index = r.index;
                        row.size = r.size;
                        row.into = r.into;
                        row.changed = true;
                    }
                }
            } else {
                row.faces = how[j].corners->wallsAt(f.tip, how[j].side);
            }
            out.push_back(std::move(row));
        }
        // In the order they come along the jaw.
        std::vector<std::size_t> order(listed.size());
        std::iota(order.begin(), order.end(), std::size_t{0});
        std::ranges::sort(order, {}, [&](std::size_t i) { return listed[i].tip.y(); });
        std::vector<SoftJawReliefRow> sorted;
        for (const std::size_t i : order) {
            sorted.push_back(out[first + i]);
        }
        std::ranges::copy(sorted, out.begin() + static_cast<std::ptrdiff_t>(first));
        std::ranges::move(overhangsOf(outlines, how[j], j, j == in.fixed && !in.bothMove),
                          std::back_inserter(out));
    }
    // What the user added, wherever it is.
    for (const SoftJawsSpec::Relief& r : in.reliefs) {
        const auto corner = how[0].corners->find(r.type, r.index);
        if (!corner || !(*how[0].corners)[*corner].inside || placed[0].beside.contains(*corner) ||
            placed[1].beside.contains(*corner)) {
            continue;
        }
        SoftJawReliefRow row;
        row.type = r.type;
        row.index = r.index;
        row.faces = (*how[0].corners)[*corner].faces;
        row.size = r.size;
        row.changed = true;
        row.point = true;
        for (const std::size_t j : {1U, 0U}) {
            if (placed[j].points.contains(*corner)) {
                row.jaw = j;
            }
        }
        out.push_back(std::move(row));
    }
    for (std::size_t i = 0; i < in.walls.size(); ++i) {
        const SoftJawBlanks::Wall& w = in.walls[i];
        SoftJawReliefRow row;
        row.kind = SoftJawReliefRow::Kind::Wall;
        row.type = cad::SubShapeType::Face;
        row.index = w.face;
        row.size = w.depth;
        row.from = w.from;
        row.to = w.to;
        row.changed = true;
        for (const std::size_t j : {1U, 0U}) {
            if (placed[j].walls.contains(i)) {
                row.jaw = j;
            }
        }
        out.push_back(std::move(row));
    }
    return out;
}

} // namespace ocam::document
