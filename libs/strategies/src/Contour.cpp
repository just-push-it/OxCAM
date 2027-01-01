// SPDX-FileCopyrightText: OxCAM contributors
// SPDX-License-Identifier: GPL-3.0-or-later
//
// 2D contour with tangent arc lead-in/out (docs/design-log/0008) and vertical ones beyond them
// (docs/design-log/0094), and holding tabs (docs/design-log/0080).

#include "Internal.hpp"
#include "Leads.hpp"
#include "ocam/strategies/Strategies.hpp"
#include "ocam/strategies/Surface.hpp"

#include <ocam/geom2d/Clip.hpp>
#include <ocam/geom2d/PathOps.hpp>

#include <fmt/format.h>

#include <algorithm>
#include <cmath>
#include <functional>
#include <iterator>
#include <limits>
#include <optional>

namespace ocam::strategies {
namespace {

using geom2d::Polyline;

/// Turns sharper than this at a vertex make it a corner for tab placement.
constexpr double kCornerTurn = 10.0 * kPi / 180.0;

/// Arc lengths, segment lengths and corners of a closed loop.
struct LoopMeasure {
    std::vector<double> at;   ///< Arc length at each vertex, and the loop's length last.
    std::vector<bool> corner; ///< At vertex i the path turns by more than kCornerTurn.
    double length = 0.0;
};

/// Unit tangents at the start and end of the segment from a to b.
std::pair<Vec2, Vec2> segmentTangents(const Vec2& a, const Vec2& b, double bulge) {
    if (const auto g = geom2d::arcFromBulge(a, b, bulge)) {
        const auto along = [&](const Vec2& q) {
            const Vec2 radial = q - g->center;
            const Vec2 t(-radial.y(), radial.x());
            return Vec2((g->sweep < 0.0 ? -t : t).normalized());
        };
        return {along(a), along(b)};
    }
    const Vec2 d = (b - a).normalized();
    return {d, d};
}

double segmentLength(const Vec2& a, const Vec2& b, double bulge) {
    if (const auto g = geom2d::arcFromBulge(a, b, bulge)) {
        return g->radius * std::abs(g->sweep);
    }
    return (b - a).norm();
}

LoopMeasure measure(const Polyline& loop) {
    LoopMeasure m;
    const auto& v = loop.vertices();
    const std::size_t n = v.size();
    const std::size_t segments = loop.segmentCount();
    m.at.assign(1, 0.0);
    std::vector<std::pair<Vec2, Vec2>> tangents;
    for (std::size_t i = 0; i < segments; ++i) {
        const Vec2& b = v[(i + 1) % n].p;
        m.at.push_back(m.at.back() + segmentLength(v[i].p, b, v[i].bulge));
        tangents.push_back(segmentTangents(v[i].p, b, v[i].bulge));
    }
    m.length = m.at.back();
    m.corner.assign(n, false);
    for (std::size_t i = 0; i < segments; ++i) {
        const Vec2& in = tangents[(i + segments - 1) % segments].second;
        const Vec2& out = tangents[i].first;
        m.corner[i] = std::acos(std::clamp(in.dot(out), -1.0, 1.0)) > kCornerTurn;
    }
    return m;
}

/// The arc length along `loop` of its point closest to `p`.
double arcLengthAt(const Polyline& loop, const LoopMeasure& m, const Vec2& p) {
    const geom2d::ClosestPoint c = geom2d::closestPoint(loop, p);
    return m.at[c.segment] + c.t * (m.at[c.segment + 1] - m.at[c.segment]);
}

/// The point at arc length s (within [0, length]) along `loop`.
Vec2 pointAt(const Polyline& loop, const LoopMeasure& m, double s) {
    const auto& v = loop.vertices();
    const std::size_t segments = loop.segmentCount();
    std::size_t i =
        static_cast<std::size_t>(std::upper_bound(m.at.begin(), m.at.end(), s) - m.at.begin());
    i = std::min(i == 0 ? 0 : i - 1, segments - 1);
    const double len = m.at[i + 1] - m.at[i];
    const double t = len > 1e-12 ? std::clamp((s - m.at[i]) / len, 0.0, 1.0) : 0.0;
    const Vec2& a = v[i].p;
    const Vec2& b = v[(i + 1) % v.size()].p;
    if (const auto g = geom2d::arcFromBulge(a, b, v[i].bulge)) {
        return g->pointAt(t);
    }
    return a + t * (b - a);
}

/// The unit direction of travel at arc length s along `path`.
Vec2 directionAt(const Polyline& path, const LoopMeasure& m, double s) {
    const auto& v = path.vertices();
    std::size_t i =
        static_cast<std::size_t>(std::upper_bound(m.at.begin(), m.at.end(), s) - m.at.begin());
    i = std::min(i == 0 ? 0 : i - 1, path.segmentCount() - 1);
    const Vec2& a = v[i].p;
    const Vec2& b = v[(i + 1) % v.size()].p;
    if (const auto g = geom2d::arcFromBulge(a, b, v[i].bulge)) {
        const Vec2 radial = pointAt(path, m, s) - g->center;
        const Vec2 t(-radial.y(), radial.x());
        return (g->sweep < 0.0 ? -t : t).normalized();
    }
    return (b - a).normalized();
}

/// `path` from arc length s0 to s1 (s0 < s1, within [0, length]), open; arcs stay arcs.
Polyline stretchOf(const Polyline& path, const LoopMeasure& m, double s0, double s1) {
    const auto& v = path.vertices();
    std::vector<geom2d::Vertex> out;
    for (std::size_t i = 0; i < path.segmentCount(); ++i) {
        const double from = std::max(m.at[i], s0);
        const double to = std::min(m.at[i + 1], s1);
        if (to - from <= 1e-9) {
            continue;
        }
        double bulge = 0.0;
        if (const auto g = geom2d::arcFromBulge(v[i].p, v[(i + 1) % v.size()].p, v[i].bulge)) {
            bulge = geom2d::bulgeFromSweep(g->sweep * (to - from) / (m.at[i + 1] - m.at[i]));
        }
        out.push_back({pointAt(path, m, from), bulge});
    }
    out.push_back({pointAt(path, m, s1), 0.0});
    return {std::move(out), false};
}

/// The stretches of `path` where `ok` holds (given a position on it and the direction of travel
/// there), checked every `step`, in the order it runs; a closed path's stretch over its start is
/// one. Unset when it holds all along, so the path is cut as it is.
std::optional<std::vector<Polyline>>
stretchesWhere(const Polyline& path, const std::function<bool(const Vec2&, const Vec2&)>& ok,
               double step) {
    if (path.segmentCount() < 1) {
        return std::nullopt;
    }
    const LoopMeasure m = measure(path);
    const auto okAt = [&](double s) {
        return ok(pointAt(path, m, s), directionAt(path, m, s));
    };
    const int n = std::max(2, static_cast<int>(std::ceil(m.length / std::max(step, 1e-3))));
    std::vector<std::pair<double, double>> kept;
    bool was = okAt(0.0);
    double from = 0.0;
    for (int k = 1; k <= n; ++k) {
        const double s = m.length * k / n;
        const bool is = okAt(s);
        if (is != was) {
            double a = m.length * (k - 1) / n;
            double b = s;
            while (b - a > 1e-4) {
                const double mid = 0.5 * (a + b);
                (okAt(mid) == was ? a : b) = mid;
            }
            if (was) {
                kept.emplace_back(from, a);
            } else {
                from = b;
            }
        }
        was = is;
    }
    if (was) {
        kept.emplace_back(from, m.length);
    }
    if (kept.size() == 1 && kept.front().first <= 0.0 && kept.front().second >= m.length) {
        return std::nullopt;
    }
    std::vector<Polyline> out;
    const bool overStart = path.isClosed() && kept.size() > 1 && kept.front().first <= 0.0 &&
                           kept.back().second >= m.length;
    for (std::size_t k = overStart ? 1 : 0; k < kept.size(); ++k) {
        Polyline run = stretchOf(path, m, kept[k].first, kept[k].second);
        if (overStart && k + 1 == kept.size()) {
            const Polyline rest = stretchOf(path, m, 0.0, kept.front().second);
            run.vertices().pop_back();
            run.vertices().insert(run.vertices().end(), rest.vertices().begin(),
                                  rest.vertices().end());
        }
        // What is too short to be more than where two walls meet is left.
        if (run.length() > 0.01) {
            out.push_back(std::move(run));
        }
    }
    return out;
}

/// Follows `loop` from arc length s0 to s1 (s0 <= s1, within [0, length]), z going linearly
/// from z0 to z1; arcs stay arcs (helical where z changes). The tool is at s0 already.
void followPiece(toolpath::PathBuilder& b, const Polyline& loop, const LoopMeasure& m, double s0,
                 double s1, double z0, double z1, toolpath::FeedClass fc, double feedRate) {
    const auto& v = loop.vertices();
    const std::size_t segments = loop.segmentCount();
    const auto zAt = [&](double s) {
        return s1 - s0 > 1e-12 ? z0 + (z1 - z0) * (s - s0) / (s1 - s0) : z1;
    };
    for (std::size_t i = 0; i < segments; ++i) {
        const double a = m.at[i];
        const double e = m.at[i + 1];
        if (e <= s0 + 1e-12 || a >= s1 - 1e-12) {
            continue;
        }
        const double to = std::min(e, s1);
        const Vec2 q = pointAt(loop, m, to);
        const Vec3 target(q.x(), q.y(), zAt(to));
        const Vec2& pa = v[i].p;
        const Vec2& pb = v[(i + 1) % v.size()].p;
        if (const auto g = geom2d::arcFromBulge(pa, pb, v[i].bulge)) {
            b.arc(target, g->center, g->sweep < 0.0, fc, feedRate);
        } else {
            b.feed(target, fc, feedRate);
        }
    }
}

/// Follows a closed loop at height z, going over the tabs in `spans` (sorted, apart, within the
/// loop) at `tabTop`: straight up and down, or on ramps `ramp` long that start on the floor
/// `floorZ` (the tool meets them where they reach z). Every move is at the cut feed, but straight
/// down into what the tab's side leaves uncut at the plunge feed (both the user's, ADR-0004).
/// An open run's spans may reach past its ends: it starts and ends over those, `startZ` high.
void followOverTabs(toolpath::PathBuilder& b, const Polyline& loop, const LoopMeasure& m,
                    const std::vector<std::pair<double, double>>& spans, double z, double floorZ,
                    double tabTop, double ramp, const Feeds& feeds, double startZ) {
    using toolpath::FeedClass;
    const double feedRate = feeds.cut;
    const Vec2 first = loop.vertices().front().p;
    b.feed(Vec3(first.x(), first.y(), startZ), FeedClass::Cut, feedRate);
    // What of a stretch is on the path, and whether a step is.
    const auto piece = [&](double from, double to, double z0, double z1) {
        const double a = std::max(from, 0.0);
        const double e = std::min(to, m.length);
        const double slope = to > from ? (z1 - z0) / (to - from) : 0.0;
        if (from >= 0.0 && to <= m.length) {
            followPiece(b, loop, m, from, to, z0, z1, FeedClass::Cut, feedRate);
        } else if (e > a) {
            followPiece(b, loop, m, a, e, z0 + slope * (a - from), z0 + slope * (e - from),
                        FeedClass::Cut, feedRate);
        }
    };
    const auto on = [&](double at) {
        return at >= 0.0 && at <= m.length;
    };
    const double rise = tabTop - floorZ > 1e-12 ? ramp * (z - floorZ) / (tabTop - floorZ) : 0.0;
    double s = 0.0;
    for (const auto& [a, e] : spans) {
        const double up0 = a + rise;
        const double up1 = a + ramp;
        const double down0 = e - ramp;
        const double down1 = e - rise;
        piece(s, up0, z, z);
        if (ramp > 0.0) {
            piece(up0, up1, z, tabTop);
        } else if (on(up0)) {
            const Vec2 q = pointAt(loop, m, up0);
            b.feed(Vec3(q.x(), q.y(), tabTop), FeedClass::Cut, feedRate);
        }
        piece(up1, down0, tabTop, tabTop);
        if (ramp > 0.0) {
            piece(down0, down1, tabTop, z);
        } else if (on(down1)) {
            const Vec2 q = pointAt(loop, m, down1);
            b.feed(Vec3(q.x(), q.y(), z), FeedClass::Plunge, feeds.plunge);
        }
        s = down1;
    }
    piece(s, m.length, z, z);
}

/// The height followOverTabs goes at arc length `at` on a pass at height z.
double heightOverTabs(const std::vector<std::pair<double, double>>& spans, double at, double z,
                      double floorZ, double tabTop, double ramp) {
    double height = z;
    for (const auto& [a, e] : spans) {
        if (at > a && at < e) {
            const double in = std::min(at - a, e - at);
            const double share = ramp > 0.0 ? std::min(1.0, in / ramp) : 1.0;
            height = std::max(height, floorZ + share * (tabTop - floorZ));
        }
    }
    return height;
}

/// The most heightOverTabs gives from arc length `from` to `to`.
double highestOverTabs(const std::vector<std::pair<double, double>>& spans, double from, double to,
                       double z, double floorZ, double tabTop, double ramp) {
    double height = z;
    for (const auto& [a, e] : spans) {
        const double at = std::clamp(0.5 * (a + e), from, to);
        height = std::max(height, heightOverTabs({{a, e}}, at, z, floorZ, tabTop, ramp));
    }
    return height;
}

/// The tabs an open run of a closed outline's pass goes over (#656): what followOverTabs takes.
struct RunTabs {
    std::vector<std::pair<double, double>> spans; ///< Along the run; some past its ends.
    double floorZ = 0.0;
    double tabTop = 0.0;
    double ramp = 0.0;
    double inZ = 0.0; ///< The height of the leads, over a tab at the run's end or beside it.
    double outZ = 0.0;
};

/// The stretches `halfSpan` either side of the `tabs` on the closed `loop`, along its open `run`:
/// those that come within `reach` of it, sorted, the ones that overlap as one.
std::vector<std::pair<double, double>> tabSpansOnRun(const Polyline& loop, const Polyline& run,
                                                     const std::vector<Vec2>& tabs, double halfSpan,
                                                     double reach) {
    const LoopMeasure m = measure(loop);
    const double length = measure(run).length;
    const double from = arcLengthAt(loop, m, run.vertices().front().p);
    std::vector<std::pair<double, double>> found;
    for (const Vec2& q : tabs) {
        const double at = arcLengthAt(loop, m, q) - from;
        for (const double turn : {-m.length, 0.0, m.length}) {
            if (at + turn + halfSpan > -reach && at + turn - halfSpan < length + reach) {
                found.emplace_back(at + turn - halfSpan, at + turn + halfSpan);
            }
        }
    }
    std::sort(found.begin(), found.end());
    std::vector<std::pair<double, double>> out;
    for (const auto& span : found) {
        if (!out.empty() && span.first <= out.back().second) {
            out.back().second = std::max(out.back().second, span.second);
        } else {
            out.push_back(span);
        }
    }
    return out;
}

/// The loops of one pass of a contour along the offset area `pathArea`, as they run from where
/// they start: each region's outline (inside: its holes too), the way the cut direction gives.
std::vector<Polyline> closedPassPaths(const geom2d::Regions& pathArea, bool outside, bool climb,
                                      const std::optional<Vec2>& start, double tol,
                                      bool keepLines) {
    std::vector<Polyline> out;
    for (const auto& region : pathArea) {
        std::vector<const Polyline*> selected{&region.outer};
        if (!outside) {
            for (const auto& h : region.holes) {
                selected.push_back(&h);
            }
        }
        for (const Polyline* raw : selected) {
            Polyline path = keepLines
                                ? geom2d::fitArcsKeepingLines(raw->discretize(tol), true, 2.0 * tol)
                                : geom2d::fitArcs(raw->discretize(tol), true, 2.0 * tol);
            // Region orientation keeps the region's inside on the left. Climb milling (M03)
            // needs the material on the right: outside profiles reverse, inside ones do not.
            if (outside == climb) {
                path.reverse();
            }
            out.push_back(
                geom2d::restartAtNearest(path, start ? *start : detail::preferredStart(path)));
        }
    }
    return out;
}

/// The paths of one pass beside an open contour (`path`, extended), `distance` from it on its
/// side, as they run.
std::vector<Polyline> openPassPaths(const Polyline& path, bool left, bool forward, double distance,
                                    double tol, bool keepLines) {
    std::vector<Polyline> pieces =
        traceOffset(path, (left ? 1.0 : -1.0) * distance, tol, keepLines);
    if (!forward) {
        std::reverse(pieces.begin(), pieces.end());
    }
    std::vector<Polyline> out;
    for (Polyline& piece : pieces) {
        Polyline p = keepLines
                         ? geom2d::fitArcsKeepingLines(piece.discretize(tol), false, 2.0 * tol)
                         : geom2d::fitArcs(piece.discretize(tol), false, 2.0 * tol);
        if (!forward) {
            p.reverse();
        }
        if (p.segmentCount() > 0) {
            out.push_back(std::move(p));
        }
    }
    return out;
}

/// The levels from `topZ` down to `floorZ`; one at the floor when the top is not above it.
std::vector<double> levelsOrFloor(double topZ, double floorZ, double stepDown) {
    std::vector<double> levels = depthLevels(topZ, floorZ, stepDown);
    if (levels.empty()) {
        levels.push_back(floorZ);
    }
    return levels;
}

/// Where collision detection keeps the tool out at tip height `z` (DL-0034): the tool-centre
/// regions of every keep-out, united.
geom2d::Regions keepOutAt(const std::vector<KeepOut>& keepOut, double z,
                          const geom2d::ClipOptions& clip) {
    geom2d::Regions all;
    for (const KeepOut& k : keepOut) {
        if (k.at) {
            all = geom2d::unite(all, k.at(z), clip);
        }
    }
    return all;
}

/// Where a pass that runs into the keep-out `keep` is cut (#232): its stretches outside `room`
/// (`keep` grown by the reach of the leads, so that they fit beside it), each the way the path
/// runs. Unset when `keep` leaves all of it, so the pass is cut as it is. A closed loop cut open
/// gives open stretches; the one over its start is one stretch.
std::optional<std::vector<Polyline>> runsAround(const Polyline& path, const geom2d::Regions& keep,
                                                const geom2d::Regions& room, double tol) {
    if (keep.empty()) {
        return std::nullopt;
    }
    const geom2d::Aabb2 box = path.bounds();
    const bool near = std::any_of(keep.begin(), keep.end(), [&](const geom2d::Region& piece) {
        const geom2d::Aabb2 b = piece.bounds();
        return b.min.x() <= box.max.x() && b.max.x() >= box.min.x() && b.min.y() <= box.max.y() &&
               b.max.y() >= box.min.y();
    });
    if (!near) {
        return std::nullopt;
    }
    std::vector<Vec2> pts = path.discretize(tol);
    if (path.isClosed() && !pts.empty()) {
        pts.push_back(pts.front());
    }
    const auto length = [](const std::vector<Vec2>& q) {
        double l = 0.0;
        for (std::size_t k = 1; k < q.size(); ++k) {
            l += (q[k] - q[k - 1]).norm();
        }
        return l;
    };
    double kept = 0.0;
    for (const auto& run : geom2d::clipPaths({pts}, keep, false, {tol})) {
        kept += length(run);
    }
    // Left whole when the keep-out takes nothing of it (to Clipper's precision): any stretch it
    // takes, however short, is not cut.
    if (kept >= length(pts) - 1e-4) {
        return std::nullopt;
    }
    std::vector<std::vector<Vec2>> runs = geom2d::clipPaths({pts}, room, false, {tol});
    // Cut open, a loop's stretch over its start comes back as two pieces, one from the start
    // and one to it, in no promised order: found by their ends and made one stretch. Only when
    // the start itself is clear of `room`, and each piece ends at it to Clipper's precision
    // (1e-6 mm): a keep-out on the start, however small, keeps them two runs.
    const double join = 1e-4;
    if (path.isClosed() && runs.size() > 1 && !detail::anyContains(room, pts.front(), tol)) {
        const auto atStart = [&](const Vec2& q) {
            return (q - pts.front()).norm() < join;
        };
        const auto from = std::find_if(runs.begin(), runs.end(),
                                       [&](const auto& run) { return atStart(run.front()); });
        const auto to = std::find_if(runs.begin(), runs.end(),
                                     [&](const auto& run) { return atStart(run.back()); });
        if (from != runs.end() && to != runs.end() && from != to) {
            to->insert(to->end(), from->begin() + 1, from->end());
            runs.erase(from);
        }
    }
    // In the order the path runs (as Clipper does not promise one): by where each starts along it.
    std::vector<double> at{0.0};
    for (std::size_t k = 1; k < pts.size(); ++k) {
        at.push_back(at.back() + (pts[k] - pts[k - 1]).norm());
    }
    const auto along = [&](const Vec2& q) {
        double best = std::numeric_limits<double>::infinity();
        double s = 0.0;
        for (std::size_t k = 1; k < pts.size(); ++k) {
            const Vec2 ab = pts[k] - pts[k - 1];
            const double l2 = ab.squaredNorm();
            const double t = l2 > 0.0 ? std::clamp((q - pts[k - 1]).dot(ab) / l2, 0.0, 1.0) : 0.0;
            const double d = (pts[k - 1] + t * ab - q).norm();
            if (d < best) {
                best = d;
                s = at[k - 1] + t * std::sqrt(l2);
            }
        }
        return s;
    };
    std::vector<std::pair<double, std::size_t>> order;
    for (std::size_t k = 0; k < runs.size(); ++k) {
        order.emplace_back(runs[k].empty() ? 0.0 : along(runs[k].front()), k);
    }
    std::sort(order.begin(), order.end());
    std::vector<Polyline> out;
    for (const auto& entry : order) {
        const std::vector<Vec2>& run = runs[entry.second];
        if (run.size() >= 2 && length(run) > 2.0 * tol) {
            out.push_back(Polyline::fromPoints(run, false));
        }
    }
    return out;
}

/// The lead arc of a contour with a tool of `diameter` [mm]: the user's, else the default. In
/// control the tool follows its inside, so one no larger than the tool's radius is refused.
double contourLeadRadius(const ContourParams& p, double diameter) {
    if (p.compensation != CompensationMode::Control) {
        return p.leadRadius.value_or(kContourLeadShare * diameter);
    }
    const double radius = p.leadRadius.value_or(kControlLeadShare * diameter);
    if (radius <= 0.5 * diameter + 1e-9) {
        throw Error(ErrorCode::InvalidArgument,
                    fmt::format("the Lead radius is {:g} mm: with In control it must be larger "
                                "than the tool's radius, {:g} mm",
                                radius, 0.5 * diameter));
    }
    return radius;
}

/// Whether In control's offset can come off along the lead-out line of `s`: the tool's centre goes
/// from its radius `r` behind the line's start to the line's end, and keeps `centreClear` all the
/// way, checked every `step`.
bool offsetComesOffClear(const detail::LeadEnd& e, const detail::LeadShape& s, double r,
                         const detail::LeadClear& centreClear, double step) {
    detail::LeadPiece sweep;
    for (const detail::LeadPiece& piece : detail::leadOutPieces(e, {s.arc, s.line, 0.0})) {
        sweep.from = piece.from - r * Vec3(e.tangent.x(), e.tangent.y(), 0.0);
        sweep.to = piece.to;
    }
    return detail::leadFits({sweep}, false, centreClear, step);
}

/// The leads of an In control run whose lead lines the whole tool clears (DL-0142).
struct ControlLeads {
    double arc = 0.0; ///< 0: none fits, and the cut is clear without them.
    double lineIn = 0.0;
    double lineOut = 0.0;
};

/// Fits In control's lead lines, `wanted` long, to the whole tool of radius `r`. On the way in its
/// centre goes from the line's start to its radius beside the line's end, and on the way out back
/// from its radius beside the line to the line's end, or, where that leaves `centreClear`, along
/// beside the line. A line on which that cuts the part (`partClear`) is halved until it does not,
/// down to kControlLeadShare of the tool's diameter; refused when that cuts it too.
/// `arc` is the lead arc that fits the program (`programClear`) with the whole line; 0 when none
/// does, and then one from `maxArc` down to `minArc` is fitted with the lines, unless `path` can be
/// cut without leads. `arcClear` says whether the tool keeps off the whole part along an arc.
ControlLeads fitControlLeads(const Polyline& path, const detail::LeadEnd& atIn,
                             const detail::LeadEnd& atOut, double arc, double maxArc, double minArc,
                             double wanted, double r, const detail::LeadClear& programClear,
                             const detail::LeadClear& centreClear,
                             const detail::LeadClear& partClear,
                             const std::function<bool(double)>& arcClear, double step,
                             const char* otherwise) {
    using namespace detail;
    const auto sweepClear = [&](const Vec3& from, const Vec3& to) {
        LeadPiece sweep;
        sweep.from = from;
        sweep.to = to;
        return leadFits({sweep}, true, partClear, step) && partClear(to);
    };
    const auto beside = [r](const LeadEnd& e, double along) {
        return Vec3(along * r * e.tangent.x(), along * r * e.tangent.y(), 0.0);
    };
    const auto inFits = [&](double a, double line) {
        const LeadPiece l = leadInPieces(atIn, {a, line, 0.0}).front();
        return sweepClear(l.from, l.to + beside(atIn, 1.0));
    };
    const auto outFits = [&](double a, double line) {
        const LeadShape shape{a, line, 0.0};
        const LeadPiece l = leadOutPieces(atOut, shape).back();
        const Vec3 off = beside(atOut, -1.0);
        return offsetComesOffClear(atOut, shape, r, centreClear, step) ||
               sweepClear(l.from + off, l.to + off);
    };
    // The longest line that fits, halving; none when the shortest does not.
    const double least = std::min(wanted, 2.0 * kControlLeadShare * r);
    const auto longest = [&](const auto& fits, double a) {
        double line = wanted;
        while (!fits(a, line)) {
            if (line <= least) {
                return 0.0;
            }
            line = std::max(least, 0.5 * line);
        }
        return line;
    };
    ControlLeads out;
    if (arc > 0.0) {
        out = {arc, longest(inFits, arc), longest(outFits, arc)};
    } else {
        // Without leads the tool goes down on the path's start, and its offset comes on along the
        // first line.
        const auto& v = path.vertices();
        const Vec2 to = std::abs(v.front().bulge) > 1e-12 ? v.front().p
                                                          : Vec2(v[1 % v.size()].p + r * atIn.side);
        if (sweepClear(atIn.at, Vec3(to.x(), to.y(), atIn.at.z()))) {
            return {};
        }
        const auto inFitsToo = [&](double a, double line) {
            return leadFits(leadInPieces(atIn, {a, line, 0.0}), true, programClear, step) &&
                   arcClear(a) && inFits(a, line);
        };
        const auto outFitsToo = [&](double a, double line) {
            return leadFits(leadOutPieces(atOut, {a, line, 0.0}), false, programClear, step) &&
                   arcClear(a) && outFits(a, line);
        };
        for (double a = maxArc;; a = std::max(minArc, 0.5 * a)) {
            out = {a, longest(inFitsToo, a), longest(outFitsToo, a)};
            if ((out.lineIn > 0.0 && out.lineOut > 0.0) || a <= minArc) {
                break;
            }
        }
    }
    if (out.lineIn <= 0.0 || out.lineOut <= 0.0) {
        throw Error(ErrorCode::InvalidArgument,
                    fmt::format("the lead-{} line would gouge the part, even {:g} mm long: {}",
                                out.lineIn <= 0.0 ? "in" : "out", least, otherwise));
    }
    return out;
}

/// How far the part may come over the tool's tip where it only touches it [mm].
constexpr double kTouches = 0.01;

/// Says so, once for each length, when In control's lead lines are cut shorter than set.
void warnShorterLines(toolpath::Toolpath& tp, const ControlLeads& leads, double wanted) {
    const auto once = [&](const char* which, double line) {
        const std::string text = fmt::format(
            "lead-{} line shortened to {:g} mm where it would gouge the part", which, line);
        if (line > 0.0 && line < wanted - 1e-9 &&
            std::find(tp.warnings.begin(), tp.warnings.end(), text) == tp.warnings.end()) {
            tp.warnings.push_back(text);
        }
    };
    once("in", leads.lineIn);
    once("out", leads.lineOut);
}

const char* const kOtherStart = "choose another start point or a smaller tool";
const char* const kOtherEnds = "change the contour's extension or choose a smaller tool";

const char* const kKeepsCompensation =
    "compensation goes off on the retract, with no vertical lead-out, where the lead-out line "
    "would gouge the part";

/// The control's compensation on `tp` for a tool on the left of its travel, or on its right.
void compensate(toolpath::Toolpath& tp, CompensationMode mode, bool toolOnLeft) {
    using toolpath::Compensation;
    if (mode == CompensationMode::Computer) {
        return;
    }
    const bool left = toolOnLeft != (mode == CompensationMode::InverseWear);
    tp.compensation = left ? Compensation::Left : Compensation::Right;
    tp.wearOnly = mode != CompensationMode::Control;
}

/// Says so when In control has no lead line, and when the vertical arcs asked for are left out for
/// want of one (DL-0142).
void warnNoLine(toolpath::Toolpath& tp, const ContourParams& p, double diameter) {
    if (p.compensation == CompensationMode::Control && p.leadLength <= 0.0) {
        tp.warnings.push_back("Lead line length is 0: In control cuts into the wall where the "
                              "compensation comes on");
    }
    const double unset = kVerticalLeadShare * diameter;
    if (p.compensation != CompensationMode::Computer && p.leadLength <= 0.0 &&
        std::max(p.verticalLeadIn.value_or(unset), p.verticalLeadOut.value_or(unset)) > 1e-6) {
        tp.warnings.push_back("vertical leads need a Lead line length");
    }
}

/// The lead sizes a pass's runs are fitted from [mm].
struct RunLeads {
    double radius = 0.0;    ///< Wanted horizontal arc.
    double minRadius = 0.0; ///< Smallest arc that may be used.
    double toolRadius = 0.0;
    double line = 0.0; ///< Straight approach beyond the arc.
    double verticalIn = 0.0;
    double verticalOut = 0.0;
    /// With no arc wanted the line stays, square on to the cut: G41/G42 needs it (DL-0142).
    bool lineAlone = false;
    /// G41/G42 comes on along the line and goes off along the one out, so the vertical arcs are
    /// beyond a line, or left out.
    bool verticalNeedsLine = false;

    /// How far from where it meets the cut a lead reaches in plan: back along the cut by the
    /// arc, out to the air by the arc, the line and the vertical arc.
    double reach() const {
        return std::hypot(radius, radius + line + std::max(verticalIn, verticalOut));
    }
};

/// Whether the tool's centre may be at a point for the part itself (ContourParams::partTip), for a
/// cut whose tool's centre starts or ends at `centres`: where the Bottom is under the edges
/// followed and the cut runs in the floor there, the leads may too. Empty without the part.
detail::LeadClear clearOfPart(const ContourParams& p, const std::vector<Vec2>& centres) {
    if (!p.partTip) {
        return {};
    }
    double floor = -std::numeric_limits<double>::infinity();
    for (const Vec2& c : centres) {
        floor = std::max(floor, p.partTip(c));
    }
    floor = std::min(floor, p.geometryZ);
    return [&p, floor](const Vec3& q) {
        return p.partTip(q.head<2>()) <= std::max(q.z(), floor) + kTouches;
    };
}

/// `a` and `b`, either of which may be empty.
detail::LeadClear both(const detail::LeadClear& a, const detail::LeadClear& b) {
    if (!a || !b) {
        return a ? a : b;
    }
    return [a, b](const Vec3& q) {
        return a(q) && b(q);
    };
}

/// In control: whether the tool's centre, its radius `r` inside the programmed lead arcs of radius
/// `arc`, keeps to `clear` along both.
bool controlArcsClear(const detail::LeadEnd& atIn, const detail::LeadEnd& atOut, double arc,
                      double r, const detail::LeadClear& clear, double step) {
    if (!clear || arc <= 0.0) {
        return true;
    }
    const auto inside = [&](const detail::LeadEnd& e, const detail::LeadPiece& piece) {
        const Vec3 centre = e.at + arc * Vec3(e.side.x(), e.side.y(), 0.0);
        const int n = std::max(12, static_cast<int>(std::ceil(0.5 * kPi * arc / step)));
        for (int k = 0; k <= n; ++k) {
            const Vec3 q = piece.at(static_cast<double>(k) / n);
            if (!clear(q + (r / arc) * (centre - q))) {
                return false;
            }
        }
        return true;
    };
    const detail::LeadShape form{arc, 0.0, 0.0};
    return inside(atIn, detail::leadInPieces(atIn, form).front()) &&
           inside(atOut, detail::leadOutPieces(atOut, form).front());
}

/// Where else a closed path could start, best first: along its straight segments, the middles
/// first, the longest's first of all, then the same along its arcs, but first where they run along
/// X or Y (the vertical leads there are in the XZ or YZ plane, so they stay arcs).
std::vector<Vec2> otherStarts(const Polyline& path, double spacing) {
    struct Segment {
        double from;
        double length;
    };
    const LoopMeasure m = measure(path);
    std::vector<Vec2> out;
    for (const bool arcs : {false, true}) {
        std::vector<Segment> segments;
        for (std::size_t i = 0; i < path.segmentCount(); ++i) {
            const double length = m.at[i + 1] - m.at[i];
            // Short pieces of a curve are left to their neighbours.
            if ((std::abs(path.vertices()[i].bulge) > 1e-12) == arcs && length >= 0.1 * spacing) {
                segments.push_back({m.at[i], length});
            }
        }
        std::stable_sort(segments.begin(), segments.end(),
                         [](const Segment& a, const Segment& b) { return a.length > b.length; });
        for (std::size_t i = 0; arcs && i < path.segmentCount(); ++i) {
            const auto& v = path.vertices();
            const auto g = geom2d::arcFromBulge(v[i].p, v[(i + 1) % v.size()].p, v[i].bulge);
            for (int k = -8; g && k <= 8; ++k) {
                const double along = (0.5 * kPi * k - g->startAngle) / g->sweep;
                if (along >= 0.0 && along < 1.0) {
                    out.push_back(g->pointAt(along));
                }
            }
        }
        for (const Segment& s : segments) {
            out.push_back(pointAt(path, m, s.from + 0.5 * s.length));
        }
        for (const Segment& s : segments) {
            const int n = static_cast<int>(std::ceil(s.length / spacing));
            for (int k = 0; k < n; ++k) {
                out.push_back(pointAt(path, m, s.from + s.length * (k + 0.5) / n));
            }
        }
    }
    return out;
}

/// The stretches of a pass's `path` (`toolOnLeft` of its travel) where the tool, its centre
/// `offset` beside the path (In control) or on it, keeps `distance` from the floor's other walls
/// and off the part at `z`. Unset: all of it, and always without walls.
std::optional<std::vector<Polyline>> stretchesOffWalls(const Polyline& path, const ContourParams& p,
                                                       bool toolOnLeft, double offset,
                                                       double distance, double z, double r,
                                                       double tol) {
    if (p.walls.empty()) {
        return std::nullopt;
    }
    return stretchesWhere(
        path,
        [&](const Vec2& q, const Vec2& t) {
            const Vec2 side = toolOnLeft ? Vec2(-t.y(), t.x()) : Vec2(t.y(), -t.x());
            const Vec2 centre = q + offset * side;
            return std::all_of(p.walls.begin(), p.walls.end(),
                               [&](const Polyline& w) {
                                   return geom2d::closestPoint(w, centre).distance >=
                                          distance - 4.0 * tol;
                               }) &&
                   (!p.partTip || p.partTip(centre) <= std::max(z, p.geometryZ) + kTouches);
        },
        0.5 * std::sqrt(8.0 * r * tol));
}

/// How far apart a lead line without an arc, and with G41/G42 a vertical arc, is checked, so that
/// nothing it crosses is missed: what the tool's centre keeps out of is nowhere sharper than the
/// tool's radius `r`, so a stretch this long cuts at most `tol` into it.
double wholeLineStep(double r, double tol) {
    return std::sqrt(8.0 * r * tol);
}

/// Which leads a run could not have, for the warnings.
struct LeadsLost {
    bool lead = false;
    bool vertical = false;
    bool offOnRetract = false; ///< The compensation stays on along the lead-out line.
    bool smallerLead = false;  ///< Cut, on a smaller arc than the one set.
    bool smallerVertical = false;
    ControlLeads control; ///< In control's, for warnShorterLines.
};

/// Whether a lead is cut on a smaller arc than the one wanted.
bool madeSmaller(double radius, double wanted) {
    return radius > 1e-6 && radius < wanted - 1e-9;
}

/// Says so, once for each kind, when leads are cut smaller than set.
void warnSmallerLeads(toolpath::Toolpath& tp, const ContourParams& p, bool lead, bool vertical) {
    const auto once = [&](bool smaller, const char* text) {
        if (smaller && p.warnSmallerLeads &&
            std::find(tp.warnings.begin(), tp.warnings.end(), text) == tp.warnings.end()) {
            tp.warnings.emplace_back(text);
        }
    };
    once(lead, "lead-in/out made smaller where it would gouge the part");
    once(vertical, "vertical lead-in/out made smaller where it would gouge the part");
}

/// Cuts an open run `path` of a pass at `z` as every open pass is cut: by rapid down over its
/// lead-in to `approach(vertical)` (given the lead-in's vertical arc), in by the lead-in, along
/// the run at the cut feed, out by the lead-out and up to `retract`. Each lead is as large as fits
/// (halving) where `clear` holds; `air` is the air side across a direction of travel. A lead is
/// reported lost, or smaller, only where `gouge` (when set, else `clear`) refuses it.
/// `centreClear`, when set, is where the tool's centre may be before G41/G42 comes on and after it
/// goes off: the vertical arcs keep to it, and the compensation goes off along the lead-out line
/// only where the tool keeps to it on the way (else on the retract, without a vertical arc). A lead
/// line without an arc, and with G41/G42 a vertical arc, is checked every `lineStep`.
/// `partClear`, when set, is where the tool's centre leaves the part itself alone: every vertical
/// arc is checked against it all along, and In control's lead lines are fitted to it
/// (fitControlLeads, `otherwise` being what its refusal suggests).
/// All of them keep off the whole part too (`p.partTip`), where the tool's centre goes.
/// With `tabs` the run goes over them, its leads at their height where a tab is in their way.
LeadsLost cutRun(toolpath::PathBuilder& b, const Polyline& path, double z, const RunLeads& want,
                 const ContourParams& p, const std::function<Vec2(const Vec2&)>& air,
                 const detail::LeadClear& outlineClear, const detail::LeadClear& outlineGouge,
                 const detail::LeadClear& outlineCentre, const detail::LeadClear& outlinePart,
                 const char* otherwise, const std::function<double(double)>& approach,
                 double lineStep, double retract, const Feeds& feeds, double tol,
                 const RunTabs* tabs = nullptr) {
    using namespace detail;
    const Vec2 s = path.vertices().front().p;
    const Vec2 e = path.vertices().back().p;
    const Vec2 ts = startTangentOf(path);
    const Vec2 te = endTangent(path);
    const LeadEnd atIn{Vec3(s.x(), s.y(), tabs ? tabs->inZ : z), ts, air(ts)};
    const LeadEnd atOut{Vec3(e.x(), e.y(), tabs ? tabs->outZ : z), te, air(te)};
    constexpr double kOneStep = std::numeric_limits<double>::infinity();
    // In control the program runs on the contour, the tool's centre its radius beside it.
    const bool inControl = static_cast<bool>(outlineCentre);
    const double beside = inControl ? want.toolRadius : 0.0;
    const LeadClear offPart =
        clearOfPart(p, {s + beside * atIn.side, Vec2(e + beside * atOut.side)});
    const LeadClear clear = inControl ? outlineClear : both(outlineClear, offPart);
    const LeadClear gouge = !outlineGouge || inControl ? outlineGouge : both(outlineGouge, offPart);
    const LeadClear centreClear = inControl ? both(outlineCentre, offPart) : outlineCentre;
    const LeadClear partClear = outlinePart ? both(outlinePart, offPart) : outlinePart;
    const auto arcsOffPart = [&](double rh) {
        return !inControl || controlArcsClear(atIn, atOut, rh, want.toolRadius, offPart, lineStep);
    };
    const auto fitArc = [&](const LeadClear& ok) {
        return fitLead(want.radius, want.minRadius, [&](double rh) {
            const LeadShape h{rh, want.line, 0.0};
            const double step = offPart ? lineStep : kOneStep;
            return leadFits(leadInPieces(atIn, h), true, ok, step) &&
                   leadFits(leadOutPieces(atOut, h), false, ok, step) && arcsOffPart(rh);
        });
    };
    double rl = fitArc(clear);
    LeadsLost lost;
    const bool control = centreClear && partClear && want.line > 0.0;
    if (control) {
        lost.control = fitControlLeads(path, atIn, atOut, rl, want.radius, want.minRadius,
                                       want.line, want.toolRadius, clear, centreClear, partClear,
                                       arcsOffPart, lineStep, otherwise);
        rl = lost.control.arc;
    }
    const bool alone = want.lineAlone && want.radius <= 1e-6 && want.line > 0.0;
    const auto lineFits = [&](const LeadClear& ok) {
        const LeadShape h{0.0, want.line, 0.0};
        return leadFits(leadInPieces(atIn, h), true, ok, lineStep) &&
               leadFits(leadOutPieces(atOut, h), false, ok, lineStep);
    };
    const bool line = alone ? lineFits(clear) : rl > 0.0;
    lost.lead = alone ? !line && (!gouge || !lineFits(gouge))
                      : rl <= 0.0 && want.radius > 1e-6 && (!gouge || fitArc(gouge) <= 0.0);
    lost.smallerLead =
        madeSmaller(rl, want.radius) && (!gouge || fitArc(gouge) < want.radius - 1e-9);
    LeadShape in{rl, line ? want.line : 0.0, 0.0};
    LeadShape out = in;
    if (control) {
        in.line = lost.control.lineIn;
        out.line = lost.control.lineOut;
    }
    // Straight on, the vertical arcs run along the path's own line: each point is tested a
    // little towards the air.
    const auto above = [&](const LeadClear& ok, const Vec2& n) {
        return LeadClear([&ok, n, tol](const Vec3& q) {
            return ok(Vec3(q.x() + 4.0 * tol * n.x(), q.y() + 4.0 * tol * n.y(), q.z()));
        });
    };
    out.keepsCompensation =
        centreClear && out.line > 0.0 &&
        !offsetComesOffClear(atOut, out, want.toolRadius, centreClear, lineStep);
    lost.offOnRetract = out.keepsCompensation;
    const bool arcs = !want.verticalNeedsLine || in.line > 0.0;
    const double wantedIn = arcs ? want.verticalIn : 0.0;
    const double wantedOut = arcs && !out.keepsCompensation ? want.verticalOut : 0.0;
    const auto fitVertical = [&](const LeadClear& ok, bool lead) {
        const LeadEnd& at = lead ? atIn : atOut;
        const LeadClear partAbove = above(partClear, at.side);
        // (Either will do: a lead that only grazes the part does not cut it.)
        const LeadClear arcLeavesPart = [&](const Vec3& q) {
            return !partClear || partClear(q) || partAbove(q);
        };
        return fitLead(lead ? wantedIn : wantedOut, 1e-6, [&](double rv) {
            LeadShape v = lead ? in : out;
            v.vertical = rv;
            const std::vector<LeadPiece> pieces = lead ? leadInPieces(at, v) : leadOutPieces(at, v);
            const LeadPiece& arc = lead ? pieces.front() : pieces.back();
            const LeadClear okAbove = above(ok, at.side);
            return leadFits(pieces, lead, okAbove, kOneStep) &&
                   (!want.verticalNeedsLine || leadFits({arc}, lead, okAbove, lineStep)) &&
                   leadFits({arc}, lead, arcLeavesPart, lineStep) &&
                   (!centreClear || leadFits({arc}, lead, centreClear, lineStep));
        });
    };
    in.vertical = fitVertical(clear, true);
    out.vertical = fitVertical(clear, false);
    lost.vertical =
        (!arcs && lost.lead && std::max(want.verticalIn, want.verticalOut) > 1e-6) ||
        (wantedIn > 1e-6 && in.vertical <= 0.0 && (!gouge || fitVertical(gouge, true) <= 0.0)) ||
        (wantedOut > 1e-6 && out.vertical <= 0.0 && (!gouge || fitVertical(gouge, false) <= 0.0));
    lost.smallerVertical = (madeSmaller(in.vertical, wantedIn) &&
                            (!gouge || fitVertical(gouge, true) < wantedIn - 1e-9)) ||
                           (madeSmaller(out.vertical, wantedOut) &&
                            (!gouge || fitVertical(gouge, false) < wantedOut - 1e-9));
    enterByLead(b, atIn, in, retract, approach(in.vertical), feeds, tol);
    if (tabs) {
        const LoopMeasure m = measure(path);
        const auto heightAt = [&](double at) {
            return heightOverTabs(tabs->spans, at, z, tabs->floorZ, tabs->tabTop, tabs->ramp);
        };
        const double first = heightAt(0.0);
        if (tabs->inZ > first) {
            b.feed(Vec3(s.x(), s.y(), first), toolpath::FeedClass::Plunge, feeds.plunge);
        }
        followOverTabs(b, path, m, tabs->spans, z, tabs->floorZ, tabs->tabTop, tabs->ramp, feeds,
                       first);
        if (tabs->outZ > heightAt(m.length)) {
            b.feed(atOut.at, toolpath::FeedClass::Cut, feeds.cut);
        }
    } else {
        b.follow(path, z, toolpath::FeedClass::Cut, feeds.cut);
    }
    leaveByLead(b, atOut, out, feeds.lead, tol);
    b.retractTo(retract);
    return lost;
}

} // namespace

std::vector<double> tabCentres(const geom2d::Polyline& loop, const ContourTabs& tabs,
                               double halfSpan, double seamMargin) {
    std::vector<double> centres;
    if (!tabs.enabled || !loop.isClosed() || loop.segmentCount() < 1) {
        return centres;
    }
    const LoopMeasure m = measure(loop);
    const double length = m.length;
    const int n = tabs.spacing > 0.0
                      ? std::max(1, static_cast<int>(std::lround(length / tabs.spacing)))
                      : tabs.count;
    if (n < 1 || length <= 1e-9) {
        return centres;
    }
    const std::size_t segments = loop.segmentCount();
    const double pitch = length / n;
    const double window = 0.4 * pitch;
    // What a tab costs where it is: over the loop's start (the leads) most, then over a corner,
    // then over each segment too short to hold it; ties go to the even position.
    const auto cost = [&](double s) {
        const double a = s - halfSpan;
        const double e = s + halfSpan;
        double c = 0.0;
        if (a < seamMargin || e > length - seamMargin) {
            c += 1e6;
        }
        for (std::size_t i = 1; i < segments; ++i) {
            if (m.corner[i] && m.at[i] > a && m.at[i] < e) {
                c += 1e3;
            }
        }
        for (std::size_t i = 0; i < segments; ++i) {
            if (m.at[i + 1] > a && m.at[i] < e && m.at[i + 1] - m.at[i] < 2.0 * halfSpan) {
                c += 10.0;
            }
        }
        return c;
    };
    constexpr int kSteps = 40; // candidates either side of the even position
    for (int k = 0; k < n; ++k) {
        const double even = (k + 0.5) * pitch;
        double best = even;
        double bestCost = cost(even);
        for (int j = 1; j <= kSteps && bestCost > 0.0; ++j) {
            for (const double sign : {-1.0, 1.0}) {
                const double offset = sign * window * j / kSteps;
                const double c = cost(even + offset) + std::abs(offset) / window;
                if (c < bestCost) {
                    best = even + offset;
                    bestCost = c;
                }
            }
        }
        centres.push_back(best);
    }
    return centres;
}

toolpath::Toolpath contour(const geom2d::Regions& shape, double topZ, double bottomZ,
                           const ContourParams& p, const Context& ctx) {
    using namespace detail;
    using geom2d::Polyline;
    using geom2d::Regions;
    using toolpath::FeedClass;
    const double r = requireMillingTool(ctx.tool);
    const double d = 2.0 * r;
    if (shape.empty()) {
        throw Error(ErrorCode::InvalidArgument, "contour needs a boundary");
    }
    if (p.passes < 1) {
        throw Error(ErrorCode::InvalidArgument, "contour needs at least one pass");
    }
    const double tol = ctx.chordTolerance;
    const geom2d::ClipOptions clip{tol};
    const bool outside = p.side == ContourSide::Outside;
    const bool climb = p.direction == CutDirection::Climb;
    const bool inControl = p.compensation == CompensationMode::Control;
    const bool compensated = p.compensation != CompensationMode::Computer;
    const bool wearOnly = compensated && !inControl;
    const double sign = outside ? 1.0 : -1.0;

    struct Loop {
        Polyline path;
        Regions centreArea;  ///< Where the tool centre may be (for lead checks), as "inside" test.
        Regions toolArea;    ///< In control: the same with the compensation off.
        bool allowedInside;  ///< true: centre must be inside centreArea; false: outside it.
        bool spring = false; ///< The spring pass: cut at the final level only.
        int pass = 0;        ///< The radial pass, farthest first.
        double extra = 0.0;  ///< How much farther from the wall than the final pass [mm].
        std::vector<Vec2> tabPoints;                     ///< Tab centres on the path.
        std::vector<std::pair<double, double>> tabSpans; ///< Lifted stretches (arc lengths).
        bool allTab = false; ///< The tabs cover the whole loop: nothing to cut below their top.
        /// Cut in these stretches only, off the floor's other walls; unset: all round.
        std::optional<std::vector<Polyline>> stretches = {};
    };
    std::vector<Loop> loops;
    std::size_t finalStart = 0; // the final pass's loops start here
    for (int pass = 0; pass < p.passes; ++pass) {
        finalStart = loops.size();
        const double extra = (p.passes - 1 - pass) * p.passSpacing; // farthest pass first
        const double centreDistance = r + p.stockToLeaveXY + extra;
        const double pathDistance = (inControl ? 0.0 : r) + p.stockToLeaveXY + extra;
        const Regions pathArea = geom2d::offset(shape, sign * pathDistance, clip);
        const Regions centreArea = geom2d::offset(shape, sign * centreDistance, clip);
        for (Polyline& path :
             closedPassPaths(pathArea, outside, climb, p.start, tol, p.keepLines)) {
            // With compensation in control the programmed path is the nominal contour, so leads
            // are checked against the nominal area rather than the tool-centre area.
            loops.push_back({std::move(path), inControl ? pathArea : centreArea,
                             inControl ? centreArea : Regions{}, !outside, false, pass, extra});
        }
    }
    // Where the tool's centre cuts into the part itself, whatever stock a pass leaves on it.
    const Regions partArea =
        p.checkWholeLeads
            ? geom2d::offset(shape, sign * (r + std::min(0.0, p.stockToLeaveXY)), clip)
            : Regions{};
    const detail::LeadClear partClear = p.checkWholeLeads ? detail::LeadClear([&](const Vec3& q) {
        return anyContains(partArea, q.head<2>(), tol) != outside;
    })
                                                          : detail::LeadClear{};
    // A top at or below the floor (an edge at the part's extreme, measured from it): one level.
    const auto levels = levelsOrFloor(topZ, bottomZ - p.bottomOffset + p.stockToLeaveZ, p.stepDown);
    topZ = std::max(topZ, levels.front());
    for (Loop& loop : loops) {
        loop.stretches =
            stretchesOffWalls(loop.path, p, climb, inControl ? r : 0.0,
                              r + p.stockToLeaveXY + loop.extra, levels.back(), r, tol);
    }
    std::erase_if(loops, [](const Loop& l) { return l.stretches && l.stretches->empty(); });
    finalStart = static_cast<std::size_t>(
        std::find_if(loops.begin(), loops.end(),
                     [&](const Loop& l) { return l.pass == p.passes - 1; }) -
        loops.begin());
    const double leadRadius = contourLeadRadius(p, d);
    // Vertical leads (DL-0094). G41/G42 starts and ends on a straight move in the plane: without a
    // lead line there is none between them and the cut, and they are left out (DL-0142).
    const bool noLine = compensated && p.leadLength <= 0.0;
    const double verticalIn =
        noLine ? 0.0 : std::max(0.0, p.verticalLeadIn.value_or(kVerticalLeadShare * d));
    const double verticalOut =
        noLine ? 0.0 : std::max(0.0, p.verticalLeadOut.value_or(kVerticalLeadShare * d));
    // Compensated arcs need a radius larger than the tool radius on the control.
    const double minLead = inControl ? std::min(kControlLeadShare * d, leadRadius) : 1e-6;
    const RunLeads runLeads{leadRadius, minLead,     r,        p.leadLength,
                            verticalIn, verticalOut, wearOnly, compensated};
    const double lineStep = wholeLineStep(r, tol);
    // The air side across a direction of travel: on the right for climb, on the left for
    // conventional (the material on the other).
    const auto airSide = [climb](const Vec2& t) {
        const Vec2 left(-t.y(), t.x());
        return climb ? left : Vec2(-left);
    };

    /// A loop's leads where its path starts.
    struct LoopLeads {
        detail::LeadEnd at;
        detail::LeadShape in;
        detail::LeadShape out;
        ControlLeads control;
        bool lead = false; ///< Lost.
        bool vertical = false;
        bool smallerLead = false;
        bool smallerVertical = false;
    };
    // The leads at the start of `path` (a loop's) at height z, each as large as fits; with
    // `whole`, unset where any is not as set.
    const auto leadsAt = [&](const Loop& loop, const Polyline& path, double z,
                             bool whole) -> std::optional<LoopLeads> {
        LoopLeads l;
        const Vec2 s = path.vertices().front().p;
        const Vec2 t = startTangent(path);
        const Vec2 n = airSide(t);
        l.at = {Vec3(s.x(), s.y(), z), t, n};
        const detail::LeadEnd& at = l.at;
        const detail::LeadClear offPart = clearOfPart(p, {inControl ? Vec2(s + r * n) : s});
        const detail::LeadClear allowed = [&](const Vec3& q) {
            return anyContains(loop.centreArea, q.head<2>(), tol) == loop.allowedInside;
        };
        // In control the program runs on the contour: the part is checked where the tool's
        // centre goes, its radius beside it.
        const detail::LeadClear clear = inControl ? allowed : both(allowed, offPart);
        // Beyond the lead lines the control's compensation is off: the tool's own area counts.
        const detail::LeadClear centreClear =
            inControl
                ? both(
                      [&](const Vec3& q) {
                          return anyContains(loop.toolArea, q.head<2>(), tol) == loop.allowedInside;
                      },
                      offPart)
                : detail::LeadClear{};
        const detail::LeadClear partAll = partClear ? both(partClear, offPart) : partClear;
        const auto arcsOffPart = [&](double rh) {
            return !inControl || controlArcsClear(at, at, rh, r, offPart, lineStep);
        };
        constexpr double kOneStep = std::numeric_limits<double>::infinity();
        const double step = offPart ? lineStep : kOneStep;
        // Largest lead radius (halving) whose arcs and lines stay in the allowed area, the
        // same for the lead-in and the lead-out; then each vertical arc beyond them.
        double rl = detail::fitLead(leadRadius, whole ? leadRadius : minLead, [&](double rh) {
            const detail::LeadShape h{rh, p.leadLength, 0.0};
            return detail::leadFits(detail::leadInPieces(at, h), true, clear, step) &&
                   detail::leadFits(detail::leadOutPieces(at, h), false, clear, step) &&
                   arcsOffPart(rh);
        });
        if (whole && rl < leadRadius - 1e-9) {
            return std::nullopt;
        }
        const bool control = centreClear && partAll && p.leadLength > 0.0;
        if (control) {
            l.control =
                fitControlLeads(path, at, at, rl, leadRadius, minLead, p.leadLength, r, clear,
                                centreClear, partAll, arcsOffPart, lineStep, kOtherStart);
            rl = l.control.arc;
        }
        // Without an arc, G41/G42 still needs the line: square on to the cut (DL-0142).
        const bool alone = wearOnly && leadRadius <= 1e-6 && p.leadLength > 0.0;
        const detail::LeadShape straight{0.0, p.leadLength, 0.0};
        const bool line =
            alone
                ? detail::leadFits(detail::leadInPieces(at, straight), true, clear, lineStep) &&
                      detail::leadFits(detail::leadOutPieces(at, straight), false, clear, lineStep)
                : rl > 0.0;
        l.lead = alone ? !line : rl <= 0.0 && leadRadius > 1e-6;
        l.in = {rl, line ? p.leadLength : 0.0, 0.0};
        l.out = l.in;
        if (control) {
            l.in.line = l.control.lineIn;
            l.out.line = l.control.lineOut;
        }
        // Straight on, the vertical arcs run along the path's own line, on the allowed
        // area's edge: each point is tested a little towards the air.
        const auto above = [&](const Vec3& q) {
            return Vec3(q.x() + 4.0 * tol * n.x(), q.y() + 4.0 * tol * n.y(), q.z());
        };
        const detail::LeadClear clearAbove = [&](const Vec3& q) {
            return clear(above(q));
        };
        // (Either will do: a lead that only grazes the part does not cut it.)
        const detail::LeadClear arcLeavesPart = [&](const Vec3& q) {
            return !partAll || partAll(q) || partAll(above(q));
        };
        l.out.keepsCompensation = centreClear && l.out.line > 0.0 &&
                                  !offsetComesOffClear(at, l.out, r, centreClear, lineStep);
        const bool arcs = !compensated || l.in.line > 0.0;
        const double wantedIn = arcs ? verticalIn : 0.0;
        const double wantedOut = arcs && !l.out.keepsCompensation ? verticalOut : 0.0;
        const auto fitVertical = [&](detail::LeadShape form, double wanted, bool lead) {
            return detail::fitLead(wanted, whole ? wanted : 1e-6, [&](double rv) {
                form.vertical = rv;
                const std::vector<detail::LeadPiece> pieces =
                    lead ? detail::leadInPieces(at, form) : detail::leadOutPieces(at, form);
                const detail::LeadPiece& arc = lead ? pieces.front() : pieces.back();
                return detail::leadFits(pieces, lead, clearAbove, kOneStep) &&
                       (!compensated || detail::leadFits({arc}, lead, clearAbove, lineStep)) &&
                       detail::leadFits({arc}, lead, arcLeavesPart, lineStep) &&
                       (!centreClear || detail::leadFits({arc}, lead, centreClear, lineStep));
            });
        };
        l.in.vertical = fitVertical(l.in, wantedIn, true);
        l.out.vertical = fitVertical(l.out, wantedOut, false);
        // Lost with the line too, where that would gouge.
        l.vertical = (verticalIn > 1e-6 && l.in.vertical <= 0.0) ||
                     (verticalOut > 1e-6 && l.out.vertical <= 0.0 && !l.out.keepsCompensation);
        l.smallerLead = madeSmaller(rl, leadRadius);
        l.smallerVertical =
            madeSmaller(l.in.vertical, wantedIn) || madeSmaller(l.out.vertical, wantedOut);
        if (whole && (l.lead || l.vertical || l.smallerLead || l.smallerVertical ||
                      l.out.keepsCompensation ||
                      (control && std::min(l.in.line, l.out.line) < p.leadLength - 1e-9))) {
            return std::nullopt;
        }
        return l;
    };
    // Whether the leads fit as set at the start of `path`, at the lowest level: the part is no
    // wider higher up.
    const auto wholeLeadsFit = [&](const Loop& loop, const Polyline& path) {
        try {
            return leadsAt(loop, path, levels.back(), true).has_value();
        } catch (const Error&) {
            return false; // no lead line fits there
        }
    };
    // `path` started where its leads fit as set and `may` allows (an arc length along it): where it
    // starts now, or the best of otherStarts; as it is where none does.
    const auto startWhereLeadsFit = [&](const Loop& loop, Polyline path,
                                        const std::function<bool(double)>& may) {
        if (!p.checkWholeLeads || p.start || loop.stretches || wholeLeadsFit(loop, path)) {
            return path;
        }
        const LoopMeasure m = measure(path);
        for (const Vec2& q : otherStarts(path, std::max(0.5 * r, m.length / 400.0))) {
            ctx.cancel.throwIfCancelled();
            if (may && !may(arcLengthAt(path, m, q))) {
                continue;
            }
            Polyline other = geom2d::restartAtNearest(path, q);
            if (wholeLeadsFit(loop, other)) {
                return other;
            }
        }
        return path;
    };
    for (Loop& loop : loops) {
        loop.path = startWhereLeadsFit(loop, std::move(loop.path), {});
    }

    bool warnTabsEverywhere = false;
    const double halfSpan = 0.5 * p.tabs.width + r;
    if (p.tabs.enabled) {
        // Holding tabs (DL-0080): placed along the final pass's loops, and at the same places on
        // the passes farther out, which cut the same slot. The tool centre stays up over the tab
        // width plus the tool diameter, so the tab is the full width where the tool's edge passes.
        // Straight on (no lead arc), the vertical leads run along the loop itself either side
        // of its start.
        const double seamMargin =
            std::max(0.0, p.leadRadius.value_or(kContourLeadShare * d)) +
            (leadRadius > 1e-6 || compensated ? 0.0 : std::max(verticalIn, verticalOut)) + tol;
        for (std::size_t i = finalStart; i < loops.size(); ++i) {
            if (loops[i].stretches) {
                continue; // cut in open runs, which have no tabs
            }
            const LoopMeasure m = measure(loops[i].path);
            for (const double s : tabCentres(loops[i].path, p.tabs, halfSpan, seamMargin)) {
                loops[i].tabPoints.push_back(
                    pointAt(loops[i].path, m, std::fmod(s + m.length, m.length)));
            }
        }
        const double slack = 0.1 * r + 10.0 * tol;
        for (std::size_t f = finalStart; f < loops.size(); ++f) {
            for (const Vec2& q : loops[f].tabPoints) {
                for (int pass = 0; pass + 1 < p.passes; ++pass) {
                    Loop* nearest = nullptr;
                    double best = std::numeric_limits<double>::infinity();
                    for (std::size_t i = 0; i < finalStart; ++i) {
                        if (loops[i].pass != pass) {
                            continue;
                        }
                        const double dist =
                            (geom2d::closestPoint(loops[i].path, q).point - q).norm();
                        if (dist < best) {
                            best = dist;
                            nearest = &loops[i];
                        }
                    }
                    if (nearest && best <= nearest->extra + slack) {
                        nearest->tabPoints.push_back(geom2d::closestPoint(nearest->path, q).point);
                    }
                }
            }
        }
        for (Loop& loop : loops) {
            if (loop.tabPoints.empty()) {
                continue;
            }
            auto spansOf = [&](const LoopMeasure& m) {
                std::vector<std::pair<double, double>> spans;
                for (const Vec2& q : loop.tabPoints) {
                    const double s = arcLengthAt(loop.path, m, q);
                    spans.emplace_back(s - halfSpan, s + halfSpan);
                }
                std::sort(spans.begin(), spans.end());
                return spans;
            };
            LoopMeasure m = measure(loop.path);
            auto spans = spansOf(m);
            if (spans.front().first < seamMargin || spans.back().second > m.length - seamMargin) {
                // A tab over the start, where the leads are: start in the widest gap instead.
                double gapStart = spans.back().second - m.length;
                double widest = spans.front().first - gapStart;
                double restart = 0.5 * (gapStart + spans.front().first);
                for (std::size_t k = 0; k + 1 < spans.size(); ++k) {
                    const double gap = spans[k + 1].first - spans[k].second;
                    if (gap > widest) {
                        widest = gap;
                        restart = 0.5 * (spans[k].second + spans[k + 1].first);
                    }
                }
                if (widest <= 0.0) {
                    loop.allTab = true;
                    warnTabsEverywhere = true;
                    continue;
                }
                Polyline inGap = geom2d::restartAtNearest(
                    loop.path, pointAt(loop.path, m, std::fmod(restart + m.length, m.length)));
                // Where the leads do not fit as set there, another place clear of the tabs.
                const LoopMeasure g = measure(inGap);
                loop.path = startWhereLeadsFit(loop, inGap, [&](double s) {
                    return std::all_of(
                        loop.tabPoints.begin(), loop.tabPoints.end(), [&](const Vec2& q) {
                            const double apart = std::abs(s - arcLengthAt(inGap, g, q));
                            return std::min(apart, g.length - apart) >= halfSpan + seamMargin;
                        });
                });
                m = measure(loop.path);
                spans = spansOf(m);
            }
            // Tabs that overlap are one longer tab.
            for (const auto& span : spans) {
                if (!loop.tabSpans.empty() && span.first <= loop.tabSpans.back().second) {
                    loop.tabSpans.back().second =
                        std::max(loop.tabSpans.back().second, span.second);
                } else {
                    loop.tabSpans.push_back(span);
                }
            }
            // A span still over the start (no gap was wide enough) stays within the loop.
            loop.tabSpans.front().first = std::max(loop.tabSpans.front().first, 0.0);
            loop.tabSpans.back().second = std::min(loop.tabSpans.back().second, m.length);
        }
    }
    if (p.springPass) {
        // The final pass once more, at full depth.
        const std::vector<Loop> last(loops.begin() + static_cast<std::ptrdiff_t>(finalStart),
                                     loops.end());
        for (Loop loop : last) {
            loop.spring = true;
            loops.push_back(std::move(loop));
        }
    }

    const Vec2 startXY =
        loops.empty() ? shape.front().bounds().center() : loops.front().path.vertices().front().p;
    toolpath::Toolpath tp = beginToolpath(ctx, "contour2d", startXY);
    // Material on the right of travel (climb) means the tool is to the left: G41.
    compensate(tp, p.compensation, climb);
    if (loops.empty()) {
        tp.warnings.push_back("the tool does not fit along this contour");
        return tp;
    }
    warnNoLine(tp, p, d);

    toolpath::PathBuilder b(tp);
    const double retract = std::max(ctx.heights.retract, topZ + ctx.heights.feedClearance);
    bool warnedLead = false;
    bool warnedVertical = false;
    bool warnedOffset = false;
    // The tabs stand on the contour's lowest level; the levels below their top go over them.
    const double floorZ = levels.back();
    const double tabTop = floorZ + p.tabs.height;
    const double tabRamp = p.tabs.shape == TabShape::Triangle ? 0.5 * p.tabs.width : 0.0;
    if (warnTabsEverywhere) {
        tp.warnings.push_back("the tabs cover a whole outline: it is not cut below their top");
    }
    if (p.tabs.enabled && tabTop >= topZ - 1e-9) {
        tp.warnings.push_back("the tabs reach the contour's top: nothing is cut where they are");
    }

    if (p.tabs.enabled && std::any_of(loops.begin(), loops.end(), [&](const Loop& l) {
            return l.stretches && l.pass == p.passes - 1;
        })) {
        tp.warnings.push_back("holding tabs are for closed outlines: none on an open contour");
    }
    for (std::size_t li = 0; li < levels.size(); ++li) {
        ctx.cancel.throwIfCancelled();
        const double z = levels[li];
        const Regions keep = keepOutAt(p.keepOut, z, clip);
        const Regions room =
            keep.empty() ? keep : geom2d::offset(keep, runLeads.reach() + 2.0 * tol, clip);
        for (const Loop& loop : loops) {
            if (loop.spring && li + 1 != levels.size()) {
                continue; // the spring pass runs at the final depth only
            }
            const bool overTabs = !loop.tabSpans.empty() && z < tabTop - 1e-9;
            if (loop.allTab && z < tabTop - 1e-9) {
                continue; // all of it is tab here
            }
            // Beyond the lead lines the control's compensation is off: the tool's own area counts.
            const detail::LeadClear centreClear = inControl ? detail::LeadClear([&](const Vec3& q) {
                return anyContains(loop.toolArea, q.head<2>(), tol) == loop.allowedInside;
            })
                                                            : detail::LeadClear{};
            // Where collision detection keeps the tool out, the loop is cut in the stretches
            // around it, each in and out by its own leads as an open pass is (#232).
            std::optional<std::vector<Polyline>> runs =
                loop.stretches ? std::nullopt : runsAround(loop.path, keep, room, tol);
            if (loop.stretches) {
                runs.emplace();
                for (const Polyline& stretch : *loop.stretches) {
                    auto pieces = runsAround(stretch, keep, room, tol);
                    for (Polyline& run : pieces ? *pieces : std::vector<Polyline>{stretch}) {
                        runs->push_back(std::move(run));
                    }
                }
            }
            if (runs) {
                const detail::LeadClear gouge = [&](const Vec3& q) {
                    return anyContains(loop.centreArea, q.head<2>(), tol) == loop.allowedInside;
                };
                // An earlier pass off another wall goes over the last pass's tabs as the last pass
                // does, and its leads are no deeper than the tabs they would meet.
                const bool tabbed = loop.stretches && !loop.tabPoints.empty() && z < tabTop - 1e-9;
                RunTabs over{{}, floorZ, tabTop, tabRamp, z, z};
                const detail::LeadClear clear = [&](const Vec3& q) {
                    return gouge(q) && !anyContains(keep, q.head<2>(), 0.0);
                };
                const auto approach = [&](double vertical) {
                    return (li == 0
                                ? topZ
                                : std::min(topZ, std::max(levels[li - 1], over.inZ) + vertical)) +
                           ctx.heights.entry();
                };
                for (const Polyline& run : *runs) {
                    if (tabbed) {
                        const double reach = runLeads.reach();
                        const double length = measure(run).length;
                        over.spans = tabSpansOnRun(loop.path, run, loop.tabPoints, halfSpan, reach);
                        over.inZ =
                            highestOverTabs(over.spans, -reach, 0.0, z, floorZ, tabTop, tabRamp);
                        over.outZ = highestOverTabs(over.spans, length, length + reach, z, floorZ,
                                                    tabTop, tabRamp);
                    }
                    const LeadsLost lost =
                        cutRun(b, run, z, runLeads, p, airSide, clear, gouge, centreClear,
                               partClear, kOtherStart, approach, lineStep, retract, ctx.feeds, tol,
                               tabbed ? &over : nullptr);
                    warnShorterLines(tp, lost.control, p.leadLength);
                    if (lost.lead && !warnedLead) {
                        tp.warnings.push_back("lead-in/out removed where it would gouge the part");
                        warnedLead = true;
                    }
                    if (lost.vertical && !warnedVertical) {
                        tp.warnings.push_back(
                            "vertical lead-in/out removed where it would gouge the part");
                        warnedVertical = true;
                    }
                    if (lost.offOnRetract && !warnedOffset) {
                        tp.warnings.push_back(kKeepsCompensation);
                        warnedOffset = true;
                    }
                    warnSmallerLeads(tp, p, lost.smallerLead, lost.smallerVertical);
                }
                continue;
            }
            const LoopLeads leads = *leadsAt(loop, loop.path, z, false);
            warnShorterLines(tp, leads.control, p.leadLength);
            if (leads.lead && !warnedLead) {
                tp.warnings.push_back("lead-in/out removed where it would gouge the part");
                warnedLead = true;
            }
            if (leads.out.keepsCompensation && !warnedOffset) {
                tp.warnings.push_back(kKeepsCompensation);
                warnedOffset = true;
            }
            if (leads.vertical && !warnedVertical) {
                tp.warnings.push_back("vertical lead-in/out removed where it would gouge the part");
                warnedVertical = true;
            }
            warnSmallerLeads(tp, p, leads.smallerLead, leads.smallerVertical);
            // Never by rapid below the material: the stock's top on the first level, below it
            // what the level above cut, down to the top of its vertical lead-in.
            const double approachZ =
                (li == 0 ? topZ : std::min(topZ, levels[li - 1] + leads.in.vertical)) +
                ctx.heights.entry();
            detail::enterByLead(b, leads.at, leads.in, retract, approachZ, ctx.feeds, tol);
            if (overTabs) {
                followOverTabs(b, loop.path, measure(loop.path), loop.tabSpans, z, floorZ, tabTop,
                               tabRamp, ctx.feeds, z);
            } else {
                b.follow(loop.path, z, FeedClass::Cut, ctx.feeds.cut);
            }
            detail::leaveByLead(b, leads.at, leads.out, ctx.feeds.lead, tol);
            b.retractTo(retract);
        }
        ctx.progress.report(static_cast<double>(li + 1) / levels.size(), "Contour");
    }
    b.retractTo(ctx.heights.clearance);
    return tp;
}

toolpath::Toolpath openContour(const OpenContour& open, double topZ, double bottomZ,
                               const ContourParams& p, const Context& ctx) {
    using namespace detail;
    using toolpath::FeedClass;
    const double r = requireMillingTool(ctx.tool);
    const double d = 2.0 * r;
    if (open.path.isClosed() || open.path.segmentCount() < 1) {
        throw Error(ErrorCode::InvalidArgument, "an open contour needs a path with two ends");
    }
    if (p.passes < 1) {
        throw Error(ErrorCode::InvalidArgument, "contour needs at least one pass");
    }
    const double tol = ctx.chordTolerance;
    const bool inControl = p.compensation == CompensationMode::Control;
    const bool compensated = p.compensation != CompensationMode::Computer;
    const bool wearOnly = compensated && !inControl;
    const bool forward = runsForward(open, p.direction);
    // The tool's side seen along its travel: where the air is, for the leads.
    const bool toolOnLeft = open.left == forward;
    const Polyline contourPath = extendedPath(open, p.direction);

    struct Pass {
        Polyline path;
        double distance = 0.0; ///< Of the path from the contour (lead checks).
        bool spring = false;   ///< The spring pass: cut at the final level only.
    };
    const auto levels = levelsOrFloor(topZ, bottomZ - p.bottomOffset + p.stockToLeaveZ, p.stepDown);
    topZ = std::max(topZ, levels.front());
    std::vector<Pass> passes;
    std::size_t finalStart = 0; // the final pass's paths start here
    for (int pass = 0; pass < p.passes; ++pass) {
        finalStart = passes.size();
        const double extra = (p.passes - 1 - pass) * p.passSpacing; // farthest pass first
        const double pathDistance = (inControl ? 0.0 : r) + p.stockToLeaveXY + extra;
        for (Polyline& path :
             openPassPaths(contourPath, open.left, forward, pathDistance, tol, p.keepLines)) {
            auto stretches = stretchesOffWalls(path, p, toolOnLeft, inControl ? r : 0.0,
                                               r + p.stockToLeaveXY + extra, levels.back(), r, tol);
            if (!stretches) {
                passes.push_back({std::move(path), pathDistance});
                continue;
            }
            for (Polyline& stretch : *stretches) {
                passes.push_back({std::move(stretch), pathDistance});
            }
        }
    }
    if (p.springPass) {
        const std::vector<Pass> last(passes.begin() + static_cast<std::ptrdiff_t>(finalStart),
                                     passes.end());
        for (Pass pass : last) {
            pass.spring = true;
            passes.push_back(std::move(pass));
        }
    }

    const Vec2 startXY =
        passes.empty() ? open.path.vertices().front().p : passes.front().path.vertices().front().p;
    toolpath::Toolpath tp = beginToolpath(ctx, "contour2d", startXY);
    compensate(tp, p.compensation, toolOnLeft);
    if (p.tabs.enabled) {
        tp.warnings.push_back("holding tabs are for closed outlines: none on an open contour");
    }
    if (passes.empty()) {
        tp.warnings.push_back("the tool does not fit along this contour");
        return tp;
    }
    warnNoLine(tp, p, d);

    toolpath::PathBuilder b(tp);
    const double retract = std::max(ctx.heights.retract, topZ + ctx.heights.feedClearance);
    const double leadRadius = contourLeadRadius(p, d);
    const bool noLine = compensated && p.leadLength <= 0.0; // as in contour()
    const double verticalIn =
        noLine ? 0.0 : std::max(0.0, p.verticalLeadIn.value_or(kVerticalLeadShare * d));
    const double verticalOut =
        noLine ? 0.0 : std::max(0.0, p.verticalLeadOut.value_or(kVerticalLeadShare * d));
    // The air side across a direction of travel.
    const auto airSide = [&](const Vec2& t) {
        const Vec2 left(-t.y(), t.x());
        return toolOnLeft ? left : Vec2(-left);
    };
    const geom2d::ClipOptions clip{tol};
    // Compensated arcs need a radius larger than the tool radius on the control.
    const RunLeads want{leadRadius, inControl ? std::min(kControlLeadShare * d, leadRadius) : 1e-6,
                        r,          p.leadLength,
                        verticalIn, verticalOut,
                        wearOnly,   compensated};
    bool warnedLead = false;
    bool warnedVertical = false;
    bool warnedOffset = false;
    for (std::size_t li = 0; li < levels.size(); ++li) {
        ctx.cancel.throwIfCancelled();
        const double z = levels[li];
        const geom2d::Regions keep = keepOutAt(p.keepOut, z, clip);
        const geom2d::Regions room =
            keep.empty() ? keep : geom2d::offset(keep, want.reach() + 2.0 * tol, clip);
        // Never by rapid below the material: the stock's top on the first level, below it what
        // the level above cut, down to the top of its vertical lead-in.
        const auto approach = [&](double vertical) {
            return (li == 0 ? topZ : std::min(topZ, levels[li - 1] + vertical)) +
                   ctx.heights.entry();
        };
        for (const Pass& pass : passes) {
            if (pass.spring && li + 1 != levels.size()) {
                continue; // the spring pass runs at the final depth only
            }
            // A lead keeps at least the pass's distance from the contour.
            const detail::LeadClear gouge = [&](const Vec3& q) {
                return geom2d::closestPoint(contourPath, q.head<2>()).distance >=
                       pass.distance - 2.0 * tol;
            };
            // With compensation in control the pass is on the contour, and the tool's centre goes
            // by itself where the compensation is off.
            const detail::LeadClear centreClear = inControl ? detail::LeadClear([&](const Vec3& q) {
                return geom2d::closestPoint(contourPath, q.head<2>()).distance >=
                       pass.distance + r - 2.0 * tol;
            })
                                                            : detail::LeadClear{};
            // The part itself: the contour as drawn, without its extensions or the stock left on
            // it.
            const detail::LeadClear partClear =
                p.checkWholeLeads ? detail::LeadClear([&](const Vec3& q) {
                    return geom2d::closestPoint(open.path, q.head<2>()).distance >=
                           r + std::min(0.0, p.stockToLeaveXY) - 2.0 * tol;
                })
                                  : detail::LeadClear{};
            // Where collision detection keeps the tool out, the pass is cut in the stretches
            // around it, each in and out by its own leads (#232).
            const auto runs = runsAround(pass.path, keep, room, tol);
            const detail::LeadClear clear = [&](const Vec3& q) {
                return gouge(q) && !anyContains(keep, q.head<2>(), 0.0);
            };
            for (const Polyline& run : runs ? *runs : std::vector<Polyline>{pass.path}) {
                const LeadsLost lost =
                    cutRun(b, run, z, want, p, airSide, runs ? clear : gouge,
                           runs ? gouge : detail::LeadClear{}, centreClear, partClear, kOtherEnds,
                           approach, wholeLineStep(r, tol), retract, ctx.feeds, tol);
                warnShorterLines(tp, lost.control, p.leadLength);
                if (lost.lead && !warnedLead) {
                    tp.warnings.push_back("lead-in/out removed where it would gouge the part");
                    warnedLead = true;
                }
                if (lost.vertical && !warnedVertical) {
                    tp.warnings.push_back(
                        "vertical lead-in/out removed where it would gouge the part");
                    warnedVertical = true;
                }
                if (lost.offOnRetract && !warnedOffset) {
                    tp.warnings.push_back(kKeepsCompensation);
                    warnedOffset = true;
                }
                warnSmallerLeads(tp, p, lost.smallerLead, lost.smallerVertical);
            }
        }
        ctx.progress.report(static_cast<double>(li + 1) / levels.size(), "Contour");
    }
    b.retractTo(ctx.heights.clearance);
    return tp;
}

bool runsForward(const OpenContour& open, CutDirection direction) {
    // Climb milling (M03) needs the material on the right of travel: along the contour with the
    // tool on its left, against it with the tool on its right. Reverse runs it the other way.
    return (open.left == (direction == CutDirection::Climb)) != open.reverse;
}

Polyline extendedPath(const OpenContour& open, CutDirection direction) {
    Polyline path = open.path;
    if (path.isClosed() || path.segmentCount() < 1) {
        return path;
    }
    const bool forward = runsForward(open, direction);
    const double atFront = std::max(0.0, forward ? open.extendStart : open.extendEnd);
    const double atBack = std::max(0.0, forward ? open.extendEnd : open.extendStart);
    if (atBack > 0.0) {
        const Vec2 t = detail::endTangent(path);
        path.vertices().back().bulge = 0.0;
        path.vertices().push_back({path.vertices().back().p + atBack * t, 0.0});
    }
    if (atFront > 0.0) {
        const Vec2 t = detail::startTangentOf(path);
        const Vec2 p0 = path.vertices().front().p;
        path.vertices().insert(path.vertices().begin(), {p0 - atFront * t, 0.0});
    }
    return path;
}

std::vector<JoinedOpenContour> joinInLine(const std::vector<OpenContour>& open,
                                          const std::vector<double>& z, CutDirection direction,
                                          double tolerance) {
    const std::size_t n = open.size();
    if (z.size() != n) {
        throw Error(ErrorCode::InvalidArgument, "an open contour needs its height");
    }
    const double tol = std::max(tolerance, 1e-9);
    // Each as the tool runs along it.
    std::vector<Polyline> run(n);
    std::vector<bool> usable(n, false);
    std::vector<bool> toolOnLeft(n, false);
    for (std::size_t i = 0; i < n; ++i) {
        run[i] = open[i].path;
        usable[i] = !run[i].isClosed() && run[i].segmentCount() > 0;
        const bool forward = runsForward(open[i], direction);
        toolOnLeft[i] = open[i].left == forward;
        if (usable[i] && !forward) {
            run[i].reverse();
        }
    }
    // How far the end of i is from the start of j along their line, when j carries on from i in
    // line and their extensions reach across.
    const auto gapTo = [&](std::size_t i, std::size_t j) -> std::optional<double> {
        if (i == j || !usable[i] || !usable[j] || toolOnLeft[i] != toolOnLeft[j] ||
            std::abs(z[i] - z[j]) > tol) {
            return std::nullopt;
        }
        const Vec2 e = run[i].vertices().back().p;
        const Vec2 s = run[j].vertices().front().p;
        const Vec2 te = detail::endTangent(run[i]);
        const Vec2 ts = detail::startTangentOf(run[j]);
        const Vec2 g = s - e;
        const double along = g.dot(te);
        const auto off = [](const Vec2& v, const Vec2& t) {
            return std::abs(t.x() * v.y() - t.y() * v.x());
        };
        // The same way, the start of j on the line out of i and the end of i on the line into j,
        // and the two lines apart by no more than the tolerance across the gap.
        if (te.dot(ts) <= 0.0 || along < -tol || off(g, te) > tol || off(g, ts) > tol ||
            off(te, ts) * std::max(along, 1.0) > tol) {
            return std::nullopt;
        }
        const double reach = std::max(0.0, open[i].extendEnd) + std::max(0.0, open[j].extendStart);
        if (reach < along - tol) {
            return std::nullopt;
        }
        return std::max(along, 0.0);
    };
    // Each contour carries on into the nearest one it reaches, and each is reached from one only.
    std::vector<std::optional<std::size_t>> next(n);
    std::vector<std::optional<std::size_t>> prev(n);
    std::vector<double> nextGap(n, std::numeric_limits<double>::infinity());
    for (std::size_t i = 0; i < n; ++i) {
        for (std::size_t j = 0; j < n; ++j) {
            if (const auto g = gapTo(i, j); g && *g < nextGap[i]) {
                nextGap[i] = *g;
                next[i] = j;
            }
        }
    }
    std::vector<double> prevGap(n, std::numeric_limits<double>::infinity());
    for (std::size_t i = 0; i < n; ++i) {
        if (next[i] && nextGap[i] < prevGap[*next[i]]) {
            if (const auto earlier = prev[*next[i]]) {
                next[*earlier].reset();
            }
            prevGap[*next[i]] = nextGap[i];
            prev[*next[i]] = i;
        } else {
            next[i].reset();
        }
    }
    std::vector<JoinedOpenContour> out;
    std::vector<bool> done(n, false);
    const auto chainFrom = [&](std::size_t first) {
        JoinedOpenContour joined;
        for (std::optional<std::size_t> k = first; k && !done[*k]; k = next[*k]) {
            done[*k] = true;
            joined.members.push_back(*k);
        }
        if (joined.members.size() == 1) {
            joined.contour = open[first];
            return joined;
        }
        Polyline path = run[joined.members.front()];
        for (std::size_t m = 1; m < joined.members.size(); ++m) {
            const auto& more = run[joined.members[m]].vertices();
            auto& v = path.vertices();
            // Straight across the gap, unless there is none.
            v.back().bulge = 0.0;
            std::size_t from = 0;
            if ((more.front().p - v.back().p).norm() <= 1e-9) {
                v.back().bulge = more.front().bulge;
                from = 1;
            }
            v.insert(v.end(), more.begin() + static_cast<std::ptrdiff_t>(from), more.end());
        }
        const OpenContour& head = open[joined.members.front()];
        if (!runsForward(head, direction)) {
            path.reverse(); // the first one's way round, so it runs as it does
        }
        joined.contour = head;
        joined.contour.path = std::move(path);
        joined.contour.extendEnd = open[joined.members.back()].extendEnd;
        return joined;
    };
    for (std::size_t i = 0; i < n; ++i) {
        if (done[i]) {
            continue;
        }
        // The start of the chain i is in (a chain back into itself starts at i).
        std::size_t first = i;
        for (std::size_t steps = 0; prev[first] && *prev[first] != i && steps < n; ++steps) {
            first = *prev[first];
        }
        out.push_back(chainFrom(first));
        if (!done[i]) {
            out.push_back(chainFrom(i));
        }
    }
    return out;
}

std::vector<Polyline> contourPreview(const geom2d::Regions& shape, const ContourParams& p,
                                     double toolRadius, double chordTolerance) {
    if (shape.empty()) {
        return {};
    }
    const bool outside = p.side == ContourSide::Outside;
    const double distance = std::max(0.0, toolRadius) + p.stockToLeaveXY;
    const geom2d::Regions area = geom2d::offset(shape, (outside ? 1.0 : -1.0) * distance,
                                                geom2d::ClipOptions{chordTolerance});
    std::vector<Polyline> out;
    const bool climb = p.direction == CutDirection::Climb;
    for (Polyline& path :
         closedPassPaths(area, outside, climb, p.start, chordTolerance, p.keepLines)) {
        auto stretches = stretchesOffWalls(path, p, climb, 0.0, distance, 0.0,
                                           std::max(toolRadius, 1.0), chordTolerance);
        if (stretches) {
            std::move(stretches->begin(), stretches->end(), std::back_inserter(out));
        } else {
            out.push_back(std::move(path));
        }
    }
    return out;
}

std::vector<Polyline> openContourPreview(const OpenContour& open, const ContourParams& p,
                                         double toolRadius, double chordTolerance) {
    if (open.path.isClosed() || open.path.segmentCount() < 1) {
        return {};
    }
    const bool forward = runsForward(open, p.direction);
    const double distance = std::max(0.0, toolRadius) + p.stockToLeaveXY;
    std::vector<Polyline> out;
    for (Polyline& path : openPassPaths(extendedPath(open, p.direction), open.left, forward,
                                        distance, chordTolerance, p.keepLines)) {
        auto stretches = stretchesOffWalls(path, p, open.left == forward, 0.0, distance, 0.0,
                                           std::max(toolRadius, 1.0), chordTolerance);
        if (stretches) {
            std::move(stretches->begin(), stretches->end(), std::back_inserter(out));
        } else {
            out.push_back(std::move(path));
        }
    }
    return out;
}

Cutter contourPartCutter(const tooling::Tool& tool, double stockToLeaveXY) {
    // What the part's triangles leave its walls by, and the chords of the path.
    constexpr double kSlack = 0.015;
    const double r = detail::requireMillingTool(tool);
    const double radius = std::max(0.1 * r, r + std::min(0.0, stockToLeaveXY) - kSlack);
    double corner = 0.0;
    switch (tool.type) {
    case tooling::ToolType::BallEndMill:
        corner = radius;
        break;
    case tooling::ToolType::BullNoseEndMill:
        corner = std::clamp(tool.mill.cornerRadius, 0.0, radius);
        break;
    default:
        try {
            const Cutter own(tool);
            if (own.kind() == Cutter::Kind::Cone) {
                const double tip = std::min(own.flatRadius(), radius);
                return Cutter::cone(radius, tip, tool.mill.tipAngle / 2.0);
            }
            corner = std::min(own.cornerRadius(), radius);
        } catch (const Error&) {
            corner = 0.0; // another shape of cutter: its whole cylinder
        }
        break;
    }
    return Cutter::torus(radius, corner);
}

} // namespace ocam::strategies
