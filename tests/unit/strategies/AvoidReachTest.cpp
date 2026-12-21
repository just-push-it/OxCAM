// SPDX-FileCopyrightText: OxCAM contributors
// SPDX-License-Identifier: GPL-3.0-or-later
//
// Avoid / trim where the tool cannot reach (DL-0114, #402, #403): a contour beside a wall deeper
// than the flutes, and holes deeper than them. What is left out is never entered again just to
// lead off it; holes out of reach are left out, and a toolpath trimmed to nothing is a
// refusal (ADR-0013).

#include "StrategyTestUtil.hpp"

#include <ocam/strategies/Avoidance.hpp>
#include <ocam/strategies/Strategies.hpp>

#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <vector>

using namespace ocam;
using namespace ocam::strategies;
using namespace ocam::strategies::testing;

namespace {

geom3d::Mesh boxMesh(const Vec3& lo, const Vec3& hi) {
    geom3d::Mesh m;
    for (int i = 0; i < 8; ++i) {
        m.vertices.emplace_back((i & 1) ? hi.x() : lo.x(), (i & 2) ? hi.y() : lo.y(),
                                (i & 4) ? hi.z() : lo.z());
    }
    m.triangles = {{0, 2, 1}, {1, 2, 3}, {4, 5, 6}, {5, 7, 6}, {0, 1, 4}, {1, 5, 4},
                   {2, 6, 3}, {3, 6, 7}, {0, 4, 2}, {2, 4, 6}, {1, 3, 5}, {3, 7, 5}};
    return m;
}

void append(geom3d::Mesh& to, const geom3d::Mesh& from) {
    const auto base = static_cast<std::uint32_t>(to.vertices.size());
    to.vertices.insert(to.vertices.end(), from.vertices.begin(), from.vertices.end());
    for (auto t : from.triangles) {
        for (auto& v : t) {
            v += base;
        }
        to.triangles.push_back(t);
    }
}

AvoidanceParams rampBack(const Harness& h) {
    AvoidanceParams ap;
    ap.retract = h.heights.retract;
    ap.plungeFeed = h.feeds.plunge;
    ap.rampFeed = h.feeds.ramp;
    ReEntry re;
    re.entry = EntryKind::Ramp;
    re.rampAngle = degToRad(2.0);
    re.minRampLength = h.tool.mill.diameter / 2.0;
    re.feedHeight = 1.0;
    re.materialTop = 0.0;
    ap.reEntry = re;
    return ap;
}

std::size_t countClass(const toolpath::Toolpath& tp, toolpath::FeedClass c) {
    return static_cast<std::size_t>(std::count_if(tp.moves.begin(), tp.moves.end(),
                                                  [c](const auto& m) { return m.feedClass == c; }));
}

/// The XY extent of the cutting moves at height z.
geom2d::Aabb2 cutExtentAt(const toolpath::Toolpath& tp, double z) {
    geom2d::Aabb2 box;
    for (const auto& path : cutPassesAt(tp, z)) {
        for (const Vec2& p : path) {
            box.extend(p);
        }
    }
    return box;
}

} // namespace

TEST_CASE("avoidance: a contour deeper than the flutes is not re-entered on its lead-out (#403)",
          "[strategies][avoid][reach]") {
    // A block 40 x 30, its top at 0, 30 deep; a 6 mm end mill with 10 mm of flute (shank as
    // wide): the shank rubs the wall wherever the tip is more than 10 mm down.
    Harness h(tooling::makeFlatEndMill(1, 6.0, 10.0, 60.0));
    const geom3d::Mesh part = boxMesh({0, 0, -30}, {40, 30, 0});
    const ObstacleField field(part, h.tool, nullptr, 1.0, ToolReach::AboveFlutes);
    ContourParams cp;
    cp.side = ContourSide::Outside;

    SECTION("one level below the reach: nothing left to cut, refused") {
        toolpath::Toolpath tp = contour({rect(0, 0, 40, 30)}, 0.0, -25.0, cp, h.context());
        REQUIRE(cutsMaterial(tp));
        const std::size_t ramps = countClass(tp, toolpath::FeedClass::Ramp);
        const std::size_t moves = tp.moves.size();
        const AvoidanceResult r = avoidObstacles(tp, field, rampBack(h), h.cancel);
        CHECK(r.trimmedSections > 0);
        // Before #403 the lead-out was entered again by a ramp from the feed height, back and
        // forth over its few millimetres down to -25: thousands of moves at one spot.
        CHECK(countClass(tp, toolpath::FeedClass::Ramp) == ramps);
        CHECK(tp.moves.size() <= moves);
        CHECK_FALSE(cutsMaterial(tp));
        CHECK(trimRefusal(r, true, "the part") ==
              "Avoid / trim left nothing to cut: the shank would touch the part");
    }
    SECTION("levels down to the reach are cut all the way round, the rest left out") {
        cp.stepDown = 5.0;
        toolpath::Toolpath tp = contour({rect(0, 0, 40, 30)}, 0.0, -25.0, cp, h.context());
        const std::size_t ramps = countClass(tp, toolpath::FeedClass::Ramp);
        const std::size_t moves = tp.moves.size();
        const AvoidanceResult r = avoidObstacles(tp, field, rampBack(h), h.cancel);
        CHECK(r.trimmedSections > 0);
        CHECK(countClass(tp, toolpath::FeedClass::Ramp) == ramps);
        CHECK(tp.moves.size() <= moves);
        CHECK(cutsMaterial(tp));
        CHECK(trimRefusal(r, false, "the part").empty());
        // -5 goes round the block (at -10 the shank's foot is at the block's top: left out);
        // nothing is cut below the reach.
        const geom2d::Aabb2 box = cutExtentAt(tp, -5.0);
        CHECK(box.min.x() < 0.0);
        CHECK(box.max.x() > 40.0);
        CHECK(box.min.y() < 0.0);
        CHECK(box.max.y() > 30.0);
        for (const auto& m : tp.moves) {
            if (m.feedClass == toolpath::FeedClass::Cut) {
                CHECK(m.end.z() >= -10.0 - 1e-6);
            }
        }
    }
    SECTION("flutes long enough: nothing changes") {
        Harness longer(tooling::makeFlatEndMill(1, 6.0, 30.0, 60.0));
        const ObstacleField reach(part, longer.tool, nullptr, 1.0, ToolReach::AboveFlutes);
        toolpath::Toolpath tp = contour({rect(0, 0, 40, 30)}, 0.0, -25.0, cp, longer.context());
        const toolpath::Toolpath before = tp;
        const AvoidanceResult r = avoidObstacles(tp, reach, rampBack(longer), longer.cancel);
        CHECK_FALSE(r.changed());
        CHECK(tp == before);
    }
}

TEST_CASE("avoidance: holes deeper than the tool reaches are left out, all of them refused (#402)",
          "[strategies][avoid][reach]") {
    // A plate 20 thick (top at 0) with a 6.8 mm square hole through it at (10, 10), modelled as
    // four blocks round it; a second hole target at (60, 10) is clear of the plate.
    geom3d::Mesh plate = boxMesh({-10, -10, -20}, {6.6, 30, 0});
    append(plate, boxMesh({13.4, -10, -20}, {30, 30, 0}));
    append(plate, boxMesh({6.6, -10, -20}, {13.4, 6.6, 0}));
    append(plate, boxMesh({6.6, 13.4, -20}, {13.4, 30, 0}));
    const std::vector<HoleTarget> holes{{{10, 10}, 0.0, 18.0, false, 6.8},
                                        {{60, 10}, 0.0, 18.0, false, 6.8}};
    DrillParams dp;

    SECTION("a 6.8 mm drill with 8 mm of flute: its shank in the hole") {
        Harness h(tooling::makeDrill(1, 6.8, degToRad(118.0), 8.0, 70.0));
        toolpath::Toolpath tp = drill(holes, dp, h.context());
        const ObstacleField field(plate, h.tool, nullptr, 1.0, ToolReach::AboveFlutes);
        const AvoidanceResult r = avoidObstacles(tp, field, rampBack(h), h.cancel);
        CHECK(r.skippedHoles == 1);
        // The other hole is drilled: some holes left out is what Avoid / trim is for, and
        // nothing is said (ADR-0013).
        CHECK(cutsMaterial(tp));
        CHECK(trimRefusal(r, false, "the part").empty());
    }
    SECTION("a 10 mm spot drill: the shank wider than the hole") {
        Harness h(tooling::makeDrill(1, 10.0, degToRad(90.0), 6.0, 60.0));
        toolpath::Toolpath tp = drill({holes.front()}, dp, h.context());
        const ObstacleField field(plate, h.tool, nullptr, 1.0, ToolReach::AboveFlutes);
        const AvoidanceResult r = avoidObstacles(tp, field, rampBack(h), h.cancel);
        CHECK(r.skippedHoles == 1);
        // Every hole left out: only rapids are left, refused, naming why.
        CHECK_FALSE(cutsMaterial(tp));
        CHECK(trimRefusal(r, true, "the part") ==
              "Avoid / trim left nothing to cut: the shank would touch the part");
    }
    SECTION("a tap with as much flute as the hole is deep: its shank starts at the top") {
        // As the perf suite's holes project: the straight shank comes down to the plate's top
        // and no further. It does not rub, and the hole is tapped.
        tooling::Tool t = tooling::makeDefaultTool(tooling::ToolType::Tap, 1, 6.8);
        t.mill.fluteLength = 18.0;
        t.mill.overallLength = 60.0;
        t.mill.shankDiameter = 0.0;
        Harness h(t);
        toolpath::Toolpath tp = tap({holes.front()}, TapParams{}, h.context());
        REQUIRE(cutsMaterial(tp));
        const ObstacleField field(plate, h.tool, nullptr, 1.0, ToolReach::AboveFlutes);
        const AvoidanceResult r = avoidObstacles(tp, field, rampBack(h), h.cancel);
        CHECK(r.skippedHoles == 0);
        CHECK(cutsMaterial(tp));
    }
    SECTION("a drill long enough: nothing to refuse") {
        Harness h(tooling::makeDrill(1, 6.8, degToRad(118.0), 30.0, 70.0));
        toolpath::Toolpath tp = drill(holes, dp, h.context());
        const ObstacleField field(plate, h.tool, nullptr, 1.0, ToolReach::AboveFlutes);
        const AvoidanceResult r = avoidObstacles(tp, field, rampBack(h), h.cancel);
        CHECK(r.skippedHoles == 0);
        CHECK(trimRefusal(r, false, "the part").empty());
    }
}
