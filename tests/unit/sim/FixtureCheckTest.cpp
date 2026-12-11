// SPDX-FileCopyrightText: OxCAM contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#include <ocam/sim/Dexel.hpp>
#include <ocam/sim/FixtureCheck.hpp>
#include <ocam/toolpath/PathBuilder.hpp>

#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_floating_point.hpp>

#include <algorithm>
#include <cmath>

using namespace ocam;
using namespace ocam::sim;

namespace {

bool has(const std::vector<FixtureCollision>& cs, const std::string& body,
         const std::string& part) {
    return std::any_of(cs.begin(), cs.end(), [&](const FixtureCollision& c) {
        return c.body == body && c.toolPart == part;
    });
}

/// A pass along X at height z, from x = -70 (beyond the jaw) to 40 at y.
toolpath::Toolpath pass(double y, double z) {
    toolpath::Toolpath tp;
    tp.start = Vec3(-70, y, 80);
    toolpath::PathBuilder b(tp);
    b.rapid(Vec3(-70, y, z + 5));
    b.feed(Vec3(-70, y, z), toolpath::FeedClass::Plunge, 5);
    b.feed(Vec3(40, y, z), toolpath::FeedClass::Cut, 10);
    b.rapid(Vec3(40, y, 80));
    return tp;
}

} // namespace

TEST_CASE("the tool assembly against fixtures", "[sim][fixtures]") {
    // A jaw: 100 long in X, Y from 10 to 30, its top at z = 0.
    const std::vector<FixtureBody> jaw{
        {"fixed jaw", boxMesh({Vec3(-50, 10, -30), Vec3(50, 30, 0)})}};
    tooling::Tool mill = tooling::makeFlatEndMill(1, 10.0, 20.0, 60.0);
    mill.stickout = 30.0;
    tooling::Holder chuck = tooling::makeHolder("chuck", {});
    mill.holderId = chuck.id;
    const ToolShape tool = ToolShape::fromTool(mill, &chuck);

    SECTION("a pass beside the jaw, the tool's side 0.5 mm off it") {
        CHECK(checkFixtures(pass(4.5, -5.0), jaw, tool).empty());
        // Within a 1 mm clearance it counts.
        FixtureCheckOptions options;
        options.clearance = 1.0;
        const auto near = checkFixtures(pass(4.5, -5.0), jaw, tool, options);
        REQUIRE(has(near, "fixed jaw", "tool"));
        CHECK_THAT(near.front().distance, Catch::Matchers::WithinAbs(0.5, 0.05));
        // Closer than the clearance, not touching (DL-0106).
        CHECK_FALSE(near.front().contact);
    }
    SECTION("a pass into the jaw") {
        const auto cs = checkFixtures(pass(8.0, -5.0), jaw, tool);
        REQUIRE(has(cs, "fixed jaw", "tool"));
        // One run of the cut (move 2), not a collision per pose.
        CHECK(std::count_if(cs.begin(), cs.end(),
                            [](const FixtureCollision& c) { return c.toolPart == "tool"; }) == 1);
        CHECK(cs.front().firstMove == 2);
        CHECK(cs.front().distance == 0.0);
        CHECK(cs.front().contact);
        // With a clearance the same run is one hit, still a contact where it cuts in.
        FixtureCheckOptions options;
        options.clearance = 1.0;
        const auto within = checkFixtures(pass(8.0, -5.0), jaw, tool, options);
        REQUIRE(has(within, "fixed jaw", "tool"));
        CHECK(within.front().contact);
        CHECK(within.front().distance == 0.0);
    }
    SECTION("the holder reaches down beside the jaw") {
        // The tool's side is 5 mm off the jaw; the holder face, 30 mm above the tip, is below the
        // jaw top and the chuck's nose (radius 16) reaches over the jaw.
        const auto cs = checkFixtures(pass(-5.0, -35.0), jaw, tool);
        CHECK(has(cs, "fixed jaw", "tool holder"));
        CHECK_FALSE(has(cs, "fixed jaw", "tool"));
        CHECK_FALSE(has(cs, "fixed jaw", "tool shank"));
    }
    SECTION("above the jaw") {
        CHECK(checkFixtures(pass(20.0, 1.0), jaw, tool).empty());
        CHECK_FALSE(checkFixtures(pass(20.0, -1.0), jaw, tool).empty());
    }
    SECTION("a tilted tool leaning over the jaw") {
        toolpath::Toolpath tp = pass(0.0, -10.0);
        const Vec3 lean = Vec3(0, 1, 1).normalized(); // the shank leans over the jaw
        for (auto& m : tp.moves) {
            m.axis = lean;
        }
        CHECK_FALSE(checkFixtures(tp, jaw, tool).empty());
        for (auto& m : tp.moves) {
            m.axis = Vec3(0, -1, 1).normalized(); // away from it
        }
        CHECK(checkFixtures(tp, jaw, tool).empty());
    }
    SECTION("no fixtures, nothing to check") {
        CHECK(checkFixtures(pass(8.0, -5.0), {}, tool).empty());
    }
}

TEST_CASE("the shank and holder against the part, without the cutting part", "[sim][fixtures]") {
    // A 6 mm cutter with 8 mm flutes on a 12 mm shank cuts a wall's side 10 mm deep (DL-0114).
    const std::vector<FixtureBody> part{{"block", boxMesh({Vec3(-50, 3, -30), Vec3(50, 40, 0)})}};
    tooling::Tool mill = tooling::makeFlatEndMill(1, 6.0, 8.0, 60.0);
    mill.mill.shankDiameter = 12.0;
    mill.stickout = 30.0;
    const ToolShape tool = ToolShape::fromTool(mill, nullptr);
    FixtureCheckOptions options;
    options.clearance = 1.0;
    // The whole tool: the cutter touches the wall it cuts.
    CHECK(has(checkFixtures(pass(0.0, -10.0), part, tool, options), "block", "tool"));
    // Without the cutting part: the shank, from 8 mm up, reaches into the wall above -2.
    options.cutter = false;
    const auto deep = checkFixtures(pass(0.0, -10.0), part, tool, options);
    CHECK_FALSE(has(deep, "block", "tool"));
    REQUIRE(has(deep, "block", "tool shank"));
    CHECK(deep.front().contact);
    // Cutting only 5 mm deep the shank stays above the part's top, by 3 mm: clear.
    CHECK(checkFixtures(pass(0.0, -5.0), part, tool, options).empty());
    // A shank no wider than the cutter is not checked.
    mill.mill.shankDiameter = 0.0;
    const ToolShape straight = ToolShape::fromTool(mill, nullptr);
    CHECK(checkFixtures(pass(0.0, -10.0), part, straight, options).empty());
    // Unless asked (Shank / neck): touching the wall above the flutes counts, at its own
    // clearance; beside it at 0.1 mm, or cutting shallower than the flutes, it does not.
    options.narrowShank = true;
    options.narrowClearance = 0.05;
    const auto rub = checkFixtures(pass(0.0, -10.0), part, straight, options);
    REQUIRE(has(rub, "block", "tool shank"));
    CHECK(rub.front().clearance == 0.05);
    CHECK(checkFixtures(pass(-0.1, -10.0), part, straight, options).empty());
    CHECK(checkFixtures(pass(0.0, -7.0), part, straight, options).empty());
    // A neck narrower than the cutter, up past the wall's top: clear.
    mill.mill.neckDiameter = 5.6;
    mill.mill.neckLength = 20.0;
    CHECK(
        checkFixtures(pass(0.0, -10.0), part, ToolShape::fromTool(mill, nullptr), options).empty());
}
