// SPDX-FileCopyrightText: OxCAM contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#include "DocumentProbe.hpp"
#include "FixtureSpecs.hpp"
#include "HolesThatFit.hpp"
#include "TestProject.hpp"
#include "ToolpathCompare.hpp"

#include <ocam/cad/Features.hpp>
#include <ocam/document/Generate.hpp>
#include <ocam/document/PostSetup.hpp>
#include <ocam/document/ProjectIo.hpp>
#include <ocam/document/Simulate.hpp>
#include <ocam/document/ToolpathCache.hpp>
#include <ocam/foundation/Error.hpp>
#include <ocam/foundation/Json.hpp>
#include <ocam/sim/Dexel.hpp>
#include <ocam/strategies/Common.hpp>
#include <ocam/toolpath/Smoothing.hpp>

#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_floating_point.hpp>
#include <catch2/matchers/catch_matchers_string.hpp>
#include <fmt/format.h>

#include <algorithm>
#include <cmath>
#include <filesystem>
#include <iterator>
#include <limits>
#include <numbers>
#include <regex>
#include <set>
#include <thread>

using namespace ocam;
using namespace ocam::document;
using Catch::Matchers::ContainsSubstring;
using Catch::Matchers::WithinAbs;
using Catch::Matchers::WithinRel;

namespace {

struct Fixture {
    Document doc;
    Uuid modelId;
    Uuid setupId;
    Uuid toolId;
    CancelToken cancel;
    NullProgress progress;

    Uuid presetId;

    Fixture(const char* step, tooling::Tool tool) {
        tool = testing::withPreset(std::move(tool));
        modelId = ::ocam::test::edit(doc).importModel(
            std::filesystem::path(OCAM_FIXTURE_DIR) / step, cancel, progress);
        setupId = ::ocam::test::edit(doc).addSetup(modelId);
        toolId = tool.id;
        presetId = tool.presets.front().id;
        ::ocam::test::edit(doc).modify("tool", [&](Project& p) { p.tools.tools.push_back(tool); });
    }

    const Setup& setup() const { return *doc.project().findSetup(setupId); }

    Uuid addOperation(const std::string& type, std::vector<ShapeRef> geometry = {},
                      Json params = Json::object(), PresetOverrides overrides = {}) {
        Operation op;
        op.name = type;
        op.type = type;
        op.toolId = toolId;
        op.presetId = presetId;
        op.geometry = std::move(geometry);
        op.parameters = std::move(params);
        op.presetOverrides = overrides;
        ::ocam::test::edit(doc).modify(
            "op", [&](Project& p) { p.findSetup(setupId)->operations.push_back(op); });
        return op.id;
    }

    /// A hole operation with the holes that fit its tool selected (a hole operation takes none
    /// by itself, #19).
    Uuid addHoleOperation(const std::string& type, Json params = Json::object()) {
        const Uuid id = addOperation(type, {}, std::move(params));
        const Setup* owner = nullptr;
        const Operation* op = doc.project().findOperation(id, &owner);
        const std::vector<ShapeRef> holes = holesThatFit(doc, *owner, *op);
        REQUIRE_FALSE(holes.empty());
        ::ocam::test::edit(doc).modify("holes",
                                       [&](Project& p) { p.findOperation(id)->geometry = holes; });
        return id;
    }

    toolpath::Toolpath generate(const Uuid& opId) {
        const Setup* owner = nullptr;
        const Operation* op = doc.project().findOperation(opId, &owner);
        return generateToolpath(doc, *owner, *op, cancel, progress);
    }

    ShapeRef faceAtHeight(double height) const {
        const cad::Model& model = *doc.model(modelId);
        ShapeRef ref;
        for (const auto& f : cad::findPlanarFaces(model)) {
            if (std::abs(f.height - height) < 1e-6) {
                ref = {modelId, cad::SubShapeType::Face, f.face,
                       cad::signatureOf(model, cad::SubShapeType::Face, f.face)};
            }
        }
        REQUIRE(ref.index > 0);
        return ref;
    }
};

} // namespace

TEST_CASE("generate facing, pocket and contour on the block fixture", "[document][generate]") {
    using namespace fixtures::block_pocket;
    Fixture f("block_pocket.step", tooling::makeFlatEndMill(1, 6.0, 35.0, 50.0));
    // Default setup: stock 1 mm proud on sides and top; WCS origin at the stock's top corner.
    const Vec3 wcsOrigin = f.setup().wcs.origin;
    CHECK((wcsOrigin - Vec3(-1, -1, kHeight + 1)).norm() < 1e-6);

    SECTION("facing removes the 1 mm on top") {
        const auto tp = f.generate(f.addOperation("facing"));
        const auto stats = toolpath::computeStats(tp);
        CHECK_THAT(stats.bounds.min.z(), WithinAbs(-1.0, 1e-6));
        CHECK(tp.warnings.empty());
        CHECK(tp.operationId != Uuid());
    }
    SECTION("pocket on the selected floor face") {
        const auto tp =
            f.generate(f.addOperation("pocket2d", {f.faceAtHeight(kHeight - kPocketDepth)},
                                      Json{{"stock_to_leave_xy", 0.0}, {"stock_to_leave_z", 0.0}}));
        const auto stats = toolpath::computeStats(tp);
        const double floorZ = (kHeight - kPocketDepth) - (kHeight + 1);
        CHECK_THAT(stats.bounds.min.z(), WithinAbs(floorZ, 1e-6));
        // Tool centre stays one radius inside the pocket walls (pocket at x 30..70 in the model).
        double minX = 1e9, maxX = -1e9;
        for (const auto& run : toolpath::sampleRuns(tp)) {
            for (const Vec3& q : run.points) {
                if (q.z() < -1e-6) {
                    minX = std::min(minX, q.x());
                    maxX = std::max(maxX, q.x());
                }
            }
        }
        CHECK(minX >= kPocketX + 1 + 3 - 1e-3);
        CHECK(maxX <= kPocketX + kPocketLength + 1 - 3 + 1e-3);
    }
    SECTION("flat area finishing cuts the top and the pocket floor") {
        const auto tp = f.generate(f.addOperation("flat3d"));
        CHECK(tp.warnings.empty());
        std::set<double> levels;
        for (const auto& m : tp.moves) {
            if (m.feedClass == toolpath::FeedClass::Cut) {
                levels.insert(std::round(m.end.z() * 1000.0) / 1000.0);
            }
        }
        const double floorZ = (kHeight - kPocketDepth) - (kHeight + 1);
        CHECK(levels == std::set<double>{floorZ, -1.0});
        // On the floor the tool stays inside the pocket.
        for (const auto& run : toolpath::sampleRuns(tp)) {
            for (const Vec3& q : run.points) {
                if (q.z() < floorZ + 1e-6) {
                    CHECK(q.x() >= kPocketX + 1 + 3 - 0.3);
                    CHECK(q.x() <= kPocketX + kPocketLength + 1 - 3 + 0.3);
                }
            }
        }
    }
    SECTION("outside contour around the bottom face") {
        const auto tp = f.generate(f.addOperation("contour2d", {f.faceAtHeight(0.0)},
                                                  Json::object(), testing::stepDown(10.0)));
        const auto stats = toolpath::computeStats(tp);
        CHECK_THAT(stats.bounds.min.z(), WithinAbs(-(kHeight + 1), 1e-6));
        CHECK(stats.bounds.max.x() > kLength + 1 + 3 - 1e-3); // outside the part
    }
    SECTION("errors are reported clearly") {
        CHECK_THROWS_WITH(f.generate(f.addOperation("pocket2d")),
                          ContainsSubstring("select the face"));
        CHECK_THROWS_WITH(f.generate(f.addOperation("pocket2d", {f.faceAtHeight(kHeight)},
                                                    Json{{"stock_to_leave_xy", 500}})),
                          ContainsSubstring("stock_to_leave_xy"));
        const Uuid noTool = f.addOperation("facing");
        ::ocam::test::edit(f.doc).modify(
            "clear tool", [&](Project& p) { p.findOperation(noTool)->toolId.reset(); });
        CHECK_THROWS_WITH(f.generate(noTool), ContainsSubstring("choose a tool"));
        CHECK_THROWS_WITH(f.generate(f.addOperation("laser")),
                          ContainsSubstring("unknown operation type"));
    }
}

TEST_CASE("a face mill with a lead angle is laid out by its theoretical corner",
          "[document][generate]") {
    // DL-0111: the corner where its bottom and its leaning edge meet is at its diameter, so
    // every operation lays it out as a sharp-cornered end mill of that diameter.
    using namespace fixtures::block_pocket;
    tooling::Tool mill = tooling::makeDefaultTool(tooling::ToolType::FaceMill, 1, 20.0);
    REQUIRE(mill.mill.taperAngle > 0.0);
    REQUIRE(mill.validate().empty());
    tooling::Tool flat =
        tooling::makeDefaultTool(tooling::ToolType::FlatEndMill, 1, mill.mill.diameter);
    flat.mill.fluteLength = mill.mill.fluteLength;
    flat.mill.overallLength = mill.mill.overallLength;
    REQUIRE(flat.validate().empty());

    const auto cutPoints = [](const tooling::Tool& tool, const char* type, bool face) {
        Fixture f("block_pocket.step", tool);
        // The pocket enters by a plunge: the strip of tool centres in it has no room for a helix.
        const Json params =
            std::string(type) == "pocket2d" ? Json{{"entry", "plunge"}} : Json::object();
        const Uuid op =
            face ? f.addOperation(type, {f.faceAtHeight(kHeight)}, params) : f.addOperation(type);
        std::vector<Vec3> points;
        for (const auto& m : f.generate(op).moves) {
            if (m.feedClass == toolpath::FeedClass::Cut) {
                points.push_back(m.end);
            }
        }
        return points;
    };
    for (const auto& [type, face] :
         {std::pair{"facing", false}, std::pair{"pocket2d", true}, std::pair{"contour2d", true}}) {
        CAPTURE(type);
        const std::vector<Vec3> a = cutPoints(mill, type, face);
        const std::vector<Vec3> b = cutPoints(flat, type, face);
        REQUIRE_FALSE(a.empty());
        REQUIRE(a.size() == b.size());
        for (std::size_t i = 0; i < a.size(); ++i) {
            CHECK((a[i] - b[i]).norm() < 1e-9);
        }
    }
}

TEST_CASE("generate drilling from recognized holes", "[document][generate]") {
    using namespace fixtures::hole_plate;
    Fixture f("hole_plate.step",
              tooling::makeDrill(1, kThroughDiameter, degToRad(118.0), 40.0, 90.0));
    const auto tp = f.generate(f.addHoleOperation("drill"));
    REQUIRE(tp.cycles.size() == 1);
    // The Ø10 through hole at (20, 20); WCS origin at (-1, -1, 21).
    const auto cycleMove =
        std::find_if(tp.moves.begin(), tp.moves.end(),
                     [](const toolpath::Move& m) { return m.kind == toolpath::MoveKind::Cycle; });
    REQUIRE(cycleMove != tp.moves.end());
    CHECK_THAT(cycleMove->end.x(), WithinAbs(kThroughX + 1, 1e-6));
    CHECK_THAT(cycleMove->end.y(), WithinAbs(kThroughY + 1, 1e-6));
    CHECK_THAT(tp.cycles[0].topZ, WithinAbs(-1.0, 1e-6));
    CHECK_THAT(tp.cycles[0].bottomZ, WithinAbs(-1.0 - kThickness, 1e-6)); // the hole's bottom

    // Selecting the drill-point hole's wall drills that hole instead, whatever its size.
    const cad::Model& model = *f.doc.model(f.modelId);
    for (const auto& hole : cad::findHoles(model)) {
        if (hole.bottom == cad::HoleBottom::Cone) {
            const ShapeRef wall{
                f.modelId, cad::SubShapeType::Face, hole.faces.front(),
                cad::signatureOf(model, cad::SubShapeType::Face, hole.faces.front())};
            const auto picked = f.generate(f.addOperation("drill", {wall}));
            REQUIRE(picked.cycles.size() == 1);
            CHECK_THAT(picked.cycles[0].topZ, WithinAbs(-1.0, 1e-6));
            // By default the R plane is 2 mm above the hole's own top.
            CHECK_THAT(picked.cycles[0].retractZ, WithinAbs(-1.0 + 2.0, 1e-6));
        }
    }

    // A feed height is the cycles' R plane.
    const Uuid withFeed = f.addHoleOperation("drill");
    ::ocam::test::edit(f.doc).modify("feed", [&](Project& p) {
        p.findOperation(withFeed)->heights.feed = {HeightRef::StockTop, 4.0};
    });
    const auto rPlane = f.generate(withFeed);
    REQUIRE(rPlane.cycles.size() == 1);
    CHECK_THAT(rPlane.cycles[0].retractZ, WithinAbs(4.0, 1e-9));

    // The simulation plays the cycles as moves: the drill feeds down to the hole bottom.
    SimulationOptions options;
    options.resolution = 0.5;
    options.compare = false;
    const SetupSimulation sim = simulateSetup(f.doc, f.setupId, options, f.cancel, f.progress);
    REQUIRE_FALSE(sim.operations.empty());
    const auto& moves = sim.operations.front().toolpath.moves;
    CHECK(std::none_of(moves.begin(), moves.end(), [](const toolpath::Move& m) {
        return m.kind == toolpath::MoveKind::Cycle;
    }));
    CHECK(std::any_of(moves.begin(), moves.end(), [&](const toolpath::Move& m) {
        return m.kind == toolpath::MoveKind::Linear &&
               std::abs(m.end.z() + 1.0 + kThickness) < 1e-6;
    }));
}

namespace {

/// The wall face of hole_plate's hole of `diameter` (a counterbore's: its smaller hole).
ShapeRef holeWall(const Fixture& f, double diameter) {
    const cad::Model& model = *f.doc.model(f.modelId);
    for (const auto& hole : cad::findHoles(model)) {
        if (std::abs(hole.diameter - diameter) < 1e-6) {
            return {f.modelId, cad::SubShapeType::Face, hole.faces.front(),
                    cad::signatureOf(model, cad::SubShapeType::Face, hole.faces.front())};
        }
    }
    FAIL("no hole of Ø" << diameter);
    return {};
}

/// The cycle of the hole whose top is at `topZ`.
const toolpath::DrillCycle& cycleAt(const toolpath::Toolpath& tp, double topZ) {
    const auto it = std::find_if(tp.cycles.begin(), tp.cycles.end(),
                                 [&](const auto& c) { return std::abs(c.topZ - topZ) < 1e-6; });
    REQUIRE(it != tp.cycles.end());
    return *it;
}

} // namespace

TEST_CASE("hole operations go down to a Bottom height per hole", "[document][generate][holes]") {
    using namespace fixtures::hole_plate;
    Fixture f("hole_plate.step",
              tooling::makeDrill(1, kCboreHoleDiameter, degToRad(118.0), 40.0, 90.0));
    // Two through holes with their tops at different heights: the Ø10 hole at the plate's top
    // (WCS -1) and the counterbored Ø9 hole at the counterbore's floor, 4 mm lower.
    const double topA = -1.0;
    const double topD = -1.0 - kCboreDepth;
    const Uuid id =
        f.addOperation("drill", {holeWall(f, kThroughDiameter), holeWall(f, kCboreHoleDiameter)},
                       Json{{"depth_mode", "tip"}, {"breakthrough", 1.0}});
    auto withBottom = [&](HeightSetting bottom) {
        ::ocam::test::edit(f.doc).modify(
            "bottom", [&](Project& p) { p.findOperation(id)->heights.bottom = std::move(bottom); });
        return f.generate(id);
    };
    // By default each hole as deep as it goes, through holes past it by the breakthrough.
    const toolpath::Toolpath deep = f.generate(id);
    REQUIRE(deep.cycles.size() == 2);
    CHECK_THAT(cycleAt(deep, topA).bottomZ, WithinAbs(-1.0 - kThickness - 1.0, 1e-6));
    CHECK_THAT(cycleAt(deep, topD).bottomZ, WithinAbs(-1.0 - kThickness - 1.0, 1e-6));

    // From each hole's own top: each its own depth, no breakthrough.
    const toolpath::Toolpath fromTop = withBottom({HeightRef::HoleTop, -6.0, std::nullopt});
    CHECK_THAT(cycleAt(fromTop, topA).bottomZ, WithinAbs(topA - 6.0, 1e-6));
    CHECK_THAT(cycleAt(fromTop, topD).bottomZ, WithinAbs(topD - 6.0, 1e-6));

    // Above each hole's bottom: short of it, so no breakthrough either.
    const toolpath::Toolpath shortOf = withBottom({HeightRef::HoleBottom, 2.0, std::nullopt});
    CHECK_THAT(cycleAt(shortOf, topA).bottomZ, WithinAbs(-1.0 - kThickness + 2.0, 1e-6));
    CHECK_THAT(cycleAt(shortOf, topD).bottomZ, WithinAbs(-1.0 - kThickness + 2.0, 1e-6));

    // One height for all.
    const toolpath::Toolpath level = withBottom({HeightRef::Origin, -12.0, std::nullopt});
    CHECK_THAT(cycleAt(level, topA).bottomZ, WithinAbs(-12.0, 1e-6));
    CHECK_THAT(cycleAt(level, topD).bottomZ, WithinAbs(-12.0, 1e-6));
    const OperationHeightValues hv =
        operationHeights(f.doc, f.setup(), *f.doc.project().findOperation(id));
    CHECK_THAT(*hv.bottom, WithinAbs(-12.0, 1e-9));
    CHECK_FALSE(hv.holeBottomFrom);

    // A Bottom height above a hole's top is refused, naming the hole.
    CHECK_THROWS_WITH(withBottom({HeightRef::HoleTop, 1.0, std::nullopt}),
                      ContainsSubstring("is above the top of the hole"));
    CHECK_THROWS_WITH(
        withBottom({HeightRef::Origin, -3.0, std::nullopt}),
        ContainsSubstring(fmt::format("X{:.3f} Y{:.3f}", kCboreX + 1.0, kCboreY + 1.0)));
    // A Bottom height measured as other operations' (the selected geometry) is not one.
    CHECK_THROWS_WITH(withBottom({HeightRef::Geometry, 0.0, std::nullopt}),
                      ContainsSubstring("cannot be measured from"));
}

TEST_CASE("boring a stepped hole feeds from above its highest step (#473)",
          "[document][generate][holes][bore]") {
    using namespace fixtures::hole_plate;
    Fixture f("hole_plate.step", tooling::makeFlatEndMill(1, 6.0, 30.0, 60.0));
    // The counterbore (top at the plate's top, WCS -1) and the Ø9 hole under it (top 4 lower).
    const double cboreTop = -1.0;
    const double holeTop = cboreTop - kCboreDepth;
    const Uuid id =
        f.addOperation("bore", {holeWall(f, kCboreHoleDiameter), holeWall(f, kCboreDiameter)});
    const auto lowestRapid = [&] {
        const toolpath::Toolpath tp = f.generate(id);
        double lowest = std::numeric_limits<double>::infinity();
        for (const toolpath::Move& m : tp.moves) {
            if (m.kind == toolpath::MoveKind::Rapid) {
                lowest = std::min(lowest, m.end.z());
            }
        }
        return lowest;
    };
    const auto heights = [&] {
        return operationHeights(f.doc, f.setup(), *f.doc.project().findOperation(id));
    };
    const auto set = [&](HeightSetting OperationHeights::*field, HeightSetting value) {
        ::ocam::test::edit(f.doc).modify("height", [&](Project& p) {
            Operation& op = *p.findOperation(id);
            op.heights = effectiveHeights(op);
            op.heights.*field = std::move(value);
        });
    };

    // A new Bore keeps its Feed measured from the Top height; one from a file saved before Bore
    // had a Top height, with no Feed of its own, keeps feeding from above each hole's top.
    ::ocam::test::edit(f.doc).modify("new", [&](Project& p) {
        Operation& op = *p.findOperation(id);
        op.heights = defaultHeights(op); // as a Bore added in the app starts
    });
    CHECK(f.doc.project().findOperation(id)->heights.feed ==
          HeightSetting{HeightRef::TopHeight, 2.0, std::nullopt});
    {
        Json saved = toJson(f.doc.project());
        CHECK(projectFromJson(saved).findOperation(id)->heights.feed.from == HeightRef::TopHeight);
        for (Json& s : saved["setups"]) {
            for (Json& o : s["operations"]) {
                o["heights"].erase("feed");
            }
        }
        CHECK(projectFromJson(saved).findOperation(id)->heights.feed ==
              HeightSetting{HeightRef::HoleTop, 2.0, std::nullopt});
    }

    // By default the Top height is the highest of the selected holes, and the R plane is 2 mm
    // above it: no rapid goes into the counterbore, whichever hole is bored first.
    CHECK_THAT(*heights().top, WithinAbs(cboreTop, 1e-6));
    CHECK_THAT(*heights().feed, WithinAbs(cboreTop + 2.0, 1e-6));
    CHECK_THAT(lowestRapid(), WithinAbs(cboreTop + 2.0, 1e-6));

    // A Top height the user sets is used as set.
    set(&OperationHeights::top, {HeightRef::Origin, holeTop, std::nullopt});
    CHECK_THAT(*heights().top, WithinAbs(holeTop, 1e-6));
    CHECK_THAT(*heights().feed, WithinAbs(holeTop + 2.0, 1e-6));
    CHECK_THAT(lowestRapid(), WithinAbs(holeTop + 2.0, 1e-6));

    // A Feed height measured from each hole's top (as earlier versions saved it) still is, the
    // Top height back at the highest hole.
    set(&OperationHeights::top, {HeightRef::Geometry, 0.0, std::nullopt});
    set(&OperationHeights::feed, {HeightRef::HoleTop, 2.0, std::nullopt});
    CHECK_FALSE(heights().feed);
    CHECK_THAT(lowestRapid(), WithinAbs(holeTop + 2.0, 1e-6));
}

TEST_CASE("peck tapping, where the setup's post takes it", "[document][generate][holes][tap]") {
    using namespace fixtures::hole_plate;
    tooling::Tool tap = tooling::makeDefaultTool(tooling::ToolType::Tap, 1, 10.0);
    tap.mill.threadPitch = 1.5;
    Fixture f("hole_plate.step", tap);
    // The Ø8 blind hole, 6 deep (WCS top -1).
    const Uuid id = f.addOperation("tap", {holeWall(f, kFlatDiameter)},
                                   Json{{"cycle", "peck"}, {"peck_depth", 2.0}});
    // The built-in 3-axis mill's post (Fanuc-style) takes it.
    const toolpath::Toolpath tp = f.generate(id);
    REQUIRE(tp.cycles.size() == 1);
    CHECK(tp.cycles[0].type == toolpath::CycleType::TapPeck);
    CHECK_THAT(tp.cycles[0].peck, WithinAbs(2.0, 1e-12));
    CHECK_THAT(tp.cycles[0].bottomZ, WithinAbs(-1.0 - kFlatDepth, 1e-6));
    const PostOutput out = postSetup(f.doc, f.setupId, machine::genericMill3(),
                                     post::builtinPost("fanuc-generic-mill"), f.cancel, f.progress);
    INFO((out.errors.empty() ? std::string() : out.errors.front()));
    REQUIRE(out.ok());
    CHECK_THAT(out.gcode, ContainsSubstring("G84"));
    CHECK_THAT(out.gcode, ContainsSubstring(" Q2."));

    // A tap stops at a blind hole's bottom, and says so.
    ::ocam::test::edit(f.doc).modify("deeper", [&](Project& p) {
        p.findOperation(id)->heights.bottom = testing::belowHoleTop(10.0);
    });
    const toolpath::Toolpath stopped = f.generate(id);
    CHECK_THAT(stopped.cycles.at(0).bottomZ, WithinAbs(-1.0 - kFlatDepth, 1e-6));
    CHECK(std::any_of(stopped.warnings.begin(), stopped.warnings.end(), [](const auto& w) {
        return w.find("stops at the hole's bottom") != std::string::npos;
    }));

    // The post is left out of the keys (#316), but whether it takes peck tapping is not: its
    // option values keep the key, a post that takes no peck tapping changes it.
    const auto key = [&] {
        const Setup* owner = nullptr;
        const Operation* o = f.doc.project().findOperation(id, &owner);
        return toolpathInputKey(f.doc, *owner, *o);
    };
    const std::string before = key();
    ::ocam::test::edit(f.doc).modify("options", [&](Project& p) {
        p.findSetup(f.setupId)->postOptions = Json{{"program", {{"lineNumbers", true}}}};
    });
    CHECK(key() == before);
    // Another post that takes it, with other cycles in another order: the same key.
    ::ocam::test::edit(f.doc).modify("peck tapping too", [&](Project& p) {
        p.posts.push_back({"peck-too.js", R"js(
import { FanucMill } from "oxcam:fanuc";
export const manifest = { id: "peck-too", name: "Peck tapping too", version: "1", engine: 1,
                          machines: ["mill3"], cycles: ["tap_peck", "drill"] };
export const options = [];
export default class extends FanucMill {}
)js"});
        p.findSetup(f.setupId)->post = PostChoice{"peck-too", true};
    });
    CHECK(key() == before);

    // A post that does not take it: refused when generating, not only when posting.
    ::ocam::test::edit(f.doc).modify("no peck tapping", [&](Project& p) {
        p.posts.push_back({"rigid-only.js", R"js(
import { FanucMill } from "oxcam:fanuc";
export const manifest = { id: "rigid-only", name: "Rigid tapping only", version: "1", engine: 1,
                          machines: ["mill3"], cycles: ["drill", "tap", "tap_left"] };
export const options = [];
export default class extends FanucMill {}
)js"});
        p.findSetup(f.setupId)->post = PostChoice{"rigid-only", true};
    });
    CHECK_THROWS_WITH(f.generate(id), ContainsSubstring("takes no peck tapping"));
    CHECK(key() != before);
    // Rigid tapping it takes.
    ::ocam::test::edit(f.doc).modify(
        "rigid", [&](Project& p) { p.findOperation(id)->parameters["cycle"] = "rigid"; });
    CHECK(f.generate(id).cycles.at(0).type == toolpath::CycleType::Tap);
}

namespace {

/// Material of a ray between z `lo` and `hi`.
double materialIn(const sim::IntervalList& ray, double lo, double hi) {
    double sum = 0.0;
    for (const sim::Interval& in : ray) {
        sum += std::max(0.0, std::min(static_cast<double>(in.hi), hi) -
                                 std::max(static_cast<double>(in.lo), lo));
    }
    return sum;
}

} // namespace

TEST_CASE("thread milling around a boss", "[document][generate][threadmill]") {
    using namespace fixtures::boss_plate;
    tooling::Tool mill = tooling::makeDefaultTool(tooling::ToolType::ThreadMill, 1, 6.0);
    mill.mill.threadPitch = 1.5;
    mill.mill.fluteLength = 20.0;
    Fixture f("boss_plate.step", mill);
    constexpr double kThreadLength = 10.0, kPitch = 1.5;
    const double depth = 0.6134 * kPitch;
    const double radius = kBossDiameter / 2.0 - depth + 3.0;

    // The helix of each: its centre, radius and z range; right hand, climb: clockwise, down.
    struct Helix {
        Vec2 centre = Vec2::Zero();
        double lo = 1e9, hi = -1e9;
        int arcs = 0;
    };
    const auto helixOf = [&](const toolpath::Toolpath& tp) {
        Helix h;
        Vec3 pos = tp.start;
        for (const auto& m : tp.moves) {
            if (m.feedClass == toolpath::FeedClass::Cut) {
                REQUIRE(m.kind == toolpath::MoveKind::ArcCW);
                CHECK_THAT((m.end.head<2>() - m.center.head<2>()).norm(), WithinAbs(radius, 1e-9));
                CHECK(m.end.z() < pos.z());
                h.centre = m.center.head<2>();
                h.lo = std::min({h.lo, pos.z(), m.end.z()});
                h.hi = std::max({h.hi, pos.z(), m.end.z()});
                ++h.arcs;
            }
            pos = m.end;
        }
        return h;
    };

    // The boss of the major diameter, selected; 10 mm of thread below its top.
    const Uuid found = f.addHoleOperation(
        "threadmill", Json{{"side", "external"}, {"major_diameter", kBossDiameter}});
    ::ocam::test::edit(f.doc).modify("length", [&](Project& p) {
        p.findOperation(found)->heights.bottom = testing::belowHoleTop(kThreadLength);
    });
    const toolpath::Toolpath tp = f.generate(found);
    INFO((tp.warnings.empty() ? std::string() : tp.warnings.front()));
    CHECK(tp.warnings.empty());
    const Helix h = helixOf(tp);
    CHECK(h.arcs == 2 * 7); // ceil(10 / 1.5) turns
    CHECK_THAT(h.hi - h.lo, WithinAbs(7 * kPitch, 1e-9));

    // A selected boss face: the major diameter is the boss's own.
    const cad::Model& model = *f.doc.model(f.modelId);
    const auto bosses = cad::findBosses(model);
    REQUIRE(bosses.size() == 1);
    const int face = bosses.front().faces.front();
    const ShapeRef ref{f.modelId, cad::SubShapeType::Face, face,
                       cad::signatureOf(model, cad::SubShapeType::Face, face)};
    const Helix selected =
        helixOf(f.generate(f.addOperation("threadmill", {ref}, Json{{"side", "external"}})));
    CHECK((selected.centre - h.centre).norm() < 1e-9);
    // Its whole length, down to the plate.
    CHECK_THAT(selected.lo, WithinAbs(h.lo - (kBossHeight - kThreadLength), 1e-9));

    // Internal thread milling does not take a boss's face, nor external a hole's.
    const auto internal = f.generate(f.addOperation("threadmill", {ref}));
    CHECK(helixOf(internal).arcs == 0);
    CHECK_THAT(internal.warnings.front(), ContainsSubstring("belongs to a hole"));
    CHECK_THROWS_WITH(f.generate(f.addOperation("threadmill", {}, Json{{"side", "external"}})),
                      ContainsSubstring("pick boss faces"));

    // The simulation shows the cut: the thread's groove between the major and minor diameters,
    // down the thread's length, and nothing inside the minor diameter.
    SimulationOptions options;
    options.resolution = 0.2;
    options.triDexel = false;
    options.compare = false;
    options.lastOperation = found;
    const SetupSimulation sim = simulateSetup(f.doc, f.setupId, options, f.cancel, f.progress);
    REQUIRE(sim.operations.size() == 1);
    CHECK(sim.operations[0].error.empty());
    const sim::DexelGrid& before = sim.stockBefore(0).grid(2);
    const sim::DexelGrid& after = sim.operations[0].stockAfter.grid(2);
    const double top = h.lo + kThreadLength; // the boss's top
    const auto ray = [&](const sim::DexelGrid& g, double r,
                         double& at) -> const sim::IntervalList& {
        const Vec2 p = h.centre + Vec2(r, 0.0);
        const int i = static_cast<int>(std::floor((p.x() - g.u0()) / g.spacing()));
        const int j = static_cast<int>(std::floor((p.y() - g.v0()) / g.spacing()));
        at = (Vec2(g.u0() + (i + 0.5) * g.spacing(), g.v0() + (j + 0.5) * g.spacing()) - h.centre)
                 .norm();
        return g.ray(i, j);
    };
    double at = 0.0;
    const double inThread = kBossDiameter / 2.0 - 0.4;
    const double had = materialIn(ray(before, inThread, at), h.lo + 0.5, top - 0.5);
    CHECK(at > kBossDiameter / 2.0 - depth + 0.1);
    CHECK(at < kBossDiameter / 2.0 - 0.1);
    CHECK_THAT(had, WithinAbs(kThreadLength - 1.0, 0.01));
    CHECK(materialIn(ray(after, inThread, at), h.lo + 0.5, top - 0.5) < 0.8 * had);
    const double core = kBossDiameter / 2.0 - depth - 0.5;
    CHECK_THAT(materialIn(ray(after, core, at), h.lo + 0.5, top - 0.5),
               WithinAbs(materialIn(ray(before, core, at), h.lo + 0.5, top - 0.5), 1e-6));
    CHECK(sim.operations[0].removedVolume > 0.0);
}

TEST_CASE("toolpath input keys track relevant changes only", "[document][generate]") {
    Fixture f("block_pocket.step", tooling::makeFlatEndMill(1, 6.0, 15.0, 50.0));
    const Uuid op = f.addOperation("facing");
    auto key = [&] {
        const Setup* owner = nullptr;
        const Operation* o = f.doc.project().findOperation(op, &owner);
        return toolpathInputKey(f.doc, *owner, *o);
    };
    const std::string k0 = key();
    f.addOperation("drill"); // another operation: no effect
    CHECK(key() == k0);
    ::ocam::test::edit(f.doc).modify(
        "param", [&](Project& p) { p.findOperation(op)->presetOverrides.radialDepth = 2.0; });
    const std::string k1 = key();
    CHECK(k1 != k0);
    ::ocam::test::edit(f.doc).modify("tool",
                                     [&](Project& p) { p.tools.tools[0].mill.diameter = 8.0; });
    CHECK(key() != k1);
}

TEST_CASE("feeds are output exactly as set, zero is refused", "[document][generate][feeds]") {
    using namespace fixtures::block_pocket;
    Fixture f("block_pocket.step", tooling::makeFlatEndMill(1, 10.0, 22.0, 72.0));
    const Uuid op = f.addOperation("plunge_rough", {f.faceAtHeight(kHeight - kPocketDepth)});
    const tooling::Tool& tool = f.doc.project().tools.tools.front();
    const tooling::CuttingPreset& preset = tool.presets.front();
    const double cut = preset.feedRate(tool.mill.diameter, tool.mill.flutes);

    // Every feed move runs at a value the preset shows: the feed rate or the plunge feed.
    const toolpath::Toolpath tp = f.generate(op);
    bool plunged = false;
    for (const auto& m : tp.moves) {
        if (m.kind == toolpath::MoveKind::Rapid) {
            continue;
        }
        if (m.feedClass == toolpath::FeedClass::Plunge) {
            plunged = true;
            CHECK(m.feedRate == preset.plungeFeed);
        } else {
            CHECK(m.feedRate == cut);
        }
    }
    CHECK(plunged);
    CHECK(tp.spindleSpeed == preset.spindleSpeed(tool.mill.diameter));

    // A plunge feed of 0 is not replaced by anything: the toolpath is refused, naming it.
    ::ocam::test::edit(f.doc).modify("no plunge feed", [](Project& p) {
        p.tools.tools.front().presets.front().plungeFeed = 0.0;
    });
    CHECK_THROWS_WITH(f.generate(op), ContainsSubstring("plunge feed"));
    // Set for this operation only, it is used as set.
    ::ocam::test::edit(f.doc).modify(
        "plunge here", [&](Project& p) { p.findOperation(op)->presetOverrides.plungeFeed = 2.5; });
    for (const auto& m : f.generate(op).moves) {
        if (m.feedClass == toolpath::FeedClass::Plunge && m.kind != toolpath::MoveKind::Rapid) {
            CHECK(m.feedRate == 2.5);
        }
    }
}

TEST_CASE("ramps and helixes feed at the ramp feed", "[document][generate][feeds]") {
    using namespace fixtures::block_pocket;
    Fixture f("block_pocket.step", tooling::makeFlatEndMill(1, 6.0, 15.0, 50.0));
    ::ocam::test::edit(f.doc).modify(
        "ramp feed", [](Project& p) { p.tools.tools.front().presets.front().rampFeed = 7.0; });
    // The pocket enters each level by a helix.
    const Uuid op = f.addOperation("pocket2d", {f.faceAtHeight(kHeight - kPocketDepth)});
    bool ramped = false;
    for (const auto& m : f.generate(op).moves) {
        if (m.feedClass == toolpath::FeedClass::Ramp) {
            ramped = true;
            CHECK(m.feedRate == 7.0);
        }
    }
    CHECK(ramped);
    // The operation's own value.
    ::ocam::test::edit(f.doc).modify(
        "own", [&](Project& p) { p.findOperation(op)->presetOverrides.rampFeed = 3.0; });
    for (const auto& m : f.generate(op).moves) {
        if (m.feedClass == toolpath::FeedClass::Ramp) {
            CHECK(m.feedRate == 3.0);
        }
    }
    // Zero is refused, naming the ramp feed.
    ::ocam::test::edit(f.doc).modify("none", [&](Project& p) {
        p.findOperation(op)->presetOverrides.rampFeed.reset();
        p.tools.tools.front().presets.front().rampFeed = 0.0;
    });
    CHECK_THROWS_WITH(f.generate(op), ContainsSubstring("ramp feed"));
}

TEST_CASE("lead moves feed at the lead feed", "[document][generate][feeds]") {
    using namespace fixtures::block_pocket;
    Fixture f("block_pocket.step", tooling::makeFlatEndMill(1, 6.0, 15.0, 50.0));
    ::ocam::test::edit(f.doc).modify(
        "lead feed", [](Project& p) { p.tools.tools.front().presets.front().leadFeed = 6.0; });
    // A contour along the pocket's walls leads on and off them.
    ShapeRef floor = f.faceAtHeight(kHeight - kPocketDepth);
    floor.side = GeometrySide::Inside;
    const Uuid op = f.addOperation("contour2d", {floor});
    const auto leads = [&] {
        std::vector<double> rates;
        for (const auto& m : f.generate(op).moves) {
            if (m.feedClass == toolpath::FeedClass::LeadIn ||
                m.feedClass == toolpath::FeedClass::LeadOut) {
                rates.push_back(m.feedRate);
            }
        }
        return rates;
    };
    const auto preset = leads();
    REQUIRE_FALSE(preset.empty());
    CHECK(std::all_of(preset.begin(), preset.end(), [](double v) { return v == 6.0; }));
    // The operation's own value.
    ::ocam::test::edit(f.doc).modify(
        "own", [&](Project& p) { p.findOperation(op)->presetOverrides.leadFeed = 2.5; });
    const auto own = leads();
    CHECK(std::all_of(own.begin(), own.end(), [](double v) { return v == 2.5; }));
    // Zero is refused, naming the lead feed.
    ::ocam::test::edit(f.doc).modify("none", [&](Project& p) {
        p.findOperation(op)->presetOverrides.leadFeed.reset();
        p.tools.tools.front().presets.front().leadFeed = 0.0;
    });
    CHECK_THROWS_WITH(f.generate(op), ContainsSubstring("lead feed"));
}

TEST_CASE("3D roughing's links at depth feed at the link feed", "[document][generate][feeds]") {
    using namespace fixtures::block_pocket;
    Fixture f("block_pocket.step", tooling::makeFlatEndMill(1, 6.0, 15.0, 50.0));
    ::ocam::test::edit(f.doc).modify(
        "link feed", [](Project& p) { p.tools.tools.front().presets.front().linkFeed = 7.0; });
    const Uuid op =
        f.addOperation("zlevel_rough", {}, Json{{"fine_step_down", 0.0}, {"flat_levels", false}},
                       testing::stepDown(5.0));
    const double cut = [&] {
        const tooling::Tool& t = f.doc.project().tools.tools.front();
        return t.presets.front().feedRate(t.mill.diameter, t.mill.flutes);
    }();
    // The links that cut nothing run at the link feed (#331); a link that cuts keeps the cutting
    // feed, and nothing else changes.
    const auto links = [&] {
        std::vector<double> rates;
        for (const auto& m : f.generate(op).moves) {
            if (m.kind != toolpath::MoveKind::Rapid && m.feedClass == toolpath::FeedClass::Link) {
                rates.push_back(m.feedRate);
            }
        }
        return rates;
    };
    const auto preset = links();
    REQUIRE_FALSE(preset.empty());
    CHECK(std::all_of(preset.begin(), preset.end(),
                      [&](double v) { return v == 7.0 || std::abs(v - cut) < 1e-12; }));
    CHECK(std::any_of(preset.begin(), preset.end(), [](double v) { return v == 7.0; }));
    // The operation's own value.
    ::ocam::test::edit(f.doc).modify(
        "own", [&](Project& p) { p.findOperation(op)->presetOverrides.linkFeed = 2.5; });
    const auto own = links();
    CHECK(std::any_of(own.begin(), own.end(), [](double v) { return v == 2.5; }));
    CHECK(std::none_of(own.begin(), own.end(), [](double v) { return v == 7.0; }));
    // Zero is refused, naming the link feed.
    ::ocam::test::edit(f.doc).modify("none", [&](Project& p) {
        p.findOperation(op)->presetOverrides.linkFeed.reset();
        p.tools.tools.front().presets.front().linkFeed = 0.0;
    });
    CHECK_THROWS_WITH(f.generate(op), ContainsSubstring("link feed"));
}

TEST_CASE("a 0.4.0 project's 3D roughing without a link feed is said at open and refused",
          "[document][generate][feeds][legacy]") {
    // opencam-0.1/sample_project.ocam with a 3D roughing operation, the others disabled, saved by
    // the 0.4.0 CLI (tests/fixtures/opencam-0.4; never regenerate it): its preset has no link
    // feed (#331), so 0.
    const auto file =
        std::filesystem::path(OCAM_SOURCE_DIR) / "tests/fixtures/opencam-0.4/sample_rough.ocam";
    Document doc = Document::open(file);
    // Said at open (#412), naming the operation and the preset, nothing set.
    REQUIRE(doc.openNotes().size() == 1);
    CHECK_THAT(doc.openNotes().front(),
               ContainsSubstring("Operation '3D rough' (setup 'Setup 1')"));
    CHECK_THAT(doc.openNotes().front(), ContainsSubstring("'Default' of T1 is 0"));
    CHECK(doc.project().tools.tools.front().presets.front().linkFeed == 0.0);
    // Generating refuses it, with the message the check after generating gives.
    const Setup* owner = nullptr;
    const Operation* op = nullptr;
    for (const Setup& s : doc.project().setups) {
        for (const Operation& o : s.operations) {
            if (o.type == "zlevel_rough") {
                owner = &s;
                op = &o;
            }
        }
    }
    REQUIRE(op);
    CancelToken cancel;
    NullProgress progress;
    CHECK_THROWS_WITH(generateToolpath(doc, *owner, *op, cancel, progress),
                      "the toolpath links from one cut to the next at depth but the link feed of "
                      "the cutting preset 'Default' of T1 is 0: set it in the preset or in the "
                      "operation's speeds and feeds");
    // Saved again, the file has the link feed (its 0): nothing to say.
    const auto saved = std::filesystem::temp_directory_path() /
                       fmt::format("oxcam-sample-rough-{}.ocam", Uuid::generate().toString());
    doc.save(saved);
    CHECK(Document::open(saved).openNotes().empty());
    std::filesystem::remove(saved);
}

TEST_CASE("an operation's speed or feed of 0 saves, opens again and is refused, naming it",
          "[document][generate][feeds]") {
    // #368: the project file took no 0 for these overrides, so a project with one did not open.
    using namespace fixtures::block_pocket;
    Fixture f("block_pocket.step", tooling::makeFlatEndMill(1, 6.0, 15.0, 50.0));
    ShapeRef wall = f.faceAtHeight(kHeight - kPocketDepth);
    wall.side = GeometrySide::Inside;
    struct Case {
        const char* name;
        std::optional<double> PresetOverrides::*field;
        Uuid op;
    };
    // Each operation uses the value: facing turns the spindle, the plunge roughing plunges, the
    // pocket enters by a helix and the contour leads on and off the walls.
    const Case cases[] = {
        {"cutting speed", &PresetOverrides::surfaceSpeed, f.addOperation("facing")},
        {"plunge feed", &PresetOverrides::plungeFeed,
         f.addOperation("plunge_rough", {f.faceAtHeight(kHeight - kPocketDepth)})},
        {"ramp feed", &PresetOverrides::rampFeed,
         f.addOperation("pocket2d", {f.faceAtHeight(kHeight - kPocketDepth)})},
        {"lead feed", &PresetOverrides::leadFeed, f.addOperation("contour2d", {wall})},
    };
    for (const Case& c : cases) {
        INFO(c.name);
        // It generates with the preset's value.
        CHECK_NOTHROW(f.generate(c.op));
        ::ocam::test::edit(f.doc).modify(
            "zero", [&](Project& p) { p.findOperation(c.op)->presetOverrides.*c.field = 0.0; });
    }
    const auto path = std::filesystem::temp_directory_path() / "oxcam-zero-overrides-test.ocam";
    std::filesystem::remove(path);
    f.doc.save(path);
    const Document reopened = Document::open(path);
    std::filesystem::remove(path);
    for (const Case& c : cases) {
        INFO(c.name);
        const Setup* owner = nullptr;
        const Operation* op = reopened.project().findOperation(c.op, &owner);
        REQUIRE(op);
        CHECK(op->presetOverrides.*c.field == 0.0);
        // The 0 is the operation's own: named as such, not as the preset's, which holds a
        // value (#368).
        CHECK_THROWS_WITH(generateToolpath(reopened, *owner, *op, f.cancel, f.progress),
                          ContainsSubstring(std::string("the operation's own ") + c.name +
                                            " is 0: set it in its speeds and feeds"));
    }
}

TEST_CASE("toolpaths keep clear of the setup's fixtures", "[document][generate][fixtures]") {
    using namespace fixtures;
    Fixture f("block_pocket.step", tooling::makeFlatEndMill(1, 10.0, 22.0, 72.0));
    const Uuid op = f.addOperation("facing");
    const toolpath::Toolpath before = f.generate(op);
    CHECK(before.warnings.empty());

    // A stepped pin (the shaft: Ø30 to 50 mm, then Ø20 to 80) standing through the block.
    const Uuid pin = ::ocam::test::edit(f.doc).addImportedFixture(
        importModelFile(std::filesystem::path(OCAM_FIXTURE_DIR) / "shaft.step", f.cancel,
                        f.progress),
        f.setupId);
    CHECK(f.setup().fixtures == std::vector<Uuid>{pin});
    ::ocam::test::edit(f.doc).modify("place", [&](Project& p) {
        for (auto& m : p.models) {
            if (m.id == pin) {
                m.placement.origin = Vec3(50, 30, 0);
            }
        }
    });
    auto key = [&] {
        const Setup* owner = nullptr;
        const Operation* o = f.doc.project().findOperation(op, &owner);
        return toolpathInputKey(f.doc, *owner, *o);
    };
    const std::string k0 = key();

    const toolpath::Toolpath tp = f.generate(op);
    CHECK(std::none_of(tp.warnings.begin(), tp.warnings.end(), [](const std::string& w) {
        return w.find("trimmed") != std::string::npos; // no warning under Avoid / trim (#176)
    }));
    // WCS: the pin's axis at (51, 31); its wide part ends at z = 50 - 31 = 19, its top at 49.
    const Vec2 axis(51, 31);
    bool cutNearby = false;
    for (const auto& run : toolpath::sampleRuns(tp, 0.01)) {
        for (std::size_t k = 0; k + 1 < run.points.size(); ++k) {
            for (int i = 0; i <= 20; ++i) {
                const Vec3 q = run.points[k] + (run.points[k + 1] - run.points[k]) * (i / 20.0);
                const double d = (q.head<2>() - axis).norm();
                if (d < 14.9) {
                    CHECK(q.z() >= 50.0 - 1e-3);
                } else if (d < 19.9) {
                    CHECK(q.z() >= 20.0 - 1e-3);
                }
                cutNearby = cutNearby || (d < 25.0 && run.feedClass == toolpath::FeedClass::Cut);
            }
        }
    }
    CHECK(cutNearby); // the face around the pin is still cut

    // The clearance and the holder are inputs now.
    ::ocam::test::edit(f.doc).modify(
        "clearance", [&](Project& p) { p.findSetup(f.setupId)->fixtureClearance = 2.0; });
    const std::string k1 = key();
    CHECK(k1 != k0);
    tooling::Holder holder = tooling::makeHolder("chuck", {});
    ::ocam::test::edit(f.doc).modify("holder", [&](Project& p) {
        p.tools.holders.push_back(holder);
        p.tools.tools[0].holderId = holder.id;
    });
    CHECK(key() != k1);

    // Removing the model removes it from the setup.
    ::ocam::test::edit(f.doc).removeModel(pin);
    CHECK(f.setup().fixtures.empty());
    CHECK(f.doc.project().validate().empty());
    CHECK(f.generate(op).warnings.empty());
}

TEST_CASE("the tapping feed the editor shows is the posted F", "[document][generate][holes][tap]") {
    // An M10 x 1.5 tap at 318 rpm: 477 mm/min (#87). The Cutting tab shows
    // strategies::tappingFeed at feedsFor's spindle speed, rounded to whole mm/min as the posts
    // write feeds.
    using namespace fixtures::hole_plate;
    tooling::Tool tap = tooling::makeDefaultTool(tooling::ToolType::Tap, 1, 10.0);
    tap.mill.threadPitch = 1.5;
    Fixture f("hole_plate.step", tap);
    PresetOverrides at318;
    at318.surfaceSpeed = 318.0 / 60.0 * std::numbers::pi * 10.0; // mm/s at the tap's diameter
    const Uuid id = f.addOperation("tap", {holeWall(f, kFlatDiameter)}, Json::object(), at318);

    const Operation& op = *f.doc.project().findOperation(id);
    const tooling::Tool tool = *f.doc.project().tools.findTool(f.toolId);
    const tooling::CuttingPreset effective = op.presetOverrides.appliedTo(tool.presets.front());
    const double spindle = strategies::feedsFor(tool, &effective).spindle;
    const double shown = strategies::tappingFeed(tool, spindle);
    CHECK_THAT(spindle * 60.0, WithinAbs(318.0, 1e-9));
    CHECK_THAT(shown * 60.0, WithinAbs(477.0, 1e-9));

    const toolpath::Toolpath tp = f.generate(id);
    REQUIRE(tp.cycles.size() == 1);
    CHECK(tp.cycles[0].feedRate == shown); // the same function, the same number
    for (const char* postId : {"fanuc-generic-mill", "haas-classic-mill"}) {
        INFO(postId);
        const PostOutput out = postSetup(f.doc, f.setupId, machine::genericMill3(),
                                         post::builtinPost(postId), f.cancel, f.progress);
        INFO((out.errors.empty() ? std::string() : out.errors.front()));
        REQUIRE(out.ok());
        const std::string block = fmt::format(" F{:.0f}.", shown * 60.0);
        const std::size_t g84 = out.gcode.find("G84");
        REQUIRE(g84 != std::string::npos);
        const std::string line = out.gcode.substr(g84, out.gcode.find('\n', g84) - g84);
        INFO(line);
        CHECK_THAT(line, ContainsSubstring(block));
    }

    // Without a pitch there is no feed: nothing stands in for it, and generating refuses.
    tooling::Tool noPitch = tool;
    noPitch.mill.threadPitch = 0.0;
    CHECK(strategies::tappingFeed(noPitch, spindle) == 0.0);
    CHECK(strategies::tappingFeed(tool, 0.0) == 0.0);
}

TEST_CASE("generate tapping, thread milling, boring and chamfers", "[document][generate]") {
    using namespace fixtures::hole_plate;
    SECTION("tapping the tap drill holes") {
        tooling::Tool tap = tooling::makeDefaultTool(tooling::ToolType::Tap, 1, 10.0);
        tap.mill.threadPitch = 1.5;
        Fixture f("hole_plate.step", tap);
        const auto tp = f.generate(f.addHoleOperation("tap"));
        REQUIRE_FALSE(tp.cycles.empty());
        for (const auto& c : tp.cycles) {
            CHECK(c.type == toolpath::CycleType::Tap);
        }
    }
    SECTION("thread milling with a major diameter") {
        tooling::Tool mill = tooling::makeDefaultTool(tooling::ToolType::ThreadMill, 1, 6.0);
        mill.mill.threadPitch = 1.5;
        Fixture f("hole_plate.step", mill);
        CHECK_THROWS_WITH(f.generate(f.addOperation("threadmill")),
                          ContainsSubstring("pick hole faces")); // needs a selection
        const auto tp =
            f.generate(f.addHoleOperation("threadmill", Json{{"major_diameter", 10.0}}));
        CHECK(std::any_of(tp.moves.begin(), tp.moves.end(), [](const auto& m) {
            return m.kind == toolpath::MoveKind::ArcCCW && m.feedClass == toolpath::FeedClass::Cut;
        }));
    }
    SECTION("helical boring of holes larger than the tool") {
        Fixture f("hole_plate.step", tooling::makeFlatEndMill(1, 6.0, 25.0, 60.0));
        const auto tp = f.generate(f.addHoleOperation("bore"));
        CHECK(std::count_if(tp.moves.begin(), tp.moves.end(),
                            [](const auto& m) { return m.isArc(); }) > 10);
    }
    SECTION("chamfer around the top face") {
        Fixture f("hole_plate.step", tooling::makeChamferMill(1, 10.0, 0.0, degToRad(90.0), 50.0));
        const auto tp = f.generate(
            f.addOperation("chamfer2d", {f.faceAtHeight(kThickness)}, Json{{"width", 0.5}}));
        CHECK(tp.strategy == "chamfer2d");
        const auto stats = toolpath::computeStats(tp);
        // Top face at WCS -1; tip 0.5 below the 0.5 mm chamfer.
        CHECK_THAT(stats.bounds.min.z(), WithinAbs(-2.0, 1e-6));
    }
    SECTION("chamfer selected edges, each height at its own") {
        Fixture f("hole_plate.step", tooling::makeChamferMill(1, 10.0, 0.0, degToRad(90.0), 50.0));
        const cad::Model& model = *f.doc.model(f.modelId);
        std::vector<ShapeRef> holeTop;
        std::vector<ShapeRef> outerEdges; // around the top and the bottom of the plate
        for (int i = 1; i <= cad::subShapeCount(model, cad::SubShapeType::Edge); ++i) {
            const auto sig = cad::signatureOf(model, cad::SubShapeType::Edge, i);
            const ShapeRef ref{f.modelId, cad::SubShapeType::Edge, i, sig};
            const bool horizontal = std::abs(sig.direction.z()) < 1e-9;
            if (std::abs(sig.centroid.z() - kThickness) < 1e-6 &&
                (sig.centroid.head<2>() - Vec2(kThroughX, kThroughY)).norm() <
                    0.5 * kThroughDiameter + 1e-6) {
                holeTop.push_back(ref);
            } else if (horizontal && std::abs(sig.measure - kSize) < 1e-6 &&
                       (std::abs(sig.centroid.z()) < 1e-6 ||
                        std::abs(sig.centroid.z() - kThickness) < 1e-6)) {
                outerEdges.push_back(ref);
            }
        }
        REQUIRE_FALSE(holeTop.empty());
        REQUIRE(outerEdges.size() == 8);
        const auto cutLevels = [](const toolpath::Toolpath& tp) {
            std::vector<double> z; // in cutting order
            for (const auto& m : tp.moves) {
                const double h = std::round(m.end.z() * 1000.0) / 1000.0;
                if (m.feedClass == toolpath::FeedClass::Cut && (z.empty() || z.back() != h)) {
                    z.push_back(h);
                }
            }
            return z;
        };
        // The through hole's top edge: the side it opens to is the hole, so the tool stays
        // within it, its tip 0.5 below the 0.5 mm chamfer at the top (WCS -1).
        const auto hole = f.generate(f.addOperation("chamfer2d", holeTop, Json{{"width", 0.5}}));
        CHECK(cutLevels(hole) == std::vector<double>{-2.0});
        for (const auto& m : hole.moves) {
            if (m.feedClass == toolpath::FeedClass::Cut) {
                // WCS origin at the stock corner, 1 mm outside the plate.
                const Vec2 centre(kThroughX + 1.0, kThroughY + 1.0);
                CHECK((m.end.head<2>() - centre).norm() < 0.5 * kThroughDiameter);
            }
        }
        // The plate's top and bottom outlines, from outside: the top first, then the bottom
        // (WCS -21), both in one toolpath. (Its shank would rub the plate's side at the bottom,
        // as its cone would cut it: a check of the heights only, with Shank / neck off.)
        const auto outer = f.generate(
            f.addOperation("chamfer2d", outerEdges, Json{{"width", 0.5}, {"check_shank", false}}));
        CHECK(cutLevels(outer) == std::vector<double>{-2.0, -22.0});

        // Each outline on its own side: the hole's edge inside, the plate's top outside, at
        // the same height in one operation (automatic for the hole, set for the top).
        std::vector<ShapeRef> mixed = holeTop;
        for (const ShapeRef& r : outerEdges) {
            if (std::abs(r.signature.centroid.z() - kThickness) < 1e-6) {
                mixed.push_back(r);
                mixed.back().side = GeometrySide::Outside;
            }
        }
        const auto both = f.generate(f.addOperation("chamfer2d", mixed, Json{{"width", 0.5}}));
        CHECK(cutLevels(both).front() == -2.0);
        bool inHole = false;
        bool outsidePlate = false;
        const Vec2 centre(kThroughX + 1.0, kThroughY + 1.0);
        for (const auto& m : both.moves) {
            if (m.feedClass == toolpath::FeedClass::Cut) {
                inHole |= (m.end.head<2>() - centre).norm() < 0.5 * kThroughDiameter;
                outsidePlate |= m.end.x() > kSize + 1.0 || m.end.x() < 1.0;
            }
        }
        CHECK(inHole);
        CHECK(outsidePlate);
    }
}

TEST_CASE("parallel finishing does not go down vertical walls (#542)",
          "[document][generate][3d][parallel]") {
    // A block with a pocket, its walls vertical and its foot sharp: the ball rolls over the edges,
    // 1.5 mm down, and cuts the floor 10 mm down, nothing between.
    Fixture f("block_pocket.step", tooling::makeBallEndMill(1, 3.0, 30.0, 60.0));
    for (const bool shank : {true, false}) {
        INFO("Shank / neck " << shank);
        const auto tp = f.generate(f.addOperation(
            "parallel3d", {}, Json{{"scallop_height", 0.05}, {"check_shank", shank}}));
        bool floor = false;
        double overEdge = 0.0;
        for (const auto& run : toolpath::sampleRuns(tp, 0.001)) {
            if (run.feedClass == toolpath::FeedClass::Cut) {
                for (const Vec3& q : run.points) {
                    if (q.z() < -10.98) {
                        floor = true;
                        CHECK(q.z() > -11.01);
                    } else {
                        overEdge = std::min(overEdge, q.z());
                    }
                }
            }
        }
        CHECK(floor);
        CHECK(overEdge < -2.4);
        CHECK(overEdge > -1.0 - 1.5 - 0.02); // the block's top is 1 mm under the stock's
    }
}

TEST_CASE("a project from before parallel finishing stopped at walls says so once (#542)",
          "[document][io][legacy][parallel]") {
    // Saved by main as version 4 (tests/fixtures/project-v4; never regenerate it): "Finish" and
    // "Fine finish" with ball end mills, "Engrave" with a chamfer mill, which cuts as it did, and
    // "Steep" (steep and shallow).
    const auto file =
        std::filesystem::path(OCAM_SOURCE_DIR) / "tests/fixtures/project-v4/parallel.ocam";
    const Document doc = Document::open(file);
    REQUIRE(doc.openNotes().size() == 1);
    CHECK(doc.openNotes().front() == doc.parallelNote());
    CHECK_THAT(doc.parallelNote(), Catch::Matchers::EndsWith(": Finish, Fine finish"));
    // Saved again, it is a file of this version: nothing to say.
    const auto saved = std::filesystem::temp_directory_path() /
                       fmt::format("oxcam-parallel-{}.ocam", Uuid::generate().toString());
    Document(doc).save(saved);
    const Document again = Document::open(saved);
    CHECK(again.openNotes().empty());
    CHECK(again.parallelNote().empty());
    std::filesystem::remove(saved);

    // An operation without a name is listed by its type.
    ArchiveContents archive = readArchive(readFileBytes(file), "parallel.ocam");
    Json json = Json::parse(archive.projectJson);
    for (Json& op : json.at("setups").at(0).at("operations")) {
        if (op.at("type") == "parallel3d") {
            op.erase("name");
        }
    }
    archive.projectJson = json.dump();
    writeFileAtomic(saved, writeArchive(archive));
    CHECK_THAT(Document::open(saved).parallelNote(),
               Catch::Matchers::EndsWith("regenerate them: 3D parallel, 3D parallel"));
    std::filesystem::remove(saved);
}

TEST_CASE("3D operations on the dome fixture", "[document][generate][3d]") {
    using namespace fixtures::dome;
    Fixture f("dome.step", tooling::makeBallEndMill(1, 6.0, 30.0, 60.0));
    // WCS at the stock top (1 mm above the dome's top).
    SECTION("parallel finishing follows the dome") {
        const auto tp =
            f.generate(f.addOperation("parallel3d", {}, Json{{"scallop_height", 0.05}}));
        CHECK(tp.warnings.empty());
        // Along the moves (with smoothing an arc in the line's vertical plane goes over the top
        // between its ends).
        double top = -1e9;
        for (const auto& run : toolpath::sampleRuns(tp, 0.001)) {
            if (run.feedClass == toolpath::FeedClass::Cut) {
                for (const Vec3& q : run.points) {
                    top = std::max(top, q.z());
                }
            }
        }
        CHECK_THAT(top, WithinAbs(-1.0, 0.02)); // the dome top, 1 mm under the stock top
    }
    SECTION("waterline and roughing generate") {
        const auto wl =
            f.generate(f.addOperation("waterline3d", {}, Json::object(), testing::stepDown(2.0)));
        CHECK(wl.warnings.empty());
        CHECK(wl.moves.size() > 50);
        // No fine levels, as on the dome fixtures: slow on the dome; a strategies test covers
        // them.
        const auto rough = f.generate(f.addOperation(
            "zlevel_rough", {}, Json{{"fine_step_down", 0.0}}, testing::stepDown(4.0)));
        CHECK(rough.moves.size() > 50);
    }
}

TEST_CASE("pencil finishing in the filleted pocket's corners", "[document][generate][3d]") {
    using namespace fixtures::fillet_pocket;
    const double r = 2.0;
    Fixture f("fillet_pocket.step", tooling::makeBallEndMill(1, 2.0 * r, 20.0, 60.0));
    // Default setup: WCS origin at the stock's top corner, 1 mm proud of the part.
    const Vec3 origin = f.setup().wcs.origin;
    // After a 10 mm ball: one pass all round the pocket, touching the floor fillet halfway.
    const auto tp = f.generate(f.addOperation("pencil3d", {}, Json{{"reference_diameter", 10.0}}));
    CHECK(tp.warnings.empty());
    const double off = (kFloorRadius - r) / std::sqrt(2.0);
    std::size_t plunges = 0, checked = 0;
    for (const auto& m : tp.moves) {
        plunges += m.feedClass == toolpath::FeedClass::Plunge ? 1 : 0;
    }
    for (const auto& run : toolpath::sampleRuns(tp, 0.001)) {
        if (run.feedClass != toolpath::FeedClass::Cut) {
            continue;
        }
        for (const Vec3& q : run.points) {
            const Vec3 at = q + origin; // model coordinates
            // The straight part of the left wall's fillet.
            if (at.x() > kPocketX + 5.0 || at.y() < kPocketY + kCornerRadius ||
                at.y() > kPocketY + kPocketWidth - kCornerRadius) {
                continue;
            }
            CHECK_THAT(at.x(), WithinAbs(kPocketX + kFloorRadius - off, 0.03));
            CHECK_THAT(at.z() + r, WithinAbs(kFloorZ + kFloorRadius - off, 0.03));
            ++checked;
        }
    }
    CHECK(checked >= 2);
    CHECK(plunges == 1); // one closed loop
}

TEST_CASE("steep and shallow finishing on the dome", "[document][generate][3d]") {
    using namespace fixtures::dome;
    Fixture f("dome.step", tooling::makeBallEndMill(1, 6.0, 30.0, 60.0));
    const auto tp = f.generate(f.addOperation(
        "steep_shallow3d", {},
        Json{{"threshold_angle", 40.0}, {"steep_scallop", 0.05}, {"shallow_scallop", 0.05}}));
    CHECK(tp.warnings.empty());
    std::size_t level = 0, sloped = 0;
    double top = -1e9;
    for (const auto& run : toolpath::sampleRuns(tp, 0.001)) {
        if (run.feedClass != toolpath::FeedClass::Cut || run.points.size() < 3) {
            continue;
        }
        double lo = 1e9, hi = -1e9;
        for (const Vec3& q : run.points) {
            lo = std::min(lo, q.z());
            hi = std::max(hi, q.z());
        }
        top = std::max(top, hi);
        (hi - lo < 1e-6 ? level : sloped)++;
    }
    CHECK(level > 5);                       // constant-Z passes on the steep sides
    CHECK(sloped > 5);                      // parallel passes over the top and the plate
    CHECK_THAT(top, WithinAbs(-1.0, 0.02)); // the dome top, 1 mm under the stock top
    // Without the preset's ap a step down for the steep areas is missing: refused, not guessed.
    CHECK_THROWS(
        f.generate(f.addOperation("steep_shallow3d", {}, Json{{"shallow_scallop", 0.05}}, [] {
            PresetOverrides o;
            o.axialDepth = 0.0;
            return o;
        }())));
}

TEST_CASE("3+2 setup posts with table indexing", "[document][generate][index]") {
    using namespace fixtures::block_pocket;
    Fixture f("block_pocket.step", tooling::makeFlatEndMill(1, 6.0, 15.0, 50.0));
    // Second setup on the front face (-Y) of the block, on the 5-axis trunnion machine.
    const Uuid front = ::ocam::test::edit(f.doc).addSetup(f.modelId);
    ::ocam::test::edit(f.doc).modify("front setup", [&](Project& p) {
        Setup* s = p.findSetup(front);
        s->machine = "generic-5axis-trunnion-ac";
        s->workOffset = 2;
        s->originFrom.reset(); // the origin as set
        s->wcs.origin = Vec3(-1, -1, 0);
        s->wcs.zAxis = -Vec3::UnitY();
        s->wcs.xAxis = Vec3::UnitX();
        s->stock = p.findSetup(f.setupId)->stock;
        Operation op;
        op.name = "front face";
        op.type = "facing";
        op.toolId = f.toolId;
        op.presetId = f.presetId;
        s->operations.push_back(op);
    });
    CancelToken cancel;
    NullProgress progress;
    const Setup& setup = *f.doc.project().findSetup(front);
    const auto out = postSetup(f.doc, front, machineFor(f.doc.project(), setup),
                               post::builtinPost("fanuc-generic-mill"), cancel, progress);
    INFO((out.errors.empty() ? std::string() : out.errors.front()));
    REQUIRE(out.ok());
    CHECK_THAT(out.gcode, ContainsSubstring("G55"));
    // WCS Z = -Y: the table tilts A by -90 degrees (the smallest tilt, then the smallest C).
    CHECK_THAT(out.gcode, ContainsSubstring("A-90. C0."));
    const auto plotted = post::backplot(out.gcode, out.backplot.value());
    CHECK(post::compareBackplot(out.toolpaths, plotted.path, 2e-3).value_or("") == "");
}

TEST_CASE("operation heights and per-operation cutting values", "[document][generate]") {
    using namespace fixtures::block_pocket;
    Fixture f("block_pocket.step", tooling::makeFlatEndMill(1, 6.0, 15.0, 50.0));
    // WCS Z0 is the stock top, 1 mm above the part top.
    const double floorZ = (kHeight - kPocketDepth) - (kHeight + 1);
    const Uuid id = f.addOperation("pocket2d", {f.faceAtHeight(kHeight - kPocketDepth)},
                                   Json{{"stock_to_leave_z", 0.0}});
    auto change = [&](const std::function<void(Operation&)>& edit) {
        ::ocam::test::edit(f.doc).modify("edit", [&](Project& p) { edit(*p.findOperation(id)); });
    };
    auto op = [&]() -> const Operation& {
        return *f.doc.project().findOperation(id);
    };

    SECTION("defaults: 0.2\" above the stock, feed from the retract height") {
        // A Default setting (files of earlier versions) is the type's default.
        CHECK(op().heights.isDefault());
        CHECK(effectiveHeights(op()) == defaultHeights(op()));
        const OperationHeightValues hv = operationHeights(f.doc, f.setup(), op());
        CHECK_THAT(hv.retract, WithinAbs(0.0 + kDefaultHeightAllowance, 1e-9)); // stock top
        CHECK_THAT(hv.clearance, WithinAbs(2.0 * kDefaultHeightAllowance, 1e-9));
        CHECK_THAT(*hv.feed, WithinAbs(hv.retract, 1e-9));
        CHECK_THAT(*hv.top, WithinAbs(0.0, 1e-9));       // roughing: the stock top
        CHECK_THAT(*hv.bottom, WithinAbs(floorZ, 1e-6)); // the selected floor
        CHECK(hv.warnings.empty());

        // Finishing starts at the part top; facing stops there; holes feed above each hole.
        Operation other;
        other.type = "contour2d";
        CHECK(defaultHeights(other).top.from == HeightRef::PartTop);
        CHECK(defaultHeights(other).bottom.from == HeightRef::Geometry);
        other.type = "waterline3d";
        CHECK(defaultHeights(other).bottom.from == HeightRef::PartBottom);
        other.type = "facing";
        CHECK(defaultHeights(other).top.from == HeightRef::StockTop);
        CHECK(defaultHeights(other).bottom.from == HeightRef::PartTop);
        other.type = "drill";
        CHECK(defaultHeights(other).feed == HeightSetting{HeightRef::TopHeight, 2.0, std::nullopt});
        CHECK(defaultHeights(other).top == HeightSetting{HeightRef::HoleTop, 0.0, std::nullopt});
        // Each hole as deep as it goes.
        for (const char* type : {"drill", "tap", "bore", "threadmill"}) {
            other.type = type;
            CHECK(defaultHeights(other).bottom ==
                  HeightSetting{HeightRef::HoleBottom, 0.0, std::nullopt});
        }
        other.type = "drill";
        other.parameters = Json{{"retract_clearance", 3.0}}; // earlier versions' R plane
        CHECK(defaultHeights(other).feed == HeightSetting{HeightRef::TopHeight, 3.0, std::nullopt});
    }

    SECTION("the feed height applies where the tool comes down into the top") {
        const auto tp = f.generate(id);
        Vec3 at = tp.start;
        int entries = 0;
        for (const toolpath::Move& m : tp.moves) {
            if (m.kind == toolpath::MoveKind::Linear &&
                m.feedClass == toolpath::FeedClass::Plunge &&
                std::abs(at.z() - kDefaultHeightAllowance) < 1e-6 &&
                (m.end.head<2>() - at.head<2>()).norm() < 1e-9) {
                ++entries;
                CHECK(m.end.z() >= -1e-6); // into the top level only, not the lower ones
            }
            at = m.end;
        }
        CHECK(entries >= 1);
    }

    SECTION("clearance and retract cannot be measured from each other") {
        change([](Operation& o) {
            o.heights.clearance = {HeightRef::Retract, 5.0};
            o.heights.retract = {HeightRef::Clearance, -2.0};
        });
        CHECK_THROWS_AS(operationHeights(f.doc, f.setup(), op()), Error);
    }

    SECTION("references and offsets") {
        change([](Operation& o) {
            o.heights.clearance = {HeightRef::StockTop, 20.0};
            o.heights.retract = {HeightRef::PartTop, 3.0};
            o.heights.top = {HeightRef::PartTop, 0.0};
            o.heights.bottom = {HeightRef::Geometry, 1.0}; // leave 1 mm on the floor
            o.heights.feed = {HeightRef::TopHeight, 0.5};
        });
        const OperationHeightValues hv = operationHeights(f.doc, f.setup(), op());
        CHECK_THAT(hv.clearance, WithinAbs(20.0, 1e-9));
        CHECK_THAT(hv.retract, WithinAbs(-1.0 + 3.0, 1e-9));
        CHECK_THAT(*hv.top, WithinAbs(-1.0, 1e-9));
        CHECK_THAT(*hv.bottom, WithinAbs(floorZ + 1.0, 1e-6));
        CHECK_THAT(*hv.feed, WithinAbs(-0.5, 1e-9));
        CHECK(hv.warnings.empty());

        const auto tp = f.generate(id);
        const auto stats = toolpath::computeStats(tp);
        CHECK_THAT(stats.bounds.min.z(), WithinAbs(floorZ + 1.0, 1e-6));
        CHECK_THAT(stats.bounds.max.z(), WithinAbs(20.0, 1e-6)); // up to the clearance
    }

    SECTION("unsafe heights are raised with a warning; unusable references fail") {
        change([](Operation& o) { o.heights.retract = {HeightRef::Origin, -5.0}; });
        const OperationHeightValues hv = operationHeights(f.doc, f.setup(), op());
        CHECK(hv.retract > 0.0);
        REQUIRE_FALSE(hv.warnings.empty());
        CHECK_FALSE(f.generate(id).warnings.empty());
        change([](Operation& o) {
            o.heights = {};
            o.heights.bottom = {HeightRef::Geometry, 0.0};
            o.geometry.clear();
        });
        CHECK_THROWS_AS(operationHeights(f.doc, f.setup(), op()), Error);
    }

    SECTION("a height from a picked face") {
        change([&](Operation& o) {
            o.heights.bottom = {HeightRef::Picked, 0.5, f.faceAtHeight(kHeight - kPocketDepth)};
        });
        const OperationHeightValues hv = operationHeights(f.doc, f.setup(), op());
        CHECK_THAT(*hv.bottom, WithinAbs(floorZ + 0.5, 1e-6));
        change([](Operation& o) { o.heights.bottom.shape.reset(); });
        CHECK_THROWS_AS(operationHeights(f.doc, f.setup(), op()), Error);
    }

    SECTION("the entry clearance: where the entry starts above the top, at most the retract "
            "height (#263)") {
        // The highest point a ramp or helix starts from.
        const auto highestRamp = [](const toolpath::Toolpath& tp) {
            double z = -std::numeric_limits<double>::infinity();
            Vec3 at = tp.start;
            for (const toolpath::Move& m : tp.moves) {
                if (m.feedClass == toolpath::FeedClass::Ramp) {
                    z = std::max(z, at.z());
                }
                at = m.end;
            }
            return z;
        };
        const auto ofClearance = [&](double clearance) {
            change([&](Operation& o) {
                o.parameters[std::string(strategies::kEntryClearanceKey)] = clearance;
            });
            return f.generate(id);
        };
        // Not set: the parameter's default, the 1 mm entries always started at.
        CHECK_THAT(highestRamp(f.generate(id)), WithinAbs(1.0, 1e-9));
        // The top is the stock's, at 0; the feed height is the retract height, above.
        for (const double clearance : {3.0, 0.0}) {
            const auto tp = ofClearance(clearance);
            CAPTURE(clearance, tp.warnings);
            CHECK(tp.warnings.empty());
            CHECK_THAT(highestRamp(tp), WithinAbs(clearance, 1e-9));
        }
        // Above the feed height, it starts at the clearance (fed from the feed height).
        change([](Operation& o) { o.heights.feed = {HeightRef::TopHeight, 0.5}; });
        CHECK_THAT(highestRamp(ofClearance(3.0)), WithinAbs(3.0, 1e-9));
        // Above the retract height: lowered to it, with a warning.
        const auto high = ofClearance(10.0);
        CHECK_THAT(highestRamp(high), WithinAbs(kDefaultHeightAllowance, 1e-9));
        CHECK(std::any_of(high.warnings.begin(), high.warnings.end(), [](const std::string& w) {
            return w.starts_with("entry gap ") &&
                   w.find(" is above the retract height; lowered to ") != std::string::npos;
        }));
    }

    SECTION("the toolpath key follows the display unit once the entry gap is set (#263)") {
        // A lowered entry gap's warning gives lengths in the display unit; the default is never
        // lowered, so an operation that does not set it keeps its key. A 2D pocket's warnings name
        // its floor's height (DL-0132), so its key always follows.
        const auto keyIn = [&](LengthUnit unit) {
            ::ocam::test::edit(f.doc).modify("unit", [&](Project& p) { p.displayUnit = unit; });
            return toolpathInputKey(f.doc, f.setup(), op());
        };
        CHECK(keyIn(LengthUnit::Millimeter) != keyIn(LengthUnit::Inch));
        change([](Operation& o) { o.type = "plunge_rough"; });
        CHECK(keyIn(LengthUnit::Millimeter) == keyIn(LengthUnit::Inch));
        change(
            [](Operation& o) { o.parameters[std::string(strategies::kEntryClearanceKey)] = 10.0; });
        CHECK(keyIn(LengthUnit::Millimeter) != keyIn(LengthUnit::Inch));
    }

    SECTION("plunge roughing the pocket") {
        const Uuid plunge =
            f.addOperation("plunge_rough", {f.faceAtHeight(kHeight - kPocketDepth)});
        const auto tp = f.generate(plunge);
        CHECK(tp.warnings.empty());
        const auto stats = toolpath::computeStats(tp);
        CHECK_THAT(stats.bounds.min.z(), WithinAbs(floorZ, 1e-6));
        CHECK(std::count_if(tp.moves.begin(), tp.moves.end(), [](const toolpath::Move& m) {
                  return m.feedClass == toolpath::FeedClass::Plunge;
              }) > 5);
    }

    SECTION("a customized feed per tooth changes the feed, not the tool's preset") {
        double cutBefore = 0.0;
        for (const auto& m : f.generate(id).moves) {
            if (m.feedClass == toolpath::FeedClass::Cut) {
                cutBefore = m.feedRate;
            }
        }
        const double fz = f.doc.project().tools.findTool(f.toolId)->presets.front().feedPerTooth;
        change([fz](Operation& o) { o.presetOverrides.feedPerTooth = 2.0 * fz; });
        double cutAfter = 0.0;
        for (const auto& m : f.generate(id).moves) {
            if (m.feedClass == toolpath::FeedClass::Cut) {
                cutAfter = m.feedRate;
            }
        }
        CHECK_THAT(cutAfter, WithinAbs(2.0 * cutBefore, 1e-6 * cutBefore));
        CHECK(f.doc.project().tools.findTool(f.toolId)->presets.front().feedPerTooth == fz);
    }
}

TEST_CASE("contour outlines each on their own side", "[document][generate]") {
    using namespace fixtures::block_pocket;
    Fixture f("block_pocket.step", tooling::makeFlatEndMill(1, 6.0, 35.0, 50.0));
    const cad::Model& model = *f.doc.model(f.modelId);
    // The block's bottom outline (the operation's side: outside) and the pocket's rim (inside).
    std::vector<ShapeRef> geometry;
    for (int i = 1; i <= cad::subShapeCount(model, cad::SubShapeType::Edge); ++i) {
        const auto sig = cad::signatureOf(model, cad::SubShapeType::Edge, i);
        ShapeRef ref{f.modelId, cad::SubShapeType::Edge, i, sig};
        const Vec3& c = sig.centroid;
        const bool horizontal = std::abs(sig.direction.z()) < 1e-9;
        if (std::abs(c.z()) < 1e-6 && horizontal && sig.measure > kWidth - 1e-6) {
            geometry.push_back(ref);
        } else if (std::abs(c.z() - kHeight) < 1e-6 && c.x() > kPocketX - 1e-6 &&
                   c.x() < kPocketX + kPocketLength + 1e-6 && c.y() > kPocketY - 1e-6 &&
                   c.y() < kPocketY + kPocketWidth + 1e-6) {
            ref.side = GeometrySide::Inside;
            geometry.push_back(ref);
        }
    }
    REQUIRE(geometry.size() > 4);
    const auto tp =
        f.generate(f.addOperation("contour2d", geometry, Json::object(), testing::stepDown(40.0)));
    // WCS origin 1 mm outside the block's corner.
    bool inPocket = false;
    bool outsideBlock = false;
    for (const auto& m : tp.moves) {
        if (m.feedClass != toolpath::FeedClass::Cut) {
            continue;
        }
        const Vec2 p = m.end.head<2>() - Vec2(1.0, 1.0);
        inPocket |= p.x() > kPocketX && p.x() < kPocketX + kPocketLength && p.y() > kPocketY &&
                    p.y() < kPocketY + kPocketWidth;
        outsideBlock |= p.x() > kLength || p.x() < 0.0 || p.y() > kWidth || p.y() < 0.0;
    }
    CHECK(inPocket);
    CHECK(outsideBlock);
}

TEST_CASE("a contour of outlines at two heights warns once of its leads (DL-0142)",
          "[document][generate]") {
    using namespace fixtures::block_pocket;
    Fixture f("block_pocket.step", tooling::makeFlatEndMill(1, 6.0, 35.0, 50.0));
    // Inside the pocket's outline and inside the block's, both cut at the block's bottom, where the
    // part is solid: only a lead in the pocket's own floor may have room (DL-0151, DL-0153).
    const cad::Model& model = *f.doc.model(f.modelId);
    std::vector<ShapeRef> geometry{f.faceAtHeight(kHeight - kPocketDepth)};
    for (int i = 1; i <= cad::subShapeCount(model, cad::SubShapeType::Edge); ++i) {
        const auto sig = cad::signatureOf(model, cad::SubShapeType::Edge, i);
        if (std::abs(sig.centroid.z()) < 1e-6 && std::abs(sig.direction.z()) < 1e-9 &&
            sig.measure > kWidth - 1e-6) {
            ShapeRef ref{f.modelId, cad::SubShapeType::Edge, i, sig};
            ref.side = GeometrySide::Inside;
            geometry.push_back(ref);
        }
    }
    REQUIRE(geometry.size() == 5);
    const auto warnings = [&](double radius) {
        const Uuid id = f.addOperation(
            "contour2d", geometry,
            Json{{"lead_radius", radius}, {"vertical_lead_in", 0.0}, {"vertical_lead_out", 0.0}},
            testing::stepDown(40.0));
        ::ocam::test::edit(f.doc).modify("bottom", [&](Project& p) {
            p.findOperation(id)->heights.bottom = {HeightRef::PartBottom};
        });
        return f.generate(id).warnings;
    };
    for (const double radius : {3.0, 60.0}) {
        // Each outline warns for itself: a text both have is said once.
        const std::vector<std::string> said = warnings(radius);
        CHECK(std::count(said.begin(), said.end(),
                         "lead-in/out removed where it would gouge the part") == 1);
        CHECK(std::set<std::string>(said.begin(), said.end()).size() == said.size());
    }
}

TEST_CASE("outlines open to the side away from the part", "[document][generate]") {
    using namespace fixtures::block_pocket;
    Fixture f("block_pocket.step", tooling::makeFlatEndMill(1, 6.0, 15.0, 50.0));
    const cad::Model& model = *f.doc.model(f.modelId);
    const auto edgeAt = [&](const auto& test) {
        for (int i = 1; i <= cad::subShapeCount(model, cad::SubShapeType::Edge); ++i) {
            const auto sig = cad::signatureOf(model, cad::SubShapeType::Edge, i);
            if (std::abs(sig.direction.z()) < 1e-9 && test(sig.centroid)) {
                return ShapeRef{f.modelId, cad::SubShapeType::Edge, i, sig};
            }
        }
        FAIL("no such edge");
        return ShapeRef{};
    };
    const auto side = [&](const ShapeRef& r) {
        return automaticSide(f.doc, f.setup(), r);
    };
    // The block's top and bottom outlines: outside; the pocket's rim: inside.
    const ShapeRef topOuter = edgeAt(
        [&](const Vec3& c) { return std::abs(c.z() - kHeight) < 1e-6 && std::abs(c.y()) < 1e-6; });
    const ShapeRef bottomOuter =
        edgeAt([&](const Vec3& c) { return std::abs(c.z()) < 1e-6 && std::abs(c.y()) < 1e-6; });
    const ShapeRef rim = edgeAt([&](const Vec3& c) {
        return std::abs(c.z() - kHeight) < 1e-6 && std::abs(c.y() - kPocketY) < 1e-6;
    });
    CHECK(side(topOuter) == GeometrySide::Outside);
    CHECK(side(bottomOuter) == GeometrySide::Outside);
    CHECK(side(rim) == GeometrySide::Inside);
    // Faces: the top face opens outward, the pocket's floor inward (its walls rise around it).
    CHECK(side(f.faceAtHeight(kHeight)) == GeometrySide::Outside);
    CHECK(side(f.faceAtHeight(kHeight - kPocketDepth)) == GeometrySide::Inside);
}

TEST_CASE("contour from edge loops and simulating up to an operation", "[document][generate]") {
    using namespace fixtures::block_pocket;
    Fixture f("block_pocket.step", tooling::makeFlatEndMill(1, 6.0, 35.0, 50.0));
    const cad::Model& model = *f.doc.model(f.modelId);
    // The four edges around the bottom of the block.
    std::vector<ShapeRef> bottomEdges;
    for (int i = 1; i <= cad::subShapeCount(model, cad::SubShapeType::Edge); ++i) {
        const auto sig = cad::signatureOf(model, cad::SubShapeType::Edge, i);
        if (std::abs(sig.centroid.z()) < 1e-6 && std::abs(sig.direction.z()) < 1e-9 &&
            sig.measure > kWidth - 1e-6) {
            bottomEdges.push_back({f.modelId, cad::SubShapeType::Edge, i, sig});
        }
    }
    REQUIRE(bottomEdges.size() == 4);
    const Uuid contour =
        f.addOperation("contour2d", bottomEdges, Json::object(), testing::stepDown(10.0));
    const auto tp = f.generate(contour);
    const auto stats = toolpath::computeStats(tp);
    CHECK_THAT(stats.bounds.min.z(), WithinAbs(-(kHeight + 1), 1e-6));
    CHECK(stats.bounds.max.x() > kLength + 1 + 3 - 1e-3); // outside the part

    // One edge of the outline finds the whole outline on the face across the tool axis.
    std::vector<int> loop = cad::edgeLoopOf(model, bottomEdges.front().index, Vec3::UnitZ());
    std::sort(loop.begin(), loop.end());
    std::vector<int> expected;
    for (const auto& e : bottomEdges) {
        expected.push_back(e.index);
    }
    std::sort(expected.begin(), expected.end());
    CHECK(loop == expected);

    // A start point at the block's corner vertex: the contour goes in next to that corner.
    int corner = 0;
    for (int i = 1; i <= cad::subShapeCount(model, cad::SubShapeType::Vertex); ++i) {
        if (cad::signatureOf(model, cad::SubShapeType::Vertex, i).centroid.norm() < 1e-9) {
            corner = i;
        }
    }
    REQUIRE(corner > 0);
    ::ocam::test::edit(f.doc).modify("start", [&](Project& p) {
        p.findOperation(contour)->startPoint =
            ShapeRef{f.modelId, cad::SubShapeType::Vertex, corner,
                     cad::signatureOf(model, cad::SubShapeType::Vertex, corner)};
    });
    const auto started = f.generate(contour);
    // The lead-in's last move (after its vertical arc, DL-0094) ends where the loop starts.
    const auto cut = std::find_if(started.moves.begin(), started.moves.end(), [](const auto& m) {
        return m.feedClass == toolpath::FeedClass::Cut;
    });
    REQUIRE(cut != started.moves.end());
    REQUIRE(cut != started.moves.begin());
    const auto leadIn = std::prev(cut);
    REQUIRE(leadIn->feedClass == toolpath::FeedClass::LeadIn);
    // The corner is at WCS (1, 1): the lead-in ends on the offset loop within a few mm of it.
    CHECK((leadIn->end.head<2>() - Vec2(1.0, 1.0)).norm() < 3.0 + 3.0 + 1e-3);

    // Edges that do not close a loop are refused.
    const Uuid open = f.addOperation(
        "contour2d", std::vector<ShapeRef>(bottomEdges.begin(), bottomEdges.begin() + 3));
    CHECK_THROWS_WITH(f.generate(open), ContainsSubstring("closed loops"));

    // A preview simulation stops after the chosen operation.
    const Uuid facing = f.addOperation("facing");
    SimulationOptions options;
    options.resolution = 1.0;
    options.compare = false;
    options.lastOperation = contour;
    const SetupSimulation upTo = simulateSetup(f.doc, f.setupId, options, f.cancel, f.progress);
    REQUIRE(upTo.operations.size() == 1);
    CHECK(upTo.operations.front().operationId == contour);
    SimulationOptions all = options;
    all.lastOperation.reset();
    CHECK(simulationInputKey(f.doc, f.setup(), options) !=
          simulationInputKey(f.doc, f.setup(), all));
    (void)facing;
}

TEST_CASE("a 2D contour on picked walls follows their foot (#478)", "[document][generate]") {
    using namespace fixtures::block_pocket;
    Fixture f("block_pocket.step", tooling::makeFlatEndMill(1, 6.0, 35.0, 50.0));
    const cad::Model& model = *f.doc.model(f.modelId);
    const auto ref = [&](cad::SubShapeType type, int i) {
        return ShapeRef{f.modelId, type, i, cad::signatureOf(model, type, i)};
    };
    // The edges round a floor and the walls standing on them.
    const auto footAndWalls = [&](const ShapeRef& floor) {
        std::pair<std::vector<ShapeRef>, std::vector<ShapeRef>> out;
        std::vector<int> walls;
        const std::vector<std::vector<int>> loops = cad::faceEdgeLoops(model, floor.index);
        for (const int e : loops.front()) {
            out.first.push_back(ref(cad::SubShapeType::Edge, e));
            for (const int face : cad::facesAround(model, cad::SubShapeType::Edge, e)) {
                if (cad::isWallFace(model, face, Vec3::UnitZ()) &&
                    std::find(walls.begin(), walls.end(), face) == walls.end()) {
                    walls.push_back(face);
                }
            }
        }
        for (const int face : walls) {
            out.second.push_back(ref(cad::SubShapeType::Face, face));
        }
        return out;
    };
    const auto sameMoves = [](const toolpath::Toolpath& a, const toolpath::Toolpath& b) {
        REQUIRE(a.moves.size() == b.moves.size());
        for (std::size_t k = 0; k < a.moves.size(); ++k) {
            INFO("move " << k << " " << a.moves[k].end.transpose() << " / "
                         << b.moves[k].end.transpose());
            CHECK(a.moves[k].feedClass == b.moves[k].feedClass);
            CHECK((a.moves[k].end - b.moves[k].end).norm() < 1e-9);
        }
    };
    // The pocket: its 4 walls and 4 corner fillets, from inside; the block's 4 sides from outside.
    const auto [pocketFoot, pocketWalls] = footAndWalls(f.faceAtHeight(kHeight - kPocketDepth));
    ShapeRef bottom;
    for (int i = 1; i <= cad::subShapeCount(model, cad::SubShapeType::Face); ++i) {
        const auto sig = cad::signatureOf(model, cad::SubShapeType::Face, i);
        if (std::abs(sig.centroid.z()) < 1e-6 &&
            std::abs(std::abs(sig.direction.z()) - 1.0) < 1e-9) {
            bottom = ref(cad::SubShapeType::Face, i);
        }
    }
    REQUIRE(bottom.index > 0);
    const auto [blockFoot, blockWalls] = footAndWalls(bottom);
    REQUIRE(pocketWalls.size() == 8);
    REQUIRE(blockWalls.size() == 4);
    for (const auto& [foot, walls] :
         {std::pair{pocketFoot, pocketWalls}, {blockFoot, blockWalls}}) {
        const auto byEdges =
            f.generate(f.addOperation("contour2d", foot, Json::object(), testing::stepDown(10.0)));
        const auto byWalls =
            f.generate(f.addOperation("contour2d", walls, Json::object(), testing::stepDown(10.0)));
        REQUIRE_FALSE(byEdges.moves.empty());
        sameMoves(byWalls, byEdges);
    }
    // One wall alone: the open run along its foot, as its one bottom edge gives.
    std::vector<ShapeRef> oneEdge{blockFoot.front()};
    oneEdge.front().contour = 1;
    ShapeRef side;
    for (const int face : cad::facesAround(model, cad::SubShapeType::Edge, oneEdge.front().index)) {
        if (cad::isWallFace(model, face, Vec3::UnitZ())) {
            side = ref(cad::SubShapeType::Face, face);
        }
    }
    REQUIRE(side.index > 0);
    sameMoves(f.generate(f.addOperation("contour2d", {side})),
              f.generate(f.addOperation("contour2d", oneEdge)));
    // Two walls that do not meet: two open contours, which each say they take no tabs. The user is
    // told once (#483), generated, from the cache and as the operation's own toolpath.
    const Uuid two =
        f.addOperation("contour2d", {blockWalls[0], blockWalls[2]}, Json{{"tabs", true}});
    const auto tabWarnings = [](const toolpath::Toolpath& tp) {
        return std::count_if(tp.warnings.begin(), tp.warnings.end(), [](const std::string& w) {
            return w.find("holding tabs are for closed outlines") != std::string::npos;
        });
    };
    const Operation& twoOp = *f.doc.project().findOperation(two);
    CHECK(tabWarnings(*cachedToolpath(f.doc, f.setup(), twoOp, f.cancel, f.progress)) == 1);
    CHECK(tabWarnings(*cachedToolpath(f.doc, f.setup(), twoOp, f.cancel, f.progress)) == 1);
    CHECK(tabWarnings(f.generate(two)) == 1);
}

TEST_CASE("a 2D contour refuses a face neither flat nor a wall, saying what to pick (#478)",
          "[document][generate]") {
    using namespace fixtures::fillet_pocket;
    Fixture f("fillet_pocket.step", tooling::makeFlatEndMill(1, 6.0, 35.0, 50.0));
    const cad::Model& model = *f.doc.model(f.modelId);
    ShapeRef fillet;
    for (int i = 1; i <= cad::subShapeCount(model, cad::SubShapeType::Face); ++i) {
        if (!cad::isWallFace(model, i, Vec3::UnitZ()) &&
            !cad::isFloorFace(model, i, Vec3::UnitZ())) {
            fillet = {f.modelId, cad::SubShapeType::Face, i,
                      cad::signatureOf(model, cad::SubShapeType::Face, i)};
        }
    }
    REQUIRE(fillet.index > 0);
    CHECK_THROWS_WITH(f.generate(f.addOperation("contour2d", {fillet})),
                      ContainsSubstring("pick the floor, the walls, or the edges along the foot"));
}

TEST_CASE("smoothing is applied to every operation that has it", "[document][generate]") {
    const auto arcs = [](const toolpath::Toolpath& tp) {
        return std::count_if(tp.moves.begin(), tp.moves.end(),
                             [](const toolpath::Move& m) { return m.isArc(); });
    };
    SECTION("a pocket's own arcs become lines when it is off") {
        Fixture f("block_pocket.step", tooling::makeFlatEndMill(1, 6.0, 15.0, 50.0));
        const ShapeRef floor = f.faceAtHeight(20.0);
        const auto on = f.generate(f.addOperation("pocket2d", {floor}));
        const auto off =
            f.generate(f.addOperation("pocket2d", {floor}, Json{{"smoothing", false}}));
        CHECK(arcs(on) > 0);
        CHECK(arcs(off) == 0);
        CHECK(off.moves.size() > on.moves.size());
    }
    SECTION("3D passes become arcs in their vertical planes when it is on") {
        Fixture f("dome.step", tooling::makeBallEndMill(1, 6.0, 30.0, 60.0));
        const auto on = f.generate(f.addOperation("parallel3d", {}, Json{{"scallop_height", 0.1}}));
        const auto off = f.generate(
            f.addOperation("parallel3d", {}, Json{{"scallop_height", 0.1}, {"smoothing", false}}));
        CHECK(std::any_of(on.moves.begin(), on.moves.end(), [](const toolpath::Move& m) {
            return m.isArc() && m.plane != toolpath::ArcPlane::XY;
        }));
        CHECK(arcs(off) == 0);
    }
}

TEST_CASE("flat area finishing on selected faces", "[document][generate][flat]") {
    // WCS at the stock top, 1 mm above the block: its top at -1, the pocket floor at -11.
    Fixture f("block_pocket.step", tooling::makeFlatEndMill(1, 6.0, 15.0, 50.0));
    const auto levels = [](const toolpath::Toolpath& tp) {
        std::set<double> z;
        for (const auto& m : tp.moves) {
            if (m.feedClass == toolpath::FeedClass::Cut) {
                z.insert(std::round(m.end.z() * 1000.0) / 1000.0);
            }
        }
        return z;
    };
    CHECK(levels(f.generate(f.addOperation("flat3d"))) == std::set<double>{-11.0, -1.0});
    CHECK(levels(f.generate(
              f.addOperation("flat3d", {f.faceAtHeight(20.0)}, Json{{"boundary", "faces"}}))) ==
          std::set<double>{-11.0});
}

TEST_CASE("older files' 3D finishing keeps its selected faces as the boundary",
          "[document][generate][boundary][io]") {
    // Before #141 3D finishing's boundary defaulted to the selected faces, and files kept only
    // values set: an operation of such a file with faces and no boundary loads with the faces as
    // its boundary, and cuts as it did.
    Fixture f("block_pocket.step", tooling::makeFlatEndMill(1, 6.0, 15.0, 50.0));
    const ShapeRef floor = f.faceAtHeight(20.0);
    const Uuid faces = f.addOperation("flat3d", {floor}, Json{{"boundary", "faces"}});
    const Uuid none = f.addOperation("flat3d", {floor});
    const Uuid everywhere = f.addOperation("flat3d");
    const toolpath::Toolpath onFaces = f.generate(faces);
    const toolpath::Toolpath unbounded = f.generate(none);
    CHECK(toolpath::computeStats(unbounded).cutLength >
          1.5 * toolpath::computeStats(onFaces).cutLength); // the top too

    // Written now, the boundary is there even while unset (none).
    Json doc = toJson(f.doc.project());
    Json& ops = doc.at("setups").at(0).at("operations");
    REQUIRE(ops.size() == 3);
    CHECK(ops.at(0).at("parameters").at("boundary") == "faces");
    CHECK(ops.at(1).at("parameters").at("boundary") == "none");
    CHECK(ops.at(2).at("parameters").at("boundary") == "none");
    {
        const Project back = projectFromJson(doc);
        CHECK(back == f.doc.project()); // none as written is unset again
    }

    // An older file: no boundary in any of them.
    for (Json& op : ops) {
        op.at("parameters").erase("boundary");
    }
    const Project older = projectFromJson(doc);
    const auto& read = older.setups.front().operations;
    CHECK(read.at(0).parameters.at("boundary") == "faces");
    CHECK(read.at(1).parameters.at("boundary") == "faces"); // it relied on the old default
    // Without faces the old default meant everywhere, as none does: left unset.
    CHECK_FALSE(read.at(2).parameters.contains("boundary"));
    for (const Operation& op : read) {
        CAPTURE(op.name);
        const toolpath::Toolpath expected = op.geometry.empty() ? f.generate(everywhere) : onFaces;
        const toolpath::Toolpath tp = generateToolpath(f.doc, f.setup(), op, f.cancel, f.progress);
        REQUIRE(tp.moves.size() == expected.moves.size());
        for (std::size_t k = 0; k < tp.moves.size(); ++k) {
            CHECK(tp.moves[k].end == expected.moves[k].end);
        }
    }
}

TEST_CASE("3D operations keep to their machining boundary", "[document][generate][boundary]") {
    using namespace fixtures::block_pocket;
    const double r = 3.0;
    Fixture f("block_pocket.step", tooling::makeFlatEndMill(1, 2.0 * r, 15.0, 50.0));
    const Vec3 origin = f.setup().wcs.origin; // model = WCS + origin
    const double stockTop = f.setup().wcs.origin.z();
    // Every point of the toolpath under the stock's top, in model coordinates.
    const auto below = [&](const toolpath::Toolpath& tp) {
        std::vector<Vec3> out;
        for (const auto& run : toolpath::sampleRuns(tp, 0.001)) {
            for (const Vec3& q : run.points) {
                const Vec3 at = q + origin;
                if (at.z() < stockTop - 1e-6) {
                    out.push_back(at);
                }
            }
        }
        return out;
    };
    const auto rough = [&](Json boundary) {
        Json params{{"fine_step_down", 0.0}, {"flat_levels", false}};
        params.update(boundary);
        return f.generate(f.addOperation("zlevel_rough", {}, params, testing::stepDown(12.0)));
    };
    SECTION("roughing inside the part's box, shrunk, the tool inside it") {
        // The box 20 mm in from each side: x 20..80, y 20..40; the tool's centre stays r
        // further in.
        const auto tp = rough(
            Json{{"boundary", "box"}, {"boundary_tool", "inside"}, {"boundary_offset", -20.0}});
        const auto points = below(tp);
        REQUIRE(points.size() > 100);
        double lowest = 1e9;
        for (const Vec3& q : points) {
            INFO("at " << q.x() << ", " << q.y() << ", " << q.z());
            CHECK(q.x() >= 20.0 + r - 1e-3);
            CHECK(q.x() <= 80.0 - r + 1e-3);
            CHECK(q.y() >= 20.0 + r - 1e-3);
            CHECK(q.y() <= 40.0 - r + 1e-3);
            lowest = std::min(lowest, q.z());
        }
        CHECK(lowest < kHeight - kPocketDepth + 1.0); // it roughed the pocket
    }
    SECTION("the silhouette of a block is its outline") {
        // Centred on the boundary: the tool's centre never leaves the part's outline.
        const auto tp = rough(Json{{"boundary", "silhouette"}, {"boundary_tool", "center"}});
        const auto points = below(tp);
        REQUIRE(points.size() > 100);
        for (const Vec3& q : points) {
            INFO("at " << q.x() << ", " << q.y() << ", " << q.z());
            CHECK(q.x() >= -1e-3);
            CHECK(q.x() <= kLength + 1e-3);
            CHECK(q.y() >= -1e-3);
            CHECK(q.y() <= kWidth + 1e-3);
        }
    }
    SECTION("finishing inside a boundary that leaves nothing warns") {
        const auto tp = f.generate(f.addOperation(
            "waterline3d", {},
            Json{{"boundary", "box"}, {"boundary_tool", "inside"}, {"boundary_offset", -40.0}}));
        REQUIRE(tp.warnings.size() == 1);
        CHECK(tp.warnings.front() == "the machining boundary leaves nothing to machine");
    }
    SECTION("flat area finishing within a boundary finishes the flats it reaches") {
        const auto levels = [](const toolpath::Toolpath& tp) {
            std::set<double> z;
            for (const auto& m : tp.moves) {
                if (m.feedClass == toolpath::FeedClass::Cut) {
                    z.insert(std::round(m.end.z() * 1000.0) / 1000.0);
                }
            }
            return z;
        };
        // The box 20 mm in from each side, x 20..80, y 20..40: the top face either side of the
        // pocket and the pocket's floor, the tool's centre within it.
        const auto tp = f.generate(f.addOperation(
            "flat3d", {},
            Json{{"boundary", "box"}, {"boundary_tool", "center"}, {"boundary_offset", -20.0}}));
        CHECK(levels(tp) == std::set<double>{-1.0 - kPocketDepth, -1.0});
        for (const Vec3& q : below(tp)) {
            INFO("at " << q.x() << ", " << q.y() << ", " << q.z());
            CHECK(q.x() >= 20.0 - 1e-3);
            CHECK(q.x() <= 80.0 + 1e-3);
            CHECK(q.y() >= 20.0 - 1e-3);
            CHECK(q.y() <= 40.0 + 1e-3);
        }
    }
}

TEST_CASE("a machining boundary of the stock's box", "[document][generate][boundary]") {
    using namespace fixtures::block_pocket;
    const double r = 3.0;
    Fixture f("block_pocket.step", tooling::makeFlatEndMill(1, 2.0 * r, 15.0, 50.0));
    // The block in stock 10 mm larger on every side, 1 mm over its top and 5 mm under it.
    const auto setStock = [&](const Stock& stock) {
        ::ocam::test::edit(f.doc).modify(
            "stock", [&](Project& p) { p.findSetup(f.setupId)->stock = stock; });
    };
    Stock larger;
    larger.offsetSide = 10.0;
    larger.offsetTop = 1.0;
    larger.offsetBottom = 5.0;
    setStock(larger);
    const Vec3 origin = f.setup().wcs.origin; // model = WCS + origin
    {
        const auto mesh = stockMeshInWcs(f.doc, f.setup());
        REQUIRE(mesh);
        const geom3d::Aabb3 b = mesh->bounds();
        CHECK(b.min.isApprox(Vec3(-10.0, -10.0, -5.0) - origin, 1e-9));
        CHECK(b.max.isApprox(Vec3(kLength + 10.0, kWidth + 10.0, kHeight + 1.0) - origin, 1e-9));
    }
    const double stockTop = kHeight + 1.0;
    // Every point of the toolpath under the stock's top, in model coordinates.
    const auto below = [&](const toolpath::Toolpath& tp) {
        std::vector<Vec3> out;
        for (const auto& run : toolpath::sampleRuns(tp, 0.001)) {
            for (const Vec3& q : run.points) {
                const Vec3 at = q + origin;
                if (at.z() < stockTop - 1e-6) {
                    out.push_back(at);
                }
            }
        }
        return out;
    };
    const auto rough = [&](Json boundary) {
        Json params{{"fine_step_down", 0.0}, {"flat_levels", false}};
        params.update(boundary);
        return f.addOperation("zlevel_rough", {}, params, testing::stepDown(12.0));
    };
    // The extent of the points in X and Y.
    const auto extent = [](const std::vector<Vec3>& points) {
        geom2d::Aabb2 b;
        for (const Vec3& q : points) {
            b.extend(q.head<2>());
        }
        return b;
    };
    SECTION("inside, the tool's centre on it: past the part's box out to the stock's") {
        const auto points =
            below(f.generate(rough(Json{{"boundary", "stock_box"}, {"boundary_tool", "center"}})));
        REQUIRE(points.size() > 100);
        const geom2d::Aabb2 b = extent(points);
        CHECK(b.min.x() >= -10.0 - 1e-3);
        CHECK(b.min.y() >= -10.0 - 1e-3);
        CHECK(b.max.x() <= kLength + 10.0 + 1e-3);
        CHECK(b.max.y() <= kWidth + 10.0 + 1e-3);
        // Out to the stock's sides, well past the part's.
        CHECK(b.min.x() < -9.0);
        CHECK(b.min.y() < -9.0);
        CHECK(b.max.x() > kLength + 9.0);
        CHECK(b.max.y() > kWidth + 9.0);
    }
    SECTION("the tool outside it: its edge reaches the stock's edge") {
        const auto points =
            below(f.generate(rough(Json{{"boundary", "stock_box"}, {"boundary_tool", "outside"}})));
        REQUIRE(points.size() > 100);
        const geom2d::Aabb2 b = extent(points);
        // The tool's centre goes past the stock's edge (its centre on the box never does), and
        // stays within the box grown by a little more than the radius.
        const double grown = 10.0 + r + 0.05 * r + 1e-3;
        CHECK(b.min.x() < -10.5);
        CHECK(b.min.y() < -10.5);
        CHECK(b.max.x() > kLength + 10.5);
        CHECK(b.max.y() > kWidth + 10.5);
        CHECK(b.min.x() >= -grown);
        CHECK(b.min.y() >= -grown);
        CHECK(b.max.x() <= kLength + grown);
        CHECK(b.max.y() <= kWidth + grown);
    }
    SECTION("round stock: its box, not its outline") {
        // A bar of 140 mm along Z, its top 1 mm over the part's.
        Stock bar;
        bar.kind = StockKind::Cylinder;
        bar.size = StockSize::Fixed;
        bar.axis = 2;
        bar.diameter = 140.0;
        bar.length = kHeight + 1.0;
        bar.position = {StockPosition{}, StockPosition{}, StockPosition{StockSide::Max, 1.0}};
        setStock(bar);
        const auto mesh = stockMeshInWcs(f.doc, f.setup());
        REQUIRE(mesh);
        const geom3d::Aabb3 b = mesh->bounds();
        const Vec2 centre = (b.center() + origin).head<2>();
        CHECK_THAT(b.max.x() - b.min.x(), WithinAbs(140.0, 0.1));
        CHECK_THAT(b.max.y() - b.min.y(), WithinAbs(140.0, 0.1));
        // 20 mm in from its box: the corners of that are beyond the bar's outline 20 mm in (a
        // radius of 50), but still in the bar.
        const Vec2 lo = (b.min + origin).head<2>() + Vec2::Constant(20.0);
        const Vec2 hi = (b.max + origin).head<2>() - Vec2::Constant(20.0);
        const auto points = below(f.generate(rough(Json{
            {"boundary", "stock_box"}, {"boundary_tool", "center"}, {"boundary_offset", -20.0}})));
        REQUIRE(points.size() > 100);
        double farthest = 0.0;
        for (const Vec3& q : points) {
            INFO("at " << q.x() << ", " << q.y() << ", " << q.z());
            CHECK(q.x() >= lo.x() - 1e-3);
            CHECK(q.x() <= hi.x() + 1e-3);
            CHECK(q.y() >= lo.y() - 1e-3);
            CHECK(q.y() <= hi.y() + 1e-3);
            farthest = std::max(farthest, (q.head<2>() - centre).norm());
        }
        CHECK(farthest > 60.0);
    }
    SECTION("an operation with its own orientation: the box along its tool axis") {
        // From the front (Tilt 90 about X, on a 4th axis): seen along -Y the stock's box is
        // x -10..110 and z -5..31, where the part's is x 0..100 and z 0..30.
        ::ocam::test::edit(f.doc).modify(
            "4th axis", [&](Project& p) { p.findSetup(f.setupId)->machine = "generic-4axis-vmc"; });
        const Uuid id = rough(Json{{"boundary", "stock_box"}, {"boundary_tool", "center"}});
        ::ocam::test::edit(f.doc).modify("from the front", [&](Project& p) {
            p.findOperation(id)->orientation =
                ToolOrientation::fromAngles({degToRad(90.0), 0.0, 0.0});
        });
        const Operation& op = *f.doc.project().findOperation(id);
        CHECK(operationSetup(f.setup(), op).wcs.zAxis.normalized().isApprox(-Vec3::UnitY(), 1e-9));
        const toolpath::Toolpath tp = f.generate(id);
        // In front of the part's front face, cut into the stock.
        std::vector<Vec3> points;
        for (const auto& run : toolpath::sampleRuns(tp, 0.001)) {
            for (const Vec3& q : run.points) {
                const Vec3 at = q + origin;
                if (at.y() > -10.0 + 1e-6) {
                    points.push_back(at);
                }
            }
        }
        REQUIRE(points.size() > 100);
        double minX = 1e9;
        double maxX = -1e9;
        double minZ = 1e9;
        for (const Vec3& q : points) {
            INFO("at " << q.x() << ", " << q.y() << ", " << q.z());
            CHECK(q.x() >= -10.0 - 1e-3);
            CHECK(q.x() <= kLength + 10.0 + 1e-3);
            CHECK(q.z() >= -5.0 - 1e-3);
            CHECK(q.z() <= stockTop + 1e-3);
            minX = std::min(minX, q.x());
            maxX = std::max(maxX, q.x());
            minZ = std::min(minZ, q.z());
        }
        CHECK(minX < -9.0);
        CHECK(maxX > kLength + 9.0);
        CHECK(minZ < -4.0); // under the part: the stock's box, not the part's
    }
    SECTION("a setup without stock is refused, saying so") {
        Stock none;
        none.kind = StockKind::Model; // no model: nothing to resolve
        setStock(none);
        CHECK_THROWS_WITH(
            f.generate(f.addOperation("parallel3d", {}, Json{{"boundary", "stock_box"}})),
            "the setup has no stock: set one, or choose another machining boundary");
    }
}

TEST_CASE("a machining boundary of selected contours", "[document][generate][boundary]") {
    using namespace fixtures::block_pocket;
    const double r = 3.0;
    Fixture f("block_pocket.step", tooling::makeFlatEndMill(1, 2.0 * r, 15.0, 50.0));
    const cad::Model& model = *f.doc.model(f.modelId);
    const Vec3 origin = f.setup().wcs.origin; // model = WCS + origin
    // The edges round the pocket's rim, on the block's top.
    std::vector<ShapeRef> rim;
    for (int i = 1; i <= cad::subShapeCount(model, cad::SubShapeType::Edge); ++i) {
        const auto sig = cad::signatureOf(model, cad::SubShapeType::Edge, i);
        const Vec3& c = sig.centroid;
        if (std::abs(c.z() - kHeight) < 1e-6 && c.x() > kPocketX - 0.1 &&
            c.x() < kPocketX + kPocketLength + 0.1 && c.y() > kPocketY - 0.1 &&
            c.y() < kPocketY + kPocketWidth + 0.1) {
            rim.push_back({f.modelId, cad::SubShapeType::Edge, i, sig});
        }
    }
    REQUIRE(rim.size() == 8); // four sides, four corners
    const Json inside{{"boundary", "contours"},
                      {"boundary_tool", "inside"},
                      {"fine_step_down", 0.0},
                      {"flat_levels", false}};
    // Roughing with the tool inside the pocket's outline: it roughs the pocket and nothing else.
    const auto checkInPocket = [&](const toolpath::Toolpath& tp) {
        std::size_t below = 0;
        double lowest = 1e9;
        for (const auto& run : toolpath::sampleRuns(tp, 0.001)) {
            for (const Vec3& q : run.points) {
                const Vec3 at = q + origin;
                if (at.z() > origin.z() - 1e-6) {
                    continue;
                }
                ++below;
                lowest = std::min(lowest, at.z());
                INFO("at " << at.x() << ", " << at.y() << ", " << at.z());
                CHECK(at.x() >= kPocketX + r - 1e-3);
                CHECK(at.x() <= kPocketX + kPocketLength - r + 1e-3);
                CHECK(at.y() >= kPocketY + r - 1e-3);
                CHECK(at.y() <= kPocketY + kPocketWidth - r + 1e-3);
            }
        }
        CHECK(below > 100);
        CHECK(lowest < kHeight - kPocketDepth + 1.0);
    };
    SECTION("a closed chain of edges") {
        checkInPocket(
            f.generate(f.addOperation("zlevel_rough", rim, inside, testing::stepDown(12.0))));
    }
    SECTION("a face, by its outer outline") {
        checkInPocket(f.generate(f.addOperation("zlevel_rough", {f.faceAtHeight(20.0)}, inside,
                                                testing::stepDown(12.0))));
    }
    SECTION("an open chain is refused, naming the gap") {
        const std::vector<ShapeRef> half(rim.begin(), rim.begin() + 3);
        const Uuid op = f.addOperation("zlevel_rough", half, inside, testing::stepDown(12.0));
        CHECK_THROWS_WITH(f.generate(op),
                          ContainsSubstring("do not form closed loops: a gap from"));
    }
    SECTION("no contours selected is refused") {
        const Uuid op = f.addOperation("zlevel_rough", {}, inside, testing::stepDown(12.0));
        CHECK_THROWS_WITH(f.generate(op), ContainsSubstring("select the closed chains of edges"));
    }
}

TEST_CASE("a contour and a chamfer along one edge and an open run of edges (DL-0109)",
          "[document][generate][open]") {
    using namespace fixtures::block_pocket;
    const double r = 3.0;
    Fixture f("block_pocket.step", tooling::makeFlatEndMill(1, 2.0 * r, 35.0, 50.0));
    const cad::Model& model = *f.doc.model(f.modelId);
    const Vec3 origin = f.setup().wcs.origin; // model = WCS + origin
    // The block's bottom edges along its front (y = 0) and up its right side (x = kLength), each
    // picked as (part of) contour 1: the contour cuts down to them.
    const auto bottomEdge = [&](const auto& test) {
        for (int i = 1; i <= cad::subShapeCount(model, cad::SubShapeType::Edge); ++i) {
            const auto sig = cad::signatureOf(model, cad::SubShapeType::Edge, i);
            if (std::abs(sig.direction.z()) < 1e-9 && std::abs(sig.centroid.z()) < 1e-6 &&
                test(sig.centroid)) {
                ShapeRef ref{f.modelId, cad::SubShapeType::Edge, i, sig};
                ref.contour = 1;
                return ref;
            }
        }
        FAIL("no such edge");
        return ShapeRef{};
    };
    const ShapeRef front = bottomEdge([](const Vec3& c) { return std::abs(c.y()) < 1e-6; });
    const ShapeRef right =
        bottomEdge([](const Vec3& c) { return std::abs(c.x() - kLength) < 1e-6; });
    // The ends of the cut moves and of the leads, in model coordinates.
    const auto ends = [&](const toolpath::Toolpath& tp, toolpath::FeedClass feedClass) {
        std::vector<Vec3> out;
        for (const auto& m : tp.moves) {
            if (m.kind != toolpath::MoveKind::Rapid && m.feedClass == feedClass) {
                out.push_back(m.end + origin);
            }
        }
        return out;
    };
    const auto cutStart = [&](const toolpath::Toolpath& tp) {
        for (std::size_t i = 0; i + 1 < tp.moves.size(); ++i) {
            if (tp.moves[i].feedClass == toolpath::FeedClass::LeadIn &&
                tp.moves[i + 1].feedClass == toolpath::FeedClass::Cut) {
                return Vec3(tp.moves[i].end + origin);
            }
        }
        FAIL("no lead-in on to a cut");
        return Vec3(Vec3::Zero());
    };

    SECTION("a contour along one edge runs on the side away from the block") {
        CHECK(automaticContourSide(f.doc, f.setup(), {front}) == GeometrySide::Right);
        const auto tp = f.generate(
            f.addOperation("contour2d", {front}, Json::object(), testing::stepDown(40.0)));
        const auto cuts = ends(tp, toolpath::FeedClass::Cut);
        REQUIRE_FALSE(cuts.empty());
        for (const Vec3& q : cuts) {
            CHECK_THAT(q.y(), WithinAbs(-r, 1e-3));
            CHECK(q.x() > -1e-3);
            CHECK(q.x() < kLength + 1e-3);
        }
        CHECK_FALSE(ends(tp, toolpath::FeedClass::LeadIn).empty());
        CHECK_FALSE(ends(tp, toolpath::FeedClass::LeadOut).empty());
        for (const Vec3& q : ends(tp, toolpath::FeedClass::LeadOut)) {
            CHECK(q.y() < -r + 1e-3);
        }
        // Climb with the block on the edge's left: against the edge's direction (-X).
        CHECK_THAT(cutStart(tp).x(), WithinAbs(kLength, 1e-3));
    }
    SECTION("flipped, and reversed") {
        ShapeRef flipped = front;
        flipped.side = GeometrySide::Left;
        const auto tp = f.generate(
            f.addOperation("contour2d", {flipped}, Json::object(), testing::stepDown(40.0)));
        for (const Vec3& q : ends(tp, toolpath::FeedClass::Cut)) {
            CHECK_THAT(q.y(), WithinAbs(r, 1e-3));
        }
        ShapeRef reversed = front;
        reversed.reverse = true;
        const auto back = f.generate(
            f.addOperation("contour2d", {reversed}, Json::object(), testing::stepDown(40.0)));
        CHECK_THAT(cutStart(back).x(), WithinAbs(0.0, 1e-3));
        for (const Vec3& q : ends(back, toolpath::FeedClass::Cut)) {
            CHECK_THAT(q.y(), WithinAbs(-r, 1e-3));
        }
    }
    SECTION("Extend start and Extend end run it past its ends (#117)") {
        ShapeRef extended = front;
        extended.extendStart = 4.0;
        extended.extendEnd = 2.0;
        const auto tp = f.generate(
            f.addOperation("contour2d", {extended}, Json::object(), testing::stepDown(40.0)));
        double minX = 1e9;
        for (const Vec3& q : ends(tp, toolpath::FeedClass::Cut)) {
            CHECK_THAT(q.y(), WithinAbs(-r, 1e-3));
            minX = std::min(minX, q.x());
        }
        // Climb against the edge's direction: it starts 4 mm past x = kLength, stops 2 mm past 0.
        CHECK_THAT(cutStart(tp).x(), WithinAbs(kLength + 4.0, 1e-3));
        CHECK_THAT(minX, WithinAbs(-2.0, 1e-3));
    }
    SECTION("its run, as the view draws it, beside the edge on its side (#117)") {
        const Uuid id =
            f.addOperation("contour2d", {front}, Json::object(), testing::stepDown(40.0));
        const Setup& s = f.setup();
        const Transform3 toModel = f.doc.project().findModel(f.modelId)->placement.toParent();
        const auto runs = contourRuns(f.doc, s, *f.doc.project().findOperation(id));
        REQUIRE(runs.size() == 1);
        CHECK_FALSE(runs.front().closed);
        CHECK_THAT(runs.front().toolRadius, WithinAbs(r, 1e-9));
        for (const Vec3& p : runs.front().path) {
            const Vec3 q = toModel.inverse() * p;
            CHECK_THAT(q.y(), WithinAbs(-r, 1e-3));
            CHECK_THAT(q.z(), WithinAbs(0.0, 1e-3));
        }
        // From where the cut starts.
        CHECK_THAT((toModel.inverse() * runs.front().path.front()).x(), WithinAbs(kLength, 1e-3));
        ::ocam::test::edit(f.doc).modify("other side", [&](Project& p) {
            p.findOperation(id)->geometry.front().side = GeometrySide::Left;
        });
        const auto left = contourRuns(f.doc, s, *f.doc.project().findOperation(id));
        REQUIRE(left.size() == 1);
        CHECK_THAT((toModel.inverse() * left.front().path.front()).y(), WithinAbs(r, 1e-3));
    }
    SECTION("turned over (Tilt 180), Top of part and Bottom at an edge on the part's bottom: one "
            "level along it (#117)") {
        ::ocam::test::edit(f.doc).modify(
            "4th axis", [&](Project& p) { p.findSetup(f.setupId)->machine = "generic-4axis-vmc"; });
        const Uuid id =
            f.addOperation("contour2d", {front}, Json::object(), testing::stepDown(40.0));
        ::ocam::test::edit(f.doc).modify("turn over", [&](Project& p) {
            Operation* o = p.findOperation(id);
            o->orientation = ToolOrientation::fromAngles({degToRad(180.0), 0.0, 0.0});
            o->heights.top = {HeightRef::PartTop, 0.0};
            o->heights.bottom = {HeightRef::Geometry, 0.0};
        });
        const Operation& op = *f.doc.project().findOperation(id);
        // A click on the edge takes its whole outline as it does unturned: the tool axis in the
        // model's coordinates, as the pick takes it, finds the bottom face's loop of 4 edges.
        const Vec3 axis =
            f.doc.project().findModel(f.modelId)->placement.toParent().linear().transpose() *
            operationSetup(f.setup(), op).wcs.zAxis.normalized();
        CHECK(axis.isApprox(-Vec3::UnitZ(), 1e-9));
        CHECK(cad::edgeLoopOf(model, front.index, axis).size() == 4);
        // Along the operation's Z (the setup's -Z) the part's top is its bottom, where the edge is.
        const auto hv = operationHeights(f.doc, f.setup(), op);
        REQUIRE(hv.top);
        REQUIRE(hv.bottom);
        CHECK_THAT(*hv.top, WithinAbs(*hv.bottom, 1e-6));
        Operation onTop = op;
        onTop.geometry = {f.faceAtHeight(kHeight)};
        const auto fromTop = operationHeights(f.doc, f.setup(), onTop);
        REQUIRE(fromTop.bottom);
        CHECK_THAT(*fromTop.top - *fromTop.bottom, WithinAbs(kHeight, 1e-6)); // the top face
        const auto tp = f.generate(id);
        for (const std::string& w : tp.warnings) {
            CHECK(w.find("nothing to cut") == std::string::npos);
        }
        const auto cuts = ends(tp, toolpath::FeedClass::Cut);
        REQUIRE_FALSE(cuts.empty());
        for (const Vec3& q : cuts) {
            // Along the edge, beside it away from the block, at its height.
            CHECK_THAT(q.y(), WithinAbs(-r, 1e-3));
            CHECK_THAT(q.z(), WithinAbs(0.0, 1e-3));
        }
    }
    SECTION("an open run of edges round the block's corner") {
        const auto tp = f.generate(
            f.addOperation("contour2d", {front, right}, Json::object(), testing::stepDown(40.0)));
        const auto cuts = ends(tp, toolpath::FeedClass::Cut);
        REQUIRE_FALSE(cuts.empty());
        double minX = 1e9;
        for (const Vec3& q : cuts) {
            // Outside the block, the tool's radius from it.
            const double dx = std::max({0.0, -q.x(), q.x() - kLength});
            const double dy = std::max({0.0, -q.y(), q.y() - kWidth});
            CHECK_THAT(std::hypot(dx, dy), WithinAbs(r, 1e-3));
            minX = std::min(minX, q.x());
        }
        CHECK_THAT(minX, WithinAbs(0.0, 1e-3));
        // Climb, outside: from the far end of the right side, round the corner, along the front.
        const Vec3 start = cutStart(tp);
        CHECK_THAT(start.x(), WithinAbs(kLength + r, 1e-3));
        CHECK_THAT(start.y(), WithinAbs(kWidth, 1e-3));
    }
    SECTION("edges that do not join end to end are refused") {
        ShapeRef back = bottomEdge([](const Vec3& c) { return std::abs(c.y() - kWidth) < 1e-6; });
        const Uuid op =
            f.addOperation("contour2d", {front, back}, Json::object(), testing::stepDown(40.0));
        CHECK_THROWS_WITH(f.generate(op), ContainsSubstring("do not join end to end"));
    }
    SECTION("a machining boundary refuses an open contour") {
        const Json inside{{"boundary", "contours"}, {"boundary_tool", "inside"}};
        const Uuid op =
            f.addOperation("zlevel_rough", {front, right}, inside, testing::stepDown(12.0));
        CHECK_THROWS_WITH(f.generate(op), ContainsSubstring("an open contour does not enclose"));
    }
    SECTION("a chamfer along one edge, off the block's side") {
        Fixture c("block_pocket.step",
                  tooling::makeChamferMill(1, 12.0, 0.0, degToRad(90.0), 60.0));
        const cad::Model& m = *c.doc.model(c.modelId);
        ShapeRef edge;
        for (int i = 1; i <= cad::subShapeCount(m, cad::SubShapeType::Edge); ++i) {
            const auto sig = cad::signatureOf(m, cad::SubShapeType::Edge, i);
            if (std::abs(sig.direction.z()) < 1e-9 && std::abs(sig.centroid.z() - kHeight) < 1e-6 &&
                std::abs(sig.centroid.y()) < 1e-6) {
                edge = {c.modelId, cad::SubShapeType::Edge, i, sig};
                edge.contour = 1;
            }
        }
        REQUIRE(edge.index > 0);
        const Vec3 at = c.setup().wcs.origin;
        const auto tp = c.generate(c.addOperation(
            "chamfer2d", {edge}, Json{{"width", 1.0}, {"tip_offset", 0.5}}, PresetOverrides{}));
        std::size_t cut = 0;
        for (const auto& mv : tp.moves) {
            if (mv.feedClass != toolpath::FeedClass::Cut) {
                continue;
            }
            ++cut;
            const Vec3 q = mv.end + at;
            CHECK_THAT(q.y(), WithinAbs(-0.5, 1e-3));
            CHECK_THAT(q.z(), WithinAbs(kHeight - 1.5, 1e-3));
        }
        CHECK(cut > 0);
    }
}

TEST_CASE("a machining boundary of a sketch", "[document][generate][boundary][sketch]") {
    using namespace fixtures::block_pocket;
    const double r = 3.0;
    Fixture f("block_pocket.step", tooling::makeFlatEndMill(1, 2.0 * r, 15.0, 50.0));
    const Vec3 origin = f.setup().wcs.origin; // model = WCS + origin = project
    // The pocket's outline, drawn on a plane above the block, its X along the project's -X and
    // its normal down: the sketch's own coordinates are not the WCS's.
    Sketch s;
    s.name = "Pocket";
    s.origin = Vec3(kPocketX + kPocketLength, kPocketY, kHeight + 5.0);
    s.xAxis = -Vec3::UnitX();
    s.normal = -Vec3::UnitZ();
    const auto point = [](int id, double x, double y) {
        SketchEntity e;
        e.id = id;
        e.at = Vec2(x, y);
        return e;
    };
    const auto line = [](int id, int a, int b) {
        SketchEntity e;
        e.id = id;
        e.shape = SketchShape::Line;
        e.points = {a, b, 0};
        return e;
    };
    // Sketch Y is normal x X = -Z x -X = +Y in the project: the sketch is the plan mirrored.
    s.entities = {point(1, 0, 0),
                  point(2, kPocketLength, 0),
                  point(3, kPocketLength, kPocketWidth),
                  point(4, 0, kPocketWidth),
                  line(5, 1, 2),
                  line(6, 2, 3),
                  line(7, 3, 4),
                  line(8, 4, 1)};
    ::ocam::test::edit(f.doc).modify("sketch", [&](Project& p) { p.sketches.push_back(s); });
    const Json inside{{"boundary", "sketch"},
                      {"boundary_tool", "inside"},
                      {"fine_step_down", 0.0},
                      {"flat_levels", false}};
    const Uuid op = f.addOperation("zlevel_rough", {}, inside, testing::stepDown(12.0));
    SECTION("roughing inside the sketch's profile") {
        ::ocam::test::edit(f.doc).modify(
            "boundary", [&](Project& p) { p.findOperation(op)->boundarySketch = s.id; });
        const auto tp = f.generate(op);
        std::size_t below = 0;
        double lowest = 1e9;
        for (const auto& run : toolpath::sampleRuns(tp, 0.001)) {
            for (const Vec3& q : run.points) {
                const Vec3 at = q + origin;
                if (at.z() > origin.z() - 1e-6) {
                    continue;
                }
                ++below;
                lowest = std::min(lowest, at.z());
                INFO("at " << at.x() << ", " << at.y() << ", " << at.z());
                CHECK(at.x() >= kPocketX + r - 1e-3);
                CHECK(at.x() <= kPocketX + kPocketLength - r + 1e-3);
                CHECK(at.y() >= kPocketY + r - 1e-3);
                CHECK(at.y() <= kPocketY + kPocketWidth - r + 1e-3);
            }
        }
        CHECK(below > 100);
        CHECK(lowest < kHeight - kPocketDepth + 1.0);
        // The sketch is in the toolpath's key: a change to it is generated again.
        const Setup* owner = nullptr;
        const Operation* o = f.doc.project().findOperation(op, &owner);
        const std::string key = toolpathInputKey(f.doc, *owner, *o);
        ::ocam::test::edit(f.doc).modify(
            "move", [&](Project& p) { p.sketches.front().entities[0].at.x() = -1.0; });
        CHECK(toolpathInputKey(f.doc, *owner, *o) != key);
    }
    SECTION("no sketch chosen is refused") {
        CHECK_THROWS_WITH(f.generate(op), ContainsSubstring("choose the sketch"));
    }
    SECTION("a profile that does not close is refused, naming its ends") {
        ::ocam::test::edit(f.doc).modify("open", [&](Project& p) {
            p.sketches.front().entities.pop_back();
            p.findOperation(op)->boundarySketch = s.id;
        });
        CHECK_THROWS_WITH(f.generate(op), ContainsSubstring("has a profile that does not close"));
    }
    SECTION("a sketch on a face follows the face's plane") {
        ::ocam::test::edit(f.doc).modify("on face", [&](Project& p) {
            Sketch& onFace = p.sketches.front();
            const ShapeRef top = f.faceAtHeight(kHeight);
            onFace.faceModel = top.modelId;
            onFace.faceIndex = top.index;
            onFace.faceSignature = top.signature;
            onFace.normal = Vec3::UnitZ(); // the face's normal is up
            onFace.xAxis = Vec3::UnitX();
            onFace.origin = Vec3(kPocketX, kPocketY + kPocketWidth, 0.0);
            p.findOperation(op)->boundarySketch = s.id;
        });
        const Transform3 plane = sketchPlane(f.doc, f.doc.project().sketches.front());
        CHECK(std::abs(plane.translation().z() - kHeight) < 1e-6);
        CHECK((plane.linear().col(2) - Vec3::UnitZ()).norm() < 1e-9);
        CHECK_NOTHROW(f.generate(op));
    }
}

TEST_CASE("generated toolpaths are cached and saved with the project", "[document][cache]") {
    Fixture f("block_pocket.step", tooling::makeFlatEndMill(1, 6.0, 15.0, 50.0));
    const Uuid facing = f.addOperation("facing");
    const Uuid pocket = f.addOperation("pocket2d", {f.faceAtHeight(20.0)});
    const auto cached = [&](const Document& doc, const Uuid& id) {
        const Setup* owner = nullptr;
        const Operation* op = doc.project().findOperation(id, &owner);
        return cachedToolpath(doc, *owner, *op, f.cancel, f.progress);
    };
    const auto key = [](const Document& doc, const Uuid& id) {
        const Setup* owner = nullptr;
        const Operation* op = doc.project().findOperation(id, &owner);
        return toolpathInputKey(doc, *owner, *op);
    };
    const auto first = cached(f.doc, facing);
    CHECK(cached(f.doc, facing) == first); // not generated again
    const Document snapshot = f.doc.snapshot();
    CHECK(snapshot.toolpathCache().find(facing, key(snapshot, facing)) == first); // shared
    const auto pocketPath = cached(f.doc, pocket);

    const auto file = std::filesystem::temp_directory_path() / "oxcam_toolpath_cache.ocam";
    f.doc.save(file);
    Document reopened = Document::open(file);
    CHECK(reopened.toolpathCache().size() == 2);
    const auto restored = reopened.toolpathCache().find(facing, key(reopened, facing));
    REQUIRE(restored != nullptr);
    CHECK_FALSE(toolpath::compareToolpaths(*first, *restored).has_value());
    CHECK(restored->toolId == first->toolId);
    // Its points exactly as generated, so a reopened project posts what a fresh generate does
    // (#507).
    const auto restoredPocket = reopened.toolpathCache().find(pocket, key(reopened, pocket));
    REQUIRE(restoredPocket != nullptr);
    REQUIRE(restoredPocket->moves.size() == pocketPath->moves.size());
    double gap = 0.0;
    for (std::size_t k = 0; k < pocketPath->moves.size(); ++k) {
        gap = std::max(gap, (restoredPocket->moves[k].end - pocketPath->moves[k].end).norm());
    }
    CHECK(gap == 0.0);
    CHECK(cached(reopened, pocket) == reopened.toolpathCache().find(pocket, key(reopened, pocket)));

    // Changed inputs: generated again; only the current toolpaths are saved.
    ::ocam::test::edit(reopened).modify(
        "ae", [&](Project& p) { p.findOperation(facing)->presetOverrides.radialDepth = 2.0; });
    CHECK(reopened.toolpathCache().find(facing, key(reopened, facing)) == nullptr);
    CHECK(cached(reopened, facing) != nullptr);
    CHECK(reopened.toolpathCache().size() == 3);
    reopened.save(file);
    CHECK(Document::open(file).toolpathCache().size() == 2);

    // A damaged cache, or one of another format version, is generated again.
    ArchiveContents archive = readArchive(readFileBytes(file), "cache test");
    CHECK_FALSE(archive.toolpathCache.empty());
    Json saved = parseJson(archive.toolpathCache, "cache");
    saved["version"] = kToolpathCacheVersion + 1;
    ToolpathCache other;
    CHECK(other.load(saved) == 0);
    archive.toolpathCache = "{ damaged";
    writeFileAtomic(file, writeArchive(archive));
    CHECK(Document::open(file).toolpathCache().size() == 0);
    std::filesystem::remove(file);
}

TEST_CASE("posting uses the cached toolpaths, generated once", "[document][cache]") {
    Fixture f("block_pocket.step", tooling::makeFlatEndMill(1, 6.0, 15.0, 50.0));
    const Uuid facing = f.addOperation("facing");
    const Setup& setup = f.setup();
    const Operation& op = setup.operations.front();
    // Two threads asking at once: one generates, the other waits for it.
    std::shared_ptr<const toolpath::Toolpath> a;
    std::shared_ptr<const toolpath::Toolpath> b;
    {
        std::thread other([&] {
            CancelToken cancel;
            NullProgress progress;
            b = cachedToolpath(f.doc, setup, op, cancel, progress);
        });
        a = cachedToolpath(f.doc, setup, op, f.cancel, f.progress);
        other.join();
    }
    REQUIRE(a != nullptr);
    CHECK(a == b);
    CHECK(f.doc.toolpathCache().size() == 1);

    // The post takes the toolpath from the cache: a marked one shows up in the program.
    toolpath::Toolpath marked = *a;
    toolpath::Move m;
    m.kind = toolpath::MoveKind::Linear;
    m.end = marked.moves.back().end + Vec3(12.3456, 0.0, 0.0);
    m.feedRate = 10.0;
    marked.moves.push_back(m);
    f.doc.toolpathCache().store(facing, toolpathInputKey(f.doc, setup, op),
                                std::make_shared<const toolpath::Toolpath>(marked));
    const machine::Machine& machine = machineFor(f.doc.project(), setup);
    const PostOutput out =
        postSetup(f.doc, setup.id, machine, defaultPostFor(machine), f.cancel, f.progress);
    REQUIRE(out.ok());
    REQUIRE(out.toolpaths.size() == 1);
    CHECK(out.toolpaths.front().moves.size() == marked.moves.size());
}

TEST_CASE("operations with tool orientations of their own in one setup",
          "[document][generate][orientation]") {
    using namespace fixtures::block_pocket;
    Fixture f("block_pocket.step", tooling::makeFlatEndMill(1, 6.0, 15.0, 50.0));
    // Default setup: WCS at the stock's top corner (-1, -1, 31), stock 1 mm proud.
    ::ocam::test::edit(f.doc).modify("trunnion", [&](Project& p) {
        p.findSetup(f.setupId)->machine = "generic-5axis-trunnion-ac";
    });
    auto orient = [&](const Uuid& id, const Vec3& z, const Vec3& x, int workOffset = 0) {
        ::ocam::test::edit(f.doc).modify("orient", [&](Project& p) {
            p.findOperation(id)->orientation = ToolOrientation{x, z, workOffset};
        });
    };
    auto post = [&] {
        CancelToken cancel;
        NullProgress progress;
        return postSetup(f.doc, f.setupId, machineFor(f.doc.project(), f.setup()),
                         post::builtinPost("fanuc-generic-mill"), cancel, progress);
    };
    const Uuid top = f.addOperation("facing");
    const Uuid front = f.addOperation("facing");
    orient(front, -Vec3::UnitY(), Vec3::UnitX());
    const Uuid right = f.addOperation("facing");
    orient(right, Vec3::UnitX(), Vec3::UnitY());

    SECTION("each operation is generated in its own frame and shown tilted in the WCS") {
        const auto tp = f.generate(front);
        std::size_t cuts = 0;
        for (const auto& m : tp.moves) {
            CHECK((m.axis - Vec3(0, -1, 0)).norm() < 1e-9);
            if (m.feedClass == toolpath::FeedClass::Cut) {
                ++cuts;
                // The part's front face (project y = 0) is WCS y = 1.
                CHECK_THAT(m.end.y(), WithinAbs(1.0, 1e-6));
            }
        }
        CHECK(cuts > 0);
        // Rapids stay in front of the part.
        CHECK(tp.start.y() < -5.0);
        // In its own frame the tool is along Z; facing cuts 1 mm below the stock (z = 0).
        const Operation& op = *f.doc.project().findOperation(front);
        const auto inFrame = generateToolpathInFrame(f.doc, f.setup(), op, f.cancel, f.progress);
        CHECK_FALSE(toolpath::isMultiAxis(inFrame));
        CHECK_THAT(toolpath::computeStats(inFrame).bounds.min.z(), WithinAbs(-1.0, 1e-6));
        // Heights are measured along the operation's Z: the retract height is above the stock.
        const OperationHeightValues hv = operationHeights(f.doc, f.setup(), op);
        CHECK_THAT(hv.retract, WithinAbs(kDefaultHeightAllowance, 1e-9));
        // The setup's operations are unchanged.
        CHECK_FALSE(toolpath::isMultiAxis(f.generate(top)));
    }
    SECTION("the post indexes the table for each operation and homes Z before turning it") {
        const auto out = post();
        INFO((out.errors.empty() ? std::string() : out.errors.front()));
        REQUIRE(out.ok());
        const machine::Machine& m = machineFor(f.doc.project(), f.setup());
        const auto rightIndex = machine::indexSolution(m, Vec3::UnitX());
        REQUIRE(rightIndex);
        CHECK_THAT(out.gcode, ContainsSubstring("A0. C0."));
        CHECK_THAT(out.gcode, ContainsSubstring("A-90. C0."));
        CHECK_THAT(out.gcode,
                   ContainsSubstring(fmt::format("A{:.0f}. C{:.0f}.", radToDeg(rightIndex->a),
                                                 radToDeg(rightIndex->c))));
        // One tool: Z goes home before each of the two turns of the table, and at the end.
        std::size_t homes = 0;
        for (std::size_t at = out.gcode.find("G28"); at != std::string::npos;
             at = out.gcode.find("G28", at + 1)) {
            ++homes;
        }
        CHECK(homes == 3);
        CHECK(out.gcode.find("G55") == std::string::npos);
        // The program back-plotted through the machine: positions and tool axes match.
        post::BackplotOptions options = out.backplot.value();
        options.machine = &m;
        const auto plotted = post::backplot(out.gcode, options);
        CHECK(post::compareBackplot(out.toolpaths, plotted.path, 2e-3).value_or("") == "");
        // The front face (project y = 0) is 31 mm below the setup's work offset (the stock
        // top) once the table tilts it up: the facing cuts there.
        const auto& frontPath = out.toolpaths[1];
        double lowest = 1e9;
        for (const auto& mv : frontPath.moves) {
            lowest = std::min(lowest, mv.end.z());
        }
        CHECK_THAT(lowest, WithinAbs(-31.0, 1e-6));
    }
    SECTION("a work offset of its own is measured at the setup's WCS origin") {
        ::ocam::test::edit(f.doc).modify(
            "own offset", [&](Project& p) { p.findOperation(front)->orientation->workOffset = 2; });
        const auto out = post();
        INFO((out.errors.empty() ? std::string() : out.errors.front()));
        REQUIRE(out.ok());
        CHECK_THAT(out.gcode, ContainsSubstring("G55"));
        // The front face is 1 mm behind the WCS origin (on the stock's front corner).
        double lowest = 1e9;
        for (const auto& mv : out.toolpaths[1].moves) {
            lowest = std::min(lowest, mv.end.z());
        }
        CHECK_THAT(lowest, WithinAbs(-1.0, 1e-6));
        // The setup's own offset cannot be measured somewhere else too.
        ::ocam::test::edit(f.doc).modify(
            "clash", [&](Project& p) { p.findOperation(front)->orientation->workOffset = 1; });
        const auto clash = post();
        REQUIRE_FALSE(clash.ok());
        CHECK_THAT(clash.errors.front(), ContainsSubstring("G54"));
    }
    SECTION("on a 4th axis, a Tilt of 90 indexes the front face as its axes did") {
        ::ocam::test::edit(f.doc).modify("4th axis", [&](Project& p) {
            p.findSetup(f.setupId)->machine = "generic-4axis-vmc";
            p.findOperation(right)->enabled = false; // X is not reachable about A
        });
        const auto post4 = [&] {
            CancelToken cancel;
            NullProgress progress;
            return postSetup(f.doc, f.setupId, machineFor(f.doc.project(), f.setup()), cancel,
                             progress);
        };
        const auto byAxes = post4();
        INFO((byAxes.errors.empty() ? std::string() : byAxes.errors.front()));
        REQUIRE(byAxes.ok());
        CHECK_THAT(byAxes.gcode, ContainsSubstring("A-90."));
        ::ocam::test::edit(f.doc).modify("tilt", [&](Project& p) {
            p.findOperation(front)->orientation =
                ToolOrientation::fromAngles({degToRad(90.0), 0.0, 0.0});
        });
        const auto byTilt = post4();
        REQUIRE(byTilt.ok());
        CHECK(byTilt.gcode == byAxes.gcode);
        // An older file's origin is dropped on load: the same program again.
        Json file = toJson(f.doc.project());
        for (Json& s : file.at("setups")) {
            for (Json& o : s.at("operations")) {
                if (o.contains("tool_orientation")) {
                    o["tool_orientation"]["frame"]["origin"] = Json::array({51.0, 0.0, -16.0});
                }
            }
        }
        const Project loaded = projectFromJson(file);
        ::ocam::test::edit(f.doc).modify("old file", [&](Project& p) { p = loaded; });
        CHECK(operationFrame(*f.doc.project().findOperation(front)).translation().isZero());
        CHECK(post4().gcode == byAxes.gcode);
    }
    SECTION("orientations the machine cannot reach are refused, naming why") {
        orient(right, -Vec3::UnitZ(), Vec3::UnitX()); // from below: beyond A +-120
        CHECK_THROWS_WITH(f.generate(right), ContainsSubstring("cannot turn the tool orientation"));
        const auto out = post();
        CHECK_FALSE(out.ok());
        ::ocam::test::edit(f.doc).modify(
            "3-axis", [&](Project& p) { p.findSetup(f.setupId)->machine.clear(); });
        CHECK_THROWS_WITH(f.generate(front), ContainsSubstring("has no rotary axes"));
        // Turning about the tool axis only works without rotary axes.
        orient(right, Vec3::UnitZ(), Vec3::UnitY());
        orient(front, Vec3::UnitZ(), Vec3::UnitX());
        const auto flat = post();
        INFO((flat.errors.empty() ? std::string() : flat.errors.front()));
        REQUIRE(flat.ok());
        CHECK(flat.gcode.find(" A") == std::string::npos);
    }
    SECTION("the simulation cuts each face along its tool axis") {
        ::ocam::test::edit(f.doc).modify(
            "only front", [&](Project& p) { p.findOperation(right)->enabled = false; });
        SimulationOptions options;
        options.resolution = 0.5;
        options.compare = false;
        const auto sim = simulateSetup(f.doc, f.setupId, options, f.cancel, f.progress);
        REQUIRE(sim.operations.size() == 2);
        CHECK(sim.operations[1].error.empty());
        // The front skin of the stock: 102 x 30 x 1 mm under the faced top.
        CHECK_THAT(sim.operations[1].removedVolume, WithinRel(102.0 * 30.0, 0.05));
        CHECK(sim.operations[1].collisions.empty());
    }
}

TEST_CASE("a turned-over operation on a 4th axis posts the work turned by A, on the setup's "
          "work offset",
          "[document][generate][orientation][post]") {
    // #118: the A index turns the work, not the WCS. The program cuts the turned work where it
    // is in machine space, relative to the setup's work offset as measured at A0.
    using namespace fixtures::block_pocket;
    Fixture f("block_pocket.step", tooling::makeFlatEndMill(1, 6.0, 15.0, 50.0));
    ::ocam::test::edit(f.doc).modify("4th axis on G55", [&](Project& p) {
        Setup* s = p.findSetup(f.setupId);
        s->machine = "generic-4axis-vmc";
        s->workOffset = 2;
    });
    // A 2D contour turned over: from under the part, around its top face's outline. Shank / neck
    // off: it is one level 31 deep, past the 15 mm of flute, and Avoid / trim would refuse it
    // (#403). Where the program puts the work is the point here.
    const Uuid under = f.addOperation("contour2d", {f.faceAtHeight(kHeight)},
                                      Json{{"check_shank", false}}, testing::stepDown(10.0));
    ::ocam::test::edit(f.doc).modify("turn over", [&](Project& p) {
        p.findOperation(under)->orientation =
            ToolOrientation::fromAngles({degToRad(180.0), 0.0, 0.0});
    });
    const Operation& op = *f.doc.project().findOperation(under);
    const machine::Machine& m = machineFor(f.doc.project(), f.setup());
    // A turn of the WCS about its origin: no origin of its own.
    const Transform3 frame = operationFrame(op);
    CHECK(frame.translation().isZero());
    const auto inFrame = generateToolpathInFrame(f.doc, f.setup(), op, f.cancel, f.progress);
    REQUIRE_FALSE(inFrame.moves.empty());

    // By hand: the table frame's origin is where A turns (Component::Attach::Table). A point of
    // the part at WCS p (A0) is on the table at q = W p; after A 180 it is at R q, R the half
    // turn about X. G55 is measured at the WCS origin with A at 0: W 0. So the program has it at
    // R W p - W 0, whichever way A turns.
    const Transform3 wcsOnTable = wcsInTable(f.setup(), m);
    const Mat3 halfTurn = Eigen::AngleAxisd(std::numbers::pi, Vec3::UnitX()).toRotationMatrix();
    const Vec3 g55 = wcsOnTable.translation();
    for (const char* postId : {"fanuc-generic-mill-4axis", "haas-classic-mill"}) {
        CAPTURE(postId);
        CancelToken cancel;
        NullProgress progress;
        const auto out =
            postSetup(f.doc, f.setupId, m, post::builtinPost(postId), cancel, progress);
        INFO((out.errors.empty() ? std::string() : out.errors.front()));
        REQUIRE(out.ok());
        // One work offset, the setup's, and the table indexed half a turn.
        CHECK_THAT(out.gcode, ContainsSubstring("G55"));
        for (const char* other : {"G54", "G56", "G57", "G58", "G59", "G10", "G154"}) {
            CAPTURE(other);
            CHECK(out.gcode.find(other) == std::string::npos);
        }
        CHECK((out.gcode.find("A-180.") != std::string::npos ||
               out.gcode.find("A180.") != std::string::npos));
        REQUIRE(out.toolpaths.size() == 1);
        const toolpath::Toolpath& posted = out.toolpaths.front();
        REQUIRE(posted.moves.size() == inFrame.moves.size());
        for (std::size_t k = 0; k < posted.moves.size(); ++k) {
            const Vec3 p = frame * inFrame.moves[k].end; // the setup's WCS
            const Vec3 expected = halfTurn * (wcsOnTable * p) - g55;
            const Vec3& at = posted.moves[k].end;
            INFO(fmt::format(
                "move {}: WCS ({}, {}, {}), expected ({}, {}, {}), posted ({}, {}, {})", k, p.x(),
                p.y(), p.z(), expected.x(), expected.y(), expected.z(), at.x(), at.y(), at.z()));
            CHECK((posted.moves[k].end - expected).norm() < 1e-6);
        }
        // The program back-plotted through the machine: positions and tool axes match.
        post::BackplotOptions options = out.backplot.value();
        options.machine = &m;
        const auto plotted = post::backplot(out.gcode, options);
        CHECK(post::compareBackplot(out.toolpaths, plotted.path, 2e-3).value_or("") == "");
    }
}

TEST_CASE("rest machining in an operation's own frame", "[document][generate][orientation]") {
    using namespace fixtures::block_pocket;
    Fixture f("block_pocket.step", tooling::makeFlatEndMill(1, 6.0, 15.0, 50.0));
    const tooling::Tool big = testing::withPreset(tooling::makeFlatEndMill(2, 16.0, 25.0, 60.0));
    ::ocam::test::edit(f.doc).modify("big tool", [&](Project& p) { p.tools.tools.push_back(big); });
    const ShapeRef floor = f.faceAtHeight(kHeight - kPocketDepth);
    ::ocam::test::edit(f.doc).modify("rough", [&](Project& p) {
        Operation op;
        op.name = "rough";
        op.type = "pocket2d";
        op.toolId = big.id;
        op.presetId = big.presets.front().id;
        op.geometry = {floor};
        // A ramp: the strip of the big tool's centres in the pocket has no room for a helix.
        op.parameters = Json{{"entry", "ramp"}};
        p.findSetup(f.setupId)->operations.push_back(op);
    });
    const Json rest{{"rest_machining", true}, {"rest_resolution", 0.25}};
    const Uuid plain = f.addOperation("pocket2d", {floor}, rest);
    const Uuid turned = f.addOperation("pocket2d", {floor}, rest);
    // The same tool axis, its X along the WCS Y: the rest stock is built in this frame.
    ::ocam::test::edit(f.doc).modify("orient", [&](Project& p) {
        p.findOperation(turned)->orientation = ToolOrientation{Vec3::UnitY(), Vec3::UnitZ(), 0};
    });
    const Uuid full = f.addOperation("pocket2d", {floor});
    const auto plainPath = f.generate(plain);
    const double plainLength = toolpath::computeStats(plainPath).cutLength;
    // Each after the rough only.
    ::ocam::test::edit(f.doc).modify("only one rest",
                                     [&](Project& p) { p.findOperation(plain)->enabled = false; });
    const auto turnedPath = f.generate(turned);
    const double turnedLength = toolpath::computeStats(turnedPath).cutLength;
    const double fullLength = toolpath::computeStats(f.generate(full)).cutLength;
    CHECK(plainLength > 0.0);
    CHECK(plainLength < 0.5 * fullLength);
    CHECK_THAT(turnedLength, WithinRel(plainLength, 0.15));
    // Mapped back, it cuts where the plain rest operation does (the pocket's corners).
    const auto box = toolpath::computeStats(turnedPath).bounds;
    const auto plainBox = toolpath::computeStats(plainPath).bounds;
    CHECK((box.min - plainBox.min).norm() < 1.0);
    CHECK((box.max - plainBox.max).norm() < 1.0);
}

TEST_CASE("3D rest roughing leaves the fillet the earlier tool's corner left at the foot of "
          "the walls to a tool with as large a corner (#427)",
          "[document][generate][rest]") {
    // A 1/2" R0.03" tool roughs the pocket, then a 3/8" R0.03" tool rests it. The first leaves
    // its corner's fillet on the floor at the foot of every wall and post, which the second's
    // corner leaves just the same: it cuts the gap by the large post and the pocket's corners,
    // not around the small post or along the walls.
    using namespace fixtures::posts_pocket;
    constexpr double kInch = 25.4;
    constexpr double kAllowance = 0.508;
    Fixture f("posts_pocket.step",
              tooling::makeBullNoseEndMill(1, 0.5 * kInch, 0.03 * kInch, 30.0, 70.0));
    const tooling::Tool small = testing::withPreset(
        tooling::makeBullNoseEndMill(2, 0.375 * kInch, 0.03 * kInch, 30.0, 70.0));
    ::ocam::test::edit(f.doc).modify("small tool",
                                     [&](Project& p) { p.tools.tools.push_back(small); });
    const Json allowance{{"stock_to_leave_xy", kAllowance}, {"stock_to_leave_z", kAllowance}};
    (void)f.addOperation("zlevel_rough", {}, allowance);
    Json restParams = allowance;
    restParams["rest_machining"] = true;
    const Uuid rest = f.addOperation("zlevel_rough", {}, restParams);
    ::ocam::test::edit(f.doc).modify("rest tool", [&](Project& p) {
        p.findOperation(rest)->toolId = small.id;
        p.findOperation(rest)->presetId = small.presets.front().id;
    });
    toolpath::Toolpath tp = f.generate(rest);
    toolpath::linearizeArcs(tp, 0.01);
    // The model's coordinates: the WCS origin is at the stock's top corner.
    const Vec3 origin = f.setup().wcs.origin;
    const double reach = kAllowance + 0.375 * kInch / 2.0 + 1.0;
    int inGap = 0;
    int nearSmallPost = 0;
    int alongWall = 0;
    Vec3 at = tp.moves.front().end + origin;
    for (const toolpath::Move& m : tp.moves) {
        const Vec3 from = at;
        at = m.end + origin;
        if (m.kind != toolpath::MoveKind::Linear || m.feedClass != toolpath::FeedClass::Cut) {
            continue;
        }
        const int n = std::max(1, static_cast<int>(std::ceil((at - from).norm() / 0.5)));
        for (int k = 0; k <= n; ++k) {
            const Vec3 p = from + (at - from) * (static_cast<double>(k) / n);
            // Nowhere beside the small post, which the 1/2" tool goes all round. (On its top the
            // cusp between the 1/2" tool's passes is rest.)
            if (p.z() < kHeight - 1.0 &&
                (p.head<2>() - Vec2(kSmallX, kSmallY)).norm() < kSmallDiameter / 2.0 + reach) {
                ++nearSmallPost;
            }
            // Not along the near long wall away from the corners.
            if (p.x() > kPocketX + kCornerRadius + 10.0 && p.x() < kLargeX - 20.0 &&
                p.y() < kPocketY + reach) {
                ++alongWall;
            }
            if (std::abs(p.x() - kLargeX) < 5.0 && p.y() > kLargeY + kLargeDiameter / 2.0) {
                ++inGap;
            }
        }
    }
    CHECK(nearSmallPost == 0);
    CHECK(alongWall == 0);
    // The gap by the large post is the second tool's to cut.
    CHECK(inGap > 10);
}

TEST_CASE("3D flat with rest machining finishes the floor around each post before moving on, and "
          "makes no pass that cuts nothing (#435)",
          "[document][generate][rest][flat]") {
    // The chain of the issue: a 1/2" R0.03" rough and a 3/8" R0.03" rest rough, each leaving
    // 0.508 mm, then the floor's flat finished by a 3/8" flat end mill with rest machining.
    using namespace fixtures::posts_pocket;
    constexpr double kInch = 25.4;
    constexpr double kAllowance = 0.508;
    Fixture f("posts_pocket.step",
              tooling::makeBullNoseEndMill(1, 0.5 * kInch, 0.03 * kInch, 30.0, 70.0));
    const tooling::Tool small = testing::withPreset(
        tooling::makeBullNoseEndMill(2, 0.375 * kInch, 0.03 * kInch, 30.0, 70.0));
    const tooling::Tool flat =
        testing::withPreset(tooling::makeFlatEndMill(3, 0.375 * kInch, 30.0, 70.0));
    ::ocam::test::edit(f.doc).modify("tools", [&](Project& p) {
        p.tools.tools.push_back(small);
        p.tools.tools.push_back(flat);
    });
    const Json allowance{{"stock_to_leave_xy", kAllowance}, {"stock_to_leave_z", kAllowance}};
    (void)f.addOperation("zlevel_rough", {}, allowance);
    Json restParams = allowance;
    restParams["rest_machining"] = true;
    const Uuid rest = f.addOperation("zlevel_rough", {}, restParams);
    PresetOverrides stepover;
    stepover.radialDepth = 0.1 * kInch;
    const Uuid flats = f.addOperation("flat3d", {},
                                      {{"rest_machining", true},
                                       {"entry", "helix"},
                                       {"ramp_angle", 4.0},
                                       {"bridge_openings", true},
                                       {"stock_to_leave_xy", kAllowance}},
                                      stepover);
    ::ocam::test::edit(f.doc).modify("tools", [&](Project& p) {
        p.findOperation(rest)->toolId = small.id;
        p.findOperation(rest)->presetId = small.presets.front().id;
        p.findOperation(flats)->toolId = flat.id;
        p.findOperation(flats)->presetId = flat.presets.front().id;
    });
    toolpath::Toolpath tp = f.generate(flats);
    toolpath::linearizeArcs(tp, 0.01);
    const Vec3 origin = f.setup().wcs.origin;
    // The passes between rapids on the floor: how far each cuts, and whether it goes round the
    // small post close to it (within four stepovers of the first loop round it).
    constexpr int kSectors = 36;
    struct Run {
        double cut = 0.0;
        std::set<int> sectors; ///< Of the directions from the small post's centre.
    };
    std::vector<Run> runs;
    const double firstLoop = kSmallDiameter / 2.0 + kAllowance + 0.375 * kInch / 2.0;
    Vec3 at = tp.moves.front().end + origin;
    bool inRun = false;
    for (const toolpath::Move& m : tp.moves) {
        const Vec3 from = at;
        at = m.end + origin;
        if (m.kind == toolpath::MoveKind::Rapid) {
            inRun = false;
            continue;
        }
        if (std::abs(at.z() - kFloorZ) > 0.01) {
            continue;
        }
        if (!inRun) {
            runs.emplace_back();
            inRun = true;
        }
        if (m.feedClass == toolpath::FeedClass::Cut) {
            runs.back().cut += (at - from).norm();
            const Vec2 d = at.head<2>() - Vec2(kSmallX, kSmallY);
            if (d.norm() < firstLoop + 4.0 * 0.1 * kInch) {
                const double turn = std::atan2(d.y(), d.x()) / (2.0 * std::numbers::pi) + 0.5;
                runs.back().sectors.insert(
                    std::min(kSectors - 1, static_cast<int>(turn * kSectors)));
            }
        }
    }
    REQUIRE_FALSE(runs.empty());
    int roundSmallPost = 0;
    for (std::size_t k = 0; k < runs.size(); ++k) {
        CAPTURE(k, runs.size());
        // Every pass down at the floor cuts: none plunges to cut nothing.
        CHECK(runs[k].cut > 1.0);
        roundSmallPost += runs[k].sectors.size() == kSectors ? 1 : 0;
    }
    // The loops round the small post follow one another out: one pass, not one each.
    CHECK(roundSmallPost == 1);
}

TEST_CASE("lowerSetup gives the NC program its project, tools, operations and machine",
          "[document][post]") {
    Fixture f("block_pocket.step", tooling::makeFlatEndMill(1, 6.0, 15.0, 50.0));
    const Uuid face = f.addOperation("facing");
    ::ocam::test::edit(f.doc).modify(
        "comment", [&](Project& p) { p.findOperation(face)->comment = "skim the top"; });
    const machine::Machine& machine = machineFor(f.doc.project(), f.setup());
    const LoweredSetup lowered =
        lowerSetup(f.doc, f.setupId, machine, post::LowerOptions{}, f.cancel, f.progress);
    REQUIRE(lowered.ok());
    const post::NcProgram& program = lowered.program;
    CHECK(program.project == f.doc.project().name);
    CHECK(program.setup == f.setup().name);
    // "2026-10-25T14:03:07Z"
    REQUIRE(program.time.size() == 20);
    CHECK(program.time[10] == 'T');
    CHECK(program.time.back() == 'Z');
    REQUIRE(program.machine);
    CHECK(program.machine->id == machine.id);
    CHECK(program.machine->kinematics == "mill3");
    REQUIRE(program.tools.size() == 1);
    CHECK(program.tools[0].number == 1);
    CHECK(program.tools[0].type == "flat_end_mill");
    CHECK(program.tools[0].diameter == 6.0);
    CHECK(program.tools[0].gaugeLength > 0.0);
    REQUIRE(program.operations.size() == 1);
    CHECK(program.operations[0].name == "facing");
    CHECK(program.operations[0].comment == "skim the top");
    CHECK(program.operations[0].strategy == "facing");
    CHECK(program.operations[0].tool == 1);
    CHECK(program.operations[0].orientation == post::NcOrientation::ThreeAxis);
    CHECK(program.operations[0].boundsMax.z() > program.operations[0].boundsMin.z());
}

TEST_CASE("a program of some operations: only those turned on, in program order, a complete "
          "program (#140)",
          "[document][post]") {
    Fixture f("block_pocket.step", tooling::makeFlatEndMill(1, 6.0, 15.0, 50.0));
    const Uuid first = f.addOperation("facing");
    const Uuid second = f.addOperation("facing");
    const Uuid third = f.addOperation("facing");
    ::ocam::test::edit(f.doc).modify("names", [&](Project& p) {
        p.findOperation(first)->name = "First";
        p.findOperation(second)->name = "Second";
        p.findOperation(third)->name = "Third";
    });
    const machine::Machine& machine = machineFor(f.doc.project(), f.setup());
    const PostOutput full = postSetup(f.doc, f.setupId, machine, f.cancel, f.progress);
    REQUIRE(full.ok());
    // Asked for out of order: posted in the program's.
    const PostOutput some =
        postSetup(f.doc, f.setupId, machine, f.cancel, f.progress, {third, first});
    REQUIRE(some.ok());
    REQUIRE(some.program.operations.size() == 2);
    CHECK(some.program.operations[0].name == "First");
    CHECK(some.program.operations[1].name == "Third");
    CHECK(some.toolpaths.size() == 2);
    CHECK(some.gcode.find("(SECOND)") == std::string::npos);
    CHECK(some.gcode.find("(THIRD)") != std::string::npos);
    // Otherwise the whole program's: its name, number and ending.
    CHECK(some.program.name == full.program.name);
    // Its last lines, without their block numbers (a shorter program numbers fewer blocks).
    const auto tail = [](const std::string& text) {
        static const std::regex number("(^|\n)N[0-9]+ ");
        const std::string plain = std::regex_replace(text, number, "$1");
        return plain.substr(plain.size() - 30);
    };
    CHECK(tail(some.gcode) == tail(full.gcode));

    // One turned off is not posted (a warning says so); all turned off: nothing is.
    ::ocam::test::edit(f.doc).modify("off",
                                     [&](Project& p) { p.findOperation(third)->enabled = false; });
    const PostOutput withOff =
        postSetup(f.doc, f.setupId, machine, f.cancel, f.progress, {first, third});
    REQUIRE(withOff.ok());
    REQUIRE(withOff.program.operations.size() == 1);
    CHECK(withOff.program.operations[0].name == "First");
    CHECK(std::ranges::any_of(withOff.warnings, [](const std::string& w) {
        return w.find("Third: turned off; not posted") != std::string::npos;
    }));
    const PostOutput allOff = postSetup(f.doc, f.setupId, machine, f.cancel, f.progress, {third});
    REQUIRE_FALSE(allOff.ok());
    CHECK_THAT(allOff.errors.front(), ContainsSubstring("turned off"));
    CHECK(allOff.gcode.empty());

    // An operation of another setup is not in this setup's program.
    const Uuid other = ::ocam::test::edit(f.doc).addSetup(f.modelId);
    Operation elsewhere;
    elsewhere.name = "Elsewhere";
    elsewhere.type = "facing";
    elsewhere.toolId = f.toolId;
    elsewhere.presetId = f.presetId;
    ::ocam::test::edit(f.doc).modify(
        "op", [&](Project& p) { p.findSetup(other)->operations.push_back(elsewhere); });
    const PostOutput foreign =
        postSetup(f.doc, f.setupId, machine, f.cancel, f.progress, {first, elsewhere.id});
    REQUIRE_FALSE(foreign.ok());
    CHECK_THAT(foreign.errors.front(), ContainsSubstring("'Elsewhere' is in setup"));
}

TEST_CASE("a post is refused for machines it does not declare", "[document][post]") {
    Fixture f("block_pocket.step", tooling::makeFlatEndMill(1, 6.0, 15.0, 50.0));
    (void)f.addOperation("facing");
    const machine::Machine& machine = machineFor(f.doc.project(), f.setup());
    const PostOutput out = postSetup(
        f.doc, f.setupId, machine, post::builtinPost("fanuc-generic-lathe"), f.cancel, f.progress);
    REQUIRE_FALSE(out.ok());
    CHECK_THAT(out.errors.front(), Catch::Matchers::ContainsSubstring("is not for mill3 machines"));
    CHECK(out.gcode.empty());
}

namespace {

/// A post the project carries: a FanucMill with a program option and a per-operation option,
/// which it writes as comments.
const char* const kProjectPost = R"js(
import { out } from "oxcam:post";
import { FanucMill } from "oxcam:fanuc";
export const manifest = { id: "shop-vmc", name: "Shop VMC", version: "1.0.0", engine: 1,
                          machines: ["mill3"] };
export const options = [
  { id: "optionalStop", label: "Optional stop", type: "bool", default: false },
  { id: "smoothing", label: "Smoothing", type: "choice", default: "rough",
    choices: ["rough", "finish"], scope: "operation" },
];
export default class extends FanucMill {
  operationBegin(op) {
    super.operationBegin(op);
    out.comment(`SMOOTHING ${op.options.smoothing}`);
    if (this.options.optionalStop) out.block("M01");
  }
}
)js";

} // namespace

TEST_CASE("the post a setup is posted with, and its option values", "[document][post]") {
    Fixture f("block_pocket.step", tooling::makeFlatEndMill(1, 6.0, 15.0, 50.0));
    const Uuid face = f.addOperation("facing");
    const Uuid pocket = f.addOperation("facing");
    auto postName = [&] {
        return document::postFor(f.doc.project(), f.setup(), machineFor(f.doc.project(), f.setup()))
            .manifest()
            .id;
    };
    // Nothing chosen: the built-in post for the machine's kinematics.
    CHECK(postName() == "fanuc-generic-mill");

    // The machine's default post: a built-in or one the project carries.
    machine::Machine shop = machine::genericMill3();
    shop.id = "shop-vmc-machine";
    shop.name = "Shop VMC";
    shop.post = "fanuc-generic-mill-4axis";
    ::ocam::test::edit(f.doc).modify("machine", [&](Project& p) {
        p.machines.push_back(shop);
        p.findSetup(f.setupId)->machine = shop.id;
    });
    CHECK(postName() == "fanuc-generic-mill-4axis");
    ::ocam::test::edit(f.doc).modify("project post", [&](Project& p) {
        p.posts.push_back({"shop-vmc.js", kProjectPost});
        p.machines.back().post = "shop-vmc";
    });
    CHECK(postName() == "shop-vmc");

    // The setup's choice wins.
    ::ocam::test::edit(f.doc).modify("choose", [&](Project& p) {
        p.findSetup(f.setupId)->post = PostChoice{"fanuc-generic-mill", false};
    });
    CHECK(postName() == "fanuc-generic-mill");
    ::ocam::test::edit(f.doc).modify(
        "choose", [&](Project& p) { p.findSetup(f.setupId)->post = PostChoice{"shop-vmc", true}; });
    CHECK(postName() == "shop-vmc");

    // Option values: the program's, and each operation's (the others take the default).
    ::ocam::test::edit(f.doc).modify("options", [&](Project& p) {
        p.findSetup(f.setupId)->postOptions =
            Json{{"program", {{"optionalStop", true}}},
                 {"operations", {{pocket.toString(), {{"smoothing", "finish"}}}}}};
    });
    // A copy: the edits below replace the project the machine lives in.
    const machine::Machine machine = machineFor(f.doc.project(), f.setup());
    const PostOutput out = postSetup(f.doc, f.setupId, machine, f.cancel, f.progress);
    REQUIRE(out.ok());
    const auto first = out.gcode.find("(SMOOTHING ROUGH)");
    const auto second = out.gcode.find("(SMOOTHING FINISH)");
    CHECK(first != std::string::npos);
    CHECK(second != std::string::npos);
    CHECK(first < second);
    CHECK(out.gcode.find(" M01") != std::string::npos);
    (void)face;

    // A wrong value is an error naming the option.
    ::ocam::test::edit(f.doc).modify("bad option", [&](Project& p) {
        p.findSetup(f.setupId)->postOptions["program"]["optionalStop"] = "yes";
    });
    const PostOutput bad = postSetup(f.doc, f.setupId, machine, f.cancel, f.progress);
    REQUIRE_FALSE(bad.ok());
    CHECK_THAT(bad.errors.front(), Catch::Matchers::ContainsSubstring("optionalStop"));

    // A chosen project post that is gone.
    ::ocam::test::edit(f.doc).modify("remove post", [&](Project& p) { p.posts.clear(); });
    const PostOutput gone = postSetup(f.doc, f.setupId, machine, f.cancel, f.progress);
    REQUIRE_FALSE(gone.ok());
    CHECK_THAT(gone.errors.front(), Catch::Matchers::ContainsSubstring("not in the project"));
}

TEST_CASE("a machine that does not exist is refused, not taken for another",
          "[document][machine][refusal]") {
    Fixture f("block_pocket.step", tooling::makeFlatEndMill(1, 6.0, 15.0, 50.0));
    const Uuid face = f.addOperation("facing");
    // A machine of the project's, for a toolpath to be kept under before it goes.
    machine::Machine own = machine::genericMill3();
    own.id = "our-mill";
    ::ocam::test::edit(f.doc).modify("machine", [&](Project& p) {
        p.machines.push_back(own);
        p.findSetup(f.setupId)->machine = own.id;
    });
    const auto kept = cachedToolpath(f.doc, f.setup(), *f.doc.project().findOperation(face),
                                     f.cancel, f.progress);
    REQUIRE_FALSE(kept->moves.empty());
    ::ocam::test::edit(f.doc).modify("the machine goes", [&](Project& p) { p.machines.clear(); });
    // After that edit: a change replaces the project, and what pointed into it with it.
    const Operation& op = *f.doc.project().findOperation(face);

    const auto namesIt = [&](const std::string& text) {
        CHECK_THAT(text, ContainsSubstring("'our-mill'"));
        CHECK_THAT(text, ContainsSubstring("under Machine in the setup's properties"));
    };
    SECTION("generating, with the toolpath kept from before as well") {
        CHECK_THROWS_WITH(f.generate(face), ContainsSubstring("'our-mill'"));
        CHECK_THROWS_WITH(cachedToolpath(f.doc, f.setup(), op, f.cancel, f.progress),
                          ContainsSubstring("under Machine in the setup's properties"));
    }
    SECTION("simulating") {
        CHECK_THROWS_WITH(simulateSetup(f.doc, f.setupId, {}, f.cancel, f.progress),
                          ContainsSubstring("'our-mill'"));
    }
    SECTION("posting, whichever machine and post are passed") {
        const PostOutput out = postSetup(f.doc, f.setupId, machine::genericMill3(),
                                         post::builtinPost("fanuc-generic-mill"), f.cancel,
                                         f.progress, Json::object());
        REQUIRE_FALSE(out.ok());
        CHECK(out.gcode.empty());
        namesIt(out.errors.front());
    }
    SECTION("what is shown of the setup goes on without it") {
        CHECK_FALSE(toolpathInputKey(f.doc, f.setup(), op).empty());
        CHECK_FALSE(simulationInputKey(f.doc, f.setup(), {}).empty());
        CHECK(latheSupports(f.doc, f.setup()).empty());
        namesIt(machineProblem(f.doc.project(), f.setup()));
    }
    SECTION("a project that names it opens, and choosing a machine puts it right") {
        const auto path = std::filesystem::temp_directory_path() / "oxcam_unknown_machine.ocam";
        f.doc.save(path);
        Document opened = Document::open(path);
        std::filesystem::remove(path);
        const Uuid setupId = opened.project().setups.front().id;
        CHECK(opened.project().setups.front().machine == "our-mill");
        CHECK_FALSE(opened.project().validate().empty());
        CHECK(findMachineFor(opened.project(), opened.project().setups.front()) == nullptr);
        ::ocam::test::edit(opened).modify(
            "choose", [&](Project& p) { p.findSetup(setupId)->machine = "generic-3axis-vmc"; });
        const Setup& fixed = *opened.project().findSetup(setupId);
        CHECK_FALSE(generateToolpath(opened, fixed, fixed.operations.front(), f.cancel, f.progress)
                        .moves.empty());
    }
}

TEST_CASE("a 2D trace along selected edges, open and closed", "[document][generate][trace]") {
    using namespace fixtures::hole_plate;
    Fixture f("hole_plate.step", tooling::makeBallEndMill(1, 2.0, 10.0, 50.0));
    const cad::Model& model = *f.doc.model(f.modelId);
    // Two edges of the plate's top that meet at its (kSize, 0) corner: an open L. And the through
    // hole's top edges: a closed circle.
    std::vector<ShapeRef> ell;
    std::vector<ShapeRef> hole;
    for (int i = 1; i <= cad::subShapeCount(model, cad::SubShapeType::Edge); ++i) {
        const auto sig = cad::signatureOf(model, cad::SubShapeType::Edge, i);
        const ShapeRef ref{f.modelId, cad::SubShapeType::Edge, i, sig};
        if (std::abs(sig.centroid.z() - kThickness) > 1e-6) {
            continue;
        }
        const Vec2 c = sig.centroid.head<2>();
        if ((std::abs(c.y()) < 1e-6 || std::abs(c.x() - kSize) < 1e-6) &&
            std::abs(sig.measure - kSize) < 1e-6) {
            ell.push_back(ref);
        } else if ((c - Vec2(kThroughX, kThroughY)).norm() < 0.5 * kThroughDiameter + 1e-6) {
            hole.push_back(ref);
        }
    }
    REQUIRE(ell.size() == 2);
    REQUIRE_FALSE(hole.empty());
    // WCS: the stock corner 1 mm outside the plate, its top 1 mm above (the plate's top at -1).
    const auto cutPoints = [](const toolpath::Toolpath& tp) {
        std::vector<Vec3> pts;
        for (const auto& run : toolpath::sampleRuns(tp, 0.001)) {
            if (run.feedClass == toolpath::FeedClass::Cut) {
                pts.insert(pts.end(), run.points.begin(), run.points.end());
            }
        }
        return pts;
    };
    SECTION("the open L: on its edges, at the depth below them, in levels of the step down") {
        const auto tp = f.generate(
            f.addOperation("trace2d", ell, Json{{"depth", 0.6}, {"multiple_step_downs", true}},
                           testing::stepDown(0.25)));
        CHECK(tp.strategy == "trace2d");
        CHECK(tp.warnings.empty());
        std::set<long long> levels;
        for (const Vec3& q : cutPoints(tp)) {
            levels.insert(std::llround(q.z() * 1000.0));
            // On the plate's front edge (y = 0) or its right one (x = kSize).
            const bool front = std::abs(q.y() - 1.0) < 1e-6 && q.x() > 1.0 - 1e-6;
            const bool right = std::abs(q.x() - (kSize + 1.0)) < 1e-6 && q.y() > 1.0 - 1e-6;
            CHECK((front || right));
        }
        CHECK(levels == std::set<long long>{-1200, -1400, -1600});
    }
    SECTION("the hole's top edge: a closed loop beside it, inside, the tool's side on it") {
        const auto tp = f.generate(f.addOperation(
            "trace2d", hole, Json{{"depth", 0.2}, {"side", "left"}}, testing::stepDown(1.0)));
        const Vec2 centre(kThroughX + 1.0, kThroughY + 1.0);
        for (const Vec3& q : cutPoints(tp)) {
            CHECK_THAT((q.head<2>() - centre).norm(),
                       WithinAbs(0.5 * kThroughDiameter - 1.0, 0.01));
            CHECK_THAT(q.z(), WithinAbs(-1.2, 1e-6));
        }
    }
    SECTION("the way down is fed from the feed height, at the operation's plunge feed") {
        const auto tp = f.generate(
            f.addOperation("trace2d", ell, Json{{"depth", 0.3}}, testing::stepDown(1.0)));
        for (const auto& m : tp.moves) {
            if (m.kind == toolpath::MoveKind::Rapid) {
                CHECK(m.end.z() >= -1.0 + 1e-6); // never below the edges' height by a rapid
            }
        }
        // A plunge feed of 0 is not replaced: the toolpath is refused, naming it (ADR-0004).
        ::ocam::test::edit(f.doc).modify("no plunge feed", [](Project& p) {
            p.tools.tools.front().presets.front().plungeFeed = 0.0;
        });
        const auto op =
            f.addOperation("trace2d", ell, Json{{"depth", 0.3}}, testing::stepDown(1.0));
        CHECK_THROWS_WITH(f.generate(op), ContainsSubstring("plunge feed"));
    }
    SECTION("faces are not edges") {
        CHECK_THROWS_WITH(f.generate(f.addOperation("trace2d", {f.faceAtHeight(kThickness)})),
                          ContainsSubstring("edges"));
        CHECK_THROWS_WITH(f.generate(f.addOperation("trace2d")), ContainsSubstring("edges"));
    }
    SECTION("the simulation shows the groove, and does not take it for a gouge") {
        f.addOperation("trace2d", ell, Json{{"depth", 0.5}}, testing::stepDown(1.0));
        SimulationOptions options;
        options.resolution = 0.25;
        const SetupSimulation sim = simulateSetup(f.doc, f.setupId, options, f.cancel, f.progress);
        REQUIRE(sim.operations.size() == 1);
        INFO(sim.operations.front().error);
        CHECK(sim.operations.front().error.empty());
        CHECK(sim.operations.front().collisions.empty());
        // Through the 1 mm of stock above the plate and 0.5 into it, along 160 mm: a ball's
        // groove, about half of it over the plate.
        CHECK(sim.operations.front().removedVolume > 100.0);
        REQUIRE(sim.comparison);
        CHECK_FALSE(sim.comparison->hasGouges());
    }
}

TEST_CASE("the trace fixture project simulates cleanly", "[document][simulate][trace]") {
    // An open chain at the block's top corner and a closed ring beside its pocket, after facing.
    CancelToken cancel;
    NullProgress progress;
    const Document doc =
        Document::open(std::filesystem::path(OCAM_FIXTURE_DIR) / "trace_project.ocam");
    const Setup& setup = doc.project().setups.front();
    SimulationOptions options;
    options.resolution = 0.25;
    const SetupSimulation sim = simulateSetup(doc, setup.id, options, cancel, progress);
    REQUIRE(sim.operations.size() == 3);
    for (const auto& op : sim.operations) {
        INFO(op.name << ": " << op.error);
        CHECK(op.error.empty());
        CHECK(op.collisions.empty());
        CHECK(op.removedVolume > 1.0);
    }
    REQUIRE(sim.comparison);
    CHECK_FALSE(sim.comparison->hasGouges());
}

TEST_CASE("a turning operation's spindle limit above the machine's spindle max is refused",
          "[document][lathe][turning]") {
    // #266: never lowered to the machine's (ADR-0004); the message names both values and where
    // each is set.
    CancelToken cancel;
    NullProgress progress;
    Document doc = Document::open(std::filesystem::path(OCAM_FIXTURE_DIR) / "shaft_project.ocam");
    const Setup& setup = doc.project().setups.front();
    REQUIRE(machineFor(doc.project(), setup).isLathe());
    const std::string machineName = machineFor(doc.project(), setup).name;
    const double highest = machineFor(doc.project(), setup).maxSpindle * 60.0;
    REQUIRE(highest > 3000.0); // the operations' default limit is below it
    const Uuid setupId = setup.id;
    const Uuid opId = setup.operations.front().id;
    REQUIRE(setup.operations.front().type == "turn_face");
    const auto generate = [&] {
        const Setup* owner = nullptr;
        const Operation* op = doc.project().findOperation(opId, &owner);
        return cachedToolpath(doc, *owner, *op, cancel, progress);
    };
    const auto setLimit = [&](int rpm) {
        test::edit(doc).modify("Spindle limit", [&](Project& p) {
            p.findOperation(opId)->parameters["max_rpm"] = rpm;
        });
    };
    REQUIRE(generate()); // as saved
    setLimit(static_cast<int>(highest) + 1);
    CHECK_THROWS_WITH(
        generate(),
        ContainsSubstring(fmt::format("Spindle limit of {} rpm", static_cast<int>(highest) + 1)) &&
            ContainsSubstring(fmt::format("turns at most {:.0f} rpm", highest)) &&
            ContainsSubstring("Cutting tab") && ContainsSubstring("Spindle max") &&
            ContainsSubstring(machineName));
    // Generated without the toolpaths kept, too.
    CHECK_THROWS(generateToolpath(doc, *doc.project().findSetup(setupId),
                                  *doc.project().findOperation(opId), cancel, progress));
    // At the machine's highest speed it generates, with that limit.
    setLimit(static_cast<int>(highest));
    const auto path = generate();
    REQUIRE(path);
    CHECK_THAT(path->maxSpindle * 60.0, WithinAbs(highest, 1e-6));
    // A toolpath kept from before is refused once the machine turns slower than its limit:
    // the spindle's highest speed is among its inputs, so the window generates it anew.
    const auto key = [&] {
        const Setup* owner = nullptr;
        const Operation* op = doc.project().findOperation(opId, &owner);
        return toolpathInputKey(doc, *owner, *op);
    };
    const std::string before = key();
    test::edit(doc).modify("Spindle max", [&](Project& p) {
        machine::Machine slower = machineFor(p, *p.findSetup(setupId));
        slower.maxSpindle = (highest - 100.0) / 60.0;
        std::erase_if(p.machines, [&](const machine::Machine& m) { return m.id == slower.id; });
        p.machines.push_back(slower);
    });
    CHECK(key() != before);
    CHECK_THROWS_WITH(generate(),
                      ContainsSubstring(fmt::format("turns at most {:.0f} rpm", highest - 100.0)));
    // So is one that works on the stock a turning operation cuts: a drill after the face, and a
    // wrapped pocket, whose key leaves the face out but which works on the stock it leaves.
    Document mt = Document::open(std::filesystem::path(OCAM_FIXTURE_DIR) / "millturn_project.ocam");
    const Uuid mtSetup = mt.project().setups.front().id;
    const auto& mtOps = mt.project().setups.front().operations;
    REQUIRE(mtOps.front().type == "turn_face");
    const auto idOf = [&](std::string_view type) {
        const auto at = std::find_if(mtOps.begin(), mtOps.end(),
                                     [&](const Operation& o) { return o.type == type; });
        REQUIRE(at != mtOps.end());
        return at->id;
    };
    const Uuid drillId = idOf("drill");
    const Uuid pocketId = idOf("pocket2d");
    const auto keyOf = [&](const Uuid& id) {
        const Setup* owner = nullptr;
        const Operation* op = mt.project().findOperation(id, &owner);
        return toolpathInputKey(mt, *owner, *op);
    };
    const auto drillKey = [&] {
        return keyOf(drillId);
    };
    const std::string drillBefore = drillKey();
    const std::string pocketBefore = keyOf(pocketId);
    test::edit(mt).modify("Spindle max", [&](Project& p) {
        machine::Machine slower = machineFor(p, *p.findSetup(mtSetup));
        slower.maxSpindle *= 0.5;
        std::erase_if(p.machines, [&](const machine::Machine& m) { return m.id == slower.id; });
        p.machines.push_back(slower);
    });
    CHECK(drillKey() != drillBefore);
    CHECK(keyOf(pocketId) != pocketBefore);
}

TEST_CASE("turning at a constant rpm turns at the operation's Spindle speed, exactly",
          "[document][lathe][turning]") {
    // #266 follow-up: Constant surface speed off, the Spindle speed the user sets is the
    // spindle's, with no cutting speed or limit in it (ADR-0004); 0 is refused, naming it.
    CancelToken cancel;
    NullProgress progress;
    Document doc = Document::open(std::filesystem::path(OCAM_FIXTURE_DIR) / "shaft_project.ocam");
    const Setup& setup = doc.project().setups.front();
    const double highest = machineFor(doc.project(), setup).maxSpindle * 60.0;
    const Uuid opId = setup.operations.front().id;
    REQUIRE(setup.operations.front().type == "turn_face");
    const auto generate = [&] {
        const Setup* owner = nullptr;
        const Operation* op = doc.project().findOperation(opId, &owner);
        return generateToolpath(doc, *owner, *op, cancel, progress);
    };
    const auto set = [&](const Json& values) {
        test::edit(doc).modify(
            "Spindle speed", [&](Project& p) { p.findOperation(opId)->parameters.update(values); });
    };
    set(Json{{"css", false}});
    CHECK_THROWS_WITH(generate(),
                      ContainsSubstring("Spindle speed is 0") && ContainsSubstring("Cutting tab"));
    set(Json{{"spindle_rpm", 1234}, {"max_rpm", 500}});
    const toolpath::Toolpath tp = generate();
    CHECK_THAT(tp.spindleSpeed * 60.0, WithinRel(1234.0, 1e-12));
    CHECK(tp.surfaceSpeed == 0.0);
    CHECK(tp.maxSpindle == 0.0); // the limit is not shown at a constant rpm: not in the output
    // Above the machine's highest speed: refused, naming the Spindle speed.
    set(Json{{"spindle_rpm", static_cast<int>(highest) + 1}});
    CHECK_THROWS_WITH(generate(), ContainsSubstring(fmt::format("Spindle speed of {} rpm",
                                                                static_cast<int>(highest) + 1)));
    // Threading has no choice: its Spindle speed, set by the fixture as earlier versions turned.
    const auto thread = std::find_if(setup.operations.begin(), setup.operations.end(),
                                     [](const Operation& o) { return o.type == "turn_thread"; });
    REQUIRE(thread != setup.operations.end());
    REQUIRE(thread->parameters.contains("spindle_rpm"));
    CHECK(thread->parameters.at("spindle_rpm").get<int>() > 0);
    const toolpath::Toolpath threadPath = generateToolpath(doc, setup, *thread, cancel, progress);
    CHECK_THAT(threadPath.spindleSpeed * 60.0,
               WithinRel(thread->parameters.at("spindle_rpm").get<double>(), 1e-12));
}

TEST_CASE("an earlier project's constant rpm becomes the operation's Spindle speed",
          "[document][lathe][turning]") {
    // Files of earlier versions had no Spindle speed: a constant rpm came from the cutting speed
    // on the stock's diameter, at most the Spindle limit. Saving writes the field, so only those
    // files are without it.
    CancelToken cancel;
    Document doc = Document::open(std::filesystem::path(OCAM_FIXTURE_DIR) / "shaft_project.ocam");
    const Setup& setup = doc.project().setups.front();
    const auto thread = std::find_if(setup.operations.begin(), setup.operations.end(),
                                     [](const Operation& o) { return o.type == "turn_thread"; });
    REQUIRE(thread != setup.operations.end());
    const Uuid threadId = thread->id;
    const int fixture = thread->parameters.at("spindle_rpm").get<int>();
    CHECK(earlierSpindleSpeeds(doc, cancel).empty()); // every one has it
    test::edit(doc).modify("As an earlier version saved it", [&](Project& p) {
        p.findOperation(threadId)->parameters.erase("spindle_rpm");
    });
    const std::vector<EarlierSpindleSpeed> speeds = earlierSpindleSpeeds(doc, cancel);
    REQUIRE(speeds.size() == 1);
    CHECK(speeds.front().operationId == threadId);
    CHECK(speeds.front().rpm == fixture);
    CHECK(speeds.front().diameter > 0.0);
    // Written even while unset: the saved operation has its (default) Spindle speed.
    const Json file = toJson(doc.project());
    bool written = false;
    for (const Json& op : file.at("setups").at(0).at("operations")) {
        if (op.at("id").get<std::string>() == threadId.toString()) {
            written = op.at("parameters").at("spindle_rpm") == Json(0);
        }
    }
    CHECK(written);
}

TEST_CASE("a constant rpm's cutting speed is shown at the thread's major or the stock's diameter",
          "[document][lathe][turning]") {
    // #291: threading at its major diameter (the part's at the thread start while it is 0), other
    // turning at the stock's diameter, as earlierSpindleSpeeds takes it.
    CancelToken cancel;
    Document doc = Document::open(std::filesystem::path(OCAM_FIXTURE_DIR) / "shaft_project.ocam");
    const Setup& setup = doc.project().setups.front();
    const auto find = [&](const char* type) {
        const auto it = std::find_if(setup.operations.begin(), setup.operations.end(),
                                     [&](const Operation& o) { return o.type == type; });
        REQUIRE(it != setup.operations.end());
        return it->id;
    };
    const Uuid threadId = find("turn_thread");
    const Uuid faceId = find("turn_face");
    const auto diameter = [&](const Uuid& id) {
        const Setup* owner = nullptr;
        const Operation* op = doc.project().findOperation(id, &owner);
        return constantRpmDiameter(doc, *owner, *op, cancel);
    };
    const LatheGeometry lg = latheGeometry(doc, setup, cancel);
    geom2d::Aabb2 sb;
    for (const auto& r : lg.stock) {
        sb.extend(r.bounds());
    }
    CHECK_THAT(diameter(faceId), WithinRel(2.0 * sb.max.y(), 1e-12));
    // The thread's own major diameter, or the part's where it starts.
    const double fromPart = diameter(threadId);
    CHECK(fromPart > 0.0);
    CHECK(fromPart <= 2.0 * sb.max.y() + 1e-9);
    test::edit(doc).modify("Major diameter", [&](Project& p) {
        p.findOperation(threadId)->parameters["major_diameter"] = 24.0;
    });
    CHECK_THAT(diameter(threadId), WithinRel(24.0, 1e-12));
}
