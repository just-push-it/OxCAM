// SPDX-FileCopyrightText: OxCAM contributors
// SPDX-License-Identifier: GPL-3.0-or-later
//
// The replay that the clearing tests read the load from (CutterReplay), on cuts of a known load.

#include "CutterReplay.hpp"

#include <ocam/foundation/Units.hpp>

#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_floating_point.hpp>

#include <algorithm>
#include <cstddef>
#include <vector>

using namespace ocam;
using namespace ocam::toolpath;
using Catch::Matchers::WithinAbs;

namespace {

void addMove(Toolpath& path, MoveKind kind, FeedClass feedClass, const Vec3& end) {
    Move move;
    move.kind = kind;
    move.feedClass = feedClass;
    move.end = end;
    path.moves.push_back(move);
}

/// A lap round the origin from where the tool stands on the X axis, down to height `z`.
void addLap(Toolpath& path, FeedClass feedClass, double z) {
    const Vec3 from = path.moves.empty() ? path.start : path.moves.back().end;
    addMove(path, MoveKind::ArcCCW, feedClass, Vec3(-from.x(), 0.0, 0.5 * (from.z() + z)));
    path.moves.back().center = Vec3(0.0, 0.0, from.z());
    addMove(path, MoveKind::ArcCCW, feedClass, Vec3(from.x(), 0.0, z));
    path.moves.back().center = Vec3(0.0, 0.0, 0.5 * (from.z() + z));
}

} // namespace

TEST_CASE("cutter replay: a lap round the entry's centre counts once the tool has left it",
          "[toolpath]") {
    // A 6 mm end mill goes down a helix of 2 mm radius and turns once at depth: a hole of 5 mm
    // radius.
    Toolpath path;
    path.start = Vec3(2.0, 0.0, 1.0);
    addLap(path, FeedClass::Ramp, -2.0);
    addLap(path, FeedClass::Cut, -2.0);
    const std::size_t entry = path.moves.size();

    // With its centre 4 mm out, the hole's edge crosses the tool's straight ahead (3, 4 and 5 mm):
    // the outer half of its front cuts.
    double z = -2.0;
    double expected = 90.0;
    SECTION("after a feed") {
        addMove(path, MoveKind::Linear, FeedClass::Cut, Vec3(4.0, 0.0, z));
    }
    SECTION("after a lift") {
        addMove(path, MoveKind::Rapid, FeedClass::Rapid, Vec3(2.0, 0.0, 1.0));
        addMove(path, MoveKind::Rapid, FeedClass::Rapid, Vec3(4.0, 0.0, 1.0));
        addMove(path, MoveKind::Linear, FeedClass::Plunge, Vec3(4.0, 0.0, z));
    }
    SECTION("straight down, into the solid") {
        z = -4.0;
        expected = 180.0;
        addMove(path, MoveKind::Linear, FeedClass::Plunge, Vec3(2.0, 0.0, z));
    }
    const std::size_t lap = path.moves.size();
    addLap(path, FeedClass::Cut, z);

    const CutterReplay run = replayCutter(path, {Vec2(-20.0, -20.0), Vec2(20.0, 20.0)}, 0.0, 3.0);
    CHECK(
        std::ranges::none_of(run.steps, [&](const CutterStep& step) { return step.move < entry; }));
    double largest = 0.0; // [deg]
    for (const CutterStep& step : run.steps) {
        if (step.move >= lap) {
            largest = std::max(largest, radToDeg(step.contact));
        }
    }
    CHECK_THAT(largest, WithinAbs(expected, 1.0));
}

TEST_CASE("cutter replay: the cuts deeper than the step down", "[toolpath]") {
    // Two slots across a block, 6 mm deep: one in two steps, one in a single cut.
    Toolpath path;
    path.start = Vec3(-30.0, -10.0, 5.0);
    const auto cutSlot = [&](double y, double z) {
        addMove(path, MoveKind::Rapid, FeedClass::Rapid, Vec3(-30.0, y, 5.0));
        addMove(path, MoveKind::Rapid, FeedClass::Rapid, Vec3(-30.0, y, z));
        addMove(path, MoveKind::Linear, FeedClass::Cut, Vec3(30.0, y, z));
        addMove(path, MoveKind::Rapid, FeedClass::Rapid, Vec3(30.0, y, 5.0));
        return path.moves.size() - 2;
    };
    cutSlot(-10.0, -3.0);
    cutSlot(-10.0, -6.0);
    const std::size_t deep = cutSlot(10.0, -6.0);

    const geom2d::Aabb2 block{Vec2(-20.0, -20.0), Vec2(20.0, 20.0)};
    CHECK(cutsDeeperThan(3.0, path, block, 0.0, 3.0) == std::vector<std::size_t>{deep});
    CHECK(cutsDeeperThan(6.0, path, block, 0.0, 3.0).empty());
}
