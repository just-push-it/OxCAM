// SPDX-FileCopyrightText: OxCAM contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#include "SoftJawVise.hpp"

#include <ocam/cad/Primitives.hpp>
#include <ocam/cad/SubShape.hpp>
#include <ocam/foundation/Cancel.hpp>
#include <ocam/foundation/Error.hpp>
#include <ocam/foundation/Progress.hpp>
#include <ocam/foundation/Sha256.hpp>

#include <utility>
#include <vector>

namespace ocam::test {
namespace {

using namespace document;

/// The datum of the part's flat face that looks along `normal`.
WorkholdingDatum faceDatum(const std::string& name, const WorkholdingPart& part,
                           const cad::Model& model, const Vec3& normal) {
    using T = cad::SubShapeType;
    for (int f = 1; f <= cad::subShapeCount(model, T::Face); ++f) {
        const auto g = cad::subShapeGeometry(model, T::Face, f);
        if (g.kind == cad::SubShapeGeometry::Kind::Plane && g.direction.isApprox(normal, 1e-6)) {
            return pickedDatum(name, part, model, T::Face, f);
        }
    }
    throw Error(ErrorCode::Internal, "the test vise has no such face");
}

} // namespace

WorkholdingPackage softJawVise() {
    WorkholdingPackage pkg;
    WorkholdingTemplate& w = pkg.workholding;
    w.name = "Vise with soft jaws";
    w.type = FixtureType::Vise;
    WorkholdingMember moving;
    moving.name = "Moving jaw";
    moving.direction = Vec3::UnitY();
    moving.minTravel = -60.0;
    moving.maxTravel = 90.0;
    w.members.push_back(moving);
    const cad::Model fixedJaw = cad::boxSolid({-75, -25, 0}, {150, 25, 45});
    const cad::Model movingJaw = cad::boxSolid({-75, 60, 0}, {150, 25, 45});
    const auto add = [&](const char* name, const cad::Model& model, const std::string& member,
                         std::uint32_t colour) {
        addWorkholdingPart(pkg, name, model);
        w.parts.back().member = member;
        w.parts.back().colour = colour;
        return w.parts.back();
    };
    add("Base", cad::boxSolid({-75, -70, -60}, {150, 300, 60}), "", 0x5A6470);
    add("Fixed body", cad::boxSolid({-75, -70, 0}, {150, 45, 42}), "", 0x5A6470);
    add("Moving body", cad::boxSolid({-75, 85, 0}, {150, 45, 42}), moving.name, 0x6B7684);
    const WorkholdingPart a = add("Fixed soft jaw", fixedJaw, "", 0xB8C4D0);
    const WorkholdingPart b = add("Moving soft jaw", movingJaw, moving.name, 0xB8C4D0);
    w.datums = {faceDatum("Fixed jaw face", a, fixedJaw, Vec3::UnitY()),
                faceDatum("Moving jaw face", b, movingJaw, -Vec3::UnitY()),
                faceDatum("Jaw tops", a, fixedJaw, Vec3::UnitZ())};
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
