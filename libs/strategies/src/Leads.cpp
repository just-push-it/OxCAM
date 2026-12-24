// SPDX-FileCopyrightText: OxCAM contributors
// SPDX-License-Identifier: GPL-3.0-or-later
//
// Leads on to and off a cut (docs/design-log/0094).

#include "Leads.hpp"

#include "Internal.hpp"
#include "ocam/strategies/Surface.hpp"

#include <ocam/geom2d/Clip.hpp>
#include <ocam/geom2d/PathOps.hpp>

#include <algorithm>
#include <cmath>
#include <numbers>
#include <optional>

namespace ocam::strategies::detail {
namespace {

using toolpath::FeedClass;

/// How far [mm] a vertical lead arc may move to lie in the G18 or G19 plane (DL-0094).
constexpr double kSquareLead = 1e-3;

Vec3 flat(const Vec2& v) {
    return {v.x(), v.y(), 0.0};
}

/// The plan direction a vertical arc of `radius` runs in, for a lead along `d`: along X or Y itself
/// where that moves no point of the arc by kSquareLead or more, so that it lies in the G18 or G19
/// plane and is output as one arc. (A cut fitted from chords is a hair off square.)
Vec2 verticalDirection(const Vec2& d, double radius) {
    const Vec2 axis = std::abs(d.x()) > std::abs(d.y()) ? Vec2(std::copysign(1.0, d.x()), 0.0)
                                                        : Vec2(0.0, std::copysign(1.0, d.y()));
    return radius * (d - axis).norm() < kSquareLead ? axis : d;
}

/// The vertical arc that ends at `p`, travelling along plan direction `d` and descending there
/// at `-descent` below the horizontal (descent <= 0: at most level), down from where it goes
/// straight down.
LeadPiece verticalDown(const Vec3& p, const Vec2& d, double radius, double descent) {
    const double beta = std::min(descent, 0.0);
    const Vec3 d3 = flat(d);
    const Vec3 normal = -std::sin(beta) * d3 + std::cos(beta) * Vec3::UnitZ();
    LeadPiece v;
    v.chords = true;
    v.centre = p + radius * normal;
    v.from = v.centre - radius * d3;
    v.to = p;
    v.axis = d3.cross(Vec3::UnitZ());
    v.sweep = 0.5 * kPi + beta;
    return v;
}

/// The vertical arc that starts at `p`, travelling along `d` and rising there at `rise` above
/// the horizontal (rise >= 0: at least level), up to where it goes straight up.
LeadPiece verticalUp(const Vec3& p, const Vec2& d, double radius, double rise) {
    const double beta = std::max(rise, 0.0);
    const Vec3 d3 = flat(d);
    const Vec3 normal = -std::sin(beta) * d3 + std::cos(beta) * Vec3::UnitZ();
    LeadPiece v;
    v.chords = true;
    v.centre = p + radius * normal;
    v.from = p;
    v.to = v.centre + radius * d3;
    v.axis = d3.cross(Vec3::UnitZ());
    v.sweep = 0.5 * kPi - beta;
    return v;
}

/// The quarter arc that turns from the cut at e.at towards e.side (lead-out), or on to it from
/// there (lead-in, `in`), in the plane of the cut's direction and the side: level on a level
/// cut, rising with a pass that rises at its end (lead-out) or descending with one that comes
/// down at its start (lead-in), so it follows the slope instead of digging into it.
LeadPiece sideArc(const LeadEnd& e, double radius, bool in) {
    const double beta = in ? std::min(e.slope, 0.0) : std::max(e.slope, 0.0);
    const Vec3 along = std::cos(beta) * flat(e.tangent) + std::sin(beta) * Vec3::UnitZ();
    const Vec3 side = flat(e.side);
    LeadPiece arc;
    arc.centre = e.at + radius * side;
    arc.from = in ? Vec3(arc.centre - radius * along) : e.at;
    arc.to = in ? e.at : Vec3(arc.centre + radius * along);
    arc.axis = along.cross(side).normalized();
    arc.sweep = 0.5 * kPi;
    arc.chords = beta != 0.0;
    return arc;
}

void emit(toolpath::PathBuilder& b, const LeadPiece& piece, FeedClass fc, double feed,
          double tolerance) {
    if (piece.sweep == 0.0) {
        b.feed(piece.to, fc, feed);
        return;
    }
    if (!piece.chords) {
        // About +Z or -Z: counter-clockwise or clockwise seen from above.
        b.arc(piece.to, piece.centre.head<2>(), piece.axis.z() * piece.sweep < 0.0, fc, feed);
        return;
    }
    const double radius = (piece.from - piece.centre).norm();
    const double ratio = std::clamp(1.0 - tolerance / std::max(radius, 1e-9), -1.0, 1.0);
    const double maxStep = std::max(2.0 * std::acos(ratio), 1e-3);
    const int n = std::max(2, static_cast<int>(std::ceil(std::abs(piece.sweep) / maxStep)));
    for (int k = 1; k <= n; ++k) {
        b.feed(k == n ? piece.to : piece.at(static_cast<double>(k) / n), fc, feed);
    }
}

} // namespace

Vec3 LeadPiece::at(double u) const {
    if (sweep == 0.0) {
        return from + u * (to - from);
    }
    // Rodrigues' rotation of the radius about the axis (the radius is across it).
    const Vec3 rel = from - centre;
    const double a = sweep * u;
    return centre + std::cos(a) * rel + std::sin(a) * axis.cross(rel);
}

std::vector<LeadPiece> leadInPieces(const LeadEnd& e, const LeadShape& s) {
    std::vector<LeadPiece> pieces; // built back from e.at
    Vec3 at = e.at;
    Vec2 dir = e.tangent;
    double slope = e.slope;
    if (s.arc > 0.0) {
        const LeadPiece arc = sideArc(e, s.arc, true);
        pieces.push_back(arc);
        at = arc.from;
        dir = -e.side;
        slope = 0.0;
    }
    if (s.line > 0.0) {
        LeadPiece line;
        line.from = at + s.line * flat(e.side);
        line.to = at;
        pieces.push_back(line);
        at = line.from;
        dir = -e.side;
        slope = 0.0;
    }
    if (s.vertical > 0.0) {
        pieces.push_back(verticalDown(at, verticalDirection(dir, s.vertical), s.vertical, slope));
    }
    std::reverse(pieces.begin(), pieces.end());
    return pieces;
}

std::vector<LeadPiece> leadOutPieces(const LeadEnd& e, const LeadShape& s) {
    std::vector<LeadPiece> pieces;
    Vec3 at = e.at;
    Vec2 dir = e.tangent;
    double slope = e.slope;
    if (s.arc > 0.0) {
        const LeadPiece arc = sideArc(e, s.arc, false);
        pieces.push_back(arc);
        at = arc.to;
        dir = e.side;
        slope = 0.0;
    }
    if (s.line > 0.0) {
        LeadPiece line;
        line.from = at;
        line.to = at + s.line * flat(e.side);
        pieces.push_back(line);
        at = line.to;
        dir = e.side;
        slope = 0.0;
    }
    if (s.vertical > 0.0) {
        pieces.push_back(verticalUp(at, verticalDirection(dir, s.vertical), s.vertical, slope));
    }
    return pieces;
}

bool leadFits(const std::vector<LeadPiece>& pieces, bool in, const LeadClear& clear, double step) {
    for (const LeadPiece& piece : pieces) {
        const double length = piece.sweep == 0.0
                                  ? (piece.to - piece.from).norm()
                                  : (piece.from - piece.centre).norm() * std::abs(piece.sweep);
        const int least = piece.sweep == 0.0 ? 4 : 12;
        const int n = std::max(least, static_cast<int>(std::ceil(length / std::max(step, 1e-9))));
        // Each piece leaves out one end: a lead-in's its end (the next piece's start, or the
        // cut), a lead-out's its start (the piece before's end, or the cut).
        for (int k = in ? 0 : 1; k < (in ? n : n + 1); ++k) {
            if (!clear(piece.at(static_cast<double>(k) / n))) {
                return false;
            }
        }
    }
    return true;
}

double fitLead(double wanted, double min, const std::function<bool(double)>& fits) {
    double r = wanted;
    int attempts = 0;
    while (r > min && !fits(r) && attempts++ < 4) {
        r = std::max(min, 0.5 * r);
    }
    if (r > 1e-6 && !fits(r)) {
        return 0.0;
    }
    return std::max(r, 0.0);
}

Vec3 leadInStart(const LeadEnd& e, const LeadShape& s) {
    const std::vector<LeadPiece> pieces = leadInPieces(e, s);
    return pieces.empty() ? e.at : pieces.front().from;
}

void enterByLead(toolpath::PathBuilder& b, const LeadEnd& e, const LeadShape& s, double safeZ,
                 double rapidZ, const Feeds& feeds, double tolerance) {
    const std::vector<LeadPiece> pieces = leadInPieces(e, s);
    const Vec3 start = pieces.empty() ? e.at : pieces.front().from;
    b.rapidAbove(start.head<2>(), safeZ, std::max(rapidZ, start.z()));
    b.feed(start, FeedClass::Plunge, feeds.plunge);
    for (const LeadPiece& piece : pieces) {
        emit(b, piece, FeedClass::LeadIn, feeds.lead, tolerance);
    }
}

void leaveByLead(toolpath::PathBuilder& b, const LeadEnd& e, const LeadShape& s, double leadFeed,
                 double tolerance) {
    for (const LeadPiece& piece : leadOutPieces(e, s)) {
        emit(b, piece, FeedClass::LeadOut, leadFeed, tolerance);
        if (s.keepsCompensation && piece.sweep == 0.0) {
            b.keepCompensation();
        }
    }
}

std::pair<Vec2, double> passDirection(const std::vector<Vec3>& pass, bool atEnd) {
    const std::size_t n = pass.size();
    if (n >= 2) {
        const Vec3& a = atEnd ? pass[n - 1] : pass[0];
        for (std::size_t k = 1; k < n; ++k) {
            const Vec3& b = atEnd ? pass[n - 1 - k] : pass[k];
            const Vec3 d = atEnd ? Vec3(a - b) : Vec3(b - a);
            const double plan = d.head<2>().norm();
            if (plan > 1e-6) {
                const double slope = std::atan2(d.z(), plan);
                return {d.head<2>() / plan, std::clamp(slope, -degToRad(85.0), degToRad(85.0))};
            }
        }
    }
    return {Vec2::UnitX(), 0.0};
}

namespace {

/// The unit tangent of segment i of `path` at its start (`atEnd` false) or its end; none for a
/// segment of no length.
std::optional<Vec2> segmentTangent(const geom2d::Polyline& path, std::size_t i, bool atEnd) {
    const auto& v = path.vertices();
    const Vec2& a = v[i].p;
    const Vec2& b = v[(i + 1) % v.size()].p;
    const Vec2 chord = b - a;
    if (chord.norm() < 1e-9) {
        return std::nullopt;
    }
    const Vec2 dir = chord.normalized();
    if (auto arc = geom2d::arcFromBulge(a, b, v[i].bulge)) {
        return rotate(dir, (atEnd ? 0.5 : -0.5) * arc->sweep);
    }
    return dir;
}

} // namespace

bool withinRegions(const geom2d::Regions& regions, const Vec2& p, double tol) {
    if (anyContains(regions, p, tol)) {
        return true;
    }
    for (const geom2d::Region& region : regions) {
        if (region.outer.segmentCount() > 0 &&
            geom2d::closestPoint(region.outer, p).distance <= tol) {
            return true;
        }
        for (const geom2d::Polyline& hole : region.holes) {
            if (hole.segmentCount() > 0 && geom2d::closestPoint(hole, p).distance <= tol) {
                return true;
            }
        }
    }
    return false;
}

Vec2 startTangentOf(const geom2d::Polyline& path) {
    for (std::size_t i = 0; i < path.segmentCount(); ++i) {
        if (const auto t = segmentTangent(path, i, false)) {
            return *t;
        }
    }
    return Vec2::UnitX();
}

Vec2 endTangent(const geom2d::Polyline& path) {
    for (std::size_t i = path.segmentCount(); i-- > 0;) {
        if (const auto t = segmentTangent(path, i, true)) {
            return *t;
        }
    }
    return Vec2::UnitX();
}

FinishLeadSizes finishLeadSizes(const FinishLeads& leads, double toolDiameter, bool horizontalIn) {
    FinishLeadSizes s;
    s.horizontalIn =
        horizontalIn ? std::max(0.0, leads.horizontalIn.value_or(kContourLeadShare * toolDiameter))
                     : 0.0;
    s.verticalIn = std::max(0.0, leads.verticalIn.value_or(kVerticalLeadShare * toolDiameter));
    s.horizontalOut = std::max(0.0, leads.horizontalOut.value_or(kContourLeadShare * toolDiameter));
    s.verticalOut = std::max(0.0, leads.verticalOut.value_or(kVerticalLeadShare * toolDiameter));
    return s;
}

BoundaryKeeper::BoundaryKeeper(const geom2d::Regions& boundary, double tolerance)
    : grown_(boundary.empty()
                 ? geom2d::Regions{}
                 : geom2d::offset(boundary, tolerance, geom2d::ClipOptions{0.1 * tolerance})),
      tolerance_(tolerance) {}

bool BoundaryKeeper::keeps(const std::vector<Vec2>& path) const {
    if (grown_.empty() || path.size() < 2) {
        return true;
    }
    // A path that stays at one point in plan (a vertical link) leaves the clipper nothing to
    // keep: the point itself must be inside.
    const double same = 0.1 * tolerance_;
    if (std::all_of(path.begin(), path.end(),
                    [&](const Vec2& q) { return (q - path.front()).norm() <= same; })) {
        return withinRegions(grown_, path.front(), 0.0);
    }
    const auto kept =
        geom2d::clipPaths({path}, grown_, true, geom2d::ClipOptions{0.1 * tolerance_});
    return kept.size() == 1 && kept.front().size() >= 2 &&
           (kept.front().front() - path.front()).norm() <= tolerance_ &&
           (kept.front().back() - path.back()).norm() <= tolerance_;
}

ContactKeeper::ContactKeeper(const DropCutter& dc, const geom2d::Regions& region, double floor,
                             double tolerance, double step)
    : dc_(region.empty() ? nullptr : &dc), region_(&region), floor_(floor), tolerance_(tolerance),
      step_(std::max(step, tolerance)) {}

Vec2 ContactKeeper::contactAt(const Vec2& xy) const {
    const ToolContact c = dc_->contact(xy, floor_);
    // At a level the passes lie on the edge of where the tool stands at it, to the sampling's
    // accuracy.
    const double slack = std::max(tolerance_, step_);
    if (!level_ || (c.touches && c.tip >= *level_ - slack)) {
        return c.point.head<2>();
    }
    // Below the level here: the tool is held at it by the part beside it, a wall within its
    // radius. Just beside the axis it stands on the wall's top, and touches it there: of the
    // positions around the axis, ever further out, the first that stand at the level, the
    // contact nearest the axis.
    const double radius = dc_->cutter().radius();
    constexpr int kDirections = 16;
    for (const double out : {2.0 * slack, 0.05 * radius, 0.25 * radius, radius}) {
        std::optional<Vec2> best;
        for (int k = 0; k < kDirections; ++k) {
            const double a = 2.0 * std::numbers::pi * k / kDirections;
            const ToolContact side =
                dc_->contact(xy + out * Vec2(std::cos(a), std::sin(a)), floor_);
            if (side.touches && side.tip >= *level_ - slack &&
                (!best || (side.point.head<2>() - xy).norm() < (*best - xy).norm())) {
                best = side.point.head<2>();
            }
        }
        if (best) {
            return *best;
        }
    }
    return c.point.head<2>();
}

bool ContactKeeper::keeps(const Vec2& xy) const {
    if (!dc_) {
        return true;
    }
    return withinRegions(*region_, contactAt(xy), tolerance_);
}

bool ContactKeeper::keeps(const Vec2& from, const Vec2& to) const {
    if (!dc_) {
        return true;
    }
    const int n = std::max(1, static_cast<int>(std::ceil((to - from).norm() / step_)));
    for (int k = 0; k <= n; ++k) {
        if (!keeps(from + (to - from) * (static_cast<double>(k) / n))) {
            return false;
        }
    }
    return true;
}

std::vector<std::vector<Vec3>> ContactKeeper::pieces(const std::vector<Vec3>& path, bool closed,
                                                     bool* whole) const {
    if (whole) {
        *whole = false;
    }
    if (!dc_ || path.size() < 2) {
        if (whole) {
            *whole = true;
        }
        return {path};
    }
    // The positions checked: the path's own points (`own`) and between them `step` apart.
    struct Sample {
        Vec3 p;
        bool own = false;
        bool in = false;
    };
    std::vector<Sample> samples;
    const std::size_t segments = closed ? path.size() : path.size() - 1;
    for (std::size_t k = 0; k < segments; ++k) {
        const Vec3& a = path[k];
        const Vec3& b = path[(k + 1) % path.size()];
        const int n = std::max(1, static_cast<int>(std::ceil((b - a).head<2>().norm() / step_)));
        for (int t = 0; t < n; ++t) {
            samples.push_back({a + (b - a) * (static_cast<double>(t) / n), t == 0, false});
        }
    }
    if (!closed) {
        samples.push_back({path.back(), true, false});
    }
    bool all = true;
    bool any = false;
    for (Sample& s : samples) {
        s.in = keeps(s.p.head<2>());
        all = all && s.in;
        any = any || s.in;
    }
    if (all) {
        if (whole) {
            *whole = true;
        }
        return {path};
    }
    if (!any) {
        return {};
    }
    if (closed) {
        // Start at a position that does not keep, so no piece runs across the seam; the loop
        // comes back to it at the end.
        const auto out =
            std::find_if(samples.begin(), samples.end(), [](const Sample& s) { return !s.in; });
        std::rotate(samples.begin(), out, samples.end());
        samples.push_back(samples.front());
    }
    // Where the contact crosses the region's edge between `a` (keeps) and `b` (does not).
    const auto edge = [&](const Vec3& a, const Vec3& b) {
        Vec3 lo = a;
        Vec3 hi = b;
        for (int it = 0; it < 60 && (hi - lo).head<2>().norm() > 0.25 * tolerance_; ++it) {
            const Vec3 mid = 0.5 * (lo + hi);
            (keeps(mid.head<2>()) ? lo : hi) = mid;
        }
        return lo;
    };
    std::vector<std::vector<Vec3>> out;
    std::vector<Vec3> piece;
    const auto close = [&] {
        if (piece.size() >= 2) {
            out.push_back(std::move(piece));
        }
        piece.clear();
    };
    for (std::size_t k = 0; k < samples.size(); ++k) {
        const Sample& s = samples[k];
        if (s.in) {
            if (piece.empty() && k > 0) {
                piece.push_back(edge(s.p, samples[k - 1].p)); // in from the edge
            }
            if (piece.empty() || s.own) {
                piece.push_back(s.p);
            }
        } else if (!piece.empty()) {
            const Vec3 end = edge(samples[k - 1].p, s.p);
            if (!samples[k - 1].own) {
                piece.push_back(samples[k - 1].p);
            }
            piece.push_back(end);
            close();
        }
    }
    if (!piece.empty()) {
        if (!samples.back().own) {
            piece.push_back(samples.back().p);
        }
        close();
    }
    // Repeated points (an edge on a sample) would make zero-length moves.
    for (auto& pc : out) {
        pc.erase(std::unique(pc.begin(), pc.end(),
                             [&](const Vec3& a, const Vec3& b) { return (a - b).norm() <= 1e-9; }),
                 pc.end());
    }
    std::erase_if(out, [](const std::vector<Vec3>& pc) { return pc.size() < 2; });
    return out;
}

std::vector<geom2d::Polyline> ContactKeeper::pieces(const geom2d::Polyline& path) const {
    if (!dc_) {
        return {path};
    }
    std::vector<Vec3> pts;
    for (const Vec2& q : path.discretize(0.25 * tolerance_)) {
        pts.emplace_back(q.x(), q.y(), 0.0);
    }
    if (path.isClosed() && pts.size() > 1 && (pts.back() - pts.front()).norm() <= 1e-12) {
        pts.pop_back();
    }
    bool whole = false;
    auto kept = pieces(pts, path.isClosed(), &whole);
    if (whole) {
        return {path};
    }
    std::vector<geom2d::Polyline> out;
    for (const auto& pc : kept) {
        std::vector<Vec2> plan;
        for (const Vec3& q : pc) {
            plan.push_back(q.head<2>());
        }
        out.push_back(geom2d::Polyline::fromPoints(plan, false));
    }
    return out;
}

FinishLeadFitter::FinishLeadFitter(const FinishLeadSizes& sizes,
                                   std::function<double(const Vec2&)> tipAt, double slack,
                                   double step)
    : sizes_(sizes), tipAt_(std::move(tipAt)), slack_(slack), step_(step) {}

void FinishLeadFitter::containTo(const geom2d::Regions& boundary, double tolerance) {
    boundary_ = boundary.empty() ? nullptr : &boundary;
    boundaryTolerance_ = tolerance;
    keeper_ = BoundaryKeeper(boundary, tolerance);
}

bool FinishLeadFitter::clearAt(const Vec3& q, bool contained) const {
    if (contained && boundary_ != nullptr &&
        !withinRegions(*boundary_, q.head<2>(), boundaryTolerance_)) {
        return false;
    }
    return q.z() >= tipAt_(q.head<2>()) - slack_;
}

bool FinishLeadFitter::inBoundary(const std::vector<LeadPiece>& pieces) const {
    // The lead in plan, every piece finely chorded, clipped to the boundary: it must come back
    // whole, so a gap between two regions narrower than the sampling is not crossed.
    std::vector<Vec2> path;
    for (const LeadPiece& piece : pieces) {
        const double length = piece.sweep == 0.0
                                  ? (piece.to - piece.from).norm()
                                  : (piece.from - piece.centre).norm() * std::abs(piece.sweep);
        const int n = std::max(16, static_cast<int>(std::ceil(length / 0.05)));
        for (int k = path.empty() ? 0 : 1; k <= n; ++k) {
            const Vec2 q = piece.at(static_cast<double>(k) / n).head<2>();
            if (path.empty() || (q - path.back()).norm() > 1e-9) {
                path.push_back(q);
            }
        }
    }
    return keeper_.keeps(path);
}

double FinishLeadFitter::fit(double wanted, bool in,
                             const std::function<std::vector<LeadPiece>(double)>& pieces) {
    const LeadClear clear = [this](const Vec3& q) {
        return clearAt(q, true);
    };
    const double size = fitLead(wanted, 1e-6, [&](double s) {
        const std::vector<LeadPiece> lead = pieces(s);
        return leadFits(lead, in, clear, step_) && (boundary_ == nullptr || inBoundary(lead));
    });
    if (size <= 0.0 && wanted > 1e-6 && boundary_ != nullptr) {
        // Left out: for the boundary alone when the surface has room for it.
        const LeadClear surface = [this](const Vec3& q) {
            return clearAt(q, false);
        };
        if (fitLead(wanted, 1e-6,
                    [&](double s) { return leadFits(pieces(s), in, surface, step_); }) > 0.0) {
            return -1.0;
        }
    }
    return size;
}

LeadShape FinishLeadFitter::in(const LeadEnd& e) {
    LeadShape s;
    if (sizes_.horizontalIn > 1e-6) {
        s.arc = fit(sizes_.horizontalIn, true, [&](double rh) {
            LeadShape t;
            t.arc = rh;
            return leadInPieces(e, t);
        });
        removedHorizontalIn_ = removedHorizontalIn_ || s.arc == 0.0;
        removedForBoundary_ = removedForBoundary_ || s.arc < 0.0;
        s.arc = std::max(s.arc, 0.0);
    }
    s.vertical = fit(sizes_.verticalIn, true, [&](double rv) {
        LeadShape t = s;
        t.vertical = rv;
        return leadInPieces(e, t);
    });
    removedIn_ = removedIn_ || (sizes_.verticalIn > 1e-6 && s.vertical == 0.0);
    removedForBoundary_ = removedForBoundary_ || s.vertical < 0.0;
    s.vertical = std::max(s.vertical, 0.0);
    return s;
}

LeadShape FinishLeadFitter::out(LeadEnd& e, bool eitherSide) {
    LeadShape s;
    if (sizes_.horizontalOut > 1e-6) {
        Vec2 bestSide = e.side;
        bool forBoundary = false;
        for (const Vec2& side : {Vec2(e.side), Vec2(-e.side)}) {
            LeadEnd t = e;
            t.side = side;
            const double rh = fit(sizes_.horizontalOut, false, [&](double r) {
                LeadShape u;
                u.arc = r;
                return leadOutPieces(t, u);
            });
            forBoundary = forBoundary || rh < 0.0;
            if (rh > s.arc + 1e-9) {
                s.arc = rh;
                bestSide = side;
            }
            if (!eitherSide || s.arc >= sizes_.horizontalOut - 1e-9) {
                break;
            }
        }
        e.side = bestSide;
        if (s.arc <= 0.0) {
            (forBoundary ? removedForBoundary_ : removedHorizontalOut_) = true;
        }
    }
    s.vertical = fit(sizes_.verticalOut, false, [&](double rv) {
        LeadShape u = s;
        u.vertical = rv;
        return leadOutPieces(e, u);
    });
    removedOut_ = removedOut_ || (sizes_.verticalOut > 1e-6 && s.vertical == 0.0);
    removedForBoundary_ = removedForBoundary_ || s.vertical < 0.0;
    s.vertical = std::max(s.vertical, 0.0);
    return s;
}

void FinishLeadFitter::warn(std::vector<std::string>& warnings) const {
    if (removedHorizontalIn_) {
        warnings.emplace_back("horizontal lead-in removed where it would gouge the part");
    }
    if (removedIn_) {
        warnings.emplace_back("vertical lead-in removed where it would gouge the part");
    }
    if (removedHorizontalOut_) {
        warnings.emplace_back("horizontal lead-out removed where it would gouge the part");
    }
    if (removedOut_) {
        warnings.emplace_back("vertical lead-out removed where it would gouge the part");
    }
    if (removedForBoundary_) {
        warnings.emplace_back("leads removed where they would leave the machining boundary");
    }
}

} // namespace ocam::strategies::detail
