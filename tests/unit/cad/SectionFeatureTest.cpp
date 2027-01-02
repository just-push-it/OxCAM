// SPDX-FileCopyrightText: OxCAM contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#include "FixtureSpecs.hpp"

#include <ocam/cad/Features.hpp>
#include <ocam/cad/Primitives.hpp>
#include <ocam/cad/Revolve.hpp>
#include <ocam/cad/Section.hpp>
#include <ocam/cad/SubShape.hpp>
#include <ocam/foundation/Units.hpp>

#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>
#include <catch2/matchers/catch_matchers_floating_point.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <filesystem>
#include <future>
#include <vector>

using namespace ocam;
using namespace ocam::fixtures;
using Catch::Matchers::WithinAbs;
using Catch::Matchers::WithinRel;

namespace {

cad::Model load(const char* name) {
    return cad::Model::importStep(std::filesystem::path(OCAM_FIXTURE_DIR) / name);
}

double circleArea(double d) {
    return kPi * d * d / 4.0;
}

bool hasArc(const geom2d::Polyline& p) {
    return std::any_of(p.vertices().begin(), p.vertices().end(),
                       [](const geom2d::Vertex& v) { return v.bulge != 0.0; });
}

} // namespace

TEST_CASE("section through the pocket keeps fillet arcs exact", "[cad][section]") {
    using namespace block_pocket;
    const cad::Model model = load("block_pocket.step");

    const geom2d::Regions pocketLevel = cad::sectionAtZ(model, kHeight - kPocketDepth / 2);
    REQUIRE(pocketLevel.size() == 1);
    REQUIRE(pocketLevel[0].holes.size() == 1);
    CHECK(hasArc(pocketLevel[0].holes[0]));
    CHECK_THAT(pocketLevel[0].holes[0].area(), WithinRel(kPocketArea, 1e-6));
    CHECK_THAT(geom2d::totalArea(pocketLevel), WithinRel(kLength * kWidth - kPocketArea, 1e-6));
    CHECK(pocketLevel[0].outer.isCounterClockwise());

    const geom2d::Regions belowPocket = cad::sectionAtZ(model, 5.0);
    REQUIRE(belowPocket.size() == 1);
    CHECK(belowPocket[0].holes.empty());
    CHECK_THAT(belowPocket[0].area(), WithinRel(kLength * kWidth, 1e-6));

    CHECK(cad::sectionAtZ(model, kHeight + 1.0).empty());
}

TEST_CASE("section through the hole plate", "[cad][section]") {
    using namespace hole_plate;
    const cad::Model model = load("hole_plate.step");

    // z = 18: every hole is cut (counterbore at its large diameter).
    const double expected18 = kSize * kSize - circleArea(kThroughDiameter) -
                              circleArea(kFlatDiameter) - circleArea(kDrillDiameter) -
                              circleArea(kCboreDiameter);
    const geom2d::Regions r18 = cad::sectionAtZ(model, 18.0);
    REQUIRE(r18.size() == 1);
    CHECK(r18[0].holes.size() == 4);
    CHECK_THAT(geom2d::totalArea(r18), WithinRel(expected18, 1e-6));

    // z = 5: only the two through holes remain.
    const double expected5 =
        kSize * kSize - circleArea(kThroughDiameter) - circleArea(kCboreHoleDiameter);
    CHECK_THAT(geom2d::totalArea(cad::sectionAtZ(model, 5.0)), WithinRel(expected5, 1e-6));
}

TEST_CASE("section through the shaft", "[cad][section]") {
    using namespace shaft;
    const cad::Model model = load("shaft.step");
    CHECK_THAT(geom2d::totalArea(cad::sectionAtZ(model, 10.0)),
               WithinRel(circleArea(kMajorDiameter), 1e-6));
    CHECK_THAT(geom2d::totalArea(cad::sectionAtZ(model, kMajorLength + 10.0)),
               WithinRel(circleArea(kMinorDiameter), 1e-6));
}

TEST_CASE("hole recognition: one of each kind", "[cad][features]") {
    using namespace hole_plate;
    const auto holes = cad::findHoles(load("hole_plate.step"));
    REQUIRE(holes.size() == 5);

    // Sorted by entry (x, y, z).
    const auto& through = holes[0];
    CHECK((through.entry - Vec3(kThroughX, kThroughY, kThickness)).norm() < 1e-6);
    CHECK((through.direction - Vec3(0, 0, -1)).norm() < 1e-9);
    CHECK_THAT(through.diameter, WithinRel(kThroughDiameter, 1e-6));
    CHECK_THAT(through.depth, WithinRel(kThickness, 1e-6));
    CHECK(through.bottom == cad::HoleBottom::Through);

    const auto& drilled = holes[1];
    CHECK((drilled.entry - Vec3(kDrillX, kDrillY, kThickness)).norm() < 1e-6);
    CHECK_THAT(drilled.diameter, WithinRel(kDrillDiameter, 1e-6));
    CHECK_THAT(drilled.depth, WithinRel(kDrillDepth, 1e-6));
    CHECK(drilled.bottom == cad::HoleBottom::Cone);
    CHECK_THAT(drilled.tipAngle, WithinRel(kDrillTipAngle, 1e-6));

    const auto& flat = holes[2];
    CHECK((flat.entry - Vec3(kFlatX, kFlatY, kThickness)).norm() < 1e-6);
    CHECK_THAT(flat.diameter, WithinRel(kFlatDiameter, 1e-6));
    CHECK_THAT(flat.depth, WithinRel(kFlatDepth, 1e-6));
    CHECK(flat.bottom == cad::HoleBottom::Flat);

    const auto& cboreHole = holes[3];
    CHECK((cboreHole.entry - Vec3(kCboreX, kCboreY, kThickness - kCboreDepth)).norm() < 1e-6);
    CHECK_THAT(cboreHole.diameter, WithinRel(kCboreHoleDiameter, 1e-6));
    CHECK_THAT(cboreHole.depth, WithinRel(kThickness - kCboreDepth, 1e-6));
    CHECK(cboreHole.bottom == cad::HoleBottom::Through);

    const auto& cbore = holes[4];
    CHECK((cbore.entry - Vec3(kCboreX, kCboreY, kThickness)).norm() < 1e-6);
    CHECK_THAT(cbore.diameter, WithinRel(kCboreDiameter, 1e-6));
    CHECK_THAT(cbore.depth, WithinRel(kCboreDepth, 1e-6));
    CHECK(cbore.bottom == cad::HoleBottom::Flat);
}

TEST_CASE("hole recognition ignores bosses and other axes", "[cad][features]") {
    using namespace boss_plate;
    const cad::Model model = load("boss_plate.step");
    const auto holes = cad::findHoles(model);
    REQUIRE(holes.size() == 1);
    CHECK_THAT(holes[0].diameter, WithinRel(kHoleDiameter, 1e-6));
    CHECK((holes[0].entry - Vec3(kHoleX, kHoleY, kThickness)).norm() < 1e-6);

    CHECK(cad::findHoles(model, Vec3::UnitX()).empty());
    CHECK(cad::findHoles(load("shaft.step")).empty());
}

TEST_CASE("boss recognition: studs and turned diameters", "[cad][features]") {
    {
        using namespace boss_plate;
        const cad::Model model = load("boss_plate.step");
        const auto bosses = cad::findBosses(model);
        REQUIRE(bosses.size() == 1); // the plate's sides are planes; the hole is concave
        CHECK_THAT(bosses[0].diameter, WithinRel(kBossDiameter, 1e-6));
        CHECK_THAT(bosses[0].length, WithinRel(kBossHeight, 1e-6));
        CHECK((bosses[0].entry - Vec3(kBossX, kBossY, kThickness + kBossHeight)).norm() < 1e-6);
        CHECK((bosses[0].direction - Vec3(0, 0, -1)).norm() < 1e-9);
        CHECK_FALSE(bosses[0].faces.empty());
        CHECK(cad::findBosses(model, Vec3::UnitX()).empty());
        // Seen from below, it stands on the plate's far side: its free end is still its top.
        const auto below = cad::findBosses(model, -Vec3::UnitZ());
        REQUIRE(below.size() == 1);
        CHECK((below[0].direction - Vec3(0, 0, -1)).norm() < 1e-9);
    }
    {
        using namespace shaft;
        const auto bosses = cad::findBosses(load("shaft.step"));
        REQUIRE(bosses.size() == 2);
        std::vector<double> diameters{bosses[0].diameter, bosses[1].diameter};
        std::sort(diameters.begin(), diameters.end());
        CHECK_THAT(diameters[0], WithinRel(kMinorDiameter, 1e-6));
        CHECK_THAT(diameters[1], WithinRel(kMajorDiameter, 1e-6));
        for (const cad::Boss& b : bosses) {
            CHECK((b.direction - Vec3(0, 0, -1)).norm() < 1e-9);
        }
    }
    CHECK(cad::findHoles(load("boss_plate.step")).size() == 1); // holes are unchanged
}

TEST_CASE("planar face recognition", "[cad][features]") {
    using namespace block_pocket;
    const auto faces = cad::findPlanarFaces(load("block_pocket.step"));
    REQUIRE(faces.size() == 3);
    CHECK_THAT(faces[0].height, WithinAbs(kHeight, 1e-6));
    CHECK(faces[0].facingUp);
    CHECK_THAT(faces[0].area, WithinRel(kLength * kWidth - kPocketArea, 1e-6));
    CHECK_THAT(faces[1].height, WithinAbs(kHeight - kPocketDepth, 1e-6));
    CHECK(faces[1].facingUp);
    CHECK_THAT(faces[1].area, WithinRel(kPocketArea, 1e-6));
    CHECK_THAT(faces[2].height, WithinAbs(0.0, 1e-6));
    CHECK_FALSE(faces[2].facingUp);
}

TEST_CASE("face planes for WCS alignment", "[cad][features]") {
    using namespace block_pocket;
    const cad::Model model = load("block_pocket.step");
    const auto faces = cad::findPlanarFaces(model);
    const auto bottom = cad::facePlane(model, faces[2].face);
    REQUIRE(bottom);
    CHECK((bottom->normal + Vec3::UnitZ()).norm() < 1e-9);
    CHECK_THAT(bottom->origin.z(), WithinAbs(0.0, 1e-9));
    CHECK_THAT(bottom->origin.x(), WithinAbs(kLength / 2.0, 1e-6));
    // Side faces are found along their own axis.
    const auto sides = cad::findPlanarFaces(model, -Vec3::UnitY());
    REQUIRE_FALSE(sides.empty());
    const auto front = cad::facePlane(model, sides.front().face);
    REQUIRE(front);
    CHECK((front->normal + Vec3::UnitY()).norm() < 1e-9);
}

TEST_CASE("axial profile of a turned shaft", "[cad][section]") {
    using namespace shaft;
    const cad::Model model = load("shaft.step");
    // WCS at the minor end's face centre, Z along the shaft axis.
    Transform3 toWcs = Transform3::Identity();
    toWcs.translation() = Vec3(0, 0, -(kMajorLength + kMinorLength));
    const auto profile = cad::axialProfile(model, toWcs, 1e-4);
    REQUIRE_FALSE(profile.empty());
    CHECK_THAT(
        geom2d::totalArea(profile),
        WithinRel(kMajorDiameter / 2 * kMajorLength + kMinorDiameter / 2 * kMinorLength, 1e-6));
    geom2d::Aabb2 b;
    for (const auto& r : profile) {
        b.extend(r.bounds());
    }
    CHECK_THAT(b.min.x(), WithinAbs(-(kMajorLength + kMinorLength), 1e-6));
    CHECK_THAT(b.max.x(), WithinAbs(0.0, 1e-6));
    CHECK_THAT(b.max.y(), WithinAbs(kMajorDiameter / 2, 1e-6));
    CHECK_THAT(b.min.y(), WithinAbs(0.0, 1e-9));
}

TEST_CASE("a part that is not round turns to its whole silhouette (#386)",
          "[cad][section][envelope]") {
    const auto outline = [](const geom2d::Regions& regions) {
        geom2d::Aabb2 b;
        for (const auto& r : regions) {
            b.extend(r.bounds());
        }
        return b;
    };
    SECTION("a square bar on the axis: out to its corners, whatever way it is turned") {
        const cad::Model bar = cad::boxSolid(Vec3(-10, -10, 0), Vec3(20, 20, 30));
        for (const double angle : {0.0, 3.0, 28.0}) {
            INFO("turned " << angle << " degrees");
            const Transform3 turned(Eigen::AngleAxisd(degToRad(angle), Vec3::UnitZ()));
            REQUIRE_FALSE(cad::turnsAboutZ(bar, turned));
            const geom2d::Regions profile = cad::axialEnvelope(bar, turned, 1e-3);
            const geom2d::Aabb2 b = outline(profile);
            // Never inside the corners (14.142), and no further out than the tolerance.
            CHECK(b.max.y() >= 10.0 * std::sqrt(2.0) - 1e-6);
            CHECK(b.max.y() <= 10.0 * std::sqrt(2.0) + 1e-3);
            CHECK_THAT(b.min.x(), WithinAbs(0.0, 1e-6));
            CHECK_THAT(b.max.x(), WithinAbs(30.0, 1e-6));
            CHECK_THAT(geom2d::totalArea(profile), WithinRel(30.0 * 10.0 * std::sqrt(2.0), 1e-4));
        }
    }
    SECTION("a hex 55 across the flats, a flat square to X: its corners at 31.754") {
        std::vector<Vec3> corners;
        const double r = 55.0 / std::sqrt(3.0);
        for (int k = 0; k < 6; ++k) {
            const double a = degToRad(30.0 + 60.0 * k);
            corners.emplace_back(r * std::cos(a), r * std::sin(a), 0.0);
        }
        const cad::Model hex = cad::prismSolid(corners, Vec3(0, 0, 20));
        const geom2d::Aabb2 b = outline(cad::axialEnvelope(hex, Transform3::Identity(), 1e-3));
        CHECK(b.max.y() >= r - 1e-6);
        CHECK(b.max.y() <= r + 1e-3);
    }
    SECTION("cross holes leave the diameter exact: no point of the outline past it") {
        using namespace fixtures::livetool;
        const cad::Model part = load("live.step");
        REQUIRE_FALSE(cad::turnsAboutZ(part, Transform3::Identity()));
        const geom2d::Regions profile = cad::axialEnvelope(part, Transform3::Identity(), 1e-3);
        for (const auto& region : profile) {
            for (const Vec2& p : region.outer.discretize(1e-3)) {
                CHECK(p.y() <= kDiameter / 2.0 + 1e-6);
            }
        }
        CHECK_THAT(outline(profile).max.y(), WithinAbs(kDiameter / 2.0, 1e-6));
        CHECK_THAT(outline(profile).min.x(), WithinAbs(0.0, 1e-6));
        CHECK_THAT(outline(profile).max.x(), WithinAbs(kLength, 1e-6));
        // The cross hole's gap at the axis is closed off from outside, so it is filled.
        CHECK_THAT(geom2d::totalArea(profile), WithinRel(kDiameter / 2.0 * kLength, 1e-4));
    }
}

TEST_CASE("a cross hole into a bore leaves the bore's outline as it is without it (#626)",
          "[cad][section][envelope]") {
    // Ø40, 60 long, bored 35 deep: straight, or from Ø24 at the front to Ø16.
    const auto bored = [](double front, double back) {
        return cad::revolvedAboutZ(
            {{-60, 0}, {-35, 0}, {-35, back}, {0, front}, {0, 20}, {-60, 20}});
    };
    const auto crossed = [](const cad::Model& part, double diameter, double z) {
        return cad::subtracted(
            part, cad::cylinderSolid(Vec3(-50, 0, z), Vec3::UnitX(), diameter / 2.0, 100.0));
    };
    // Every point of the turned outline, in the bore or on the outside diameter.
    const auto outline = [](const cad::Model& part, bool inBore) {
        REQUIRE_FALSE(cad::turnsAboutZ(part, Transform3::Identity()));
        std::vector<Vec2> out;
        for (const auto& region : cad::axialEnvelope(part, Transform3::Identity(), 1e-3)) {
            for (const Vec2& p : region.outer.discretize(1e-3)) {
                if (p.x() > -34.99 && p.x() < -0.01 && (p.y() < 15.0) == inBore) {
                    out.push_back(p);
                }
            }
        }
        return out;
    };
    const double diameter = GENERATE(3.0, 8.0, 12.0);
    CAPTURE(diameter);
    SECTION("a straight bore") {
        const cad::Model part = crossed(bored(10, 10), diameter, -28);
        for (const Vec2& p : outline(part, true)) {
            CHECK_THAT(p.y(), WithinAbs(10.0, 1e-6));
        }
        for (const Vec2& p : outline(part, false)) {
            CHECK_THAT(p.y(), WithinAbs(20.0, 1e-6));
        }
        CHECK_THAT(geom2d::totalArea(cad::axialEnvelope(part, Transform3::Identity(), 1e-3)),
                   WithinAbs(60.0 * 20.0 - 35.0 * 10.0, 1e-4));
    }
    SECTION("a tapered bore keeps the small steps, never outside its wall") {
        const std::vector<Vec2> points = outline(crossed(bored(12, 8), diameter, -20), true);
        double stepped = 0.0;
        for (const Vec2& p : points) {
            const double wall = 12.0 + p.x() * 4.0 / 35.0;
            CHECK(p.y() <= wall + 1e-4);
            CHECK(p.y() >= wall - 5e-3);
            stepped = std::max(stepped, wall - p.y());
        }
        CHECK(stepped > 1e-3);
    }
    SECTION("a flat in the bore stays") {
        // Its corners are on the bore, its middle 8 from the axis.
        const cad::Model round = cad::cylinderSolid(Vec3(0, 0, -35), Vec3::UnitZ(), 10.0, 36.0);
        const cad::Model part =
            crossed(cad::subtracted(
                        cad::cylinderSolid(Vec3(0, 0, -60), Vec3::UnitZ(), 20.0, 60.0),
                        cad::subtracted(round, cad::boxSolid(Vec3(-15, 8, -40), Vec3(30, 9, 50)))),
                    diameter, -28);
        double nearest = 1e9;
        for (const Vec2& p : outline(part, true)) {
            nearest = std::min(nearest, p.y());
        }
        CHECK_THAT(nearest, WithinAbs(8.0, 5e-3));
        CHECK_THAT(geom2d::totalArea(cad::axialEnvelope(part, Transform3::Identity(), 1e-3)),
                   WithinAbs(60.0 * 20.0 - 35.0 * 8.0, 0.1));
    }
}

TEST_CASE("a part keeps its turned outline for each frame it is asked in",
          "[cad][section][envelope]") {
    // Ø20, 30 long, with a Ø4 hole across it.
    const auto make = [] {
        return cad::subtracted(cad::cylinderSolid(Vec3::Zero(), Vec3::UnitZ(), 10.0, 30.0),
                               cad::cylinderSolid(Vec3(-20, 0, 12), Vec3::UnitX(), 2.0, 40.0));
    };
    struct Asked {
        Transform3 frame;
        double tolerance;
    };
    const auto turned = [](double angle, const Vec3& axis) {
        return Transform3(Eigen::AngleAxisd(angle, axis));
    };
    const std::vector<Asked> asked{
        {Transform3::Identity(), 1e-3},
        {Transform3::Identity(), 1e-2},
        {Transform3(Eigen::Translation3d(0, 0, -30)), 1e-3}, // zero at the front
        {turned(kPi, Vec3::UnitX()), 1e-3},                  // end for end
        {turned(0.3, Vec3::UnitZ()), 1e-3},
        {turned(kPi / 2.0, Vec3::UnitY()), 1e-2}, // turning about the hole
    };
    const auto same = [](const geom2d::Regions& a, const geom2d::Regions& b) {
        return std::ranges::equal(a, b, [](const geom2d::Region& x, const geom2d::Region& y) {
            return x.outer == y.outer && x.holes == y.holes;
        });
    };
    // Each as a part that was asked nothing before makes it.
    std::vector<geom2d::Regions> alone;
    for (const Asked& a : asked) {
        alone.push_back(cad::axialEnvelope(make(), a.frame, a.tolerance));
        for (std::size_t i = 0; i + 1 < alone.size(); ++i) {
            CHECK_FALSE(same(alone[i], alone.back()));
        }
    }
    const cad::Model part = make();
    const cad::Model copy = part.independentCopy();
    std::vector<std::future<std::vector<geom2d::Regions>>> threads;
    for (const cad::Model* model : {&part, &part, &copy}) {
        threads.push_back(std::async(std::launch::async, [model, &asked] {
            std::vector<geom2d::Regions> found;
            for (const Asked& a : asked) {
                found.push_back(cad::axialEnvelope(*model, a.frame, a.tolerance));
            }
            return found;
        }));
    }
    for (auto& thread : threads) {
        const std::vector<geom2d::Regions> found = thread.get();
        for (std::size_t i = 0; i < asked.size(); ++i) {
            CAPTURE(i);
            CHECK(same(found[i], alone[i]));
            CHECK(same(cad::axialEnvelope(part, asked[i].frame, asked[i].tolerance), alone[i]));
        }
    }
}

TEST_CASE("edges across an axis, and points inside the part", "[cad][subshape]") {
    using namespace block_pocket;
    const cad::Model model = load("block_pocket.step");
    int across = 0;
    int along = 0;
    for (int i = 1; i <= cad::subShapeCount(model, cad::SubShapeType::Edge); ++i) {
        const auto sig = cad::signatureOf(model, cad::SubShapeType::Edge, i);
        const bool horizontal = cad::edgeAcross(model, i, Vec3::UnitZ());
        // Vertical lines (the block's and the pocket's corners) are not across Z; lines and
        // fillet arcs at one height are. (A circle's direction is its axis: the pocket's fillet
        // arcs point along Z too, but lie at a face's height.)
        const double z = sig.centroid.z();
        const bool atFace = std::abs(z) < 1e-6 || std::abs(z - kHeight) < 1e-6 ||
                            std::abs(z - (kHeight - kPocketDepth)) < 1e-6;
        if (std::abs(std::abs(sig.direction.z()) - 1.0) < 1e-9 && !atFace) {
            CHECK_FALSE(horizontal);
            ++along;
        } else {
            CHECK(horizontal);
            ++across;
        }
    }
    CHECK(along >= 8);   // four block corners, four pocket walls' joins
    CHECK(across >= 16); // top and bottom outlines, the pocket's rim and floor
    CHECK(cad::containsPoint(model, Vec3(5, 5, 5)));
    CHECK_FALSE(cad::containsPoint(model, Vec3(kPocketX + 5, kPocketY + 5, kHeight - 1)));
    CHECK_FALSE(cad::containsPoint(model, Vec3(-1, 5, 5)));
}

namespace {

/// The planar face across Z whose centroid is at height `z`, facing up or down.
int horizontalFaceAt(const cad::Model& model, double z, bool up) {
    for (int i = 1; i <= cad::subShapeCount(model, cad::SubShapeType::Face); ++i) {
        const cad::ShapeSignature s = cad::signatureOf(model, cad::SubShapeType::Face, i);
        if (std::abs(s.centroid.z() - z) < 1e-6 && std::abs(s.direction.z()) > 1.0 - 1e-9) {
            const cad::FaceOutline o = cad::faceOutline(model, i, Transform3::Identity());
            if (o.facesUp == up) {
                return i;
            }
        }
    }
    return 0;
}

} // namespace

TEST_CASE("a pocket's floor outline leaves out the holes going down from it", "[cad][section]") {
    SECTION("a through hole in a slot's floor") {
        using namespace slot_plate;
        const cad::Model model = load("slot_plate.step");
        const int floor = horizontalFaceAt(model, kFloor, true);
        REQUIRE(floor > 0);
        const cad::FaceOutline kept = cad::faceOutline(model, floor, Transform3::Identity());
        REQUIRE(kept.regions.size() == 1);
        CHECK(kept.regions.front().holes.size() == 1);
        const cad::FaceOutline open =
            cad::faceOutline(model, floor, Transform3::Identity(), 1e-3, false);
        REQUIRE(open.regions.size() == 1);
        CHECK(open.regions.front().holes.empty());
        CHECK_THAT(open.regions.front().area(), WithinRel((kSlotX1 - kSlotX0) * kWidth, 1e-6));
    }
    SECTION("every hole in a plate's top, and in its underside") {
        using namespace hole_plate;
        const cad::Model model = load("hole_plate.step");
        for (const auto& [z, up] : {std::pair{kThickness, true}, std::pair{0.0, false}}) {
            const int face = horizontalFaceAt(model, z, up);
            REQUIRE(face > 0);
            CHECK_FALSE(cad::faceOutline(model, face, Transform3::Identity())
                            .regions.front()
                            .holes.empty());
            const cad::FaceOutline open =
                cad::faceOutline(model, face, Transform3::Identity(), 1e-3, false);
            REQUIRE(open.regions.size() == 1);
            CHECK(open.regions.front().holes.empty());
        }
    }
    SECTION("posts standing up from the floor stay out") {
        using namespace posts_pocket;
        const cad::Model model = load("posts_pocket.step");
        const int floor = horizontalFaceAt(model, kHeight - kPocketDepth, true);
        REQUIRE(floor > 0);
        const cad::FaceOutline open =
            cad::faceOutline(model, floor, Transform3::Identity(), 1e-3, false);
        REQUIRE(open.regions.size() == 1);
        CHECK(open.regions.front().holes.size() == 2);
    }
    SECTION("a boss in a recess, coming up past the floor, stays out") {
        using namespace recess_boss;
        const cad::Model model = load("recess_boss.step");
        const int floor = horizontalFaceAt(model, kFloor, true);
        REQUIRE(floor > 0);
        const cad::FaceOutline open =
            cad::faceOutline(model, floor, Transform3::Identity(), 1e-3, false);
        REQUIRE(open.regions.size() == 1);
        // The tall boss only: the other ends below the floor.
        CHECK(open.regions.front().holes.size() == 1);
        CHECK_FALSE(open.regions.front().contains(Vec2(kTall[0], kTall[1])));
        CHECK(open.regions.front().contains(Vec2(kTall[0] + kBossDiameter / 2 + 0.1, kTall[1])));
        CHECK(open.regions.front().contains(Vec2(kLow[0], kLow[1])));
    }
}
