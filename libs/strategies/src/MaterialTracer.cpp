// SPDX-FileCopyrightText: OxCAM contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#include "MaterialTracer.hpp"

#include <ocam/foundation/Units.hpp>

#include <algorithm>
#include <array>
#include <cmath>

namespace ocam::strategies::detail {
namespace {

constexpr double kTwoPi = 2.0 * kPi;
/// As good as on the walls' line [mm], and as along it [rad].
constexpr double kOnLine = 1e-4;
constexpr double kAlong = 2e-3;

} // namespace

MaterialTracer::MaterialTracer(LevelStock& stock, const WallLine& walls, const LevelScale& scale,
                               const Rule& rule, const CancelToken& cancel)
    : stock_(stock), walls_(walls), scale_(scale), rule_(rule), cancel_(cancel),
      sense_(rule.climb ? -1.0 : 1.0),
      most_(std::min(degToRad(45.0), scale.step / rule.turnRadius)),
      leastLandingRadius_(std::max(0.9 * rule.turnRadius, scale.minRadius)),
      outRadius_(1.15 * rule.turnRadius), outTurn_(most_ / 1.15),
      outSteps_(static_cast<int>(std::ceil(0.5 * kPi / outTurn_))) {}

/// Whether an arc keeps inside the walls' line.
bool MaterialTracer::keepsInside(const Pose& from, double turn, double length) const {
    if (room(from.p) > length) {
        return true; // (an arc reaches no further than its length)
    }
    constexpr int parts = 8;
    for (int k = parts; k > 0; --k) {
        const double u = static_cast<double>(k) / parts;
        if (room(onArc(from, u * turn, u * length).p) < -kOnLine) {
            return false;
        }
    }
    return true;
}

/// Whether an arc keeps within the engagement limit: read every quarter of it, and every ten
/// degrees of a tight one (swinging into a thin band the tool meets the most of it part way).
bool MaterialTracer::keepsToLimit(const Pose& from, double turn, double length) const {
    const auto within = [&](double u) {
        return load(onArc(from, u * turn, u * length)) <= scale_.load;
    };
    const int parts = static_cast<int>(std::ceil(std::abs(turn) / degToRad(10.0)));
    for (int k = parts; parts > 4 && k > 0; --k) {
        if (!within(static_cast<double>(k) / parts)) {
            return false;
        }
    }
    return parts > 4 || std::ranges::all_of(std::array{1.0, 0.5, 0.75, 0.25}, within);
}

/// Whether a step turning by `turn` may be taken, for the step itself.
bool MaterialTracer::mayStep(const Pose& from, double turn) const {
    return keepsInside(from, turn, scale_.step) && keepsToLimit(from, turn, scale_.step);
}

/// How far `s` faces into the wall that lies the way against `off` [rad]; negative: off it.
double MaterialTracer::into(const Pose& s, const Vec2& off) const {
    return std::asin(std::clamp(-unit(s.h).dot(off), -1.0, 1.0));
}

/// Whether the tool can turn out of the material from `s`, as tightly as it may turn, until it
/// has turned square to the way it faced: within the limit all the way, and inside the walls'
/// line until it is clear of the material and can keep off the wall.
bool MaterialTracer::getsOut(Pose s) const {
    bool clear = false;
    for (int k = 0; k < outSteps_; ++k) {
        if (!clear && load(s) <= 0.0) {
            const double away = room(s.p);
            const double facing = away < outRadius_ ? into(s, walls_.off(s.p)) : 0.0;
            clear = facing <= 1e-3 || away >= outRadius_ * (1.0 - std::cos(facing)) - kOnLine;
        }
        if (!clear && !keepsInside(s, -sense_ * outTurn_, scale_.step)) {
            return false;
        }
        if (!keepsToLimit(s, -sense_ * outTurn_, scale_.step)) {
            return false;
        }
        s = onArc(s, -sense_ * outTurn_, scale_.step);
    }
    return true;
}

Vec2 MaterialTracer::facing(const Vec2& p, const Vec2& front) const {
    const double h = std::atan2(front.y(), front.x());
    for (int k = 0; k <= 9; ++k) {
        const Pose s{p, h - sense_ * degToRad(10.0) * k};
        if (getsOut(s)) {
            return k == 0 ? front : unit(s.h);
        }
    }
    return front;
}

/// `s` put on the line the trace keeps to along the walls, facing along it with the wall on the
/// side it cuts on.
Pose MaterialTracer::onLine(Pose s) const {
    for (int it = 0; it < 3; ++it) {
        s.p -= room(s.p) * walls_.off(s.p);
    }
    const Vec2 off = walls_.off(s.p);
    const Vec2 along = rule_.climb ? Vec2(off.y(), -off.x()) : Vec2(-off.y(), off.x());
    s.h += std::remainder(std::atan2(along.y(), along.x()) - s.h, kTwoPi);
    return s;
}

/// The next step where there is a wall on the side it cuts on: along it, or onto it when the
/// tool gets there within a step.
std::optional<MaterialTracer::Step> MaterialTracer::byWall(const Pose& at) const {
    const double ds = scale_.step;
    const double away = room(at.p);
    if (away >= 2.0 * ds) {
        return std::nullopt;
    }
    const Vec2 off = walls_.off(at.p);
    const Vec2 d = unit(at.h);
    if (-sense_ * (d.x() * off.y() - d.y() * off.x()) <= 0.0) {
        return std::nullopt; // on the other side
    }
    const double facing = into(at, off);
    Step step;
    double reach = ds;
    if (std::abs(away) < 2.0 * kOnLine && std::abs(facing) < kAlong) {
        step.end = onLine(onArc(at, 0.0, ds));
        step.turn = step.end.h - at.h;
        step.length = (step.end.p - at.p).norm();
        if (std::abs(step.turn) > most_ || room(step.end.p) <= -kOnLine) {
            return std::nullopt;
        }
    } else if (facing > kAlong && away > -kOnLine) {
        const double radius = std::max(away, 0.0) / (1.0 - std::cos(facing));
        if (radius < leastLandingRadius_ || radius * facing > ds) {
            return std::nullopt;
        }
        step.end = onLine(onArc(at, -sense_ * facing, radius * facing));
        step.turn = step.end.h - at.h;
        step.length = reach = (step.end.p - at.p).norm();
        if (step.length <= 1e-6) {
            return std::nullopt;
        }
    } else {
        return std::nullopt;
    }
    // (As it will be written: a pair of arcs tangent to both headings.)
    const bool may = tightest(arcPair(at, step.end)) <= 1.001 / leastLandingRadius_ &&
                     load(step.end) <= scale_.load && keepsToLimit(at, step.turn, reach) &&
                     getsOut(step.end);
    return may ? std::optional(step) : std::nullopt;
}

template <typename May>
std::optional<double> MaterialTracer::deepest(double most, const May& may) const {
    if (may(most)) {
        return most;
    }
    constexpr int samples = 12;
    double before = most;
    for (int k = 1; k <= samples; ++k) {
        const double turn = most - (most + most_) * k / samples;
        if (may(turn)) {
            double lo = before; // may not be taken
            double hi = turn;
            for (int it = 0; it < 14; ++it) {
                const double mid = 0.5 * (lo + hi);
                (may(mid) ? hi : lo) = mid;
            }
            return hi;
        }
        before = turn;
    }
    return std::nullopt;
}

/// The next step from `at`; none at a dead end, a corner of material against a wall.
std::optional<MaterialTracer::Step> MaterialTracer::next(const Pose& at) const {
    if (const std::optional<Step> step = byWall(at)) {
        return step;
    }
    const auto after = [&](double turn) {
        return onArc(at, sense_ * turn, scale_.step);
    };
    // The deepest turn that may be taken: of those the step itself allows, and where the tool
    // could not get out from its end, of those it can.
    const auto may = [&](double turn) {
        return mayStep(at, sense_ * turn);
    };
    std::optional<double> turn = deepest(most_, may);
    if (turn && !getsOut(after(*turn))) {
        turn = deepest(*turn, [&](double t) { return may(t) && getsOut(after(t)); });
    }
    if (!turn && may(-most_)) {
        turn = -most_; // out of it as tightly as it may
    }
    if (!turn) {
        return std::nullopt;
    }
    return Step{after(*turn), sense_ * *turn, scale_.step};
}

/// `at` turned on the spot out of the material, as little as lets the tool go on from there, at
/// best so that it can get out again; by up to 60°, as an inside corner of the material in a
/// tight place may need.
std::optional<Pose> MaterialTracer::turnedOnTheSpot(const Pose& at) const {
    for (const bool andOut : {true, false}) {
        for (double turn = most_; turn <= degToRad(60.0) + 1e-9; turn += degToRad(5.0)) {
            const Pose s{at.p, at.h - sense_ * turn};
            if (load(s) <= scale_.load && mayStep(s, 0.0) &&
                (!andOut || getsOut(onArc(s, 0.0, scale_.step)))) {
                return s;
            }
        }
    }
    return std::nullopt;
}

Trace MaterialTracer::trace(const Pose& start) {
    Trace out;
    out.way.push_back(start);
    out.climb = rule_.climb;
    out.turnRadius = rule_.turnRadius;
    stock_.cutAt(start.p, &out.log);
    Pose at = start;
    double travelled = 0.0;
    // Where it last took any: how far along, at which pose, and the log there.
    double taken = 0.0;
    std::size_t last = 0;
    LevelStock::Log::Mark mark;
    for (int guard = 0; guard < 400000; ++guard) {
        if (guard % 256 == 255) {
            cancel_.throwIfCancelled();
        }
        std::optional<Step> step = next(at);
        // (Never under a smallest path radius.)
        if (!step && scale_.minRadius <= 0.0) {
            if (const std::optional<Pose> turned = turnedOnTheSpot(at)) {
                at = *turned;
                step = Step{onArc(at, 0.0, scale_.step), 0.0, scale_.step};
                out.corners.push_back(out.way.size());
                out.way.push_back(at);
            }
        }
        if (!step) {
            break;
        }
        // Nothing to cut there: the material is done (before the first of it, not yet).
        if ((out.cut || travelled > scale_.radius) && load(step->end) <= 0.0 &&
            load(onArc(at, 0.5 * step->turn, 0.5 * step->length)) <= 0.0) {
            break;
        }
        const bool took = stock_.cutOn(at, step->turn, step->length, step->end.p, &out.log);
        at = step->end;
        out.way.push_back(at);
        travelled += step->length;
        if (stock_.shared() && travelled - taken > 2.0 * scale_.radius) {
            break; // it takes only what is not this level's
        }
        if (took) {
            if (!out.cut) {
                out.firstCut = out.way.size() - 2;
            }
            out.cut = true;
            taken = travelled;
            last = out.way.size() - 1;
            mark = out.log.mark();
        }
    }
    if (out.cut) {
        out.way.resize(last + 1);
        std::erase_if(out.corners, [&](std::size_t i) { return i > last; });
        stock_.undo(out.log, mark);
    }
    return out;
}

} // namespace ocam::strategies::detail
