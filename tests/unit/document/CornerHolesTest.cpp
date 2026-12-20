// SPDX-FileCopyrightText: OxCAM contributors
// SPDX-License-Identifier: GPL-3.0-or-later
//
// A pocket's rounded corners are not holes (#406): "Select all holes of the same size" and
// model.holes leave them out, and the holes among them are still found. A corner picked in a
// hole operation is one, though: a blind hole at its axis whose bottom is the pocket's floor,
// drilled to it as the operation's Depth says (Tip, or Full diameter: the point goes deeper).

#include "DocumentProbe.hpp"
#include "FixtureSpecs.hpp"
#include "TestProject.hpp"

#include <ocam/cad/Features.hpp>
#include <ocam/cad/SubShape.hpp>
#include <ocam/document/Commands.hpp>
#include <ocam/document/Generate.hpp>
#include <ocam/document/HoleSelection.hpp>

#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_floating_point.hpp>

#include <algorithm>
#include <cmath>
#include <filesystem>
#include <string>
#include <utility>
#include <vector>

using namespace ocam;
using namespace ocam::document;
namespace cmd = ocam::document::commands;
using Catch::Matchers::WithinAbs;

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

    /// A tool more in the project, for operations of `type` (tap, bore, ...).
    void addTool(tooling::Tool tool) {
        tool = testing::withPreset(std::move(tool));
        ::ocam::test::edit(doc).modify("tool", [&](Project& p) { p.tools.tools.push_back(tool); });
    }

    toolpath::Toolpath drill(const std::vector<ShapeRef>& geometry,
                             const std::string& type = "drill", std::size_t tool = 0,
                             Json parameters = Json::object()) {
        Operation op;
        op.name = type;
        op.type = type;
        const tooling::Tool& t = doc.project().tools.tools.at(tool);
        op.toolId = t.id;
        op.presetId = t.presets.front().id;
        op.geometry = geometry;
        op.parameters = std::move(parameters);
        op.heights = defaultHeights(op);
        ::ocam::test::edit(doc).modify(
            "op", [&](Project& p) { p.findSetup(setupId)->operations.push_back(op); });
        const Setup* owner = nullptr;
        const Operation* added = doc.project().findOperation(op.id, &owner);
        return generateToolpath(doc, *owner, *added, cancel, progress);
    }
};

// The point of the fixture's Ø8.5 118° drill.
const double kTipLength = 8.5 / 2.0 / std::tan(degToRad(118.0) / 2.0);

constexpr const char* kNotAHole = "none of the selected faces belongs to a hole drillable along "
                                  "the tool axis";

/// Where a toolpath's cycles are, in the model's (x, y).
std::vector<Vec2> cycleAt(const toolpath::Toolpath& tp, const Vec3& origin) {
    std::vector<Vec2> at;
    for (const toolpath::Move& m : tp.moves) {
        if (m.kind == toolpath::MoveKind::Cycle) {
            at.emplace_back(m.end.x() + origin.x(), m.end.y() + origin.y());
        }
    }
    return at;
}

bool warns(const toolpath::Toolpath& tp, const char* text) {
    return std::any_of(tp.warnings.begin(), tp.warnings.end(),
                       [&](const std::string& w) { return w.find(text) != std::string::npos; });
}

} // namespace

TEST_CASE("a picked pocket corner is drilled to the pocket's floor",
          "[document][generate][holes]") {
    using namespace fixtures::block_pocket;
    Fixture f("block_pocket.step");
    const Vec3 origin = f.setup().wcs.origin;
    const Vec2 axis(kPocketX + kCornerRadius, kPocketY + kCornerRadius);
    const ShapeRef corner = f.cylinderAt(axis.x(), axis.y(), kCornerRadius);
    // Not a hole for "same size" or model.holes.
    CHECK(sameSizeHoles(f.doc, f.setup(), corner, false, false).empty());
    CHECK(cmd::query(f.doc, "model.holes", Json{{"setup", f.setup().name}}).at("holes").empty());
    // Picked, it is a blind hole at its axis to the floor, drilled as Depth says: Full diameter
    // (the default) puts the point below the floor by its length, Tip puts it on the floor. No
    // breakthrough: it is not a through hole.
    const double floor = kHeight - kPocketDepth - origin.z();
    for (const auto& [mode, bottom] :
         {std::pair<std::string, double>{"full_diameter", floor - kTipLength},
          std::pair<std::string, double>{"tip", floor}}) {
        INFO(mode);
        const toolpath::Toolpath tp = f.drill({corner}, "drill", 0, Json{{"depth_mode", mode}});
        REQUIRE(tp.cycles.size() == 1);
        CHECK_THAT(tp.cycles[0].topZ, WithinAbs(kHeight - origin.z(), 1e-6));
        CHECK_THAT(tp.cycles[0].bottomZ, WithinAbs(bottom, 1e-6));
        const std::vector<Vec2> at = cycleAt(tp, origin);
        REQUIRE(at.size() == 1);
        CHECK((at[0] - axis).norm() < 1e-6);
        CHECK_FALSE(warns(tp, kNotAHole));
    }
    // The default Depth is Full diameter.
    REQUIRE(f.drill({corner}).cycles.size() == 1);
    CHECK_THAT(f.drill({corner}).cycles[0].bottomZ, WithinAbs(floor - kTipLength, 1e-6));

    SECTION("tapped and bored to the floor: they have no Depth mode, the Bottom height is it") {
        tooling::Tool tap = tooling::makeDefaultTool(tooling::ToolType::Tap, 2, 10.0);
        tap.mill.threadPitch = 1.5;
        f.addTool(tap);
        f.addTool(tooling::makeDefaultTool(tooling::ToolType::Reamer, 3, 10.0));
        for (const auto& [type, tool] : {std::pair<std::string, std::size_t>{"tap", 1},
                                         std::pair<std::string, std::size_t>{"bore", 2}}) {
            const toolpath::Toolpath cut = f.drill({corner}, type, tool);
            INFO(type);
            REQUIRE(cut.cycles.size() == 1);
            CHECK_THAT(cut.cycles[0].bottomZ, WithinAbs(floor, 1e-6));
        }
    }
    SECTION("a face of no cylinder is still not a hole") {
        for (const cad::PlanarFace& p : cad::findPlanarFaces(f.model())) {
            if (std::abs(p.height - (kHeight - kPocketDepth)) < 1e-6 && p.facingUp) {
                const ShapeRef pocketFloor{
                    f.modelId, cad::SubShapeType::Face, p.face,
                    cad::signatureOf(f.model(), cad::SubShapeType::Face, p.face)};
                const toolpath::Toolpath none = f.drill({pocketFloor});
                CHECK(none.cycles.empty());
                CHECK(warns(none, kNotAHole));
            }
        }
    }
    SECTION("an edge whose index is the corner's selects no face") {
        REQUIRE(corner.index <= cad::subShapeCount(f.model(), cad::SubShapeType::Edge));
        const ShapeRef edge{f.modelId, cad::SubShapeType::Edge, corner.index,
                            cad::signatureOf(f.model(), cad::SubShapeType::Edge, corner.index)};
        const toolpath::Toolpath none = f.drill({edge});
        CHECK(none.cycles.empty());
        CHECK(warns(none, kNotAHole));
    }
}

TEST_CASE("a picked notch is drilled only from its open end", "[document][generate][holes]") {
    using namespace fixtures::notch_block;
    Fixture f("notch_block.step");
    const Vec3 origin = f.setup().wcs.origin;
    // Open underneath, closed above: not entered from the top.
    const toolpath::Toolpath none = f.drill({f.cylinderAt(0, 0, kRadius)});
    CHECK(none.cycles.empty());
    CHECK(warns(none, kNotAHole));
    // Open above: drilled from the top to its bottom (Tip: the point on it).
    const toolpath::Toolpath tp =
        f.drill({f.cylinderAt(kSize, kSize, kRadius)}, "drill", 0, Json{{"depth_mode", "tip"}});
    REQUIRE(tp.cycles.size() == 1);
    CHECK_THAT(tp.cycles[0].topZ, WithinAbs(kHeight - origin.z(), 1e-6));
    CHECK_THAT(tp.cycles[0].bottomZ, WithinAbs(kHeight - kNotchDepth - origin.z(), 1e-6));
    CHECK_FALSE(warns(tp, kNotAHole));
}

TEST_CASE("holes of a pocket's corner size: the corners are left out",
          "[document][generate][holes]") {
    using namespace fixtures::corner_holes;
    Fixture f("corner_holes.step");
    const Vec3 origin = f.setup().wcs.origin;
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

    // The blind hole and a corner picked together, at the default Depth (Full diameter): each
    // to its own bottom plus the drill's point, the corner's bottom the pocket's floor.
    const Vec2 axis(kPocketX + kCornerRadius, kPocketY + kCornerRadius);
    const ShapeRef corner = f.cylinderAt(axis.x(), axis.y(), kCornerRadius);
    const toolpath::Toolpath tp = f.drill({blind, corner});
    REQUIRE(tp.cycles.size() == 2);
    CHECK_FALSE(warns(tp, kNotAHole));
    const std::vector<Vec2> at = cycleAt(tp, origin);
    REQUIRE(at.size() == 2);
    for (std::size_t i = 0; i < 2; ++i) {
        const toolpath::DrillCycle& c = tp.cycles[i];
        CHECK_THAT(c.topZ, WithinAbs(kHeight - origin.z(), 1e-6));
        if ((at[i] - axis).norm() < 1e-6) {
            CHECK_THAT(c.bottomZ,
                       WithinAbs(kHeight - kPocketDepth - origin.z() - kTipLength, 1e-6));
        } else {
            CHECK((at[i] - Vec2(kBlind[0], kBlind[1])).norm() < 1e-6);
            CHECK_THAT(c.bottomZ, WithinAbs(kHeight - kBlindDepth - origin.z() - kTipLength, 1e-6));
        }
    }
}
