// SPDX-FileCopyrightText: OxCAM contributors
// SPDX-License-Identifier: GPL-3.0-or-later
//
// Inverse kinematics of the supported rotary configurations follows from their rotation
// sequences (closed form, two branches each); see docs/design-log/0023.

#include "ocam/machine/Kinematics.hpp"

#include "SolveDetail.hpp"

#include <fmt/format.h>

#include <algorithm>
#include <cmath>
#include <functional>
#include <limits>
#include <optional>
#include <utility>

namespace ocam::machine {
namespace {

using toolpath::Move;
using toolpath::MoveKind;

Mat3 rotZ(double t) {
    return Eigen::AngleAxisd(t, Vec3::UnitZ()).toRotationMatrix();
}

double degrees(double rad) {
    return rad * 180.0 / kPi;
}

/// Limits of a rotary axis [rad]; an axis the machine does not list is fixed at 0, and a
/// continuous one has none.
struct Range {
    double lo = 0.0;
    double hi = 0.0;
    bool contains(double v) const noexcept { return v >= lo - 1e-9 && v <= hi + 1e-9; }
};

Range rangeOf(const Machine& m, const char* name) {
    if (const Axis* a = m.axis(name)) {
        if (a->continuous) {
            constexpr double inf = std::numeric_limits<double>::infinity();
            return {-inf, inf};
        }
        return {a->min * kPi / 180.0, a->max * kPi / 180.0};
    }
    return {};
}

/// Without limits: how planRotary follows the rotating axis before it fits it in its limits.
const Range kEndless{-std::numeric_limits<double>::infinity(),
                     std::numeric_limits<double>::infinity()};

/// The value r + 2 pi k within `range` nearest to `target`, if any.
std::optional<double> unwrapNear(double r, double target, const Range& range) {
    std::optional<double> best;
    const double k0 = std::round((target - r) / (2.0 * kPi));
    for (int dk = -2; dk <= 2; ++dk) {
        const double v = r + 2.0 * kPi * (k0 + dk);
        if (range.contains(v) && (!best || std::abs(v - target) < std::abs(*best - target))) {
            best = v;
        }
    }
    return best;
}

double& rotating(IndexAngles& s, Kinematics k) {
    return k == Kinematics::Mill4A ? s.a : s.c;
}
double rotating(const IndexAngles& s, Kinematics k) {
    return k == Kinematics::Mill4A ? s.a : s.c;
}

double jointStep(const IndexAngles& x, const IndexAngles& y) {
    return std::max({std::abs(x.a - y.a), std::abs(x.b - y.b), std::abs(x.c - y.c)});
}

/// The rapid moves that run at or above the toolpath's start height (its clearance height),
/// where the rotary table may turn whole turns back (planRotary's `unwind`).
std::vector<char> clearRapids(const Vec3& start, const std::vector<Move>& moves) {
    std::vector<char> out(moves.size(), 0);
    Vec3 at = start;
    for (std::size_t k = 0; k < moves.size(); ++k) {
        out[k] = moves[k].kind == MoveKind::Rapid && at.z() >= start.z() - 1e-6 &&
                 moves[k].end.z() >= start.z() - 1e-6;
        if (moves[k].kind != MoveKind::Dwell) {
            at = moves[k].end;
        }
    }
    return out;
}

} // namespace

Vec3 toolAxis(const Machine& machine, const IndexAngles& angles) {
    return tableRotation(machine, angles).transpose() *
           (headRotation(machine, angles) * Vec3::UnitZ());
}

namespace {

/// axisSolutions with the rotating axis within `rot` (its limits, or none).
std::vector<IndexAngles> solutionsWithin(const Machine& machine, const Vec3& axis,
                                         const IndexAngles* near, const Range& rot) {
    std::vector<IndexAngles> out;
    if (!machine.hasRotary()) {
        if ((axis.normalized() - Vec3::UnitZ()).norm() < 1e-9) {
            out.emplace_back();
        }
        return out;
    }
    const Vec3 u = axis.normalized();
    const Kinematics k = machine.kinematics;
    const std::vector<std::string> names = [&] {
        std::vector<std::string> v;
        for (const char c : machine.rotaryAxes()) {
            v.emplace_back(1, c);
        }
        return v;
    }();
    const Range tilt = names.size() > 1 ? rangeOf(machine, names.front().c_str()) : Range{};
    const double target = near ? rotating(*near, k) : 0.0;

    // Base solutions: (tilt, rotation) before unwrapping.
    std::vector<std::pair<double, double>> base;
    if (k == Kinematics::Mill4A) {
        if (std::abs(u.x()) < 1e-7) {
            base.emplace_back(0.0, std::atan2(u.y(), u.z()));
        }
    } else {
        const double horizontal = std::hypot(u.x(), u.y());
        const bool singular = horizontal < 1e-9;
        double c0 = 0.0;
        switch (k) {
        case Kinematics::Mill5TableAC:
            c0 = std::atan2(u.x(), u.y());
            break;
        case Kinematics::Mill5TableBC:
        case Kinematics::Mill5HeadTableBC:
            c0 = std::atan2(-u.y(), u.x());
            break;
        default: // Mill5HeadBC
            c0 = std::atan2(u.y(), u.x());
            break;
        }
        if (singular) {
            c0 = target; // the rotating axis does not change the tool axis: keep it
        }
        for (const double c : {c0, c0 + kPi}) {
            const bool head = k == Kinematics::Mill5HeadBC;
            const Vec3 w = head ? Vec3(rotZ(-c) * u) : Vec3(rotZ(c) * u);
            double t = 0.0;
            switch (k) {
            case Kinematics::Mill5TableAC:
                t = std::atan2(w.y(), w.z());
                break;
            case Kinematics::Mill5TableBC:
                t = std::atan2(-w.x(), w.z());
                break;
            default: // the head tilts towards +X of its turned frame
                t = std::atan2(w.x(), w.z());
                break;
            }
            base.emplace_back(t, c);
            if (singular && std::abs(u.z() - 1.0) < 1e-12) {
                break; // straight up: the second branch only flips C
            }
        }
    }
    for (const auto& [t, r] : base) {
        if (!tilt.contains(t)) {
            continue;
        }
        const auto unwrapped = unwrapNear(r, target, rot);
        if (!unwrapped) {
            continue;
        }
        IndexAngles s;
        rotating(s, k) = *unwrapped;
        if (k == Kinematics::Mill5TableAC) {
            s.a = t;
        } else if (k != Kinematics::Mill4A) {
            s.b = t;
        }
        if ((toolAxis(machine, s) - u).norm() > 1e-7) {
            continue;
        }
        const bool duplicate = std::any_of(
            out.begin(), out.end(), [&](const IndexAngles& o) { return jointStep(o, s) < 1e-12; });
        if (!duplicate) {
            out.push_back(s);
        }
    }
    return out;
}

/// The numbers of whole turns, least to most, that bring the rotating axis's positions from
/// `lo` to `hi` [rad] within the limits of `range`: none on a continuous axis; nullopt when no
/// number of turns does.
std::optional<std::pair<double, double>> turnsWithin(double lo, double hi, const Range& range) {
    if (std::isinf(range.lo) || std::isinf(range.hi)) {
        return std::pair{0.0, 0.0}; // continuous
    }
    return detail::wholeTurns(lo, hi, range.lo, range.hi);
}

/// Turns the rotating axis of `plan` by whole turns into `range` (#328). Each stretch between
/// the clear rapids marked in `unwind` (where the table may turn whole turns, clear of the part)
/// turns on its own: the first the fewest turns, each later one the turns that leave the table
/// nearest where the stretch before it ended. False when a stretch fits in no number of turns;
/// it is left as it is.
bool fitTurns(RotaryPlan& plan, Kinematics k, const std::vector<char>& unwind, const Range& range) {
    bool fits = true;
    double before = 0.0; // where the stretch before ended
    std::size_t begin = 0;
    for (bool firstStretch = true;; firstStretch = false) {
        // [begin, end) of plan.angles; the first stretch also holds the start.
        std::size_t end = begin + (firstStretch ? 0 : 1);
        while (end < plan.angles.size() && !(end < unwind.size() && unwind[end])) {
            ++end;
        }
        double lo = firstStretch ? rotating(plan.start, k) : rotating(plan.angles[begin], k);
        double hi = lo;
        for (std::size_t i = begin; i < end; ++i) {
            lo = std::min(lo, rotating(plan.angles[i], k));
            hi = std::max(hi, rotating(plan.angles[i], k));
        }
        const auto turns = turnsWithin(lo, hi, range);
        if (!turns) {
            fits = false;
        } else {
            const auto [least, most] = *turns;
            const double wanted =
                firstStretch ? 0.0
                             : std::round((before - rotating(plan.angles[begin], k)) / (2.0 * kPi));
            const double by = 2.0 * kPi * std::clamp(wanted, least, most);
            if (firstStretch) {
                rotating(plan.start, k) += by;
            }
            for (std::size_t i = begin; i < end; ++i) {
                rotating(plan.angles[i], k) += by;
            }
        }
        before = end > 0 ? rotating(plan.angles[end - 1], k) : rotating(plan.start, k);
        if (end >= plan.angles.size()) {
            break;
        }
        begin = end;
    }
    return fits;
}

} // namespace

std::vector<IndexAngles> axisSolutions(const Machine& machine, const Vec3& axis,
                                       const IndexAngles* near) {
    const std::string rotaries = machine.rotaryAxes();
    const char rotatingName[2] = {rotaries.empty() ? '\0' : rotaries.back(), '\0'};
    return solutionsWithin(machine, axis, near, rangeOf(machine, rotatingName));
}

Vec3 machinePosition(const Machine& machine, const IndexAngles& angles, const Vec3& tip,
                     double toolLength) {
    const Vec3 d = headRotation(machine, angles) * Vec3::UnitZ();
    return tableRotation(machine, angles) * tip +
           (machine.pivotLength + toolLength) * (d - Vec3::UnitZ());
}

Vec3 tipFromMachine(const Machine& machine, const IndexAngles& angles, const Vec3& position,
                    double toolLength) {
    const Vec3 d = headRotation(machine, angles) * Vec3::UnitZ();
    return tableRotation(machine, angles).transpose() *
           (position - (machine.pivotLength + toolLength) * (d - Vec3::UnitZ()));
}

RotaryPlan planRotary(const Machine& machine, const std::vector<Vec3>& axisInTable,
                      const std::vector<char>& unwind) {
    RotaryPlan best;
    const std::string rotaries = machine.rotaryAxes();
    const char rotatingName[2] = {rotaries.empty() ? '\0' : rotaries.back(), '\0'};
    const Range rot = rangeOf(machine, rotatingName);
    if (axisInTable.empty()) {
        return best;
    }
    // The rotating axis is followed without limits, then turned by whole turns into them (#328):
    // within them it would jump a turn in the middle of a cut instead.
    std::vector<IndexAngles> starts =
        solutionsWithin(machine, axisInTable.front(), nullptr, kEndless);
    if (starts.empty()) {
        best.errors.push_back(
            fmt::format("move 1: the tool axis ({:.4f}, {:.4f}, {:.4f}) cannot be reached within "
                        "the rotary axis limits",
                        axisInTable.front().x(), axisInTable.front().y(), axisInTable.front().z()));
        best.angles.assign(axisInTable.size(), IndexAngles{});
        return best;
    }
    const auto nearest = [](const std::vector<IndexAngles>& sols, const IndexAngles& from) {
        return *std::min_element(sols.begin(), sols.end(),
                                 [&](const IndexAngles& x, const IndexAngles& y) {
                                     return jointStep(from, x) < jointStep(from, y);
                                 });
    };
    // At a clear rapid: whole turns back towards zero, the tool axis unchanged.
    const auto unwound = [&](IndexAngles q) {
        double& c = rotating(q, machine.kinematics);
        c = std::remainder(c, 2.0 * kPi);
        return q;
    };
    // Whether the stretch from move k, at `at`, up to the next clear rapid reaches every tool axis
    // and fits the rotating axis's limits by whole turns.
    const auto stretchFits = [&](std::size_t k, const IndexAngles& at) {
        double lo = rotating(at, machine.kinematics);
        double hi = lo;
        IndexAngles p = at;
        for (std::size_t j = k + 1; j < axisInTable.size() && !(j < unwind.size() && unwind[j]);
             ++j) {
            const std::vector<IndexAngles> sols =
                solutionsWithin(machine, axisInTable[j], &p, kEndless);
            if (sols.empty()) {
                return false;
            }
            p = nearest(sols, p);
            lo = std::min(lo, rotating(p, machine.kinematics));
            hi = std::max(hi, rotating(p, machine.kinematics));
        }
        return turnsWithin(lo, hi, rot).has_value();
    };
    double bestTravel = std::numeric_limits<double>::infinity();
    bool bestFits = false;
    bool first = true;
    for (const IndexAngles& start : starts) {
        RotaryPlan plan;
        plan.start = start;
        IndexAngles prev = start;
        for (std::size_t k = 0; k < axisInTable.size(); ++k) {
            const std::vector<IndexAngles> sols =
                solutionsWithin(machine, axisInTable[k], &prev, kEndless);
            if (sols.empty()) {
                if (plan.errors.size() < 5) {
                    plan.errors.push_back(fmt::format(
                        "move {}: the tool axis ({:.4f}, {:.4f}, {:.4f}) cannot be reached within "
                        "the rotary axis limits",
                        k + 1, axisInTable[k].x(), axisInTable[k].y(), axisInTable[k].z()));
                }
                plan.angles.push_back(prev);
                continue;
            }
            IndexAngles next;
            if (k < unwind.size() && unwind[k]) {
                // Clear of the part the table may change branch and turn whole turns back: the
                // nearest branch of those after which the stretch up to the next clear rapid fits
                // the rotating axis's limits by whole turns, else the nearest (#328). Nearest as
                // solved, before the whole turns back.
                bool chosen = false;
                bool chosenFits = false;
                double chosenStep = 0.0;
                for (const IndexAngles& sol : sols) {
                    const IndexAngles back = unwound(sol);
                    const bool solFits = stretchFits(k, back);
                    const double step = jointStep(prev, sol);
                    if (!chosen || (solFits && !chosenFits) ||
                        (solFits == chosenFits && step < chosenStep)) {
                        next = back;
                        chosen = true;
                        chosenFits = solFits;
                        chosenStep = step;
                    }
                }
            } else {
                next = nearest(sols, prev);
            }
            plan.angles.push_back(next);
            prev = next;
        }
        // Whole turns that bring the rotating axis within its limits, if any do.
        const bool fits = fitTurns(plan, machine.kinematics, unwind, rot);
        // The rotary travel of the track as it is posted: after the whole turns.
        double travel = 0.0;
        for (std::size_t k = 0; k < plan.angles.size(); ++k) {
            travel += jointStep(k == 0 ? plan.start : plan.angles[k - 1], plan.angles[k]);
        }
        const bool better = first || plan.errors.size() < best.errors.size() ||
                            (plan.errors.size() == best.errors.size() &&
                             (fits != bestFits ? fits : travel < bestTravel - 1e-9));
        if (better) {
            best = std::move(plan);
            bestTravel = travel;
            bestFits = fits;
            first = false;
        }
    }
    if (best.errors.empty() && !bestFits) {
        best.errors = detail::rotaryLimitErrors(machine, rotaries, best.start, best.angles);
        if (best.errors.empty() && !machine.axis(rotatingName)) {
            // The machine does not list the axis: it stays at 0.
            best.errors.push_back(
                fmt::format("the toolpath turns {} and the machine has no {} axis", rotatingName,
                            rotatingName));
        }
    }
    return best;
}

std::optional<IndexAngles> indexSolution(const Machine& machine, const Vec3& axis) {
    if (machine.canIndex()) {
        return indexAngles(machine, axis);
    }
    const IndexAngles zero;
    const std::vector<IndexAngles> sols = axisSolutions(machine, axis, &zero);
    if (sols.empty()) {
        return std::nullopt;
    }
    return *std::min_element(
        sols.begin(), sols.end(), [](const IndexAngles& x, const IndexAngles& y) {
            if (std::abs(std::abs(x.b) - std::abs(y.b)) > 1e-9) {
                return std::abs(x.b) < std::abs(y.b);
            }
            return std::abs(x.a) + std::abs(x.c) < std::abs(y.a) + std::abs(y.c);
        });
}

SolveResult solveIndexed(const Machine& machine, const toolpath::Toolpath& path,
                         const Transform3& frameInTable, const IndexAngles& angles,
                         const WorkOrigin& origin, const SolveOptions& options) {
    SolveResult result;
    result.path = path;
    if (machine.isLathe()) {
        result.errors.push_back("a tool orientation of its own needs a milling machine");
        return result;
    }
    if (toolpath::isMultiAxis(path)) {
        result.errors.push_back("internal: a positional toolpath must keep the tool along its "
                                "frame's Z axis");
        return result;
    }
    const Vec3 u = toolAxis(machine, angles);
    if ((frameInTable.linear().col(2).normalized() - u).norm() > 1e-7) {
        result.errors.push_back(
            "internal: the rotary positions do not turn the tool orientation up the spindle");
        return result;
    }
    const Mat3 T = tableRotation(machine, angles);
    const Vec3 d = headRotation(machine, angles) * Vec3::UnitZ();
    const bool tiltedHead = (d - Vec3::UnitZ()).norm() > 1e-9;
    if (tiltedHead) {
        for (const toolpath::DrillCycle& c : path.cycles) {
            if (toolpath::isTap(c.type)) {
                result.errors.push_back("tapping needs the tool along the machine Z axis; this "
                                        "orientation tilts the head");
                return result;
            }
        }
    }
    // Machine position of a tip p (frame): T (F p) + (pivot + L)(d - Z), less the work offset's.
    Transform3 toProgram = Transform3::Identity();
    toProgram.linear() = T * frameInTable.linear();
    toProgram.translation() = T * frameInTable.translation() +
                              (machine.pivotLength + options.toolLength) * (d - Vec3::UnitZ()) -
                              tableRotation(machine, origin.angles) * origin.point;
    result.path = toolpath::transformed(path, toProgram, std::max(1e-4, options.tolerance / 2.0));
    for (Move& m : result.path.moves) {
        m.axis = u;
    }
    result.index = angles;
    detail::applyLimits(machine, result);
    return result;
}

namespace {

/// A live tool going around what it cuts with C held still (DL-0066): the WCS turned by C, so X, Y
/// and Z are what is left. On the face C is the operation's; across the part, the tool's direction.
SolveResult solveLiveHeld(const Machine& machine, const toolpath::Toolpath& path) {
    SolveResult result;
    toolpath::Toolpath out = toolpath::expandCycles(path);
    const Vec3 toolAxis = out.moves.empty() ? Vec3::UnitZ() : out.moves.front().axis;
    out.liveAcross = std::abs(toolAxis.z()) <= 1.0 - 1e-9;
    const double c = out.liveAcross ? std::atan2(toolAxis.y(), toolAxis.x()) : path.liveC;
    const double cosC = std::cos(c);
    const double sinC = std::sin(c);
    const auto turned = [&](const Vec3& p) {
        return Vec3(cosC * p.x() + sinC * p.y(), -sinC * p.x() + cosC * p.y(), p.z());
    };
    IndexAngles q;
    q.c = c < 0.0 ? c + 2.0 * kPi : c;
    RotaryMotion motion;
    motion.axes = "C";
    motion.tcp = false;
    motion.start = q;
    out.start = turned(path.start);
    double furthestY = std::abs(out.start.y());
    for (toolpath::Move& m : out.moves) {
        if (m.kind != toolpath::MoveKind::Dwell) {
            m.end = turned(m.end);
            furthestY = std::max(furthestY, std::abs(m.end.y()));
        }
        if (m.isArc()) {
            m.center = turned(m.center);
        }
        m.axis = Vec3(std::cos(q.c), std::sin(q.c), 0.0);
        motion.angles.push_back(q);
    }
    if (furthestY > 1e-6 && !machine.hasYAxis()) {
        result.errors.push_back(fmt::format(
            "the toolpath goes {:.3f} mm off the spindle's centre in Y, and machine '{}' has no Y "
            "axis: use a machine with one, or polar interpolation on the part's face",
            furthestY, machine.name));
    }
    result.path = std::move(out);
    result.rotary = std::move(motion);
    detail::applyLimits(machine, result);
    return result;
}

/// A live tool around the part by cylindrical interpolation (DL-0074): X as the radius, Z, and C
/// going on past a turn, as the control has to take it. A run of pieces on one straight line
/// unrolled comes back as the one line it was, since the control interpolates there.
SolveResult solveLiveWrap(const Machine& machine, const toolpath::Toolpath& path) {
    SolveResult result;
    toolpath::Toolpath out = path;
    out.moves.clear();
    RotaryMotion motion;
    motion.axes = "C";
    motion.tcp = false;
    double c = std::atan2(path.start.y(), path.start.x());
    const auto angles = [&] {
        IndexAngles q;
        q.c = c;
        return q;
    };
    const auto unrolled = [&](const Vec3& p) {
        const double next = std::atan2(p.y(), p.x());
        c += std::remainder(next - c, 2.0 * kPi);
        return Vec3(p.head<2>().norm(), 0.0, p.z());
    };
    out.start = unrolled(path.start);
    motion.start = angles();
    Vec3 from = out.start;
    double fromC = c;
    for (const toolpath::Move& m : path.moves) {
        toolpath::Move next = m;
        if (m.kind == toolpath::MoveKind::Dwell) {
            next.end = from;
            next.axis = Vec3(std::cos(c), std::sin(c), 0.0);
            out.moves.push_back(next);
            motion.angles.push_back(angles());
            continue;
        }
        next.end = unrolled(m.end);
        next.axis = Vec3(std::cos(c), std::sin(c), 0.0);
        // In (radius, angle, z) at a length scale that makes them comparable.
        const Vec3 step(next.end.x() - from.x(), (c - fromC) * next.end.x(),
                        next.end.z() - from.z());
        if (!out.moves.empty()) {
            const toolpath::Move& last = out.moves.back();
            const double lastC = motion.angles.back().c;
            const double beforeC = motion.angles.size() > 1
                                       ? motion.angles[motion.angles.size() - 2].c
                                       : motion.start.c;
            const Vec3 lastFrom =
                out.moves.size() > 1 ? out.moves[out.moves.size() - 2].end : out.start;
            const Vec3 lastStep(last.end.x() - lastFrom.x(), (lastC - beforeC) * next.end.x(),
                                last.end.z() - lastFrom.z());
            const bool sameLine =
                last.kind == next.kind && last.feedRate == next.feedRate &&
                last.feedClass == next.feedClass && step.norm() > 1e-12 &&
                lastStep.norm() > 1e-12 && step.dot(lastStep) > 0.0 &&
                step.cross(lastStep).norm() <= 1e-9 * step.norm() * lastStep.norm();
            if (sameLine) {
                out.moves.back().end = next.end;
                out.moves.back().axis = next.axis;
                motion.angles.back() = angles();
                from = next.end;
                fromC = c;
                continue;
            }
        }
        out.moves.push_back(next);
        motion.angles.push_back(angles());
        from = next.end;
        fromC = c;
    }
    result.path = std::move(out);
    result.rotary = std::move(motion);
    detail::applyLimits(machine, result);
    return result;
}

/// The points of an arc along which to follow C (polar interpolation, #328): its samples and,
/// in order along it, the points between them where C can turn back. In any plane, where the arc
/// is furthest along X or Y (a quarter turn of its own), which is where C turns back on an arc in
/// ZX or YZ: there the tool moves along a line in XY. In XY, also where the line from the
/// spindle's axis touches a circle that leaves the axis out.
std::vector<Vec3> polarArcPoints(const Vec3& from, const toolpath::Move& arc, double tolerance) {
    const std::vector<Vec3> samples = toolpath::sampleArc(from, arc, tolerance);
    const Vec2 c = toolpath::planeCoords(arc.center, arc.plane);
    const Vec2 s = toolpath::planeCoords(from, arc.plane) - c;
    const double r = s.norm();
    const double sweep = toolpath::arcSweep(from, arc);
    if (samples.size() < 2 || r < 1e-12 || std::abs(sweep) < 1e-12) {
        return samples;
    }
    const double a0 = std::atan2(s.y(), s.x());
    std::vector<double> turnsBack{0.0, 0.5 * kPi, kPi, 1.5 * kPi};
    if (arc.plane == toolpath::ArcPlane::XY && c.norm() > r) {
        const double towards = std::atan2(-c.y(), -c.x()); // from the centre to the axis
        const double half = std::acos(r / c.norm());
        turnsBack.push_back(towards + half);
        turnsBack.push_back(towards - half);
    }
    // Positions along the arc, 0 to 1: the samples evenly, then the points where C turns back.
    std::vector<std::pair<double, Vec3>> along;
    for (std::size_t i = 0; i < samples.size(); ++i) {
        along.emplace_back(static_cast<double>(i) / static_cast<double>(samples.size() - 1),
                           samples[i]);
    }
    const double n0 = toolpath::planeNormal(from, arc.plane);
    const double n1 = toolpath::planeNormal(arc.end, arc.plane);
    for (const double a : turnsBack) {
        double turn = sweep > 0.0 ? a - a0 : a0 - a;
        turn -= 2.0 * kPi * std::floor(turn / (2.0 * kPi));
        if (turn <= std::abs(sweep)) {
            const double t = turn / std::abs(sweep);
            along.emplace_back(t, toolpath::fromPlaneCoords(c + r * Vec2(std::cos(a), std::sin(a)),
                                                            n0 + (n1 - n0) * t, arc.plane));
        }
    }
    std::stable_sort(along.begin(), along.end(),
                     [](const auto& p, const auto& q) { return p.first < q.first; });
    std::vector<Vec3> points;
    points.reserve(along.size());
    for (const auto& [t, p] : along) {
        points.push_back(p);
    }
    return points;
}

/// The way C turns along an arc in XY whose circle encloses the spindle's axis: always the arc's
/// own way, +1 counterclockwise and -1 clockwise; 0 for any other arc (#328).
int enclosingArcTurn(const Vec3& from, const toolpath::Move& arc) {
    if (arc.plane != toolpath::ArcPlane::XY) {
        return 0;
    }
    const Vec2 c = arc.center.head<2>();
    if (!(c.norm() < (from.head<2>() - c).norm())) {
        return 0;
    }
    const double sweep = toolpath::arcSweep(from, arc);
    return sweep > 0.0 ? 1 : sweep < 0.0 ? -1 : 0;
}

/// A live tool on the part's face by polar interpolation (DL-0066): rapids in X and C, with the
/// control's polar mode off, and feed moves in the WCS's X and Y for the control to turn into X and
/// C. A helix becomes lines, as controls differ on moving Z with an arc in that mode.
SolveResult solveLivePolar(const Machine& machine, const toolpath::Toolpath& path,
                           double tolerance) {
    SolveResult result;
    const toolpath::Toolpath src = toolpath::expandCycles(path);
    toolpath::Toolpath out = src;
    out.moves.clear();
    RotaryMotion motion;
    motion.axes = "C";
    motion.tcp = false;
    // A limited C goes the shortest way from each position to the next, as the control turns it,
    // and is checked against its limits (#328); a continuous one stays within a turn.
    const Axis* cAxis = machine.axis("C");
    const bool limitedC = cAxis && !cAxis->continuous;
    double turned = 0.0; // where C is, unwrapped
    double c = 0.0;      // C in the program: at the start and on each rapid
    const auto turnTo = [&](const Vec3& p) {
        if (p.head<2>().norm() > 1e-9) {
            turned += std::remainder(std::atan2(p.y(), p.x()) - turned, 2.0 * kPi);
        }
    };
    const auto angles = [&] {
        IndexAngles q;
        q.c = limitedC ? c : c - 2.0 * kPi * std::floor(c / (2.0 * kPi));
        return q;
    };
    const auto polarOf = [&](const Vec3& p) {
        turnTo(p);
        c = turned;
        return Vec3(p.head<2>().norm(), 0.0, p.z());
    };
    out.start = polarOf(src.start);
    motion.start = angles();
    // Each move's least and most C: in polar mode the control turns C along the feeds too.
    std::vector<std::pair<double, double>> sweep;
    const auto add = [&](toolpath::Move m, const Vec3& from) {
        double lo = turned;
        double hi = turned;
        if (m.kind == toolpath::MoveKind::Rapid) {
            m.end = polarOf(m.end);
        } else if (m.kind != toolpath::MoveKind::Dwell) {
            const std::vector<Vec3> points =
                m.isArc() ? polarArcPoints(from, m, tolerance) : std::vector<Vec3>{m.end};
            // Round the spindle's axis C turns the arc's way, though a step between two samples
            // would be shorter the other way.
            const int way = m.isArc() ? enclosingArcTurn(from, m) : 0;
            for (const Vec3& p : points) {
                const double before = turned;
                turnTo(p);
                if (way != 0 && (turned - before) * way < -1e-12) {
                    turned += 2.0 * kPi * way;
                }
                lo = std::min(lo, turned);
                hi = std::max(hi, turned);
            }
        }
        lo = std::min(lo, turned);
        hi = std::max(hi, turned);
        const IndexAngles q = angles();
        m.axis = Vec3(std::cos(q.c), std::sin(q.c), 0.0);
        out.moves.push_back(m);
        motion.angles.push_back(q);
        sweep.emplace_back(lo, hi);
    };
    Vec3 pos = src.start;
    for (const toolpath::Move& m : src.moves) {
        if (m.isArc() && std::abs(toolpath::planeNormal(m.end, m.plane) -
                                  toolpath::planeNormal(pos, m.plane)) > 1e-9) {
            const std::vector<Vec3> points = toolpath::sampleArc(pos, m, tolerance);
            for (std::size_t k = 1; k < points.size(); ++k) {
                toolpath::Move line = m;
                line.kind = toolpath::MoveKind::Linear;
                line.plane = toolpath::ArcPlane::XY;
                line.center = Vec3::Zero();
                line.end = points[k];
                add(line, points[k - 1]);
            }
        } else {
            add(m, pos);
        }
        if (m.kind != toolpath::MoveKind::Dwell) {
            pos = m.end;
        }
    }
    // Against the machine's travels and limits the feed moves stand where X and C take them.
    SolveResult limits;
    limits.path = out;
    for (toolpath::Move& m : limits.path.moves) {
        if (m.kind != toolpath::MoveKind::Rapid && m.kind != toolpath::MoveKind::Dwell) {
            m.kind = toolpath::MoveKind::Linear;
            m.end = Vec3(m.end.head<2>().norm(), 0.0, m.end.z());
        }
    }
    detail::applyLimits(machine, limits);
    result.errors = limits.errors;
    result.warnings = limits.warnings;
    if (limitedC) {
        // The fewest whole turns that keep all C turns within its limits; then each move's C
        // furthest beyond them, if any is, refuses it.
        double lo = motion.start.c;
        double hi = lo;
        for (const auto& [least, most] : sweep) {
            lo = std::min(lo, least);
            hi = std::max(hi, most);
        }
        const double min = cAxis->min * kPi / 180.0;
        const double max = cAxis->max * kPi / 180.0;
        const auto turns = detail::wholeTurns(lo, hi, min, max);
        const double by = turns ? 2.0 * kPi * std::clamp(0.0, turns->first, turns->second) : 0.0;
        motion.start.c += by;
        std::vector<IndexAngles> reached(motion.angles.size());
        for (std::size_t i = 0; i < motion.angles.size(); ++i) {
            motion.angles[i].c += by;
            const double least = sweep[i].first + by;
            const double most = sweep[i].second + by;
            reached[i].c = most - max > min - least ? most : least;
        }
        for (std::string& e : detail::rotaryLimitErrors(machine, "C", motion.start, reached)) {
            result.errors.push_back(std::move(e));
        }
    }
    result.path = std::move(out);
    result.rotary = std::move(motion);
    return result;
}

/// Where a live tool's position is on a lathe that turns the part by C (DL-0063): C turns what
/// the tool goes for into the plane of X, then X (radius) and Z, and Y where the tool's axis does
/// not cross the spindle's. Along Z, C turns the hole onto +X and X is its radius; on the axis C
/// stays where it was. Across the part, C turns the tool's axis onto +X and Y is what is left.
struct LivePlace {
    double c = 0.0; ///< (-pi, pi], as atan2 gives it

    Vec3 operator()(const Vec3& p, const Vec3& axis) {
        if (std::abs(axis.z()) > 1.0 - 1e-9) {
            const double r = p.head<2>().norm();
            if (r > 1e-9) {
                c = std::atan2(p.y(), p.x());
            }
            return Vec3(r, 0.0, p.z());
        }
        c = std::atan2(axis.y(), axis.x());
        return Vec3(std::cos(c) * p.x() + std::sin(c) * p.y(),
                    -std::sin(c) * p.x() + std::cos(c) * p.y(), p.z());
    }

    /// C as the program has it, in [0, 360) degrees.
    double angle() const { return c < 0.0 ? c + 2.0 * kPi : c; }
};

/// How far C turns from `from` to `to` [rad]: the shortest way round, as the control turns the
/// spindle to a C word between 0 and 360 degrees (#432), in [-pi, pi].
double cTurn(double from, double to) {
    return std::remainder(to - from, 2.0 * kPi);
}

/// A position of the machine as the part sees it: `q` (LivePlace's) with the part turned to `c`.
Vec3 inPart(const Vec3& q, double c) {
    return Vec3(std::cos(c) * q.x() - std::sin(c) * q.y(),
                std::sin(c) * q.x() + std::cos(c) * q.y(), q.z());
}

/// A live tool's toolpath on a lathe, from the WCS to the machine (DL-0063), placed by LivePlace.
/// Each move's `axis` holds (cos C, sin C, 0), for checking the program's C words against
/// (post::compareBackplot). Rapids that go on turning C the same way, as followC makes of one,
/// are one move again: the machine makes them as one, the shortest way round (#432).
SolveResult solveLiveLathe(const Machine& machine, const toolpath::Toolpath& path) {
    SolveResult result;
    toolpath::Toolpath out = toolpath::expandCycles(path);
    RotaryMotion motion;
    motion.axes = "C";
    motion.tcp = false;
    LivePlace place;
    const auto angles = [&] {
        IndexAngles q;
        q.c = place.angle();
        return q;
    };
    const Vec3 firstAxis = out.moves.empty() ? Vec3::UnitZ() : out.moves.front().axis;
    out.start = place(path.start, firstAxis);
    motion.start = angles();
    double furthestY = 0.0;
    std::vector<toolpath::Move> moves;
    moves.reserve(out.moves.size());
    // The machine's axes at the end of the last move kept, and at its start.
    const auto joint = [](const Vec3& p, double c) {
        return Eigen::Vector4d(p.x(), p.y(), p.z(), c);
    };
    Eigen::Vector4d from = joint(out.start, motion.start.c);
    for (toolpath::Move m : out.moves) {
        if (m.kind != toolpath::MoveKind::Dwell) {
            m.end = place(m.end, m.axis);
            furthestY = std::max(furthestY, std::abs(m.end.y()));
        }
        const IndexAngles q = angles();
        m.axis = Vec3(std::cos(q.c), std::sin(q.c), 0.0);
        if (!moves.empty() && moves.back().kind == toolpath::MoveKind::Rapid &&
            m.kind == toolpath::MoveKind::Rapid) {
            const Eigen::Vector4d last = joint(moves.back().end, motion.angles.back().c);
            Eigen::Vector4d a = last - from;
            Eigen::Vector4d b = joint(m.end, q.c) - last;
            const double aTurn = cTurn(from.w(), last.w());
            const double bTurn = cTurn(last.w(), q.c);
            a.w() = aTurn;
            b.w() = bTurn;
            const double s = a.dot(b) / std::max(a.squaredNorm(), 1e-300);
            const Eigen::Vector4d off = (b - s * a).cwiseAbs();
            // Within 1e-5: a toolpath read back from the project's cache has its points rounded
            // to 1e-6 mm, and its pieces of a link must still post as the one move they were
            // (#432's follow-up). Near the axis that rounding turns C further: by up to 1.5e-6
            // over the radius of the run's first two ends. C must go on turning the same way,
            // and no further than half a turn: the machine turns the shortest way to the end's C.
            const double nearest = std::min(from.head<2>().norm(), last.head<2>().norm());
            const double cSlack = 1e-5 + 1.5e-6 * (1.0 + s) / std::max(nearest, 1e-3);
            if (std::abs(aTurn) > 1e-12 && std::abs(bTurn) > 1e-12 && aTurn * bTurn > 0.0 &&
                std::abs(aTurn + bTurn) < kPi && s > 0.0 && off.head<3>().maxCoeff() < 1e-5 &&
                off.w() < cSlack) {
                moves.back() = m;
                motion.angles.back() = q;
                continue;
            }
        }
        from = moves.empty() ? joint(out.start, motion.start.c)
                             : joint(moves.back().end, motion.angles.back().c);
        moves.push_back(m);
        motion.angles.push_back(q);
    }
    out.moves = std::move(moves);
    if (furthestY > 1e-6 && !machine.hasYAxis()) {
        result.errors.push_back(fmt::format(
            "the toolpath goes {:.3f} mm off the spindle's centre in Y, and machine '{}' has no Y "
            "axis: use a machine with one, or a hole across the part that crosses its axis",
            furthestY, machine.name));
    }
    result.path = std::move(out);
    result.rotary = std::move(motion);
    detail::applyLimits(machine, result);
    return result;
}

} // namespace

toolpath::Toolpath followC(const toolpath::Toolpath& path, double tolerance) {
    if (!path.live || path.liveAxes != toolpath::LiveAxes::None) {
        return path;
    }
    // The largest turn of C between two points of a rapid: within `tolerance` of the circle at
    // the radius it goes round at, and no more than 10 degrees. Where the radius changes too,
    // `pieces` takes more until each piece keeps within `tolerance` of the spiral (#388).
    const double most = 10.0 * kPi / 180.0;
    const auto stepAt = [&](double radius) {
        return radius > tolerance ? std::min(most, 2.0 * std::acos(1.0 - tolerance / radius))
                                  : most;
    };
    // How far a point is from the segment from `a` to `b`.
    const auto offSegment = [](const Vec3& p, const Vec3& a, const Vec3& b) {
        const Vec3 d = b - a;
        const double len2 = d.squaredNorm();
        const double t = len2 > 0.0 ? std::clamp((p - a).dot(d) / len2, 0.0, 1.0) : 0.0;
        return (p - (a + t * d)).norm();
    };
    // The number of pieces of the path `at` from t = 0 to 1 that keep within `tolerance` of
    // it, from `n` up, doubling, checked at points between each piece's ends.
    const auto pieces = [&](const auto& pathAt, int n) {
        constexpr int kChecks = 8;
        constexpr int kMost = 1 << 14;
        for (; n < kMost; n *= 2) {
            bool within = true;
            for (int k = 0; k < n && within; ++k) {
                const Vec3 a = pathAt(static_cast<double>(k) / n);
                const Vec3 b = pathAt(static_cast<double>(k + 1) / n);
                for (int j = 1; j < kChecks && within; ++j) {
                    const double t = (k + static_cast<double>(j) / kChecks) / n;
                    within = offSegment(pathAt(t), a, b) <= tolerance;
                }
            }
            if (within) {
                break;
            }
        }
        return n;
    };
    toolpath::Toolpath out = path;
    out.moves.clear();
    out.moves.reserve(path.moves.size());
    LivePlace place;
    Vec3 axis = path.moves.empty() ? Vec3::UnitZ() : path.moves.front().axis;
    Vec3 at = place(path.start, axis); // where the machine is, LivePlace's
    // A rapid to `end`, the tool along `endAxis`: the machine moves its axes together, C, X and Z
    // from one end to the other, which the pieces before the move itself follow.
    const auto rapid = [&](const toolpath::Move& m, const Vec3& end, const Vec3& endAxis) {
        const double c0 = place.angle();
        const bool along0 = std::abs(axis.z()) > 1.0 - 1e-9;
        const bool along1 = std::abs(endAxis.z()) > 1.0 - 1e-9;
        const Vec3 q0 = at;
        const Vec3 q1 = place(end, endAxis);
        // The shortest way round, as the control turns C to the program's word (#432).
        const double turn = cTurn(c0, place.angle());
        if (along0 == along1 && std::abs(turn) > 1e-9) {
            const double radius = std::max(q0.head<2>().norm(), q1.head<2>().norm());
            const auto pathAt = [&](double t) {
                return inPart(q0 + t * (q1 - q0), c0 + t * turn);
            };
            const int n = pieces(
                pathAt,
                std::max(1, static_cast<int>(std::ceil(std::abs(turn) / stepAt(radius) - 1e-9))));
            for (int k = 1; k < n; ++k) {
                const double t = static_cast<double>(k) / n;
                const double c = c0 + t * turn;
                toolpath::Move piece = m;
                piece.end = pathAt(t);
                piece.axis = along1 ? endAxis : Vec3(std::cos(c), std::sin(c), 0.0);
                out.moves.push_back(piece);
            }
        }
        at = q1;
        axis = endAxis;
    };
    for (const toolpath::Move& m : path.moves) {
        if (m.kind == toolpath::MoveKind::Rapid) {
            rapid(m, m.end, m.axis);
        } else if (m.kind == toolpath::MoveKind::Cycle) {
            // A canned cycle goes to its hole at the height the tool is at (above its R plane),
            // then down: made a rapid of its own where C turns on the way.
            const toolpath::DrillCycle& c = path.cycles.at(static_cast<std::size_t>(m.cycle));
            const Vec3 above(m.end.x(), m.end.y(), std::max(at.z(), c.retractZ));
            LivePlace there = place;
            there(above, m.axis);
            if (std::abs(cTurn(place.angle(), there.angle())) > 1e-9) {
                toolpath::Move link;
                link.kind = toolpath::MoveKind::Rapid;
                link.feedClass = toolpath::FeedClass::Rapid;
                link.end = above;
                link.axis = m.axis;
                rapid(link, above, m.axis);
                out.moves.push_back(link);
            }
            at = place(Vec3(m.end.x(), m.end.y(), c.retractZ), m.axis);
            axis = m.axis;
        } else if (m.kind != toolpath::MoveKind::Dwell) {
            at = place(m.end, m.axis);
            axis = m.axis;
        }
        out.moves.push_back(m);
    }
    return out;
}

SolveResult solve(const Machine& machine, const toolpath::Toolpath& path,
                  const Transform3& wcsInTable, const SolveOptions& options) {
    if (machine.isLathe() && path.liveAxes == toolpath::LiveAxes::Polar) {
        return solveLivePolar(machine, path, std::max(1e-4, options.tolerance / 2.0));
    }
    if (machine.isLathe() && path.liveAxes == toolpath::LiveAxes::HeldC) {
        return solveLiveHeld(machine, path);
    }
    if (machine.isLathe() && path.liveAxes == toolpath::LiveAxes::Wrap) {
        return solveLiveWrap(machine, path);
    }
    if (machine.isLathe() && path.live) {
        return solveLiveLathe(machine, path);
    }
    if (!toolpath::isMultiAxis(path)) {
        return solve(machine, path, Mat3(wcsInTable.linear()));
    }
    SolveResult result;
    result.path = path;
    if (!machine.hasRotary()) {
        result.errors.push_back("the toolpath tilts the tool; this machine has no rotary axes");
        return result;
    }
    if (machine.isLathe()) {
        result.errors.push_back("multi-axis milling needs a milling machine");
        return result;
    }
    const bool hasCycles = std::any_of(path.moves.begin(), path.moves.end(),
                                       [](const Move& m) { return m.kind == MoveKind::Cycle; });
    if (hasCycles) {
        result.errors.push_back("canned cycles are not supported in multi-axis toolpaths");
        return result;
    }

    // Straight moves only: arcs are split, turning their axis from the previous move's.
    std::vector<Move> moves;
    {
        Vec3 pos = path.start;
        Vec3 axis = toolpath::axisBefore(path, 0);
        for (const Move& m : path.moves) {
            if (m.isArc()) {
                const std::vector<Vec3> pts =
                    toolpath::sampleArc(pos, m, std::max(1e-4, options.tolerance / 2.0));
                for (std::size_t i = 1; i < pts.size(); ++i) {
                    Move lm = m;
                    lm.kind = MoveKind::Linear;
                    lm.end = pts[i];
                    lm.axis = toolpath::slerp(
                        axis, m.axis, static_cast<double>(i) / static_cast<double>(pts.size() - 1));
                    moves.push_back(lm);
                }
            } else {
                moves.push_back(m);
            }
            if (m.kind != MoveKind::Dwell) {
                pos = m.end;
                axis = m.axis;
            }
        }
    }

    const Mat3 R = wcsInTable.linear();
    std::vector<Vec3> axes;
    axes.reserve(moves.size());
    for (const Move& m : moves) {
        axes.push_back((R * m.axis).normalized());
    }
    const RotaryPlan plan = planRotary(machine, axes, clearRapids(path.start, moves));
    if (!plan.errors.empty()) {
        result.errors = plan.errors;
        return result;
    }

    RotaryMotion motion;
    motion.axes = machine.rotaryAxes();
    motion.tcp = options.tcp;
    motion.start = plan.start;
    toolpath::Toolpath& out = result.path;
    out.moves.clear();
    out.cycles.clear();

    // Reference point of machine positions: the table centre when the table turns, else the
    // WCS origin.
    const Vec3 ref = machine.hasTableRotary() ? Vec3::Zero() : Vec3(wcsInTable.translation());
    const double L = options.toolLength;
    auto position = [&](const Vec3& pWcs, const IndexAngles& ang) -> Vec3 {
        if (options.tcp) {
            return R * pWcs;
        }
        return machinePosition(machine, ang, wcsInTable * pWcs - ref, L);
    };
    out.start = position(path.start, plan.start);

    auto emit = [&](const Move& tmpl, const Vec3& pWcs, const Vec3& uWcs, const IndexAngles& ang,
                    double time) {
        Move m = tmpl;
        const Vec3 from = out.moves.empty() ? out.start : out.moves.back().end;
        const IndexAngles& before = motion.angles.empty() ? motion.start : motion.angles.back();
        m.end = position(pWcs, ang);
        m.axis = (R * uWcs).normalized();
        if (!options.tcp && m.kind == MoveKind::Linear && time > 0.0 &&
            jointStep(before, ang) > 1e-12) {
            // Posted with inverse-time feeds: keep the equivalent feed along the programmed
            // positions (what a back-plot of the program sees).
            m.feedRate = (m.end - from).norm() / time;
        }
        out.moves.push_back(m);
        motion.angles.push_back(ang);
        motion.times.push_back(time);
    };

    // Splits a move until the machine's linear interpolation of its axes keeps the tip within
    // the tolerance (no tool centre point control).
    std::function<void(const Move&, const Vec3&, const Vec3&, const IndexAngles&, const Vec3&,
                       const Vec3&, const IndexAngles&, double, int)>
        segment = [&](const Move& tmpl, const Vec3& p0, const Vec3& u0, const IndexAngles& a0,
                      const Vec3& p1, const Vec3& u1, const IndexAngles& a1, double time,
                      int depth) {
            if (!options.tcp && depth < 12 && tmpl.kind == MoveKind::Linear &&
                jointStep(a0, a1) > 1e-12) {
                const IndexAngles am{(a0.a + a1.a) / 2.0, (a0.b + a1.b) / 2.0, (a0.c + a1.c) / 2.0};
                const Vec3 xm = 0.5 * (position(p0, a0) + position(p1, a1));
                const Vec3 tip = tipFromMachine(machine, am, xm, L) + ref;
                const Vec3 pm = 0.5 * (p0 + p1);
                if ((tip - wcsInTable * pm).norm() > options.tolerance) {
                    const Vec3 um = toolpath::slerp(u0, u1, 0.5);
                    const auto sols = axisSolutions(machine, R * um, &a0);
                    if (!sols.empty()) {
                        const IndexAngles mid =
                            *std::min_element(sols.begin(), sols.end(),
                                              [&](const IndexAngles& x, const IndexAngles& y) {
                                                  return jointStep(a0, x) + jointStep(x, a1) <
                                                         jointStep(a0, y) + jointStep(y, a1);
                                              });
                        segment(tmpl, p0, u0, a0, pm, um, mid, time / 2.0, depth + 1);
                        segment(tmpl, pm, um, mid, p1, u1, a1, time / 2.0, depth + 1);
                        return;
                    }
                }
            }
            emit(tmpl, p1, u1, a1, time);
        };

    Vec3 p = path.start;
    Vec3 u = moves.empty() ? Vec3::UnitZ() : moves.front().axis;
    IndexAngles a = plan.start;
    int swings = 0;
    std::size_t firstSwing = 0;
    for (std::size_t k = 0; k < moves.size(); ++k) {
        const Move& m = moves[k];
        const IndexAngles& next = plan.angles[k];
        if (m.kind == MoveKind::Dwell) {
            emit(m, p, u, a, 0.0);
            continue;
        }
        const double length = (m.end - p).norm();
        const double time =
            m.kind != MoveKind::Rapid && m.feedRate > 0.0 ? length / m.feedRate : 0.0;
        if (m.kind != MoveKind::Rapid && jointStep(a, next) > options.maxRotaryStep) {
            if (swings++ == 0) {
                firstSwing = k;
            }
        }
        segment(m, p, u, a, m.end, m.axis, next, time, 0);
        p = m.end;
        u = m.axis;
        a = next;
    }
    if (swings > 0) {
        result.warnings.push_back(fmt::format(
            "the rotary axes swing by more than {:.0f} degrees within {} feed move(s), first at "
            "move {} (near a singular tool axis); check the motion",
            degrees(options.maxRotaryStep), swings, firstSwing + 1));
    }
    result.rotary = std::move(motion);
    detail::applyLimits(machine, result);
    return result;
}

RotaryTrack rotaryTrack(const Machine& machine, const toolpath::Toolpath& path,
                        const Transform3& wcsInTable, const IndexAngles* index) {
    RotaryTrack track;
    if (index) {
        track.start = *index;
        track.angles.assign(path.moves.size(), *index);
        return track;
    }
    const Mat3 r = wcsInTable.linear();
    if (toolpath::isMultiAxis(path) && machine.hasRotary()) {
        std::vector<Vec3> axes;
        axes.reserve(path.moves.size());
        for (const auto& m : path.moves) {
            axes.push_back((r * m.axis).normalized());
        }
        RotaryPlan plan = planRotary(machine, axes, clearRapids(path.start, path.moves));
        track.start = plan.start;
        track.angles = std::move(plan.angles);
        track.errors = std::move(plan.errors);
        track.angles.resize(path.moves.size(), track.start);
        return track;
    }
    if (machine.canIndex()) {
        if (const auto setupIndex = indexAngles(machine, r.col(2))) {
            track.start = *setupIndex;
        }
    }
    track.angles.assign(path.moves.size(), track.start);
    return track;
}

Transform3 mountedWcs(const Machine& machine, const toolpath::Toolpath& path,
                      const Transform3& wcsInTable) {
    if (machine.canIndex() || (toolpath::isMultiAxis(path) && machine.hasRotary())) {
        return wcsInTable;
    }
    Transform3 square = Transform3::Identity();
    square.translation() = wcsInTable.translation();
    return square;
}

} // namespace ocam::machine
