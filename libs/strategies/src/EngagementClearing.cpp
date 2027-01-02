// SPDX-FileCopyrightText: OxCAM contributors
// SPDX-License-Identifier: GPL-3.0-or-later
//
// Constant-engagement clearing of one Z level (DL-0093, IP-0004): which cuts clear it and in what
// order. Traces follow the material from wherever one may start (MaterialTracer), then a pass
// along the walls takes what they leave there. See Clearing.hpp.

#include "Clearing.hpp"
#include "Internal.hpp"
#include "LevelCutter.hpp"
#include "LevelStock.hpp"
#include "MaterialTracer.hpp"
#include "TangentPath.hpp"

#include <ocam/foundation/Units.hpp>
#include <ocam/geom2d/Clip.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <limits>
#include <optional>
#include <utility>
#include <vector>

namespace ocam::strategies::detail {
namespace {

using geom2d::Polyline;
using geom2d::Region;
using geom2d::Regions;

constexpr double kTwoPi = 2.0 * kPi;
/// The tightest turn of a trace, as a share of the tool's radius: first the wide one, then for
/// what no trace could take so (narrow places, inside corners) the tight one.
constexpr double kWideTurn = 0.25;
constexpr double kTightTurn = 0.125;

double pathLength(const std::vector<Vec2>& pts) {
    double length = 0.0;
    for (std::size_t i = 1; i < pts.size(); ++i) {
        length += (pts[i] - pts[i - 1]).norm();
    }
    return length;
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

/// Pieces under 1e-3 mm² are nothing to cut, and they must go before an offset. Rounding can
/// reverse the outline of a hairline (1e-6 mm²), and when that is the topmost piece the offset of
/// them all comes out inside out. (A wedge of 4 mm² in a pocket's corner was lost from the record
/// that way, and the next level up cut into it at 56° where the limit was 37°.)
void dropSpecks(Regions& regions) {
    std::erase_if(regions, [](const Region& piece) { return piece.area() < 1e-3; });
}

// ----------------------------------------------------------------------------------- Remains

/// What still stands of a level's material, as outlines: where traces may start, and at the end
/// what is left. (The stock decides the engagement. These are kept to a coarser tolerance and
/// simplified after each cut: without that the polygon operations on them were nearly all the
/// time spent.)
class Remains {
public:
    Remains(const LevelClearing& in, const LevelScale& scale);

    /// What the traces are for: all the tool reaches less a rim of two cells along the walls
    /// (the part and its allowance lie beyond it: the grid's resolution).
    const Regions& open() const { return open_; }
    /// The pieces of it worth an entry.
    Regions worthEntering() const;
    /// Takes out what the tool swept along `ways`; `last`: what then stands is not simplified.
    void cut(std::vector<std::vector<Vec2>> ways, bool last = false);
    /// What is left standing, for the levels under this one.
    Regions left() const;
    /// What is left of other levels' stock.
    const Regions& others() const { return others_; }

private:
    const LevelClearing& in_;
    const LevelScale& scale_;
    geom2d::ClipOptions coarse_;
    Regions open_;
    /// With the pass along the walls: all the tool reaches from the line that pass runs on, so
    /// less only the film it leaves on them. (Left out to two cells, as `open_` is, what stands in
    /// the mouth of a narrow gap had a slot all round it that is not there.)
    Regions standing_;
    /// Without that pass (#334): the rim, as the traces leave it.
    Regions rim_;
    Regions others_;
    Regions reachable_;
    Regions wellInside_; ///< The same, but for the last cells before the walls.
};

Remains::Remains(const LevelClearing& in, const LevelScale& scale)
    : in_(in), scale_(scale), coarse_{scale.coarse}, others_(in.others) {
    const geom2d::ClipOptions clip{scale.tol};
    const double r = scale.radius;
    const Regions whole{in.area};
    const Regions inner = geom2d::offset(whole, r - 2.0 * scale.cell, clip);
    // (Taken as the material less the forbidden area shrunk by the same, as DL-0018 does, the
    // acute corners of a pocket were closed: the stock in them counted as part, the tool met it
    // in the corner at 89° where the grid read 58°.)
    open_ = geom2d::intersect(in.material, inner, clip);
    dropSpecks(open_);
    if (in.wallPass) {
        standing_ =
            geom2d::intersect(in.material, geom2d::offset(whole, r - scale.inset, clip), clip);
    }
    if (open_.empty()) {
        return;
    }
    if (!in.wallPass) {
        rim_ = geom2d::subtract(
            geom2d::intersect(in.material, geom2d::offset(whole, r, clip), clip), inner, clip);
    }
    reachable_ = geom2d::offset(whole, r - 2.0 * scale.cell, coarse_);
    wellInside_ = geom2d::offset(whole, r - 6.0 * scale.cell, coarse_);
}

/// Less films under two cells (the in-process stock's resolution at the allowance) and specks
/// under the user's smallest piece (#335). A film away from the edge of what the tool reaches is
/// no artefact of the allowance: the web two cuts meeting leave between them stands the level's
/// full height.
Regions Remains::worthEntering() const {
    const double cell = scale_.cell;
    Regions reach = geom2d::intersect(open_, reachable_, coarse_);
    dropSpecks(reach);
    Regions out =
        geom2d::unite(geom2d::offset(geom2d::offset(reach, -cell, coarse_), cell, coarse_),
                      geom2d::intersect(reach, wellInside_, coarse_), coarse_);
    std::erase_if(out, [&](const Region& piece) { return piece.area() < in_.minPieceArea; });
    return out;
}

void Remains::cut(std::vector<std::vector<Vec2>> ways, bool last) {
    if (ways.empty()) {
        return;
    }
    const double eps = 0.5 * scale_.coarse;
    if (!last) {
        for (auto& way : ways) {
            way = simplify(way, eps);
        }
    }
    const Regions swept = geom2d::sweep(ways, scale_.radius, coarse_);
    const auto cutFrom = [&](Regions& regions) {
        regions = geom2d::subtract(regions, swept, coarse_);
        if (!last) {
            regions = simplified(regions, eps, scale_.coarse);
        }
    };
    cutFrom(open_);
    if (!last) {
        dropSpecks(open_);
    }
    if (in_.wallPass) {
        cutFrom(standing_);
    } else if (!rim_.empty()) {
        rim_ = geom2d::subtract(rim_, swept, coarse_);
    }
    if (!others_.empty()) {
        others_ = geom2d::subtract(others_, swept, coarse_);
    }
}

Regions Remains::left() const {
    if (!in_.wallPass) {
        return rim_.empty() ? open_ : geom2d::unite(open_, rim_, coarse_);
    }
    const double hair = std::max(scale_.coarse, 0.15 * scale_.cell);
    Regions out = standing_;
    dropSpecks(out);
    out = geom2d::offset(geom2d::offset(out, -hair, coarse_), hair, coarse_);
    dropSpecks(out);
    // It reaches to the wall. (With the last of it, out of the tool's reach, taken for cut, the
    // ledges of several fine steps left in a gap were on record as ribbons with slots between
    // them, and the load of the cuts under them was read through a slot.)
    if (!out.empty()) {
        out = geom2d::intersect(geom2d::offset(out, scale_.inset + 2.0 * hair, coarse_),
                                in_.material, coarse_);
    }
    return out;
}

// ------------------------------------------------------------------------------ LevelClearer

class LevelClearer {
public:
    LevelClearer(toolpath::PathBuilder& b, const LevelClearing& in, const Context& ctx,
                 const LevelScale& scale, Remains& remains)
        : in_(in), ctx_(ctx), scale_(scale), remains_(remains), stock_(in, scale),
          walls_(in, scale), cutter_(b, in, ctx, scale, stock_, walls_),
          frontArea_(geom2d::offset({in.area}, -scale.cell, geom2d::ClipOptions{scale.coarse})),
          side_(in.climb) {}

    ClearingReport clear();

private:
    /// Tool centres just clear of the material, in the direction of a cut along it on one side:
    /// a trace may start anywhere on a closed one, and where an open one starts.
    struct Front {
        std::vector<Vec2> pts;
        bool climb = true;
    };
    struct Start {
        Vec2 p;
        Vec2 t; ///< Along the front.
        bool climb = true;
        std::size_t front = 0;
        double time = 0.0; ///< To get there [s].
    };
    /// A stretch of a wall's line next to material.
    struct Run {
        std::vector<Pose> way;
        int slices = 0; ///< Traced off at it so far.
    };

    void cutMaterial();
    std::vector<Front> frontsOf(const Regions& material) const;
    std::vector<Start> startsOn(const std::vector<Front>& fronts, const FailedStarts& failed) const;
    bool mayStart(const Start& start) const;
    std::optional<Start> nextStart(const std::vector<Front>& fronts, const FailedStarts& failed);

    void cutWalls();
    void addRuns(const WallLoop& line, bool closed, int slices);
    Run takeNearestRun();
    void cutRun(const Run& run);
    bool enterWallAt(const Pose& q);
    bool wallStepMay(const Pose& from, const Pose& to) const;
    std::optional<Trace> sliceFrom(const Pose& at);

    MaterialTracer tracerFor(bool climb, double turnShare, double line) {
        return {stock_,
                walls_,
                scale_,
                {climb, std::max(turnShare * scale_.radius, scale_.minRadius), line},
                ctx_.cancel};
    }
    /// Whether a trace takes enough to be worth its link and lead-in: the user's smallest piece
    /// (#335). (On the cells: a film no thicker than half of one is the wall pass's.)
    bool worthIt(const Trace& trace) const {
        return trace.cut && stock_.area(trace.log) >= in_.minPieceArea;
    }

    const LevelClearing& in_;
    const Context& ctx_;
    const LevelScale& scale_;
    Remains& remains_;
    LevelStock stock_;
    WallLine walls_;
    LevelCutter cutter_;
    Regions frontArea_;
    bool side_;          ///< The last trace's: climbing.
    bool worth_ = false; ///< Whether anything worth an entry stood at the level.
    std::vector<Run> runs_;
};

ClearingReport LevelClearer::clear() {
    cutMaterial();
    // (Also where no trace took a smallest piece from what was worth one: a film in bits all
    // round a wall, as rest roughing meets it.)
    if (in_.wallPass && (cutter_.cutAnything() || worth_)) {
        cutWalls();
    }
    remains_.cut(cutter_.takeWays(), true);
    return {cutter_.cutAnything(), cutter_.noEntry(), remains_.left(), remains_.others()};
}

/// Traces from the fronts of the material, the next always from the start quickest to get to,
/// until nothing worth an entry is left that one can take. Each is tried on the stock first: a
/// start whose trace takes next to nothing costs no move. (At a wedge against a wall each entry
/// took less than the one before, with its link and lead-in: what is left there is the pass along
/// the wall's.)
void LevelClearer::cutMaterial() {
    const double r = scale_.radius;
    // Starts whose trace took nothing, with the side they cut on: not tried again on that side
    // until a later cut changes the material within two tool radii of them (#381).
    FailedStarts failed(2.0 * r, r);
    double turn = kWideTurn;
    bool triedClosed = false;
    bool beside = !in_.air.empty(); // whether the tool could be brought beside the material
    // (Kept from one round to the next while nothing is cut: the polygon operations that find
    // them were most of the time such a round took.)
    std::vector<Front> fronts;
    bool stale = true;
    for (int round = 0; round < 20000; ++round) {
        ctx_.cancel.throwIfCancelled();
        if (std::vector<std::vector<Vec2>> ways = cutter_.takeWays(); !ways.empty()) {
            failed.update(ways, stock_.cells());
            remains_.cut(std::move(ways));
            stale = true;
        }
        if (stale) {
            const Regions material = remains_.worthEntering();
            if (material.empty()) {
                break;
            }
            worth_ = true;
            fronts = frontsOf(material);
            stale = false;
        }
        const std::optional<Start> start = nextStart(fronts, failed);
        if (!start) {
            if (!triedClosed && !cutter_.cutAnything()) {
                // A closed area: no tool centre is clear of the material, or nothing could be taken
                // from where one is. That is a hole drilled there, too narrow for the tool to turn
                // in within the limit, or slivers round an area clear in its middle: the entry is
                // made only where there is stock round it.
                triedClosed = true;
                const std::optional<Pose> from =
                    cutter_.enterClosed(beside ? &remains_.open() : nullptr);
                if (!from) {
                    break; // no room for it, no stock there, or a plunge: the area is left
                }
                // On round from the helix's end, spiralling out (the trace's rule does it).
                side_ = in_.climb;
                cutter_.cutTrace(tracerFor(side_, turn, scale_.gap).trace(*from));
                continue;
            }
            if (turn > kTightTurn && kTightTurn * r >= scale_.minRadius) {
                turn = kTightTurn;
                failed = FailedStarts(2.0 * r, r);
                continue;
            }
            break;
        }
        beside = true;
        MaterialTracer tracer = tracerFor(start->climb, turn, scale_.gap);
        const Vec2 t = tracer.facing(start->p, start->t);
        Trace probe = tracer.trace({start->p, std::atan2(t.y(), t.x())});
        const bool worth = worthIt(probe);
        stock_.undo(probe.log);
        if (!worth) {
            failed.add(start->p, start->climb, stock_.cells());
            if (in_.both) {
                // Nor from the other side: what one side cannot usefully enter, the tip of a
                // corner, is the pass along the walls' (each was a way back for a cut of a
                // millimetre).
                const std::vector<Vec2>& front = fronts[start->front].pts;
                double since = std::numeric_limits<double>::infinity();
                for (std::size_t i = 0; i < front.size(); ++i) {
                    since += i > 0 ? (front[i] - front[i - 1]).norm() : 0.0;
                    if (since >= 0.25 * r || i + 1 == front.size()) {
                        failed.add(front[i], !start->climb, stock_.cells());
                        since = 0.0;
                    }
                }
            }
            continue;
        }
        const Vec2 from = cutter_.enter(cutter_.entryToTrace(start->p, t, start->climb));
        cutter_.cutTrace(tracer.trace({start->p, std::atan2(from.y(), from.x())}));
        side_ = start->climb;
    }
}

/// The loops of tool centres just clear of the material, inside the area; under Both (DL-0127)
/// each way round. Only places to start: a rough outline does, and the exact one, with a bump at
/// every step of every trace, made this offset most of the time spent.
std::vector<LevelClearer::Front> LevelClearer::frontsOf(const Regions& material) const {
    const double cell = scale_.cell;
    const geom2d::ClipOptions coarse{scale_.coarse};
    const geom2d::ClipOptions rough{std::max(scale_.tol, std::min(0.05, 0.5 * cell))};
    // (Near enough to the material that the area holds it: beside a small tool's work it reaches a
    // tenth of a millimetre past the tool's radius.)
    const Regions clearOf =
        geom2d::offset(simplified(material, std::min(0.02, 0.25 * cell), scale_.coarse),
                       scale_.radius + std::min(3.0 * cell, 0.08 * scale_.radius), rough);
    std::vector<Front> fronts;
    for (const bool side :
         in_.both ? std::vector<bool>{in_.climb, !in_.climb} : std::vector<bool>{in_.climb}) {
        for (const auto& loop : cuttingLoops(clearOf, side, scale_.coarse)) {
            auto pieces = geom2d::clipPaths({loop}, frontArea_, true, coarse);
            // A loop's first point is anywhere on it: a piece cut in two there is one. (Its
            // second half, started as a front of its own in the middle of a strip, had the strip
            // cut across in slices from the wrong end.)
            const auto seam = [&](const Vec2& p) {
                return (p - loop.front()).norm() < 1e-4;
            };
            const auto before = std::ranges::find_if(pieces, [&](const auto& piece) {
                return seam(piece.back()) && !seam(piece.front());
            });
            const auto after = std::ranges::find_if(pieces, [&](const auto& piece) {
                return seam(piece.front()) && !seam(piece.back());
            });
            if (before != pieces.end() && after != pieces.end()) {
                before->insert(before->end(), after->begin() + 1, after->end());
                pieces.erase(after);
            }
            for (auto& pts : pieces) {
                fronts.push_back({std::move(pts), side});
            }
        }
    }
    return fronts;
}

/// Where traces may start: anywhere on a closed front; on an open one at its first point the tool
/// can be brought to (where it leaves a wall or the air), so the trace takes the whole of it and
/// runs into any dead end last.
std::vector<LevelClearer::Start> LevelClearer::startsOn(const std::vector<Front>& fronts,
                                                        const FailedStarts& failed) const {
    const Vec2 here = cutter_.position();
    const bool atDepth = cutter_.atDepth();
    // The time to get to one: by a lift (up, across and down at rapid, the last of the way down
    // at the plunge feed), or at depth as the crow flies. The rapid rate is the setup's
    // machine's, or where that is not known the one the time estimate assumes
    // (toolpath::MachineLimits): it only ranks the starts, no feed comes from it.
    const double rapid =
        ctx_.rapidRate > 0.0 ? ctx_.rapidRate : toolpath::MachineLimits{}.rapidRate;
    const double up = std::max(in_.retract - in_.z, 0.0);
    const auto timeTo = [&](const Vec2& p) {
        const double far = (p - here).norm();
        const double lift =
            (2.0 * up + far) / rapid +
            (ctx_.feeds.plunge > 0.0 ? ctx_.heights.feedClearance / ctx_.feeds.plunge : 0.0);
        const double link = ctx_.feeds.link > 0.0 ? far / ctx_.feeds.link : far;
        return atDepth && far <= in_.maxStayDown ? std::min(link, lift) : lift;
    };
    std::vector<Start> starts;
    for (std::size_t f = 0; f < fronts.size(); ++f) {
        const auto& [pts, climb] = fronts[f];
        if (pts.size() < 2 || pathLength(pts) < 2.0 * scale_.step) {
            continue;
        }
        const bool closed = (pts.front() - pts.back()).norm() < 1e-6;
        for (std::size_t i = 0; i + (closed ? 1 : 0) < pts.size(); ++i) {
            const Vec2 p = pts[i];
            if (failed.blocked(p, climb, std::max(2.0 * scale_.step, 0.25 * scale_.radius)) ||
                (!closed && (!cutter_.allows(p) || stock_.meets(p)))) {
                continue;
            }
            const Vec2 d = pts[std::min(i + 1, pts.size() - 1)] - p;
            const Vec2 t = d.norm() > 1e-12 ? Vec2(d.normalized()) : Vec2(1.0, 0.0);
            starts.push_back({p, t, climb, f, timeTo(p)});
            if (!closed) {
                break;
            }
        }
    }
    return starts;
}

/// Whether the tool can be brought to a start: clear of the material there (the front is a rough
/// outline, and no link, plunge or feed down may cut), and not under material above the level
/// unless it gets there at depth, or it would be fed down through that.
bool LevelClearer::mayStart(const Start& start) const {
    return cutter_.allows(start.p) && !stock_.meets(start.p) &&
           (!anyContains(in_.overhead, start.p, scale_.tol) ||
            cutter_.linksTo(start.p, start.t, start.climb));
}

/// The quickest start to get to. Under Both (DL-0127) the side changes only to save a lift: taken
/// whenever it was quicker, the other side's start beside the end of the last trace cut the closed
/// pockets in more, shorter traces (the triangular pocket 9% longer).
std::optional<LevelClearer::Start> LevelClearer::nextStart(const std::vector<Front>& fronts,
                                                           const FailedStarts& failed) {
    std::vector<Start> starts = startsOn(fronts, failed);
    std::sort(starts.begin(), starts.end(),
              [](const Start& a, const Start& b) { return a.time < b.time; });
    std::optional<Start> same; // on the last trace's side
    std::optional<Start> other;
    for (const Start& start : starts) {
        if (!mayStart(start)) {
            continue;
        }
        if (!in_.both) {
            return start;
        }
        std::optional<Start>& side = start.climb == side_ ? same : other;
        if (!side) {
            side = start;
        }
        if (same && other) {
            break;
        }
    }
    const auto staysDown = [&](const Start& start) {
        return cutter_.staysDownTo(cutter_.entryToTrace(start.p, start.t, start.climb));
    };
    return same && !(other && !staysDown(*same) && staysDown(*other)) ? same : other;
}

// ------------------------------------------------------------------------ Along the walls

/// A last pass along the edge of the area (at the allowance) wherever material still stands
/// within the tool's reach of it: the films and the wedges in corners the traces leave (pieces
/// too thin or small to be worth an entry), taken in one contour with a lead in and out, round the
/// outside corners and into the inside ones as far as the tool goes. Each step is held to the
/// limit like any other. On the level's side: under Both, climbing. Unless the user turns it off
/// (#334): what the traces left on the walls is then reported as left.
void LevelClearer::cutWalls() {
    for (const WallLoop& loop : walls_.loops()) {
        addRuns(loop, true, 0);
    }
    while (!runs_.empty()) {
        ctx_.cancel.throwIfCancelled();
        cutRun(takeNearestRun());
    }
}

/// The stretches of `line` next to material, a tool radius longer either way (the way in and out
/// along the wall), as runs; those no further apart than the longest way at depth are one (the
/// tool keeps moving, at the allowance). Never round a bend tighter than the smallest path radius:
/// they end before it.
void LevelClearer::addRuns(const WallLoop& line, bool closed, int slices) {
    const std::vector<Pose>& way = line.way;
    const std::size_t n = way.size() - (closed ? 1 : 0);
    const auto byMaterial = [&](const Pose& q) {
        // (The film the traces left between their line and this one is thinner than the field's
        // nodes are apart: read at the tool's side.)
        const Vec2 d = unit(q.h);
        const Vec2 side = in_.climb ? Vec2(d.y(), -d.x()) : Vec2(-d.y(), d.x());
        const Vec2 beside = q.p + (scale_.radius - 0.5 * scale_.gap) * side;
        return (scale_.gap > 0.0 && stock_.ownDeeperThan(beside, 0.2 * scale_.gap)) ||
               stock_.ownWithin(q.p);
    };
    std::vector<char> in(n, 0);
    const int widen = static_cast<int>(std::ceil(scale_.radius / scale_.step));
    for (std::size_t i = 0; i < n; ++i) {
        if (!byMaterial(way[i])) {
            continue;
        }
        const auto count = static_cast<std::ptrdiff_t>(n);
        for (int k = -widen; k <= widen; ++k) {
            const auto at = static_cast<std::ptrdiff_t>(i) + k;
            if (closed) {
                in[static_cast<std::size_t>((at % count + count) % count)] = 1;
            } else if (at >= 0 && at < count) {
                in[static_cast<std::size_t>(at)] = 1;
            }
        }
    }
    const auto first = static_cast<std::size_t>(std::ranges::find(in, 1) - in.begin());
    if (first == n) {
        return;
    }
    // From the first of them on: each gap with one on either side of it, and round to it again
    // where the line is closed.
    const auto most = static_cast<std::size_t>(in_.maxStayDown / scale_.step);
    const std::size_t count = closed ? n : n - first;
    for (std::size_t j = 0; j < count;) {
        std::size_t gap = 0;
        while (j + gap < count && !in[(first + j + gap) % n]) {
            ++gap;
        }
        if (gap <= most && (closed || j + gap < count)) {
            for (std::size_t k = 0; k < gap; ++k) {
                in[(first + j + k) % n] = 1;
            }
        }
        j += std::max<std::size_t>(gap, 1);
    }
    for (std::size_t i = 0; i < std::min(n, line.tight.size()); ++i) {
        if (line.tight[i]) {
            in[i] = 0;
        }
    }
    const auto off = static_cast<std::size_t>(std::ranges::find(in, 0) - in.begin());
    if (closed && off == n) {
        runs_.push_back({way, slices}); // all the way round
        return;
    }
    // A closed line from a pose that is off them all.
    const std::size_t from = closed ? off : 0;
    std::vector<Pose> run;
    for (std::size_t j = 0; j <= n; ++j) {
        if (j < n && in[(from + j) % n]) {
            run.push_back(way[(from + j) % n]);
        } else if (run.size() >= 2) {
            runs_.push_back({std::exchange(run, {}), slices});
        } else {
            run.clear();
        }
    }
}

/// The run that starts nearest the tool, a closed one from its pose nearest it.
LevelClearer::Run LevelClearer::takeNearestRun() {
    const Vec2 here = cutter_.position();
    const auto nearer = [&](const Pose& a, const Pose& b) {
        return (a.p - here).norm() < (b.p - here).norm();
    };
    const auto nearest = std::ranges::min_element(
        runs_, [&](const Run& a, const Run& b) { return nearer(a.way.front(), b.way.front()); });
    Run run = std::move(*nearest);
    runs_.erase(nearest);
    std::vector<Pose>& way = run.way;
    if (way.size() > 2 && (way.front().p - way.back().p).norm() < 1e-9) {
        way.pop_back();
        std::rotate(way.begin(), std::ranges::min_element(way, nearer), way.end());
        way.push_back(way.front());
    }
    for (std::size_t i = 1; i < way.size(); ++i) {
        way[i].h = way[i - 1].h + std::remainder(way[i].h - way[i - 1].h, kTwoPi);
    }
    return run;
}

/// Along a run: in where the tool is clear of the material, and on until a step is not within the
/// limit. More stands ahead there than the pass may take: a slice of it is traced off (by the
/// traces' rule: as far into it as the limit allows, round it and on), and the pass comes in again
/// where it stopped, until it gets by.
void LevelClearer::cutRun(const Run& run) {
    const std::vector<Pose>& way = run.way;
    std::optional<Trace> stretch;
    std::size_t done = 0; // its last pose, on the run
    for (std::size_t i = 0; i < way.size(); ++i) {
        const Pose& q = way[i];
        if (!stretch) {
            if (i + 1 < way.size() && enterWallAt(q)) {
                stretch.emplace();
                stretch->climb = in_.climb;
                stretch->way.push_back(q);
                done = i;
            }
            continue;
        }
        const Pose at = stretch->way.back();
        const double length = (q.p - at.p).norm();
        const bool corner = length < 1e-9;
        // (A move shorter than the post's last decimal is written as none.)
        if (!corner && length < 0.02 && i + 1 < way.size()) {
            continue;
        }
        if (wallStepMay(at, q)) {
            if (corner) {
                stretch->corners.push_back(stretch->way.size());
            } else {
                stock_.cutOn(at, q.h - at.h, length, q.p);
            }
            stretch->way.push_back(q);
            done = i;
            continue;
        }
        const std::optional<Trace> slice =
            run.slices < 200 ? sliceFrom(at) : std::optional<Trace>{};
        cutter_.cutWall(*stretch, !slice);
        stretch.reset();
        if (slice) {
            cutter_.cutTrace(*slice);
            // In again at the stretch's last pose, and on where anything still stands (the slice
            // may have run on along the wall).
            WallLoop rest;
            rest.way.assign(way.begin() + static_cast<std::ptrdiff_t>(done), way.end());
            addRuns(rest, false, run.slices + 1);
            return;
        }
    }
    if (stretch) {
        cutter_.cutWall(*stretch, true);
    }
}

/// Takes the tool to the wall's line at `q`, if it can come in there.
bool LevelClearer::enterWallAt(const Pose& q) {
    const LevelCutter::Entry entry = cutter_.entryToWall(q.p, unit(q.h), in_.climb);
    if (entry.arc.size() < 2 && stock_.meets(q.p)) {
        return false;
    }
    cutter_.enter(entry);
    return true;
}

/// Whether the pass may go from `from` to `to`: within the limit along the step, and where the
/// wall bends, facing both ways.
bool LevelClearer::wallStepMay(const Pose& from, const Pose& to) const {
    const double length = (to.p - from.p).norm();
    if (length < 1e-9) {
        return stock_.contact(to, in_.climb) <= scale_.load;
    }
    return std::ranges::all_of(std::array{1.0, 0.75, 0.5, 0.25}, [&](double u) {
        return stock_.contact(onArc(from, u * (to.h - from.h), u * length), in_.climb) <=
               scale_.load;
    });
}

/// A trace off the wall's line from `at`, if one takes anything to speak of.
std::optional<Trace> LevelClearer::sliceFrom(const Pose& at) {
    for (const double turn : {kWideTurn, kTightTurn}) {
        Trace slice = tracerFor(in_.climb, turn, 0.0).trace(at);
        if (worthIt(slice)) {
            return slice;
        }
        stock_.undo(slice.log);
    }
    return std::nullopt;
}

} // namespace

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

Regions worthEntering(const LevelClearing& in, const Context& ctx) {
    const LevelScale scale(in, ctx.chordTolerance);
    return Remains(in, scale).worthEntering();
}

ClearingReport clearLevelEngagement(toolpath::PathBuilder& b, const LevelClearing& in,
                                    const Context& ctx) {
    const LevelScale scale(in, ctx.chordTolerance);
    Remains remains(in, scale);
    if (remains.open().empty()) {
        ClearingReport report;
        report.others = in.others;
        if (in.wallPass) {
            report.uncut = remains.left();
        }
        return report;
    }
    return LevelClearer(b, in, ctx, scale, remains).clear();
}

} // namespace ocam::strategies::detail
