// SPDX-FileCopyrightText: OxCAM contributors
// SPDX-License-Identifier: GPL-3.0-or-later
//
// Constant-engagement clearing of one Z level (DL-0093, IP-0004): the tool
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
#include <utility>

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

/// For each point of a closed path (its last point repeating the first), whether the path turns
/// tighter there than `radius`: the turn between the chords to the points at least `reach`
/// before and after it, against their lengths (on an arc of radius ρ, ρ; at a corner between
/// steps of `reach`, `reach` over the corner's angle).
std::vector<char> tighterThan(const std::vector<Vec2>& pts, double radius, double reach) {
    std::vector<char> tight(pts.size(), 0);
    const std::size_t n = pts.size() - 1;
    if (radius <= 0.0 || n < 3) {
        return tight;
    }
    for (std::size_t i = 0; i < n; ++i) {
        const Vec2& p = pts[i];
        std::size_t back = i;
        std::size_t ahead = i;
        for (std::size_t k = 1; k < n; ++k) {
            back = (i + n - k) % n;
            if ((pts[back] - p).norm() >= reach) {
                break;
            }
        }
        for (std::size_t k = 1; k < n; ++k) {
            ahead = (i + k) % n;
            if ((pts[ahead] - p).norm() >= reach) {
                break;
            }
        }
        const Vec2 a = p - pts[back];
        const Vec2 b = pts[ahead] - p;
        if (a.norm() < 1e-9 || b.norm() < 1e-9) {
            continue;
        }
        const double turn = std::acos(std::clamp(a.normalized().dot(b.normalized()), -1.0, 1.0));
        // (5% short of it: the offsets' arcs are polygons.)
        tight[i] = turn > 1e-9 && 0.5 * (a.norm() + b.norm()) / turn < 0.95 * radius ? 1 : 0;
    }
    tight[n] = tight[0];
    return tight;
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
    const Regions whole{in.area};
#if OCAM_DEV_TRACES
    const bool dbg = std::getenv("OCAM_CLEARING_DEBUG") != nullptr;
#endif
    ClearingReport report;

    // The level's material less the part and its allowance (never cut), as polygons and on a
    // grid; the allowed tool centres on another grid, on or inside the line the pass along the
    // walls runs on.
    geom2d::Aabb2 box = in.area.bounds();
    box.min -= Vec2::Constant(r + 1.0);
    box.max += Vec2::Constant(r + 1.0);
    // The width of a straight cut at the engagement limit: the stepover, or the width a set
    // largest engagement angle gives (#336).
    const double width =
        in.maxEngagement ? r * (1.0 - std::cos(std::min(*in.maxEngagement, std::numbers::pi))) : ae;
    // The grid's cell: the tool's (DL-0018), and a twelfth of that width at most, so the
    // engagement of a thin cut is read as finely as a thick one's (at a tenth of the diameter the
    // tool's cell is an eighth of the cut, and entries into corners read 10° under).
    const double cell = std::clamp(std::min(clearingCell(r), width / 12.0), 0.03, 0.15);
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
    // Without the pass along the walls (#334), that rim too, as the traces leave it: it stays on
    // the walls, reported and left standing for the levels under it.
    Regions walls;
    if (!in.wallPass) {
        walls =
            geom2d::subtract(geom2d::intersect(in.material, geom2d::offset(whole, r, clip), clip),
                             geom2d::offset(whole, r - 2.0 * cell, clip), clip);
    }
    // The engagement is read on all the material a tool position can touch, up to the part's
    // allowance (the rim included: in an acute corner the tool meets it on both sides, and left
    // out it read 5° under what was cut).
    CellGrid grid(box, cell);
    grid.fill(geom2d::intersect(in.material, geom2d::offset(whole, r, clip), clip), true, tol);
    // The material worth cutting (less that rim), on a grid of the same cells: what decides
    // whether a trace still has work. Judged on the engagement's grid, the rim along a wall
    // kept a trace sliding round a pocket's walls after its corner was done, and it ended far
    // from the corner's next pass.
    CellGrid work(box, cell);
    work.fill(remaining, true, tol);
    // Cutting clears both (into undo logs when given: `log` the work grid's, `gridLog` the
    // engagement grid's).
    // The engagement grid keeps the cells the tool's disk does not take whole (their centres up
    // to half a cell inside its edge): the material an engagement is read on errs toward too much,
    // never too little. Cleared by their centres, the edge a cut left stood anywhere up to half a
    // cell inside where it is, and a cut running nearly along that edge (the slices across a
    // narrow channel, a third of a millimetre on from the last) read it 12° under: an independent
    // replay found 70° where the limit was 66° and the grid here 58°.
    const double engagementClear = r - 0.5 * cell;
    std::uint64_t gridVersion = 0; // changes whenever the grids do (a ring read is then stale)
    const auto cutDisk = [&](const Vec2& q, std::vector<std::uint32_t>* log = nullptr,
                             std::vector<std::uint32_t>* gridLog = nullptr) {
        ++gridVersion;
        grid.clearDisk(q, engagementClear, gridLog);
        work.clearDisk(q, r, log);
    };
    // The tool's positions keep on or inside the line the pass along the walls runs on (a cell
    // inside the area), so that pass is the last cut at every wall and leaves each level's wall
    // where the next one's is: a position lands anywhere in a cell whose centre is in the region,
    // so the region is half a cell narrower than that line. Let up to the area's edge, the traces
    // ended against a wall anywhere from it to a cell inside it, and each level's wall stood a
    // little further out or in than the next: the levels below rapided and rubbed through those
    // films (#72).
    CellGrid allowed(box, cell);
    allowed.fill(geom2d::offset(whole, -1.5 * cell, clip), true, tol);
    // The pass along the walls itself, its arcs in and out and the moves to and from it: on that
    // line, which a grid of the region above holds none of.
    CellGrid wallAllowed(box, cell);
    wallAllowed.fill(geom2d::offset(whole, -0.5 * cell, clip), true, tol);

    // The engagement limit is the angle of a straight cut one stepover wide: the stepover the
    // user set is the radial depth no move exceeds. A largest engagement angle the user set
    // replaces it (#336). The tool runs at it wherever the material
    // allows, and below it only where there is less to take (a thin band at a wall, the tip of a
    // corner). (Read on a ring a cell outside the tool, the measured angle is the larger, so the
    // cut is a little narrower than that.)
    // The tool is held 1° under it: an independent replay on a finer grid reads up to a degree
    // more than the grid here. (Held 2° under while the grid read a cut's edge where its cells'
    // centres put it, the replay still read 3° to 6° more where a cut met material in a tight
    // place; reading the edge as the engagement grid now does, the scenarios' worst is under it.)
    // (At most a quarter of the angle: at a stepover whose angle is under 4° the 1° would be most
    // of it, or all, and no step could be taken.)
    const double thetaStar = in.maxEngagement.value_or(engagementAngle(ae, r));
    const double thetaMax = thetaStar - std::min(degToRad(1.0), 0.25 * thetaStar);
    const double ds = std::max(cell, std::min(0.5, 0.1 * r));
    // The tightest turn: a radius of a quarter of the tool's, so the tool wraps round the tip of
    // a corner of material without zigzagging along an edge; or the user's smallest path radius
    // where that is larger (#332).
    const double minRadius = in.minPathRadius;
    const double maxTurn = std::min(degToRad(45.0), ds / std::max(0.25 * r, minRadius));
    // Whether a corner from heading `from` into `to` (unit vectors) between moves at least `length`
    // long turns no tighter than the smallest path radius, as a step of a trace may: by at most
    // `length` / R. Without a heading to turn from, no.
    const auto gentle = [&](const std::optional<Vec2>& from, const Vec2& to, double length) {
        if (minRadius <= 0.0) {
            return true;
        }
        return from && std::acos(std::clamp(from->dot(to), -1.0, 1.0)) <= length / minRadius + 1e-9;
    };
    // The side of the trace being cut: climbing, the material on its right (DL-0127). One side
    // for the level, or under Both each trace's own; `sense` is the way it turns into the
    // material.
    bool climb = in.climb;
    double sense = climb ? -1.0 : 1.0;
    const auto cutOnSide = [&](bool climbing) {
        climb = climbing;
        sense = climbing ? -1.0 : 1.0;
    };
    // Getting from one cut to the next: a way at depth cutting nothing (at the link feed,
    // round what stands in the way) when it is no longer than the user's limit, else a lift.
    const double maxStayDown = in.maxStayDown;
    // Which cut to go to next is weighed on time: the way at depth there (where it may be taken)
    // against a lift (up, across and down at rapid, the last of the way down at the plunge
    // feed). The rapid rate is the setup's machine's, or where that is not known the one the
    // time estimate assumes (toolpath::MachineLimits): it only ranks the starts, no feed comes
    // from it.
    const double planningRapid =
        ctx.rapidRate > 0.0 ? ctx.rapidRate : toolpath::MachineLimits{}.rapidRate;
    const double liftHeight = std::max(in.retract - z, 0.0);
    const auto liftTime = [&](double across) {
        return (2.0 * liftHeight + across) / planningRapid +
               (ctx.feeds.plunge > 0.0 ? ctx.heights.feedClearance / ctx.feeds.plunge : 0.0);
    };
    // (Their area is the area itself, not the line inside it the traces keep to: the pass along
    // the walls runs on that line, which a grid of the region inside it holds none of, and every
    // move to or from the pass lifted.)
    const LevelLinks links(in, grid, box, cell, 0.0, maxStayDown, ctx);
    const LevelLinks lifter(in, grid, box, cell, 0.0, 0.0, ctx); // never at depth

    // The engagement at `c` facing `d`: the part of the front half of a circle a cell outside the
    // tool that lies on material, in 0.5° samples. A cell out rather than half a cell: an edge on
    // the grid is placed to within a cell, and read half a cell out a turn into the material
    // measured up to 4° under what an exact replay found; a cell out errs the other way.
    const double ring = r + cell;
    // The ring's points, every 0.5° round the full circle (computed once: sampling with sines
    // and cosines was most of the time left once the polygons were kept small).
    constexpr int kRing = 720;
    constexpr int kHalf = kRing / 4; // 90°
    std::vector<Vec2> ringOffsets(kRing);
    for (int k = 0; k < kRing; ++k) {
        ringOffsets[static_cast<std::size_t>(k)] = ring * unit(kTwoPi * k / kRing);
    }
    const auto ringIndex = [&](const Vec2& d) {
        const int k = static_cast<int>(std::lround(std::atan2(d.y(), d.x()) / kTwoPi * kRing));
        return ((k % kRing) + kRing) % kRing;
    };
    // The ring round the point a step starts from is read once for all the headings tried
    // there: its occupancy, summed (twice round, so any half circle is one difference).
    Vec2 cachedAt(std::numeric_limits<double>::quiet_NaN(), 0.0);
    std::uint64_t cachedVersion = 0;
    std::vector<int> cachedSum(2 * kRing + 1, 0);
    std::vector<int> cachedWorkSum(2 * kRing + 1, 0); // the same on the work grid
    const auto readRing = [&](const Vec2& c) {
        cachedAt = c;
        cachedVersion = gridVersion;
        for (int k = 0; k < 2 * kRing; ++k) {
            const Vec2 q = c + ringOffsets[static_cast<std::size_t>(k % kRing)];
            cachedSum[static_cast<std::size_t>(k) + 1] =
                cachedSum[static_cast<std::size_t>(k)] + (grid.at(q) ? 1 : 0);
            cachedWorkSum[static_cast<std::size_t>(k) + 1] =
                cachedWorkSum[static_cast<std::size_t>(k)] + (work.at(q) ? 1 : 0);
        }
    };
    // Material samples on the ring round `c` from index `k0` to `k1` (inclusive, k0 <= k1 <
    // k0 + kRing).
    const auto countOn = [&](const Vec2& c, int k0, int k1, bool onWork = false) {
        if (c == cachedAt && cachedVersion == gridVersion) {
            const std::vector<int>& sum = onWork ? cachedWorkSum : cachedSum;
            return sum[static_cast<std::size_t>(k1 + 1)] - sum[static_cast<std::size_t>(k0)];
        }
        const CellGrid& g = onWork ? work : grid;
        int on = 0;
        for (int k = k0; k <= k1; ++k) {
            if (g.at(c + ringOffsets[static_cast<std::size_t>(k % kRing)])) {
                ++on;
            }
        }
        return on;
    };
    const auto engagement = [&](const Vec2& c, const Vec2& d) {
        const int from = (ringIndex(d) - kHalf + kRing) % kRing; // the front half: 181 samples
        return std::numbers::pi * countOn(c, from, from + 2 * kHalf) / (2 * kHalf);
    };
    // Climbing, the engaged arc starts beside the tool on the side of the finished wall (the
    // right) and runs forward from there: material in the front half outside that window (past
    // the limit from the side: the far side of a band the tool is crossing, material ahead on
    // the other side) means the tool is crossing it or cutting conventionally. Measured by the
    // total alone, a band narrower than the tool never brought the engagement to the limit, and
    // the tool turned across it and back again in small circles all along it.
    const int window = static_cast<int>(std::ceil((thetaMax + degToRad(1.0)) / kTwoPi * kRing));
    // (Counted on the material worth cutting: the film along a wall, met ahead in an inside
    // corner, is contact but next to no depth of cut, and counted it stopped the wall pass at
    // every inside corner.)
    const auto offSide = [&](const Vec2& c, const Vec2& d) {
        const int from = (ringIndex(d) - kHalf + kRing) % kRing;
        return climb ? countOn(c, from + window + 1, from + 2 * kHalf, true)
                     : countOn(c, from, from + 2 * kHalf - window - 1, true);
    };
#if OCAM_DEV_TRACES
    std::optional<Vec2> watch; // debugging aid: OCAM_CE_WATCH="x,y" prints the steps near it
    if (const char* w = std::getenv("OCAM_CE_WATCH")) {
        double wx = 0.0;
        double wy = 0.0;
        if (std::sscanf(w, "%lf,%lf", &wx, &wy) == 2) {
            watch = Vec2(wx, wy);
        }
    }
#endif
    // Within the limit at both ends of a step, and at its quarter points where the engagement
    // changes across it or comes near the limit: passing the tip of a corner of material, a step
    // read 66° at its start and 45° at its end and cut 72° between them. And within it by the
    // engagement's change over a cell of travel: the grid places an edge to within a cell, which
    // is worth that much where the engagement changes fast along the path (entering an acute
    // corner a step read 28° to 58°, and an exact replay 66° at its end).
    // `side`: the material must also lie on the cutting side (a trace choosing its heading; not
    // the pass along a wall, whose way is given: stock ahead of it past a bend of the wall is its
    // to take, and held to the side it stopped and started again at every bend).
    const auto within = [&](const Vec2& a, const Vec2& d, const Vec2& p, bool side = true) {
        // A sample or two off the side is the grid's noise.
        if (side && (offSide(a, d) > 2 || offSide(p, d) > 2)) {
            return false;
        }
        const double e0 = engagement(a, d);
        const double e1 = engagement(p, d);
        const double margin = std::abs(e1 - e0) * cell / std::max((p - a).norm(), cell);
        if (std::max(e0, e1) + margin > thetaMax) {
            return false;
        }
        // (Steady and well under the limit, the quarter points' engagement is not read; the
        // side still is, at the middle.)
        if (std::abs(e1 - e0) < degToRad(5.0) && std::max(e0, e1) < thetaMax - degToRad(10.0)) {
            return !side || offSide(a + 0.5 * (p - a), d) <= 2;
        }
        for (const double u : {0.25, 0.5, 0.75}) {
            const Vec2 q = a + u * (p - a);
            if (engagement(q, d) + margin > thetaMax || (side && offSide(q, d) > 2)) {
                return false;
            }
        }
        return true;
    };

    // One trace: the tool at `start` (at depth, just clear of the material), heading `heading0`,
    // follows the material (the feed-direction field of constant-engagement offsetting): each
    // step takes the heading furthest into the material whose engagement is within the limit.
    // The heading may turn into the material only by the turn limit a step (the path turns,
    // it does not zigzag on the grid's noise) but away from it by up to 60° (turning away only
    // lowers the engagement: an inside corner of the material is a corner of the path). The
    // trace ends where no heading in that window is within the limit (a dead end: a corner of
    // material against a wall), or where none of them would cut anything (the material is
    // done here: past its end, or round its last tip). The grid is cut as it goes.
    struct Trace {
        std::vector<Vec2> pts;
        std::size_t firstCut = 0; ///< Index of the point before the first one that removed any.
        bool cut = false;
        double removedCells = 0.0;
        std::vector<std::uint32_t> workLog; ///< What the trace cleared, to undo it.
        std::vector<std::uint32_t> gridLog;
    };
    const double maxAway =
        minRadius > 0.0 ? std::min(degToRad(60.0), ds / minRadius) : degToRad(60.0);
    const auto trace = [&](const Vec2& start, double heading0) {
        Trace out;
        out.pts.push_back(start);
        Vec2 p = start;
        double h = heading0;
        double travelled = 0.0;
        std::size_t lastCut = 0;
        std::size_t gridLogAtLastCut = 0; // the engagement grid's log up to the last step kept
        std::vector<std::uint32_t>& log = out.workLog;
        // A step from `p` heading `a`: allowed, within the limit at both ends (and between, see
        // `within`), and, turning, at its end facing the arc's end tangent (the path is cut as
        // arcs, whose direction at the end is turned half the step's turn past the chord).
        const auto feasible = [&](double a) {
            const Vec2 d = unit(a);
            const Vec2 q = p + ds * d;
            if (!allowed.at(q) || !within(p, d, q)) {
                return false;
            }
            const double turn = std::remainder(a - h, kTwoPi);
            if (std::abs(turn) >= 1e-6 && engagement(q, unit(a + 0.5 * turn)) > thetaMax) {
                return false;
            }
            // Under a smallest path radius the trace turns back out of the material no faster
            // than a step / R: a heading is taken only if the steps after it, turning out as fast
            // as that, stay within the limit. (Taking the deepest heading within the limit, the
            // trace from a helix of about R ran into the material faster than it could turn back
            // out, and ended at its first steps: the closed area was left.)
            if (minRadius > 0.0) {
                Vec2 at = q;
                double heading = a;
                for (int k = 0; k < 3; ++k) {
                    heading -= sense * maxAway;
                    const Vec2 dk = unit(heading);
                    const Vec2 next = at + ds * dk;
                    if (allowed.at(next) && !within(at, dk, next)) {
                        return false;
                    }
                    at = next;
                }
            }
            return true;
        };
        for (int guard = 0; guard < 400000; ++guard) {
            if (guard % 256 == 255) {
                ctx.cancel.throwIfCancelled();
            }
            // Nothing to cut anywhere in the window (read at the deepest turn and straight on):
            // the material is done here. Before the first cut the tool is still closing in on
            // it from the entry (a tool radius at most).
            const auto engages = [&](double a) {
                const Vec2 d = unit(a);
                const Vec2 c = p + ds * d;
                const int from = (ringIndex(d) - kHalf + kRing) % kRing;
                for (int k = from; k <= from + 2 * kHalf; ++k) {
                    if (work.at(c + ringOffsets[static_cast<std::size_t>(k % kRing)])) {
                        return true;
                    }
                }
                return false;
            };
            if (!engages(h + sense * maxTurn) && !engages(h)) {
                if (out.cut || travelled > r) {
                    break;
                }
            }
            readRing(p);
            // From the deepest turn into the material toward the furthest away; the first
            // heading within the limit, refined toward the material by bisection.
            const int samples = 16;
            const double span = maxTurn + maxAway;
            std::optional<double> chosen;
            double previous = h + sense * maxTurn;
            if (feasible(previous)) {
                chosen = previous;
            } else {
                for (int k = 1; k <= samples; ++k) {
                    const double a = h + sense * maxTurn - sense * span * k / samples;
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
#if OCAM_DEV_TRACES
                if (dbg) {
                    std::fprintf(stderr, "DBG ce   dead end at (%.2f, %.2f)\n", p.x(), p.y());
                }
#endif
                break;
            }
            // Straight on where that is within the limit and nearly as far in: the heading
            // chosen on the grid wanders by fractions of a degree step to step, and the path
            // followed that in small jitters.
            if (std::abs(std::remainder(*chosen - h, kTwoPi)) < degToRad(1.5) && feasible(h)) {
                chosen = h;
            }
#if OCAM_DEV_TRACES
            if (watch && (p - *watch).norm() < 1.0) {
                const Vec2 d = unit(*chosen);
                std::fprintf(stderr,
                             "DBG ce watch (%.2f, %.2f) -> heading %.1f: start %.1f end %.1f "
                             "(limit %.1f)\n",
                             p.x(), p.y(), radToDeg(*chosen), radToDeg(engagement(p, d)),
                             radToDeg(engagement(p + ds * d, d)), radToDeg(thetaMax));
            }
#endif
            h = *chosen;
            const Vec2 q = p + ds * unit(h);
            const std::size_t before = log.size();
            cutDisk(q, &log, &out.gridLog);
            const std::size_t removed = log.size() - before;
            if (removed > 0) {
                gridLogAtLastCut = out.gridLog.size();
            }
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
            }
        }
        // What follows the last step that removed material cleared nothing: dropped.
        // (With what its steps cleared on the engagement grid put back: the rim along a wall
        // the dropped steps touched still stands.)
        if (out.cut && lastCut + 1 < out.pts.size()) {
            out.pts.resize(lastCut + 1);
            if (gridLogAtLastCut < out.gridLog.size()) {
                ++gridVersion;
                grid.restore(std::vector<std::uint32_t>(
                    out.gridLog.begin() + static_cast<std::ptrdiff_t>(gridLogAtLastCut),
                    out.gridLog.end()));
                out.gridLog.resize(gridLogAtLastCut);
            }
        }
        return out;
    };

    std::vector<std::vector<Vec2>> cutPaths;
    // The tool's direction at the end of its last move at depth: a link from there turns
    // tangent out of it (LevelLinks).
    std::optional<Vec2> heading;
    // The way off the material at the end of a cut (heading `h` at `p`): a quarter arc turning
    // to the cleared side, within the limit like any step, of the lead radius or half that; none
    // where neither fits (a dead end against a wall).
    // The cleared side of a cut heading `h`: where a lead-out's quarter arc ends up heading, and
    // (reversed) where an entry's starts from. (The arcs' own tangents: the chord of their last
    // or first step is 11° off them on an arc of four steps.)
    const auto clearedSide = [&](const Vec2& h) {
        return climb ? Vec2(-h.y(), h.x()) : Vec2(h.y(), -h.x());
    };
    const auto leadOut = [&](const Vec2& p, const Vec2& h, const CellGrid& room) {
        const Vec2 n = climb ? Vec2(-h.y(), h.x()) : Vec2(h.y(), -h.x()); // cleared side
        for (const double rho : {in.leadRadius, 0.5 * in.leadRadius}) {
            if (rho <= 0.0) {
                break;
            }
            if (rho < minRadius) {
                continue; // tighter than the user allows
            }
            const Vec2 c = p + rho * n;
            const double a0 = std::atan2((p - c).y(), (p - c).x());
            const double sweep = (climb ? 0.5 : -0.5) * std::numbers::pi;
            const int k =
                std::max(4, static_cast<int>(std::ceil(0.5 * std::numbers::pi * rho / ds)));
            std::vector<Vec2> arc{p};
            bool ok = true;
            for (int i = 1; i <= k && ok; ++i) {
                const Vec2 q = c + rho * unit(a0 + sweep * i / k);
                const Vec2 d = q - arc.back();
                ok = room.at(q) && within(arc.back(), d.normalized(), q);
                arc.push_back(q);
            }
            if (ok) {
                return arc;
            }
        }
        return std::vector<Vec2>{};
    };
    // The line the pass along the walls runs on: the area's edge a cell inside, as loops a step
    // apart, climbing (the region on their left, the wall on their right; reversed for
    // conventional).
    // (A cell inside the area's edge: any point of the pass then lies in a cell the links' grid of
    // the area holds; on the traces' own edge, half a cell in, a point's cell could read as
    // outside, and a move to it lifted and fed down the level's depth.)
    // Under a smallest path radius (#332) the line is rounded to it in the area's inside corners
    // (opened by it), and where it goes round an outside corner tighter than that (round the
    // part's corners it turns on an arc of the tool's radius) its points are marked (`wallTight`):
    // the pass and the moves along the wall stop short of them.
    std::vector<std::vector<Vec2>> wallLoops;
    std::vector<std::vector<char>> wallTight;
    Regions wallLine = geom2d::offset(whole, -cell, clip);
    if (minRadius > 0.0) {
        wallLine = geom2d::offset(geom2d::offset(wallLine, -minRadius, clip), minRadius, clip);
    }
    for (const Region& region : wallLine) {
        std::vector<const Polyline*> boundary{&region.outer};
        for (const Polyline& hole : region.holes) {
            boundary.push_back(&hole);
        }
        for (const Polyline* loop : boundary) {
            std::vector<Vec2> pts = loop->discretize(coarse.chordTolerance);
            if (pts.size() < 3) {
                continue;
            }
            pts.push_back(pts.front());
            if (!in.climb) {
                std::reverse(pts.begin(), pts.end());
            }
            // (Read on the line at steps of ds: on the coarse points, a small arc between long
            // edges read as one wide turn, and its points were not marked.)
            std::vector<Vec2> line = resample(pts, ds);
            std::vector<char> tight = tighterThan(line, minRadius, ds);
            wallLoops.push_back(std::move(line));
            wallTight.push_back(std::move(tight));
        }
    }
    // A trace that ends against a wall (no lead-out fits: its arc would run into the wall) goes on
    // along the wall's line from there, as the pass along the walls does, for up to a tool radius
    // while each step is within the limit: it takes the scallop its end leaves in the wall, and
    // the tool, heading along the wall, can lead out away from it. None where the end is not on
    // that line or the first step is not within the limit.
    // (`from`: the trace's heading at its end; under a smallest path radius the first step along
    // the wall turns from it no tighter, and the way stops short of a bend tighter than that.)
    const auto alongWall = [&](const Vec2& p, const Vec2& from) {
        std::vector<Vec2> way;
        const std::vector<Vec2>* best = nullptr;
        const std::vector<char>* tight = nullptr;
        std::size_t at = 0;
        double nearest = 2.0 * cell;
        for (std::size_t l = 0; l < wallLoops.size(); ++l) {
            const auto& loop = wallLoops[l];
            for (std::size_t i = 0; i + 1 < loop.size(); ++i) {
                const double d = (loop[i] - p).norm();
                if (d < nearest) {
                    nearest = d;
                    best = &loop;
                    tight = &wallTight[l];
                    at = i;
                }
            }
        }
        if (best == nullptr) {
            return way;
        }
        const std::size_t n = best->size() - 1; // the last point repeats the first
        way.push_back(p);
        double length = 0.0;
        // (The loops run the level's way; a trace of the other side goes along them backwards.)
        const bool backwards = climb != in.climb;
        Vec2 along = from;
        for (std::size_t k = 1; k <= n && length < r; ++k) {
            const std::size_t j = (backwards ? at + n - k : at + k) % n;
            const Vec2& q = (*best)[j];
            const Vec2 d = q - way.back();
            // (A step of a thousandth of a millimetre onto the line was a move the post wrote
            // as none: the program's moves no longer matched the toolpath's.)
            if (d.norm() < 0.5 * ds) {
                continue;
            }
            if ((*tight)[j] || !gentle(along, d.normalized(), std::min(ds, d.norm()))) {
                break;
            }
            along = d.normalized();
            if (!within(way.back(), d.normalized(), q, false)) {
                break;
            }
            length += d.norm();
            way.push_back(q);
        }
        if (way.size() < 2) {
            way.clear();
        }
        return way;
    };
    const auto emit = [&](Trace& t) {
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
        const Vec2 last = t.pts.back() - t.pts[t.pts.size() - 2];
        heading = last.norm() > 1e-9 ? std::optional<Vec2>(last.normalized()) : std::nullopt;
        if (heading && t.cut) {
            std::vector<Vec2> out = leadOut(t.pts.back(), *heading, allowed);
            if (out.size() < 2) {
                const std::vector<Vec2> along = alongWall(t.pts.back(), *heading);
                if (!along.empty()) {
                    b.follow(geom2d::fitArcs(along, false, 2.0 * tol), z, FeedClass::Cut,
                             ctx.feeds.cut);
                    for (const Vec2& q : resample(along, ds)) {
                        cutDisk(q);
                    }
                    cutPaths.push_back(along);
                    heading = (along.back() - along[along.size() - 2]).normalized();
                    out = leadOut(along.back(), *heading, wallAllowed);
                }
            }
            if (out.size() >= 2) {
                b.follow(geom2d::fitArcs(out, false, 2.0 * tol), z, FeedClass::LeadOut,
                         ctx.feeds.lead);
                for (const Vec2& q : out) {
                    cutDisk(q);
                }
                cutPaths.push_back(out);
                heading = clearedSide(*heading);
            }
        }
    };
    // To `e`, where the tool leaves in direction `into`: at depth a turn, a straight and a turn
    // tangent to the tool's heading and to `into` where that is clear (LevelLinks), else the
    // lowest way that is safe; true where it stays at depth. With `dryRun`, only whether it would.
    // `chord`: the direction of the first straight of the entry arc at
    // `e`, where it is written as straights (half a step off `into`).
    // The direction of a path's first straight; none for a point.
    const auto firstChord = [](const std::vector<Vec2>& path) -> std::optional<Vec2> {
        if (path.size() < 2 || (path[1] - path[0]).norm() < 1e-12) {
            return std::nullopt;
        }
        return (path[1] - path[0]).normalized();
    };
    // The direction the tool arrives at the last `goTo`'s point on a straight at depth; none
    // where it arrived along `into` (a turning link) or from above.
    std::optional<Vec2> arrivedAlong;
    const auto goTo = [&](const Vec2& e, const std::optional<Vec2>& into,
                          const std::optional<Vec2>& chord, bool dryRun = false) {
        if (!dryRun) {
            arrivedAlong.reset();
        }
        const bool atDepth = std::abs(b.position().z() - z) < 1e-9;
        const Vec2 here = b.position().head<2>();
        const auto swept = [&](const std::vector<Vec2>& way) {
            for (const Vec2& q : resample(way, ds)) {
                cutDisk(q);
            }
            if (way.size() >= 2) {
                cutPaths.push_back(way);
            }
        };
        // At depth, when a clear way is no longer than the user's limit: it turns tangent out of
        // the tool's heading (the lead-out's end) and into the entry's direction where that is
        // clear (LevelLinks: an arc, a straight and an arc).
        // (Every point of it an allowed position, out of the stock that is another level's:
        // two positions a step apart can lie either side of a thin projection of the part.)
        const auto open = [&](const Vec2& q) {
            return wallAllowed.at(q) && !anyContains(in.standing, q, tol);
        };
        const auto openLine = [&](const Vec2& from, const Vec2& to) {
            const std::vector<Vec2> line = resample({from, to}, 0.5 * cell);
            return std::all_of(line.begin(), line.end(), open);
        };
        // (Under a smallest path radius only where neither end turns tighter than it.)
        const auto straightOn = [&](const Vec2& from, const Vec2& to) {
            const double length = (to - from).norm();
            if (minRadius <= 0.0) {
                return true;
            }
            if (length < 1e-9) {
                return into && gentle(heading, *into, ds);
            }
            const Vec2 d = (to - from) / length;
            // (Into the entry arc as the toolpath has it: along its tangent, or its first
            // straight, whichever turns more.)
            return gentle(heading, d, std::min(ds, length)) &&
                   (!into || gentle(d, *into, std::min(ds, length))) &&
                   (!chord || gentle(d, *chord, std::min(ds, length)));
        };
        if (atDepth && (e - here).norm() <= 2.0 * ds && openLine(here, e) && straightOn(here, e)) {
            if (dryRun) {
                return true;
            }
            // Where the tool stands, to a step or two (the next cut starts where the last one
            // ended): it feeds over. Standing against the material it has just cut, no way from
            // there counts as clear, and it retracted and fed down the level's depth on the spot.
            if ((e - here).norm() > 1e-9) {
                // (At the link feed where it cuts nothing, else at the cutting feed.)
                b.feed(Vec3(e.x(), e.y(), z), FeedClass::Link,
                       links.clearLine(here, e) ? ctx.feeds.link : ctx.feeds.cut);
                swept({here, e});
                arrivedAlong = (e - here).normalized();
            } else {
                arrivedAlong = heading;
            }
            cutDisk(e);
            return true;
        }
        if (atDepth) {
            // (Under a smallest path radius, only a way of turns of it or wider stays at depth.)
            const bool linked =
                minRadius > 0.0
                    ? heading && into && !links.turningWay(here, *heading, e, *into).empty()
                    : (e - here).norm() <= maxStayDown &&
                          (links.clearLine(here, e) ||
                           !links.clearWay(here, e, maxStayDown).empty());
            if (linked) {
                if (dryRun) {
                    return true;
                }
                swept(links.moveTo(b, e, heading, into));
                cutDisk(e);
                return true;
            }
        }
        // Straight over, cutting, where every step of the way is within the limit like any step
        // of a trace (the next cut starts a little way along the same material). Tried on the
        // grids and taken back when `keep` is not set or a step fails.
        const auto cutOver = [&](const Vec2& from, const Vec2& to, bool keep) {
            const std::vector<Vec2> over = resample({from, to}, ds);
            bool ok = true;
            std::vector<std::uint32_t> workLog;
            std::vector<std::uint32_t> gridLog;
            for (std::size_t k = 1; k < over.size() && ok; ++k) {
                const Vec2 d = over[k] - over[k - 1];
                // (Out of the stock that is another level's: it is not on the grids.)
                ok = open(over[k]) && within(over[k - 1], d.normalized(), over[k]);
                cutDisk(over[k], &workLog, &gridLog);
            }
            if (!ok || !keep) {
                ++gridVersion;
                grid.restore(gridLog);
                work.restore(workLog);
            }
            return ok;
        };
        if (atDepth && (e - here).norm() <= maxStayDown && straightOn(here, e) &&
            cutOver(here, e, !dryRun)) {
            if (dryRun) {
                return true;
            }
            b.feed(Vec3(e.x(), e.y(), z), FeedClass::Cut, ctx.feeds.cut);
            cutPaths.push_back({here, e});
            arrivedAlong = (e - here).normalized();
            return true;
        }
        if (dryRun) {
            return false; // it lifts
        }
        // A lift. The tool comes down at rapid to the feed clearance only where it keeps that
        // clearance from everything to the side (DL-0018), and an entry is by its nature next to
        // the material: so it comes down at the nearest such point with a clear way at depth to
        // the entry, and feeds over (a feed straight down the level's depth at the entry took
        // 13 s of the titanium part's 102).
        std::optional<Vec2> down;
        bool cutting = false; // the way over from there cuts (within the limit)
        // (Under a smallest path radius only behind the entry, so the way over runs on into it.)
        for (const bool allowCut : {false, true}) {
            for (double rho = 0.0; rho <= 4.0 * r && !down; rho += 0.25 * r) {
                const bool behind = minRadius > 0.0 && into;
                const int n = rho > 0.0 && !behind ? 16 : 1;
                for (int k = 0; k < n && !down; ++k) {
                    const Vec2 d =
                        behind ? Vec2(e - rho * *into) : Vec2(e + rho * unit(kTwoPi * k / n));
                    if (!lifter.clearLine(d, d, true)) {
                        continue;
                    }
                    if (rho == 0.0 || links.clearLine(d, e) ||
                        (allowCut && allowed.at(d) && cutOver(d, e, false))) {
                        down = d;
                        cutting = allowCut && rho > 0.0 && !links.clearLine(d, e);
                    }
                }
            }
        }
#if OCAM_DEV_TRACES
        if (dbg && atDepth && (e - here).norm() < 4.0 * r) {
            const Vec2 back = here - (e - here).normalized() * 1.0;
            std::fprintf(stderr,
                         "DBG ce   short lift: line %d, way(budget %.0f) %zu, way(200) %zu, "
                         "here free %d, e free %d, step back free %d, e allowed %d\n",
                         int(links.clearLine(here, e)), maxStayDown,
                         links.clearWay(here, e, maxStayDown).size(),
                         links.clearWay(here, e, 200.0).size(), int(links.clearLine(here, here)),
                         int(links.clearLine(e, e)), int(links.clearLine(back, back)),
                         int(allowed.at(e)));
            std::fprintf(stderr,
                         "DBG ce   e: in area %d, standing %d, overhead %d, material within "
                         "r-cell %d, within r-cell/2 %d\n",
                         int(in.area.contains(e, tol)), int(anyContains(in.standing, e, tol)),
                         int(anyContains(in.overhead, e, tol)), int(grid.anyWithin(e, r - cell)),
                         int(grid.anyWithin(e, r - 0.5 * cell)));
        }
        if (dbg) {
            std::fprintf(stderr,
                         "DBG ce lift from (%.2f, %.2f) to (%.2f, %.2f): %.1f mm, down %s\n",
                         here.x(), here.y(), e.x(), e.y(), (e - here).norm(),
                         down ? ((*down - e).norm() > 1e-9 ? "beside" : "at it") : "fed");
        }
#endif
        lifter.moveTo(b, down.value_or(e));
        if (down && (*down - e).norm() > 1e-9) {
            const std::vector<Vec2> over{*down, e};
            b.follow(Polyline::fromPoints(over, false), z,
                     cutting ? FeedClass::Cut : FeedClass::Link,
                     cutting ? ctx.feeds.cut : ctx.feeds.link);
            swept(over);
        }
        cutDisk(e);
        return false;
    };

    // The entry to a front at `p0` (a tool position just clear of the material) heading `t`
    // along it: a quarter arc from the cleared side, tangent to the front at `p0`, so the tool
    // arrives moving along the front with the material on its cutting side and the trace's
    // rule rolls it into the cut (the initial condition of constant-engagement offsetting).
    // The arc (of the lead radius) cuts nothing; where it does not fit, one of half that; else
    // none (the tool is brought to `p0` itself).
    const auto entryArc = [&](const Vec2& p0, const Vec2& t, const CellGrid& room) {
        const Vec2 n = climb ? Vec2(-t.y(), t.x()) : Vec2(t.y(), -t.x()); // cleared side
        const double a0 = std::atan2(-t.y(), -t.x());
        const double sweep = (climb ? 0.5 : -0.5) * std::numbers::pi;
        for (const double rho : {in.leadRadius, 0.5 * in.leadRadius}) {
            if (rho <= 0.0) {
                break;
            }
            if (rho < minRadius) {
                continue; // tighter than the user allows
            }
            const Vec2 c = p0 + rho * n;
            const int k =
                std::max(4, static_cast<int>(std::ceil(0.5 * std::numbers::pi * rho / ds)));
            std::vector<Vec2> arc;
            bool clear = true;
            for (int i = 0; i <= k && clear; ++i) {
                const Vec2 q = i == k ? p0 : Vec2(c + rho * unit(a0 + sweep * i / k));
                // Clear of the material all the way; the arc's start, where the tool comes down
                // when it is lifted there, not under material above the level.
                clear = room.at(q) && !grid.anyWithin(q, r - 0.5 * cell) &&
                        (i > 0 || !anyContains(in.overhead, q, tol));
                arc.push_back(q);
            }
            if (clear) {
                return arc;
            }
        }
        return std::vector<Vec2>{p0};
    };

    // Closed areas (no tool centre clear of the material at the start) begin with a helix at
    // the point of the area furthest from its edge.
    const auto enterClosed = [&]() -> std::optional<std::pair<Vec2, double>> {
        double lo = 0.0;
        double hi = 0.5 * std::max(box.max.x() - box.min.x(), box.max.y() - box.min.y());
        Regions deepest;
        // On a rough outline (the deepest point to a few hundredths: 24 offsets of the exact
        // area were most of the time left on a large part).
        const geom2d::ClipOptions rough{std::max(tol, 0.05)};
        const Regions outline = simplified(whole, 0.02, coarse.chordTolerance);
        for (int it = 0; it < 14; ++it) {
            const double mid = 0.5 * (lo + hi);
            Regions shrunk = geom2d::offset(outline, -mid, rough);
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
        // The height the entry comes down to at rapid: within the feed clearance of the part's
        // allowance, material over the part may stand above the approach height (rest roughing),
        // and the tool comes down from `nearPartZ` as a link's entry does (DL-0018).
        const auto downTo = [&](double reach) {
            if (in.nearPartZ <= in.approachZ + 1e-9) {
                return in.approachZ;
            }
            const Regions near =
                geom2d::offset(in.forbidden, ctx.heights.feedClearance + reach, coarse);
            return anyContains(near, c, tol) ? in.nearPartZ : in.approachZ;
        };
        if (in.entry == EntryKind::Plunge) {
            b.rapidAbove(c, in.retract, downTo(0.0));
            b.feed(Vec3(c.x(), c.y(), z), FeedClass::Plunge, ctx.feeds.plunge);
            cutDisk(c);
            cutPaths.push_back({c, c});
            report.cutAnything = true;
            return std::make_pair(c, 0.0);
        }
        if (rh < in.minHelixRadius.value_or(kMinHelixRadiusShare * r)) {
            report.noEntry = c;
            return std::nullopt;
        }
        // Anticlockwise for climbing (the material outside, on the right).
        Polyline circle = Polyline::circle(c, rh);
        if (!in.climb) {
            circle.reverse();
        }
        const Vec2 s = circle.vertices().front().p;
        b.rapidAbove(s, in.retract, downTo(rh));
        const double rampTan = std::tan(std::clamp(in.rampAngle, degToRad(0.1), degToRad(45.0)));
        if (in.entry == EntryKind::Helix) {
            b.helix(c, rh, z, kTwoPi * rh * rampTan, !in.climb, ctx.feeds.ramp);
        } else {
            // The ramp ends its last lap flat from where it reached the depth: one more lap
            // takes the wedge left under the start of that lap, so the circle is clear.
            b.rampAlong(circle, z, in.rampAngle, ctx.feeds.ramp);
            b.follow(circle, z, FeedClass::Cut, ctx.feeds.cut);
        }
        std::vector<Vec2> swept = circle.discretize(tol);
        swept.push_back(swept.front());
        for (const Vec2& q : resample(swept, ds)) {
            cutDisk(q);
        }
        cutPaths.push_back(swept);
        report.cutAnything = true;
        return std::make_pair(c, rh);
    };

    // Material within reach of some allowed position, and where fronts may start.
    const Regions reachable = geom2d::offset(whole, r - 2.0 * cell, coarse);
    // What a start or a slice must take to be worth its link and lead-in: the user's smallest
    // piece (#335).
    const double minTake = in.minPieceArea;
    const Regions wellInside = geom2d::offset(whole, r - 6.0 * cell, coarse);
    const Regions frontArea = geom2d::offset(whole, -cell, coarse);
    // Starts whose trace took nothing, with the side they cut on: not tried again on that side
    // (under Both, the other side's start there may still take something) until a later cut
    // changes the material within two tool radii of them, when they are tried again (#381).
    FailedStarts failed(2.0 * r, r);
    bool closedEntered = false;
    // The fronts (below), kept from one round to the next while nothing is cut: a round whose
    // start took nothing leaves the material as it was, and the polygon operations that find them
    // were most of the time such a round took.
    struct Front {
        std::vector<Vec2> pts;
        bool climb;
    };
    std::vector<Front> fronts;
    Regions reach; // the material they are the fronts of
    bool frontsStale = true;
    for (int round = 0; round < 20000; ++round) {
        ctx.cancel.throwIfCancelled();
        if (!cutPaths.empty()) {
            frontsStale = true;
            failed.update(cutPaths, grid);
            for (auto& path : cutPaths) {
                path = simplify(path, 0.5 * coarse.chordTolerance);
            }
            // Simplified after each trace, the outline does not grow with every trace's sweep:
            // without it, the polygon operations on the whole of it each round were nearly all
            // the time spent (the grid, not these polygons, decides the engagement).
            const Regions swept = geom2d::sweep(cutPaths, r, coarse);
            remaining = simplified(geom2d::subtract(remaining, swept, coarse),
                                   0.5 * coarse.chordTolerance, coarse.chordTolerance);
            if (!walls.empty()) {
                walls = geom2d::subtract(walls, swept, coarse);
            }
            std::erase_if(remaining, [](const Region& piece) { return piece.area() < 1e-3; });
            cutPaths.clear();
        }
        // The material some allowed position reaches and worth an entry: less films under two
        // cells (the in-process stock's resolution at the allowance) and specks under the
        // smallest piece, 0.3 mm² unless the user sets it (at r²/20 the crescents a thin cut
        // leaves between passes on a face stood).
        // (A film away from the edge of what the tool reaches is no artefact of the allowance:
        // the web two cuts meeting leave between them stands the level's full height.)
        if (frontsStale) {
            frontsStale = false;
            reach = geom2d::intersect(remaining, reachable, coarse);
            reach =
                geom2d::unite(geom2d::offset(geom2d::offset(reach, -cell, coarse), cell, coarse),
                              geom2d::intersect(reach, wellInside, coarse), coarse);
            std::erase_if(reach, [&](const Region& piece) { return piece.area() < minTake; });
            if (reach.empty()) {
                break;
            }
            // Fronts: the loops of tool centres just clear of the material, inside the area, in
            // the cutting direction. Each is a place a trace can start: open pieces at their
            // start (where the front leaves a wall), closed loops at their point nearest the
            // tool.
            // (Only places to start: a rough outline does, and the exact one, with a bump at
            // every step of every trace, made this offset most of the time spent.)
            const geom2d::ClipOptions rough{std::max(tol, 0.05)};
            const Regions clearOf = geom2d::offset(simplified(reach, 0.02, coarse.chordTolerance),
                                                   r + 3.0 * cell, rough);
            // Under Both, the fronts of either side: each way round, an open one from either end
            // (DL-0127).
            fronts.clear();
            for (const bool side :
                 in.both ? std::vector<bool>{in.climb, !in.climb} : std::vector<bool>{in.climb}) {
                for (auto& pts :
                     geom2d::clipPaths(cuttingLoops(clearOf, side, coarse.chordTolerance),
                                       frontArea, true, coarse)) {
                    fronts.push_back(Front{std::move(pts), side});
                }
            }
        }
        const Vec2 here = b.position().head<2>();
        const bool atDepth = std::abs(b.position().z() - z) < 1e-9;
        struct Start {
            Vec2 p;
            Vec2 t;
            double cost;
            bool climb; ///< The side the trace from it cuts on.
        };
        // Candidates ranked by cost first (cheap), then checked in that order.
        std::vector<Start> candidates;
        for (const auto& [front, frontClimb] : fronts) {
            if (front.size() < 2 || pathLength(front) < 2.0 * ds) {
                continue;
            }
            const bool closed = (front.front() - front.back()).norm() < 1e-6;
            // A closed front can start anywhere; an open one at its start (where it leaves a
            // wall or the air), so the trace takes the whole of it and runs into any dead end
            // last.
            for (std::size_t i = 0; i + (closed ? 1 : 0) < front.size(); ++i) {
                const Vec2 q = front[i];
                if (failed.blocked(q, frontClimb, std::max(2.0 * ds, 0.25 * r))) {
                    continue;
                }
                // An open front from its first point the tool can be brought to (allowed, and
                // clear of the material on the grid: the front's outline is a rough one).
                if (!closed && (!allowed.at(q) || grid.anyWithin(q, r - 0.5 * cell))) {
                    continue;
                }
                const std::size_t j = std::min(i + 1, front.size() - 1);
                const Vec2 t = (front[j] - q).norm() > 1e-12 ? Vec2((front[j] - q).normalized())
                                                             : Vec2(1.0, 0.0);
                // The time to get there: at depth (as the crow flies) or by a lift.
                const double d = (q - here).norm();
                const double lift = liftTime(d);
                const double link = ctx.feeds.link > 0.0 ? d / ctx.feeds.link : d;
                candidates.push_back(Start{
                    q, t, atDepth && d <= maxStayDown ? std::min(link, lift) : lift, frontClimb});
                if (!closed) {
                    break;
                }
            }
        }
        std::sort(candidates.begin(), candidates.end(),
                  [](const Start& x, const Start& y) { return x.cost < y.cost; });
        std::optional<Start> best;
        std::optional<Start> sameSide;  // Under Both: the cheapest start on the last trace's side,
        std::optional<Start> otherSide; // and on the other.
        // Why candidates were passed over, for the developers' traces (OCAM_DEV_TRACES).
        [[maybe_unused]] int notAllowed = 0;
        [[maybe_unused]] int notClear = 0;
        [[maybe_unused]] int underOverhead = 0;
        for (const Start& c : candidates) {
            const Vec2& q = c.p;
            // Clear of the material on the grid (the tool is brought there by a link, a plunge
            // or a feed down: none of them may cut; touching the rim at a wall is not cutting).
            if (!allowed.at(q)) {
                ++notAllowed;
                continue;
            }
            if (grid.anyWithin(q, r - 0.5 * cell)) {
                ++notClear;
                continue;
            }
            // Not under material above the level unless the tool can get there at depth.
            // (A way at depth that exists, not just a distance one would fit in: without one
            // the tool would be fed down there through the material above.)
            // (Under a smallest path radius, a way of turns of it or wider, as goTo takes.)
            const auto linkable = [&] {
                if (minRadius > 0.0) {
                    if (!atDepth || !heading) {
                        return false;
                    }
                    // (The entry of the candidate's own side, as the approach takes it.)
                    const bool was = climb;
                    cutOnSide(c.climb);
                    const std::vector<Vec2> arc = entryArc(q, c.t, allowed);
                    const Vec2 into = arc.size() >= 2 ? Vec2(-clearedSide(c.t)) : c.t;
                    cutOnSide(was);
                    return !links.turningWay(here, *heading, arc.front(), into).empty();
                }
                return atDepth && (q - here).norm() <= maxStayDown &&
                       (links.clearLine(here, q) || !links.clearWay(here, q, maxStayDown).empty());
            };
            if (anyContains(in.overhead, q, tol) && !linkable()) {
                ++underOverhead;
                continue;
            }
            if (!in.both) {
                best = c;
                break;
            }
            // Under Both, the cheapest of each side (DL-0127).
            std::optional<Start>& side = c.climb == climb ? sameSide : otherSide;
            if (!side) {
                side = c;
            }
            if (sameSide && otherSide) {
                break;
            }
        }
        // The trace's side changes only to save a lift: taken whenever it was cheaper, the other
        // side's start beside the end of the last trace cut the closed pockets in more, shorter
        // traces (the triangular pocket 9% longer).
        // Whether the tool stays at depth to get to a start: what goTo does, to the entry of the
        // start's side (the ranking's times are estimates).
        const auto staysDown = [&](const Start& c) {
            const bool was = climb;
            cutOnSide(c.climb);
            const std::vector<Vec2> arc = entryArc(c.p, c.t, allowed);
            const bool down = goTo(arc.front(), arc.size() >= 2 ? Vec2(-clearedSide(c.t)) : c.t,
                                   firstChord(arc), true);
            cutOnSide(was);
            return down;
        };
        if (in.both) {
            best = sameSide && !(otherSide && !staysDown(*sameSide) && staysDown(*otherSide))
                       ? sameSide
                       : otherSide;
        }
#if OCAM_DEV_TRACES
        if (dbg && best) {
            std::fprintf(stderr, "DBG ce start (%.2f, %.2f) cost %.1f of %zu:", best->p.x(),
                         best->p.y(), best->cost, candidates.size());
            for (std::size_t k = 0; k < std::min<std::size_t>(candidates.size(), 6); ++k) {
                std::fprintf(stderr, " (%.1f, %.1f)%.1f", candidates[k].p.x(), candidates[k].p.y(),
                             candidates[k].cost);
            }
            std::fprintf(stderr, "\n");
        }
        if (!best && dbg) {
            std::fprintf(stderr,
                         "DBG ce no start: %zu fronts, %zu candidates (%d not allowed, %d not "
                         "clear, %d under material above), %.1f mm2 within reach\n",
                         fronts.size(), candidates.size(), notAllowed, notClear, underOverhead,
                         geom2d::totalArea(reach));
        }
#endif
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
                // On round from the helix's end, spiralling out (the trace's rule does it), on
                // the helix's side.
                cutOnSide(in.climb);
                const Vec2 at = b.position().head<2>();
                const Vec2 radial = (at - c).normalized();
                const Vec2 tangent =
                    climb ? Vec2(-radial.y(), radial.x()) : Vec2(radial.y(), -radial.x());
                Trace t = trace(at, std::atan2(tangent.y(), tangent.x()));
                emit(t);
                continue;
            }
            break;
        }
        // Tried first on the grids alone: a start whose trace takes next to nothing (under the
        // smallest piece that is entered) costs no move, and is not tried again, nor one
        // within a quarter of the tool's radius of it: at a wedge against a wall each entry took
        // less than the one before (447 cells, 291, 134, 79, 22, 10, 7, 4, 1), each with its link
        // and lead-in. What is left there is the pass along the wall's.
        const bool lastSide = climb;
        cutOnSide(best->climb);
        {
            const Trace probe = trace(best->p, std::atan2(best->t.y(), best->t.x()));
            ++gridVersion;
            grid.restore(probe.gridLog);
            work.restore(probe.workLog);
            if (!probe.cut || probe.removedCells * cell * cell < minTake) {
#if OCAM_DEV_TRACES
                if (dbg) {
                    std::fprintf(stderr, "DBG ce start (%.2f, %.2f) takes %.0f cells: left\n",
                                 best->p.x(), best->p.y(), probe.removedCells);
                }
#endif
                failed.add(best->p, best->climb, grid);
                cutOnSide(lastSide); // the tool did not go there: the last trace's side stands
                continue;
            }
        }
        // Linked or lifted to the start of the entry arc, along the arc to the front, and on.
        const std::vector<Vec2> arc = entryArc(best->p, best->t, allowed);
        goTo(arc.front(), arc.size() >= 2 ? Vec2(-clearedSide(best->t)) : best->t, firstChord(arc));
        if (arc.size() >= 2) {
            b.follow(geom2d::fitArcs(arc, false, 2.0 * tol), z, FeedClass::LeadIn, ctx.feeds.lead);
            for (const Vec2& q : resample(arc, ds)) {
                cutDisk(q);
            }
            cutPaths.push_back(arc);
        }
        // (Under a smallest path radius, straight on from where the tool arrived with no arc:
        // the straight turned onto the front by up to a step / R, and the trace's first step
        // may turn as much again.)
        const Vec2 from =
            minRadius > 0.0 && arc.size() < 2 && arrivedAlong ? *arrivedAlong : best->t;
        Trace t = trace(best->p, std::atan2(from.y(), from.x()));
#if OCAM_DEV_TRACES
        if (dbg) {
            std::fprintf(stderr, "DBG ce trace from (%.2f, %.2f): %zu pts, cut %d, %.0f cells\n",
                         best->p.x(), best->p.y(), t.pts.size(), int(t.cut), t.removedCells);
        }
#endif
        emit(t);
    }

    // The walls: a last pass along the edge of the area (at the allowance) wherever material
    // still stands within the tool's reach of it: the films and the wedges in corners the traces
    // leave (pieces too thin or small to be worth an entry), taken in one contour with a lead in
    // and out, round the outside corners and into the inside ones as far as the tool goes. Each
    // step is held to the limit like any other; where one is not (a thicker piece against the
    // wall), the pass stops there with a lead-out and goes on past it. Unless the user turns it
    // off (#334): what the traces left on the walls is then reported as left below. (On the
    // level's side: under Both, climbing.)
    cutOnSide(in.climb);
    if (report.cutAnything && in.wallPass) {
        const std::vector<std::vector<Vec2>>& loops = wallLoops;
        // The runs of each loop next to material, widened by a tool radius each way (the way in
        // and out along the wall).
        struct Run {
            std::vector<Vec2> pts;
        };
        std::vector<Run> runs;
        const int widen = static_cast<int>(std::ceil(r / ds));
        for (std::size_t l = 0; l < loops.size(); ++l) {
            const auto& loop = loops[l];
            const std::size_t n = loop.size() - 1; // the last point repeats the first
            std::vector<char> near(n, 0);
            bool any = false;
            for (std::size_t i = 0; i < n; ++i) {
                near[i] = grid.anyWithin(loop[i], r) ? 1 : 0;
                any = any || near[i];
            }
            if (!any) {
                continue;
            }
            std::vector<char> wide(n, 0);
            for (std::size_t i = 0; i < n; ++i) {
                if (near[i]) {
                    for (int k = -widen; k <= widen; ++k) {
                        wide[(i + n + static_cast<std::size_t>(k + static_cast<int>(n))) % n] = 1;
                    }
                }
            }
            // A gap between two stretches is run through along the wall when that takes no
            // longer than the longest way at depth (the tool keeps moving, at the allowance).
            {
                const std::size_t gapMax = static_cast<std::size_t>(maxStayDown / ds);
                std::size_t first = 0;
                while (first < n && !wide[first]) {
                    ++first;
                }
                for (std::size_t j = 0; j < n && first < n;) {
                    const std::size_t i = (first + j) % n;
                    if (wide[i]) {
                        ++j;
                        continue;
                    }
                    std::size_t len = 0;
                    while (len < n && !wide[(i + len) % n]) {
                        ++len;
                    }
                    if (len <= gapMax) {
                        for (std::size_t k = 0; k < len; ++k) {
                            wide[(i + k) % n] = 1;
                        }
                    }
                    j += len;
                }
            }
            // Never round a bend tighter than the smallest path radius: the runs end before it.
            for (std::size_t i = 0; i < n; ++i) {
                if (wallTight[l][i]) {
                    wide[i] = 0;
                }
            }
            if (std::all_of(wide.begin(), wide.end(), [](char c) { return c != 0; })) {
                runs.push_back({loop}); // all the way round
                continue;
            }
            // Open runs: start each after a point off the run.
            std::size_t off = 0;
            while (wide[off]) {
                ++off;
            }
            std::vector<Vec2> current;
            for (std::size_t j = 1; j <= n; ++j) {
                const std::size_t i = (off + j) % n;
                if (wide[i]) {
                    current.push_back(loop[i]);
                } else if (!current.empty()) {
                    runs.push_back({std::move(current)});
                    current.clear();
                }
            }
            if (!current.empty()) {
                runs.push_back({std::move(current)});
            }
        }
        std::erase_if(runs, [](const Run& run) { return run.pts.size() < 2; });
        // Cuts a stretch of the pass: on along it, then off.
        const auto emitWall = [&](const std::vector<Vec2>& seg) {
            if (seg.size() < 2) {
                heading.reset(); // came in and took no step: no cut's direction to leave by
                return;
            }
            b.follow(geom2d::fitArcs(seg, false, 2.0 * tol), z, FeedClass::Cut, ctx.feeds.cut);
            cutPaths.push_back(seg);
            const Vec2 d = seg.back() - seg[seg.size() - 2];
            heading = d.norm() > 1e-9 ? std::optional<Vec2>(d.normalized()) : std::nullopt;
            if (heading) {
                const std::vector<Vec2> out = leadOut(seg.back(), *heading, wallAllowed);
                if (out.size() >= 2) {
                    b.follow(geom2d::fitArcs(out, false, 2.0 * tol), z, FeedClass::LeadOut,
                             ctx.feeds.lead);
                    for (const Vec2& q : out) {
                        cutDisk(q);
                    }
                    cutPaths.push_back(out);
                    heading = clearedSide(*heading);
                }
            }
        };
        while (!runs.empty()) {
            ctx.cancel.throwIfCancelled();
            // The nearest run; a closed one from its point nearest the tool.
            const Vec2 here = b.position().head<2>();
            std::size_t best = 0;
            double bestDistance = std::numeric_limits<double>::infinity();
            for (std::size_t i = 0; i < runs.size(); ++i) {
                const double d = (runs[i].pts.front() - here).norm();
                if (d < bestDistance) {
                    bestDistance = d;
                    best = i;
                }
            }
            std::vector<Vec2> pts = std::move(runs[best].pts);
            runs.erase(runs.begin() + static_cast<std::ptrdiff_t>(best));
            if ((pts.front() - pts.back()).norm() < 1e-9) {
                pts.pop_back();
                std::size_t at = 0;
                for (std::size_t i = 1; i < pts.size(); ++i) {
                    if ((pts[i] - here).norm() < (pts[at] - here).norm()) {
                        at = i;
                    }
                }
                std::rotate(pts.begin(), pts.begin() + static_cast<std::ptrdiff_t>(at), pts.end());
                pts.push_back(pts.front());
            }
            // Along the run: entered where the tool is clear of the material, stopped where a
            // step is not within the limit.
            std::vector<Vec2> seg;
            std::size_t segEnd = 0; // the index in `pts` of the stretch's last point
            int slices = 0;
            for (std::size_t i = 0; i < pts.size(); ++i) {
                const Vec2& q = pts[i];
                if (seg.empty()) {
                    // The way on: to the first point the pass steps to (half a step away at
                    // least). Taken from the next point, a hundredth of a millimetre on at a
                    // vertex of the line, the entry arc could face any way (#381).
                    std::size_t next = i + 1;
                    while (next < pts.size() && (pts[next] - q).norm() < 0.5 * ds) {
                        ++next;
                    }
                    if (next >= pts.size() || grid.anyWithin(q, r - 0.5 * cell)) {
                        continue; // not a place to come in
                    }
                    const Vec2 t = (pts[next] - q).normalized();
                    const std::vector<Vec2> arc = entryArc(q, t, wallAllowed);
                    goTo(arc.front(), arc.size() >= 2 ? Vec2(-clearedSide(t)) : t, firstChord(arc));
                    if (arc.size() >= 2) {
                        b.follow(geom2d::fitArcs(arc, false, 2.0 * tol), z, FeedClass::LeadIn,
                                 ctx.feeds.lead);
                        for (const Vec2& a : resample(arc, ds)) {
                            cutDisk(a);
                        }
                        cutPaths.push_back(arc);
                    }
                    seg.push_back(q);
                    segEnd = i;
                    continue;
                }
                const Vec2 d = q - seg.back();
                // (A step of a hundredth of a millimetre at a vertex of the edge read as a jump
                // in the engagement along the path, and stopped the pass. At the run's end, a
                // thousandth of a millimetre was a move the post wrote as none: the program's
                // moves no longer matched the toolpath's.)
                if (d.norm() < 0.5 * ds) {
                    continue;
                }
                // (On the area's edge by construction: the allowed positions' grid, read in
                // cells, put half of these points outside it.)
                // At a bend of the wall the tool turns on the spot: the engagement there is also
                // read facing the way on (facing the way in alone, a wedge in a corner of the
                // pocket read 74° and cut 97°).
                const Vec2 on = i + 1 < pts.size() && (pts[i + 1] - q).norm() > 1e-9
                                    ? Vec2((pts[i + 1] - q).normalized())
                                    : Vec2(d.normalized());
                if (within(seg.back(), d.normalized(), q, false) && engagement(q, on) <= thetaMax &&
                    engagement(seg.back(), on) <= thetaMax) {
                    cutDisk(q);
                    seg.push_back(q);
                    segEnd = i;
                } else {
#if OCAM_DEV_TRACES
                    if (dbg) {
                        std::fprintf(
                            stderr,
                            "DBG ce wall stop at (%.2f, %.2f): angle %.1f there %.1f, off side "
                            "%d %d, %zu pts done\n",
                            q.x(), q.y(), radToDeg(engagement(seg.back(), d.normalized())),
                            radToDeg(engagement(q, d.normalized())),
                            offSide(seg.back(), d.normalized()), offSide(q, d.normalized()),
                            seg.size());
                    }
#endif
                    // More stands ahead than the pass may take: a slice of it is traced off from
                    // here (by the traces' rule: as far into it as the limit allows, round it and
                    // on), and the pass comes in again where it stopped, until it gets by.
                    Trace slice = trace(seg.back(), std::atan2(d.y(), d.x()));
#if OCAM_DEV_TRACES
                    if (dbg) {
                        std::fprintf(stderr, "DBG ce   slice: %zu pts, cut %d, %.0f cells\n",
                                     slice.pts.size(), int(slice.cut), slice.removedCells);
                    }
#endif
                    if (slice.cut && slice.removedCells * cell * cell >= minTake && slices < 200) {
                        ++slices;
                        if (seg.size() >= 2) {
                            b.follow(geom2d::fitArcs(seg, false, 2.0 * tol), z, FeedClass::Cut,
                                     ctx.feeds.cut);
                            cutPaths.push_back(seg);
                        }
                        emit(slice);
                        seg.clear();
                        i = segEnd - 1; // in again at the stretch's last point (`++i`)
                        continue;
                    }
                    ++gridVersion;
                    grid.restore(slice.gridLog);
                    work.restore(slice.workLog);
                    emitWall(seg);
                    seg.clear();
                    slices = 0;
                }
            }
            emitWall(seg);
        }
    }

    // What stands at the end (pieces too small or thin to enter, material the traces could not
    // take): reported as uncut, so the levels under it keep their links and rapids clear of it.
    if (!cutPaths.empty()) {
        const Regions swept = geom2d::sweep(cutPaths, r, coarse);
        remaining = geom2d::subtract(remaining, swept, coarse);
        if (!walls.empty()) {
            walls = geom2d::subtract(walls, swept, coarse);
        }
        cutPaths.clear();
    }
    report.uncut = walls.empty() ? remaining : geom2d::unite(remaining, walls, coarse);
    // What the traces could not take (reported). Without the pass along the walls, the films
    // and wedges the traces left on the walls as well, however thin.
    {
        Regions left =
            geom2d::intersect(remaining, geom2d::offset(whole, r - 2.0 * cell, clip), clip);
        left = geom2d::offset(geom2d::offset(left, -cell, clip), cell, clip);
        const auto add = [&](const Regions& pieces, double smallest) {
            for (const Region& piece : pieces) {
                // A closed area no entry fits in is left without a word (the tool was the user's
                // choice), as `noEntry` says.
                if (report.noEntry && piece.contains(*report.noEntry, tol)) {
                    continue;
                }
                if (piece.area() > smallest) {
                    report.leftover.push_back(geom2d::interiorPoint(piece, tol));
                    report.leftoverArea += piece.area();
                }
            }
        };
        add(left, 0.5 * r * r);
        add(walls, minTake);
        if (!report.leftover.empty()) {
            ++report.stalled;
        }
    }
    return report;
}

} // namespace ocam::strategies::detail
