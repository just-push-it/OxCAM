// SPDX-FileCopyrightText: OxCAM contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#include "ocam/machine/Link.hpp"

#include "ocam/machine/Turret.hpp"

#include <ocam/toolpath/Toolpath.hpp>

#include <algorithm>
#include <cmath>
#include <limits>

namespace ocam::machine {

namespace {

constexpr double kSame = 1e-6;
constexpr double kUnset = std::numeric_limits<double>::quiet_NaN();

bool sameXYZ(const Vec3& a, const Vec3& b) {
    for (int k = 0; k < 3; ++k) {
        if (std::isnan(a[k]) != std::isnan(b[k]) ||
            (!std::isnan(a[k]) && std::abs(a[k] - b[k]) > 0.0)) {
            return false;
        }
    }
    return true;
}

} // namespace

bool LinkStep::operator==(const LinkStep& other) const {
    return kind == other.kind && sameXYZ(target, other.target);
}

std::string_view toString(LinkStep::Kind kind) noexcept {
    switch (kind) {
    case LinkStep::Kind::HomeZ:
        return "Z home";
    case LinkStep::Kind::ToolChange:
        return "the tool change";
    case LinkStep::Kind::WorkOffset:
        return "the work offset";
    case LinkStep::Kind::Index:
        return "the index";
    case LinkStep::Kind::Rapid:
        return "the rapid";
    case LinkStep::Kind::ToolLength:
        return "the approach";
    }
    return "the rapid";
}

std::vector<LinkStep> operationLink(const LinkFrom& from, const LinkTo& to,
                                    const LinkRules& rules) {
    using Kind = LinkStep::Kind;
    std::vector<LinkStep> steps;
    const bool toolChange = to.tool != from.tool;
    if (toolChange) {
        // A turret clear of it all (DL-0067); after raw G-code, from wherever it left the tool.
        if ((rules.indexAtHome && from.tool >= 0) || from.unknown) {
            steps.push_back({Kind::HomeZ});
        }
        steps.push_back({Kind::ToolChange});
    }
    const std::optional<IndexAngles> current = to.live ? std::nullopt : from.index;
    const bool reindex = to.index && to.index != current;
    // Clear the part before turning it; after raw G-code, from wherever it left the tool.
    const bool homed = !toolChange && ((reindex && from.positioned && !to.live) || from.unknown);
    if (homed) {
        steps.push_back({Kind::HomeZ});
    }
    // The work offset is the caller's to compare: it is set on every tool change and whenever it
    // changes, so the step is always listed after a tool change, here.
    if (toolChange) {
        steps.push_back({Kind::WorkOffset});
    }
    if (reindex) {
        steps.push_back({Kind::Index});
    }

    const Vec3 xy(to.start.x(), to.start.y(), kUnset);
    const Vec3 z(kUnset, kUnset, to.start.z());
    const Kind last = toolChange || to.toolLength || from.unknown ? Kind::ToolLength : Kind::Rapid;
    if (rules.latheApproach) {
        // Along Z first, unless that would go through the part (DL-0067).
        const bool homeFirst = toolChange && rules.indexAtHome;
        const bool zFirst = !(from.end && !homeFirst && approachOutFirst(*from.end, to.start));
        if (zFirst) {
            steps.push_back({last, z});
            steps.push_back({Kind::Rapid, xy});
        } else {
            steps.push_back({Kind::Rapid, xy});
            steps.push_back({last, to.start});
        }
        return steps;
    }
    // A mill: over the start, then down. With the same tool and index it goes over from where
    // the last toolpath ended, but never lower than the start: up to it first when it is higher.
    if (!toolChange && !homed && from.end && to.start.z() > from.end->z() + kSame) {
        steps.push_back({Kind::Rapid, z});
    }
    steps.push_back({Kind::Rapid, xy});
    steps.push_back({last, to.start});
    return steps;
}

bool changesTool(const std::vector<LinkStep>& link) noexcept {
    return std::any_of(link.begin(), link.end(),
                       [](const LinkStep& s) { return s.kind == LinkStep::Kind::ToolChange; });
}

double MillMotion::duration() const noexcept {
    double t = 0.0;
    for (const MillStep& s : steps) {
        t += s.duration;
    }
    return t;
}

AxisPosition MillMotion::at(double seconds, std::size_t* step) const {
    AxisPosition position = start;
    double left = seconds;
    for (std::size_t k = 0; k < steps.size(); ++k) {
        const MillStep& s = steps[k];
        if (left < s.duration && s.duration > 0.0) {
            if (step) {
                *step = k;
            }
            return lerpAxes(position, s.to, std::max(left, 0.0) / s.duration);
        }
        left -= s.duration;
        position = s.to;
    }
    if (step) {
        *step = steps.size();
    }
    return position;
}

double homeZ(const Machine& machine) {
    const Axis* z = machine.axis("Z");
    return z ? z->max : 0.0;
}

double rapidDuration(const Machine& machine, const AxisPosition& from, const AxisPosition& to) {
    const double fallback =
        machine.rapidRate > 0.0 ? machine.rapidRate : toolpath::MachineLimits{}.rapidRate;
    auto rate = [&](std::string_view name) {
        const Axis* axis = machine.axis(name);
        return axis && axis->maxRate > 0.0 ? axis->maxRate : fallback;
    };
    double time = 0.0;
    const char* const linear[] = {"X", "Y", "Z"};
    for (int k = 0; k < 3; ++k) {
        time = std::max(time, std::abs(to.linear[k] - from.linear[k]) / rate(linear[k]));
    }
    const double degrees = 180.0 / kPi;
    time = std::max(time, std::abs(to.rotary.a - from.rotary.a) * degrees / rate("A"));
    time = std::max(time, std::abs(to.rotary.b - from.rotary.b) * degrees / rate("B"));
    time = std::max(time, std::abs(to.rotary.c - from.rotary.c) * degrees / rate("C"));
    return time;
}

ToolPose toolPoseAt(const MachineModel& model, const AxisPosition& position,
                    std::string_view carrier, const Transform3& wcs, double gaugeLength) {
    const ModelPose pose = poseAt(model, position);
    const Vec3 axis = pose.spindle.linear().col(2);
    const Vec3 tip = pose.spindle.translation() - gaugeLength * axis;
    const Transform3 toWcs = (pose.carried(model, carrier) * wcs).inverse();
    return {toWcs * tip, (toWcs.linear() * axis).normalized()};
}

MillMotion millMotion(const Machine& machine, const MillLinkInput& input) {
    using Kind = LinkStep::Kind;
    MillMotion motion;
    motion.gaugeBefore = input.from ? input.gaugeBefore : input.gaugeAfter;
    motion.gaugeAfter = input.gaugeAfter;
    const double home = homeZ(machine);
    // The program's start: at the tool change position over the first start.
    AxisPosition at;
    if (input.from) {
        at = *input.from;
    } else {
        at = input.start;
        at.linear.z() = home;
    }
    motion.start = at;

    LinkFrom from;
    from.tool = input.from ? input.toolBefore : -1;
    if (input.from) {
        from.end = input.from->linear;
        from.positioned = true;
        if (input.indexed) {
            from.index = input.from->rotary;
        }
    }
    LinkTo to;
    to.tool = input.toolAfter;
    to.start = input.start.linear;
    if (input.indexed) {
        to.index = input.start.rotary;
    }
    const std::vector<LinkStep> link = operationLink(from, to, {});

    auto step = [&](Kind kind, const AxisPosition& next, double extra = 0.0) {
        motion.steps.push_back({kind, next, rapidDuration(machine, at, next) + extra});
        at = next;
    };
    motion.toolFrom = 0;
    for (const LinkStep& s : link) {
        switch (s.kind) {
        case Kind::HomeZ: {
            AxisPosition next = at;
            next.linear.z() = home;
            step(s.kind, next);
            break;
        }
        case Kind::ToolChange: {
            // M06 takes Z to the tool change position, then the tools swap there at once: the
            // machine's tool change time is for cycle time estimates (toolChangeEstimate), not
            // a wait in the playback (#172).
            AxisPosition next = at;
            next.linear.z() = home;
            step(s.kind, next);
            motion.steps.push_back({s.kind, at, 0.0});
            motion.toolFrom = motion.steps.size();
            // The new tool at the same Z: its tip stands where its own length puts it.
            break;
        }
        case Kind::WorkOffset:
            break;
        case Kind::Index: {
            AxisPosition next = at;
            next.rotary = input.start.rotary;
            step(s.kind, next);
            break;
        }
        case Kind::Rapid:
        case Kind::ToolLength: {
            AxisPosition next = at;
            for (int k = 0; k < 3; ++k) {
                if (!std::isnan(s.target[k])) {
                    next.linear[k] = input.start.linear[k];
                }
            }
            step(s.kind, next);
            break;
        }
        }
    }
    return motion;
}

} // namespace ocam::machine
