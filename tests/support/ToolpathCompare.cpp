// SPDX-FileCopyrightText: OxCAM contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#include "ToolpathCompare.hpp"

#include <fmt/format.h>

#include <algorithm>
#include <cmath>

namespace ocam::toolpath {

std::optional<std::string> compareToolpaths(const Toolpath& expected, const Toolpath& actual,
                                            double tol) {
    auto near = [tol](double a, double b) {
        return std::abs(a - b) <= tol * std::max(1.0, std::abs(a));
    };
    auto nearV = [&](const Vec3& a, const Vec3& b) {
        return near(a.x(), b.x()) && near(a.y(), b.y()) && near(a.z(), b.z());
    };
    auto fmtV = [](const Vec3& v) {
        return fmt::format("({:.6f}, {:.6f}, {:.6f})", v.x(), v.y(), v.z());
    };

    if (expected.compensation != actual.compensation) {
        return std::string("compensation differs");
    }
    if (expected.transfer.has_value() != actual.transfer.has_value() ||
        (expected.transfer && (!near(expected.transfer->pickZ2, actual.transfer->pickZ2) ||
                               !near(expected.transfer->approachZ2, actual.transfer->approachZ2) ||
                               !near(expected.transfer->feed, actual.transfer->feed) ||
                               expected.transfer->sync != actual.transfer->sync ||
                               expected.transfer->partOff != actual.transfer->partOff))) {
        return std::string("transfer differs");
    }
    if (!nearV(expected.start, actual.start)) {
        return "start differs: " + fmtV(expected.start) + " vs " + fmtV(actual.start);
    }
    const std::size_t n = std::min(expected.moves.size(), actual.moves.size());
    for (std::size_t i = 0; i < n; ++i) {
        const Move& e = expected.moves[i];
        const Move& a = actual.moves[i];
        if (e.kind != a.kind || e.feedClass != a.feedClass) {
            return fmt::format("move {}: kind/class {} {} vs {} {}", i, toString(e.kind),
                               toString(e.feedClass), toString(a.kind), toString(a.feedClass));
        }
        if (!nearV(e.end, a.end)) {
            return fmt::format("move {}: end {} vs {}", i, fmtV(e.end), fmtV(a.end));
        }
        if (!nearV(e.axis, a.axis)) {
            return fmt::format("move {}: tool axis {} vs {}", i, fmtV(e.axis), fmtV(a.axis));
        }
        if (e.isArc() && e.plane != a.plane) {
            return fmt::format("move {}: arc plane differs", i);
        }
        if (e.isArc() && !nearV(e.center, a.center)) {
            return fmt::format("move {}: centre {} vs {}", i, fmtV(e.center), fmtV(a.center));
        }
        if (!near(e.feedRate, a.feedRate) || !near(e.dwell, a.dwell) || e.cycle != a.cycle) {
            return fmt::format("move {}: feed/dwell/cycle differ", i);
        }
        if (e.orient.has_value() != a.orient.has_value() ||
            (e.orient && !near(*e.orient, *a.orient))) {
            return fmt::format("move {}: spindle orientation differs", i);
        }
        if (e.probe != a.probe || e.measure != a.measure) {
            return fmt::format("move {}: probing cycle or measuring differ", i);
        }
        if (e.function != a.function) {
            return fmt::format("move {}: machine function {} vs {}", i, toString(e.function),
                               toString(a.function));
        }
    }
    if (expected.moves.size() != actual.moves.size()) {
        return fmt::format("move count {} vs {}", expected.moves.size(), actual.moves.size());
    }
    if (expected.cycles.size() != actual.cycles.size()) {
        return fmt::format("cycle count {} vs {}", expected.cycles.size(), actual.cycles.size());
    }
    for (std::size_t i = 0; i < expected.cycles.size(); ++i) {
        const DrillCycle& e = expected.cycles[i];
        const DrillCycle& a = actual.cycles[i];
        if (e.type != a.type || !near(e.topZ, a.topZ) || !near(e.bottomZ, a.bottomZ) ||
            !near(e.retractZ, a.retractZ) || !near(e.peck, a.peck) ||
            !near(e.feedRate, a.feedRate) || !near(e.dwell, a.dwell) || !near(e.pitch, a.pitch) ||
            !near(e.shift.x(), a.shift.x()) || !near(e.shift.y(), a.shift.y()) ||
            !near(e.orient, a.orient)) {
            return fmt::format("cycle {} differs", i);
        }
    }
    if (expected.probes.size() != actual.probes.size()) {
        return fmt::format("probing cycle count {} vs {}", expected.probes.size(),
                           actual.probes.size());
    }
    for (std::size_t i = 0; i < expected.probes.size(); ++i) {
        const ProbeCycle& e = expected.probes[i];
        const ProbeCycle& a = actual.probes[i];
        if (e.feature != a.feature || !nearV(e.nominal, a.nominal) ||
            !nearV(e.direction, a.direction) || !near(e.size, a.size) ||
            e.workOffset != a.workOffset || e.axes != a.axes || !near(e.tolerance, a.tolerance) ||
            !near(e.approach, a.approach) || !near(e.overtravel, a.overtravel) ||
            !near(e.fastFeed, a.fastFeed) || !near(e.measureFeed, a.measureFeed) ||
            !near(e.stylusDiameter, a.stylusDiameter) || !near(e.triggerOffset, a.triggerOffset)) {
            return fmt::format("probing cycle {} differs", i);
        }
    }
    return std::nullopt;
}

} // namespace ocam::toolpath
