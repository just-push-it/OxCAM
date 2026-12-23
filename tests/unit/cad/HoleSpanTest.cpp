// SPDX-FileCopyrightText: OxCAM contributors
// SPDX-License-Identifier: GPL-3.0-or-later
//
// A hole's walls go at least half way round its axis (#406): a pocket's rounded corner, or a
// part's rounded outside edge, is neither a hole nor a boss.

#include "FixtureSpecs.hpp"

#include <ocam/cad/Features.hpp>
#include <ocam/cad/SubShape.hpp>

#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_floating_point.hpp>

#include <cmath>
#include <filesystem>

using namespace ocam;
using namespace ocam::fixtures;
using Catch::Matchers::WithinAbs;

namespace {

cad::Model load(const char* name) {
    return cad::Model::importStep(std::filesystem::path(OCAM_FIXTURE_DIR) / name);
}

/// The vertical cylinder face of this radius whose axis is at (x, y); 0 when there is none.
int cylinderAt(const cad::Model& model, double x, double y, double radius) {
    for (int i = 1; i <= cad::subShapeCount(model, cad::SubShapeType::Face); ++i) {
        const cad::SubShapeGeometry g = cad::subShapeGeometry(model, cad::SubShapeType::Face, i);
        if (g.kind == cad::SubShapeGeometry::Kind::Cylinder && std::abs(g.radius - radius) < 1e-6 &&
            std::hypot(g.point.x() - x, g.point.y() - y) < 1e-6) {
            return i;
        }
    }
    return 0;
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

TEST_CASE("a picked notch closed above is not entered from the top", "[cad][features][holes]") {
    using namespace notch_block;
    const cad::Model model = load("notch_block.step");
    CHECK(cad::findHoles(model).empty());
    // From the underside up, closed above: not from the top, but from below.
    const int under = cylinderAt(model, 0, 0, kRadius);
    REQUIRE(under > 0);
    CHECK_FALSE(cad::partialHole(model, under));
    const auto below = cad::partialHole(model, under, -Vec3::UnitZ());
    REQUIRE(below);
    CHECK((below->entry - Vec3(0, 0, 0)).norm() < 1e-6);
    CHECK((below->direction - Vec3(0, 0, 1)).norm() < 1e-9);
    CHECK_THAT(below->depth, WithinAbs(kNotchDepth, 1e-6));
    // From the top down, open above.
    const int top = cylinderAt(model, kSize, kSize, kRadius);
    REQUIRE(top > 0);
    const auto hole = cad::partialHole(model, top);
    REQUIRE(hole);
    CHECK((hole->entry - Vec3(kSize, kSize, kHeight)).norm() < 1e-6);
    CHECK_THAT(hole->depth, WithinAbs(kNotchDepth, 1e-6));
    CHECK_FALSE(cad::partialHole(model, top, -Vec3::UnitZ()));
}

TEST_CASE("a picked corner is a blind hole to the floor around it", "[cad][features][holes]") {
    using namespace corner_holes;
    const cad::Model model = load("corner_holes.step");
    const int corner =
        cylinderAt(model, kPocketX + kCornerRadius, kPocketY + kCornerRadius, kCornerRadius);
    REQUIRE(corner > 0);
    const auto hole = cad::partialHole(model, corner);
    REQUIRE(hole);
    CHECK(hole->partial);
    CHECK((hole->entry - Vec3(kPocketX + kCornerRadius, kPocketY + kCornerRadius, kHeight)).norm() <
          1e-6);
    CHECK((hole->direction - Vec3(0, 0, -1)).norm() < 1e-9);
    CHECK_THAT(hole->diameter, WithinAbs(2 * kCornerRadius, 1e-6));
    CHECK_THAT(hole->depth, WithinAbs(kPocketDepth, 1e-6));
    CHECK(hole->bottom == cad::HoleBottom::Flat);
    // Not along another axis; and a hole's own wall is findHoles' business.
    CHECK_FALSE(cad::partialHole(model, corner, Vec3::UnitX()));
    const int blind = cylinderAt(model, kBlind[0], kBlind[1], kBlindDiameter / 2);
    REQUIRE(blind > 0);
    CHECK_FALSE(cad::partialHole(model, blind));
    // A rounded outside edge is convex: no hole.
    const int outside = cylinderAt(model, kOutsideRadius, kOutsideRadius, kOutsideRadius);
    REQUIRE(outside > 0);
    CHECK_FALSE(cad::partialHole(model, outside));
}

TEST_CASE("a floor under any part of a hole's bottom makes it blind", "[cad][features][holes]") {
    using namespace hole_ends;
    const cad::Model model = load("hole_ends.step");
    const auto at = [&](double x) {
        for (const cad::Hole& h : cad::findHoles(model)) {
            if (std::abs(h.entry.x() - x) < 1e-6 && std::abs(h.diameter - kDiameter) < 1e-6) {
                CHECK(h.direction.z() < -0.999); // entered from the top, all of them
                return h;
            }
        }
        FAIL("no hole at " << x);
        return cad::Hole{};
    };
    // A slot's floor runs on past the end's circle; with a window in it, some of it is left.
    CHECK(at(kSlotX0).bottom == cad::HoleBottom::Flat);
    CHECK_THAT(at(kSlotX0).depth, WithinAbs(kHeight - kSlotFloor, 1e-6));
    CHECK(at(kSlotX1).bottom == cad::HoleBottom::Flat);
    CHECK(at(kHalfX).bottom == cad::HoleBottom::Flat);
    CHECK_THAT(at(kHalfX).depth, WithinAbs(kHeight - kHalfFloor, 1e-6));
    // Through, also into a slot in the underside, and past a step.
    CHECK(at(kThroughX).bottom == cad::HoleBottom::Through);
    CHECK(at(kUnderX).bottom == cad::HoleBottom::Through);
    CHECK_THAT(at(kUnderX).depth, WithinAbs(kHeight - kUnderTop, 1e-6));
    CHECK(at(kLedgeX).bottom == cad::HoleBottom::Through);
    // Not flat across the axis: a drill's point closes the hole, a slope does not.
    CHECK(at(kPointX).bottom == cad::HoleBottom::Cone);
    CHECK(at(kSlopeX).bottom == cad::HoleBottom::Through);
}

TEST_CASE("a hole in a plate that lies on another one ends on it", "[cad][features][holes]") {
    using namespace stacked_plates;
    const cad::Model model = load("stacked_plates.step");
    int upper = 0;
    for (const cad::Hole& h : cad::findHoles(model)) {
        CAPTURE(h.entry.x(), h.entry.z(), h.depth);
        if (std::abs(h.entry.x() - kUpperX) < 1e-6) {
            ++upper;
            CHECK(h.bottom == cad::HoleBottom::Flat);
            CHECK_THAT(h.depth, WithinAbs(kHeight - kLower, 1e-6));
        } else {
            CHECK(h.bottom == cad::HoleBottom::Through); // on through the lower plate
        }
    }
    CHECK(upper == 1);
}

TEST_CASE("a wider slot above a slot has a floor", "[cad][features][holes]") {
    using namespace hole_segments;
    const cad::Model model = load("hole_segments.step");
    for (const cad::Hole& h : cad::findHoles(model)) {
        CAPTURE(h.diameter, h.entry.x());
        const bool blind =
            std::abs(h.diameter - kWideWidth) < 1e-6 || std::abs(h.entry.x() - kBlindX) < 1e-6;
        CHECK((h.bottom == cad::HoleBottom::Flat) == blind);
    }
}
