// SPDX-FileCopyrightText: OxCAM contributors
// SPDX-License-Identifier: GPL-3.0-or-later
//
// Constant-engagement clearing of one Z level (experimental, DL-0093, IP-0004): the tool
// follows the remaining material, each step taken in the direction furthest into the material
// whose engagement stays within that of a straight cut one stepover wide (the feed-direction
// field of constant-engagement offsetting, measured on a grid of the in-process material).
// See Clearing.hpp.

#include "Clearing.hpp"
#include "Internal.hpp"

#include <ocam/geom2d/Clip.hpp>
#include <ocam/geom2d/PathOps.hpp>

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <limits>
#include <numbers>
#include <optional>

namespace ocam::strategies::detail {
namespace {

using geom2d::Polyline;
using geom2d::Region;
using geom2d::Regions;
using toolpath::FeedClass;

constexpr double kTwoPi = 2.0 * std::numbers::pi;

Vec2 unit(double a) {
    return {std::cos(a), std::sin(a)};
}

double pathLength(const std::vector<Vec2>& pts) {
    double length = 0.0;
    for (std::size_t i = 1; i < pts.size(); ++i) {
        length += (pts[i] - pts[i - 1]).norm();
    }
    return length;
}

std::vector<Vec2> resample(const std::vector<Vec2>& pts, double spacing) {
    std::vector<Vec2> out;
    for (std::size_t i = 0; i < pts.size(); ++i) {
        if (i > 0) {
            const Vec2 a = pts[i - 1];
            const Vec2 d = pts[i] - a;
            const int n = static_cast<int>(std::ceil(d.norm() / spacing));
            for (int k = 1; k < n; ++k) {
                out.push_back(a + d * (static_cast<double>(k) / n));
            }
        }
        out.push_back(pts[i]);
    }
    return out;
}

/// Douglas-Peucker simplification (keeps both ends).
std::vector<Vec2> simplify(const std::vector<Vec2>& pts, double eps) {
    if (pts.size() < 3) {
        return pts;
    }
    std::vector<char> keep(pts.size(), 0);
    keep.front() = keep.back() = 1;
    std::vector<std::pair<std::size_t, std::size_t>> stack{{0, pts.size() - 1}};
    while (!stack.empty()) {
        const auto [a, c] = stack.back();
        stack.pop_back();
        if (c <= a + 1) {
            continue;
        }
        const Vec2 d = pts[c] - pts[a];
        const double len = d.norm();
        double worst = 0.0;
        std::size_t at = a;
        for (std::size_t i = a + 1; i < c; ++i) {
            const Vec2 v = pts[i] - pts[a];
            const double dist =
                len > 1e-12 ? std::abs(d.x() * v.y() - d.y() * v.x()) / len : v.norm();
            if (dist > worst) {
                worst = dist;
                at = i;
            }
        }
        if (worst > eps) {
            keep[at] = 1;
            stack.emplace_back(a, at);
            stack.emplace_back(at, c);
        }
    }
    std::vector<Vec2> out;
    for (std::size_t i = 0; i < pts.size(); ++i) {
        if (keep[i]) {
            out.push_back(pts[i]);
        }
    }
    return out;
}

/// The regions with each loop simplified to `eps` (for offsets whose precision does not matter).
Regions simplified(const Regions& regions, double eps, double tol) {
    Regions out;
    const auto loop = [&](const Polyline& l) {
        std::vector<Vec2> pts = l.discretize(tol);
        if (pts.size() >= 3) {
            pts.push_back(pts.front());
            pts = simplify(pts, eps);
            pts.pop_back();
        }
        return Polyline::fromPoints(pts, true);
    };
    for (const Region& region : regions) {
        Region r{loop(region.outer), {}};
        for (const Polyline& hole : region.holes) {
            r.holes.push_back(loop(hole));
        }
        out.push_back(std::move(r));
    }
    return out;
}

/// The loops of regions as closed point paths (first point repeated) in the cutting direction:
/// region loops keep the region on their left, so for climbing (material on the right) the
/// loops of the material grown are reversed.
std::vector<std::vector<Vec2>> cuttingLoops(const Regions& regions, bool climb, double tol) {
    std::vector<std::vector<Vec2>> loops;
    for (const Region& region : regions) {
        std::vector<const Polyline*> boundary{&region.outer};
        for (const Polyline& hole : region.holes) {
            boundary.push_back(&hole);
        }
        for (const Polyline* loop : boundary) {
            std::vector<Vec2> pts = loop->discretize(tol);
            if (pts.size() < 3) {
                continue;
            }
            pts.push_back(pts.front());
            if (climb) {
                std::reverse(pts.begin(), pts.end());
            }
            loops.push_back(std::move(pts));
        }
    }
    return loops;
}

} // namespace

ClearingReport clearLevelEngagement(toolpath::PathBuilder& b, const LevelClearing& in,
                                    const Context& ctx) {
    const double tol = ctx.chordTolerance;
    const geom2d::ClipOptions clip{tol};
    // The material's polygons only place the fronts and decide what is left (the grid decides
    // the engagement): kept to a coarser tolerance, so they do not grow with every trace.
    const geom2d::ClipOptions coarse{std::max(tol, 0.01)};
    const double r = in.toolRadius;
    const double ae = in.stepover;
    const double z = in.z;
    const double noise = std::max(10.0 * tol, 0.01);
    const Regions whole{in.area};
    const bool dbg = std::getenv("OCAM_CLEARING_DEBUG") != nullptr;
    ClearingReport report;

    // The level's material less the part and its allowance (never cut), as polygons and on a
    // grid; the allowed tool centres on another grid, half a cell inside the area.
    geom2d::Aabb2 box = in.area.bounds();
    box.min -= Vec2::Constant(r + 1.0);
    box.max += Vec2::Constant(r + 1.0);
    const double cell = clearingCell(r);
    // The material any allowed position reaches, less a rim of two cells (the part and its
    // allowance lie beyond it: the grid's resolution). Taken as the material less the forbidden
    // area shrunk by the same (as DL-0018 does), the acute corners of a pocket were closed: the
    // stock in them counted as part, the tool met it in the corner at 89° where the grid read 58°.
    Regions remaining =
        geom2d::intersect(in.material, geom2d::offset(whole, r - 2.0 * cell, clip), clip);
    std::erase_if(remaining, [](const Region& piece) { return piece.area() < 1e-3; });
    if (remaining.empty()) {
        return report;
    }
    // The engagement is read on all the material a tool position can touch, up to the part's
    // allowance (the rim included: in an acute corner the tool meets it on both sides, and left
    // out it read 5° under what was cut).
    CellGrid grid(box, cell);
    grid.fill(geom2d::intersect(in.material, geom2d::offset(whole, r, clip), clip), true, tol);
    CellGrid allowed(box, cell);
    const Regions inside = geom2d::offset(whole, -0.5 * cell, clip);
    allowed.fill(inside, true, tol);

    // The engagement limit is the angle of a straight cut one stepover wide: the stepover the
    // user set is the radial depth no move exceeds. The tool runs at it wherever the material
    // allows, and below it only where there is less to take (a thin band at a wall, the tip of a
    // corner). (Read on a ring a cell outside the tool, the measured angle is the larger, so the
    // cut is a little narrower than that.)
    // The tool is held 2° under it: an independent replay on a finer grid still read up to 3° to
    // 6° more than the grid here where a lead-in meets material in a tight place.
    const double thetaMax = engagementAngle(ae, r) - degToRad(2.0);
    const double ds = std::max(cell, std::min(0.5, 0.1 * r));
    // The tightest turn: a radius of a quarter of the tool's, so the tool wraps round the tip of
    // a corner of material without zigzagging along an edge.
    const double maxTurn = std::min(degToRad(45.0), ds / (0.25 * r));
    const double sense = in.climb ? -1.0 : 1.0; // turning into the material (it is on the right)
    const double idleMax = 1.5 * ae + std::numbers::pi * 0.25 * r;
    // Links at depth up to four stepovers (DL-0018), or two diameters where the stepover is
    // small: at the 10% stepovers this clearing runs at, four stepovers is a few millimetres, and
    // a lift (retract, rapid, feed down) costs about as much as a link of 27 mm (DL-0018).
    const double maxLink = std::max(4.0 * ae, 4.0 * r);
    const LevelLinks links(in, grid, box, cell, -0.5 * cell, maxLink, ctx);

    // The nearest material seen from `p`, out to `reach`: its distance and direction, read on
    // rings two cells apart (none when there is none).
    struct Nearest {
        double distance;
        Vec2 direction;
    };
    const auto nearestMaterial = [&](const Vec2& p, double reach) -> std::optional<Nearest> {
        for (double rho = 2.0 * cell; rho <= reach; rho += 2.0 * cell) {
            const int n = std::clamp(static_cast<int>(kTwoPi * rho / (2.0 * cell)), 16, 720);
            Vec2 sum = Vec2::Zero();
            for (int k = 0; k < n; ++k) {
                const Vec2 u = unit(kTwoPi * k / n);
                if (grid.at(p + rho * u)) {
                    sum += u;
                }
            }
            if (sum.norm() > 1e-9) {
                return Nearest{rho, Vec2(sum.normalized())};
            }
        }
        return std::nullopt;
    };
    // The engagement at `c` facing `d`: the part of the front half of a circle a cell outside the
    // tool that lies on material, in 0.5° samples. A cell out rather than half a cell: an edge on
    // the grid is placed to within a cell, and read half a cell out a turn into the material
    // measured up to 4° under what an exact replay found; a cell out errs the other way.
    const double ring = r + cell;
    const auto engagement = [&](const Vec2& c, const Vec2& d) {
        const double heading = std::atan2(d.y(), d.x());
        constexpr int n = 360; // over the half circle
        int on = 0;
        for (int k = 0; k <= n; ++k) {
            const double a = heading - 0.5 * std::numbers::pi + std::numbers::pi * k / n;
            if (grid.at(c + ring * unit(a))) {
                ++on;
            }
        }
        return std::numbers::pi * on / n;
    };
    std::optional<Vec2> watch; // debugging aid: OCAM_CE_WATCH="x,y" prints the steps near it
    if (const char* w = std::getenv("OCAM_CE_WATCH")) {
        double wx = 0.0;
        double wy = 0.0;
        if (std::sscanf(w, "%lf,%lf", &wx, &wy) == 2) {
            watch = Vec2(wx, wy);
        }
    }
    // Within the limit at both ends of a step, and at its quarter points where the engagement
    // changes across it or comes near the limit: passing the tip of a corner of material, a step
    // read 66° at its start and 45° at its end and cut 72° between them.
    const auto within = [&](const Vec2& a, const Vec2& d, const Vec2& p) {
        const double e0 = engagement(a, d);
        const double e1 = engagement(p, d);
        if (e0 > thetaMax || e1 > thetaMax) {
            return false;
        }
        if (std::abs(e1 - e0) < degToRad(5.0) && std::max(e0, e1) < thetaMax - degToRad(10.0)) {
            return true;
        }
        for (const double u : {0.25, 0.5, 0.75}) {
            if (engagement(a + u * (p - a), d) > thetaMax) {
                return false;
            }
        }
        return true;
    };

    // One trace: from `start` (the tool there, at depth), heading `heading0`, the tool follows
    // the material. Each step goes as far into the material as the limit allows, within the
    // turn limit of the step before; where nothing within the turn limit is within it (a corner
    // ahead), the tool turns further away, up to 60° more; past that it has run into a dead end
    // and the trace ends. Until it first meets material it heads for `aim` (the start of the
    // front it was sent to). The grid is cut as it goes.
    struct Trace {
        std::vector<Vec2> pts;
        std::size_t firstCut = 0; ///< Index of the point before the first one that removed any.
        bool cut = false;
        double removedCells = 0.0;
    };
    const auto trace = [&](const Vec2& start, double heading0, const std::optional<Vec2>& aim) {
        Trace out;
        out.pts.push_back(start);
        Vec2 p = start;
        double h = heading0;
        double idle = 0.0;
        double travelled = 0.0;
        std::size_t lastCut = 0;
        std::vector<std::uint32_t> log;
        // The tool's own position is cut first (it may stand next to material it touches).
        grid.clearDisk(p, r);
        for (int guard = 0; guard < 400000; ++guard) {
            // Leading in: no material removed yet and the aim still ahead.
            const bool seeking = !out.cut && aim && (*aim - p).norm() > ds;
            double from = h;
            // Out of reach of material (past the tip of a corner, or sent to a front a little
            // way off): head for the nearest material, turned so it comes up on the cutting
            // side, closing in at up to 45° while it is more than a stepover off.
            bool steering = seeking;
            // Nothing to cut even turned as far into the material as a step may: steer too.
            const auto engagesNothing = [&]() {
                const Vec2 d = unit(h + sense * maxTurn);
                return engagement(p + ds * d, d) <= 0.0 &&
                       engagement(p + ds * unit(h), unit(h)) <= 0.0;
            };
            if (!seeking && (!grid.anyWithin(p, r + ds + cell) || engagesNothing())) {
                if (const auto toward = nearestMaterial(p, 3.0 * r + 2.0 * ae)) {
                    const double gap = toward->distance - r;
                    const double beta =
                        std::clamp(gap / std::max(ae, 1e-9), 0.0, 1.0) * 0.25 * std::numbers::pi;
                    const double want = std::atan2(toward->direction.y(), toward->direction.x()) -
                                        sense * (0.5 * std::numbers::pi - beta);
                    const double d =
                        std::clamp(std::remainder(want - h, kTwoPi), -maxTurn, maxTurn);
                    from = h + d;
                    steering = true;
                }
            }
            if (seeking) {
                const Vec2 to = *aim - p;
                const double want = std::atan2(to.y(), to.x());
                double d = std::remainder(want - h, kTwoPi);
                d = std::clamp(d, -maxTurn, maxTurn);
                from = h + d;
            }
            // Candidates from the deepest turn into the material to the furthest away, the first
            // within the limit taken and refined toward the material by bisection.
            // A step turning by δ from the last one is cut as an arc (the path is smoothed into
            // arcs), whose direction at its end is turned by about δ/2 more than its chord: the end
            // is checked facing that way too (facing the chord alone, a turn into the material
            // read up to half a turn's worth of engagement less than was cut).
            const auto feasible = [&](double a) {
                const Vec2 d = unit(a);
                const Vec2 q = p + ds * d;
                if (!allowed.at(q) || !within(p, d, q)) {
                    return false;
                }
                const double turn = std::remainder(a - h, kTwoPi);
                return std::abs(turn) < 1e-6 || engagement(q, unit(a + 0.5 * turn)) <= thetaMax;
            };
            std::optional<double> chosen;
            const double into = steering ? 0.0 : maxTurn; // heading for an aim, not into material
            // Turning away from the material by more than this in one step means the tool has
            // run into a dead end (a corner of material against a wall): the trace ends there,
            // and the material is taken from its front by the traces after it.
            const double maxAway = degToRad(60.0);
            const double span = into + std::max(maxTurn, maxAway);
            const int samples = 16;
            double previous = from + sense * into;
            if (feasible(previous)) {
                chosen = previous;
            } else {
                for (int k = 1; k <= samples; ++k) {
                    const double a = from + sense * into - sense * span * k / samples;
                    if (feasible(a)) {
                        double lo = previous; // infeasible
                        double hi = a;        // feasible
                        for (int it = 0; it < 4; ++it) {
                            const double mid = 0.5 * (lo + hi);
                            (feasible(mid) ? hi : lo) = mid;
                        }
                        chosen = hi;
                        break;
                    }
                    previous = a;
                }
            }
            if (!chosen) {
                if (dbg) {
                    std::fprintf(stderr, "DBG ce   stuck at (%.2f, %.2f)\n", p.x(), p.y());
                }
                break;
            }
            if (watch && (p - *watch).norm() < 1.0) {
                const Vec2 d = unit(*chosen);
                std::fprintf(stderr,
                             "DBG ce watch (%.2f, %.2f) -> heading %.1f: start %.1f end %.1f "
                             "(limit %.1f) steering %d\n",
                             p.x(), p.y(), radToDeg(*chosen), radToDeg(engagement(p, d)),
                             radToDeg(engagement(p + ds * d, d)), radToDeg(thetaMax),
                             int(steering));
            }
            h = *chosen;
            const Vec2 q = p + ds * unit(h);
            const std::size_t before = log.size();
            grid.clearDisk(q, r, &log);
            const std::size_t removed = log.size() - before;
            out.pts.push_back(q);
            p = q;
            travelled += ds;
            if (removed > 0) {
                if (!out.cut) {
                    out.firstCut = out.pts.size() - 2;
                }
                out.cut = true;
                out.removedCells += static_cast<double>(removed);
                lastCut = out.pts.size() - 1;
                idle = 0.0;
            } else {
                idle += ds;
            }
            if ((out.cut && idle > idleMax) || (!out.cut && travelled > 2.0 * r + 2.0 * ae)) {
                break;
            }
        }
        // The idle tail is dropped: it cleared nothing, and the next trace links on from where
        // the tool last cut.
        if (out.cut && lastCut + 1 < out.pts.size()) {
            out.pts.resize(lastCut + 1);
        }
        return out;
    };

    std::vector<std::vector<Vec2>> cutPaths;
    const auto emit = [&](const Trace& t) {
        if (t.pts.size() < 2) {
            return;
        }
        if (t.firstCut >= 1 && t.firstCut + 1 < t.pts.size()) {
            const std::vector<Vec2> lead(
                t.pts.begin(), t.pts.begin() + static_cast<std::ptrdiff_t>(t.firstCut) + 1);
            b.follow(geom2d::fitArcs(lead, false, 2.0 * tol), z, FeedClass::LeadIn, ctx.feeds.lead);
            const std::vector<Vec2> rest(t.pts.begin() + static_cast<std::ptrdiff_t>(t.firstCut),
                                         t.pts.end());
            b.follow(geom2d::fitArcs(rest, false, 2.0 * tol), z, FeedClass::Cut, ctx.feeds.cut);
        } else {
            b.follow(geom2d::fitArcs(t.pts, false, 2.0 * tol), z, FeedClass::Cut, ctx.feeds.cut);
        }
        report.cutAnything = true;
        cutPaths.push_back(t.pts);
    };
    const auto goTo = [&](const Vec2& e) {
        const std::vector<Vec2> way = links.moveTo(b, e);
        for (const Vec2& q : resample(way, ds)) {
            grid.clearDisk(q, r);
        }
        if (way.size() >= 2) {
            cutPaths.push_back(way);
        }
        grid.clearDisk(e, r);
    };

    // Closed areas (no tool centre clear of the material at the start) begin with a helix at
    // the point of the area furthest from its edge.
    const auto enterClosed = [&]() -> std::optional<std::pair<Vec2, double>> {
        double lo = 0.0;
        double hi = 0.5 * std::max(box.max.x() - box.min.x(), box.max.y() - box.min.y());
        Regions deepest;
        for (int it = 0; it < 24; ++it) {
            const double mid = 0.5 * (lo + hi);
            Regions shrunk = geom2d::offset(whole, -mid, clip);
            std::erase_if(shrunk, [](const Region& piece) { return piece.area() < 1e-6; });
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
        const Vec2 c = geom2d::interiorPoint(deepest.front(), tol);
        const double rh = std::min(in.helixRadius.value_or(kHelixRadiusShare * r), lo - cell);
        if (in.entry == EntryKind::Plunge) {
            b.rapidAbove(c, in.retract, in.approachZ);
            b.feed(Vec3(c.x(), c.y(), z), FeedClass::Plunge, ctx.feeds.plunge);
            grid.clearDisk(c, r);
            cutPaths.push_back({c, c});
            report.cutAnything = true;
            return std::make_pair(c, 0.0);
        }
        if (rh < 0.3 * r) {
            report.noEntry = c;
            return std::nullopt;
        }
        // Anticlockwise for climbing (the material outside, on the right).
        Polyline circle = Polyline::circle(c, rh);
        if (!in.climb) {
            circle.reverse();
        }
        const Vec2 s = circle.vertices().front().p;
        b.rapidAbove(s, in.retract, in.approachZ);
        const double rampTan = std::tan(std::clamp(in.rampAngle, degToRad(0.1), degToRad(45.0)));
        if (in.entry == EntryKind::Helix) {
            b.helix(c, rh, z, kTwoPi * rh * rampTan, !in.climb, ctx.feeds.ramp);
        } else {
            b.rampAlong(circle, z, in.rampAngle, ctx.feeds.ramp);
        }
        std::vector<Vec2> swept = circle.discretize(tol);
        swept.push_back(swept.front());
        for (const Vec2& q : resample(swept, ds)) {
            grid.clearDisk(q, r);
        }
        cutPaths.push_back(swept);
        report.cutAnything = true;
        return std::make_pair(c, rh);
    };

    // Material within reach of some allowed position, and where fronts may start.
    const Regions reachable = geom2d::offset(whole, r - 2.0 * cell, coarse);
    const Regions frontArea = geom2d::offset(whole, -cell, coarse);
    std::vector<Vec2> failed;      // starts not to try again
    std::vector<Vec2> smallStarts; // starts whose trace took next to nothing
    int retries = 0;
    double reachAtRetry = std::numeric_limits<double>::infinity();
    bool closedEntered = false;
    const char* roundsEnv = std::getenv("OCAM_CE_MAX_ROUNDS"); // debugging aid
    const int maxRounds = roundsEnv ? std::atoi(roundsEnv) : 20000;
    for (int round = 0; round < maxRounds; ++round) {
        ctx.cancel.throwIfCancelled();
        if (!cutPaths.empty()) {
            for (auto& path : cutPaths) {
                path = simplify(path, 0.5 * coarse.chordTolerance);
            }
            remaining = geom2d::subtract(remaining, geom2d::sweep(cutPaths, r, coarse), coarse);
            remaining = geom2d::offset(geom2d::offset(remaining, -noise, coarse), noise, coarse);
            std::erase_if(remaining, [](const Region& piece) { return piece.area() < 1e-3; });
            cutPaths.clear();
        }
        // The material some allowed position reaches, less films under two cells (the
        // in-process stock's resolution at the allowance) and specks.
        Regions reach = geom2d::intersect(remaining, reachable, coarse);
        reach = geom2d::offset(geom2d::offset(reach, -cell, coarse), cell, coarse);
        std::erase_if(reach, [&](const Region& piece) { return piece.area() < 4.0 * cell * cell; });
        if (reach.empty()) {
            break;
        }
        // Fronts: the loops of tool centres just clear of the material, inside the area, in the
        // cutting direction. Each is a place a trace can start: open pieces at their start (where
        // the front leaves a wall), closed loops at their point nearest the tool.
        // (Only places to start: a rough outline does, and the exact one, with a bump at every
        // step of every trace, made this offset most of the time spent.)
        const geom2d::ClipOptions rough{std::max(tol, 0.05)};
        const Regions clearOf = geom2d::offset(simplified(remaining, 0.02, coarse.chordTolerance),
                                               r + 3.0 * cell, rough);
        std::vector<std::vector<Vec2>> fronts = geom2d::clipPaths(
            cuttingLoops(clearOf, in.climb, coarse.chordTolerance), frontArea, true, coarse);
        const Vec2 here = b.position().head<2>();
        const bool atDepth = std::abs(b.position().z() - z) < 1e-9;
        struct Start {
            Vec2 p;
            Vec2 t;
            double cost;
        };
        // Candidates ranked by cost first (cheap), then checked in that order.
        std::vector<Start> candidates;
        for (const auto& front : fronts) {
            if (front.size() < 2 || pathLength(front) < 2.0 * ds) {
                continue;
            }
            const bool closed = (front.front() - front.back()).norm() < 1e-6;
            // A closed front can start anywhere; an open one at its start (where it leaves a
            // wall or the air), so the trace takes the whole of it and runs into any dead end
            // last; past the start only where starts failed.
            for (std::size_t i = 0; i + (closed ? 1 : 0) < front.size(); ++i) {
                const Vec2 q = front[i];
                if (std::any_of(failed.begin(), failed.end(),
                                [&](const Vec2& f) { return (f - q).norm() < 2.0 * ds; })) {
                    continue;
                }
                const std::size_t j = std::min(i + 1, front.size() - 1);
                const Vec2 t = (front[j] - q).norm() > 1e-12 ? Vec2((front[j] - q).normalized())
                                                             : Vec2(1.0, 0.0);
                // A link at depth costs its length; a lift costs about a link of four stepovers.
                const double d = (q - here).norm();
                const bool linkable = atDepth && d <= maxLink;
                candidates.push_back(Start{q, t, linkable ? d : d + maxLink});
                if (!closed) {
                    break;
                }
            }
        }
        std::sort(candidates.begin(), candidates.end(),
                  [](const Start& x, const Start& y) { return x.cost < y.cost; });
        std::optional<Start> best;
        for (const Start& c : candidates) {
            const Vec2& q = c.p;
            // Clear of the material on the grid (the tool is brought there by a link, a plunge
            // or a feed down: none of them may cut; touching the rim at a wall is not cutting).
            if (!allowed.at(q) || grid.anyWithin(q, r - 0.5 * cell)) {
                continue;
            }
            if (!grid.anyWithin(q, r + ae + 2.0 * cell)) {
                continue; // the front of a speck the grid no longer holds
            }
            // Not under material above the level unless the tool can get there at depth.
            const bool linkable = atDepth && (q - here).norm() <= maxLink;
            if (!linkable && anyContains(in.overhead, q, tol)) {
                continue;
            }
            best = c;
            break;
        }
        // No start left but material within reach: the starts given up on are tried again (the
        // last wedge between two fronts that meet is often taken only once its neighbours are
        // gone), as long as the try before took something; three times at most.
        if (!best && !failed.empty() && retries < 3 && geom2d::totalArea(reach) < reachAtRetry) {
            reachAtRetry = geom2d::totalArea(reach);
            failed.clear();
            smallStarts.clear();
            ++retries;
            continue;
        }
        if (!best) {
            if (!closedEntered && report.cutAnything == false) {
                closedEntered = true;
                const auto entered = enterClosed();
                if (!entered) {
                    break; // no room for a helix: the area is left
                }
                const auto [c, rh] = *entered;
                if (rh <= 0.0) {
                    break; // plunged: no move from there is within the limit
                }
                // On round from the helix's end, spiralling out (the trace's rule does it).
                const Vec2 at = b.position().head<2>();
                const Vec2 radial = (at - c).normalized();
                const Vec2 tangent =
                    in.climb ? Vec2(-radial.y(), radial.x()) : Vec2(radial.y(), -radial.x());
                const Trace t = trace(at, std::atan2(tangent.y(), tangent.x()), std::nullopt);
                emit(t);
                continue;
            }
            break;
        }
        goTo(best->p);
        const Trace t =
            trace(best->p, std::atan2(best->t.y(), best->t.x()), best->p + 2.0 * ds * best->t);
        if (dbg) {
            std::fprintf(stderr, "DBG ce trace from (%.2f, %.2f): %zu pts, cut %d, %.0f cells\n",
                         best->p.x(), best->p.y(), t.pts.size(), int(t.cut), t.removedCells);
        }
        // A start whose trace takes nothing is not tried again; nor one next to a start that took
        // next to nothing before (a dead end the tool cannot get into): else the same few cells
        // were nibbled at by trace after trace. Once is allowed: a small piece is often taken
        // whole by one short trace.
        const bool small = t.removedCells * cell * cell < 0.1 * r * r;
        const bool again = std::any_of(smallStarts.begin(), smallStarts.end(), [&](const Vec2& f) {
            return (f - best->p).norm() < 0.5 * r;
        });
        if (small) {
            smallStarts.push_back(best->p);
        }
        if (!t.cut || t.removedCells < 2.0 || (small && again)) {
            failed.push_back(best->p);
        }
        emit(t);
    }

    // What the traces could not take (reported, as for the traced clearing).
    {
        Regions left =
            geom2d::intersect(remaining, geom2d::offset(whole, r - 2.0 * cell, clip), clip);
        left = geom2d::offset(geom2d::offset(left, -cell, clip), cell, clip);
        for (const Region& piece : left) {
            if (piece.area() > 0.5 * r * r) {
                report.leftover.push_back(geom2d::interiorPoint(piece, tol));
                report.leftoverArea += piece.area();
            }
        }
        if (!report.leftover.empty()) {
            ++report.stalled;
        }
    }
    return report;
}

} // namespace ocam::strategies::detail
