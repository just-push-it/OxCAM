// SPDX-FileCopyrightText: OxCAM contributors
// SPDX-License-Identifier: GPL-3.0-or-later
//
// Turning strategies in the lathe plane (u = axial Z, v = radius). See docs/design-log/0020.
//
// Nose-radius compensation in the computer: a round nose of radius r_n must stay outside the
// part grown by the stock allowance, so its centre stays outside C = part offset by
// (allowance + r_n). OD inserts are programmed at the imaginary tip, which is the nose centre
// minus (r_n, r_n); straight axial and radial cuts then land exactly on their targets and
// tapers and radii are compensated by the offset.

#include "ocam/strategies/Turning.hpp"

#include "Internal.hpp"
#include "ocam/strategies/Strategies.hpp"

#include <ocam/geom2d/Clip.hpp>
#include <ocam/toolpath/Compensation.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <functional>
#include <limits>
#include <numeric>
#include <span>
#include <utility>

namespace ocam::strategies {
namespace {

using geom2d::Regions;
using tooling::TurningSide;
using toolpath::FeedClass;

constexpr double kInf = std::numeric_limits<double>::infinity();

/// Closed loops of straight edges, and which of them are where along each axis, so that a line
/// across them looks only at the ones it can meet: the outline of a part with a hole across the
/// axis has thousands, and turning scans it beside the ends of each.
class LoopSet {
public:
    struct Edge {
        Vec2 p, q;
    };

    explicit LoopSet(std::vector<std::vector<Vec2>> loops)
        : loops_(std::move(loops)), strips_{stripsAlong(0), stripsAlong(1)} {}

    const std::vector<std::vector<Vec2>>& loops() const { return loops_; }

    /// The edges with one end at or below `value` along `axis` and the other above it, among a few
    /// others.
    std::span<const Edge> about(int axis, double value) const {
        const Strips& s = strips_[static_cast<std::size_t>(axis)];
        if (!(value >= s.low && value < s.high)) {
            return {};
        }
        const std::size_t k = s.at(value);
        return std::span(s.edges).subspan(s.first[k], s.first[k + 1] - s.first[k]);
    }

private:
    /// The edges that are not square to an axis, sorted into strips of one width along it: each
    /// into every strip it passes through.
    struct Strips {
        double low = 0.0, high = 0.0;
        double perMm = 0.0;
        std::size_t count = 1;
        std::vector<std::size_t> first; ///< Where each strip's edges start, and their end.
        std::vector<Edge> edges;

        /// Never lower for a larger `value`, so an edge passes through the strip of any in it.
        std::size_t at(double value) const {
            return std::min(static_cast<std::size_t>((value - low) * perMm), count - 1);
        }
    };

    Strips stripsAlong(int axis) const {
        std::vector<Edge> edges;
        Strips s;
        s.low = kInf;
        s.high = -kInf;
        for (const auto& pts : loops_) {
            for (std::size_t i = 0; i < pts.size(); ++i) {
                const Edge e{pts[i], pts[(i + 1) % pts.size()]};
                if (e.p[axis] != e.q[axis]) {
                    edges.push_back(e);
                    s.low = std::min({s.low, e.p[axis], e.q[axis]});
                    s.high = std::max({s.high, e.p[axis], e.q[axis]});
                }
            }
        }
        const auto stripsOf = [&](const Edge& e) {
            return std::pair(s.at(std::min(e.p[axis], e.q[axis])),
                             s.at(std::max(e.p[axis], e.q[axis])));
        };
        // As many strips as edges, or fewer where long edges would fill them.
        for (s.count = std::max<std::size_t>(edges.size(), 1); s.count > 1; s.count /= 2) {
            s.perMm = static_cast<double>(s.count) / (s.high - s.low);
            std::size_t held = 0;
            for (const Edge& e : edges) {
                const auto [from, to] = stripsOf(e);
                held += to - from + 1;
            }
            if (held <= 4 * edges.size()) {
                break;
            }
        }
        if (s.count == 1) {
            s.perMm = 0.0;
        }
        s.first.assign(s.count + 1, 0);
        for (const Edge& e : edges) {
            const auto [from, to] = stripsOf(e);
            for (std::size_t k = from; k <= to; ++k) {
                ++s.first[k + 1];
            }
        }
        std::partial_sum(s.first.begin(), s.first.end(), s.first.begin());
        s.edges.resize(s.first.back());
        std::vector<std::size_t> next(s.first.begin(), s.first.end() - 1);
        for (const Edge& e : edges) {
            const auto [from, to] = stripsOf(e);
            for (std::size_t k = from; k <= to; ++k) {
                s.edges[next[k]++] = e;
            }
        }
        return s;
    }

    std::vector<std::vector<Vec2>> loops_;
    std::array<Strips, 2> strips_;
};

LoopSet loopsOf(const Regions& regions, double tol = 1e-4) {
    std::vector<std::vector<Vec2>> loops;
    for (const auto& r : regions) {
        loops.push_back(r.outer.discretize(tol));
        for (const auto& h : r.holes) {
            loops.push_back(h.discretize(tol));
        }
    }
    return LoopSet(std::move(loops));
}

/// Even-odd intervals of the other coordinate where the line {coordinate axis = value} is inside.
std::vector<std::pair<double, double>> scanLine(const LoopSet& loops, int axis, double value) {
    const int other = 1 - axis;
    std::vector<double> xs;
    for (const auto& [p, q] : loops.about(axis, value)) {
        if ((p[axis] <= value) != (q[axis] <= value)) {
            xs.push_back(p[other] +
                         (value - p[axis]) * (q[other] - p[other]) / (q[axis] - p[axis]));
        }
    }
    std::sort(xs.begin(), xs.end());
    std::vector<std::pair<double, double>> out;
    for (std::size_t i = 0; i + 1 < xs.size(); i += 2) {
        if (xs[i + 1] > xs[i]) {
            out.emplace_back(xs[i], xs[i + 1]);
        }
    }
    return out;
}

double outerAt(const LoopSet& loops, double z) {
    const auto iv = scanLine(loops, 0, z);
    return iv.empty() ? -kInf : iv.back().second;
}

double innerAt(const LoopSet& loops, double z) {
    const auto iv = scanLine(loops, 0, z);
    return iv.empty() ? kInf : iv.front().first;
}

geom2d::Aabb2 boundsOf(const Regions& regions) {
    geom2d::Aabb2 b;
    for (const auto& r : regions) {
        b.extend(r.bounds());
    }
    return b;
}

Vec3 at(double z, double r) {
    return Vec3(r, 0.0, z);
}

/// Vertex z values of the loops within [zBack, zFront], plus both ends, descending.
std::vector<double> breakpoints(const LoopSet& loops, double zBack, double zFront) {
    std::vector<double> zs{zFront, zBack};
    for (const auto& loop : loops.loops()) {
        for (const Vec2& p : loop) {
            if (p.x() > zBack && p.x() < zFront) {
                zs.push_back(p.x());
            }
        }
    }
    std::sort(zs.begin(), zs.end(), std::greater<>());
    zs.erase(std::unique(zs.begin(), zs.end(),
                         [](double a, double b) { return std::abs(a - b) < 1e-9; }),
             zs.end());
    return zs;
}

/// Where to look at `loops` between z0 and z1 (z0 < z1): just to either side of each vertex and
/// just inside both ends, so a face at an end is not taken for what lies beyond it.
std::vector<double> samplesIn(const LoopSet& loops, double z0, double z1) {
    constexpr double eps = 1e-7;
    std::vector<double> zs;
    for (const double z : breakpoints(loops, z0, z1)) {
        for (const double q : {z - eps, z + eps}) {
            zs.push_back(std::clamp(q, std::min(z0 + eps, z1), std::max(z1 - eps, z0)));
        }
    }
    return zs;
}

/// The largest radius `loops` reach between z0 and z1; -infinity where they hold none.
double highestIn(const LoopSet& loops, double z0, double z1) {
    double best = -kInf;
    for (const double z : samplesIn(loops, z0, z1)) {
        best = std::max(best, outerAt(loops, z));
    }
    return best;
}

/// The smallest radius their bores have between z0 and z1; infinity where they hold none.
double lowestIn(const LoopSet& loops, double z0, double z1) {
    double best = kInf;
    for (const double z : samplesIn(loops, z0, z1)) {
        best = std::min(best, innerAt(loops, z));
    }
    return best;
}

/// A polyline (from high z to low z, walls vertical) raised where it descends towards -Z faster
/// than slope t.
std::vector<Vec2> limitDescent(const std::vector<Vec2>& env, double t) {
    std::vector<Vec2> out{env.front()};
    Vec2 cur = env.front();
    for (std::size_t i = 1; i < env.size(); ++i) {
        const Vec2 a = env[i - 1];
        const Vec2 b = env[i];
        if (std::abs(b.x() - a.x()) < 1e-12) {
            const double r = std::max(b.y(), cur.y());
            if (std::abs(r - cur.y()) > 1e-12) {
                cur = Vec2(b.x(), r);
                out.push_back(cur);
            }
            continue;
        }
        auto limiter = [&](double z) {
            return cur.y() - t * (cur.x() - z);
        };
        const double dA = a.y() - limiter(a.x());
        const double dB = b.y() - limiter(b.x());
        if (dA >= -1e-12 && dB >= -1e-12) {
            out.push_back(b);
        } else if (dB <= 1e-12) {
            out.emplace_back(b.x(), limiter(b.x()));
        } else {
            const double s = dA / (dA - dB);
            const double zc = a.x() + s * (b.x() - a.x());
            out.emplace_back(zc, limiter(zc));
            out.push_back(b);
        }
        cur = out.back();
    }
    return out;
}

/// The envelope g (piecewise linear between breakpoints, possibly jumping at them) followed
/// from front to back, never descending faster than slope t: path(z) = max(g(z), limiter).
std::vector<Vec2> limitedEnvelope(const std::function<double(double)>& g,
                                  const std::vector<double>& breaks, double t) {
    constexpr double eps = 1e-7;
    // Envelope polyline with explicit vertical jumps.
    std::vector<Vec2> env;
    for (std::size_t i = 0; i < breaks.size(); ++i) {
        const double z = breaks[i];
        const double before = i == 0 ? g(z - eps) : g(z + eps);
        const double after = i + 1 == breaks.size() ? g(z + eps) : g(z - eps);
        env.emplace_back(z, std::max(before, -1e9));
        if (std::abs(after - before) > 1e-9) {
            env.emplace_back(z, std::max(after, -1e9));
        }
    }
    return limitDescent(env, t);
}

/// `path` (from high z to low z, walls vertical) lifted towards -Z as `t` allows.
std::vector<Vec2> limitAscent(std::vector<Vec2> path, double t) {
    for (Vec2& p : path) {
        p.x() = -p.x();
    }
    std::reverse(path.begin(), path.end());
    std::vector<Vec2> out = limitDescent(path, t);
    for (Vec2& p : out) {
        p.x() = -p.x();
    }
    std::reverse(out.begin(), out.end());
    return out;
}

/// Where a pass of the nose centre at radius `centre` meets `path` (from front to back) coming
/// from the front: `dir` is the side of the path the nose stays on. nullopt when it does not.
std::optional<double> firstReach(const std::vector<Vec2>& path, double centre, double dir) {
    for (std::size_t i = 0; i + 1 < path.size(); ++i) {
        const Vec2& a = path[i];
        const Vec2& b = path[i + 1];
        const double da = dir * (a.y() - centre);
        const double db = dir * (b.y() - centre);
        if (da > 0.0) {
            return a.x();
        }
        if (db > 0.0) {
            return a.x() + (b.x() - a.x()) * (-da) / (db - da);
        }
    }
    return std::nullopt;
}

/// Removes collinear points (within tol) of a 2D polyline.
std::vector<Vec2> simplify2(const std::vector<Vec2>& pts, double tol) {
    if (pts.size() < 3) {
        return pts;
    }
    std::vector<Vec2> out{pts.front()};
    for (std::size_t i = 1; i + 1 < pts.size(); ++i) {
        const Vec2 a = out.back();
        const Vec2 b = pts[i + 1];
        const Vec2 d = b - a;
        const double len = d.norm();
        const double dist =
            len > 1e-12 ? std::abs((pts[i] - a).x() * d.y() - (pts[i] - a).y() * d.x()) / len
                        : (pts[i] - a).norm();
        if (dist > tol) {
            out.push_back(pts[i]);
        }
    }
    out.push_back(pts.back());
    return out;
}

void requireInsert(const tooling::Tool& tool, std::initializer_list<tooling::ToolType> types,
                   const char* what) {
    if (std::find(types.begin(), types.end(), tool.type) == types.end()) {
        throw Error(ErrorCode::InvalidArgument,
                    fmt::format("{} needs {}", what,
                                tooling::isTurningTool(tool.type) ? "another kind of insert"
                                                                  : "a turning insert"));
    }
}

/// Turning along Z needs the end edge off the turned surface: an end-cutting holder's can dip
/// below the nose, which only suits facing.
void requireEndClearance(const tooling::TurningShape& shape) {
    if (shape.trailingAngle < -1e-9) {
        throw Error(ErrorCode::InvalidArgument,
                    fmt::format("this holder faces: its end edge lies {:.1f}° below the feed "
                                "along Z and would cut into the turned surface",
                                radToDeg(-shape.trailingAngle)));
    }
}

toolpath::Toolpath beginTurning(const Context& ctx, std::string_view name, const TurnCommon& c,
                                const geom2d::Aabb2& stock, double clear, int quadrant) {
    toolpath::Toolpath tp = beginToolpath(ctx, name, Vec2::Zero());
    tp.start = at(stock.max.x() + 5.0 * clear, std::max(stock.max.y(), 0.0) + 5.0 * clear);
    tp.surfaceSpeed = c.surfaceSpeed;
    tp.maxSpindle = c.maxSpindle;
    tp.tipQuadrant = quadrant;
    return tp;
}

// -- Heights (DL-0133) --------------------------------------------------------------------------

/// The air gap where a height's own is none (measured from the part with stock standing on it)
/// [mm].
constexpr double kLeastGap = 1.0;

const Regions& wholeOf(const TurnGeometry& g) {
    return g.whole.empty() ? g.stock : g.whole;
}
const Regions& leftOf(const TurnGeometry& g) {
    return g.left.empty() ? g.stock : g.left;
}
/// The stock a height is measured from.
const Regions& stockOf(const TurnGeometry& g, TurnFrom from) {
    return from == TurnFrom::Remaining ? leftOf(g) : wholeOf(g);
}
/// The reference of the stock the operation starts from.
TurnFrom startOf(const TurnGeometry& g) {
    return g.startsFromLeft ? TurnFrom::Remaining : TurnFrom::Stock;
}

/// A height as the passes use it: up is out of the cut, so a bore's radii are negative.
struct Height {
    TurnFrom from = TurnFrom::Stock;
    double at = 0.0;
    double gap = 0.0; ///< The air it leaves [mm]: never none.
    double set = 0.0; ///< As the user has it: how far off what it is measured from (Value: off the
                      ///< top of what the operation starts from), negative inside it.
    bool own = false; ///< Not the operation's usual one: checked against the stock left.
};

/// `value`: where it is with TurnFrom::Value; `start`: the top of what the operation starts from.
Height placed(const std::optional<TurnFrom>& from, TurnFrom usual, double offset, double value,
              double start, const std::function<double(TurnFrom)>& base) {
    Height h;
    h.from = from.value_or(usual);
    h.own = h.from != usual || offset < 0.0;
    if (h.from == TurnFrom::Value) {
        h.at = value;
        h.gap = value - start;
    } else {
        h.at = base(h.from) + offset;
        h.gap = offset;
    }
    h.set = std::isfinite(h.gap) ? h.gap : kLeastGap;
    if (!(h.gap > 0.0) || !std::isfinite(h.gap)) {
        h.gap = kLeastGap;
    }
    return h;
}

/// The front of what `from` names.
double frontOf(const TurnGeometry& g, TurnFrom from) {
    const Regions& s = from == TurnFrom::Part ? g.part : stockOf(g, from);
    return boundsOf(s.empty() ? g.part : s).max.x();
}

/// A height across the axis, in front of the part: as far off its reference along Z.
Height inFront(const Height& across, double offset, const TurnGeometry& g) {
    Height h = across;
    h.at = across.from == TurnFrom::Value
               ? boundsOf(g.stock.empty() ? g.part : g.stock).max.x() + across.gap
               : frontOf(g, across.from) + offset;
    return h;
}

std::string shownDiameter(double r) {
    return fmt::format("Ø{:.3f}", 2.0 * std::abs(r));
}
std::string shownZ(const TurnGeometry& g, double z) {
    return fmt::format("Z{:.3f}", g.zSign * z);
}

/// Says that a height the user set is inside what stands there, up to `top`. It is used as set
/// (ADR-0013).
void sayInStock(const Height& h, double top, const char* name,
                const std::function<std::string(double)>& shown, toolpath::Toolpath& tp) {
    if (!h.own || !(h.at < top - 1e-6)) {
        return;
    }
    const std::string where = shown(h.at);
    const std::string start = fmt::format("the {} at {}", name, where.front() == 'Z' ? "Z" : "Ø");
    const std::string inside = " is inside the stock, which sticks out to ";
    // Once a height: where it stands varies from pass to pass.
    if (std::none_of(tp.warnings.begin(), tp.warnings.end(), [&](const std::string& w) {
            return w.starts_with(start) && w.find(inside) != std::string::npos;
        })) {
        tp.warnings.push_back(fmt::format("the {} at {}{}{}", name, where, inside, shown(top)));
    }
}

/// The same of a height whoever set it, where the rapids do go through that stock.
void sayRapidInStock(Height h, double top, const char* name,
                     const std::function<std::string(double)>& shown, toolpath::Toolpath& tp) {
    h.own = true;
    sayInStock(h, top, name, shown, tp);
}

/// Defined further down.
Regions sweptBy(const geom2d::Polyline& outline, const std::vector<std::vector<Vec2>>& sweeps);
std::optional<double> insertMeets(const Regions& obstacles, const geom2d::Polyline& outline,
                                  const std::vector<std::vector<Vec2>>& sweeps, double from);

/// Where the first peck starts from: past the Feed's air, or at the stock standing up to `top`
/// where there is less air than that (a Feed on the stock, or held back by the Clearance).
double firstPeckFrom(double feedFrom, double air, double top) {
    return std::max(feedFrom - air, std::min(top, feedFrom));
}

/// Feeding starts no further out than the Clearance, where the rapids end.
double feedWithin(double feed, double clearance, const std::function<std::string(double)>& shown,
                  toolpath::Toolpath& tp) {
    if (feed <= clearance + 1e-6) {
        return std::min(feed, clearance);
    }
    std::string text = fmt::format("the Feed at {} is outside the Clearance: feeding starts at {}",
                                   shown(feed), shown(clearance));
    if (std::find(tp.warnings.begin(), tp.warnings.end(), text) == tp.warnings.end()) {
        tp.warnings.push_back(std::move(text));
    }
    return clearance;
}

/// Refuses a limit that would send the tool under stock standing outside it, from z0 to z1. Stock
/// over no more than `over` of that along Z is let go: the skin on a shoulder where a cut ends.
void requireNoneOutside(const TurnGeometry& g, const TurnLimits& limits, bool od, double z0,
                        double z1, double over) {
    constexpr double kTol = 0.01; // the clipping's noise
    const std::optional<double>& limit = od ? limits.outer : limits.inner;
    const Regions& left = leftOf(g);
    if (!limit || left.empty() || z1 <= z0) {
        return;
    }
    const double top = boundsOf(left).max.y() + 1.0;
    const double lo = od ? *limit + kTol : -1.0;
    const double hi = od ? top : *limit - kTol;
    if (hi <= lo) {
        return;
    }
    for (const geom2d::Region& r : geom2d::intersect(
             left, {{geom2d::Polyline::rectangle(Vec2(z0, lo), Vec2(z1, hi)), {}}}, {1e-3})) {
        const geom2d::Aabb2 b = r.bounds();
        if (b.max.x() - b.min.x() <= over + kTol) {
            continue;
        }
        throw Error(ErrorCode::InvalidArgument,
                    fmt::format("stock is left {} (Ø{:.3f}) from Z{:.3f} to Z{:.3f}, to Ø{:.3f}: "
                                "machine it first, or {} the limit",
                                od ? "outside the Outer limit" : "inside the Inner limit",
                                2.0 * *limit, g.zSign * b.max.x(), g.zSign * b.min.x(),
                                2.0 * (od ? b.max.y() : std::max(0.0, b.min.y())),
                                od ? "raise" : "lower"));
    }
}

/// The stretches of a pass (z, r) between the limits, cut exactly there.
std::vector<std::vector<Vec2>> withinLimits(const std::vector<Vec2>& pass,
                                            const TurnLimits& limits) {
    constexpr double kTol = 1e-6;
    const double lo = limits.inner ? *limits.inner - kTol : -kInf;
    const double hi = limits.outer ? *limits.outer + kTol : kInf;
    std::vector<std::vector<Vec2>> runs;
    std::vector<Vec2> run;
    const auto end = [&] {
        if (run.size() >= 2) {
            runs.push_back(run);
        }
        run.clear();
    };
    for (std::size_t k = 0; k + 1 < pass.size(); ++k) {
        const Vec2& a = pass[k];
        const Vec2& b = pass[k + 1];
        const double dr = b.y() - a.y();
        double t0 = 0.0;
        double t1 = 1.0;
        if (std::abs(dr) < 1e-12) {
            t1 = a.y() >= lo && a.y() <= hi ? 1.0 : -1.0;
        } else {
            t0 = std::max(0.0, std::min((lo - a.y()) / dr, (hi - a.y()) / dr));
            t1 = std::min(1.0, std::max((lo - a.y()) / dr, (hi - a.y()) / dr));
        }
        if (!(t1 > t0)) {
            end();
            continue;
        }
        if (t0 > 0.0) {
            end();
        }
        if (run.empty()) {
            run.push_back(a + t0 * (b - a));
        }
        run.push_back(t1 < 1.0 ? Vec2(a + t1 * (b - a)) : b);
        if (t1 < 1.0) {
            end();
        }
    }
    end();
    return runs;
}

} // namespace

namespace {

/// Where passes end towards -Z: `backLimit` beyond the part's back end, outside passes no further
/// than the geometry's back stop (the nose centre `rn` in front of it), with a warning when the
/// part reaches behind it.
double backOf(const TurnGeometry& g, const geom2d::Aabb2& pb, double backLimit, TurningSide side,
              double rn, toolpath::Toolpath& tp) {
    double zBack = pb.min.x() - backLimit;
    if (side == TurningSide::Outside && g.backStop + rn > zBack) {
        zBack = g.backStop + rn;
        if (zBack > pb.min.x() + 1e-6) {
            tp.warnings.push_back(fmt::format("the passes stop at Z{:.3f}, clear of the chuck: the "
                                              "part behind it is not turned",
                                              zBack - rn));
        }
    }
    return zBack;
}

/// How far the insert reaches behind its programmed point, towards -Z [mm].
double reachBehind(const tooling::TurningShape& shape) {
    double reach = 0.0;
    for (const Vec2& q : shape.outline.discretize(1e-2)) {
        reach = std::max(reach, -q.x());
    }
    return reach;
}

/// Where an outside pass ends at programmed point `e` on the face of stock standing behind it
/// (the bar left for the part-off, or in front of the chuck): the radius of that stock, which a
/// rapid straight up would go through. nullopt when nothing stands there above the end.
std::optional<double> stockBehind(const TurnGeometry& g, const tooling::TurningShape& shape,
                                  const Vec2& e) {
    if (g.stock.empty()) {
        return std::nullopt;
    }
    const double top = highestIn(loopsOf(g.stock), e.x() - reachBehind(shape) - 1e-3, e.x());
    if (!(top > e.y() + 1e-6)) {
        return std::nullopt;
    }
    return top;
}

/// Where a bore's pass ends at programmed point `e` behind the part, with stock standing there
/// around a narrower hole: the radius the programmed point has to be fed in to, at the same Z,
/// until the whole insert is `gap` off that stock. nullopt when it is clear at radius `leaves`,
/// where the pass leaves without that.
std::optional<double> clearOfBarBehind(const TurnGeometry& g, const tooling::TurningShape& shape,
                                       const Vec2& e, double leaves, double gap) {
    const double back = boundsOf(g.part).min.x();
    const double reach = reachBehind(shape);
    if (leftOf(g).empty() || e.x() > back + 1e-6 || back - e.x() + reach < 1e-3) {
        return std::nullopt; // at the part's back end it only touches the bar
    }
    const LoopSet left = loopsOf(leftOf(g));
    const LoopSet insert = loopsOf({{shape.outline, {}}}, 1e-3);
    // Where either changes along Z, and in between: the hole there, and how far in from the
    // programmed point the insert's edge is.
    std::vector<double> zs = samplesIn(left, e.x() - reach, back);
    for (const Vec2& q : insert.loops().front()) {
        if (e.x() + q.x() < back) {
            zs.push_back(e.x() + q.x());
        }
    }
    double in = kInf;
    for (const double z : zs) {
        const double hole = innerAt(left, z);
        const auto edge = scanLine(insert, 0, z - e.x());
        if (std::isfinite(hole) && !edge.empty()) {
            in = std::min(in, hole - edge.back().second);
        }
    }
    if (in > leaves - 1e-3) {
        return std::nullopt;
    }
    return std::max(0.0, in - gap);
}

} // namespace

std::vector<Vec2> noseCentrePath(const Regions& part, double rn, double trailingAngle, double zBack,
                                 TurningSide side, double leadAngle) {
    const Regions c = rn > 0.0 ? geom2d::offset(part, rn, {1e-3}) : part;
    if (c.empty()) {
        return {};
    }
    const LoopSet loops = loopsOf(c);
    const geom2d::Aabb2 cb = boundsOf(c);
    const auto breaks = breakpoints(loops, std::min(zBack, cb.max.x()), cb.max.x());
    const double t = std::tan(std::clamp(trailingAngle, 0.0, degToRad(89.0)));
    // Above 90 degrees the leading edge runs ahead of the nose, up at this slope.
    const double rise = leadAngle > kPi / 2.0 + 1e-9 ? std::tan(kPi - leadAngle) : 0.0;
    auto limited = [&](std::vector<Vec2> envelope) {
        return rise > 0.0 ? limitAscent(std::move(envelope), rise) : envelope;
    };
    if (side == TurningSide::Outside) {
        return limited(limitedEnvelope([&](double z) { return outerAt(loops, z); }, breaks, t));
    }
    auto path = limited(limitedEnvelope([&](double z) { return -innerAt(loops, z); }, breaks, t));
    for (auto& p : path) {
        p.y() = -p.y();
    }
    // A blind bore's bottom: the nose ends on the axis, where its path crosses it. What lies behind
    // it is the part.
    for (std::size_t k = 0; k < path.size(); ++k) {
        if (std::isfinite(path[k].y()) && path[k].y() <= 0.0) {
            if (k > 0 && std::isfinite(path[k - 1].y())) {
                const Vec2& before = path[k - 1];
                path[k].x() = before.x() +
                              before.y() / (before.y() - path[k].y()) * (path[k].x() - before.x());
            }
            path[k].y() = 0.0;
            path.resize(k + 1);
            break;
        }
    }
    return path;
}

namespace {

/// What a tool on `side` cannot reach past `part`: outside, all below the part's outer envelope
/// (a bore's material is not an outside tool's); inside, all above its inner envelope. Between
/// zBack and zFront along Z, down to `rMin` or up to `rMax`. Behind the part's back end `partBack`
/// the envelope goes on as it is there: passes that run past the end stay on their side.
Regions beyondEnvelope(const Regions& part, TurningSide side, double zBack, double partBack,
                       double zFront, double rMin, double rMax) {
    constexpr double eps = 1e-7;
    const LoopSet loops = loopsOf(part);
    const bool od = side == TurningSide::Outside;
    const double base = od ? rMin : rMax;
    auto envelope = [&](double z) {
        const double v = od ? outerAt(loops, z) : innerAt(loops, z);
        return std::isfinite(v) ? v : base;
    };
    std::vector<Vec2> points{{zFront, base}};
    for (const double z : breakpoints(loops, std::max(zBack, partBack), zFront)) {
        points.emplace_back(z, envelope(z + eps));
        points.emplace_back(z, envelope(z - eps));
    }
    if (zBack < partBack) {
        points.back() = Vec2(zBack, envelope(partBack + eps));
    }
    points.emplace_back(zBack, base);
    geom2d::Polyline outline = geom2d::Polyline::fromPoints(points, true);
    if (!outline.isCounterClockwise()) {
        std::reverse(points.begin(), points.end());
        outline = geom2d::Polyline::fromPoints(points, true);
    }
    return {{std::move(outline), {}}};
}

/// `body` going on behind its back end `partBack` at the diameter it has there, for a pass whose
/// nose centre (In control: the program) runs to `zEnd` behind it: that goes straight on, not down
/// the back face. Behind a chamfer or a round it goes on down first, until nothing but the rear
/// edge touches the nose: a corner at the edge would keep the nose off the end of the chamfer.
Regions onBehind(const Regions& body, TurningSide side, double partBack, double zEnd, double rn,
                 const tooling::TurningShape& shape) {
    constexpr double overlap = 1e-4;
    if (body.empty() || zEnd >= partBack - 1e-9) {
        return body;
    }
    const geom2d::Aabb2 bounds = boundsOf(body);
    const LoopSet loops = loopsOf(body);
    const bool od = side == TurningSide::Outside;
    const double back = bounds.min.x();
    const double radius = od ? outerAt(loops, back + 1e-6) : innerAt(loops, back + 1e-6);
    if (!std::isfinite(radius) || radius < overlap) {
        return body; // a blind bore: there is none behind its bottom
    }
    // Where the nose, on its way round the rear edge, comes to touch only that; or its trailing
    // edge, held off by the part, gets past the end. A square end's nose touches only it on top.
    const double way = od ? 1.0 : -1.0;
    const double angle = std::clamp(shape.trailingAngle, 0.0, degToRad(89.0));
    const double last = rn * std::sin(angle);
    double drop = 0.0, slope = 0.0;
    Vec2 before(-kInf, 0.0);
    for (const Vec2& c :
         noseCentrePath(body, rn, shape.trailingAngle, back - 2.0 * rn, side, shape.leadAngle)) {
        const Vec2 off(back - c.x(), way * (c.y() - radius));
        if (!std::isfinite(off.y())) {
            continue;
        }
        if (off.norm() < rn + 1e-5) {
            if (off.x() > 1e-5 && off.y() > 0.0) {
                drop = rn - off.y();
                slope = off.x() / off.y();
            }
            break;
        }
        if (off.x() >= last) {
            const double t = (last - before.x()) / std::max(off.x() - before.x(), 1e-12);
            drop = std::isfinite(before.x()) ? rn - before.y() - t * (off.y() - before.y()) : 0.0;
            slope = std::tan(angle);
            break;
        }
        before = off;
    }
    const double level = drop > 1e-5 ? std::max(radius - way * drop, overlap) : radius;
    // Well past the end, for passes worked out further than they run.
    const double far = zEnd - 10.0 * std::max(1.0, rn);
    const double inside = od ? 0.0 : bounds.max.y();
    std::vector<Vec2> points{Vec2(back + overlap, inside), Vec2(back + overlap, radius)};
    if (level != radius) {
        points.emplace_back(back, radius);
        points.emplace_back(back - std::abs(radius - level) / slope, level);
    }
    points.emplace_back(far, level);
    points.emplace_back(far, inside);
    if (!od) {
        std::reverse(points.begin(), points.end());
    }
    return geom2d::unite(body, {{geom2d::Polyline::fromPoints(points, true), {}}}, {1e-3});
}

/// What a nose of radius `rn` sweeps with its centre on `centre` (from the front back) and anywhere
/// on the open side of it: above it outside, towards the axis inside. `top` lies above everything.
Regions noseReach(const std::vector<Vec2>& centre, double rn, bool od, double top) {
    if (centre.size() < 2) {
        return {};
    }
    const double bottom = -(rn + 1.0);
    const auto clamped = [&](double z, double r) {
        return Vec2(z, std::clamp(r, bottom, top));
    };
    const double front = centre.front().x() + 1.0;
    const double back = centre.back().x() - 1.0;
    std::vector<Vec2> points{{front, od ? top : bottom}, clamped(front, centre.front().y())};
    for (const Vec2& q : centre) {
        points.push_back(clamped(q.x(), q.y()));
    }
    points.push_back(clamped(back, centre.back().y()));
    points.emplace_back(back, od ? top : bottom);
    geom2d::Polyline outline = geom2d::Polyline::fromPoints(points, true);
    if (!outline.isCounterClockwise()) {
        std::reverse(points.begin(), points.end());
        outline = geom2d::Polyline::fromPoints(points, true);
    }
    const Regions swept{{std::move(outline), {}}};
    return rn > 0.0 ? geom2d::offset(swept, rn, {1e-3}) : swept;
}

/// A place of stock thicker than asked: its bounds, and how thick it is at most (the widest disc
/// it holds) [mm].
struct ThickPlace {
    geom2d::Aabb2 bounds;
    double thickness = 0.0;
};

/// The places of `stock` thicker than `least`.
std::vector<ThickPlace> thickPlaces(const Regions& stock, double least) {
    const geom2d::ClipOptions clip{1e-3};
    std::vector<ThickPlace> out;
    // Only where it is that thick (#483): a thin skin along the part joined to a thick place
    // behind a collar is not part of that place.
    const Regions core = geom2d::offset(stock, -0.5 * least, clip);
    for (const geom2d::Region& r : geom2d::offset(core, 0.5 * least, clip)) {
        const Regions one{r};
        const geom2d::Aabb2 box = r.bounds();
        double lo = 0.5 * least;
        double hi = 0.5 * std::max(box.max.x() - box.min.x(), box.max.y() - box.min.y()) + 1e-3;
        while (hi - lo > 0.005) {
            const double mid = 0.5 * (lo + hi);
            (geom2d::offset(one, -mid, clip).empty() ? hi : lo) = mid;
        }
        out.push_back({box, 2.0 * lo});
    }
    return out;
}

} // namespace

namespace {

/// `loop` without its hairs, where it runs out and back along the same line. A union rounds where
/// two edges cross, and a face shared by two of its shapes can keep one that is no wider than that.
std::vector<Vec2> withoutHairs(std::vector<Vec2> loop) {
    constexpr double kWidth = 3e-6; // the clipping's grid is about 1e-6
    const auto off = [](const Vec2& p, const Vec2& a, const Vec2& b) {
        const Vec2 along = b - a;
        const double t = (p - a).dot(along) / std::max(along.squaredNorm(), 1e-24);
        return (p - a - std::clamp(t, 0.0, 1.0) * along).norm();
    };
    for (std::size_t i = 0, kept = 0; loop.size() > 3 && kept < loop.size();) {
        const std::size_t n = loop.size();
        i %= n;
        const Vec2& before = loop[(i + n - 1) % n];
        const Vec2& tip = loop[i];
        const Vec2& after = loop[(i + 1) % n];
        if ((before - tip).dot(after - tip) > 0.0 &&
            std::min(off(after, before, tip), off(before, tip, after)) < kWidth) {
            loop.erase(loop.begin() + static_cast<std::ptrdiff_t>(i));
            i = (i + n - 2) % (n - 1); // the point before it may be a tip now
            kept = 0;
        } else {
            ++i;
            ++kept;
        }
    }
    return loop;
}

/// What the profile of `part` on `side` encloses, with every surface of it moved out of the
/// material by `across` in radius and by `along` in Z whatever its angle, as a control's U and W
/// move a roughing cycle's profile; negative values move it in (DL-0149). All below the outer
/// envelope outside, all above the inner one inside. Unmoved, it is `part` itself.
Regions movedProfile(const Regions& part, TurningSide side, double across, double along) {
    if (part.empty() || (across == 0.0 && along == 0.0)) {
        return part;
    }
    const bool od = side == TurningSide::Outside;
    const LoopSet loops = loopsOf(part);
    const geom2d::Aabb2 bounds = boundsOf(part);
    const double front = bounds.max.x();
    const double back = bounds.min.x();
    const double far = bounds.max.y() + std::abs(across) + 1.0; // off everything
    const double end = 2.0 * far;
    const double d = std::abs(along);
    // Signed so that out of the material is up. Behind a blind bore's bottom all is material.
    const auto surface = [&](double z) {
        const double v = od ? outerAt(loops, z) : -innerAt(loops, z);
        return !od && v > -1e-9 ? far : std::clamp(v, -far, far);
    };
    // The surface from the front back, both sides of a step in it.
    std::vector<Vec2> line;
    const std::vector<double> zs = breakpoints(loops, back, front);
    for (std::size_t i = 0; i + 1 < zs.size(); ++i) {
        const double eps = std::min(1e-7, 0.25 * (zs[i] - zs[i + 1]));
        line.emplace_back(zs[i], surface(zs[i] - eps));
        line.emplace_back(zs[i + 1], surface(zs[i + 1] + eps));
    }
    // Along Z the material (or, moving in, the air over it) reaches `d` further both ways: as far
    // as it goes that far to either side, and at each of its peaks in between.
    const double up = along >= 0.0 ? 1.0 : -1.0;
    Regions stretches;
    for (const double by : {d, -d}) {
        std::vector<Vec2> outline = line;
        outline.emplace_back(back, -up * end);
        outline.emplace_back(front, -up * end);
        for (Vec2& q : outline) {
            q.x() += by;
        }
        if (up < 0.0) { // counter-clockwise, as the rest
            std::reverse(outline.begin(), outline.end());
        }
        stretches.push_back({geom2d::Polyline::fromPoints(outline, true), {}});
    }
    for (std::size_t i = 0; d > 0.0 && i < line.size(); ++i) {
        const double h = up * line[i].y();
        if ((i > 0 && h <= up * line[i - 1].y()) ||
            (i + 1 < line.size() && h < up * line[i + 1].y())) {
            continue;
        }
        const Vec2 a(line[i].x() - d, -up * end);
        const Vec2 b(line[i].x() + d, line[i].y());
        stretches.push_back({geom2d::Polyline::rectangle(a.cwiseMin(b), a.cwiseMax(b)), {}});
    }
    const geom2d::ClipOptions clip{1e-3};
    if (along < 0.0) { // the air in front too; the back end stays where it is
        stretches.push_back(
            {geom2d::Polyline::rectangle(Vec2(front - d, -end), Vec2(front + 1.0, end)), {}});
    }
    Regions moved = geom2d::unite(stretches, {}, clip);
    if (along < 0.0) {
        moved = geom2d::subtract(
            {{geom2d::Polyline::rectangle(Vec2(back, -end), Vec2(front, end)), {}}}, moved, clip);
    }
    Regions out;
    for (const geom2d::Region& r : moved) {
        std::vector<Vec2> points = withoutHairs(r.outer.discretize(1e-4));
        for (Vec2& q : points) {
            q.y() = (od ? 1.0 : -1.0) * (q.y() + across);
        }
        if (!od) {
            std::reverse(points.begin(), points.end());
        }
        out.push_back({geom2d::Polyline::fromPoints(points, true), {}});
    }
    return geom2d::intersect(
        out,
        {{geom2d::Polyline::rectangle(Vec2(back - d - 1.0, 0.0), Vec2(front + d + 1.0, far)), {}}},
        clip);
}

/// How far under the part's size a Stock to leave cuts, 0 where it does not.
double underSize(double across, double along) {
    return std::max({0.0, -0.5 * across, -along});
}

/// Says which grooves the Z value closes: what is left on their two walls fills them.
void sayClosed(const TurnGeometry& g, TurningSide side, double along, double zBack, double zFront,
               const TurnLimits& limits, toolpath::Toolpath& tp) {
    if (along <= 0.0) {
        return;
    }
    const bool od = side == TurningSide::Outside;
    const double dir = od ? 1.0 : -1.0;
    const LoopSet loops = loopsOf(g.part);
    const geom2d::Aabb2 b = boundsOf(g.part);
    // The surface from the front back, both sides of a step in it; out of the material is up.
    std::vector<Vec2> line;
    const std::vector<double> zs = breakpoints(loops, b.min.x(), b.max.x());
    const auto surface = [&](double z) {
        const double v = od ? outerAt(loops, z) : -innerAt(loops, z);
        return !od && v > -1e-9 ? b.max.y() : v;
    };
    for (std::size_t i = 0; i + 1 < zs.size(); ++i) {
        const double eps = std::min(1e-7, 0.25 * (zs[i] - zs[i + 1]));
        line.emplace_back(zs[i], surface(zs[i] - eps));
        line.emplace_back(zs[i + 1], surface(zs[i + 1] + eps));
    }
    constexpr double kFlat = 1e-5;
    for (std::size_t i = 1; i + 1 < line.size(); ++i) {
        const double floor = line[i].y();
        if (line[i - 1].y() < floor + kFlat) {
            continue;
        }
        std::size_t j = i;
        while (j + 1 < line.size() && std::abs(line[j + 1].y() - floor) <= kFlat) {
            ++j;
        }
        // Up both walls, to the first ledge.
        std::size_t front = i, back = j;
        const auto climbs = [&](const Vec2& from, const Vec2& to) {
            const double rise = to.y() - from.y();
            return rise > kFlat || (rise >= -kFlat && (from.y() < floor + 0.01 ||
                                                       std::abs(to.x() - from.x()) < kFlat));
        };
        while (front > 0 && climbs(line[front], line[front - 1])) {
            --front;
        }
        while (back + 1 < line.size() && climbs(line[back], line[back + 1])) {
            ++back;
        }
        const double top = std::min(line[front].y(), line[back].y());
        if (top < floor + 0.01) {
            continue;
        }
        double rim = top;
        const auto reaches = [&](std::size_t k, bool forward) {
            while (line[k].y() < rim - kFlat) {
                k = forward ? k - 1 : k + 1;
            }
            const Vec2& up = line[k];
            const Vec2& low = line[forward ? k + 1 : k - 1];
            const double t = (rim - low.y()) / std::max(up.y() - low.y(), kFlat);
            return low.x() + std::clamp(t, 0.0, 1.0) * (up.x() - low.x());
        };
        double z1 = reaches(i, true), z0 = reaches(j, false);
        // Wider at its mouth (a chamfer): closed up to where its walls are still near enough.
        if (z1 - z0 > 2.0 * along + 1e-6) {
            for (std::size_t k = front; k <= back; ++k) {
                const double level = line[k].y();
                if (level >= top || level < floor + 0.01 || (rim < top && level <= rim)) {
                    continue;
                }
                const double was = std::exchange(rim, level);
                const double f = reaches(i, true), e = reaches(j, false);
                if (f - e <= 2.0 * along + 1e-6 && level - floor >= 0.5 * (f - e)) {
                    z1 = f;
                    z0 = e;
                } else {
                    rim = was;
                }
            }
        }
        if (z1 - z0 > 2.0 * along + 1e-6 || z0 >= zFront || z1 <= zBack ||
            (limits.outer && std::min(dir * floor, dir * rim) >= *limits.outer) ||
            (limits.inner && std::max(dir * floor, dir * rim) <= *limits.inner)) {
            continue;
        }
        tp.warnings.push_back(
            fmt::format("the groove at {} is not cut: it is {:.3f} mm wide, and Stock to leave (Z) "
                        "leaves {:.3f} mm on each wall",
                        shownZ(g, z1), z1 - z0, along));
    }
}

/// A nose centre path (from the front back) up to where it last meets the stock: past that lies
/// only what an earlier setup finished. Stock that holds nothing to cut leaves the path whole.
/// `body` is what the pass leaves, and `under` how far under the part's size that is: a pass under
/// size runs to its end while there is stock, also when it is done a second time.
std::vector<Vec2> trimmedToStock(std::vector<Vec2> centre, const TurnGeometry& g, Regions body,
                                 double under, double rn) {
    // Thinner than this is the clipping's noise along a finished surface.
    constexpr double kSliver = 0.02;
    const geom2d::ClipOptions clip{1e-3};
    if (under > 0.0 && !body.empty()) {
        // Its last stretch counts as there to cut: up to the back end, or a blind bore's axis.
        const Vec2 end(boundsOf(g.part).min.x() + under, under);
        const Vec2 off = boundsOf(body).max.cwiseMax(end) + Vec2::Constant(1.0);
        body = geom2d::intersect(body, {{geom2d::Polyline::rectangle(end, off), {}}}, clip);
    }
    const Regions left = geom2d::offset(
        geom2d::subtract(g.stock, geom2d::offset(body, kSliver, clip), clip), -kSliver, clip);
    if (left.empty() || centre.size() < 2) {
        return centre;
    }
    const Regions reach = geom2d::offset(left, rn + 2.0 * kSliver, clip);
    const auto meets = [&](const Vec2& a, const Vec2& b) {
        // Lines and steps along an axis have no area of their own.
        const Vec2 lo = a.cwiseMin(b) - Vec2::Constant(1e-3);
        const Vec2 hi = a.cwiseMax(b) + Vec2::Constant(1e-3);
        return !geom2d::intersect(reach, {{geom2d::Polyline::rectangle(lo, hi), {}}}, clip).empty();
    };
    for (std::size_t k = centre.size() - 1; k > 0; --k) {
        const Vec2 a = centre[k - 1];
        const Vec2 b = centre[k];
        if (!meets(a, b)) {
            continue;
        }
        centre.resize(k + 1);
        // Down a hole drilled past the stock it finishes, only as far as that stock.
        if (!meets(b, b)) {
            double in = 0.0;
            double out = 1.0;
            while ((out - in) * (b - a).norm() > 1e-3) {
                const double mid = 0.5 * (in + out);
                (meets(a + mid * (b - a), b) ? in : out) = mid;
            }
            centre.back() = a + out * (b - a);
        }
        return centre;
    }
    return centre;
}

} // namespace

namespace {

/// Refuses a range whose tool would come through stock: what lies just in front of the range, at or
/// beyond the radius it starts at on its side, is in the way of a tool coming along Z.
void requireClearInFront(const TurnGeometry& g, const std::optional<TurnZRange>& range,
                         double rangeFront, double radius, double clear, bool od) {
    const Regions& left = leftOf(g);
    if (!range || !range->front || left.empty()) {
        return;
    }
    const geom2d::Aabb2 sb = boundsOf(left);
    const Vec2 lo(rangeFront + 0.02, od ? radius : -1.0); // past the clipping's noise
    const Vec2 hi(rangeFront + clear, od ? sb.max.y() + 1.0 : radius);
    if (hi.y() <= lo.y()) {
        return;
    }
    if (!geom2d::intersect(left, {{geom2d::Polyline::rectangle(lo, hi), {}}}, {1e-3}).empty()) {
        throw StockInFront(
            fmt::format("stock is left where the tool comes in, next to the Z range at "
                        "Z{:.3f}: machine it first, or start the range further along",
                        g.zSign * rangeFront));
    }
}

/// `centre` (from the front back) from `front` on, cut exactly there.
std::vector<Vec2> fromFront(std::vector<Vec2> centre, double front) {
    std::vector<Vec2> out;
    for (std::size_t k = 0; k < centre.size(); ++k) {
        if (centre[k].x() > front + 1e-9) {
            continue;
        }
        if (out.empty() && k > 0 && centre[k - 1].x() > front) {
            const double t = (centre[k - 1].x() - front) / (centre[k - 1].x() - centre[k].x());
            out.push_back(centre[k - 1] + t * (centre[k] - centre[k - 1]));
        }
        out.push_back(centre[k]);
    }
    return out;
}

/// `profile` (from the front back) with its corners as a nose of radius `rn` reaches them. Where
/// the nose does not fit, in a corner tighter than it or a narrow groove, a round joins the two
/// stretches it touches there, wide enough for the nose. It never enters the part: a control with a
/// smaller nose set, or none, does not cut in there. The rest is left as it is, point for point.
/// `wider` is the centre path of a slightly larger nose, `rw`, over the same stretch: the rounds
/// are its, so that their moves keep some length once they are offset. `dir`: 1 outside, -1 in a
/// bore.
std::vector<Vec2> cornersReached(std::vector<Vec2> profile, double rn,
                                 const std::vector<Vec2>& wider, double rw, double dir) {
    constexpr double kFits = 5e-3; // the offset's and the chords' tolerances
    constexpr double kStep = 0.2;  // of a round, the longest moves once they are offset
    if (profile.size() < 2) {
        return profile;
    }
    // What the offset takes off the moves on either side of a point: at an inside corner the radius
    // times the tangent of half its angle.
    const auto cornerTakes = [&](std::size_t k) {
        const Vec2 to = (profile[k] - profile[k - 1]).normalized();
        const Vec2 off = (profile[k + 1] - profile[k]).normalized();
        const double turn = std::atan2(to.x() * off.y() - to.y() * off.x(), to.dot(off));
        return dir * turn < 0.0 ? rn * std::tan(std::abs(turn) / 2.0) : 0.0;
    };
    // A jog of a few microns in a wall, which the nose's path does not show: without its inside
    // corner the profile passes just clear of it.
    for (std::size_t k = 1; k + 1 < profile.size();) {
        const double shorter =
            std::min((profile[k] - profile[k - 1]).norm(), (profile[k + 1] - profile[k]).norm());
        if (shorter <= kFits && cornerTakes(k) > shorter + 1e-4) {
            profile.erase(profile.begin() + static_cast<std::ptrdiff_t>(k));
            k = std::max<std::size_t>(k - 1, 1);
        } else {
            ++k;
        }
    }
    struct Place {
        std::size_t leg = 0;
        double t = 0.0;
        Vec2 at = Vec2::Zero();
        double away = kInf;
    };
    // Where along the profile, no further forward than `from`, a nose at `centre` touches it:
    // about at `guess`, which the chords of the nose's path put a little off.
    const auto touches = [&](const Vec2& centre, const Vec2& guess, const Place& from) {
        Place best;
        for (std::size_t k = from.leg; k + 1 < profile.size(); ++k) {
            const Vec2 leg = profile[k + 1] - profile[k];
            const double length = leg.squaredNorm();
            const double t =
                length > 0.0 ? std::clamp((centre - profile[k]).dot(leg) / length, 0.0, 1.0) : 0.0;
            const double least = k == from.leg ? std::max(t, from.t) : t;
            const Vec2 at = profile[k] + least * leg;
            const double away = (centre - at).norm();
            if ((at - guess).norm() < 0.1 * rw + kFits && away < best.away - 1e-9) {
                best = {k, least, at, away};
            }
        }
        return best;
    };
    // Without the points that repeat, and a corner that the clipping has cut off as one.
    std::vector<Vec2> path;
    for (const Vec2& q : wider) {
        if (path.empty() || (q - path.back()).norm() > 1e-6) {
            path.push_back(q);
        }
    }
    if (!path.empty()) {
        path.back() = wider.back(); // a blind bore's ends on the axis exactly
    }
    for (std::size_t i = 1; i + 2 < path.size(); ++i) {
        const Vec2 cut = path[i + 1] - path[i];
        const Vec2 in = path[i] - path[i - 1];
        const Vec2 on = path[i + 2] - path[i + 1];
        const auto across = [](const Vec2& a, const Vec2& b) {
            return a.x() * b.y() - a.y() * b.x();
        };
        const double turn = across(in, on);
        if (cut.norm() > kFits || std::abs(turn) < 1e-3 * in.norm() * on.norm()) {
            continue;
        }
        const Vec2 meet = path[i] + (cut.x() * on.y() - cut.y() * on.x()) / turn * in;
        // What starts the way round a low wall's top is no corner cut off: the path turns back
        // after it, and joining the two would move the corner (#606). Shorter is the clipping's
        // noise.
        const double moved = (meet - path[i]).norm();
        const bool back = cut.norm() > 1e-5 && across(in, cut) * across(cut, on) < 0.0;
        if (moved < (back ? 0.5 : 4.0) * kFits) {
            path[i] = meet;
            path.erase(path.begin() + static_cast<std::ptrdiff_t>(i + 1));
        }
    }
    std::vector<Vec2> out;
    Place done;
    std::size_t next = 0; // the profile's first point not taken over yet
    for (std::size_t i = 1; i + 1 < path.size(); ++i) {
        const Vec2 in = (path[i] - path[i - 1]).normalized();
        const Vec2 on = (path[i + 1] - path[i]).normalized();
        if (dir * (in.x() * on.y() - in.y() * on.x()) > -1e-6) {
            continue; // straight on, or round a corner of the part
        }
        // Out of the material, square to each stretch.
        const auto squareTo = [&](const Vec2& way) {
            return Vec2(dir * Vec2(way.y(), -way.x()).normalized());
        };
        Vec2 square0 = squareTo(in);
        Vec2 square1 = squareTo(on);
        Place a = touches(path[i], path[i] - rw * square0, done);
        Place b = touches(path[i], path[i] - rw * square1, a);
        const auto missed = [&] {
            return std::abs(a.away - rw) > 2.0 * kFits || std::abs(b.away - rw) > 2.0 * kFits;
        };
        if (missed()) {
            // A piece of a few microns, where the path meets the way round a low wall's top just
            // before its next point, does not say which way that goes: the first point further off
            // does (#606).
            std::size_t back = i - 1;
            while (back > 0 && (path[i] - path[back]).norm() <= 4.0 * kFits) {
                --back;
            }
            std::size_t ahead = i + 1;
            while (ahead + 1 < path.size() && (path[ahead] - path[i]).norm() <= 4.0 * kFits) {
                ++ahead;
            }
            square0 = squareTo(path[i] - path[back]);
            square1 = squareTo(path[ahead] - path[i]);
            a = touches(path[i], path[i] - rw * square0, done);
            b = touches(path[i], path[i] - rw * square1, a);
        }
        if (missed()) {
            continue;
        }
        const Vec2 before = a.at;
        const Vec2 after = b.at;
        const Vec2 n0 = (path[i] - before).normalized();
        const Vec2 n1 = (path[i] - after).normalized();
        // The nose fits where every move of the stretch keeps some length once it is offset.
        const auto shortened = [&](std::size_t k) {
            return k > a.leg && k <= b.leg ? cornerTakes(k) : 0.0;
        };
        bool fits = true;
        for (std::size_t k = a.leg; k <= b.leg && fits; ++k) {
            const double length = (profile[k + 1] - profile[k]).norm();
            fits =
                shortened(k) + shortened(k + 1) <= length + std::min(0.01 * length, kFits) + 1e-4;
        }
        if (fits) {
            continue;
        }
        for (; next <= a.leg; ++next) {
            out.push_back(profile[next]);
        }
        const double round = std::acos(std::clamp(n0.dot(n1), -1.0, 1.0));
        const int moves = std::max(1, static_cast<int>(std::ceil(round / kStep)));
        out.push_back(before);
        for (int k = 1; k < moves; ++k) {
            out.push_back(path[i] - rw * (Eigen::Rotation2Dd(-dir * round * k / moves) * n0));
        }
        out.push_back(after);
        next = b.leg + 1;
        done = b;
    }
    // The bottom of a drill point (#611): the nose ends on the axis against both sides of it. A
    // flat as wide as it needs there, unless there is one.
    const Vec2 end = profile.back() - profile[profile.size() - 2];
    if (dir < 0.0 && path.size() > 1 && path.back().y() == 0.0 && profile.back().y() < 1e-6) {
        // Where it touches the wall.
        const Vec2 nose = path.back();
        Place a;
        for (std::size_t k = done.leg; k + 1 < profile.size(); ++k) {
            const Vec2 leg = profile[k + 1] - profile[k];
            const double t = std::clamp((nose - profile[k]).dot(leg) / leg.squaredNorm(),
                                        k == done.leg ? done.t : 0.0, 1.0);
            const Vec2 at = profile[k] + t * leg;
            if ((nose - at).norm() < a.away - 1e-9) {
                a = {k, t, at, (nose - at).norm()};
            }
        }
        // From the wall itself, not from the path: on a shallow one a micron in Z is many across.
        Vec2 square = Vec2(std::sqrt(std::max(0.0, rw * rw - a.at.y() * a.at.y())), -a.at.y()) / rw;
        const Vec2 wall = profile[a.leg + 1] - profile[a.leg];
        if (a.t > 0.0 && a.t < 1.0 && wall.y() < 0.0) {
            square = Vec2(-wall.y(), wall.x()).normalized();
        }
        const Vec2 last(a.at.x() + (rw + a.at.y() * square.y()) / square.x(), 0.0);
        const double round = std::acos(std::clamp(square.x(), -1.0, 1.0));
        bool fits = std::abs(end.x()) * rn <= kFits * end.norm();
        for (std::size_t k = a.leg; k + 1 < profile.size() && fits; ++k) {
            const double takes = (k > a.leg ? cornerTakes(k) : 0.0) +
                                 (k + 2 < profile.size() ? cornerTakes(k + 1) : 0.0);
            fits = takes <= 1.01 * (profile[k + 1] - profile[k]).norm() + 1e-4;
        }
        if (!fits && round > 1e-3 && std::isfinite(a.away)) {
            // Along the tangents of the nose there: one corner on a straight cone.
            const auto corners = [&](int count) {
                std::vector<Vec2> at;
                const double half = 0.5 * round / count;
                for (int k = 0; k < count; ++k) {
                    at.push_back(last - rw / std::cos(half) *
                                            (Eigen::Rotation2Dd((2 * k + 1) * half) * square));
                }
                return at;
            };
            // Whether a corner lies in the part: a curved bottom takes several.
            const auto inside = [&](const Vec2& q) {
                double wallAt = -kInf;
                for (std::size_t k = a.leg; k + 1 < profile.size(); ++k) {
                    const Vec2 leg = profile[k + 1] - profile[k];
                    const double t = (q.y() - profile[k].y()) / leg.y();
                    if (t >= 0.0 && t <= 1.0) {
                        wallAt = std::max(wallAt, profile[k].x() + t * leg.x());
                    }
                }
                return wallAt - q.x() > kFits;
            };
            const int most = std::max(1, static_cast<int>(std::ceil(round / kStep)));
            int count = 1;
            while (count < most && std::ranges::any_of(corners(count), inside)) {
                ++count;
            }
            const std::vector<Vec2> bottom = corners(count);
            for (; next <= a.leg; ++next) {
                out.push_back(profile[next]);
            }
            out.push_back(last - rw * square);
            out.insert(out.end(), bottom.begin(), bottom.end());
            out.emplace_back(last.x() - rw, 0.0);
            return out;
        }
    }
    if (out.empty()) {
        return profile;
    }
    for (; next < profile.size(); ++next) {
        out.push_back(profile[next]);
    }
    return out;
}

/// `profile` (from the front back) as a control that offsets it by a nose of radius `rn` can follow
/// it: its corners as the nose reaches them (`cornersReached`, with the same arguments). Where a
/// first stretch shorter than the nose leads into a taper, a chamfer or a round, the control would
/// still push the nose into it. The nose then starts against the front edge and what is behind it
/// at once, and the program goes round it from the one to the other (#625).
std::vector<Vec2> withinReach(std::vector<Vec2> profile, double rn, const std::vector<Vec2>& wider,
                              double rw, double dir) {
    std::vector<Vec2> out = cornersReached(profile, rn, wider, rw, dir);
    if (profile.size() < 3 || out.size() < 2) {
        return out;
    }
    const Vec2 edge = profile[0];
    // A control can follow the pass when no inside corner near the edge takes more off its moves,
    // once they are offset, than they have.
    std::vector<Vec2> pass; // without the points it has twice, which have no direction
    for (const Vec2& q : out) {
        if (pass.empty() || (q - pass.back()).norm() > 1e-6) {
            pass.push_back(q);
        }
    }
    const auto takes = [&](std::size_t k) {
        if (k == 0 || k + 1 >= pass.size()) {
            return 0.0;
        }
        const Vec2 to = (pass[k] - pass[k - 1]).normalized();
        const Vec2 off = (pass[k + 1] - pass[k]).normalized();
        const double turn = dir * std::atan2(to.x() * off.y() - to.y() * off.x(), to.dot(off));
        return turn < 0.0 ? rn * std::tan(std::abs(turn) / 2.0) : 0.0;
    };
    bool follows = true;
    for (std::size_t k = 0; k + 1 < pass.size() && (pass[k] - edge).norm() < 2.0 * rw; ++k) {
        follows = follows && takes(k) + takes(k + 1) <= (pass[k + 1] - pass[k]).norm() + 1e-6;
    }
    const Vec2 leg0 = profile[1] - edge;
    if (follows || leg0.norm() > rw || leg0.norm() < 1e-9) {
        return out;
    }
    // Out of the part, square to a stretch.
    const auto squareTo = [&](const Vec2& along) {
        return Vec2(dir * Vec2(along.y(), -along.x()));
    };
    // Whether a nose centred there clears the whole profile.
    const auto clear = [&](const Vec2& nose) {
        for (std::size_t j = 0; j + 1 < profile.size(); ++j) {
            const Vec2 leg = profile[j + 1] - profile[j];
            const double t = std::clamp((nose - profile[j]).dot(leg) / leg.squaredNorm(), 0.0, 1.0);
            if ((nose - profile[j] - t * leg).norm() < rw - 1e-6) {
                return false;
            }
        }
        return true;
    };
    // The program round the nose from the edge to where it touches the part, and on from there.
    const auto from = [&](const Vec2& nose, const Vec2& touch, std::size_t next) {
        const Vec2 n0 = (nose - edge).normalized(), n1 = (nose - touch).normalized();
        const double round = std::acos(std::clamp(n0.dot(n1), -1.0, 1.0));
        const int moves = std::max(1, static_cast<int>(std::ceil(round / 0.15)));
        std::vector<Vec2> start{edge};
        for (int k = 1; k < moves; ++k) {
            start.push_back(nose - rw * (Eigen::Rotation2Dd(-dir * round * k / moves) * n0));
        }
        std::vector<Vec2> rest{touch};
        rest.insert(rest.end(), profile.begin() + static_cast<std::ptrdiff_t>(next), profile.end());
        rest = cornersReached(rest, rn, wider, rw, dir);
        start.insert(start.end(), rest.begin(), rest.end());
        return start;
    };
    for (std::size_t j = 1; j + 1 < profile.size(); ++j) {
        // Against the edge and a point of the profile (a round's are its chords' ends),
        const Vec2 across = profile[j] - edge;
        const double half = across.norm() / 2.0;
        if (j > 1 && half > 1e-9 && half < rw) {
            const Vec2 nose = edge + across / 2.0 +
                              std::sqrt(rw * rw - half * half) * squareTo(across.normalized());
            if (clear(nose)) {
                return from(nose, profile[j], j + 1);
            }
        }
        // or against the edge and a stretch of it.
        const Vec2 leg = profile[j + 1] - profile[j];
        const Vec2 along = leg.normalized();
        const double above = (edge - profile[j]).dot(squareTo(along));
        if (above <= 0.0 || above >= rw) {
            continue;
        }
        const double t = (edge - profile[j]).dot(along) + std::sqrt(above * (2.0 * rw - above));
        if (t < 0.0 || t > leg.norm()) {
            continue;
        }
        const Vec2 touch = profile[j] + t * along;
        const Vec2 nose = touch + rw * squareTo(along);
        if (clear(nose)) {
            return from(nose, touch, j + 1);
        }
    }
    return out;
}

/// `path` (from the front back) up to `end`: that point where the path has it, or else its Z.
std::vector<Vec2> upTo(const std::vector<Vec2>& path, const Vec2& end) {
    std::vector<Vec2> out;
    for (std::size_t k = 0; k < path.size(); ++k) {
        if (k > 0) {
            const Vec2 leg = path[k] - path[k - 1];
            const double length = leg.squaredNorm();
            const double t =
                length > 0.0 ? std::clamp((end - path[k - 1]).dot(leg) / length, 0.0, 1.0) : 0.0;
            if ((path[k - 1] + t * leg - end).norm() < 1e-3) {
                out.push_back(end);
                return out;
            }
            if (path[k].x() < end.x() - 1e-9) {
                out.push_back(path[k - 1] + (path[k - 1].x() - end.x()) / -leg.x() * leg);
                return out;
            }
        }
        out.push_back(path[k]);
    }
    return out;
}

/// The start of a pass that the control compensates: the points of `profile` (from the front back)
/// from where the nose's centre is at `front` to where the profile reaches `until`, that one left
/// out. The control sets the nose square to the first move, so that has to be a stretch it fits on
/// there, no deeper than `least`, the centre's radius at `front` clear of the part. It is drawn
/// out to the front where the profile does not go on straight. `dir`: 1 outside, -1 in a bore.
std::vector<Vec2> controlStart(const std::vector<Vec2>& profile, double front, double until,
                               double least, double rn, double dir) {
    constexpr double kFits = 5e-3; // the offset's and the chords' tolerances
    for (std::size_t k = 0; k + 1 < profile.size(); ++k) {
        const Vec2& a = profile[k];
        const Vec2& b = profile[k + 1];
        const Vec2 along = (b - a).normalized();
        const Vec2 square = dir * Vec2(along.y(), -along.x());
        if (!(along.x() < -1e-9) || b.x() + rn * square.x() > front + 1e-9) {
            continue;
        }
        const Vec2 start = a + (front - rn * square.x() - a.x()) / along.x() * along;
        if (dir * (start.y() + rn * square.y() - least) < -kFits) {
            continue;
        }
        std::vector<Vec2> out{start};
        for (std::size_t j = k + 1; j < profile.size() && profile[j].x() > until + 1e-9; ++j) {
            out.push_back(profile[j]);
        }
        return out;
    }
    return {};
}

} // namespace

namespace {

/// Back turning: the same passes on the geometry mirrored in Z, and their moves mirrored back. What
/// stops a tool towards the chuck does not stop one running away from it.
Regions mirrored(const Regions& regions) {
    const auto flip = [](const geom2d::Polyline& line) {
        std::vector<Vec2> points = line.discretize(1e-4);
        for (Vec2& q : points) {
            q.x() = -q.x();
        }
        std::reverse(points.begin(), points.end());
        return geom2d::Polyline::fromPoints(points, true);
    };
    Regions out;
    for (const auto& r : regions) {
        geom2d::Region m{flip(r.outer), {}};
        for (const auto& h : r.holes) {
            m.holes.push_back(flip(h));
        }
        out.push_back(std::move(m));
    }
    return out;
}

TurnGeometry mirrored(const TurnGeometry& g) {
    TurnGeometry m{mirrored(g.part), mirrored(g.stock)};
    m.zSign = -g.zSign;
    m.whole = mirrored(g.whole);
    m.left = mirrored(g.left);
    m.startsFromLeft = g.startsFromLeft;
    return m;
}

std::optional<TurnZRange> mirrored(const std::optional<TurnZRange>& range) {
    if (!range) {
        return std::nullopt;
    }
    const auto flip = [](const std::optional<double>& z) {
        return z ? std::optional<double>(-*z) : std::nullopt;
    };
    return TurnZRange{flip(range->back), flip(range->front)};
}

toolpath::Toolpath mirrored(toolpath::Toolpath tp) {
    tp.start.z() = -tp.start.z();
    for (toolpath::Move& m : tp.moves) {
        m.end.z() = -m.end.z();
    }
    tp.tipQuadrant = tp.tipQuadrant == 2 ? 1 : 4;
    // Mirrored, the material is on the other side of the direction of travel.
    tp.compensation =
        tp.compensation == toolpath::Compensation::Left    ? toolpath::Compensation::Right
        : tp.compensation == toolpath::Compensation::Right ? toolpath::Compensation::Left
                                                           : tp.compensation;
    return tp;
}

/// How a pass between limits gets to its stretches and away from them.
struct RunHeights {
    double clearRadius = 0.0; ///< Where the rapids cross.
    double clearZ = 0.0;      ///< In front of what is cut.
    double gap = 0.0;         ///< Before and after each cut.
    Height feed;              ///< Where feeding starts.
    bool clearSet = false; ///< The user set the diameter of the rapids: a bore's is not narrowed.
};

/// How the tool comes in to a pass that starts a nose radius further out for the control's
/// compensation (controlStart): as if it started here, then straight on to the start.
struct ComesInTo {
    Vec2 at = Vec2::Zero();
    bool upWall = false; ///< From here the profile goes up a wall.
};

/// Where the control's compensation comes on it needs a feed move to do it over.
void requireRoomForCompensation(const toolpath::Toolpath& tp, const Vec2& from, const Vec2& to) {
    if (tp.compensation != toolpath::Compensation::None && (from - to).norm() < 1e-6) {
        throw Error(ErrorCode::InvalidArgument,
                    "compensation in control comes on between the Feed and the part: set the Feed "
                    "off the part");
    }
}

/// The end of a pass whose last compensated move is too short for the nose, or its lead-out: with
/// both offset, the control would run the nose into the part. The compensation goes off along the
/// lead-out instead (DL-0051).
struct ShortEnd {
    std::vector<Vec2> run; ///< The pass, up to where the nose's centre has to stop.
    Vec2 tip;              ///< The tip's place there, from which the lead-out goes straight out.
    Vec2 off;              ///< And the lead-out's end.
};

/// `run` with such an end, or nullopt where the nose fits. `off`: the lead-out's end so far, `lead`
/// its length. `atLimit`: the run ends at a limit on the diameter. `dir`: 1 outside, -1 in a bore.
/// `partEnd`: the part's back end, and `zBack` how far the tip may go past it.
std::optional<ShortEnd> shortEnd(const std::vector<Vec2>& run, const Vec2& off, double lead,
                                 double rn, double dir, bool atLimit, double partEnd,
                                 double zBack) {
    if (run.size() < 2 || rn <= 0.0) {
        return std::nullopt;
    }
    // As outside: the part under the pass.
    const auto flipped = [&](const Vec2& q) {
        return Vec2(q.x(), dir * q.y());
    };
    std::vector<Vec2> path;
    for (const Vec2& q : run) {
        path.push_back(flipped(q));
    }
    // A limit at a step's own diameter leaves a stub down it.
    while (path.size() > 2 && (path.back() - path[path.size() - 2]).norm() < 1e-3) {
        path.pop_back();
    }
    const Vec2 out = (flipped(off) - path.back()).normalized();
    const bool along = std::abs(out.x()) > 0.5; // off a blind bore's bottom
    const auto square = [](const Vec2& t) {
        return Vec2(t.y(), -t.x());
    };
    const auto way = [&](std::size_t k) {
        return Vec2((path[k + 1] - path[k]).normalized());
    };
    const auto turn = [](const Vec2& a, const Vec2& b) {
        return std::atan2(a.x() * b.y() - a.y() * b.x(), a.dot(b));
    };
    // What an inside corner takes off the offset moves on either side of it.
    const auto taken = [&](const Vec2& a, const Vec2& b) {
        const double angle = turn(a, b);
        return angle < 0.0 ? rn * std::tan(std::min(-angle, 3.1) / 2.0) : 0.0;
    };
    const auto before = [&](std::size_t k) {
        return k > 0 ? taken(way(k - 1), way(k)) : 0.0;
    };
    constexpr double kTol = 1e-4;
    bool isShort = false;
    // Up a wall too low for the nose the lead-out goes on: the pass ends at its foot.
    while (path.size() > 2 && way(path.size() - 2).dot(out) > 1.0 - 1e-6) {
        const std::size_t k = path.size() - 2;
        if (before(k) <= (path[k + 1] - path[k]).norm() + kTol) {
            return std::nullopt;
        }
        path.pop_back();
        isShort = true;
    }
    const std::size_t last = path.size() - 2;
    const Vec2 end = path.back();
    const double atEnd = taken(way(last), out);
    isShort = isShort || atEnd > (flipped(off) - end).norm() + kTol ||
              before(last) + atEnd > (path[last + 1] - path[last]).norm() + kTol;
    if (!isShort) {
        return std::nullopt;
    }
    const auto ended = [&](const Vec2& centre) {
        const Vec2 tip(centre.x() - rn, centre.y() - rn);
        Vec2 to = tip + lead * out;
        to = along ? Vec2(std::max(to.x(), off.x()), to.y())
                   : Vec2(to.x(), std::max(to.y(), flipped(off).y()));
        std::vector<Vec2> back;
        for (const Vec2& q : path) {
            back.push_back(flipped(q));
        }
        return ShortEnd{std::move(back), flipped(tip), flipped(to)};
    };
    if (along) {
        return ended(end + rn * square(way(last))); // on the axis, as in the computer
    }
    // The nose's centre stops where the lead-out just clears the Z the pass ends at, or on the way
    // down to a limit where its tip is there.
    const bool down = atLimit && way(last).dot(out) < -1e-9;
    double stop = end.x();
    if (!down) {
        // A pass that stops with the stock, past the part's end: far enough to finish that too.
        for (std::size_t k = last + 1; k-- > 0;) {
            if (path[k].x() < partEnd - 1e-3) {
                continue;
            }
            // The part ends at this point, or on the way to the next: the pass goes on behind it.
            const bool here = path[k].x() < partEnd + 1e-3;
            if (here ? k > 0 : path[k + 1].x() < partEnd - 1e-3) {
                const double over = rn * square(way(here ? k - 1 : k)).x();
                const double needs = std::max((here ? path[k].x() : partEnd) + over - rn, zBack);
                // Behind a square end the pass goes on a hair past stock that ends with the part.
                const bool hair =
                    std::abs(over) < 1e-6 && end.x() > zBack + 1e-6 && end.x() > needs - 0.0225;
                stop = hair ? needs : std::min(stop, needs);
            }
            break;
        }
    }
    const auto left = [&](const Vec2& centre) {
        return down ? centre.y() - end.y() - rn : centre.x() - stop - rn;
    };
    const double step = 0.1 * rn; // the least length of the last move, for its direction
    const auto stopAt = [&](std::size_t k, const Vec2& point, const Vec2& t) {
        path.resize(k + 1);
        path.push_back(point);
        return ended(point + rn * square(t));
    };
    // Round the point `k`, at the direction between its two moves that ends there.
    const auto round = [&](std::size_t k) {
        const Vec2 v = path[k];
        const Vec2 t0 = way(k - 1);
        const double over = left(v + step * t0 + rn * square(t0));
        if (over <= 0.0) {
            const double from = left(v + rn * square(t0));
            const double s = from > over ? std::max(0.0, from / (from - over)) * step : 0.0;
            return stopAt(k - 1, v + s * t0, t0);
        }
        double lo = 0.0;
        double hi = turn(t0, way(k));
        for (int n = 0; n < 60; ++n) {
            const double mid = 0.5 * (lo + hi);
            const Vec2 t = Eigen::Rotation2Dd(mid) * t0;
            (left(v + step * t + rn * square(t)) > 0.0 ? lo : hi) = mid;
        }
        const Vec2 t = Eigen::Rotation2Dd(hi) * t0;
        return stopAt(k, v + step * t, t);
    };
    // From the end back to the last place the centre comes past it.
    for (std::size_t k = last + 1; k-- > 0;) {
        const Vec2 t = way(k);
        const Vec2 n = rn * square(t);
        const double length = (path[k + 1] - path[k]).norm();
        const double from = before(k);
        const double to = length - (k < last ? before(k + 1) : 0.0);
        if (to >= from) {
            const double a = left(path[k] + from * t + n);
            const double b = left(path[k] + to * t + n);
            // The same place as the start of the next point's round, which has to be in one of the
            // two whatever their roundings.
            if (a > 0.0 && b <= 1e-9) {
                const double s = from + (b > 0.0 ? 1.0 : a / (a - b)) * (to - from);
                if (s < step && k > 0 && from == 0.0) {
                    return round(k);
                }
                return s > 1e-3 ? std::optional(stopAt(k, path[k] + s * t, t)) : std::nullopt;
            }
        }
        if (k > 0 && from == 0.0 && left(path[k] + n) <= 0.0 &&
            left(path[k] + rn * square(way(k - 1))) > 0.0) {
            return round(k);
        }
    }
    return std::nullopt; // the whole pass is shorter than the nose, not along a bore's bottom
}

/// The radius a bore's lead-out from `e` ends at: `leaves`, or further in, clear of the bar behind
/// the part. `compensated`: the control still holds the nose a nose radius off that point.
double feedsInTo(const TurnGeometry& g, const tooling::TurningShape& shape, const Vec2& e,
                 double leaves, double gap, bool compensated) {
    const double nose = compensated ? shape.noseRadius : 0.0;
    const auto in = clearOfBarBehind(g, shape, e, leaves + nose, gap + nose);
    return in ? std::min(leaves, *in) : leaves;
}

/// One stretch of a profile between the limits: down on to it (up in a bore) from clear of the
/// stock left there, along it, and off again. `zBack`: how far back the pass may go.
void followRun(toolpath::PathBuilder& b, const Context& ctx, const TurnGeometry& g,
               const tooling::TurningShape& shape, bool od, const std::vector<Vec2>& run,
               const RunHeights& h, const TurnLimits& limits, double zBack, toolpath::Toolpath& tp,
               const std::optional<ComesInTo>& comesInTo = std::nullopt) {
    const auto [backmost, frontmost] = std::minmax_element(
        run.begin(), run.end(), [](const Vec2& p, const Vec2& q) { return p.x() < q.x(); });
    requireNoneOutside(g, limits, od, backmost->x(), comesInTo ? comesInTo->at.x() : frontmost->x(),
                       kLeastGap);
    const double dir = od ? 1.0 : -1.0;
    const LoopSet left = loopsOf(leftOf(g).empty() ? g.part : leftOf(g));
    const double front = boundsOf(leftOf(g).empty() ? g.part : leftOf(g)).max.x();
    double ahead = 0.0;
    for (const Vec2& q : shape.outline.discretize(1e-2)) {
        ahead = std::max(ahead, q.x());
    }
    // Along the bore inside the narrowest on the way.
    const auto way = [&](double z) {
        if (od || h.clearSet) {
            return h.clearRadius;
        }
        const double narrowest = lowestIn(left, z, std::max(front, z + 1e-3));
        return std::max(0.0, std::min(h.clearRadius, narrowest - h.gap));
    };
    const Vec2 s = comesInTo ? comesInTo->at : run.front();
    // Up a wall from its foot the front is open; otherwise straight down on to the start.
    const bool open = comesInTo ? comesInTo->upWall : dir * (run[1].y() - s.y()) > 1e-9;
    const double x = open ? s.x() + h.gap : s.x();
    const double z0 = x - reachBehind(shape) - 1e-3;
    const double z1 = x + ahead + 1e-3;
    const double off = s.y() + dir * h.gap;
    // Signed like the heights: out of the cut is up.
    const auto top = [&](const LoopSet& loops) {
        return std::max(dir * s.y(), od ? highestIn(loops, z0, z1) : -lowestIn(loops, z0, z1));
    };
    const auto shown = [](double r) {
        return shownDiameter(r);
    };
    Height feedAt = h.feed;
    feedAt.own = true;
    if (feedAt.from == TurnFrom::Part) {
        feedAt.at = dir * s.y() + feedAt.set;
    } else if (feedAt.from != TurnFrom::Value) {
        feedAt.at = top(loopsOf(stockOf(g, feedAt.from))) + feedAt.set;
    }
    sayInStock(feedAt, top(left), "Feed", shown, tp);
    const double in = way(x);
    const double from = dir * feedWithin(feedAt.at, dir * in, shown, tp);
    requireRoomForCompensation(tp, Vec2(x, from), s);
    b.rapid(at(std::max(h.clearZ, b.position().z()), od ? in : b.position().x()));
    b.rapid(at(std::max(h.clearZ, b.position().z()), in));
    b.rapid(at(x, in));
    b.rapid(at(x, from));
    if (!comesInTo && dir * (from - off) > 1e-9) {
        b.feed(at(x, off), FeedClass::LeadIn, ctx.feeds.lead);
    }
    Vec2 e = run.back();
    const auto offFrom = [&](const Vec2& last) {
        if (od) {
            return Vec2(last.x(),
                        std::max(last.y(), stockBehind(g, shape, last).value_or(last.y())) + h.gap);
        }
        // Off a bore's wall; off a blind one's bottom along the axis.
        return last.y() < h.gap ? Vec2(last.x() + h.gap, last.y())
                                : Vec2(last.x(), last.y() - h.gap);
    };
    Vec2 away = offFrom(e);
    const auto atLimit = [&](const std::optional<double>& limit) {
        return limit && std::abs(*limit - e.y()) < 1e-5; // withinLimits' tolerance, and more
    };
    std::optional<ShortEnd> ends;
    if (tp.compensation != toolpath::Compensation::None) {
        ends = shortEnd(run, away, h.gap, shape.noseRadius, dir,
                        atLimit(limits.inner) || atLimit(limits.outer), boundsOf(g.part).min.x(),
                        zBack);
    }
    if (ends) {
        e = ends->tip;
        away = od ? Vec2(e.x(), std::max(ends->off.y(), offFrom(e).y())) : ends->off;
    }
    if (!od && std::abs(away.x() - e.x()) < 1e-6) {
        away.y() = feedsInTo(g, shape, e, away.y(), h.gap,
                             tp.compensation != toolpath::Compensation::None && !ends);
    }
    const std::vector<Vec2>& pass = ends ? ends->run : run;
    b.feed(at(pass.front().x(), pass.front().y()), FeedClass::LeadIn, ctx.feeds.lead);
    for (std::size_t k = 1; k < pass.size(); ++k) {
        b.feed(at(pass[k].x(), pass[k].y()), FeedClass::Cut, ctx.feeds.cut);
    }
    b.feed(at(away.x(), away.y()), FeedClass::LeadOut, ctx.feeds.lead);
    if (ends) {
        b.endCompensation();
    }
    if (od) {
        b.rapid(at(e.x(), std::max(b.position().x(), h.clearRadius)));
        b.rapid(at(std::max(h.clearZ, e.x()), b.position().x()));
        return;
    }
    b.rapid(at(away.x(), std::min(away.y(), way(away.x()))));
    b.rapid(at(std::max(h.clearZ, away.x()), b.position().x()));
}

} // namespace

toolpath::Toolpath turnFace(const TurnGeometry& g, const TurnFaceParams& p, const Context& ctx) {
    requireInsert(ctx.tool, {tooling::ToolType::TurningInsert}, "facing");
    if (g.stock.empty() || g.part.empty()) {
        throw Error(ErrorCode::InvalidArgument, "facing needs the stock and the part");
    }
    if (const tooling::TurningShape shape = tooling::turningShape(ctx.tool);
        shape.leadAngle > kPi / 2.0 + 1e-9) {
        throw Error(ErrorCode::InvalidArgument,
                    fmt::format("facing needs a cutting edge angle of at least 90°: at the tool's "
                                "{:.1f}° its side edge would cut into the face",
                                radToDeg(kPi - shape.leadAngle)));
    }
    const geom2d::Aabb2 sb = boundsOf(g.stock), pb = boundsOf(g.part);
    // The heights read along Z.
    Height clearance =
        placed(p.common.clearanceFrom, startOf(g), p.common.clearance, p.common.clearance,
               sb.max.x(), [&](TurnFrom from) { return frontOf(g, from); });
    const double clear = clearance.gap;
    toolpath::Toolpath tp = beginTurning(ctx, "turn_face", p.common, sb, clear, 3);
    const double leftFront = boundsOf(leftOf(g)).max.x();
    sayInStock(clearance, leftFront, "Clearance", [&](double z) { return shownZ(g, z); }, tp);
    if (p.front && leftFront > *p.front + 0.01) {
        throw Error(ErrorCode::InvalidArgument,
                    fmt::format("stock sticks out in front of the Z front (Z{:.3f}, to Z{:.3f}): "
                                "machine it first, or move the Z front out",
                                *p.front, leftFront));
    }
    const double target = p.back.value_or(pb.max.x()) + p.stockToLeave;
    const auto levels =
        depthLevels(std::min(sb.max.x(), p.front.value_or(sb.max.x())), target, p.depthOfCut);
    if (levels.empty()) {
        tp.warnings.push_back("nothing to face: the stock front is at or behind the part's front");
        return tp;
    }
    const double rSafe = sb.max.y() + clear;
    const double bore = innerAt(loopsOf(g.stock), sb.max.x() - 1e-6);
    // The nose centre must cross the axis, or its arc leaves a small nub at the centre.
    const double rn = tooling::turningShape(ctx.tool).noseRadius;
    const double xEnd = bore > 1e-6 && bore < kInf ? bore - p.overshoot : -(p.overshoot + rn);
    toolpath::PathBuilder b(tp);
    b.rapid(at(clearance.at, rSafe));
    for (const double z : levels) {
        ctx.cancel.throwIfCancelled();
        b.rapid(at(z, rSafe));
        b.feed(at(z, xEnd), FeedClass::Cut, ctx.feeds.cut);
        b.feed(at(z + clear, xEnd), FeedClass::LeadOut, ctx.feeds.lead);
        b.rapid(at(z + clear, rSafe));
    }
    b.rapid(tp.start);
    return tp;
}

/// How far off the allowance a roughing pass is taken to run [mm], so that the last one, exactly
/// along it, is not stopped by it: well over the 5e-7 the outlines are exact to (#622).
constexpr double kOffAllowance = 1e-5;

toolpath::Toolpath turnRough(const TurnGeometry& g, const TurnRoughParams& p, const Context& ctx) {
    if (p.awayFromChuck) {
        TurnRoughParams q = p;
        q.awayFromChuck = false;
        q.zRange = mirrored(p.zRange);
        return mirrored(turnRough(mirrored(g), q, ctx));
    }
    requireInsert(ctx.tool, {tooling::ToolType::TurningInsert}, "rough turning");
    if (g.stock.empty() || g.part.empty()) {
        throw Error(ErrorCode::InvalidArgument, "rough turning needs the stock and the part");
    }
    if (p.depthOfCut <= 0.0) {
        throw Error(ErrorCode::InvalidArgument, "the depth of cut must be positive");
    }
    const bool od = p.side == TurningSide::Outside;
    const tooling::TurningShape shape = tooling::turningShape(ctx.tool, p.side);
    requireEndClearance(shape);
    const double rn = shape.noseRadius;
    const double dir = od ? 1.0 : -1.0; // retract direction in radius
    const geom2d::ClipOptions clip{1e-3};
    const geom2d::Aabb2 sb = boundsOf(g.stock), pb = boundsOf(g.part);
    const auto surface = [&](const Regions& stock) {
        return od ? boundsOf(stock).max.y()
                  : -innerAt(loopsOf(stock), boundsOf(stock).max.x() - 1e-6);
    };
    const auto base = [&](TurnFrom from) {
        if (from == TurnFrom::Part) {
            return od ? pb.max.y() : 0.0; // a bore's below, once it is known how deep this cuts
        }
        return surface(stockOf(g, from));
    };
    Height clearance = placed(p.common.clearanceFrom, startOf(g), p.common.clearance,
                              dir * p.common.clearance, surface(g.stock), base);
    Height feedAt = placed(p.common.feedFrom, startOf(g), p.common.feed, dir * p.common.feed,
                           surface(g.stock), base);
    toolpath::Toolpath tp =
        beginTurning(ctx, "turn_rough", p.common, sb, clearance.gap, od ? 3 : 2);

    const Regions body = movedProfile(g.part, p.side, 0.5 * p.stockToLeaveX, p.stockToLeaveZ);
    const Regions keepOut = geom2d::offset(body, rn, clip);
    const double fullBack = backOf(g, pb, p.backLimit, p.side, 0.0, tp);
    const bool fromHere = p.zRange && p.zRange->front;
    const bool toHere = p.zRange && p.zRange->back;
    const double rangeFront = fromHere ? std::min(pb.max.x(), *p.zRange->front) : pb.max.x();
    const double zBack =
        toHere ? (od ? std::max(g.backStop, *p.zRange->back) : *p.zRange->back) : fullBack;
    if (zBack >= rangeFront) {
        throw Error(ErrorCode::InvalidArgument,
                    fmt::format("the Z range from Z{:.3f} to Z{:.3f} holds none of the part",
                                g.zSign * rangeFront, g.zSign * zBack));
    }
    // Roughing does not face: material in front of the part's front face (plus allowance) is
    // left to facing.
    const double lowest = std::max(-1.0, p.limits.inner.value_or(-1.0));
    const double highest = std::min(sb.max.y() + 1.0, p.limits.outer.value_or(sb.max.y() + 1.0));
    if (highest <= lowest) {
        tp.warnings.push_back("no stock to remove between the limits");
        return tp;
    }
    sayClosed(g, p.side, p.stockToLeaveZ, zBack, rangeFront, p.limits, tp);
    const Regions window{
        {geom2d::Polyline::rectangle(Vec2(zBack, lowest), Vec2(rangeFront, highest)), {}}};
    const Regions material =
        geom2d::intersect(geom2d::subtract(geom2d::subtract(g.stock, body, clip),
                                           beyondEnvelope(body, p.side, zBack, pb.min.x(),
                                                          pb.max.x(), -1.0, sb.max.y() + 1.0),
                                           clip),
                          window, clip);
    if (material.empty()) {
        tp.warnings.push_back("no stock to remove outside the allowance");
        return tp;
    }
    // What the nose cannot get to on its way from the front (behind a collar its trailing edge
    // meets, in a corner its leading edge stops short of) stays: said where more than a pass.
    const Regions reached = noseReach(noseCentrePath(body, rn, shape.trailingAngle,
                                                     od ? std::max(zBack, g.backStop + rn) : zBack,
                                                     p.side, shape.leadAngle),
                                      rn, od, sb.max.y() + 1.0);
    for (const ThickPlace& left :
         thickPlaces(geom2d::subtract(material, reached, clip), p.depthOfCut)) {
        tp.warnings.push_back(fmt::format("the tool cannot reach the stock from Z{:.3f} to "
                                          "Z{:.3f}: up to {:.3f} mm of it is left there",
                                          g.zSign * left.bounds.max.x(),
                                          g.zSign * left.bounds.min.x(), left.thickness));
    }
    const geom2d::Aabb2 mb = boundsOf(material);
    const LoopSet keepLoops = loopsOf(keepOut);
    const LoopSet matLoops = loopsOf(material);
    const auto shownR = [](double r) {
        return shownDiameter(r);
    };
    const auto shownAlong = [&](double z) {
        return shownZ(g, z);
    };
    const Regions takenOff = geom2d::intersect(material, reached, clip);
    const double leftFront = boundsOf(leftOf(g)).max.x();
    // The narrowest of a bore as far in as this cuts, short of the bottom of a blind one.
    const auto narrowest = [&](const Regions& r) {
        const double deepest =
            (takenOff.empty() ? leftFront : boundsOf(takenOff).min.x()) + kLeastGap;
        return lowestIn(loopsOf(r), deepest, std::max(leftFront, deepest + kLeastGap));
    };
    if (!od && clearance.from == TurnFrom::Part) {
        clearance.at = p.common.clearance - narrowest(g.part);
    }
    if (!od && feedAt.from == TurnFrom::Part) {
        feedAt.at = p.common.feed - narrowest(g.part);
    }
    if (!takenOff.empty()) {
        requireNoneOutside(g, p.limits, od, boundsOf(takenOff).min.x(),
                           fromHere ? rangeFront : boundsOf(leftOf(g)).max.x(), kLeastGap);
    }
    // In front of the range, or of the stock: the rapids at zClear, the feeds from zFront.
    Height clearFront = inFront(clearance, p.common.clearance, g);
    sayInStock(clearFront, leftFront, "Clearance", shownAlong, tp);
    // A Value is a diameter: across it only.
    const double off = clearance.from == TurnFrom::Value ? clearance.gap : clearance.set;
    const double zClear = fromHere ? rangeFront + off : clearFront.at;
    if (fromHere && off < 0.0) {
        Height inRange = clearFront;
        inRange.at = zClear;
        sayRapidInStock(inRange, std::min(rangeFront, leftFront), "Clearance", shownAlong, tp);
    }
    double zFront = zClear;
    if (!p.across) {
        // Along Z only how far off counts, a diameter's too.
        Height feedFront = inFront(feedAt, p.common.feed, g);
        if (fromHere) {
            feedFront.at = rangeFront + feedAt.set;
            feedFront.own = true;
        } else if (feedAt.from == TurnFrom::Value) {
            feedFront.at += feedAt.set - feedAt.gap;
        }
        sayInStock(feedFront, fromHere ? rangeFront : leftFront, "Feed", shownAlong, tp);
        zFront = feedWithin(feedFront.at, zClear, shownAlong, tp);
    }

    std::vector<double> levels;
    double stockRadius = 0.0;
    if (od) {
        stockRadius = sb.max.y();
        levels = depthLevels(std::min(stockRadius, p.limits.outer.value_or(stockRadius)),
                             mb.min.y(), p.depthOfCut);
    } else {
        stockRadius = innerAt(loopsOf(g.stock), sb.max.x() - 1e-6);
        if (!(stockRadius > clearance.gap) || stockRadius == kInf) {
            throw Error(ErrorCode::InvalidArgument,
                        "inside roughing needs a bore in the stock (tube stock or drilling first)");
        }
        // Increasing radii from the bore out to the part (depthLevels works on descending values).
        for (const double v :
             depthLevels(-std::max(stockRadius, p.limits.inner.value_or(stockRadius)), -mb.max.y(),
                         p.depthOfCut)) {
            levels.push_back(-v);
        }
    }
    // In a bore, what is still there once this has cut: the tool crosses it on the way out.
    const auto stays = [&] {
        return p.across || takenOff.empty() ? leftOf(g)
                                            : geom2d::subtract(leftOf(g), takenOff, clip);
    };
    const double stands = od ? boundsOf(leftOf(g)).max.y() : -narrowest(stays());
    sayInStock(clearance, stands, "Clearance", shownR, tp);
    const double rClear = od ? clearance.at : std::max(0.0, -clearance.at);
    if (!od && !takenOff.empty() && (p.across || (p.profilePass && !p.limits.any())) &&
        insertMeets(stays(), shape.outline,
                    {{{zClear, rClear}, {boundsOf(takenOff).min.x() + kLeastGap, rClear}}},
                    zClear)) {
        sayRapidInStock(clearance, stands, "Clearance", shownR, tp); // crossed along the bore
    }
    // A leading edge ahead of the nose reaches a shoulder first: the passes end where it does.
    const std::vector<Vec2> edgeLimit =
        shape.leadAngle > kPi / 2.0 + 1e-9
            ? noseCentrePath(body, rn, degToRad(89.0), zBack, p.side, shape.leadAngle)
            : std::vector<Vec2>{};
    if (!p.across) {
        requireClearInFront(g, p.zRange, rangeFront, od ? mb.min.y() : mb.max.y(), clearance.gap,
                            od);
    }
    toolpath::PathBuilder b(tp);
    if (fromHere) {
        b.rapid(at(clearFront.at, rClear));
    }
    b.rapid(at(zClear, rClear));
    double previous = stockRadius;
    bool any = false;
    if (p.across) {
        if (shape.leadAngle > kPi / 2.0 + 1e-9) {
            throw Error(ErrorCode::InvalidArgument,
                        fmt::format("passes across Z need a cutting edge angle of at least 90°: "
                                    "at the tool's {:.1f}° its side edge would cut into the face",
                                    radToDeg(kPi - shape.leadAngle)));
        }
        // From the front back. Behind a part that stands higher further forward the tool cannot
        // come down: the passes stop where they stopped in front of it.
        double stopRadius = od ? -kInf : kInf;
        double from = mb.max.x();
        const LoopSet left = loopsOf(leftOf(g));
        for (const double z : depthLevels(mb.max.x(), mb.min.x(), p.depthOfCut)) {
            ctx.cancel.throwIfCancelled();
            const double centre = z + rn + kOffAllowance;
            for (const auto& [lo, hi] : scanLine(keepLoops, 0, centre)) {
                stopRadius = od ? std::max(stopRadius, hi - rn) : std::min(stopRadius, lo + rn);
            }
            const Regions band = geom2d::intersect(
                material,
                {{geom2d::Polyline::rectangle(Vec2(z, -1.0), Vec2(from, sb.max.y() + 1.0)), {}}},
                clip);
            const double before = std::exchange(from, z);
            if (band.empty()) {
                continue;
            }
            const geom2d::Aabb2 bb = boundsOf(band);
            // Off the stock there, or at the Feed's own diameter.
            const auto standing = [&](const LoopSet& loops) {
                return od ? highestIn(loops, z, before) : -lowestIn(loops, z, before);
            };
            Height feedHere = feedAt;
            if (feedAt.from == startOf(g)) {
                feedHere.at = (od ? bb.max.y() : -bb.min.y()) + p.common.feed;
            } else if (feedAt.from == TurnFrom::Remaining) {
                feedHere.at = standing(left) + p.common.feed;
            }
            sayInStock(feedHere, standing(left), "Feed", shownR, tp);
            // A bore may be narrower there than where the clearance is measured: from off that.
            const bool narrower = !od && !feedAt.own && !clearance.own;
            const double start =
                dir * (narrower ? feedHere.at : feedWithin(feedHere.at, dir * rClear, shownR, tp));
            const double end =
                od ? std::max(bb.min.y(), std::isfinite(stopRadius) ? stopRadius : bb.min.y())
                   : std::min(bb.max.y(), std::isfinite(stopRadius) ? stopRadius : bb.max.y());
            // The user's Feed may be deeper than the pass: the stock says whether there is one.
            const double above =
                feedHere.own ? dir * (od ? bb.max.y() : bb.min.y()) + feedAt.gap : dir * start;
            if (above - dir * end <= 0.0) {
                continue;
            }
            any = true;
            b.rapid(at(z, rClear));
            b.rapid(at(z, start));
            b.feed(at(z, end), FeedClass::Cut, ctx.feeds.cut);
            b.feed(at(z + p.retract, end + dir * p.retract), FeedClass::LeadOut, ctx.feeds.lead);
            b.rapid(at(z + p.retract, rClear));
        }
        levels.clear();
    }
    if (any && p.across) {
        b.rapid(at(zClear, rClear)); // past the steps in front of the last pass
    }
    for (const double x : levels) {
        ctx.cancel.throwIfCancelled();
        // Just off the allowance boundary, so a final pass exactly on it is not blocked.
        const double centre = x + dir * (rn + kOffAllowance);
        double zEnd = zBack;
        for (const auto& [lo, hi] : scanLine(keepLoops, 1, centre)) {
            if (hi - rn > zEnd) {
                zEnd = hi - rn; // the nose touches the allowance here
            }
        }
        if (const auto reach = firstReach(edgeLimit, centre, dir)) {
            zEnd = std::max(zEnd, *reach - rn);
        }
        zEnd = std::max(zEnd, zBack);
        if (zEnd >= sb.max.x() - 1e-6) {
            continue;
        }
        // Material between this pass and the previous one, ahead of the end point?
        bool cuts = false;
        for (const auto& [lo, hi] : scanLine(matLoops, 1, x + dir * 1e-6)) {
            cuts = cuts || (hi > zEnd + 1e-6);
        }
        for (const auto& [lo, hi] : scanLine(matLoops, 1, 0.5 * (x + previous))) {
            cuts = cuts || (hi > zEnd + 1e-6);
        }
        if (!cuts) {
            previous = x;
            continue;
        }
        // Stock an earlier setup cut may end sooner than the part stops the pass: no air cutting.
        const Regions band = geom2d::intersect(
            material,
            {{geom2d::Polyline::rectangle(Vec2(zBack - 1.0, std::min(x, previous)),
                                          Vec2(sb.max.x() + 1.0, std::max(x, previous))),
              {}}},
            clip);
        if (!band.empty()) {
            zEnd = std::max(zEnd, boundsOf(band).min.x() - feedAt.gap);
        }
        previous = x;
        any = true;
        b.rapid(at(zClear, x));
        b.rapid(at(zFront, x));
        b.feed(at(zEnd, x), FeedClass::Cut, ctx.feeds.cut);
        b.feed(at(zEnd + p.retract, x + dir * p.retract), FeedClass::LeadOut, ctx.feeds.lead);
        b.rapid(at(zClear, x + dir * p.retract));
    }
    if (!any) {
        tp.warnings.push_back("no rough pass reaches the stock");
    }
    // Profile pass along the allowance: removes the steps the level passes leave (at most one
    // depth of cut thick) so the finish pass meets a uniform allowance.
    if (p.profilePass) {
        std::vector<Vec2> centre = noseCentrePath(
            onBehind(body, p.side, pb.min.x(), zBack, rn, shape), rn, shape.trailingAngle,
            od ? std::max(zBack, g.backStop + rn) : zBack, p.side, shape.leadAngle);
        std::erase_if(centre, [](const Vec2& q) { return !std::isfinite(q.y()) || q.y() < -1e6; });
        // A Z back is the user's: the pass runs to it whatever stock is there. The full part stops
        // where the stock ends.
        if (fromHere) {
            centre = fromFront(std::move(centre), rangeFront + rn);
        }
        if (!toHere) {
            centre = trimmedToStock(std::move(centre), g, body,
                                    underSize(p.stockToLeaveX, p.stockToLeaveZ), rn);
        }
        std::vector<Vec2> prog;
        if (centre.size() >= 2) {
            for (const Vec2& c : centre) {
                prog.emplace_back(c.x() - rn, od ? c.y() - rn : c.y() + rn);
            }
            prog = simplify2(prog, 1e-4);
        }
        const double clear = feedAt.gap;
        if (p.limits.any()) {
            const double runGap = feedAt.from == TurnFrom::Value ? kLeastGap : clear;
            for (const std::vector<Vec2>& run : withinLimits(prog, p.limits)) {
                followRun(b, ctx, g, shape, od, run,
                          {rClear, zClear, runGap, feedAt, clearance.own}, p.limits, zBack, tp);
            }
        } else if (!prog.empty()) {
            const Vec2 s = prog.front();
            if (leftFront > s.x() + clear) {
                // What the passes leave of stock that sticks out in front of the part.
                std::vector<std::vector<Vec2>> cuts;
                Vec3 from = tp.start;
                for (const toolpath::Move& m : tp.moves) {
                    if (m.kind != toolpath::MoveKind::Rapid) {
                        cuts.push_back({{from.z(), from.x()}, {m.end.z(), m.end.x()}});
                    }
                    from = m.end;
                }
                const Regions still = geom2d::offset(
                    geom2d::subtract(leftOf(g), sweptBy(shape.outline, cuts), clip), -0.01, clip);
                const double in = s.y() + dir * clear;
                if (insertMeets(still, shape.outline, {{{zClear, in}, {s.x() + clear, in}}},
                                zClear)) {
                    Height start = feedAt;
                    start.at = s.x() + clear;
                    sayRapidInStock(start, leftFront, "Feed", shownAlong, tp);
                }
            }
            b.rapid(at(zClear, s.y() + dir * clear));
            b.rapid(at(s.x() + clear, s.y() + dir * clear));
            b.feed(at(s.x(), s.y()), FeedClass::LeadIn, ctx.feeds.lead);
            for (std::size_t k = 1; k < prog.size(); ++k) {
                b.feed(at(prog[k].x(), prog[k].y()), FeedClass::Cut, ctx.feeds.cut);
            }
            const Vec2 e = prog.back();
            if (const auto behind = od ? stockBehind(g, shape, e) : std::nullopt) {
                b.feed(at(e.x(), *behind + clear), FeedClass::LeadOut, ctx.feeds.lead);
            } else if (const auto in =
                           od ? std::nullopt
                              : clearOfBarBehind(g, shape, e, e.y() - p.retract, clear)) {
                // The way out's own radius when it is there but for the outline's rounding.
                const double to = *in < rClear + 0.01 ? std::min(rClear, *in) : *in;
                b.feed(at(e.x(), to), FeedClass::LeadOut, ctx.feeds.lead);
            } else {
                b.feed(at(e.x() + p.retract, std::max(e.y() + dir * p.retract, od ? e.y() : 0.0)),
                       FeedClass::LeadOut, ctx.feeds.lead);
            }
        }
    }
    // A bore can be narrower than the Clearance where the last pass ends (#642).
    const double way = od ? rClear : std::min(rClear, b.position().x());
    b.rapid(at(b.position().z(), way));
    b.rapid(at(zClear, way));
    b.rapid(at(zClear, rClear));
    if (fromHere) {
        b.rapid(at(clearFront.at, rClear));
    }
    b.rapid(tp.start);
    return tp;
}

/// The spring pass: all the moves of the finish once more. The tool goes straight back to where
/// they begin, or by the start point where it would meet stock on the way that the finish has left.
void cutAgain(toolpath::Toolpath& tp, const Regions& stock, const tooling::TurningShape& shape) {
    const std::vector<toolpath::Move> first = tp.moves;
    const auto place = [](const Vec3& tip) {
        return Vec2(tip.z(), tip.x());
    };
    const Vec3 from = first.back().end;
    const Vec3 to = first.front().end;
    const bool there = (from - to).norm() < 1e-9;
    const auto inTheWay = [&] {
        // Less all that the insert has gone through, where the control's compensation takes it.
        const toolpath::Toolpath gone = tp.compensation == toolpath::Compensation::None
                                            ? tp
                                            : toolpath::noseByControl(tp, shape.noseRadius);
        std::vector<std::vector<Vec2>> sweeps;
        Vec3 at = gone.start;
        for (const toolpath::Move& m : gone.moves) {
            sweeps.push_back({place(at), place(m.end)});
            at = m.end;
        }
        const Regions left = geom2d::subtract(
            stock, geom2d::unite(sweptBy(shape.outline, sweeps), {}, {1e-3}), {1e-3});
        return insertMeets(left, shape.outline, {{place(from), place(to)}}, kInf).has_value();
    };
    if (first.front().kind != toolpath::MoveKind::Rapid || (!there && inTheWay())) {
        // Written from where the finish ends: a new PathBuilder is at the start point already.
        if ((from - tp.start).norm() > 1e-9) {
            toolpath::Move home;
            home.kind = toolpath::MoveKind::Rapid;
            home.feedClass = FeedClass::Rapid;
            home.end = tp.start;
            tp.moves.push_back(home);
        }
        tp.moves.insert(tp.moves.end(), first.begin(), first.end());
        return;
    }
    tp.moves.insert(tp.moves.end(), first.begin() + (there ? 1 : 0), first.end());
}

namespace {

/// `body` (movedProfile) out to `front`, the part's: at its first diameter, for what Stock to leave
/// along Z took off its front.
Regions toFront(const Regions& body, double front, TurningSide side) {
    constexpr double kOverlap = 1e-4;
    const geom2d::Aabb2 bounds = boundsOf(body);
    if (body.empty() || bounds.max.x() > front - 1e-9) {
        return body;
    }
    const LoopSet loops = loopsOf(body);
    const double z = bounds.max.x() - 1e-6;
    const bool od = side == TurningSide::Outside;
    const double first = od ? outerAt(loops, z) : innerAt(loops, z);
    if (!std::isfinite(first) || first < kOverlap) {
        return body; // on the axis
    }
    const Vec2 a(bounds.max.x() - kOverlap, od ? 0.0 : first);
    const Vec2 b(front, od ? first : bounds.max.y());
    return geom2d::unite(body, {{geom2d::Polyline::rectangle(a, b), {}}}, {1e-3});
}

/// `pass`, inside, where the stock ended it (trimmedToStock) on the flat bottom of a blind bore or
/// in the corner up to it: on along `path`, the whole of it, to the center. What little is left
/// there is not to be taken for nothing. Not down to a deeper step, or down a drill point.
std::vector<Vec2> toBottomCenter(std::vector<Vec2> pass, const std::vector<Vec2>& path, double rn) {
    if (pass.empty() || path.empty() || path.back().y() > 1e-6) {
        return pass;
    }
    const double bottom = path.back().x();
    std::size_t k = path.size() - 1;
    while (k > 0 && std::abs(path[k - 1].x() - bottom) < 1e-4) {
        --k;
    }
    const double flat = path[k].y();
    if (flat < 0.5 * rn) {
        return pass; // the round at the point of a drill's cone
    }
    // A wall runs along Z, and a step turns back down: a corner, of any angle or size, only turns
    // toward the bottom.
    const Vec2 end = pass.back();
    const bool round = end.x() - bottom <= std::max(end.y() - flat, 0.0) + 0.5 * rn;
    double wall = 0.0;
    Vec2 from = end;
    Vec2 before = Vec2::Zero();
    for (std::size_t n = pass.size() - 1; n < path.size(); ++n) { // the end is on the way to that
        const Vec2 step = path[n] - from;
        if (step.norm() < 1e-4) {
            continue;
        }
        const Vec2 along = step.normalized();
        if (before.x() * along.y() - before.y() * along.x() < -0.02) {
            return pass;
        }
        wall += along.y() > -0.02 ? step.norm() : 0.0;
        if (!round && wall > 0.5 * rn) {
            return pass;
        }
        before = along;
        from = path[n];
    }
    return path;
}

} // namespace

toolpath::Toolpath turnFinish(const TurnGeometry& g, const TurnFinishParams& p,
                              const Context& ctx) {
    if (p.awayFromChuck) {
        TurnFinishParams q = p;
        q.awayFromChuck = false;
        q.zRange = mirrored(p.zRange);
        return mirrored(turnFinish(mirrored(g), q, ctx));
    }
    requireInsert(ctx.tool, {tooling::ToolType::TurningInsert}, "finish turning");
    if (g.part.empty()) {
        throw Error(ErrorCode::InvalidArgument, "finish turning needs the part");
    }
    const bool od = p.side == TurningSide::Outside;
    const tooling::TurningShape shape = tooling::turningShape(ctx.tool, p.side);
    requireEndClearance(shape);
    const double rn = shape.noseRadius;
    const double dir = od ? 1.0 : -1.0;
    const geom2d::Aabb2 sb = boundsOf(g.stock.empty() ? g.part : g.stock), pb = boundsOf(g.part);
    const Regions& leftStock = leftOf(g).empty() ? g.part : leftOf(g);
    // Outside the clearance is off the stock; a bore's off where the pass starts, known below.
    const auto across = [&](double bore) {
        const auto base = [&](TurnFrom from) {
            if (from == TurnFrom::Part) {
                return od ? pb.max.y() : -bore;
            }
            const Regions& stock = stockOf(g, from).empty() ? g.part : stockOf(g, from);
            return od ? boundsOf(stock).max.y()
                      : -innerAt(loopsOf(stock), boundsOf(stock).max.x() - 1e-6);
        };
        return std::pair(placed(p.common.clearanceFrom, od ? startOf(g) : TurnFrom::Part,
                                p.common.clearance, dir * p.common.clearance,
                                od ? sb.max.y() : -bore, base),
                         placed(p.common.feedFrom, TurnFrom::Part, p.common.feed,
                                dir * p.common.feed, od ? sb.max.y() : -bore, base));
    };
    toolpath::Toolpath tp =
        beginTurning(ctx, "turn_finish", p.common, sb, across(0.0).first.gap, od ? 3 : 2);
    const double fullBack = backOf(g, pb, p.backLimit, p.side, rn, tp);
    // In control the program is the profile: the control offsets the nose.
    const double offset = p.inControl ? 0.0 : rn;
    const bool fromHere = p.zRange && p.zRange->front;
    const bool toHere = p.zRange && p.zRange->back;
    const double rangeFront = fromHere ? std::min(pb.max.x(), *p.zRange->front) : pb.max.x();
    const double zBack = toHere ? (od ? std::max(g.backStop + rn, *p.zRange->back + offset)
                                      : *p.zRange->back + offset)
                                : fullBack;
    if (p.zRange && zBack >= rangeFront + offset) {
        throw Error(ErrorCode::InvalidArgument,
                    fmt::format("the Z range from Z{:.3f} to Z{:.3f} holds none of the part",
                                g.zSign * rangeFront, g.zSign * (zBack - offset)));
    }
    Regions body = movedProfile(g.part, p.side, 0.5 * p.stockToLeaveX, p.stockToLeaveZ);
    if (p.stockToLeaveZ < 0.0) {
        // There is still metal in front of the moved profile (#619).
        body = toFront(body, pb.max.x(), p.side);
    }
    body = onBehind(body, p.side, pb.min.x(), zBack, rn, shape);
    sayClosed(g, p.side, p.stockToLeaveZ, zBack - offset, rangeFront, p.limits, tp);
    std::vector<Vec2> centre =
        noseCentrePath(body, offset, shape.trailingAngle, zBack, p.side, shape.leadAngle);
    // Inside: only where there is a bore to run in.
    std::erase_if(centre, [&](const Vec2& q) { return !std::isfinite(q.y()) || q.y() < -1e6; });
    // A Z back is the user's: the pass runs to it whatever stock is there. The full part stops
    // where the stock ends.
    const auto passOf = [&](std::vector<Vec2> path) {
        if (fromHere) {
            path = fromFront(std::move(path), rangeFront + offset);
        }
        if (toHere) {
            return path;
        }
        std::vector<Vec2> pass =
            trimmedToStock(path, g, body, underSize(p.stockToLeaveX, p.stockToLeaveZ), rn);
        return od || p.limits.inner ? pass : toBottomCenter(std::move(pass), path, rn);
    };
    std::vector<Vec2> profile = std::move(centre);
    centre = passOf(profile);
    if (p.inControl && rn > 0.0 && profile.size() > 1) {
        // The control follows the program into corners the nose does not fit: only what it reaches.
        // Past the end too, for a corner the pass ends in.
        const double larger = 1.05 * rn;
        const auto pathOf = [&](double radius) {
            std::vector<Vec2> path = noseCentrePath(body, radius, shape.trailingAngle,
                                                    zBack - 4.0 * larger, p.side, shape.leadAngle);
            std::erase_if(path,
                          [](const Vec2& q) { return !std::isfinite(q.y()) || q.y() < -1e6; });
            return path;
        };
        // Without the points that repeat, as the program leaves them out.
        std::vector<Vec2> reached =
            withinReach(simplify2(pathOf(0.0), 1e-4), rn, pathOf(larger), larger, dir);
        if (od || profile.back().y() > 1e-6) { // on the axis they both end there
            reached = upTo(reached, profile.back());
        }
        std::vector<Vec2> pass = passOf(reached);
        // What changes outside the pass is not its own.
        if (!std::ranges::equal(
                simplify2(centre, 1e-4), simplify2(pass, 1e-4),
                [](const Vec2& a, const Vec2& b) { return (a - b).norm() < 1e-3; })) {
            profile = std::move(reached);
            centre = std::move(pass);
        }
    }
    if (centre.size() < 2) {
        tp.warnings.push_back("no profile to finish");
        return tp;
    }
    std::vector<Vec2> prog;
    for (const Vec2& c : centre) {
        prog.emplace_back(c.x() - offset, od ? c.y() - offset : c.y() + offset);
    }
    prog = simplify2(prog, 1e-4);
    auto [clearance, feedAt] = across(prog.front().y());
    Vec2 s = prog.front();
    const double inFrontOf = s.y();
    std::optional<ComesInTo> comesInTo;
    if (p.inControl && fromHere) {
        // The nose starts a nose radius in front of the range, as in the computer, clear of a
        // shoulder close to it (DL-0051). The rapids stay as they are without that.
        std::vector<Vec2> nose =
            noseCentrePath(body, rn, shape.trailingAngle, zBack + rn, p.side, shape.leadAngle);
        std::erase_if(nose, [&](const Vec2& q) { return !std::isfinite(q.y()) || q.y() < -1e6; });
        // A shoulder at the front is in front of it, its rounding aside.
        nose = fromFront(std::move(nose), rangeFront + rn + 1e-4);
        std::vector<Vec2> start;
        if (!nose.empty()) {
            const double least = nose.front().y();
            // Straight on from the front's own stretch where that is clear, or else on the profile
            // in front of it.
            const auto from = [&](const std::vector<Vec2>& along) {
                return controlStart(along, rangeFront + rn, s.x(), least, rn, dir);
            };
            start = from({prog[0], prog[1]});
            if (start.empty()) {
                start = simplify2(from(profile), 1e-4);
            }
            if (!start.empty()) {
                s.y() = dir * std::max(dir * s.y(), dir * least - rn);
            }
        }
        if (!start.empty() && (start.back() - prog.front()).norm() > 1e-6) {
            comesInTo = ComesInTo{s, dir * (prog[1].y() - prog.front().y()) > 1e-9};
            const Vec2 on = (prog[1] - start.back()).normalized();
            const Vec2 off = prog.front() - start.back();
            if (std::abs(on.x() * off.y() - on.y() * off.x()) < 1e-6) {
                prog.erase(prog.begin()); // straight on
            }
            prog.insert(prog.begin(), start.begin(), start.end());
        }
    }
    const double clear = clearance.gap;
    const double lead = feedAt.from == TurnFrom::Value ? kLeastGap : feedAt.gap;
    const auto shownR = [](double r) {
        return shownDiameter(r);
    };
    const auto shownAlong = [&](double z) {
        return shownZ(g, z);
    };
    const double leftFront = boundsOf(leftStock).max.x();
    const LoopSet leftLoops = loopsOf(leftStock);
    // In front of the part, off the stock there unless the clearance is measured from the part.
    Height clearFront = inFront(clearance, p.common.clearance, g);
    if (!od && !clearance.own) {
        clearFront.at = sb.max.x() + clear;
    }
    sayInStock(clearFront, leftFront, "Clearance", shownAlong, tp);
    // In a bore it is crossed in front of the pass, and between limits along it, short of the
    // bottom of a blind one.
    const double crossed = p.limits.any() ? std::min(prog.back().x() + kLeastGap, s.x()) : s.x();
    const double stands =
        od ? boundsOf(leftStock).max.y()
           : -lowestIn(leftLoops, crossed, std::max(leftFront, crossed + kLeastGap));
    sayInStock(clearance, stands, "Clearance", shownR, tp);
    const double rSafe = od ? clearance.at : std::max(0.0, -clearance.at);
    if (p.inControl) {
        // Towards the chuck the material is on the left of an outside pass in the lathe plane as
        // controls see it: the tool keeps right of it, and left of a bore's.
        tp.compensation = od ? toolpath::Compensation::Right : toolpath::Compensation::Left;
    }
    toolpath::PathBuilder b(tp);
    if (fromHere) {
        // Past whatever stands in front of the range, and down on to it from off the surface.
        requireClearInFront(g, p.zRange, s.x(), inFrontOf, std::max(clear, lead), od);
        b.rapid(at(clearFront.at, rSafe));
    }
    if (p.limits.any()) {
        const std::vector<std::vector<Vec2>> runs = withinLimits(prog, p.limits);
        if (runs.empty()) {
            tp.moves.clear();
            tp.warnings.push_back("no profile to finish between the limits");
            return tp;
        }
        for (const std::vector<Vec2>& run : runs) {
            followRun(b, ctx, g, shape, od, run,
                      {rSafe, clearFront.at, lead, feedAt, clearance.own}, p.limits, zBack, tp,
                      run.front() == prog.front() ? comesInTo : std::nullopt);
        }
        if (p.springPass) {
            cutAgain(tp, leftStock, shape);
        }
        b.rapid(tp.start);
        return tp;
    }
    // Where feeding starts: off the part's start, or further off where the Feed is measured from
    // stock standing there.
    const bool offPart = feedAt.from == TurnFrom::Part;
    const double near = offPart ? std::max(0.0, feedAt.set) : lead;
    double zFeed = s.x() + near;
    double rFeed = dir * s.y() + (fromHere || p.inControl ? near : 0.0);
    if (fromHere || feedAt.from == TurnFrom::Value) {
        // Down on to the start: off what stands there.
        const double z0 = (offPart ? zFeed : s.x()) - reachBehind(shape);
        const auto top = [&](const LoopSet& loops) {
            return std::max(dir * s.y(),
                            od ? highestIn(loops, z0, zFeed) : -lowestIn(loops, z0, zFeed));
        };
        if (offPart) {
            feedAt.at = dir * s.y() + feedAt.set;
        } else if (feedAt.from != TurnFrom::Value) {
            feedAt.at = top(loopsOf(stockOf(g, feedAt.from))) + feedAt.set;
        }
        if (!offPart || feedAt.set < kLeastGap) {
            feedAt.own = true;
            sayInStock(feedAt, top(leftLoops), "Feed", shownR, tp);
            rFeed = feedAt.at;
        }
        rFeed = feedWithin(rFeed, dir * rSafe, shownR, tp);
    } else if (!offPart) {
        zFeed = frontOf(g, feedAt.from) + feedAt.set;
    }
    if (!fromHere) {
        const bool close = feedAt.from != TurnFrom::Value && feedAt.set < kLeastGap;
        if (close || zFeed < s.x()) {
            // Closer than what earlier operations may have left on the face, or inside it.
            Height front{feedAt.from, zFeed, lead, feedAt.set, true};
            if (offPart) {
                front.at = s.x() + feedAt.set;
            }
            sayInStock(front, std::max(leftFront, s.x()), "Feed", shownAlong, tp);
            zFeed = front.at;
        }
        zFeed = feedWithin(zFeed, std::max(clearFront.at, s.x() + near), shownAlong, tp);
    }
    rFeed = std::min(rFeed, dir * rSafe);
    requireRoomForCompensation(tp, Vec2(zFeed, dir * rFeed), s);
    const Vec2 before = fromHere ? Vec2(clearFront.at, rSafe) : Vec2(tp.start.z(), tp.start.x());
    const auto meets = [&](const Vec2& from, const Vec2& to) {
        return insertMeets(leftStock, shape.outline, {{from, to}}, s.x()).has_value();
    };
    const bool along = meets(before, Vec2(zFeed, rSafe));
    const bool down = meets(Vec2(zFeed, rSafe), Vec2(zFeed, dir * rFeed));
    if (fromHere && along) {
        sayRapidInStock(clearance, stands, "Clearance", shownR, tp);
    }
    if (fromHere && down) {
        feedAt.at = rFeed;
        sayRapidInStock(feedAt,
                        od ? highestIn(leftLoops, zFeed, zFeed + 1e-3)
                           : -lowestIn(leftLoops, zFeed, zFeed + 1e-3),
                        "Feed", shownR, tp);
    }
    if (!fromHere && (along || down)) {
        feedAt.at = zFeed; // in front of the part: stock stands further out
        sayRapidInStock(feedAt, leftFront, "Feed", shownAlong, tp);
    }
    b.rapid(at(zFeed, rSafe));
    // Compensation comes on over a move across the radius too.
    b.rapid(at(zFeed, dir * rFeed));
    if (!comesInTo && (rFeed > dir * s.y() + lead + 1e-9 || zFeed > s.x() + lead + 1e-9)) {
        b.feed(at(s.x() + lead,
                  std::abs(dir * rFeed - s.y()) > lead ? s.y() + dir * lead : dir * rFeed),
               FeedClass::LeadIn, ctx.feeds.lead);
    }
    // Off the wall; off a blind bore's bottom, whose axis it ends on, along the axis instead.
    const auto offFrom = [&](const Vec2& e) {
        Vec2 to = !od && e.y() < lead ? Vec2(e.x() + lead, e.y()) : Vec2(e.x(), e.y() + dir * lead);
        // On the face of stock behind the end: up it, clear of that stock, before the rapid.
        if (const auto behind = od ? stockBehind(g, shape, e) : std::nullopt) {
            to.y() = std::max(to.y(), *behind + lead);
        }
        return to;
    };
    Vec2 off = offFrom(prog.back());
    std::optional<ShortEnd> ends;
    if (p.inControl) {
        ends = shortEnd(prog, off, lead, rn, dir, false, pb.min.x(), zBack);
    }
    if (ends) {
        off = od ? Vec2(ends->off.x(), std::max(ends->off.y(), offFrom(ends->tip).y())) : ends->off;
        prog = ends->run;
    }
    if (const Vec2 e = ends ? ends->tip : prog.back(); !od && std::abs(off.x() - e.x()) < 1e-6) {
        off.y() = feedsInTo(g, shape, e, off.y(), lead, p.inControl && !ends);
    }
    b.feed(at(prog.front().x(), prog.front().y()), FeedClass::LeadIn, ctx.feeds.lead);
    for (std::size_t k = 1; k < prog.size(); ++k) {
        b.feed(at(prog[k].x(), prog[k].y()), FeedClass::Cut, ctx.feeds.cut);
    }
    b.feed(at(off.x(), off.y()), FeedClass::LeadOut, ctx.feeds.lead);
    if (ends) {
        b.endCompensation();
    }
    if (od) {
        // Up to the safe radius unless the lead-out has already reached it.
        const double up = std::max(rSafe, off.y());
        if (up > off.y() + 1e-3) {
            b.rapid(at(off.x(), up));
        }
        b.rapid(at(clearFront.at, up));
    } else {
        // Out of the bore along Z, inside the narrowest of it and the stock on the way.
        double narrowest = lowestIn(loopsOf(g.part), off.x(), pb.max.x());
        if (!g.stock.empty()) {
            narrowest = std::min(narrowest, lowestIn(loopsOf(g.stock), off.x(), sb.max.x()));
        }
        // Down only when the way out is narrower than where the pass ends, by more than a rounding.
        const double out =
            narrowest - clear < off.y() - 1e-3 ? std::max(0.0, narrowest - clear) : off.y();
        if (out < off.y()) {
            b.rapid(at(off.x(), out));
        }
        b.rapid(at(clearFront.at, out));
    }
    if (p.springPass) {
        cutAgain(tp, leftStock, shape);
    }
    b.rapid(tp.start);
    return tp;
}

namespace {

/// Grooves in a front face: where the part's front, seen along Z, dips between higher faces on
/// both sides of the radius. The insert plunges along -Z, its programmed point on its inner corner.
toolpath::Toolpath faceGrooves(const TurnGeometry& g, const TurnGrooveParams& p,
                               const Context& ctx) {
    const tooling::TurningShape shape = tooling::turningShape(ctx.tool, TurningSide::Face);
    const double w = shape.width;
    const double across = 0.5 * p.stockToLeaveX; // on each wall
    const geom2d::Aabb2 sb = boundsOf(g.stock.empty() ? g.part : g.stock), pb = boundsOf(g.part);
    // The heights read along Z.
    const auto base = [&](TurnFrom from) {
        return frontOf(g, from);
    };
    Height clearance = placed(p.common.clearanceFrom, startOf(g), p.common.clearance,
                              p.common.clearance, sb.max.x(), base);
    Height feedAt =
        placed(p.common.feedFrom, startOf(g), p.common.feed, p.common.feed, sb.max.x(), base);
    toolpath::Toolpath tp = beginTurning(ctx, "turn_groove", p.common, sb, clearance.gap, 8);
    const LoopSet loops = loopsOf(g.part);
    // The part's front at a radius (-infinity off the part).
    const auto front = [&](double r) {
        const auto iv = scanLine(loops, 1, r);
        return iv.empty() ? -kInf : iv.back().second;
    };
    std::vector<double> radii{pb.min.y(), pb.max.y()};
    for (const auto& loop : loops.loops()) {
        for (const Vec2& q : loop) {
            radii.push_back(q.y());
        }
    }
    std::sort(radii.begin(), radii.end());
    radii.erase(std::unique(radii.begin(), radii.end(),
                            [](double a, double b) { return std::abs(a - b) < 1e-9; }),
                radii.end());
    std::vector<double> mids; // the middle of each span between radii
    for (std::size_t i = 0; i + 1 < radii.size(); ++i) {
        mids.push_back(0.5 * (radii[i] + radii[i + 1]));
    }
    std::vector<std::pair<double, double>> grooves; // (low r, high r)
    for (std::size_t i = 0; i < mids.size(); ++i) {
        double inward = -kInf, outward = -kInf;
        for (std::size_t k = 0; k < i; ++k) {
            inward = std::max(inward, front(mids[k]));
        }
        for (std::size_t k = i + 1; k < mids.size(); ++k) {
            outward = std::max(outward, front(mids[k]));
        }
        if (front(mids[i]) > -kInf && std::min(inward, outward) - front(mids[i]) > 0.01) {
            if (!grooves.empty() && std::abs(grooves.back().second - radii[i]) < 1e-9) {
                grooves.back().second = radii[i + 1];
            } else {
                grooves.emplace_back(radii[i], radii[i + 1]);
            }
        }
    }
    if (grooves.empty()) {
        tp.warnings.push_back("the part has no face grooves (dips in its front between higher "
                              "faces on both sides)");
        return tp;
    }
    const auto shown = [&](double z) {
        return shownZ(g, z);
    };
    const double leftFront = boundsOf(leftOf(g).empty() ? g.part : leftOf(g)).max.x();
    sayInStock(clearance, leftFront, "Clearance", shown, tp);
    sayInStock(feedAt, leftFront, "Feed", shown, tp);
    const double zSafe = clearance.at;
    const double zFeed = feedWithin(feedAt.at, zSafe, shown, tp);
    const double zFront = p.zRange ? p.zRange->front.value_or(kInf) : kInf;
    const double zBack = p.zRange ? p.zRange->back.value_or(-kInf) : -kInf;
    if (leftFront > zFront + 0.01) {
        throw Error(ErrorCode::InvalidArgument,
                    fmt::format("stock sticks out in front of the Z front (Z{:.3f}, to Z{:.3f}): "
                                "machine it first, or move the Z front out",
                                zFront, leftFront));
    }
    const double step = std::clamp(p.step.value_or(kGrooveStepShare * w), 0.1 * w, w);
    toolpath::PathBuilder b(tp);
    b.rapid(at(zSafe, tp.start.x()));
    bool any = false;
    for (const auto& [rl, rh] : grooves) {
        if (rh <= p.limits.inner.value_or(-kInf) + 1e-9 ||
            rl >= p.limits.outer.value_or(kInf) - 1e-9) {
            continue;
        }
        any = true;
        const double lo = std::max(rl + across, p.limits.inner.value_or(-kInf));
        const double hi = std::min(rh - across, p.limits.outer.value_or(kInf)) - w;
        if (hi < lo - 1e-9) {
            tp.warnings.push_back(fmt::format(
                "the face groove at radius {:.3f}{} is narrower than the insert ({:.3f} mm)", rl,
                rh - rl >= w - 1e-9 && across > 0.0 ? " less Stock to leave (Ø)" : "", w));
            continue;
        }
        std::vector<double> positions;
        for (double r = hi; r > lo + 1e-9; r -= step) {
            positions.push_back(r);
        }
        positions.push_back(lo);
        for (const double r : positions) {
            ctx.cancel.throwIfCancelled();
            // The highest within what is left on the walls of it, a crest's tip too.
            const double low = r - across;
            const double high = r + w + across;
            double floor = std::max(front(low + 1e-7), front(high - 1e-7));
            for (const double q : radii) {
                for (const double side : {q - 1e-7, q + 1e-7}) {
                    if (side > low && side < high) {
                        floor = std::max(floor, front(side));
                    }
                }
            }
            floor = std::max(floor + p.stockToLeaveZ, zBack);
            if (floor >= std::max(zFeed, leftFront)) {
                continue;
            }
            b.rapid(at(zSafe, r));
            b.rapid(at(zFeed, r));
            if (p.peck > 0.0) {
                for (double z = firstPeckFrom(zFeed, feedAt.gap, leftFront) - p.peck; z > floor;
                     z -= p.peck) {
                    b.feed(at(z, r), FeedClass::Cut, ctx.feeds.cut);
                    b.rapid(at(z + 0.5, r));
                    b.rapid(at(z + 0.05, r));
                }
            }
            b.feed(at(floor, r), FeedClass::Cut, ctx.feeds.cut);
            b.rapid(at(zSafe, r));
        }
    }
    if (!any) {
        tp.moves.clear();
        tp.warnings.push_back("no face grooves between the limits");
        return tp;
    }
    b.rapid(tp.start);
    return tp;
}

} // namespace

toolpath::Toolpath turnGroove(const TurnGeometry& g, const TurnGrooveParams& p,
                              const Context& ctx) {
    requireInsert(ctx.tool, {tooling::ToolType::GroovingInsert, tooling::ToolType::PartingInsert},
                  "grooving");
    if (g.part.empty()) {
        throw Error(ErrorCode::InvalidArgument, "grooving needs the part");
    }
    if (p.side == TurningSide::Face) {
        return faceGrooves(g, p, ctx);
    }
    // Radii signed so that "out of the cut" is up: the bore's as negatives.
    const bool od = p.side == TurningSide::Outside;
    const double dir = od ? 1.0 : -1.0;
    const tooling::TurningShape shape = tooling::turningShape(ctx.tool, p.side);
    const double w = shape.width;
    const double across = 0.5 * p.stockToLeaveX; // on the floor
    const geom2d::Aabb2 sb = boundsOf(g.stock.empty() ? g.part : g.stock), pb = boundsOf(g.part);
    const LoopSet loops = loopsOf(g.part);
    const Regions& leftStock = leftOf(g).empty() ? g.part : leftOf(g);
    const LoopSet leftLoops = loopsOf(leftStock);
    const auto breaks = breakpoints(loops, pb.min.x(), pb.max.x());
    auto envelope = [&](double z) {
        return od ? outerAt(loops, z) : -innerAt(loops, z);
    };
    // Recesses: where the part lies below what is visible from the front (running maximum).
    const auto visible = limitedEnvelope(envelope, breaks, 0.0);
    auto visibleAt = [&](double z) {
        double best = -kInf;
        for (const Vec2& q : visible) {
            if (q.x() >= z - 1e-9) {
                best = std::max(best, q.y());
            }
        }
        return best;
    };
    std::vector<std::pair<double, double>> grooves; // (low z, high z)
    for (std::size_t i = 0; i + 1 < breaks.size(); ++i) {
        const double mid = 0.5 * (breaks[i] + breaks[i + 1]);
        if (visibleAt(mid) - envelope(mid) > 0.01) {
            if (!grooves.empty() && std::abs(grooves.back().first - breaks[i]) < 1e-9) {
                grooves.back().first = breaks[i + 1];
            } else {
                grooves.emplace_back(breaks[i + 1], breaks[i]);
            }
        }
    }
    const bool hasGrooves = !grooves.empty();
    const double zFront = p.zRange ? p.zRange->front.value_or(kInf) : kInf;
    const double zBack = p.zRange ? p.zRange->back.value_or(-kInf) : -kInf;
    // How deep and from where the limits let it cut (signed).
    const double lowest = od ? p.limits.inner.value_or(-kInf) : -p.limits.outer.value_or(kInf);
    const double highest = od ? p.limits.outer.value_or(kInf) : -p.limits.inner.value_or(-kInf);
    // Those outside the limits are no concern of this: neither how far in it goes.
    std::erase_if(grooves, [&](const std::pair<double, double>& groove) {
        const auto& [zl, zh] = groove;
        if (zh <= zBack + 1e-9 || zl >= zFront - 1e-9) {
            return true;
        }
        double floor = kInf;
        for (std::size_t i = 0; i + 1 < breaks.size(); ++i) {
            const double mid = 0.5 * (breaks[i] + breaks[i + 1]);
            if (mid > zl && mid < zh) {
                floor = std::min({floor, envelope(mid), envelope(breaks[i] - 1e-7),
                                  envelope(breaks[i + 1] + 1e-7)});
            }
        }
        return floor + across >= highest - 1e-9;
    });
    // The surfaces the heights are measured from, a bore's the narrowest on the way in.
    const double deepest = grooves.empty() ? pb.min.x() : std::max(grooves.back().first, zBack);
    const auto narrowest = [&](const Regions& r) {
        const LoopSet l = loopsOf(r);
        return lowestIn(l, deepest, std::max(boundsOf(r).max.x(), deepest + 1e-3));
    };
    const auto base = [&](TurnFrom from) {
        const Regions& stock = stockOf(g, from).empty() ? g.part : stockOf(g, from);
        if (od) {
            return from == TurnFrom::Part ? pb.max.y() : boundsOf(stock).max.y();
        }
        const double part = narrowest(g.part);
        return -(from == TurnFrom::Part ? part : std::min(part, narrowest(stock)));
    };
    const double start = base(startOf(g));
    Height clearance = placed(p.common.clearanceFrom, startOf(g), p.common.clearance,
                              dir * p.common.clearance, start, base);
    const Height feedAt =
        placed(p.common.feedFrom, startOf(g), p.common.feed, dir * p.common.feed, start, base);
    toolpath::Toolpath tp =
        beginTurning(ctx, "turn_groove", p.common, sb, clearance.gap, od ? 3 : 2);
    if (grooves.empty()) {
        tp.warnings.push_back(
            hasGrooves
                ? "no grooves between the limits"
                : "the part has no grooves (recesses below the profile seen from the front)");
        return tp;
    }
    if (!od && (!(-start > clearance.gap) || !std::isfinite(start))) {
        throw Error(ErrorCode::InvalidArgument,
                    "inside grooving needs a bore in the stock (tube stock or drilling first)");
    }
    const auto shown = [](double r) {
        return shownDiameter(r);
    };
    // What is left there (signed like the radii).
    const auto leftTop = [&](double z0, double z1) {
        return od ? highestIn(leftLoops, z0, z1) : -lowestIn(leftLoops, z0, z1);
    };
    sayInStock(clearance,
               od ? boundsOf(leftStock).max.y()
                  : -std::min(narrowest(g.part), narrowest(leftStock)),
               "Clearance", shown, tp);
    const double rSafe = od ? clearance.at : std::min(0.0, clearance.at); // signed
    const double step = std::clamp(p.step.value_or(kGrooveStepShare * w), 0.1 * w, w);
    // Where feeding starts over stock standing up to `top`: measured from the remaining stock, each
    // plunge's own.
    const auto feedOver = [&](double top) {
        Height h = feedAt;
        if (feedAt.from == TurnFrom::Remaining) {
            h.at = top + p.common.feed;
        }
        sayInStock(h, top, "Feed", shown, tp);
        return feedWithin(h.at, rSafe, shown, tp);
    };
    const double zClear = pb.max.x() + clearance.gap;
    if (!od && insertMeets(leftStock, shape.outline,
                           {{{tp.start.z(), tp.start.x()}, {zClear, dir * rSafe}}}, zClear)) {
        Height front = clearance;
        front.at = zClear;
        sayRapidInStock(
            front, boundsOf(leftStock).max.x(), "Clearance", [&](double z) { return shownZ(g, z); },
            tp);
    }
    bool any = false;
    toolpath::PathBuilder b(tp);
    b.rapid(at(zClear, dir * rSafe));
    for (const auto& [zl, zh] : grooves) {
        if (zh <= zBack + 1e-9 || zl >= zFront - 1e-9) {
            continue;
        }
        const double lo = std::max(zl + p.stockToLeaveZ, zBack);
        const double hi = std::min(zh - p.stockToLeaveZ, zFront) - w;
        if (hi < lo - 1e-9) {
            any = true;
            tp.warnings.push_back(fmt::format(
                "the groove at Z{:.3f}{} is narrower than the insert ({:.3f} mm)", zh,
                zh - zl >= w - 1e-9 && p.stockToLeaveZ > 0.0 ? " less Stock to leave (Z)" : "", w));
            continue;
        }
        std::vector<double> positions;
        for (double z = hi; z > lo + 1e-9; z -= step) {
            positions.push_back(z);
        }
        positions.push_back(lo);
        std::vector<double> floors;
        for (const double z : positions) {
            // The highest within what is left on the walls of it.
            const double low = z - p.stockToLeaveZ;
            const double high = z + w + p.stockToLeaveZ;
            double floor = std::max(envelope(low + 1e-7), envelope(high - 1e-7));
            for (const double q : breaks) {
                if (q > low && q < high) {
                    floor = std::max({floor, envelope(q + 1e-7), envelope(q - 1e-7)});
                }
            }
            floors.push_back(std::max(floor + across, lowest));
        }
        if (*std::min_element(floors.begin(), floors.end()) >= highest - 1e-9) {
            continue; // the groove is outside the limits
        }
        any = true;
        requireNoneOutside(g, p.limits, od, lo, hi + w, 0.0);
        // Along the groove clear of the stock over all of it, down to each plunge's own.
        const double top =
            std::max(leftTop(lo, hi + w), *std::max_element(floors.begin(), floors.end()));
        const double feedFrom = feedOver(top);
        const double travel =
            feedFrom < top ? std::max(feedFrom, std::min(rSafe, top + kLeastGap)) : feedFrom;
        b.rapid(at(positions.front(), dir * rSafe));
        for (std::size_t k = 0; k < positions.size(); ++k) {
            ctx.cancel.throwIfCancelled();
            const double z = positions[k];
            const double floor = floors[k];
            if (floor >= highest - 1e-9) {
                continue;
            }
            const double from = std::min(travel, feedOver(std::max(leftTop(z, z + w), floor)));
            b.rapid(at(z, dir * travel));
            b.rapid(at(z, dir * from));
            if (p.peck > 0.0) {
                const double entry = firstPeckFrom(from, feedAt.gap, leftTop(z, z + w));
                for (double r = entry - p.peck; r > floor; r -= p.peck) {
                    b.feed(at(z, dir * r), FeedClass::Cut, ctx.feeds.cut);
                    b.rapid(at(z, dir * (r + 0.5)));
                    b.rapid(at(z, dir * (r + 0.05)));
                }
            }
            b.feed(at(z, dir * floor), FeedClass::Cut, ctx.feeds.cut);
            b.rapid(at(z, dir * travel));
        }
        b.rapid(at(positions.back(), dir * rSafe));
    }
    if (!any) {
        tp.moves.clear();
        tp.warnings.push_back("no grooves between the limits");
        return tp;
    }
    if (!od) {
        b.rapid(at(zClear, dir * rSafe)); // out of the bore along Z first
    }
    b.rapid(tp.start);
    return tp;
}

namespace {

/// A thread's radial depth: as set, or 0.6134 x pitch outside and 0.5413 x pitch inside.
double threadDepth(const TurnThreadParams& p, double pitch) {
    return p.depth > 0.0 ? p.depth : (p.side == TurningSide::Outside ? 0.6134 : 0.5413) * pitch;
}

/// Where the thread's cut starts on `part`: the major radius outside, the minor inside. Throws
/// when the part has no diameter there and the Major diameter is 0.
double threadCrest(const Regions& part, const TurnThreadParams& p, double depth) {
    const bool od = p.side == TurningSide::Outside;
    const double zFront = boundsOf(part).max.x() - p.startOffset;
    const LoopSet loops = loopsOf(part);
    const double crest = [&] {
        const double z = zFront - 1e-6;
        if (od) {
            return p.majorDiameter > 0.0 ? p.majorDiameter / 2.0 : outerAt(loops, z);
        }
        return p.majorDiameter > 0.0 ? p.majorDiameter / 2.0 - depth : innerAt(loops, z);
    }();
    if (!(crest > 0.0) || !std::isfinite(crest)) {
        throw Error(ErrorCode::InvalidArgument,
                    od ? "no part diameter at the thread start; set the major diameter"
                       : "no bore at the thread start; set the major diameter");
    }
    return crest;
}

/// The convex hull of `pts`, counter-clockwise.
std::vector<Vec2> hullOf(std::vector<Vec2> pts) {
    std::sort(pts.begin(), pts.end(), [](const Vec2& a, const Vec2& b) {
        return a.x() < b.x() || (a.x() == b.x() && a.y() < b.y());
    });
    pts.erase(std::unique(pts.begin(), pts.end()), pts.end());
    if (pts.size() < 3) {
        return pts;
    }
    const auto cross = [](const Vec2& o, const Vec2& a, const Vec2& b) {
        return (a.x() - o.x()) * (b.y() - o.y()) - (a.y() - o.y()) * (b.x() - o.x());
    };
    std::vector<Vec2> h(2 * pts.size());
    std::size_t k = 0;
    for (std::size_t i = 0; i < pts.size(); ++i) {
        while (k >= 2 && cross(h[k - 2], h[k - 1], pts[i]) <= 0.0) {
            --k;
        }
        h[k++] = pts[i];
    }
    for (std::size_t i = pts.size() - 1, t = k + 1; i > 0; --i) {
        while (k >= t && cross(h[k - 2], h[k - 1], pts[i - 1]) <= 0.0) {
            --k;
        }
        h[k++] = pts[i - 1];
    }
    h.resize(k - 1);
    return h;
}

/// What an insert of `outline` covers, its nose moved straight between the places of each of
/// `sweeps`.
Regions sweptBy(const geom2d::Polyline& outline, const std::vector<std::vector<Vec2>>& sweeps) {
    const std::vector<Vec2> shape = outline.discretize(1e-3);
    Regions swept;
    for (const std::vector<Vec2>& places : sweeps) {
        std::vector<Vec2> pts;
        for (const Vec2& at : places) {
            for (const Vec2& q : shape) {
                pts.push_back(at + q);
            }
        }
        std::vector<Vec2> hull = hullOf(std::move(pts));
        if (hull.size() >= 3) {
            swept.push_back({geom2d::Polyline::fromPoints(hull, true), {}});
        }
    }
    return swept;
}

/// Where an insert of `outline`, moved like that, first meets `obstacles`: the Z of the obstacle
/// it meets nearest to `from` along Z.
std::optional<double> insertMeets(const Regions& obstacles, const geom2d::Polyline& outline,
                                  const std::vector<std::vector<Vec2>>& sweeps, double from) {
    if (obstacles.empty()) {
        return std::nullopt;
    }
    const geom2d::ClipOptions clip{1e-3};
    const Regions swept = sweptBy(outline, sweeps);
    std::optional<double> nearest;
    for (const geom2d::Region& r : obstacles) {
        // Touching is not meeting: the insert may run up to a face.
        if (geom2d::intersect(geom2d::offset(Regions{r}, -1e-3, clip), swept, clip).empty()) {
            continue;
        }
        const geom2d::Aabb2 b = r.bounds();
        const double z = std::clamp(from, b.min.x(), b.max.x());
        if (!nearest || std::abs(z - from) < std::abs(*nearest - from)) {
            nearest = z;
        }
    }
    return nearest;
}

} // namespace

double threadMajorDiameter(const Regions& part, const TurnThreadParams& p, double insertPitch) {
    if (p.majorDiameter > 0.0) {
        return p.majorDiameter;
    }
    if (part.empty()) {
        throw Error(ErrorCode::InvalidArgument, "threading needs the part");
    }
    const double pitch = p.pitch > 0.0 ? p.pitch : insertPitch;
    const bool od = p.side == TurningSide::Outside;
    if (!od && p.depth <= 0.0 && pitch <= 0.0) {
        throw Error(ErrorCode::InvalidArgument, "set the thread pitch (operation or insert)");
    }
    const double depth = threadDepth(p, pitch);
    const double crest = threadCrest(part, p, depth);
    return 2.0 * (od ? crest : crest + depth);
}

geom2d::Regions threadOverrun(const Regions& part, const TurnThreadParams& p, double insertPitch) {
    if (part.empty()) {
        throw Error(ErrorCode::InvalidArgument, "threading needs the part");
    }
    const double pitch = p.pitch > 0.0 ? p.pitch : insertPitch;
    const bool od = p.side == TurningSide::Outside;
    const double depth = threadDepth(p, pitch);
    const geom2d::Aabb2 pb = boundsOf(part);
    const double zFront = pb.max.x() - p.startOffset;
    const LoopSet loops = loopsOf(part);
    const double crest = threadCrest(part, p, depth);
    const double there = od ? outerAt(loops, zFront - 1e-6) : innerAt(loops, zFront - 1e-6);
    const double rim =
        std::isfinite(there) ? (od ? std::max(crest, there) : std::min(crest, there)) : crest;
    // The thread's diameter, tapered as it is cut, a little past it, over all of the part.
    constexpr double kTol = 1e-3;
    const double slope = p.length > 0.0 ? p.taper / p.length : 0.0;
    const double z0 = pb.min.x() - 1.0, z1 = pb.max.x() + 1.0;
    const auto line = [&](double z) {
        return rim + slope * (zFront - z) + (od ? kTol : -kTol);
    };
    const double outer = od ? pb.max.y() + 1.0 : 0.0;
    const Regions beyond{
        {geom2d::Polyline::fromPoints(
             od ? std::vector<Vec2>{{z0, line(z0)}, {z1, line(z1)}, {z1, outer}, {z0, outer}}
                : std::vector<Vec2>{{z0, outer}, {z1, outer}, {z1, line(z1)}, {z0, line(z0)}},
             true),
         {}}};
    Regions slabs;
    for (const geom2d::Region& r : geom2d::intersect(part, beyond)) {
        const geom2d::Aabb2 b = r.bounds();
        slabs.push_back({geom2d::Polyline::rectangle(Vec2(b.min.x(), pb.min.y() - 1.0),
                                                     Vec2(b.max.x(), pb.max.y() + 1.0)),
                         {}});
    }
    return slabs.empty() ? Regions{} : geom2d::intersect(part, slabs);
}

toolpath::Toolpath turnThread(const TurnGeometry& g, const TurnThreadParams& p,
                              const Context& ctx) {
    requireInsert(ctx.tool, {tooling::ToolType::ThreadingInsert}, "threading");
    if (g.part.empty()) {
        throw Error(ErrorCode::InvalidArgument, "threading needs the part");
    }
    const double pitch = p.pitch > 0.0 ? p.pitch : ctx.tool.insert.threadPitch;
    if (pitch <= 0.0) {
        throw Error(ErrorCode::InvalidArgument, "set the thread pitch (operation or insert)");
    }
    if (p.length <= 0.0 || p.passes < 1) {
        throw Error(ErrorCode::InvalidArgument, "the thread needs a length and at least one pass");
    }
    if (p.starts < 1) {
        throw Error(ErrorCode::InvalidArgument, "a thread needs at least one start");
    }
    const bool od = p.side == TurningSide::Outside;
    const double dir = od ? 1.0 : -1.0; // radial direction out of the cut
    const geom2d::Aabb2 pb = boundsOf(g.part);
    const LoopSet loops = loopsOf(g.part);
    const double zFront = pb.max.x() - p.startOffset; // the thread's end nearest the front
    const double zBack = zFront - p.length;
    // Crest: where the cut starts, the major outside and the minor inside. Depth: towards the part.
    const double depth = threadDepth(p, pitch);
    const double crest = threadCrest(g.part, p, depth);
    const double gap = p.common.clearance > 0.0 && p.common.clearanceFrom != TurnFrom::Value
                           ? p.common.clearance
                           : kLeastGap;
    if (!od && !g.stock.empty()) {
        const double bore = innerAt(loopsOf(g.stock), boundsOf(g.stock).max.x() - 1e-6);
        if (!(bore > gap) || bore == kInf) {
            throw Error(
                ErrorCode::InvalidArgument,
                "inside threading needs a bore in the stock (tube stock or drilling first)");
        }
    }
    const double leadIn = p.leadIn > 0.0 ? p.leadIn : 3.0 * pitch * p.starts;
    TurnCommon common = p.common;
    common.surfaceSpeed = 0.0; // threads need a constant spindle speed
    geom2d::Aabb2 around = pb;
    if (common.clearanceFrom && *common.clearanceFrom != (od ? startOf(g) : TurnFrom::Part) &&
        !leftOf(g).empty()) {
        around.extend(boundsOf(leftOf(g))); // the clearance no longer says where the stock ends
    }
    toolpath::Toolpath tp = beginTurning(ctx, "turn_thread", common, around, gap, od ? 3 : 2);
    // The cut runs from `from` to `to`, with its run-up beyond `from`: right hand towards the
    // chuck, left hand away from it.
    const double from = p.leftHand ? zBack : zFront;
    const double to = p.leftHand ? zFront : zBack;
    const double along = p.leftHand ? -1.0 : 1.0; // from the cut towards its run-up
    const double slope = p.taper / p.length;      // radius per mm from the front to the back
    const auto taperAt = [&](double z) {
        return slope * (zFront - z);
    };
    bool crosses = false;
    // The run-up must be in air, which is above the cut's floor outside and below it inside.
    for (const double z :
         {from + along * 0.25 * leadIn, from + along * 0.5 * leadIn, from + along * leadIn}) {
        const double there = od ? outerAt(loops, z) : innerAt(loops, z);
        const double floor = crest - dir * depth + taperAt(z);
        if (std::isfinite(there) && dir * (there - floor) > 1e-3) {
            tp.warnings.push_back(p.leftHand
                                      ? "the thread run-up crosses material: a left-hand thread "
                                        "needs a relief groove behind it"
                                      : "the thread run-up crosses material: start the thread at "
                                        "the front or after a relief groove");
            crosses = true;
            break;
        }
    }
    // The cut must stay on the diameter it is cut on (#390).
    double into = kInf; // how far along the cut, from its start, it first meets the part
    for (const geom2d::Region& r : threadOverrun(g.part, p, ctx.tool.insert.threadPitch)) {
        const geom2d::Aabb2 b = r.bounds();
        if (b.max.x() > zBack + 1e-3 && b.min.x() < zFront - 1e-3) {
            into = std::min(into, p.leftHand ? std::max(b.min.x(), zBack) - zBack
                                             : zFront - std::min(b.max.x(), zFront));
        }
    }
    if (into < kInf) {
        tp.warnings.push_back(fmt::format("the thread runs past the diameter it is cut on into "
                                          "the part at Z{:.3f}",
                                          p.leftHand ? zBack + into : zFront - into));
    }
    // Clear of the crest all along, tapered or not, and of the stock outside.
    const double zRun = from + along * leadIn;
    const double crestTop = od ? std::max(crest + taperAt(zRun), crest + taperAt(to))
                               : -std::min(crest + taperAt(zRun), crest + taperAt(to));
    // What stands from the thread to the front.
    const auto standing = [&](const Regions& r) {
        if (r.empty()) {
            return crestTop;
        }
        const double top = od ? boundsOf(r).max.y()
                              : -lowestIn(loopsOf(r), std::min(to, zRun),
                                          std::max({to, zRun, boundsOf(r).max.x()}));
        return std::max(crestTop, top);
    };
    Height clearance =
        placed(p.common.clearanceFrom, od ? startOf(g) : TurnFrom::Part, p.common.clearance,
               dir * p.common.clearance, standing(g.stock), [&](TurnFrom ref) {
                   if (ref == TurnFrom::Part) {
                       return od ? std::max(crestTop, pb.max.y()) : crestTop;
                   }
                   return standing(stockOf(g, ref));
               });
    const auto shownR = [](double r) {
        return shownDiameter(r);
    };
    sayInStock(clearance, standing(leftOf(g)), "Clearance", shownR, tp);
    const double rSafe = od ? clearance.at : std::max(0.0, -clearance.at);
    if (!od && insertMeets(leftOf(g), tooling::turningShape(ctx.tool, p.side).outline,
                           {{{tp.start.z(), tp.start.x()}, {zRun, rSafe}},
                            {{zRun, rSafe}, {to + along * kLeastGap, rSafe}}},
                           zRun)) {
        sayRapidInStock(clearance, standing(leftOf(g)), "Clearance", shownR, tp);
    }
    if (!crosses) {
        std::vector<std::vector<Vec2>> ways; // down to each start's run-up
        for (int start = 0; start < p.starts; ++start) {
            const double z = zRun + along * pitch * start;
            ways.push_back({{z, rSafe}, {z, crest - dir * depth + taperAt(z)}});
        }
        if (!od) {
            ways.push_back({{tp.start.z(), tp.start.x()}, {zRun, rSafe}});
        }
        const geom2d::Polyline outline = tooling::turningShape(ctx.tool, p.side).outline;
        if (insertMeets(leftOf(g), outline, ways, zRun)) {
            const double leftFront = boundsOf(leftOf(g)).max.x();
            const LoopSet left = loopsOf(leftOf(g));
            const double z0 = std::min(zRun, zRun + along * pitch * (p.starts - 1)) - pitch;
            const double z1 = std::max(zRun, zRun + along * pitch * (p.starts - 1)) + pitch;
            tp.warnings.push_back(fmt::format(
                "the run-up at {} goes through the stock, which sticks out to {}", shownZ(g, zRun),
                zRun > pb.max.x() ? shownZ(g, leftFront)
                                  : shownR(od ? highestIn(left, z0, z1) : lowestIn(left, z0, z1))));
        }
    }
    if (into == kInf) {
        // The nose path may stop short while the insert does not: its flanks widen away from the
        // nose, along the cut and on the way out of it at its end (#390).
        const Regions overrun = threadOverrun(g.part, p, ctx.tool.insert.threadPitch);
        if (const auto z = insertMeets(overrun, tooling::turningShape(ctx.tool, p.side).outline,
                                       {{{from, crest + taperAt(from)},
                                         {from, crest - dir * depth + taperAt(from)},
                                         {to, crest + taperAt(to)},
                                         {to, crest - dir * depth + taperAt(to)}},
                                        {{to, crest - dir * depth + taperAt(to)}, {to, rSafe}}},
                                       from)) {
            tp.warnings.push_back(
                fmt::format("the threading insert's flank runs into the part at Z{:.3f}", *z));
        }
    }
    const double lead = pitch * p.starts;
    const double feed = lead * ctx.feeds.spindle;
    toolpath::PathBuilder b(tp);
    b.rapid(at(zRun, rSafe));
    for (int start = 0; start < p.starts; ++start) {
        // Each start begins a pitch further along, so the helices lie a pitch apart.
        const double shift = along * pitch * start;
        for (int k = 1; k <= p.passes + std::max(0, p.springPasses); ++k) {
            ctx.cancel.throwIfCancelled();
            const double d = depth * std::sqrt(std::min(1.0, static_cast<double>(k) / p.passes));
            const double z0 = zRun + shift;
            b.rapid(at(z0, rSafe));
            b.rapid(at(z0, crest - dir * d + taperAt(z0)));
            b.thread(at(to, crest - dir * d + taperAt(to)), lead, feed);
            b.rapid(at(to, rSafe));
            b.rapid(at(z0, rSafe));
        }
    }
    b.rapid(tp.start);
    return tp;
}

toolpath::Toolpath turnPartOff(const TurnGeometry& g, const TurnPartOffParams& p,
                               const Context& ctx) {
    requireInsert(ctx.tool, {tooling::ToolType::PartingInsert, tooling::ToolType::GroovingInsert},
                  "parting off");
    if (g.part.empty()) {
        throw Error(ErrorCode::InvalidArgument, "parting off needs the part");
    }
    const tooling::TurningShape shape = tooling::turningShape(ctx.tool);
    const geom2d::Aabb2 sb = boundsOf(g.stock.empty() ? g.part : g.stock), pb = boundsOf(g.part);
    const double zRef =
        pb.min.x() - p.zOffset - shape.width; // left corner; the right face cuts the part
    const Regions& leftStock = leftOf(g).empty() ? g.part : leftOf(g);
    const double there = highestIn(loopsOf(leftStock), zRef, zRef + shape.width);
    const auto base = [&](TurnFrom from) {
        const Regions& stock = stockOf(g, from).empty() ? g.part : stockOf(g, from);
        return from == TurnFrom::Part ? pb.max.y() : boundsOf(stock).max.y();
    };
    Height clearance = placed(p.common.clearanceFrom, startOf(g), p.common.clearance,
                              p.common.clearance, sb.max.y(), base);
    Height feedAt =
        placed(p.common.feedFrom, startOf(g), p.common.feed, p.common.feed, sb.max.y(), base);
    if (feedAt.from == TurnFrom::Remaining && std::isfinite(there)) {
        feedAt.at = there + p.common.feed; // what stands where it cuts
    }
    toolpath::Toolpath tp = beginTurning(ctx, "turn_partoff", p.common, sb, clearance.gap, 3);
    const auto shown = [](double r) {
        return shownDiameter(r);
    };
    sayInStock(clearance, boundsOf(leftStock).max.y(), "Clearance", shown, tp);
    sayInStock(feedAt, there, "Feed", shown, tp);
    const double rSafe = clearance.at;
    const double rFeed = feedWithin(feedAt.at, rSafe, shown, tp);
    const double slowFrom = p.xEnd + std::max(0.0, p.slowDistance);
    if (slowFrom > p.xEnd && ctx.feeds.partOffEnd <= 0.0) {
        throw Error(ErrorCode::InvalidArgument,
                    "the part-off end feed of T" + std::to_string(ctx.tool.number) +
                        " is 0: set it in the cutting preset or in the operation's speeds and "
                        "feeds, or set \"End feed distance\" to 0");
    }
    toolpath::PathBuilder b(tp);
    b.rapid(at(pb.max.x() + clearance.gap, rSafe));
    b.rapid(at(zRef, rSafe));
    b.rapid(at(zRef, rFeed));
    double r = rFeed;
    if (p.peck > 0.0) {
        for (double next = firstPeckFrom(r, feedAt.gap, there) - p.peck; next > slowFrom;
             next -= p.peck) {
            b.feed(at(zRef, next), FeedClass::Cut, ctx.feeds.cut);
            b.rapid(at(zRef, next + 0.5));
            b.rapid(at(zRef, next + 0.05));
            r = next;
        }
    }
    if (slowFrom < r) {
        b.feed(at(zRef, slowFrom), FeedClass::Cut, ctx.feeds.cut);
    }
    if (slowFrom > p.xEnd) {
        b.feed(at(zRef, p.xEnd), FeedClass::Cut, ctx.feeds.partOffEnd);
    }
    b.rapid(at(zRef, rSafe));
    b.rapid(tp.start);
    return tp;
}

toolpath::Toolpath barPull(const BarPullGeometry& g, const BarPullParams& p, const Context& ctx) {
    const tooling::Tool& tool = ctx.tool;
    if (tool.type != tooling::ToolType::BarPuller) {
        throw Error(ErrorCode::InvalidArgument, "a bar pull needs a bar puller");
    }
    if (p.pullLength <= 0.0) {
        throw Error(ErrorCode::InvalidArgument,
                    "the pull length is 0: set how far the bar comes out of the chuck in the "
                    "operation's Pull length");
    }
    if (p.grip <= 0.0) {
        throw Error(ErrorCode::InvalidArgument,
                    "the grip is 0: set how far the puller goes over the bar in the operation's "
                    "Grip");
    }
    if (p.grip > tool.mill.fluteLength + 1e-9) {
        throw Error(
            ErrorCode::InvalidArgument,
            fmt::format("the grip is {:.3f} mm, and the jaws of T{} are {:.3f} mm deep: set "
                        "a smaller Grip",
                        p.grip, tool.number, tool.mill.fluteLength));
    }
    if (g.radius <= 0.0) {
        throw Error(ErrorCode::InvalidArgument, "there is no bar in front of the chuck to pull");
    }
    if (g.radius > tool.mill.tipDiameter / 2.0 + 1e-9) {
        throw Error(
            ErrorCode::InvalidArgument,
            fmt::format("the bar is Ø{:.3f} where the puller grips it, and T{} takes a bar of "
                        "at most Ø{:.3f}",
                        2.0 * g.radius, tool.number, tool.mill.tipDiameter));
    }
    const std::string presetName = "the cutting preset of T" + std::to_string(tool.number);
    if (ctx.feeds.plunge <= 0.0) {
        throw Error(ErrorCode::InvalidArgument,
                    "the plunge feed of " + presetName +
                        " is 0: it is the feed onto and off the bar; set it in the preset or in "
                        "the operation's speeds and feeds");
    }
    if (ctx.feeds.pull <= 0.0) {
        throw Error(ErrorCode::InvalidArgument,
                    "the pull feed of " + presetName +
                        " is 0: set it in the preset or in the operation's speeds and feeds");
    }

    toolpath::Toolpath tp = beginToolpath(ctx, "bar_pull", Vec2::Zero());
    tp.spindleSpeed = 0.0; // the chuck opens: the spindle stands still
    tp.start = at(g.front + p.clearance, 0.0);
    toolpath::PathBuilder b(tp);
    const auto function = [&](toolpath::MachineFunction f, double seconds) {
        toolpath::Move m;
        m.kind = toolpath::MoveKind::Dwell;
        m.feedClass = FeedClass::Plunge;
        m.end = b.position();
        m.dwell = seconds;
        m.function = f;
        tp.moves.push_back(m); // standing still: the builder's position stays
    };
    const double gripZ = g.front - p.grip;
    b.feed(at(gripZ, 0.0), FeedClass::Plunge, ctx.feeds.plunge);
    if (p.barFeeder) {
        function(toolpath::MachineFunction::BarFeederOn, 0.0);
    }
    function(toolpath::MachineFunction::ChuckOpen, p.dwell);
    b.feed(at(gripZ + p.pullLength, 0.0), FeedClass::Cut, ctx.feeds.pull);
    function(toolpath::MachineFunction::ChuckClose, p.dwell);
    if (p.barFeeder) {
        function(toolpath::MachineFunction::BarFeederOff, 0.0);
    }
    b.feed(at(g.front + p.pullLength + p.clearance, 0.0), FeedClass::Plunge, ctx.feeds.plunge);
    return tp;
}

BarPullParams barPullParams(const Json& values, const tooling::Tool& tool) {
    const ParamReader r(*findStrategy("bar_pull"), values);
    BarPullParams p;
    p.pullLength = r.number("pull_length");
    // While not set, the grip is the puller's: its ParamDef says how (toolDefault).
    p.grip = r.isSet("grip") ? r.number("grip") : r.info().find("grip")->toolDefault(tool);
    p.clearance = r.number("clearance");
    p.dwell = r.number("dwell");
    p.barFeeder = r.flag("bar_feeder");
    return p;
}

// -- Parameters -------------------------------------------------------------------------------

bool constantSurfaceSpeed(std::string_view operationType, const Json& values) {
    const StrategyInfo* info = findStrategy(operationType);
    if (!info || !info->find("css")) {
        return false;
    }
    const Json object = values.is_object() ? values : Json::object();
    return ParamReader(*info, object).flag("css");
}

Feeds turningFeeds(std::string_view operationType, const Json& values,
                   const tooling::CuttingPreset* preset, double referenceDiameter, bool needsFeed) {
    // Speeds and feeds are never guessed: they come from the insert's cutting preset and the
    // operation's spindle settings, as the user sees them (ADR-0004).
    if (!preset) {
        throw Error(ErrorCode::InvalidArgument, "choose a cutting preset for the insert");
    }
    if (needsFeed && preset->feedPerTooth <= 0.0) {
        throw Error(ErrorCode::InvalidArgument,
                    "the cutting preset '" + preset->name + "' has no feed per revolution");
    }
    const StrategyInfo* info = findStrategy(operationType);
    if (!info || !info->find("spindle_rpm")) {
        throw Error(ErrorCode::Internal,
                    fmt::format("'{}' is not a turning operation", operationType));
    }
    // The reader keeps a reference: the values live as long as it.
    const Json object = values.is_object() ? values : Json::object();
    const ParamReader r(*info, object);
    Feeds feeds;
    if (constantSurfaceSpeed(operationType, values)) {
        // The spindle starts at the cutting speed on the stock's diameter, below the limit.
        if (preset->surfaceSpeed <= 0.0) {
            throw Error(ErrorCode::InvalidArgument,
                        "the cutting speed of the cutting preset '" + preset->name +
                            "' is 0: set it in the preset or in the operation's speeds and feeds");
        }
        if (referenceDiameter <= 1e-6) {
            throw Error(ErrorCode::InvalidArgument,
                        "the stock has no diameter to set the speed at");
        }
        feeds.spindle =
            std::min(preset->surfaceSpeed / (kPi * referenceDiameter), r.integer("max_rpm") / 60.0);
    } else {
        // Constant rpm (G97, and always threading): the Spindle speed exactly as set.
        const int rpm = r.integer("spindle_rpm");
        if (rpm <= 0) {
            throw Error(ErrorCode::InvalidArgument,
                        "the Spindle speed is 0: set it on the operation's Cutting tab");
        }
        feeds.spindle = rpm / 60.0;
    }
    const double f = preset->feedPerTooth;
    feeds.cut = f * feeds.spindle;
    feeds.lead = preset->leadFeedPerRev * feeds.spindle;
    feeds.partOffEnd = preset->partOffEndFeed * feeds.spindle;
    feeds.ramp = preset->rampFeed;
    feeds.plunge = preset->plungeFeed;
    feeds.coolant = preset->coolant;
    return feeds;
}

namespace {

/// The heights of facing and of face grooves read along Z; the others are diameters.
bool alongZ(const ParamReader& r) {
    return r.info().id == "turn_face" || (r.info().find("side") && r.choice("side") == "face");
}

TurnFrom fromName(const std::string& name) {
    return name == "part"        ? TurnFrom::Part
           : name == "remaining" ? TurnFrom::Remaining
           : name == "value"     ? TurnFrom::Value
                                 : TurnFrom::Stock;
}

TurnCommon commonFrom(const ParamReader& r, const tooling::CuttingPreset* preset) {
    TurnCommon c;
    const double k = alongZ(r) ? 1.0 : 0.5;
    c.clearance = k * r.number("clearance_offset");
    c.clearanceFrom = fromName(r.choice("clearance_from"));
    if (r.info().find("feed_offset")) {
        c.feed = k * r.number("feed_offset");
        c.feedFrom = fromName(r.choice("feed_from"));
    }
    // The limit counts only with constant surface speed: at a constant rpm it is not shown,
    // so nothing in the output comes from it (ADR-0004).
    if (r.info().find("css") && r.flag("css")) {
        if (!preset) {
            throw Error(ErrorCode::InvalidArgument,
                        "constant surface speed needs a cutting preset with a cutting speed");
        }
        if (preset->surfaceSpeed <= 0.0) {
            throw Error(ErrorCode::InvalidArgument,
                        "the cutting speed of the cutting preset '" + preset->name +
                            "' is 0: set it in the preset or in the operation's speeds and feeds");
        }
        c.surfaceSpeed = preset->surfaceSpeed;
        c.maxSpindle = r.integer("max_rpm") / 60.0;
    }
    return c;
}

TurningSide sideFrom(const ParamReader& r) {
    return r.choice("side") == "inside" ? TurningSide::Inside : TurningSide::Outside;
}

} // namespace

TurnCommon turnCommon(const Json& values, const tooling::CuttingPreset* preset) {
    return commonFrom(ParamReader(*findStrategy("turn_rough"), values), preset);
}

TurnFaceParams turnFaceParams(const Json& values, const tooling::CuttingPreset* preset) {
    const ParamReader r(*findStrategy("turn_face"), values);
    TurnFaceParams p;
    p.common = commonFrom(r, preset);
    p.depthOfCut = presetStepDown(preset);
    p.stockToLeave = r.number("stock_to_leave");
    p.overshoot = r.number("overshoot");
    return p;
}

namespace {

/// Whether a row of the Heights tab is measured from its usual reference (ParamDef's default).
bool usual(const ParamReader& r, const Json& values, const std::string& row) {
    const ParamDef* from = r.info().find(row + "_from");
    if (!from) {
        return true;
    }
    Json unset = values.is_object() ? values : Json::object();
    unset.erase(from->key);
    return r.choice(from->key) == r.info().withDefaults(*from, unset).defaultChoice;
}

/// A limit at its own default: nothing is limited there.
bool unlimited(const ParamReader& r, const Json& values, const std::string& row) {
    return !r.info().find(row + "_from") ||
           (usual(r, values, row) && r.number(row + "_offset") == 0.0);
}

} // namespace

bool turnWorksOnStockLeft(std::string_view operationType, const Json& values) {
    const StrategyInfo* info = findStrategy(operationType);
    if (!info || !info->find("stock") || operationType.rfind("turn_", 0) != 0) {
        return false;
    }
    return ParamReader(*info, values).choice("stock") == "remaining";
}

bool turnReadsStockLeft(std::string_view operationType, const Json& values) {
    const StrategyInfo* info = findStrategy(operationType);
    if (!info || !info->find("stock") || operationType.rfind("turn_", 0) != 0) {
        return false;
    }
    const ParamReader r(*info, values);
    // Finishing, a rough's profile pass and a thread's run-up come in close to the part, and say so
    // where a bar still sticks out there; a groove's pecks in a bore count from what is left.
    if (operationType == "turn_finish" || operationType == "turn_rough" ||
        operationType == "turn_thread" ||
        (operationType == "turn_groove" && r.choice("side") == "inside") ||
        turnWorksOnStockLeft(operationType, values)) {
        return true;
    }
    for (const std::string row : {"clearance", "feed"}) {
        if (info->find(row + "_from") &&
            (!usual(r, values, row) || r.number(row + "_offset") < 0.0)) {
            return true;
        }
    }
    for (const std::string row : {"outer", "inner", "z_front", "z_back"}) {
        if (!unlimited(r, values, row)) {
            return true;
        }
    }
    return false;
}

TurnPlacedLimits turnLimits(std::string_view operationType, const Json& values,
                            const TurnGeometry& g) {
    TurnPlacedLimits out;
    const StrategyInfo* info = findStrategy(operationType);
    if (!info || !info->find("z_front_from") || g.part.empty()) {
        return out;
    }
    const ParamReader r(*info, values);
    const geom2d::Aabb2 pb = boundsOf(g.part);
    const Regions& stock = wholeOf(g).empty() ? g.part : wholeOf(g);
    const geom2d::Aabb2 sb = boundsOf(stock);
    const auto along = [&](const std::string& row, double partAt) -> std::optional<double> {
        if (unlimited(r, values, row)) {
            return std::nullopt;
        }
        const std::string from = r.choice(row + "_from");
        const double base = from == "value" ? 0.0 : from == "stock" ? sb.max.x() : partAt;
        return base + r.number(row + "_offset");
    };
    const std::optional<double> front = along("z_front", pb.max.x());
    const std::optional<double> back =
        along("z_back", operationType == "turn_face" ? pb.max.x() : pb.min.x());
    if (front || back) {
        const double f = front.value_or(std::max(pb.max.x(), sb.max.x()));
        const double b = back.value_or(operationType == "turn_face" ? pb.max.x() : pb.min.x());
        if (b >= f) {
            throw Error(ErrorCode::InvalidArgument,
                        fmt::format("the Z range's front (Z{:.3f}) must be in front of its back "
                                    "(Z{:.3f})",
                                    f, b));
        }
        out.zRange = TurnZRange{front, back};
    }
    // Diameters of the surface it cuts: the stock's is its outside, or its bore at the front; the
    // part's are its largest and smallest there.
    const bool inside = info->find("side") && r.choice("side") == "inside";
    const auto surface = [&](bool ofPart, bool outer) {
        if (!ofPart) {
            const double bore = innerAt(loopsOf(stock), sb.max.x() - 1e-6);
            return inside ? (std::isfinite(bore) ? bore : 0.0) : sb.max.y();
        }
        if (r.info().find("side") && r.choice("side") == "face") {
            return outer ? pb.max.y() : pb.min.y();
        }
        const LoopSet loops = loopsOf(g.part);
        double least = kInf, most = 0.0;
        for (const double z : samplesIn(loops, pb.min.x(), pb.max.x())) {
            const double at = inside ? innerAt(loops, z) : outerAt(loops, z);
            if (std::isfinite(at) && (!inside || at > 1e-6)) { // where there is a bore
                least = std::min(least, at);
                most = std::max(most, at);
            }
        }
        return outer ? most : std::isfinite(least) ? least : 0.0;
    };
    const auto across = [&](const std::string& row, bool outer) -> std::optional<double> {
        if (unlimited(r, values, row)) {
            return std::nullopt;
        }
        const std::string from = r.choice(row + "_from");
        return (from == "value" ? 0.0 : surface(from == "part", outer)) +
               0.5 * r.number(row + "_offset");
    };
    out.radii.outer = across("outer", true);
    out.radii.inner = across("inner", false);
    if (out.radii.outer && *out.radii.outer <= std::max(0.0, out.radii.inner.value_or(0.0))) {
        throw Error(ErrorCode::InvalidArgument,
                    fmt::format("the Outer limit (Ø{:.3f}) must be larger than the Inner limit "
                                "(Ø{:.3f})",
                                2.0 * *out.radii.outer, 2.0 * out.radii.inner.value_or(0.0)));
    }
    return out;
}

bool adoptTurningHeights(std::string_view operationType, Json& values,
                         const std::function<void(const std::string& from, const std::string& to,
                                                  double factor)>& renamed) {
    const StrategyInfo* info = findStrategy(operationType);
    if (operationType.rfind("turn_", 0) != 0 || !info || !values.is_object()) {
        return false;
    }
    bool changed = false;
    const auto move = [&](const std::string& from, const std::string& to, double factor) {
        if (values.contains(from) && values.at(from).is_number()) {
            values[to] = factor * values.at(from).get<double>();
        }
        if (renamed) {
            renamed(from, to, factor);
        }
    };
    const auto drop = [&](const std::string& key) {
        if (renamed) {
            renamed(key, "", 0.0);
        }
        values.erase(key);
    };
    if (values.contains("clearance")) {
        // An air gap to each side: twice that on the diameter.
        const Json side = values.value("side", Json());
        const double k = operationType == "turn_face" || side == Json("face") ? 1.0 : 2.0;
        move("clearance", "clearance_offset", k);
        if (info->find("feed_offset")) {
            move("clearance", "feed_offset", k);
        }
        drop("clearance");
        changed = true;
    }
    if (values.contains("z_range") || values.contains("z_front") || values.contains("z_back")) {
        const bool limited = values.value("z_range", Json()) == Json("limited");
        for (const std::string row : {"z_front", "z_back"}) {
            if (limited && info->find(row + "_from")) {
                values[row + "_from"] = "value";
                values[row + "_offset"] = 0.0; // the default it had
                move(row, row + "_offset", 1.0);
            }
            drop(row);
        }
        values.erase("z_range");
        changed = true;
    }
    return changed;
}

bool adoptTurningStockToLeave(
    std::string_view operationType, Json& values,
    const std::function<void(const std::string& from, const std::string& to, double factor)>&
        renamed) {
    const StrategyInfo* info = findStrategy(operationType);
    if (operationType.rfind("turn_", 0) != 0 || !info || !info->find("stock_to_leave_x") ||
        !values.is_object()) {
        return false;
    }
    const std::string old = "stock_to_leave";
    const bool had = values.contains(old);
    // On a side before: twice that on the diameter.
    for (const auto& [to, factor] :
         {std::pair<std::string, double>{"stock_to_leave_z", 1.0}, {"stock_to_leave_x", 2.0}}) {
        if (had) {
            // One that is no number stays as it is: generating refuses it.
            const Json& was = values.at(old);
            values[to] = was.is_number() ? Json(factor * was.get<double>()) : was;
        }
        if (renamed) {
            renamed(old, to, factor);
        }
    }
    if (renamed) {
        renamed(old, "", 0.0);
    }
    values.erase(old);
    return had;
}

TurnRoughParams turnRoughParams(const Json& values, const tooling::CuttingPreset* preset) {
    const ParamReader r(*findStrategy("turn_rough"), values);
    TurnRoughParams p;
    p.common = commonFrom(r, preset);
    p.side = sideFrom(r);
    p.across = r.choice("pattern") == "across";
    p.awayFromChuck = r.choice("direction") == "away_from_chuck";
    p.depthOfCut = presetStepDown(preset);
    p.stockToLeaveX = r.number("stock_to_leave_x");
    p.stockToLeaveZ = r.number("stock_to_leave_z");
    p.retract = r.number("retract");
    p.backLimit = r.number("back_limit");
    p.profilePass = r.flag("profile_pass");
    return p;
}

TurnRoughParams turnSoftJawsParams(const Json& values, const tooling::CuttingPreset* preset,
                                   bool inside) {
    const ParamReader r(*findStrategy("turn_soft_jaws"), values);
    TurnRoughParams p;
    p.common = commonFrom(r, preset);
    p.side = inside ? tooling::TurningSide::Inside : tooling::TurningSide::Outside;
    p.depthOfCut = presetStepDown(preset);
    p.stockToLeaveX = r.number("stock_to_leave_x");
    p.stockToLeaveZ = r.number("stock_to_leave_z");
    p.retract = r.number("retract");
    p.profilePass = r.flag("profile_pass");
    return p;
}

TurnFinishParams turnFinishParams(const Json& values, const tooling::CuttingPreset* preset) {
    const ParamReader r(*findStrategy("turn_finish"), values);
    TurnFinishParams p;
    p.common = commonFrom(r, preset);
    p.side = sideFrom(r);
    p.awayFromChuck = r.choice("direction") == "away_from_chuck";
    p.inControl = r.choice("compensation") == "control";
    p.stockToLeaveX = r.number("stock_to_leave_x");
    p.stockToLeaveZ = r.number("stock_to_leave_z");
    p.backLimit = r.number("back_limit");
    p.springPass = r.flag("spring_pass");
    return p;
}

TurnGrooveParams turnGrooveParams(const Json& values, const tooling::CuttingPreset* preset) {
    const ParamReader r(*findStrategy("turn_groove"), values);
    TurnGrooveParams p;
    p.common = commonFrom(r, preset);
    p.side = r.choice("side") == "face"     ? TurningSide::Face
             : r.choice("side") == "inside" ? TurningSide::Inside
                                            : TurningSide::Outside;
    p.stockToLeaveX = r.number("stock_to_leave_x");
    p.stockToLeaveZ = r.number("stock_to_leave_z");
    if (r.isSet("plunge_step")) {
        p.step = r.number("plunge_step");
    }
    p.peck = r.number("peck");
    return p;
}

TurnThreadParams turnThreadParams(const Json& values, const tooling::CuttingPreset* preset) {
    const ParamReader r(*findStrategy("turn_thread"), values);
    TurnThreadParams p;
    p.common = commonFrom(r, preset);
    p.pitch = r.number("pitch");
    p.majorDiameter = r.number("major_diameter");
    p.startOffset = r.number("start_offset");
    p.length = r.number("length");
    p.depth = r.number("depth");
    p.passes = r.integer("passes");
    p.springPasses = r.integer("spring_passes");
    p.leadIn = r.number("lead_in");
    p.side = sideFrom(r);
    p.leftHand = r.choice("hand") == "left";
    p.starts = r.integer("starts");
    p.taper = r.number("taper");
    return p;
}

TurnPartOffParams turnPartOffParams(const Json& values, const tooling::CuttingPreset* preset) {
    const ParamReader r(*findStrategy("turn_partoff"), values);
    TurnPartOffParams p;
    p.common = commonFrom(r, preset);
    p.zOffset = r.number("z_offset");
    p.xEnd = r.number("x_end");
    p.peck = r.number("peck");
    p.slowDistance = r.number("slow_distance");
    return p;
}

} // namespace ocam::strategies
