// SPDX-FileCopyrightText: OxCAM contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#include "SoftJawVise.hpp"

#include <ocam/cad/Primitives.hpp>
#include <ocam/cad/SubShape.hpp>
#include <ocam/foundation/Cancel.hpp>
#include <ocam/foundation/Error.hpp>
#include <ocam/foundation/Progress.hpp>
#include <ocam/foundation/Sha256.hpp>

#include <cmath>
#include <utility>
#include <vector>

namespace ocam::test {
namespace {

using namespace document;

/// The datum of the part's flat face that looks along `normal`, `at` along it.
WorkholdingDatum faceDatum(const std::string& name, const WorkholdingPart& part,
                           const cad::Model& model, const Vec3& normal, double at) {
    using T = cad::SubShapeType;
    for (int f = 1; f <= cad::subShapeCount(model, T::Face); ++f) {
        const auto g = cad::subShapeGeometry(model, T::Face, f);
        if (g.kind == cad::SubShapeGeometry::Kind::Plane && g.direction.isApprox(normal, 1e-6) &&
            std::abs(g.point.dot(normal) - at) < 1e-6) {
            return pickedDatum(name, part, model, T::Face, f);
        }
    }
    throw Error(ErrorCode::Internal, "the test vise has no such face");
}

} // namespace

WorkholdingPackage softJawVise(JawsAre jaws, double boltX, double boltZ, double longer,
                               double apart) {
    WorkholdingPackage pkg;
    WorkholdingTemplate& w = pkg.workholding;
    w.name = "Vise with soft jaws";
    w.type = FixtureType::Vise;
    WorkholdingMember moving;
    moving.name = "Moving jaw";
    moving.direction = Vec3(0.5 * longer, apart, 0.0).normalized();
    moving.minTravel = -apart;
    moving.maxTravel = 150.0 - apart;
    w.members.push_back(moving);
    cad::Model fixedJaw = cad::boxSolid({-75, -25, 0}, {150, 25, 45});
    cad::Model movingJaw = cad::boxSolid({-75, apart, 0}, {150 + longer, 25, 45});
    const auto add = [&](const char* name, const cad::Model& model, const std::string& member,
                         std::uint32_t colour) {
        addWorkholdingPart(pkg, name, model);
        w.parts.back().member = member;
        w.parts.back().colour = colour;
        return w.parts.back();
    };
    const cad::Model base = cad::boxSolid({-75, -70, -60}, {150, 300, 60});
    const cad::Model fixedBody = cad::boxSolid({-75, -70, 0}, {150, 45, 42});
    const cad::Model movingBody = cad::boxSolid({-75, apart + 25.0, 0}, {150, 45, 42});
    WorkholdingPart a;
    WorkholdingPart b;
    if (jaws == JawsAre::OwnModels) {
        add("Base", base, "", 0x5A6470);
        add("Fixed body", fixedBody, "", 0x5A6470);
        add("Moving body", movingBody, moving.name, 0x6B7684);
        a = add("Fixed soft jaw", fixedJaw, "", 0xB8C4D0);
        b = add("Moving soft jaw", movingJaw, moving.name, 0xB8C4D0);
    } else if (jaws == JawsAre::OneSolid) {
        // An L: its base runs under the gap.
        const std::vector<Vec3> side{{-75, -70, -60}, {-75, 230, -60}, {-75, 230, 0},
                                     {-75, 0, 0},     {-75, 0, 45},    {-75, -70, 45}};
        fixedJaw = cad::prismSolid(side, {150, 0, 0});
        a = add("Vise body", fixedJaw, "", 0x5A6470);
        b = add("Moving soft jaw", movingJaw, moving.name, 0xB8C4D0);
    } else {
        // The moving jaw's slide runs in the base, on past the middle of the gap.
        std::vector<cad::Model> fixed{
            cad::subtracted(base, cad::boxSolid({-20.5, -41, -12.5}, {41, 281, 20})), fixedBody};
        std::vector<cad::Model> movingOnes{cad::boxSolid({-20, 20, -12}, {40, 110, 12}),
                                           movingBody};
        for (const double x : {-boltX, boltX}) {
            const auto bolt = [&](double face, double into, double play) {
                const cad::Model head = cad::cylinderSolid({x, face, boltZ}, into * Vec3::UnitY(),
                                                           6.5 + play, 9.0 + play);
                return std::pair{head, cad::cylinderSolid({x, face + into * 9.0, boltZ},
                                                          into * Vec3::UnitY(), 4 + play, 16.0)};
            };
            const auto [holeA, shankHoleA] = bolt(0.0, -1.0, 0.5);
            const auto [holeB, shankHoleB] = bolt(apart, 1.0, 0.5);
            fixedJaw = cad::subtracted(cad::subtracted(fixedJaw, holeA), shankHoleA);
            movingJaw = cad::subtracted(cad::subtracted(movingJaw, holeB), shankHoleB);
            fixed.push_back(bolt(0.0, -1.0, 0.0).first);
            fixed.push_back(bolt(0.0, -1.0, 0.0).second);
            movingOnes.push_back(bolt(apart, 1.0, 0.0).first);
            movingOnes.push_back(bolt(apart, 1.0, 0.0).second);
        }
        fixed.insert(fixed.begin() + 2, fixedJaw);
        movingOnes.insert(movingOnes.begin(), movingJaw);
        fixedJaw = cad::compound(fixed);
        movingJaw = cad::compound(movingOnes);
        a = add("Fixed jaw body", fixedJaw, "", 0x5A6470);
        b = add("Moving jaw body", movingJaw, moving.name, 0x6B7684);
    }
    w.datums = {faceDatum("Fixed jaw face", a, fixedJaw, Vec3::UnitY(), 0.0),
                faceDatum("Moving jaw face", b, movingJaw, -Vec3::UnitY(), -apart),
                faceDatum("Jaw tops", a, fixedJaw, Vec3::UnitZ(), 45.0)};
    StockHolding h;
    h.name = "Jaws";
    h.kind = HoldingKind::Jaws;
    h.faceA = "Fixed jaw face";
    h.faceB = "Moving jaw face";
    h.seat = "Jaw tops";
    h.gripDepth = 6.0;
    w.holdings = {h};
    w.softJaws = true;
    return pkg;
}

cad::Model softJawPart() {
    const auto slab = [](double grow, double z0, double z1) {
        // A 40 mm wide plate, its +X end a half circle.
        const cad::Model box =
            cad::boxSolid({-30 - grow, -20 - grow, z0}, {40 + grow, 40 + 2 * grow, z1 - z0});
        const cad::Model nose = cad::cylinderSolid({10, 0, z0}, Vec3::UnitZ(), 20 + grow, z1 - z0);
        return std::pair{box, nose};
    };
    // One solid: a tall blank with everything outside the outline taken off, per level.
    cad::Model part = cad::boxSolid({-34, -24, 0}, {68, 48, 25});
    const auto trim = [&](double grow, double z0, double z1) {
        const auto [box, nose] = slab(grow, z0, z1);
        cad::Model around = cad::boxSolid({-40, -30, z0}, {80, 60, z1 - z0});
        around = cad::subtracted(cad::subtracted(around, box), nose);
        part = cad::subtracted(part, around);
    };
    trim(0, 0, 6);
    trim(4, 6, 25);
    for (const double x : {-18.0, 10.0}) {
        part = cad::subtracted(part, cad::cylinderSolid({x, 0, -1}, Vec3::UnitZ(), 5, 30));
    }
    return part;
}

cad::Model softJawLever() {
    const double r1 = 18.0, r2 = 11.0, x1 = -28.0, x2 = 32.0;
    // The sides touch both bosses.
    const double s = (r1 - r2) / (x2 - x1);
    const double c = std::sqrt(1.0 - s * s);
    const std::vector<Vec3> arm{{x1 + r1 * s, -r1 * c, -1},
                                {x2 + r2 * s, -r2 * c, -1},
                                {x2 + r2 * s, r2 * c, -1},
                                {x1 + r1 * s, r1 * c, -1}};
    const auto boss = [](double x, double r) {
        return cad::cylinderSolid({x, 0, -1}, Vec3::UnitZ(), r, 30);
    };
    const auto without = [&](cad::Model block, bool withArm) {
        if (withArm) {
            block = cad::subtracted(block, cad::prismSolid(arm, {0, 0, 30}));
        }
        return cad::subtracted(cad::subtracted(block, boss(x1, r1)), boss(x2, r2));
    };
    cad::Model lever = cad::boxSolid({-50, -22, 0}, {98, 44, 16});
    lever = cad::subtracted(lever, without(cad::boxSolid({-60, -30, -1}, {120, 60, 13}), true));
    lever = cad::subtracted(lever, without(cad::boxSolid({-60, -30, 12}, {120, 60, 10}), false));
    return cad::subtracted(cad::subtracted(lever, boss(x1, 8)), boss(x2, 4));
}

cad::Model softJawNotchedLever(double side) {
    const Vec3 inside(-28.0 - 4.6, side * 11.6, -1);
    const Vec3 corner(-28.0 - 7.6, side * 16.3, -1); // of the boss
    const Vec3 end(-28.0 - 17.6, side * 3.3, -1);
    const Vec3 up = inside + 4.0 * (corner - inside);
    const Vec3 out = inside + 3.0 * (end - inside);
    std::vector<Vec3> notch{inside, up, up + out - inside, out};
    if (side > 0) {
        std::ranges::reverse(notch);
    }
    return cad::subtracted(softJawLever(), cad::prismSolid(notch, {0, 0, 30}));
}

ImportedModel imported(const std::string& name, const cad::Model& model) {
    ImportedModel m;
    m.name = name;
    m.bytes = model.exportStepData();
    m.sha256 = sha256Hex(m.bytes);
    CancelToken cancel;
    NullProgress progress;
    m.model = cad::Model::importStepData(m.bytes, name, cancel, progress);
    return m;
}

} // namespace ocam::test
