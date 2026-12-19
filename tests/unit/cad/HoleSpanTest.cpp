// SPDX-FileCopyrightText: OxCAM contributors
// SPDX-License-Identifier: GPL-3.0-or-later
//
// A hole's walls go at least half way round its axis (#406): a pocket's rounded corner, or a
// part's rounded outside edge, is neither a hole nor a boss.

#include "FixtureSpecs.hpp"

#include <ocam/cad/Features.hpp>

#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_floating_point.hpp>

#include <filesystem>

using namespace ocam;
using namespace ocam::fixtures;
using Catch::Matchers::WithinAbs;

namespace {

cad::Model load(const char* name) {
    return cad::Model::importStep(std::filesystem::path(OCAM_FIXTURE_DIR) / name);
}

} // namespace

TEST_CASE("a pocket's rounded corners are not holes", "[cad][features][holes]") {
    // Quarter cylinders, concave, as wide as a hole: R5 corners in a plain pocket, R8 ones above
    // filleted floor edges.
    CHECK(cad::findHoles(load("block_pocket.step")).empty());
    CHECK(cad::findHoles(load("fillet_pocket.step")).empty());
}

TEST_CASE("holes among rounded corners and edges", "[cad][features][holes]") {
    using namespace corner_holes;
    const cad::Model model = load("corner_holes.step");
    const auto holes = cad::findHoles(model);
    // Sorted by entry: the blind hole (x 10), the half hole (x 50), the split one (x 90).
    REQUIRE(holes.size() == 3);

    const cad::Hole& blind = holes[0];
    CHECK((blind.entry - Vec3(kBlind[0], kBlind[1], kHeight)).norm() < 1e-6);
    CHECK_THAT(blind.diameter, WithinAbs(kBlindDiameter, 1e-6));
    CHECK_THAT(blind.depth, WithinAbs(kBlindDepth, 1e-6));
    CHECK(blind.bottom == cad::HoleBottom::Flat);

    // Half way round: still a hole.
    const cad::Hole& half = holes[1];
    CHECK((half.entry - Vec3(kHalf[0], kHalf[1], kHeight)).norm() < 1e-6);
    CHECK_THAT(half.diameter, WithinAbs(kHalfDiameter, 1e-6));
    CHECK(half.bottom == cad::HoleBottom::Through);

    // Two half cylinders make one hole.
    const cad::Hole& split = holes[2];
    CHECK((split.entry - Vec3(kSplit[0], kSplit[1], kHeight)).norm() < 1e-6);
    CHECK_THAT(split.diameter, WithinAbs(kSplitDiameter, 1e-6));
    CHECK_THAT(split.depth, WithinAbs(kHeight, 1e-6));
    CHECK(split.bottom == cad::HoleBottom::Through);
    CHECK(split.faces.size() == 2);

    // The rounded outside edges are quarter cylinders, convex: not bosses.
    CHECK(cad::findBosses(model).empty());
}
