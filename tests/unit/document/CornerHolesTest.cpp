// SPDX-FileCopyrightText: OxCAM contributors
// SPDX-License-Identifier: GPL-3.0-or-later
//
// A pocket's rounded corners are not holes (#406): hole operations, "Select all holes of the
// same size" and model.holes leave them out, and the holes among them are still found.

#include "DocumentProbe.hpp"
#include "FixtureSpecs.hpp"
#include "TestProject.hpp"

#include <ocam/cad/SubShape.hpp>
#include <ocam/document/Commands.hpp>
#include <ocam/document/Generate.hpp>
#include <ocam/document/HoleSelection.hpp>

#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <cmath>
#include <filesystem>

using namespace ocam;
using namespace ocam::document;
namespace cmd = ocam::document::commands;

namespace {

struct Fixture {
    Document doc;
    Uuid modelId;
    Uuid setupId;
    Uuid toolId;
    Uuid presetId;
    CancelToken cancel;
    NullProgress progress;

    explicit Fixture(const char* step) {
        const tooling::Tool tool =
            testing::withPreset(tooling::makeDrill(1, 8.5, degToRad(118.0), 40.0, 90.0));
        modelId = ::ocam::test::edit(doc).importModel(
            std::filesystem::path(OCAM_FIXTURE_DIR) / step, cancel, progress);
        setupId = ::ocam::test::edit(doc).addSetup(modelId);
        toolId = tool.id;
        presetId = tool.presets.front().id;
        ::ocam::test::edit(doc).modify("tool", [&](Project& p) { p.tools.tools.push_back(tool); });
    }

    const Setup& setup() const { return *doc.project().findSetup(setupId); }
    const cad::Model& model() const { return *doc.model(modelId); }

    /// The vertical cylinder face of this radius whose axis is at (x, y) in the model.
    ShapeRef cylinderAt(double x, double y, double radius) const {
        for (int i = 1; i <= cad::subShapeCount(model(), cad::SubShapeType::Face); ++i) {
            const cad::SubShapeGeometry g =
                cad::subShapeGeometry(model(), cad::SubShapeType::Face, i);
            if (g.kind == cad::SubShapeGeometry::Kind::Cylinder &&
                std::abs(g.radius - radius) < 1e-6 &&
                std::hypot(g.point.x() - x, g.point.y() - y) < 1e-6) {
                return {modelId, cad::SubShapeType::Face, i,
                        cad::signatureOf(model(), cad::SubShapeType::Face, i)};
            }
        }
        FAIL("no cylinder at " << x << ", " << y);
        return {};
    }

    toolpath::Toolpath drill(const std::vector<ShapeRef>& geometry) {
        Operation op;
        op.name = "Drill";
        op.type = "drill";
        op.toolId = toolId;
        op.presetId = presetId;
        op.geometry = geometry;
        op.heights = defaultHeights(op);
        ::ocam::test::edit(doc).modify(
            "op", [&](Project& p) { p.findSetup(setupId)->operations.push_back(op); });
        const Setup* owner = nullptr;
        const Operation* added = doc.project().findOperation(op.id, &owner);
        return generateToolpath(doc, *owner, *added, cancel, progress);
    }
};

constexpr const char* kNotAHole = "none of the selected faces belongs to a hole drillable along "
                                  "the tool axis";

bool warns(const toolpath::Toolpath& tp, const char* text) {
    return std::any_of(tp.warnings.begin(), tp.warnings.end(),
                       [&](const std::string& w) { return w.find(text) != std::string::npos; });
}

} // namespace

TEST_CASE("a pocket's rounded corner is not drilled", "[document][generate][holes]") {
    using namespace fixtures::block_pocket;
    Fixture f("block_pocket.step");
    const ShapeRef corner =
        f.cylinderAt(kPocketX + kCornerRadius, kPocketY + kCornerRadius, kCornerRadius);
    // Not a hole: "same size" adds nothing, and a drill on it drills nothing and says so.
    CHECK(sameSizeHoles(f.doc, f.setup(), corner, false, false).empty());
    const toolpath::Toolpath tp = f.drill({corner});
    CHECK(tp.cycles.empty());
    CHECK(warns(tp, kNotAHole));
    CHECK(cmd::query(f.doc, "model.holes", Json{{"setup", f.setup().name}}).at("holes").empty());
}

TEST_CASE("holes of a pocket's corner size: the corners are left out",
          "[document][generate][holes]") {
    using namespace fixtures::corner_holes;
    Fixture f("corner_holes.step");
    // The blind hole is as wide as the pocket's corners: "same size" picks it alone.
    const ShapeRef blind = f.cylinderAt(kBlind[0], kBlind[1], kBlindDiameter / 2);
    const std::vector<ShapeRef> same = sameSizeHoles(f.doc, f.setup(), blind, false, false);
    REQUIRE(same.size() == 1);
    CHECK(same.front().index == blind.index);

    // model.holes: the blind, the half and the split hole; the split one's two faces as one.
    const Json holes =
        cmd::query(f.doc, "model.holes", Json{{"setup", f.setup().name}}).at("holes");
    REQUIRE(holes.size() == 3);
    int twoFaces = 0;
    for (const Json& h : holes) {
        const double d = h.at("diameter").get<double>();
        CHECK((std::abs(d - kBlindDiameter) < 1e-6 || std::abs(d - kHalfDiameter) < 1e-6 ||
               std::abs(d - kSplitDiameter) < 1e-6));
        twoFaces += h.at("faces").size() == 2 ? 1 : 0;
    }
    CHECK(twoFaces == 1);

    // The blind hole drilled to its depth; a corner beside it not at all.
    const toolpath::Toolpath tp = f.drill({blind});
    REQUIRE(tp.cycles.size() == 1);
    CHECK_FALSE(warns(tp, kNotAHole));
    const ShapeRef corner =
        f.cylinderAt(kPocketX + kCornerRadius, kPocketY + kCornerRadius, kCornerRadius);
    const toolpath::Toolpath none = f.drill({corner});
    CHECK(none.cycles.empty());
    CHECK(warns(none, kNotAHole));
}
