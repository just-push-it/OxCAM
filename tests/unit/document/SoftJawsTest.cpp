// SPDX-FileCopyrightText: OxCAM contributors
// SPDX-License-Identifier: GPL-3.0-or-later
//
// Soft jaws for a vise, cut to the part they hold (DL-0145, #558).

#include "DocumentProbe.hpp"
#include "SoftJawVise.hpp"
#include "TestProject.hpp"

#include <ocam/cad/Features.hpp>
#include <ocam/cad/Primitives.hpp>
#include <ocam/cad/SubShape.hpp>
#include <ocam/cad/Tessellation.hpp>
#include <ocam/document/Commands.hpp>
#include <ocam/document/Generate.hpp>
#include <ocam/document/ProjectIo.hpp>
#include <ocam/document/SoftJaws.hpp>
#include <ocam/foundation/Error.hpp>

#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>
#include <catch2/matchers/catch_matchers_exception.hpp>
#include <catch2/matchers/catch_matchers_floating_point.hpp>
#include <catch2/matchers/catch_matchers_string.hpp>

#include <algorithm>
#include <cmath>
#include <functional>
#include <numbers>
#include <set>
#include <string>
#include <vector>

using namespace ocam;
using namespace ocam::document;
using Catch::Matchers::ContainsSubstring;
using Catch::Matchers::MessageMatches;

namespace {

// -- Parts, in the jaws' frame: the vise closes along X, the jaw tops are at Z 0, and the part
// reaches `g` below them ----------------------------------------------------------------------

cad::Model polygon(const std::vector<Vec2>& points, double z0, double z1) {
    std::vector<Vec3> p;
    for (const Vec2& v : points) {
        p.emplace_back(v.x(), v.y(), z0);
    }
    return cad::prismSolid(p, {0, 0, z1 - z0});
}

cad::Model moved(const cad::Model& m, const Vec3& by) {
    Transform3 t = Transform3::Identity();
    t.translation() = by;
    return cad::transformed(m, t);
}

/// 40 x 60 mm with its bottom edges rounded 2 mm where the jaws are, and a pocket and two holes
/// in its underside.
cad::Model roundedBlock(double g) {
    cad::Model m = cad::boxSolid({-20, -30, -g}, {40, 60, 20});
    for (const double side : {-1.0, 1.0}) {
        // The edge's square corner outside a 2 mm round, along Y.
        const cad::Model corner =
            cad::subtracted(cad::boxSolid({side > 0 ? 18.0 : -21.0, -31, -g - 1}, {3, 62, 3}),
                            cad::cylinderSolid({side * 18, -32, -g + 2}, Vec3::UnitY(), 2, 64));
        // (The cylinder leaves the piece beside it above its middle: there is none, the box ends.)
        m = cad::subtracted(m, corner);
    }
    m = cad::subtracted(m, cad::boxSolid({-8, -10, -g - 1}, {16, 20, 4}));
    for (const double y : {-20.0, 20.0}) {
        m = cad::subtracted(m, cad::cylinderSolid({0, y, -g - 1}, Vec3::UnitZ(), 3.3, 30));
    }
    return m;
}

cad::Model angledPlate(double g) {
    return polygon({{-20, -35}, {20, -35}, {20, 5}, {2, 35}, {-20, 35}}, -g, 12 - g);
}

/// A plate with a 3 mm chamfer along one side and across one end of its underside, and a 3 mm
/// round along the other side. The other end is a step 5 mm up with a chamfer of its own. A
/// recess in the underside, 0.8 mm deep, opens through a 1 mm notch across the side's chamfer.
cad::Model chamferedPlate(double g) {
    cad::Model m = cad::boxSolid({-20, -30, -g}, {40, 60, 20});
    m = cad::subtracted(m, cad::boxSolid({-30, 18, -g - 1}, {60, 20, 6}));
    const auto chamfer = [&](const Vec3& at, const Vec3& in, const Vec3& along, double size) {
        // The corner under the edge, 1 mm outside the plate as well.
        const Vec3 out = at - in - Vec3::UnitZ();
        const std::vector<Vec3> corner{out, out + (size + 2) * in,
                                       out + (size + 2) * Vec3::UnitZ()};
        m = cad::subtracted(m, cad::prismSolid(corner, along));
    };
    chamfer({-20, -40, -g}, Vec3::UnitX(), {0, 80, 0}, 3);
    chamfer({-30, -30, -g}, Vec3::UnitY(), {60, 0, 0}, 3);
    chamfer({-30, 30, 5 - g}, -Vec3::UnitY(), {60, 0, 0}, 1);
    m = cad::subtracted(
        m, cad::subtracted(cad::boxSolid({17, -31, -g - 1}, {4, 62, 4}),
                           cad::cylinderSolid({17, -32, 3 - g}, Vec3::UnitY(), 3, 64)));
    m = cad::subtracted(m, cad::boxSolid({-8, -10, -g - 1}, {16, 20, 1.8}));
    return cad::subtracted(m, cad::boxSolid({-21, 4, -g - 1}, {20, 1, 1.8}));
}

/// A round flange over a 26 mm hub 4 mm high, bored through.
cad::Model hubbedFlange(double g) {
    cad::Model m = cad::cylinderSolid({0, 0, -g}, Vec3::UnitZ(), 26, 14);
    m = cad::subtracted(m, cad::cylinderSolid({0, 0, -g - 1}, Vec3::UnitZ(), 30, 5, 13));
    return cad::subtracted(m, cad::cylinderSolid({0, 0, -g - 1}, Vec3::UnitZ(), 7, 30));
}

/// Slots in its ends and sides, one leaving a thin wall in the jaw, and a step.
cad::Model notchedPlate(double g) {
    cad::Model m = cad::boxSolid({-24, -32, -g}, {48, 64, 14});
    m = cad::subtracted(m, cad::boxSolid({-14, 22, -g - 1}, {9, 20, 20}));
    m = cad::subtracted(m, cad::boxSolid({-30, -12, -g - 1}, {14, 2, 20}));
    m = cad::subtracted(m, cad::boxSolid({14, -8, -g - 1}, {20, 16, 20}));
    return cad::subtracted(m, cad::boxSolid({-30, -40, -g - 1}, {60, 18, 4}));
}

/// A T seen from above: its head in the first jaw, its stem in the second.
cad::Model tee(double g) {
    return polygon(
        {{-22, -30}, {-10, -30}, {-10, -9}, {22, -9}, {22, 9}, {-10, 9}, {-10, 30}, {-22, 30}}, -g,
        12 - g);
}

/// Grooves along both sides, below the jaw tops.
cad::Model groovedBlock(double g) {
    cad::Model m = cad::boxSolid({-20, -28, -g}, {40, 56, 18});
    m = cad::subtracted(m, cad::boxSolid({-30, -40, 2.5 - g}, {13, 80, 2}));
    return cad::subtracted(m, cad::boxSolid({17, -40, 2.5 - g}, {13, 80, 2}));
}

/// Its sides facing the jaws lean out `degrees` going up.
cad::Model leaningBlock(double g, double degrees) {
    const double k = std::tan(degrees * std::numbers::pi / 180) * 16;
    const std::vector<Vec3> ends{
        {-20, -28, -g}, {20, -28, -g}, {20 + k, -28, 16 - g}, {-20 - k, -28, 16 - g}};
    return cad::prismSolid(ends, {0, 56, 0});
}

/// A three-cornered plate: two of its sides run at a slant from one jaw into the other.
cad::Model slantedPlate(double g) {
    return polygon({{-20, -30}, {20, 30}, {-20, 0}}, -g, 14);
}

/// A 20 mm round bar lying along the jaws.
cad::Model lyingBar(double g) {
    return cad::cylinderSolid({0, -30, 10 - g}, Vec3::UnitY(), 10, 60);
}

struct Size {
    double thickness = 35.0;
    double width = 100.0;
    double height = 30.0;
};

SoftJawBlanks between(cad::Model part, double gap, const Size& b = {}) {
    SoftJawBlanks in;
    in.part = std::move(part);
    in.names = {"'Fixed jaw'", "'Moving jaw'"};
    in.blanks = {
        cad::boxSolid({-gap / 2 - b.thickness, -b.width / 2, -b.height},
                      {b.thickness, b.width, b.height}),
        cad::boxSolid({gap / 2, -b.width / 2, -b.height}, {b.thickness, b.width, b.height})};
    return in;
}

std::array<cad::Model, 2> cut(const SoftJawBlanks& in, double gap, double clearance = 0.0,
                              double relief = 0.0, LengthUnit unit = LengthUnit::Millimeter) {
    CancelToken cancel;
    NullProgress progress;
    return cutSoftJaws(in, gap, clearance, relief, unit, cancel, progress);
}

/// Solid by solid: with several on both sides at once the cut takes nothing.
double overlap(const cad::Model& a, const cad::Model& b) {
    double shared = 0.0;
    for (const cad::Model& x : cad::solidsOf(a)) {
        for (const cad::Model& y : cad::solidsOf(b)) {
            shared += x.info().volume - cad::subtracted(x, y).info().volume;
        }
    }
    return shared;
}

} // namespace

TEST_CASE("soft jaws fit the part, let it out and pull straight back", "[document][softjaws]") {
    struct Case {
        const char* name;
        cad::Model part;
        double grip, clearance, relief;
    };
    const std::vector<Case> cases{
        {"rounded edge", roundedBlock(6), 6, 0, 0},
        {"relieved", roundedBlock(6), 6, 0, 6},
        {"with clearance", roundedBlock(6), 6, 0.05, 6},
        {"angled side", angledPlate(5), 5, 0, 6},
        {"hub and flange", hubbedFlange(8), 8, 0, 0},
        {"flange loose", hubbedFlange(8), 8, 0.05, 0},
        {"notched", notchedPlate(7), 7, 0, 0},
        {"notched relieved", notchedPlate(7), 7, 0, 6},
        {"T", tee(6), 6, 0, 0},
        {"grooved", groovedBlock(7), 7, 0, 0},
        {"bar held past its middle", lyingBar(13), 13, 0, 0},
        {"slanted across the gap", slantedPlate(6), 6, 0, 0},
        {"slanted, relieved", slantedPlate(6), 6, 0, 6},
    };
    constexpr double kGap = 3.0;
    for (const Case& c : cases) {
        INFO(c.name);
        const SoftJawBlanks in = between(c.part, kGap);
        const std::array<cad::Model, 2> jaws = cut(in, kGap, c.clearance, c.relief);
        for (std::size_t j = 0; j < 2; ++j) {
            INFO("jaw " << j);
            const double side = j == 0 ? -1.0 : 1.0;
            CHECK(jaws[j].info().volume < in.blanks[j].info().volume - 100.0);
            // Held: the jaw is in by the clearance.
            CHECK(overlap(moved(jaws[j], {-side * c.clearance, 0, 0}), c.part) < 0.05);
            for (const double up : {0.05, 1.0, 3.0, c.grip - 0.5}) {
                CHECK(overlap(jaws[j], moved(c.part, {0, 0, up})) < 0.05);
            }
            for (const double back : {0.05, 1.0, 5.0, 20.0}) {
                CHECK(overlap(moved(jaws[j], {side * back, 0, 0}), c.part) < 0.05);
            }
            // And it is the part's own size: moved into the jaw or down, the part hits it.
            CHECK(overlap(jaws[j], moved(c.part, {side * (0.05 + c.clearance), 0, 0})) > 0.5);
            // (The bar's lowest line is over the gap: 0.11 mm down it is on the floors.)
            const double down = c.grip == 13.0 ? 0.2 : 0.05;
            // (Off the walls by a hair: a cut between walls that touch can fail.)
            CHECK(overlap(jaws[j], moved(c.part, {-side * 0.005, 0, -down})) > 0.5);
        }
    }
}

TEST_CASE("soft jaws rest the part on each flat that looks down", "[document][softjaws]") {
    const auto jaws = cut(between(hubbedFlange(8), 3), 3);
    // Beside the hub the flange's face is 4 mm below the jaw tops; under the hub, 8 mm.
    const auto depthAt = [&](const Vec2& p) {
        const cad::Model probe = cad::cylinderSolid({p.x(), p.y(), -20}, Vec3::UnitZ(), 0.5, 30);
        return (30.0 - overlap(probe, jaws[1]) / (std::numbers::pi * 0.25)) - 10.0;
    };
    CHECK(std::abs(depthAt({20, 0}) - 4.0) < 1e-3);
    CHECK(std::abs(depthAt({10, 0}) - 8.0) < 1e-3);
    CHECK(std::abs(depthAt({4, 0}) - 8.0) < 1e-3); // no jaw in the bore
    CHECK(std::abs(depthAt({33, 0})) < 1e-3);      // the jaw's top
}

TEST_CASE("soft jaws go straight down past the part's chamfers, rounds and narrow notches",
          "[document][softjaws]") {
    constexpr double kGap = 3.0;
    constexpr double kGrip = 9.0;
    const double turned = GENERATE(0.0, 90.0, 180.0, 270.0);
    const double clearance = GENERATE(0.0, 0.1);
    const double relief = GENERATE(0.0, 4.0);
    CAPTURE(turned, clearance, relief);
    Transform3 turn = Transform3::Identity();
    turn.linear() =
        Eigen::AngleAxisd(turned * std::numbers::pi / 180.0, Vec3::UnitZ()).toRotationMatrix();
    const cad::Model part = cad::transformed(chamferedPlate(kGrip), turn);
    const auto jaws = cut(between(part, kGap), kGap, clearance, relief);
    bool step = false;
    for (std::size_t j = 0; j < 2; ++j) {
        INFO("jaw " << j);
        const double side = j == 0 ? -1.0 : 1.0;
        // A floor under the plate and one under its step: no ledge at the recess's depth, and none
        // where the chamfers and the round end.
        for (const cad::PlanarFace& f : cad::findPlanarFaces(jaws[j])) {
            if (f.facingUp && f.height < -1e-6) {
                INFO("floor at " << f.height);
                CHECK((std::abs(f.height + kGrip) < 1e-6 || std::abs(f.height + 4.0) < 1e-6));
                step = step || std::abs(f.height + 4.0) < 1e-6;
            }
        }
        // Closed, with no needles.
        const geom3d::Mesh mesh = cad::tessellate(jaws[j], {0.002, 0.1});
        CHECK(mesh.isClosed());
        CHECK(std::abs(mesh.signedVolume() - jaws[j].info().volume) < 1.0);
        for (const geom3d::Mesh& face : cad::tessellateEachFace(jaws[j], {0.002, 0.1})) {
            const Vec3 size = face.bounds().max - face.bounds().min;
            INFO("face " << size.transpose());
            CHECK(face.surfaceArea() > 0.02 * size.norm());
        }
        for (const double back : {0.01, 1.0, 5.0}) {
            CHECK(overlap(moved(jaws[j], {side * back, 0, 0}), part) < 0.05);
        }
        for (const double up : {0.05, 3.0}) {
            CHECK(overlap(moved(jaws[j], {side * 0.01, 0, 0}), moved(part, {0, 0, up})) < 0.05);
        }
        CHECK(overlap(jaws[j], moved(part, {side * (0.05 + clearance), 0, 0})) > 0.5);
        CHECK(overlap(jaws[j], moved(part, {0, 0, -0.05})) > 0.5);
    }
    CHECK(step);
}

TEST_CASE("soft jaws are cut to the full depth beside a shoulder that ends in rounded corners",
          "[document][softjaws]") {
    // A 40 x 60 mm plate with a shoulder 3 mm high along the fixed jaw's side. The clearance puts a
    // round of its own size where the shoulder runs into the corner's (#643).
    struct Case {
        double corner, shoulder, grip;
        std::vector<double> clearances;
    };
    const std::vector<Case> cases{
        {5, 4, 8, {0.0, 0.01, 0.02, 0.03, 0.04, 0.05, 0.06, 0.07, 0.08, 0.09, 0.1, 0.2}},
        {5, 4, 6, {0.0, 0.02, 0.05, 0.1, 0.15}},
        {8, 6, 6, {0.0, 0.02, 0.05, 0.1, 0.15, 0.2}},
        {8, 6, 8, {0.02, 0.05, 0.1, 0.15, 0.2}},
    };
    constexpr double kGap = 3.0;
    for (const Case& c : cases) {
        cad::Model part = cad::boxSolid({-20, -30, -c.grip}, {40, 60, 20});
        for (const double x : {-1.0, 1.0}) {
            for (const double y : {-1.0, 1.0}) {
                const Vec3 centre(x * (20 - c.corner), y * (30 - c.corner), -c.grip - 1);
                const Vec3 from(std::min(centre.x(), x * 21), std::min(centre.y(), y * 31),
                                centre.z());
                const cad::Model corner =
                    cad::subtracted(cad::boxSolid(from, {c.corner + 1, c.corner + 1, 30}),
                                    cad::cylinderSolid(centre, Vec3::UnitZ(), c.corner, 30));
                part = cad::subtracted(part, corner);
            }
        }
        part =
            cad::subtracted(part, cad::boxSolid({-21, -31, -c.grip - 1}, {c.shoulder + 1, 62, 4}));
        for (const double clearance : c.clearances) {
            CAPTURE(c.corner, c.shoulder, c.grip, clearance);
            const auto jaws = cut(between(part, kGap), kGap, clearance);
            // The pocket seen from above, and the shoulder's strip of it along the wall.
            const double round = c.corner + clearance;
            const double pocket = (18.5 + clearance) * (60 + 2 * clearance) -
                                  (2 - std::numbers::pi / 2) * round * round;
            double strip = 0.0;
            for (int i = 0; i < 1000; ++i) {
                const double in = std::max(round - (i + 0.5) / 1000 * c.shoulder, 0.0);
                strip += (60 + 2 * clearance - 2 * (round - std::sqrt(round * round - in * in))) *
                         c.shoulder / 1000;
            }
            for (std::size_t j = 0; j < 2; ++j) {
                INFO("jaw " << j);
                double deep = 0.0;
                double ledge = 0.0;
                for (const cad::PlanarFace& f : cad::findPlanarFaces(jaws[j])) {
                    if (f.facingUp && f.height < -1e-6) {
                        INFO("floor at " << f.height);
                        const bool isDeep = std::abs(f.height + c.grip) < 1e-6;
                        CHECK((isDeep || std::abs(f.height + c.grip - 3) < 1e-6));
                        (isDeep ? deep : ledge) += f.area;
                    }
                }
                CHECK(std::abs(ledge - (j == 0 ? strip : 0.0)) < 0.2);
                CHECK(std::abs(deep + ledge - pocket) < 0.2);
                const double side = j == 0 ? -1.0 : 1.0;
                // Held, off the walls by a hair.
                CHECK(overlap(part, moved(jaws[j], {side * (0.005 - clearance), 0, 0})) < 0.5);
            }
        }
    }
}

TEST_CASE("a jaw hollow under its pocket is not taken for one cut too deep",
          "[document][softjaws]") {
    // A slot along the jaw under the pocket's floor, its ceiling at -4 and past `step` at -3. The
    // floor is looked at right on the step, the middle of the pocket.
    const double step = GENERATE(-10.25, -10.75);
    SoftJawBlanks in = between(cad::boxSolid({-20, -30, -6}, {40, 60, 20}), 3);
    const double y = -in.blanks[0].info().bounds.max.y() - 10;
    for (const double wide : {8.0, 0.0}) {
        const cad::Model slot =
            cad::boxSolid({step - wide, y, -20}, {wide + 4, -2 * y, wide > 0 ? 16.0 : 17.0});
        in.blanks[0] = cad::subtracted(in.blanks[0], slot);
    }
    const auto jaws = cut(in, 3);
    // The pocket, less what the slot had taken of it.
    CHECK(std::abs(in.blanks[0].info().volume - jaws[0].info().volume -
                   60 * (18.5 * 6 - 12 * 2 - 4 * 1)) < 0.01);
}

TEST_CASE("corner relief lets the cutter's edge reach the corner", "[document][softjaws]") {
    // A plain block's corner at (20, 30): the pocket holds a 6 mm cutter that touches its tip.
    const cad::Model block = cad::boxSolid({-20, -30, -6}, {40, 60, 20});
    const auto sharp = cut(between(block, 3), 3);
    const auto relieved = cut(between(block, 3), 3, 0, 6);
    const double c = 3.0 * std::numbers::sqrt2 / 2.0;
    const cad::Model cutter = cad::cylinderSolid({20 - c, 30 - c, -6}, Vec3::UnitZ(), 3, 6);
    CHECK(overlap(sharp[1], cutter) > 1.0);
    CHECK(overlap(relieved[1], cutter) < 0.05);
}

TEST_CASE("soft jaws that cannot hold the part are refused", "[document][softjaws]") {
    const auto refusal = [](const SoftJawBlanks& in, double gap, double clearance = 0.0,
                            LengthUnit unit = LengthUnit::Millimeter) {
        try {
            (void)cut(in, gap, clearance, 0.0, unit);
        } catch (const Error& e) {
            return std::string(e.what());
        }
        return std::string();
    };
    const cad::Model block = roundedBlock(6);
    CHECK_THAT(refusal(between(block, 3, {35, 55, 30}), 3),
               ContainsSubstring("past the end of 'Fixed jaw'") && ContainsSubstring("60.000 mm") &&
                   ContainsSubstring("55.000 mm"));
    CHECK_THAT(refusal(between(block, 3, {15, 100, 30}), 3),
               ContainsSubstring("through the back of 'Fixed jaw'"));
    CHECK_THAT(refusal(between(block, 3, {35, 100, 6}), 3),
               ContainsSubstring("through the bottom of 'Fixed jaw'"));
    CHECK_THAT(refusal(between(block, 3, {35, 100, 6}), 3, 0.0, LengthUnit::Inch),
               ContainsSubstring("0.236 in"));
    CHECK_THAT(refusal(between(block, 0), 0), ContainsSubstring("more than twice the clearance"));
    CHECK_THAT(refusal(between(block, 1), 1, 0.5),
               ContainsSubstring("more than twice the clearance (1.000 mm)"));
    CHECK_THAT(refusal(between(leaningBlock(6, 5), 3), 3),
               ContainsSubstring("'Fixed jaw' has no upright side"));
    CHECK_THAT(refusal(between(leaningBlock(6, 1), 3), 3), ContainsSubstring("no upright side"));
    CHECK(refusal(between(leaningBlock(6, 0), 3), 3).empty());
    CHECK_THAT(refusal(between(lyingBar(6), 3), 3), ContainsSubstring("no upright side"));
    // Wholly in one jaw.
    CHECK_THAT(refusal(between(moved(block, {25, 0, 0}), 3, {60, 100, 30}), 3),
               ContainsSubstring("'Fixed jaw' has no upright side"));
    // A blank thinned behind and below: the pocket takes all that joins its two ends.
    SoftJawBlanks split = between(block, 3);
    split.blanks[1] = cad::subtracted(split.blanks[1], cad::boxSolid({0, -40, -40}, {60, 80, 36}));
    split.blanks[1] = cad::subtracted(split.blanks[1], cad::boxSolid({19, -40, -40}, {60, 80, 60}));
    CHECK_THAT(refusal(split, 3), ContainsSubstring("cuts 'Moving jaw' in pieces"));
    // Hollow below or behind, though the jaw is deep and thick enough at its edges.
    const auto without = [&](const cad::Model& hollow) {
        SoftJawBlanks in = between(block, 3);
        in.blanks[1] = cad::subtracted(in.blanks[1], hollow);
        return refusal(in, 3);
    };
    CHECK_THAT(without(cad::boxSolid({5, -10, -40}, {10, 20, 36})),
               ContainsSubstring("through the bottom of 'Moving jaw'"));
    CHECK_THAT(without(cad::boxSolid({15, -10, -20}, {40, 20, 17})),
               ContainsSubstring("through the back of 'Moving jaw'"));
    // Hollows the pocket does not reach, and holes right through, as for bolts.
    CHECK(without(cad::boxSolid({5, -10, -40}, {10, 20, 33})).empty());
    CHECK(without(cad::boxSolid({22, -10, -20}, {40, 20, 17})).empty());
    CHECK(without(cad::cylinderSolid({12, 15, -40}, Vec3::UnitZ(), 4, 60)).empty());
    CHECK(without(cad::cylinderSolid({0, 15, -6}, Vec3::UnitX(), 4, 60)).empty());
}

TEST_CASE("the depth at which soft jaws clear a bolt is the deepest that does",
          "[document][softjaws]") {
    const auto refusal = [](const std::function<cad::Model(double)>& held, double grip,
                            const cad::Model& bolt) {
        SoftJawBlanks in = between(held(grip), 3);
        in.others = {bolt};
        in.partHeldAt = held;
        try {
            (void)cut(in, 3);
        } catch (const Error& e) {
            return std::string(e.what());
        }
        return std::string();
    };
    const auto depthIn = [](const std::string& message) {
        const std::string before = "less than ";
        const auto at = message.find(before);
        REQUIRE(at != std::string::npos);
        return std::stod(message.substr(at + before.size()));
    };
    const auto pin = [](double x, double y, double top) {
        return cad::cylinderSolid({x, y, -25}, Vec3::UnitZ(), 2, 25 + top);
    };
    // Under the flange, whose floor is 4 mm above the hub's; under the hub.
    CHECK(refusal(hubbedFlange, 8, pin(20, 0, -4.5)).empty());
    CHECK(std::abs(depthIn(refusal(hubbedFlange, 8, pin(20, 0, -3))) - 7.0) < 1.5e-3);
    CHECK(std::abs(depthIn(refusal(hubbedFlange, 8, pin(8, 0, -7))) - 7.0) < 1.5e-3);
    // Held less deep its leaning ends are shorter: the pocket stops short of the pin at 6 mm,
    // though the pin comes up to 3 mm.
    const auto leaning = [](double g) {
        const std::vector<Vec3> side{
            {-20, -28, -g}, {-20, 28, -g}, {-20, 44, 16 - g}, {-20, -44, 16 - g}};
        return cad::prismSolid(side, {40, 0, 0});
    };
    const double depth = depthIn(refusal(leaning, 8, pin(8, 36, -3)));
    CHECK(depth > 5.98);
    CHECK(depth < 6.005);
    CHECK(refusal(leaning, depth, pin(8, 36, -3)).empty());
    CHECK_FALSE(refusal(leaning, depth + 0.02, pin(8, 36, -3)).empty());
    // Out of the jaw tops: no depth clears it.
    CHECK(refusal(roundedBlock, 6, pin(8, 0, 5)) == "the pocket reaches a bolt in 'Moving jaw'");
    // On the jaw tops, against the pocket's wall, or in the vise under the jaw.
    CHECK(refusal(roundedBlock, 6, cad::boxSolid({5, -10, 0}, {10, 20, 5})).empty());
    CHECK(refusal(roundedBlock, 6, cad::boxSolid({20, -10, -10}, {5, 20, 10})).empty());
    CHECK(refusal(roundedBlock, 6, cad::boxSolid({5, -10, -60}, {10, 20, 30})).empty());
}

TEST_CASE("a flat level with the jaw tops is not in the soft jaws", "[document][softjaws]") {
    // The step is 6 mm up: gripped so deep, it lies on the jaws' tops.
    const geom3d::Aabb3 held = boundsBelow(::ocam::test::softJawPart(), 6.0);
    CHECK(std::abs(held.max.x() - 30.0) < 0.01);
    CHECK(std::abs(held.max.y() - 20.0) < 0.01);
}

TEST_CASE("cutting soft jaws can be cancelled", "[document][softjaws]") {
    CancelToken cancel;
    cancel.requestCancel();
    NullProgress progress;
    CHECK_THROWS_AS(
        cutSoftJaws(between(tee(6), 3), 3, 0, 0, LengthUnit::Millimeter, cancel, progress),
        OperationCancelled);
}

namespace {

ModelEntry& modelOf(Project& p, const Uuid& id) {
    return *std::find_if(p.models.begin(), p.models.end(),
                         [&](const ModelEntry& m) { return m.id == id; });
}

/// The part held in the soft jaw vise, its box the stock, turned a quarter so that the vise closes
/// along its Y.
struct Held {
    Document doc;
    Uuid part;
    Uuid setup;

    explicit Held(double clearance = 0.0,
                  const WorkholdingPackage& vise = ::ocam::test::softJawVise(),
                  const cad::Model& model = ::ocam::test::softJawPart()) {
        part = ::ocam::test::edit(doc).addImportedModel(::ocam::test::imported("Part", model));
        setup = ::ocam::test::edit(doc).addSetup(part);
        CancelToken cancel;
        NullProgress progress;
        doc.useWorkholding(vise, importWorkholdingBodies(vise, cancel, progress), setup);
        change([&](Setup& s) {
            s.workholding->rotation = 90;
            s.workholding->softJaws->clearance = clearance;
        });
    }
    void change(const std::function<void(Setup&)>& f) {
        ::ocam::test::edit(doc).modify("change", [&](Project& p) { f(*p.findSetup(setup)); });
    }
    const Setup& holds() const { return *doc.project().findSetup(setup); }
    SoftJawsReport generate() { return ::ocam::test::edit(doc).generateSoftJaws(setup); }
};

const PosedPart& partNamed(const WorkholdingPose& pose, const char* name) {
    const auto it = std::find_if(pose.parts.begin(), pose.parts.end(),
                                 [&](const PosedPart& p) { return p.name == name; });
    REQUIRE(it != pose.parts.end());
    return *it;
}

bool same(const Transform3& a, const Transform3& b) {
    return a.isApprox(b, 1e-9);
}

} // namespace

TEST_CASE("generating soft jaws adds the jaws, their blanks and a setup to cut them",
          "[document][softjaws]") {
    const double clearance = GENERATE(0.0, 0.05);
    Held h(clearance);
    CHECK(h.holds().workholding->softJaws->gap == 3.0);
    CHECK_FALSE(h.holds().workholding->softJaws->model);
    // Until then the vise closes on the stock, with its blanks.
    const Project before = h.doc.project();
    const auto uncut = setupWorkholdingPose(h.doc, h.holds());
    CHECK(std::abs(uncut->opening - uncut->stockWidth) < 1e-9);
    CHECK(partNamed(*uncut, "Fixed soft jaw").jawSide == 0);

    const SoftJawsReport made = h.generate();
    const Project& p = h.doc.project();
    REQUIRE(p.models.size() == 3);
    REQUIRE(p.setups.size() == 2);
    const Setup& cuts = p.setups.front();
    CHECK(cuts.id == made.setup);
    CHECK(p.setups.back().id == h.setup);
    CHECK(cuts.operations.empty());
    CHECK(cuts.modelId == made.model);
    CHECK(cuts.stock.model == made.blanks);
    CHECK(cuts.wcs == h.holds().wcs);
    CHECK(h.holds().workholding->softJaws->model == made.model);
    CHECK_FALSE(softJawsOutOfDate(h.doc, cuts));
    CHECK_FALSE(softJawsOutOfDate(h.doc, h.holds()));
    CHECK(p.validate().empty());

    // The blanks are the stock, 3 mm apart, and stand on the vise.
    const auto stock = h.doc.stockShape(made.setup);
    REQUIRE(stock);
    CHECK(std::abs(stock->bounds().size().y() - 53.0) < 1e-6);
    const auto cutting = setupWorkholdingPose(h.doc, cuts);
    const auto holding = setupWorkholdingPose(h.doc, h.holds());
    REQUIRE(cutting);
    REQUIRE(holding);
    CHECK(std::abs(cutting->opening - 3.0) < 1e-9);
    CHECK(std::abs(holding->opening - (3.0 - 2.0 * clearance)) < 1e-9);
    CHECK(cutting->parts.size() == 3);
    CHECK(holding->parts.size() == 5);
    CHECK(holding->warnings.empty());
    // The vise does not move between the two; its moving jaw does, by the clearance.
    CHECK(same(partNamed(*cutting, "Base").toWcs, partNamed(*holding, "Base").toWcs));
    CHECK(std::abs((partNamed(*cutting, "Moving body").toWcs.translation() -
                    partNamed(*holding, "Moving body").toWcs.translation())
                       .norm() -
                   2.0 * clearance) < 1e-9);

    // The part sits in the finished jaws, on their floor and against their walls.
    const cad::Model part =
        cad::transformed(*h.doc.model(h.part), h.holds().wcs.toParent().inverse() *
                                                   p.findModel(h.part)->placement.toParent());
    for (const char* name : {"Fixed soft jaw", "Moving soft jaw"}) {
        INFO(name);
        const PosedPart& posed = partNamed(*holding, name);
        const cad::Model* jaw = posedPartModel(h.doc, posed);
        REQUIRE(jaw);
        CHECK(jaw->info().solids == 1);
        const cad::Model there = cad::transformed(*jaw, posed.toWcs);
        // 300 mm2 of wall, its arcs found to 1 um.
        CHECK(overlap(there, part) < 0.3);
        CHECK(overlap(there, moved(part, {0, 0, -0.05})) > 0.5);
        // The jaw's top is the grip depth above the part's lowest face.
        CHECK(std::abs(there.info().bounds.max.z() - part.info().bounds.min.z() - 6.0) < 1e-5);
        CHECK(overlap(cad::transformed(*h.doc.model(made.model),
                                       h.holds().wcs.toParent().inverse() *
                                           p.findModel(made.model)->placement.toParent()),
                      part) < 0.3);
    }

    h.doc.undo();
    CHECK(h.doc.project() == before);
    h.doc.redo();
    CHECK(h.doc.project().setups.size() == 2);

    // Saved and opened again, they are the same and up to date.
    const auto file = std::filesystem::temp_directory_path() / "oxcam_test_soft_jaws.ocam";
    h.doc.save(file);
    const Document opened = Document::open(file);
    std::filesystem::remove(file);
    CHECK(opened.project() == h.doc.project());
    CHECK_FALSE(softJawsOutOfDate(opened, *opened.project().findSetup(h.setup)));
}

TEST_CASE("soft jaws are cut from the jaws alone where the vise's bodies have more",
          "[document][softjaws]") {
    using ::ocam::test::JawsAre;
    // Bolts under the pocket, and bolts beside it.
    const double boltZ = GENERATE(15.0, 36.0);
    const int rotation = GENERATE(90, 270);
    CAPTURE(boltZ, rotation);
    const WorkholdingPackage vise = ::ocam::test::softJawVise(JawsAre::InBodies, 55.0, boltZ);
    Held h(0.0, vise, ::ocam::test::softJawLever());
    Held plain(0.0, ::ocam::test::softJawVise(), ::ocam::test::softJawLever());
    for (Held* each : {&h, &plain}) {
        each->change([&](Setup& s) { s.workholding->rotation = rotation; });
    }
    const auto uncut = setupWorkholdingPose(h.doc, h.holds());
    REQUIRE(uncut->parts.size() == 2);
    // Closing along the part the pocket is deeper than the jaw, not than the vise's body.
    h.change([](Setup& s) { s.workholding->rotation = 0; });
    CHECK_THROWS_MATCHES(
        h.generate(), Error,
        MessageMatches(ContainsSubstring("the back of the jaw of 'Fixed jaw body'") &&
                       ContainsSubstring("the jaw is 25.000 mm thick")));
    h.change([&](Setup& s) { s.workholding->rotation = rotation; });
    const SoftJawsReport made = h.generate();
    const SoftJawsReport own = plain.generate();
    CHECK(h.doc.project().validate().empty());

    // The two jaws and nothing else of the vise.
    const cad::Model& blanks = *h.doc.model(made.blanks);
    const cad::Model& jaws = *h.doc.model(made.model);
    CHECK(blanks.info().solids == 2);
    CHECK(jaws.info().solids == 2);
    const geom3d::Aabb3 box = plain.doc.model(own.blanks)->info().bounds;
    CHECK((blanks.info().bounds.min - box.min).norm() < 1e-5);
    CHECK((blanks.info().bounds.max - box.max).norm() < 1e-5);
    CHECK(jaws.info().volume < blanks.info().volume - 100.0);

    const auto cutting = setupWorkholdingPose(h.doc, *h.doc.project().findSetup(made.setup));
    const auto holding = setupWorkholdingPose(h.doc, h.holds());
    REQUIRE(cutting);
    REQUIRE(holding);
    CHECK(cutting->parts.size() == 2); // the bodies
    REQUIRE(holding->parts.size() == 4);
    CHECK(holding->warnings.empty());
    for (const PosedPart& body : cutting->parts) {
        INFO(body.name);
        CHECK(body.withoutSolid > 0);
        const cad::Model* rest = posedPartModel(h.doc, body);
        REQUIRE(rest);
        CHECK(rest->info().solids == 6);
        // Everything but the jaw, which is the stock.
        const cad::Model there = cad::transformed(*rest, body.toWcs);
        CHECK(overlap(cad::transformed(
                          blanks, h.doc.project().findSetup(made.setup)->wcs.toParent().inverse() *
                                      h.doc.project().findModel(made.blanks)->placement.toParent()),
                      there) < 1e-3);
    }
    std::set<Uuid> ids;
    std::vector<cad::Model> shown;
    for (const PosedPart& p : holding->parts) {
        ids.insert(p.id);
        shown.push_back(cad::transformed(*posedPartModel(h.doc, p), p.toWcs));
    }
    CHECK(ids.size() == 4);
    for (std::size_t a = 0; a < shown.size(); ++a) {
        for (std::size_t b = a + 1; b < shown.size(); ++b) {
            CHECK(overlap(shown[a], shown[b]) < 1e-3); // nothing is there twice
        }
    }
    // Both setups check for collisions with all of it.
    CHECK(fixtureBodiesInWcs(h.doc, *h.doc.project().findSetup(made.setup)).size() == 2);
    CHECK(fixtureBodiesInWcs(h.doc, h.holds()).size() == 4);

    const auto file = std::filesystem::temp_directory_path() / "oxcam_test_soft_jaw_bodies.ocam";
    h.doc.save(file);
    const Document opened = Document::open(file);
    std::filesystem::remove(file);
    CHECK(opened.project() == h.doc.project());
    CHECK_FALSE(softJawsOutOfDate(opened, *opened.project().findSetup(h.setup)));

    // A bolt's face picked instead of the jaw's: out of date, and what was cut is still what is
    // out.
    const int cut = h.doc.project().findModel(made.model)->softJaws->blanks[0].solid;
    ::ocam::test::edit(h.doc).modify("pick", [&](Project& p) {
        WorkholdingTemplate& w = p.workholdings.front();
        const WorkholdingPart body = w.parts.front();
        const cad::Model& m = *h.doc.modelData(body.sha256);
        for (int f = 1; f <= cad::subShapeCount(m, cad::SubShapeType::Face); ++f) {
            const auto g = cad::subShapeGeometry(m, cad::SubShapeType::Face, f);
            if (g.kind == cad::SubShapeGeometry::Kind::Plane && g.direction.y() > 0.999 &&
                std::abs(g.point.y()) < 1e-6 &&
                cad::solidOf(m, cad::SubShapeType::Face, f) != cut) {
                *std::find_if(w.datums.begin(), w.datums.end(), [](const WorkholdingDatum& d) {
                    return d.name == "Fixed jaw face";
                }) = pickedDatum("Fixed jaw face", body, m, cad::SubShapeType::Face, f);
            }
        }
    });
    // The vise closes square to the face, however far off the other face's middle it is.
    const Project& picked = h.doc.project();
    CHECK(poseInJaws(picked.workholdings.front(), picked.workholdings.front().holdings.front(), {},
                     3.0)
              .templateToWcs.linear()
              .isApprox(poseInJaws(vise.workholding, vise.workholding.holdings.front(), {}, 3.0)
                            .templateToWcs.linear(),
                        1e-9));
    CHECK(softJawsOutOfDate(h.doc, h.holds()));
    const auto stays = setupWorkholdingPose(h.doc, h.holds());
    REQUIRE(stays->parts.size() == holding->parts.size());
    for (std::size_t k = 0; k < stays->parts.size(); ++k) {
        CHECK(stays->parts[k].withoutSolid == holding->parts[k].withoutSolid);
    }
    h.doc.undo();
}

TEST_CASE("soft jaws whose pocket reaches a jaw bolt are refused with the depth that clears it",
          "[document][softjaws]") {
    using ::ocam::test::JawsAre;
    // The bolts' heads reach up to 2.5 mm below the jaw tops, under the lever.
    Held h(0.0, ::ocam::test::softJawVise(JawsAre::InBodies, 15.0, 36.0),
           ::ocam::test::softJawLever());
    const bool inches = GENERATE(false, true);
    ::ocam::test::edit(h.doc).modify("unit", [&](Project& p) {
        p.displayUnit = inches ? LengthUnit::Inch : LengthUnit::Millimeter;
    });
    const Project before = h.doc.project();
    CHECK_THROWS_MATCHES(
        h.generate(), Error,
        MessageMatches(ContainsSubstring("the pocket reaches a bolt in the jaw of 'Fixed jaw "
                                         "body': the grip depth must be less than ") &&
                       ContainsSubstring(inches ? "0.098 in" : "2.500 mm")));
    CHECK(h.doc.project() == before); // the grip depth stays as it was set
    h.change([&](Setup& s) { s.workholding->gripDepth = inches ? 0.098 * 25.4 : 2.5; });
    CHECK_NOTHROW(h.generate());
    h.change([&](Setup& s) { s.workholding->gripDepth = 2.51; });
    CHECK_THROWS_MATCHES(h.generate(), Error, MessageMatches(ContainsSubstring("reaches a bolt")));
    // The bolts just past the lever's ends: it is held at its full depth, unless clearance takes
    // the pocket out to them.
    Held beside(0.0, ::ocam::test::softJawVise(JawsAre::InBodies, 50.7, 36.0),
                ::ocam::test::softJawLever());
    CHECK_NOTHROW(beside.generate());
    beside.change([](Setup& s) { s.workholding->softJaws->clearance = 1.0; });
    CHECK_THROWS_MATCHES(beside.generate(), Error,
                         MessageMatches(ContainsSubstring("reaches a bolt")));
}

TEST_CASE("generating soft jaws again can be cancelled", "[document][softjaws]") {
    Held h;
    (void)h.generate();
    h.doc.undo();
    const Project before = h.doc.project();
    CancelToken cancel;
    cancel.requestCancel();
    NullProgress progress;
    // The jaws made last are kept, and are the same.
    CHECK_THROWS_AS(makeSoftJaws(h.doc, h.holds(), cancel, progress), OperationCancelled);
    CHECK(h.doc.project() == before);
    CHECK_NOTHROW(h.generate());
}

TEST_CASE("generated soft jaws stay where they are on their members as the vise closes",
          "[document][softjaws]") {
    // The faces' middles opposite each other, and 10 mm apart along the jaws.
    const double longer = GENERATE(0.0, 20.0);
    const bool straight = GENERATE(false, true); // as such a vise is read from its file
    CAPTURE(longer, straight);
    WorkholdingPackage vise =
        ::ocam::test::softJawVise(::ocam::test::JawsAre::OwnModels, 55.0, 15.0, longer);
    if (straight) {
        straightenJawTravel(vise.workholding);
    }
    Held h(0.5, vise, ::ocam::test::softJawLever());
    if (longer > 0.0 && !straight) {
        // The jaw would slide along the part it is cut to; with no clearance it does not move.
        CHECK_THROWS_MATCHES(
            h.generate(), Error,
            MessageMatches(ContainsSubstring("'Moving soft jaw' slides 0.167 mm")));
        h.change([](Setup& s) { s.workholding->softJaws->clearance = 0.0; });
        CHECK_NOTHROW(h.generate());
        return;
    }
    const SoftJawsReport made = h.generate();
    const Setup& cuts = *h.doc.project().findSetup(made.setup);
    const auto cutting = setupWorkholdingPose(h.doc, cuts);
    const auto holding = setupWorkholdingPose(h.doc, h.holds());
    const Transform3 cutAt =
        cuts.wcs.toParent().inverse() * h.doc.project().findModel(made.model)->placement.toParent();
    for (const auto& [jaw, body] :
         {std::pair{"Fixed soft jaw", "Fixed body"}, std::pair{"Moving soft jaw", "Moving body"}}) {
        INFO(jaw);
        CHECK(same(partNamed(*holding, jaw).toWcs.inverse() * partNamed(*holding, body).toWcs,
                   cutAt.inverse() * partNamed(*cutting, body).toWcs));
    }
    const Vec3 closed = partNamed(*holding, "Fixed soft jaw").toWcs.inverse() *
                        partNamed(*holding, "Moving soft jaw").toWcs.translation();
    CHECK((closed - Vec3(-1.0, 0.0, 0.0)).norm() < 1e-9);
}

TEST_CASE("generated soft jaws are out of date when their vise closes another way",
          "[document][softjaws]") {
    // The vise's file has the jaws at the gap, where another way to close does not move them.
    Held h(0.5, ::ocam::test::softJawVise(::ocam::test::JawsAre::OwnModels, 55.0, 15.0, 0.0, 3.0),
           ::ocam::test::softJawLever());
    h.generate();
    REQUIRE_FALSE(softJawsOutOfDate(h.doc, h.holds()));
    const auto closing = [&](const Vec3& direction) {
        ::ocam::test::edit(h.doc).modify("direction", [&](Project& p) {
            p.workholdings.front().members.front().direction = direction.normalized();
        });
    };
    SECTION("along the jaws") {
        closing({0.05, 1.0, 0.0});
        CHECK(softJawsOutOfDate(h.doc, h.holds()));
        CHECK(setupWorkholdingPose(h.doc, h.holds())->warnings.size() == 1);
        CHECK_THROWS_MATCHES(
            h.generate(), Error,
            MessageMatches(ContainsSubstring("'Moving soft jaw' slides 0.050 mm along")));
    }
    SECTION("up or down") {
        const double up = GENERATE(-0.05, 0.05);
        closing({0.0, 1.0, up}); // it closes the other way
        CHECK(softJawsOutOfDate(h.doc, h.holds()));
        CHECK_THROWS_MATCHES(
            h.generate(), Error,
            MessageMatches(ContainsSubstring(up < 0.0 ? "'Moving soft jaw' goes up 0.050 mm"
                                                      : "'Moving soft jaw' goes down 0.050 mm")));
        // Without a clearance it does not move.
        h.change([](Setup& s) { s.workholding->softJaws->clearance = 0.0; });
        CHECK_NOTHROW(h.generate());
        CHECK_FALSE(softJawsOutOfDate(h.doc, h.holds()));
    }
}

TEST_CASE("a zero picked on a generated soft jaw is where the vise holds the jaw",
          "[document][softjaws][wcs]") {
    const bool moving = GENERATE(false, true);
    CAPTURE(moving);
    Held h(0.0, ::ocam::test::softJawVise(), ::ocam::test::softJawLever());
    const Uuid jaws = h.generate().model;
    using T = cad::SubShapeType;
    // The jaw's back, which stays the same face whatever the clearance.
    const auto back = [&] {
        const cad::Model& m = *h.doc.model(jaws);
        for (int f = 1; f <= cad::subShapeCount(m, T::Face); ++f) {
            const auto g = cad::subShapeGeometry(m, T::Face, f);
            const double side = moving ? 1.0 : -1.0;
            if (g.kind == cad::SubShapeGeometry::Kind::Plane && g.direction.x() * side > 0.999 &&
                std::abs(g.point.x() -
                         (side > 0 ? m.info().bounds.max.x() : m.info().bounds.min.x())) < 1e-6) {
                return f;
            }
        }
        return 0;
    };
    const int face = back();
    REQUIRE(face > 0);
    // Where it was cut, and the way to the other jaw, project frame.
    const auto cut = [&] {
        const Transform3 at = h.doc.project().findModel(jaws)->placement.toParent();
        return Vec3(at * cad::subShapeGeometry(*h.doc.model(jaws), T::Face, back()).point);
    };
    const auto inward = [&] {
        const Transform3 at = h.doc.project().findModel(jaws)->placement.toParent();
        return Vec3(at.linear() * Vec3(moving ? -1.0 : 1.0, 0.0, 0.0));
    };
    h.change([&](Setup& s) {
        WcsOrigin o;
        o.from = OriginFrom::Point;
        o.point =
            ShapeRef{jaws, T::Face, face, cad::signatureOf(*h.doc.model(jaws), T::Face, face)};
        s.originFrom = o;
    });
    CHECK((h.holds().wcs.origin - cut()).norm() < 1e-9);
    const Vec3 first = h.holds().wcs.origin;

    // The clearance alone changes nothing until the jaws are generated again. Then the moving jaw
    // closes by twice the clearance from where it was cut, and the zero goes with it.
    h.change([](Setup& s) { s.workholding->softJaws->clearance = 0.5; });
    CHECK(h.holds().wcs.origin == first);
    CHECK(h.generate().model == jaws);
    CHECK((h.holds().wcs.origin - (cut() + (moving ? 1.0 : 0.0) * inward())).norm() < 1e-6);

    h.change([](Setup& s) { s.workholding->softJaws->clearance = 0.0; });
    h.generate();
    CHECK((h.holds().wcs.origin - cut()).norm() < 1e-6);
    CHECK((h.holds().wcs.origin - first).norm() < 1e-6);
}

TEST_CASE("a finished soft jaw is of the project's own model each time a project is opened",
          "[document][softjaws]") {
    Held h;
    const Uuid jaws = h.generate().model;
    const auto check = [&](const Document& doc) {
        const auto pose = shownWorkholdingPose(doc, *doc.project().findSetup(h.setup));
        const cad::Model& whole = *doc.model(jaws);
        int found = 0;
        for (const PosedPart& p : pose->parts) {
            const cad::Model* jaw = p.jawSide != 0 ? posedPartModel(doc, p) : nullptr;
            const int n = jaw ? cad::subShapeCount(*jaw, cad::SubShapeType::Face) : 0;
            for (int f = 1; f <= n; ++f) {
                found += cad::subShapeIn(*jaw, cad::SubShapeType::Face, f, whole) > 0 ? 1 : 0;
            }
        }
        CHECK(found == cad::subShapeCount(whole, cad::SubShapeType::Face));
    };
    check(h.doc);
    const auto file = std::filesystem::temp_directory_path() / "soft_jaws_opened_again.ocam";
    h.doc.save(file);
    for (int opened = 0; opened < 2; ++opened) {
        check(Document::open(file));
    }
    check(h.doc);
    // A closed project's jaws are let go the next time any are asked for; an open one's stay.
    const auto jawOf = [&](const Document& doc) {
        const auto pose = shownWorkholdingPose(doc, *doc.project().findSetup(h.setup));
        return *posedPartModel(doc, partNamed(*pose, "Moving soft jaw"));
    };
    const cad::Model open = jawOf(h.doc);
    const cad::Model closed = jawOf(Document::open(file));
    CHECK(closed.isShared());
    check(h.doc);
    CHECK_FALSE(closed.isShared());
    CHECK(open.isShared());
    std::filesystem::remove(file);
}

TEST_CASE("the parts of a vise with generated soft jaws that stop at their limit are marked",
          "[document][softjaws]") {
    Held h;
    (void)h.generate();
    const auto marked = [&] {
        std::set<std::string> out;
        const auto pose = shownWorkholdingPose(h.doc, h.holds());
        for (const PosedPart& p : pose->parts) {
            if (p.outOfReach) {
                out.insert(p.name);
            }
        }
        return out;
    };
    CHECK(marked().empty());
    ::ocam::test::edit(h.doc).modify(
        "limit", [](Project& p) { p.workholdings.front().members.front().minTravel = -40.0; });
    CHECK(marked() == std::set<std::string>{"Moving body", "Moving soft jaw"});
}

TEST_CASE("a jaw that is one solid with the vise's body is refused", "[document][softjaws]") {
    Held h(0.0, ::ocam::test::softJawVise(::ocam::test::JawsAre::OneSolid));
    const Project before = h.doc.project();
    CHECK_THROWS_MATCHES(h.generate(), Error,
                         MessageMatches(ContainsSubstring("a solid of its own")));
    CHECK(h.doc.project() == before);
}

TEST_CASE("changed soft jaws stay as they were cut until generated again", "[document][softjaws]") {
    Held h;
    const SoftJawsReport made = h.generate();
    const auto before = setupWorkholdingPose(h.doc, h.holds());
    const std::string cutFrom = h.doc.project().findModel(made.model)->sha256;

    // A pick on the floor, in the setup that cuts them.
    const cad::Model& jaws = *h.doc.model(made.model);
    using T = cad::SubShapeType;
    const auto floorOf = [](const cad::Model& m, double z) {
        for (int f = 1; f <= cad::subShapeCount(m, T::Face); ++f) {
            const auto g = cad::subShapeGeometry(m, T::Face, f);
            if (g.kind == cad::SubShapeGeometry::Kind::Plane && g.direction.z() > 0.999 &&
                std::abs(g.point.z() - z) < 1e-6) {
                return f;
            }
        }
        return 0;
    };
    const int floor = floorOf(jaws, -6.0);
    REQUIRE(floor > 0);
    ::ocam::test::edit(h.doc).modify("pick", [&](Project& p) {
        Operation op;
        op.type = "pocket2d";
        op.name = "Jaws";
        ShapeRef ref;
        ref.modelId = made.model;
        ref.index = floor;
        ref.signature = cad::signatureOf(jaws, T::Face, floor);
        op.geometry.push_back(ref);
        p.findSetup(made.setup)->operations.push_back(op);
    });

    SECTION("the grip depth") {
        h.change([](Setup& s) { s.workholding->gripDepth = 8.0; });
        CHECK(softJawsOutOfDate(h.doc, h.holds()));
        CHECK(softJawsOutOfDate(h.doc, *h.doc.project().findSetup(made.setup)));
        CHECK(softJawsModelOutOfDate(h.doc, made.model));
        CHECK(softJawsModelOutOfDate(h.doc, made.blanks));
        const auto now = setupWorkholdingPose(h.doc, h.holds());
        CHECK(same(now->templateToWcs, before->templateToWcs));
        REQUIRE(now->warnings.size() == 1);
        CHECK(h.doc.project().findModel(made.model)->sha256 == cutFrom);

        const Project was = h.doc.project();
        const SoftJawsReport again = h.generate();
        CHECK(again.model == made.model);
        CHECK(again.blanks == made.blanks);
        CHECK(again.setup == made.setup);
        const Project& p = h.doc.project();
        CHECK(p.models.size() == 3);
        CHECK(p.setups.size() == 2);
        CHECK_FALSE(softJawsOutOfDate(h.doc, h.holds()));
        CHECK(p.findModel(made.model)->sha256 != cutFrom);
        // The vise is 2 mm higher on the part, and the setup's zero is still the part's.
        const auto higher = setupWorkholdingPose(h.doc, h.holds());
        CHECK(std::abs(
                  (higher->templateToWcs.translation() - before->templateToWcs.translation()).z() -
                  2.0) < 1e-6);
        CHECK(p.findSetup(made.setup)->wcs == h.holds().wcs);
        // The operation has the floor, now 8 mm down.
        const ShapeRef& ref = p.findSetup(made.setup)->operations.front().geometry.front();
        CHECK(again.picks.broken.empty());
        CHECK(ref.index == floorOf(*h.doc.model(made.model), -8.0));
        h.doc.undo();
        CHECK(h.doc.project() == was);
    }
    SECTION("the same settings, cut otherwise by an earlier version") {
        const double volume = h.doc.model(made.model)->info().volume;
        const auto spec = h.doc.project().findModel(made.model)->softJaws;
        const SoftJaws settings = *h.holds().workholding->softJaws;
        h.change([](Setup& s) { s.workholding->softJaws->relief = 6.0; });
        h.generate();
        REQUIRE(std::abs(h.doc.model(made.model)->info().volume - volume) > 1.0);
        ::ocam::test::edit(h.doc).modify("as saved", [&](Project& p) {
            for (ModelEntry& m : p.models) {
                if (m.id == made.model) {
                    m.softJaws = spec;
                }
            }
            p.findSetup(h.setup)->workholding->softJaws = settings;
        });
        REQUIRE_FALSE(softJawsOutOfDate(h.doc, h.holds()));

        const SoftJawsReport again = h.generate();
        CHECK(again.model == made.model);
        CHECK(again.picks.broken.empty());
        CHECK(std::abs(h.doc.model(made.model)->info().volume - volume) < 1e-3);
        // Generated once more, nothing changes.
        const Project was = h.doc.project();
        h.generate();
        CHECK(h.doc.project() == was);
    }
    SECTION("a setting set back is up to date again") {
        h.change([](Setup& s) { s.workholding->softJaws->relief = 6.0; });
        CHECK(softJawsOutOfDate(h.doc, h.holds()));
        h.change([](Setup& s) { s.workholding->softJaws->relief = 0.0; });
        CHECK_FALSE(softJawsOutOfDate(h.doc, h.holds()));
    }
    SECTION("moving the part takes the vise with it") {
        ::ocam::test::edit(h.doc).modify(
            "move", [&](Project& p) { modelOf(p, h.part).placement.origin += Vec3(5, 0, 0); });
        CHECK_FALSE(softJawsOutOfDate(h.doc, h.holds()));
    }
    SECTION("a zero of its own goes with the vise") {
        ::ocam::test::edit(h.doc).modify(
            "zero", [&](Project& p) { p.findSetup(made.setup)->wcs.origin += Vec3(1, 2, 3); });
        const Vec3 zero = h.doc.project().findSetup(made.setup)->wcs.origin;
        h.change([](Setup& s) { s.workholding->gripDepth = 8.0; });
        (void)h.generate();
        CHECK((h.doc.project().findSetup(made.setup)->wcs.origin - zero - Vec3(0, 0, 2)).norm() <
              1e-6);
    }
    SECTION("a setup that was deleted is made again") {
        ::ocam::test::edit(h.doc).modify("delete", [&](Project& p) {
            std::erase_if(p.setups, [&](const Setup& s) { return s.id == made.setup; });
        });
        const SoftJawsReport again = h.generate();
        CHECK(again.model == made.model);
        CHECK(h.doc.project().setups.size() == 2);
        CHECK(h.doc.project().models.size() == 3);
    }
    SECTION("without the jaws' model the vise closes on the stock again") {
        ::ocam::test::edit(h.doc).removeModel(made.model);
        CHECK_FALSE(h.holds().workholding->softJaws->model);
        const auto pose = setupWorkholdingPose(h.doc, h.holds());
        CHECK(std::abs(pose->opening - pose->stockWidth) < 1e-9);
        // Generated again, the blanks and the setup with its toolpaths are used again.
        const SoftJawsReport again = h.generate();
        const Project& p = h.doc.project();
        CHECK(again.blanks == made.blanks);
        CHECK(again.setup == made.setup);
        CHECK(p.models.size() == 3);
        REQUIRE(p.setups.size() == 2);
        const Setup& cuts = *p.findSetup(made.setup);
        CHECK(cuts.operations.size() == 1);
        CHECK(cuts.modelId == again.model);
        CHECK(cuts.stock.model == made.blanks);
        CHECK(cuts.workholding->cutsJaws == again.model);
        CHECK_FALSE(cuts.workholding->softJaws);
        CHECK(cuts.wcs == h.holds().wcs);
        CHECK_FALSE(softJawsOutOfDate(h.doc, h.holds()));
    }
    SECTION("deleted blanks are made again, and names given to them stay") {
        ::ocam::test::edit(h.doc).modify(
            "rename", [&](Project& p) { modelOf(p, made.model).name = "My jaws"; });
        ::ocam::test::edit(h.doc).removeModel(made.blanks);
        const SoftJawsReport again = h.generate();
        const Project& p = h.doc.project();
        CHECK(again.model == made.model);
        CHECK(p.models.size() == 3);
        CHECK(p.findModel(made.model)->name == "My jaws");
        CHECK(p.findSetup(made.setup)->stock.model == again.blanks);
    }
}

TEST_CASE("soft jaws by commands", "[document][softjaws][commands]") {
    Held h;
    Document& doc = h.doc;
    const std::string setup = h.setup.toString();
    const auto run = [&](const char* name, const Json& args) {
        return commands::run(doc, name, args);
    };
    const auto refusal = [&](const char* name, const Json& args) {
        const Project before = doc.project();
        try {
            (void)run(name, args);
        } catch (const Error& e) {
            CHECK(doc.project() == before);
            return std::string(e.what());
        }
        return std::string();
    };
    (void)run(
        "setup.workholding",
        {{"setup", setup},
         {"fields", {{"grip_depth", 7.0}, {"soft_jaws", {{"gap", 4.0}, {"corner_relief", 6}}}}}});
    CHECK(h.holds().workholding->softJaws->gap == 4.0);
    CHECK(h.holds().workholding->softJaws->relief == 6.0);
    const Json made = run("setup.generate_soft_jaws", {{"setup", setup}});
    CHECK(made.at("model").at("soft_jaws").at("gap") == 4.0);
    CHECK(made.at("model").at("soft_jaws").at("out_of_date") == false);
    CHECK(made.at("broken").empty());
    (void)run("setup.workholding",
              {{"setup", setup}, {"fields", {{"soft_jaws", {{"clearance", 0.05}}}}}});
    CHECK(run("setup.get", {{"setup", setup}}).at("soft_jaws").at("out_of_date") == true);

    CHECK_THAT(refusal("setup.workholding",
                       {{"setup", setup}, {"fields", {{"jaws", "opening"}, {"opening", 20.0}}}}),
               ContainsSubstring("stay where they were cut"));
    // The setup that cuts them has no place of its own for the vise: not by a value, a reset or a
    // formula.
    const std::string cuts = made.at("setup").at("id");
    ::ocam::test::edit(doc).modify(
        "shift", [&](Project& p) { p.findSetup(*Uuid::parse(cuts))->workholding->shift = 10.0; });
    for (const Json& shift : {Json(5.0), Json(nullptr)}) {
        CHECK_THAT(refusal("setup.set",
                           {{"setup", cuts}, {"fields", {{"workholding", {{"shift", shift}}}}}}),
                   ContainsSubstring("change it there"));
    }
    for (const char* key : {"workholding_shift", "workholding_grip_depth"}) {
        CHECK_THAT(refusal("setup.set", {{"setup", cuts}, {"formulas", {{key, "10"}}}}),
                   ContainsSubstring("change it there"));
    }
    (void)run("setup.set", {{"setup", setup}, {"formulas", {{"workholding_shift", "0"}}}});
    CHECK_THAT(refusal("setup.generate_soft_jaws", {{"setup", made.at("setup").at("id")}}),
               ContainsSubstring("the setup that holds the part"));
    CHECK_THAT(
        refusal("setup.workholding",
                {{"setup", setup}, {"fields", {{"soft_jaws", {{"model", h.part.toString()}}}}}}),
        ContainsSubstring("not generated soft jaws"));
    (void)run("setup.workholding", {{"setup", setup}, {"fields", {{"soft_jaws", {{"gap", 0.1}}}}}});
    CHECK_THAT(refusal("setup.generate_soft_jaws", {{"setup", setup}}),
               ContainsSubstring("more than twice the clearance"));
    (void)run("setup.workholding",
              {{"setup", setup}, {"fields", {{"soft_jaws", {{"gap", 200.0}}}}}});
    CHECK_THAT(refusal("setup.generate_soft_jaws", {{"setup", setup}}), ContainsSubstring("200"));
}

TEST_CASE("a contour along the soft jaws' floors cuts all that the part needs",
          "[document][softjaws][generate]") {
    Held h;
    h.change([](Setup& s) { s.workholding->softJaws->relief = 6.0; });
    const SoftJawsReport made = h.generate();
    const cad::Model& jaws = *h.doc.model(made.model);
    const tooling::Tool mill = testing::withPreset(tooling::makeFlatEndMill(1, 6.0, 25.0, 60.0));
    Operation op;
    op.type = "contour2d";
    op.name = "Jaws";
    op.toolId = mill.id;
    op.presetId = mill.presets.front().id;
    op.heights = defaultHeights(op);
    using T = cad::SubShapeType;
    for (int e = 1; e <= cad::subShapeCount(jaws, T::Edge); ++e) {
        const auto [low, high] = cad::subShapeExtent(jaws, T::Edge, e, Vec3::UnitZ());
        const auto [left, right] = cad::subShapeExtent(jaws, T::Edge, e, Vec3::UnitX());
        const bool atGap = right - left < 1e-6 && std::abs(std::abs(left) - 1.5) < 1e-6;
        if (std::abs(low + 6.0) > 1e-6 || std::abs(high + 6.0) > 1e-6 || atGap) {
            continue;
        }
        ShapeRef ref{made.model, T::Edge, e, cad::signatureOf(jaws, T::Edge, e)};
        ref.contour = left + right < 0.0 ? 1 : 2;
        ref.extendStart = ref.extendEnd = 1.5;
        op.geometry.push_back(ref);
    }
    ::ocam::test::edit(h.doc).modify("contour", [&](Project& p) {
        p.tools.tools.push_back(mill);
        p.findSetup(made.setup)->operations.push_back(op);
    });
    const auto cuts = [&]() -> const Setup& {
        return *h.doc.project().findSetup(made.setup);
    };
    CancelToken cancel;
    NullProgress progress;
    const toolpath::Toolpath path =
        generateToolpath(h.doc, cuts(), cuts().operations.front(), cancel, progress);
    CHECK(std::none_of(path.warnings.begin(), path.warnings.end(), [](const std::string& w) {
        return w.find("out of date") != std::string::npos;
    }));
    const auto nearest = [&](double x, double y) {
        const Vec3 at = cuts().wcs.toParent().inverse() * Vec3(x, y, 0);
        double d = 1e9;
        Vec3 last(0, 0, 1e9);
        for (const toolpath::Move& m : path.moves) {
            if (m.kind == toolpath::MoveKind::Linear && std::abs(m.end.z() - at.z()) < 1e-3 &&
                std::abs(last.z() - at.z()) < 1e-3) {
                const Vec3 u = m.end - last;
                const double t = u.squaredNorm() > 0.0
                                     ? std::clamp((at - last).dot(u) / u.squaredNorm(), 0.0, 1.0)
                                     : 0.0;
                d = std::min(d, (at - last - t * u).norm());
            }
            last = m.end;
            if (std::abs(m.end.z() - at.z()) < 1e-3) {
                d = std::min(d, (m.end - at).norm());
            }
        }
        return d;
    };
    for (const double side : {-1.0, 1.0}) {
        CHECK(nearest(-30, side * 20) < 3.01);  // the part's square corner
        CHECK(nearest(-30, side * 1.5) < 3.01); // where the end wall meets the gap
    }

    // The jaws' own setup says when they are out of date, its toolpaths' keys too.
    const std::string key = toolpathInputKey(h.doc, cuts(), cuts().operations.front());
    h.change([](Setup& s) { s.workholding->gripDepth = 8.0; });
    CHECK(toolpathInputKey(h.doc, cuts(), cuts().operations.front()) != key);
    const auto old = generateToolpath(h.doc, cuts(), cuts().operations.front(), cancel, progress);
    CHECK(std::any_of(old.warnings.begin(), old.warnings.end(), [](const std::string& w) {
        return w.find("soft jaws are out of date") != std::string::npos;
    }));
    h.change([](Setup& s) { s.workholding->gripDepth = 6.0; });
    CHECK(toolpathInputKey(h.doc, cuts(), cuts().operations.front()) == key);
}

TEST_CASE("corner relief is made on parts and tabs narrower than the cutter",
          "[document][softjaws]") {
    // 12 mm between the jaws: from the gap's middle 6 mm to each wall, less than the cutter.
    const auto narrow = cut(between(cad::boxSolid({-6, -30, -6}, {12, 60, 20}), 3), 3, 0, 6);
    const double c = 3.0 * std::numbers::sqrt2 / 2.0;
    for (const double y : {-1.0, 1.0}) {
        const cad::Model cutter =
            cad::cylinderSolid({6 - c, y * (30 - c), -6}, Vec3::UnitZ(), 3, 6);
        CHECK(overlap(narrow[1], cutter) < 0.05);
    }
    // A 5 mm tab into the second jaw: widened to the cutter, both its corners reached.
    cad::Model tab = cad::boxSolid({-20, -30, -6}, {45, 60, 20});
    tab = cad::subtracted(tab, cad::boxSolid({15, 2.5, -7}, {20, 40, 30}));
    tab = cad::subtracted(tab, cad::boxSolid({15, -42.5, -7}, {20, 40, 30}));
    const auto jaws = cut(between(tab, 3), 3, 0, 6);
    CHECK(overlap(jaws[1], tab) < 0.05);
    const auto reaches = [&](double y) { // a cutter somewhere touches the tab's corner
        for (double a = 0.0; a < 360.0; a += 1.0) {
            const double r = a * std::numbers::pi / 180.0;
            const cad::Model cutter = cad::cylinderSolid(
                {25 + 3 * std::cos(r), y + 3 * std::sin(r), -6}, Vec3::UnitZ(), 2.98, 6);
            if (std::cos(r) < 0.0 && overlap(jaws[1], cutter) < 0.05) {
                return true;
            }
        }
        return false;
    };
    CHECK(reaches(2.5));
    CHECK(reaches(-2.5));
}

TEST_CASE("changes around generated soft jaws are taken or refused", "[document][softjaws]") {
    Held h;
    const SoftJawsReport made = h.generate();
    CancelToken cancel;
    NullProgress progress;
    SECTION("another member of the vise past its travel") {
        ::ocam::test::edit(h.doc).modify("stop", [&](Project& p) {
            WorkholdingMember stop;
            stop.name = "Work stop";
            stop.direction = Vec3::UnitX();
            stop.maxTravel = 10.0;
            p.workholdings.front().members.push_back(stop);
            p.findSetup(h.setup)->workholding->travel["Work stop"] = 25.0;
        });
        CHECK_THROWS_WITH(h.generate(), ContainsSubstring("'Work stop'"));
        h.change([](Setup& s) { s.workholding->travel["Work stop"] = 5.0; });
        CHECK_NOTHROW(h.generate());
    }
    SECTION("a pattern's picks on the jaws are followed") {
        const auto onFloor = [&] { // an edge at the bottom of the pocket
            const cad::Model& m = *h.doc.model(made.model);
            for (int e = 1; e <= cad::subShapeCount(m, cad::SubShapeType::Edge); ++e) {
                const auto [low, high] =
                    cad::subShapeExtent(m, cad::SubShapeType::Edge, e, Vec3::UnitZ());
                if (std::abs(low + 6.0) < 1e-6 && std::abs(high + 6.0) < 1e-6) {
                    return ShapeRef{made.model, cad::SubShapeType::Edge, e,
                                    cad::signatureOf(m, cad::SubShapeType::Edge, e)};
                }
            }
            return ShapeRef{};
        }();
        REQUIRE(onFloor.index > 0);
        ::ocam::test::edit(h.doc).modify("pattern", [&](Project& p) {
            OperationFolder f;
            f.name = "Pattern";
            f.pattern = OperationPattern{};
            f.pattern->first.axis = PatternAxis::Picked;
            f.pattern->first.shape = onFloor;
            f.pattern->second = f.pattern->first;
            f.pattern->axisShape = onFloor;
            p.findSetup(made.setup)->folders.push_back(f);
        });
        h.change([](Setup& s) { s.workholding->gripDepth = 8.0; });
        const SoftJawsReport again = h.generate();
        const cad::Model& now = *h.doc.model(again.model);
        const OperationPattern& pattern =
            *h.doc.project().findSetup(again.setup)->folders.front().pattern;
        for (const auto& ref : {pattern.first.shape, pattern.second->shape, pattern.axisShape}) {
            const auto [low, high] = cad::subShapeExtent(now, ref->type, ref->index, Vec3::UnitZ());
            CHECK(std::abs(low + 8.0) < 1e-6);
            CHECK(ref->signature == cad::signatureOf(now, ref->type, ref->index));
        }
    }
    SECTION("another vise with soft jaws") {
        WorkholdingPackage other = ::ocam::test::softJawVise();
        other.workholding.name = "Another vise";
        Document window = h.doc.snapshot();
        window.useWorkholding(other, importWorkholdingBodies(other, cancel, progress), h.setup);
        h.doc.takeWorkholding(window, h.setup);
        CHECK(h.holds().workholding->templateId == other.workholding.id);
        CHECK_FALSE(h.holds().workholding->softJaws->model);
        CHECK_FALSE(h.holds().workholding->softJaws->cutIn);
    }
    SECTION("the vise's place in the setup that cuts them") {
        for (const Json& fields :
             {Json{{"grip_depth", 9.0}}, Json{{"rotation", 180}}, Json{{"shift", 5.0}}}) {
            CHECK_THROWS_WITH(
                commands::run(h.doc, "setup.workholding",
                              Json{{"setup", made.setup.toString()}, {"fields", fields}}),
                ContainsSubstring("change it there"));
        }
    }
    SECTION("a copy of the setup that cuts them goes with the vise") {
        Uuid copy;
        ::ocam::test::edit(h.doc).modify("copy", [&](Project& p) {
            Setup s = *p.findSetup(made.setup);
            s.id = copy = Uuid::generate();
            s.wcs.origin += Vec3(1, 0, 0);
            p.setups.push_back(s);
        });
        const double z = h.doc.project().findSetup(copy)->wcs.origin.z();
        h.change([](Setup& s) { s.workholding->gripDepth = 8.0; });
        CHECK(h.generate().setup == made.setup);
        CHECK(std::abs(h.doc.project().findSetup(copy)->wcs.origin.z() - z - 2.0) < 1e-6);
    }
}

TEST_CASE("a vise has soft jaws or parallels, not both", "[document][softjaws]") {
    WorkholdingTemplate w = ::ocam::test::softJawVise().workholding;
    CHECK(w.validate().empty());
    CHECK(workholdingFromJson(toJson(w), "vise") == w);
    WorkholdingTemplate one = w;
    one.datums[1] = one.datums[0];
    one.datums[1].name = w.datums[1].name;
    REQUIRE_FALSE(one.validate().empty());
    CHECK_THAT(one.validate().front(), ContainsSubstring("each jaw face picked on that jaw"));
    w.parallels = {3.175, {3.175}, 150.0};
    const auto issues = w.validate();
    CHECK(std::any_of(issues.begin(), issues.end(), [](const std::string& s) {
        return s.find("soft jaws or parallels, not both") != std::string::npos;
    }));
}
