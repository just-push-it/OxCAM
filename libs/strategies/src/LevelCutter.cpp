// SPDX-FileCopyrightText: OxCAM contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#include "LevelCutter.hpp"

#include "Internal.hpp"

#include <ocam/foundation/Units.hpp>
#include <ocam/geom2d/Clip.hpp>
#include <ocam/geom2d/PathOps.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <span>

namespace ocam::strategies::detail {
namespace {

using geom2d::Polyline;
using geom2d::Regions;
using toolpath::FeedClass;

constexpr double kTwoPi = 2.0 * kPi;
/// How far a pose's heading may be off the arcs a path is written in: a trace's, and a wall's,
/// whose line is an offset's polygon with headings a degree or so off.
constexpr double kTraceAngle = degToRad(0.3);
constexpr double kWallAngle = degToRad(1.5);

/// The side a cut heading `h` has cleared: climbing, its left.
Vec2 clearedSide(const Vec2& h, bool climb) {
    return climb ? Vec2(-h.y(), h.x()) : Vec2(h.y(), -h.x());
}

/// A quarter arc given by its points, as an arc.
Polyline quarter(const std::vector<Vec2>& arc, bool left) {
    return Polyline({{arc.front(), (left ? 1.0 : -1.0) * std::tan(kPi / 8.0)}, {arc.back(), 0.0}},
                    false);
}

std::vector<Vec2> resample(const std::vector<Vec2>& way, double spacing) {
    std::vector<Vec2> out;
    for (std::size_t i = 0; i < way.size(); ++i) {
        if (i > 0) {
            const Vec2 a = way[i - 1];
            const Vec2 d = way[i] - a;
            const int n = static_cast<int>(std::ceil(d.norm() / spacing));
            for (int k = 1; k < n; ++k) {
                out.push_back(a + d * (static_cast<double>(k) / n));
            }
        }
        out.push_back(way[i]);
    }
    return out;
}

std::vector<Vec2> pointsOf(const std::vector<Pose>& way) {
    std::vector<Vec2> out;
    out.reserve(way.size());
    for (const Pose& q : way) {
        out.push_back(q.p);
    }
    return out;
}

} // namespace

LevelCutter::LevelCutter(toolpath::PathBuilder& b, const LevelClearing& in, const Context& ctx,
                         const LevelScale& scale, LevelStock& stock, const WallLine& walls)
    : b_(b), in_(in), ctx_(ctx), scale_(scale), stock_(stock), walls_(walls),
      // (Their area is the area itself, not the line inside it the cuts keep to: the pass along
      // the walls runs on that line, which a grid of the region inside it holds none of, and
      // every move to or from that pass lifted.)
      links_(in, stock.cells(), scale.box, scale.cell, 0.0, in.maxStayDown, ctx),
      lifter_(in, stock.cells(), scale.box, scale.cell, 0.0, 0.0, ctx),
      traceRoom_(scale.gap - 1e-4), wallRoom_(-0.5 * scale.cell) {}

Vec2 LevelCutter::Entry::into() const {
    return arc.size() >= 2 ? Vec2(-clearedSide(along, climb)) : along;
}

bool LevelCutter::atDepth() const {
    return std::abs(b_.position().z() - in_.z) < 1e-9;
}

// ------------------------------------------------------------------------ Into and out of a cut

LevelCutter::Entry LevelCutter::entryToTrace(const Vec2& p, const Vec2& t, bool climb) const {
    return entry(p, t, climb, false);
}

LevelCutter::Entry LevelCutter::entryToWall(const Vec2& p, const Vec2& t, bool climb) const {
    return entry(p, t, climb, true);
}

/// The arc is of the lead radius, or where that does not fit, of three quarters or half of it.
LevelCutter::Entry LevelCutter::entry(const Vec2& p, const Vec2& t, bool climb, bool atWall) const {
    const double heading = std::atan2(t.y(), t.x());
    const double from = std::atan2(-t.y(), -t.x());
    const double turn = (climb ? 0.5 : -0.5) * kPi;
    for (const double share : {1.0, 0.75, 0.5}) {
        const double rho = share * in_.leadRadius;
        if (rho <= 0.0 || rho < scale_.minRadius) {
            continue;
        }
        const Vec2 c = p + rho * clearedSide(t, climb);
        const int n = std::max(4, static_cast<int>(std::ceil(0.5 * kPi * rho / scale_.step)));
        std::vector<Vec2> arc;
        bool fits = true;
        for (int i = 0; i <= n && fits; ++i) {
            const Vec2 q = i == n ? p : Vec2(c + rho * unit(from + turn * i / n));
            fits = walls_.inside(q) >= (atWall ? wallRoom_ : traceRoom_) &&
                   (atWall && i > 0 ? stock_.contact(q, unit(heading - turn * (n - i) / n),
                                                     climb) <= scale_.load
                                    : !stock_.meets(q));
            // Where it starts the tool comes down when it is lifted there: not under material
            // above the level, nor past the walls' line (the wall stands a hair further out
            // there, and the tool came down along it at rapid).
            if (i == 0) {
                fits =
                    fits && walls_.inside(q) > -1e-3 && !anyContains(in_.overhead, q, scale_.tol);
            }
            arc.push_back(q);
        }
        if (fits) {
            return {std::move(arc), t, climb};
        }
    }
    return {{p}, t, climb};
}

/// Off the material at the end of a cut: a quarter arc to the side it has cleared, within the
/// limit like any step, of the lead radius or half that. False where neither fits (a dead end
/// against a wall).
bool LevelCutter::leadOut(const Pose& end, bool climb, double room) {
    const Vec2 h = unit(end.h);
    const Vec2 cleared = clearedSide(h, climb);
    const double heading = std::atan2(h.y(), h.x());
    const double turn = (climb ? 0.5 : -0.5) * kPi;
    for (const double share : {1.0, 0.5}) {
        const double rho = share * in_.leadRadius;
        if (rho <= 0.0 || rho < scale_.minRadius) {
            continue;
        }
        const Vec2 c = end.p + rho * cleared;
        const double from = std::atan2((end.p - c).y(), (end.p - c).x());
        const int n = std::max(4, static_cast<int>(std::ceil(0.5 * kPi * rho / scale_.step)));
        std::vector<Vec2> arc{end.p};
        bool fits = true;
        for (int i = 1; i <= n && fits; ++i) {
            const Vec2 q = c + rho * unit(from + turn * i / n);
            fits = walls_.inside(q) >= room &&
                   stock_.farthest(q, unit(heading + turn * i / n), climb) <= scale_.load;
            arc.push_back(q);
        }
        if (fits) {
            b_.follow(quarter(arc, climb), in_.z, FeedClass::LeadOut, ctx_.feeds.lead);
            sweep(arc);
            heading_ = cleared;
            return true;
        }
    }
    return false;
}

/// The way on along the wall for a trace that ends against one, where no arc off it fits: its
/// line, as the pass along the walls runs, for up to a tool radius while each step is within the
/// limit. It takes the scallop the trace's end leaves in the wall, and the tool, heading along
/// the wall, can lead out away from it. It comes onto that line turning no tighter than a trace
/// does; where it cannot, it turns along the wall on the spot, or under a smallest path radius
/// stays where it is. None where the end is not by that line or the first step is not within the
/// limit.
Trace LevelCutter::alongWall(const Trace& trace) const {
    const Pose end = trace.way.back();
    const WallLoop* loop = nullptr;
    std::size_t at = 0;
    double nearest = 2.0 * scale_.cell;
    for (const WallLoop& l : walls_.loops()) {
        for (std::size_t i = 0; i + 1 < l.way.size(); ++i) {
            const double d = (l.way[i].p - end.p).norm();
            if (d < nearest) {
                nearest = d;
                loop = &l;
                at = i;
            }
        }
    }
    if (loop == nullptr) {
        return {};
    }
    const std::size_t n = loop->way.size() - 1; // (the last repeats the first)
    // (The loops run the level's way; a trace on the other side goes along them backwards.)
    const bool backwards = trace.climb != in_.climb;
    const auto index = [&](std::size_t k) {
        return (backwards ? at + n - k : at + k) % n;
    };
    const auto pose = [&](std::size_t k, double near) {
        Pose q = loop->way[index(k)];
        q.h = near + std::remainder(q.h + (backwards ? kPi : 0.0) - near, kTwoPi);
        return q;
    };
    for (const bool onTheSpot : {false, true}) {
        Trace out;
        out.climb = trace.climb;
        out.way.push_back(end);
        if (onTheSpot) {
            const Pose turned{end.p, pose(0, end.h).h};
            if (scale_.minRadius > 0.0 || stock_.contact(turned, trace.climb) > scale_.load) {
                break;
            }
            out.corners.push_back(out.way.size());
            out.way.push_back(turned);
        }
        const std::size_t joins = out.way.size();
        double length = 0.0;
        for (std::size_t k = 1; k <= n && length < scale_.radius; ++k) {
            const Pose last = out.way.back();
            const Pose q = pose(k, last.h);
            if (loop->tight[index(k)]) {
                break;
            }
            // (A step of a thousandth of a millimetre onto the line was a move the post wrote
            // as none: the program's moves no longer matched the toolpath's.)
            const double chord = (q.p - last.p).norm();
            if (chord < 0.5 * scale_.step) {
                if (out.way.size() > joins && std::abs(q.h - last.h) > degToRad(4.0)) {
                    break; // a corner of the wall
                }
                continue;
            }
            const auto arcs = arcPair(last, q);
            if (out.way.size() == joins && tightest(arcs) > 1.0 / trace.turnRadius) {
                if (chord > scale_.radius) {
                    break;
                }
                continue; // onto the line further on
            }
            const bool may = std::ranges::all_of(arcs, [&](const PathArc& arc) {
                return std::ranges::all_of(std::array{0.5, 1.0}, [&](double u) {
                    const Pose s = arc.at(u);
                    return stock_.contact(s, trace.climb) <= scale_.load &&
                           walls_.inside(s.p) >= wallRoom_;
                });
            });
            if (!may) {
                break;
            }
            length += chord;
            out.way.push_back(q);
        }
        if (out.way.size() > joins) {
            return out;
        }
    }
    return {};
}

void LevelCutter::cutTrace(const Trace& trace) {
    if (trace.way.size() < 2) {
        return;
    }
    const std::size_t last = trace.way.size() - 1;
    std::size_t from = 0;
    if (trace.firstCut >= 1 && trace.firstCut < last) {
        from = trace.firstCut;
        write(trace, 0, from, FeedClass::LeadIn, ctx_.feeds.lead, kTraceAngle);
    }
    write(trace, from, last, FeedClass::Cut, ctx_.feeds.cut, kTraceAngle);
    cutAnything_ = true;
    ways_.push_back(pointsOf(trace.way));
    heading_ = unit(trace.way.back().h);
    if (!trace.cut || leadOut(trace.way.back(), trace.climb, traceRoom_)) {
        return;
    }
    const Trace along = alongWall(trace);
    if (!along.way.empty()) {
        stock_.cutAlong(pointsOf(along.way));
        cutWall(along, true);
    }
}

void LevelCutter::cutWall(const Trace& stretch, bool leave) {
    if (stretch.way.size() < 2) {
        if (leave) {
            heading_.reset(); // came in and took no step: no cut's direction to leave by
        }
        return;
    }
    write(stretch, 0, stretch.way.size() - 1, FeedClass::Cut, ctx_.feeds.cut, kWallAngle);
    cutAnything_ = true;
    ways_.push_back(pointsOf(stretch.way));
    heading_ = unit(stretch.way.back().h);
    if (leave) {
        leadOut(stretch.way.back(), stretch.climb, wallRoom_);
    }
}

/// Writes a trace's poses `from` to `to`, tangent all the way between those it turns to on the
/// spot.
void LevelCutter::write(const Trace& trace, std::size_t from, std::size_t to, FeedClass kind,
                        double feed, double angle) {
    const auto stretch = [&](std::size_t a, std::size_t c) {
        if (c > a) {
            b_.follow(tangentArcs(std::span(trace.way).subspan(a, c - a + 1), 2.0 * scale_.tol,
                                  angle, scale_.minRadius),
                      in_.z, kind, feed);
        }
    };
    for (const std::size_t i : trace.corners) {
        if (i > from && i <= to) {
            stretch(from, i - 1);
            from = i;
        }
    }
    stretch(from, to);
}

/// Takes a way the tool went at depth out of the stock.
void LevelCutter::sweep(const std::vector<Vec2>& way) {
    stock_.cutAlong(resample(way, scale_.step));
    if (way.size() >= 2) {
        ways_.push_back(way);
    }
}

// --------------------------------------------------------------------- From one cut to the next

/// Whether the tool may stand at `p` at depth: a position of the area, and out of the stock that
/// is another level's.
bool LevelCutter::open(const Vec2& p) const {
    return walls_.inside(p) >= wallRoom_ && !anyContains(in_.standing, p, scale_.tol);
}

/// Every point of it: two positions a step apart can lie either side of a thin projection of the
/// part.
bool LevelCutter::openLine(const Vec2& a, const Vec2& b) const {
    return std::ranges::all_of(resample({a, b}, 0.5 * scale_.cell),
                               [&](const Vec2& p) { return open(p); });
}

/// Whether a corner from heading `from` into `to` between moves at least `length` long turns no
/// tighter than the smallest path radius, as a step of a trace may: by at most `length` / R.
/// Without a heading to turn from, no.
bool LevelCutter::turnsGently(const std::optional<Vec2>& from, const Vec2& to,
                              double length) const {
    return from &&
           std::acos(std::clamp(from->dot(to), -1.0, 1.0)) <= length / scale_.minRadius + 1e-9;
}

/// Whether the tool may go straight to `entry`: under a smallest path radius only where neither
/// end turns tighter than it.
bool LevelCutter::straightOn(const Entry& entry) const {
    if (scale_.minRadius <= 0.0) {
        return true;
    }
    const Vec2 way = entry.arc.front() - position();
    const double length = way.norm();
    if (length < 1e-9) {
        return turnsGently(heading_, entry.into(), scale_.step);
    }
    const Vec2 d = way / length;
    const double least = std::min(scale_.step, length);
    return turnsGently(heading_, d, least) && turnsGently(d, entry.into(), least);
}

/// Whether the tool may cut straight from `a` to `b`, every step of it within the limit like any
/// of a trace: tried on the stock, and taken back there unless it may and `keep` is set.
bool LevelCutter::cutsWithin(const Vec2& a, const Vec2& b, bool climb, bool keep) {
    const std::vector<Vec2> way = resample({a, b}, scale_.step);
    LevelStock::Log log;
    stock_.cutAt(a, &log);
    bool may = true;
    for (std::size_t k = 1; k < way.size() && may; ++k) {
        const Vec2 step = way[k] - way[k - 1];
        const Vec2 d = step.normalized();
        // (Not through the stock that is another level's: it is not on the cells.)
        may = open(way[k]) && std::ranges::all_of(std::array{0.0, 1.0, 0.5}, [&](double u) {
                  return stock_.farthest(way[k - 1] + u * step, d, climb) <= scale_.load;
              });
        stock_.cutOn(way[k - 1], way[k], &log);
    }
    if (!may || !keep) {
        stock_.undo(log);
    }
    return may;
}

bool LevelCutter::linksTo(const Vec2& p, const Vec2& t, bool climb) const {
    if (!atDepth()) {
        return false;
    }
    const Vec2 here = position();
    if (scale_.minRadius > 0.0) {
        // (A way of turns of it or wider, to the entry: all that stays at depth under it.)
        if (!heading_) {
            return false;
        }
        const Entry entry = entryToTrace(p, t, climb);
        return !links_.turningWay(here, *heading_, entry.arc.front(), entry.into()).empty();
    }
    // (A way at depth that exists, not just a distance one would fit in.)
    return (p - here).norm() <= in_.maxStayDown &&
           (links_.clearLine(here, p) || !links_.clearWay(here, p, in_.maxStayDown).empty());
}

LevelCutter::Way LevelCutter::wayTo(const Entry& entry) {
    if (!atDepth()) {
        return Way::Lift;
    }
    const Vec2 here = position();
    const Vec2& e = entry.arc.front();
    const double far = (e - here).norm();
    // Where the tool stands, to a step or two (the next cut starts where the last one ended): it
    // feeds over. Standing against the material it has just cut, no way from there counts as
    // clear, and it retracted and fed down the level's depth on the spot.
    if (far <= 2.0 * scale_.step && openLine(here, e) && straightOn(entry)) {
        return Way::Over;
    }
    const bool linked =
        scale_.minRadius > 0.0
            ? heading_ && !links_.turningWay(here, *heading_, e, entry.into()).empty()
            : far <= in_.maxStayDown &&
                  (links_.clearLine(here, e) || !links_.clearWay(here, e, in_.maxStayDown).empty());
    if (linked) {
        return Way::Link;
    }
    // Straight over, cutting (the next cut starts a little way along the same material).
    if (far <= in_.maxStayDown && straightOn(entry) && cutsWithin(here, e, entry.climb, false)) {
        return Way::Cut;
    }
    return Way::Lift;
}

bool LevelCutter::staysDownTo(const Entry& entry) {
    return wayTo(entry) != Way::Lift;
}

Vec2 LevelCutter::enter(const Entry& entry) {
    const Vec2 here = position();
    const Vec2& e = entry.arc.front();
    std::optional<Vec2> straight; // the way it arrives there by, where that is a straight
    switch (wayTo(entry)) {
    case Way::Over:
        straight = heading_;
        if ((e - here).norm() > 1e-9) {
            // (At the link feed where it cuts nothing, else at the cutting feed.)
            b_.feed(Vec3(e.x(), e.y(), in_.z), FeedClass::Link,
                    links_.clearLine(here, e) ? ctx_.feeds.link : ctx_.feeds.cut);
            sweep({here, e});
            straight = (e - here).normalized();
        }
        stock_.cutAt(e);
        break;
    case Way::Link:
        // Tangent out of the tool's heading (the lead-out's end) and into the entry's where that
        // is clear (LevelLinks: an arc, a straight and an arc).
        sweep(links_.moveTo(b_, e, heading_, entry.into()));
        stock_.cutAt(e);
        break;
    case Way::Cut:
        cutsWithin(here, e, entry.climb, true);
        b_.feed(Vec3(e.x(), e.y(), in_.z), FeedClass::Cut, ctx_.feeds.cut);
        ways_.push_back({here, e});
        straight = (e - here).normalized();
        break;
    case Way::Lift:
        liftTo(entry);
        break;
    }
    if (entry.arc.size() >= 2) {
        b_.follow(quarter(entry.arc, entry.climb), in_.z, FeedClass::LeadIn, ctx_.feeds.lead);
        sweep(entry.arc);
        return entry.along;
    }
    // (Under a smallest path radius, straight on from where the tool arrived with no arc: the
    // straight turned onto the front by up to a step / R, and the trace's first step may turn as
    // much again.)
    return scale_.minRadius > 0.0 && straight ? *straight : entry.along;
}

/// Up, across and down. The tool comes down at rapid to the feed clearance only where it keeps
/// that clearance from everything to the side (DL-0018), and an entry is by its nature next to
/// the material: so it comes down at the nearest such point with a clear way at depth to the
/// entry, and feeds over (a feed straight down the level's depth at the entry took 13 s of the
/// titanium part's 102); or with a way over that cuts within the limit.
void LevelCutter::liftTo(const Entry& entry) {
    const Vec2& e = entry.arc.front();
    const Vec2 into = entry.into();
    // (Under a smallest path radius only behind the entry, so the way over runs on into it.)
    const bool behind = scale_.minRadius > 0.0;
    std::optional<Vec2> down;
    bool cutting = false;
    for (const bool mayCut : {false, true}) {
        for (double rho = 0.0; rho <= 4.0 * scale_.radius && !down; rho += 0.25 * scale_.radius) {
            const int n = rho > 0.0 && !behind ? 16 : 1;
            for (int k = 0; k < n && !down; ++k) {
                const Vec2 d = behind ? Vec2(e - rho * into) : Vec2(e + rho * unit(kTwoPi * k / n));
                if (!lifter_.clearLine(d, d, true)) {
                    continue;
                }
                const bool clear = rho == 0.0 || links_.clearLine(d, e);
                if (clear || (mayCut && allows(d) && cutsWithin(d, e, entry.climb, false))) {
                    down = d;
                    cutting = !clear;
                }
            }
        }
    }
#if OCAM_DEV_TRACES
    if (std::getenv("OCAM_CLEARING_DEBUG") != nullptr) {
        const Vec2 here = position();
        std::fprintf(stderr, "DBG lift from (%.2f, %.2f) to (%.2f, %.2f): %.1f mm, down %s\n",
                     here.x(), here.y(), e.x(), e.y(), (e - here).norm(),
                     down ? ((*down - e).norm() > 1e-9 ? "beside" : "at it") : "fed");
    }
#endif
    lifter_.moveTo(b_, down.value_or(e));
    if (down && (*down - e).norm() > 1e-9) {
        b_.follow(Polyline::fromPoints({*down, e}, false), in_.z,
                  cutting ? FeedClass::Cut : FeedClass::Link,
                  cutting ? ctx_.feeds.cut : ctx_.feeds.link);
        sweep({*down, e});
    }
    stock_.cutAt(e);
}

// --------------------------------------------------------------------------- Into a closed area

/// The point of the area furthest from its edge, and how far that is: on a rough outline, to a
/// few hundredths (24 offsets of the exact area were most of the time left on a large part).
std::optional<std::pair<Vec2, double>> LevelCutter::middle() const {
    const geom2d::ClipOptions rough{std::max(scale_.tol, 0.05)};
    const Regions outline = simplified({in_.area}, 0.02, scale_.coarse);
    const Vec2 size = scale_.box.max - scale_.box.min;
    double lo = 0.0;
    double hi = 0.5 * std::max(size.x(), size.y());
    Regions deepest;
    for (int it = 0; it < 14; ++it) {
        const double mid = 0.5 * (lo + hi);
        Regions shrunk = geom2d::offset(outline, -mid, rough);
        std::erase_if(shrunk, [](const geom2d::Region& piece) { return piece.area() < 1e-6; });
        if (shrunk.empty()) {
            hi = mid;
        } else {
            lo = mid;
            deepest = std::move(shrunk);
        }
    }
    if (deepest.empty()) {
        return std::nullopt;
    }
    return std::pair(geom2d::interiorPoint(deepest.front(), scale_.tol), lo);
}

std::optional<Pose> LevelCutter::enterClosed(const Regions* solid) {
    const auto found = middle();
    if (!found) {
        return std::nullopt;
    }
    const auto [c, room] = *found;
    const geom2d::ClipOptions coarse{scale_.coarse};
    const double radius =
        std::min(in_.helixRadius.value_or(kHelixRadiusShare * scale_.radius), room - scale_.cell);
    if (solid != nullptr &&
        !anyContains(geom2d::offset(*solid,
                                    -(scale_.radius + std::max(radius, 0.0) - 1.5 * scale_.cell),
                                    coarse),
                     c, scale_.tol)) {
        return std::nullopt;
    }
    // The height the entry comes down to at rapid: the approach height, but for what may stand
    // above it, left by the levels above, or within the feed clearance of the part's allowance
    // over the part (rest roughing), where the tool comes down from `nearPartZ` as a link's
    // entry does (DL-0018).
    const auto downTo = [&](double reach) {
        if (!in_.tall.empty() &&
            anyContains(geom2d::offset(in_.tall, reach, coarse), c, scale_.tol)) {
            return in_.tallTop;
        }
        if (in_.nearPartZ > in_.approachZ + 1e-9 &&
            anyContains(geom2d::offset(in_.forbidden, ctx_.heights.feedClearance + reach, coarse),
                        c, scale_.tol)) {
            return in_.nearPartZ;
        }
        return in_.approachZ;
    };
    if (in_.entry == EntryKind::Plunge) {
        b_.rapidAbove(c, in_.retract, downTo(0.0));
        b_.feed(Vec3(c.x(), c.y(), in_.z), FeedClass::Plunge, ctx_.feeds.plunge);
        stock_.cutAt(c);
        ways_.push_back({c, c});
        cutAnything_ = true;
        return std::nullopt; // no move from there is within the limit
    }
    if (radius < in_.minHelixRadius.value_or(kMinHelixRadiusShare * scale_.radius)) {
        noEntry_ = c;
        return std::nullopt;
    }
    // Anticlockwise for climbing (the material outside, on the right).
    Polyline circle = Polyline::circle(c, radius);
    if (!in_.climb) {
        circle.reverse();
    }
    b_.rapidAbove(circle.vertices().front().p, in_.retract, downTo(radius));
    if (in_.entry == EntryKind::Helix) {
        const double rampTan = std::tan(std::clamp(in_.rampAngle, degToRad(0.1), degToRad(45.0)));
        b_.helix(c, radius, in_.z, kTwoPi * radius * rampTan, !in_.climb, ctx_.feeds.ramp);
    } else {
        // The ramp ends its last lap flat from where it reached the depth: one more lap takes
        // the wedge left under the start of that lap, so the circle is clear.
        b_.rampAlong(circle, in_.z, in_.rampAngle, ctx_.feeds.ramp);
        b_.follow(circle, in_.z, FeedClass::Cut, ctx_.feeds.cut);
    }
    std::vector<Vec2> lap = circle.discretize(scale_.tol);
    lap.push_back(lap.front());
    sweep(lap);
    cutAnything_ = true;
    const Vec2 out = (position() - c).normalized();
    const Vec2 on = in_.climb ? Vec2(-out.y(), out.x()) : Vec2(out.y(), -out.x());
    return Pose{position(), std::atan2(on.y(), on.x())};
}

} // namespace ocam::strategies::detail
