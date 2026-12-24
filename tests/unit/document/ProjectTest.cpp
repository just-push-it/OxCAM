// SPDX-FileCopyrightText: OxCAM contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#include "TestProject.hpp"

#include <ocam/document/Formulas.hpp>
#include <ocam/document/Generate.hpp>
#include <ocam/document/PostSetup.hpp>
#include <ocam/document/ProjectIo.hpp>
#include <ocam/document/Stock.hpp>
#include <ocam/foundation/Error.hpp>

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>
#include <catch2/matchers/catch_matchers_floating_point.hpp>
#include <catch2/matchers/catch_matchers_string.hpp>
#include <fmt/format.h>

#include <algorithm>
#include <cmath>
#include <filesystem>
#include <map>
#include <numbers>

using namespace ocam;
using namespace ocam::document;
using Catch::Matchers::ContainsSubstring;
using Catch::Matchers::WithinAbs;
using Catch::Matchers::WithinRel;

namespace {

/// A stock position moved from centred along each WCS axis (Base X, Y, Z of earlier files).
std::array<StockPosition, 3> centred(const Vec3& shift) {
    return {StockPosition{StockSide::Centre, shift.x()},
            StockPosition{StockSide::Centre, shift.y()},
            StockPosition{StockSide::Centre, shift.z()}};
}

} // namespace

TEST_CASE("frames normalize and transform", "[document][frame]") {
    const Frame f{{10, 0, 5}, {2, 0, 0.5}, {0, 0, 3}};
    const Frame n = f.normalized();
    CHECK((n.xAxis - Vec3::UnitX()).norm() < 1e-12);
    CHECK((n.zAxis - Vec3::UnitZ()).norm() < 1e-12);
    CHECK((n.yAxis() - Vec3::UnitY()).norm() < 1e-12);
    CHECK(((f.toParent() * Vec3(1, 2, 3)) - Vec3(11, 2, 8)).norm() < 1e-12);

    const Frame rotated{{0, 0, 0}, {0, 1, 0}, {0, 0, 1}}; // 90 degrees about Z
    CHECK(((rotated.toParent() * Vec3(1, 0, 0)) - Vec3(0, 1, 0)).norm() < 1e-12);

    CHECK_THROWS_AS((Frame{{0, 0, 0}, {0, 0, 1}, {0, 0, 1}}.normalized()), Error);
    CHECK_THROWS_AS((Frame{{0, 0, 0}, {1, 0, 0}, {0, 0, 0}}.normalized()), Error);
}

TEST_CASE("work offset names", "[document]") {
    CHECK(workOffsetName(1) == "G54");
    CHECK(workOffsetName(6) == "G59");
    CHECK(workOffsetName(7) == "G54.1 P1");
}

TEST_CASE("project validation finds dangling references", "[document][project]") {
    Project p = testing::sampleProject();
    CHECK(p.validate().empty());

    Project broken = p;
    broken.setups[0].modelId = Uuid::generate();
    broken.setups[0].operations[0].toolId = Uuid::generate();
    broken.setups[0].operations[1].presetId = Uuid::generate();
    broken.setups[1].stock.sourceSetup = broken.setups[1].id; // self reference
    broken.setups[0].workOffset = 0;
    broken.setups.push_back(broken.setups[0]); // duplicate ids
    CHECK(broken.validate().size() >= 6);

    Project badStock = p;
    badStock.setups[0].stock.kind = StockKind::Box;
    badStock.setups[0].stock.size = StockSize::Fixed;
    badStock.setups[0].stock.boxCorners = {Vec3(0, 0, 0), Vec3(10, 0, 10)};
    CHECK(badStock.validate().size() == 1);
    badStock.setups[0].stock.kind = StockKind::Tube;
    badStock.setups[0].stock.diameter = 40;
    badStock.setups[0].stock.length = 20;
    badStock.setups[0].stock.innerDiameter = 40; // no wall
    CHECK(badStock.validate().size() == 1);
    badStock.setups[0].stock.innerDiameter = 30;
    CHECK(badStock.validate().empty());
    badStock.setups[0].stock.kind = StockKind::Hex;
    CHECK(badStock.validate().empty());
    badStock.setups[0].stock.diameter = 0; // no size across flats
    CHECK(badStock.validate().size() == 1);
    badStock.setups[0].stock.diameter = 40;
    badStock.setups[0].stock.flats = 3;
    CHECK(badStock.validate().size() == 1);
}

TEST_CASE("fixtures: validation and round-trip", "[document][project][io]") {
    Project p = testing::sampleProject();
    ModelEntry vise;
    vise.name = "vise";
    vise.sha256 = sha256Hex("vise");
    p.models.push_back(vise);
    p.setups[0].fixtures = {vise.id};
    p.setups[0].fixtureClearance = 2.5;
    CHECK(p.validate().empty());

    const Json doc = toJson(p);
    CHECK(doc.at("setups").at(0).at("fixtures").size() == 1);
    CHECK_FALSE(doc.at("setups").at(1).contains("fixtures"));
    const Project back = projectFromJson(doc);
    CHECK(back == p);
    CHECK(back.setups[0].fixtures == std::vector<Uuid>{vise.id});
    CHECK(back.setups[0].fixtureClearance == 2.5);

    Project broken = p;
    broken.setups[0].fixtures.push_back(Uuid::generate());     // missing model
    broken.setups[0].fixtures.push_back(vise.id);              // twice
    broken.setups[0].fixtures.push_back(*p.setups[0].modelId); // its own part
    broken.setups[0].fixtureClearance = -1.0;
    CHECK(broken.validate().size() == 4);
}

TEST_CASE("setup placements: round-trip and older files", "[document][project][io]") {
    Project p = testing::sampleProject();
    SetupPlacement placement;
    placement.carrier = "C";
    placement.target = Vec3(0, 0, 50);
    placement.targetOn = "the centre of a face of 'zero-point plate'";
    placement.workPoint = Vec3(50, 30, 0);
    placement.workPointOn = "the centre of a face of the stock";
    placement.offset = Vec3(1, -2, 0.5);
    placement.rotation = Vec3(0, 0, 90);
    p.setups[0].placement = placement;
    SetupPlacement typed;
    typed.target = Vec3(10, 20, -30); // on the base, the WCS origin there, nothing snapped
    p.setups[1].placement = typed;
    // The older file's on_workholding is the workholding's mount datum.
    Json old = toJson(p);
    old["setups"][1]["placement"]["on_workholding"] = true;
    CHECK(projectFromJson(old).setups[1].placement->mountPoint == MountPoint::WorkholdingDatum);
    typed.mountPoint = MountPoint::StockBox; // seated on a face by a point of the stock's box
    typed.mountBox = {1, 2, 0};
    typed.seat = Vec3(0, 90, 0);
    p.setups[1].placement = typed;

    const Json doc = toJson(p);
    projectSchema().validate(doc, "project");
    const Json& first = doc.at("setups").at(0).at("placement");
    CHECK(first.at("carrier") == "C");
    CHECK(first.at("work_point").size() == 3);
    const Json& second = doc.at("setups").at(1).at("placement");
    CHECK_FALSE(second.contains("carrier"));
    CHECK_FALSE(second.contains("work_point"));
    CHECK_FALSE(second.contains("offset"));
    CHECK_FALSE(first.contains("mount_point"));
    CHECK_FALSE(first.contains("seat"));
    CHECK(second.at("mount_point") == "stock_box");
    CHECK(second.at("mount_box") == Json::array({1, 2, 0}));
    CHECK(second.at("seat").at(1) == 90.0);
    const Project back = projectFromJson(doc);
    CHECK(back == p);
    REQUIRE(back.setups[0].placement);
    CHECK(*back.setups[0].placement == placement);

    // Files without placements (all older ones) load without one: the default placement.
    const Json plain = toJson(testing::sampleProject());
    CHECK_FALSE(plain.at("setups").at(0).contains("placement"));
    CHECK_FALSE(projectFromJson(plain).setups[0].placement);

    // A carrier that is no machine axis is refused by the schema.
    Json bad = doc;
    bad.at("setups").at(0).at("placement")["carrier"] = "W";
    CHECK_THROWS_AS(projectSchema().validate(bad, "project"), Error);
}

TEST_CASE("project lookups", "[document][project]") {
    Project p = testing::sampleProject();
    const Uuid opId = p.setups[0].operations[1].id;
    const Setup* owner = nullptr;
    const Operation* op = std::as_const(p).findOperation(opId, &owner);
    REQUIRE(op != nullptr);
    CHECK(owner == &p.setups[0]);
    CHECK(p.findSetup(p.setups[1].id) == &p.setups[1]);
    CHECK(p.findModel(p.models[0].id) == &p.models[0]);
    CHECK(p.findOperation(Uuid::generate()) == nullptr);
}

TEST_CASE("operations move within and between setups", "[document][project]") {
    Project p = testing::sampleProject();
    Setup& first = p.setups[0];
    Setup& second = p.setups[1];
    REQUIRE(first.operations.size() == 2);
    REQUIRE(second.operations.size() == 1);
    const Uuid facing = first.operations[0].id;
    const Uuid pocket = first.operations[1].id;
    const Uuid drill = second.operations[0].id;
    auto ids = [](const Setup& s) {
        std::vector<Uuid> out;
        for (const auto& op : s.operations) {
            out.push_back(op.id);
        }
        return out;
    };

    // In front of itself or of its successor: no change.
    CHECK_FALSE(p.moveOperation(facing, first.id, 0));
    CHECK_FALSE(p.moveOperation(facing, first.id, 1));
    // Down past the pocket (index counted before the move).
    CHECK(p.moveOperation(facing, first.id, 2));
    CHECK(ids(first) == std::vector<Uuid>{pocket, facing});
    // Back up to the front.
    CHECK(p.moveOperation(facing, first.id, 0));
    CHECK(ids(first) == std::vector<Uuid>{facing, pocket});
    // To another setup, in front of its drill, then past the end (appends).
    CHECK(p.moveOperation(pocket, second.id, 0));
    CHECK(ids(first) == std::vector<Uuid>{facing});
    CHECK(ids(second) == std::vector<Uuid>{pocket, drill});
    CHECK(p.moveOperation(facing, second.id, 99));
    CHECK(first.operations.empty());
    CHECK(ids(second) == std::vector<Uuid>{pocket, drill, facing});
    // Unknown operation or setup.
    CHECK_FALSE(p.moveOperation(Uuid::generate(), second.id, 0));
    CHECK_FALSE(p.moveOperation(drill, Uuid::generate(), 0));
    CHECK(p.validate().empty());
}

TEST_CASE("project JSON round-trip is exact and deterministic", "[document][io]") {
    Project p = testing::sampleProject();
    // Operation heights and customized cutting values travel too.
    Operation& op = p.setups.front().operations.front();
    op.heights.retract = {HeightRef::StockTop, 3.5};
    op.heights.bottom = {HeightRef::Geometry, -0.25};
    op.heights.top = {HeightRef::Picked, 0.1,
                      ShapeRef{p.models.front().id, cad::SubShapeType::Edge, 3, {}}};
    op.presetOverrides.feedPerTooth = 0.07;
    op.presetOverrides.surfaceSpeed = 2500.0;
    // A contour's outline with its own side; the operation's side is not written.
    op.geometry = {ShapeRef{p.models.front().id, cad::SubShapeType::Edge, 4, {}},
                   ShapeRef{p.models.front().id, cad::SubShapeType::Face, 2, {}}};
    op.geometry.front().side = GeometrySide::Inside;
    // An open contour of two edges (DL-0109), on its right, reversed, run past its ends (#117).
    for (const int index : {5, 6}) {
        ShapeRef edge{p.models.front().id, cad::SubShapeType::Edge, index, {}};
        edge.contour = 1;
        edge.side = GeometrySide::Right;
        edge.reverse = true;
        edge.extendStart = 2.5;
        edge.extendEnd = 4.0;
        op.geometry.push_back(edge);
    }
    // The embedded tools keep their links and insert part numbers.
    REQUIRE_FALSE(p.tools.tools.empty());
    p.tools.tools.front().productUrl = "https://example.com/tools/em-6";
    p.tools.tools.front().insertPartNumber = "CCMT 09T304";
    p.tools.tools.front().insertUrl = "https://example.com/inserts/ccmt";
    const Json doc = toJson(p);
    CHECK(doc.at("format") == "oxcam.project");
    const Json& written = doc.at("setups").at(0).at("operations").at(0).at("geometry");
    CHECK(written.at(0).at("side") == "inside");
    CHECK_FALSE(written.at(1).contains("side"));
    CHECK_FALSE(written.at(0).contains("contour")); // written only when set
    CHECK_FALSE(written.at(0).contains("reverse"));
    CHECK(written.at(2).at("side") == "right");
    CHECK(written.at(2).at("contour") == 1);
    CHECK(written.at(2).at("reverse") == true);
    CHECK_FALSE(written.at(0).contains("extend_start"));
    CHECK(written.at(2).at("extend_start") == 2.5);
    CHECK(written.at(2).at("extend_end") == 4.0);
    const Project back = projectFromJson(doc);
    CHECK(back == p);
    CHECK(dumpJson(toJson(back)) == dumpJson(doc));
}

TEST_CASE("a hole operation is live as its tool is", "[document][project][live]") {
    Project p = testing::sampleProject();
    Operation& drill = p.setups[1].operations[0];
    REQUIRE(drill.type == "drill");
    tooling::Tool live = p.tools.tools[1];
    live.id = Uuid::generate();
    live.live = true;
    live.presets = {tooling::defaultPreset(live)};
    const tooling::Tool still = p.tools.tools[1]; // a copy: tools are added below
    REQUIRE_FALSE(still.live);

    // Taking a tool gives its first preset, and nothing of the operation's own (DL-0097).
    assignTool(drill, p.tools, live);
    CHECK(drill.toolId == live.id);
    CHECK(drill.presetId == live.presets.front().id);
    CHECK_FALSE(drill.parameters.contains("live_tool"));
    CHECK(liveDrive(drill, &live));
    CHECK_FALSE(liveDrive(drill, &still));
    CHECK_FALSE(liveDrive(drill, nullptr));
    p.tools.tools.push_back(live);
    CHECK(liveDrive(p, drill));
    // Milling always turns its tool, turning never.
    const Operation& pocket = p.setups[0].operations[1];
    CHECK(liveDrive(pocket, &still));
    Operation turn = pocket;
    turn.type = "turn_face";
    CHECK_FALSE(liveDrive(turn, &live));
    // What a tool is: a hole tool as it says, a milling cutter always live, a turning tool never.
    tooling::Tool mill = p.tools.tools[0];
    mill.live = false;
    CHECK(tooling::isLive(mill));
    CHECK_FALSE(tooling::liveIsChosen(mill.type));
    CHECK(tooling::liveIsChosen(still.type));
    CHECK_FALSE(tooling::isLive(tooling::makeDefaultTool(tooling::ToolType::TurningInsert, 9)));
}

TEST_CASE("older files' own Live tool goes, said where it changes what turns",
          "[document][io][live]") {
    for (const int version : {1, 2, 3}) {
        CAPTURE(version);
        Project p = testing::sampleProject();
        p.setups[1].machine = "generic-lathe-live";
        tooling::Tool live = p.tools.tools[1];
        live.id = Uuid::generate();
        live.number = 7;
        live.name = "Live drill";
        live.live = true;
        p.tools.tools.push_back(live);
        std::vector<Operation>& ops = p.setups[1].operations;
        Operation base = ops.at(0);
        ops.clear();
        // Static tool: chose live by "drive", by "live_tool", chose static, said nothing.
        // Live tool: chose live, said nothing.
        const auto add = [&](const char* name, const tooling::Tool& tool) {
            Operation op = base;
            op.id = Uuid::generate();
            op.name = name;
            op.toolId = tool.id;
            ops.push_back(op);
        };
        add("Drive live", p.tools.tools[1]);
        add("Own live", p.tools.tools[1]);
        add("Own static", p.tools.tools[1]);
        add("Unset", p.tools.tools[1]);
        add("Live agrees", live);
        add("Live unset", live);
        Json doc = toJson(p);
        doc["version"] = std::min(version, kProjectVersion);
        Json& saved = doc.at("setups").at(1).at("operations");
        saved.at(0)["parameters"]["drive"] = "live";
        saved.at(1)["parameters"]["live_tool"] = true;
        saved.at(2)["parameters"]["live_tool"] = false;
        saved.at(4)["parameters"]["live_tool"] = true;
        std::vector<std::string> notes;
        const Project back = projectFromJson(doc, "project.json", &notes);
        for (const Operation& op : back.setups[1].operations) {
            CHECK_FALSE(op.parameters.contains("drive"));
            CHECK_FALSE(op.parameters.contains("live_tool"));
        }
        // Said once each where what turns changes; the agreeing ones go quietly.
        const auto noted = [&](std::string_view name) {
            return std::count_if(notes.begin(), notes.end(), [&](const std::string& n) {
                return n.find(fmt::format("Operation '{}'", name)) != std::string::npos;
            });
        };
        // Only a choice the file saved: "Live unset" saved none, as a file written now does.
        CHECK(notes.size() == 2);
        CHECK(noted("Drive live") == 1);
        CHECK(noted("Own live") == 1);
        CHECK(noted("Live unset") == 0);
        // Saved and opened again: nothing to say.
        std::vector<std::string> again;
        (void)projectFromJson(toJson(back), "project.json", &again);
        CHECK(again.empty());
        REQUIRE_FALSE(notes.empty());
        CHECK_THAT(notes.front(), ContainsSubstring("Live or static is now set on the tool only"));
        CHECK_THAT(notes.front(), ContainsSubstring("T2"));
        // On a mill it meant nothing: no note.
        doc.at("setups").at(1)["machine"] = "generic-3axis";
        notes.clear();
        (void)projectFromJson(doc, "project.json", &notes);
        CHECK(notes.empty());
    }
}

TEST_CASE("older files' step parameters become preset overrides", "[document][io]") {
    Project p = testing::sampleProject();
    Json doc = toJson(p);
    // The first operation's tool is the 10 mm end mill: a stepover ratio becomes a width.
    Json& ops = doc.at("setups").at(0).at("operations");
    ops.at(0)["parameters"]["step_down"] = 4.0;
    ops.at(0)["parameters"]["stepover_ratio"] = 0.5;
    ops.at(1)["parameters"]["step_down"] = 0.0; // "one level": the preset decides now
    ops.at(1)["parameters"]["stepover"] = 1.5;
    ops.at(1)["preset_overrides"] = Json{{"radial_depth", 2.5}}; // set already: kept
    const Project back = projectFromJson(doc);
    const auto& first = back.setups.front().operations;
    CHECK(first.at(0).presetOverrides.axialDepth == 4.0);
    CHECK(first.at(0).presetOverrides.radialDepth == 5.0);
    CHECK_FALSE(first.at(1).presetOverrides.axialDepth.has_value());
    CHECK(first.at(1).presetOverrides.radialDepth == 2.5);
    for (const Operation& op : first) {
        CHECK_FALSE(op.parameters.contains("step_down"));
        CHECK_FALSE(op.parameters.contains("stepover_ratio"));
        CHECK_FALSE(op.parameters.contains("stepover"));
    }
}

TEST_CASE("older files' 2D operations keep their step downs", "[document][io]") {
    // Facing and 2D pockets (the sample's first two operations) step down only when asked now:
    // a file written since says so either way; an older one stepped down, and still does.
    Project p = testing::sampleProject();
    p.setups.front().operations.at(1).parameters["multiple_step_downs"] = true;
    Json doc = toJson(p);
    Json& ops = doc.at("setups").at(0).at("operations");
    CHECK(ops.at(0).at("parameters").at("multiple_step_downs") == false); // unset: written off
    CHECK(ops.at(1).at("parameters").at("multiple_step_downs") == true);
    const Project back = projectFromJson(doc);
    CHECK(back == p); // off as written is unset again
    for (Json& op : ops) {
        op.at("parameters").erase("multiple_step_downs");
    }
    const Project older = projectFromJson(doc);
    for (const Operation& op : older.setups.front().operations) {
        CHECK(op.parameters.at("multiple_step_downs") == true);
    }
    // Operations without the option (drilling) are left alone.
    const Operation& drill = older.setups.at(1).operations.front();
    CHECK(drill.type == "drill");
    CHECK_FALSE(drill.parameters.contains("multiple_step_downs"));
}

TEST_CASE("older files' plunge feed shares become feed rates", "[document][io]") {
    Project p = testing::sampleProject();
    Json doc = toJson(p);
    // The facing operation's preset: 5000 mm/s on a 10 mm, 3-flute end mill at 0.05 mm/tooth;
    // the operation itself runs at 0.1 mm/tooth.
    Json& ops = doc.at("setups").at(0).at("operations");
    ops.at(0)["preset_overrides"] = Json{{"feed_per_tooth", 0.1}, {"plunge_feed_factor", 0.25}};
    const Project back = projectFromJson(doc);
    const double n = 5000.0 / (kPi * 10.0);
    CHECK_THAT(*back.setups[0].operations[0].presetOverrides.plungeFeed,
               WithinAbs(0.25 * 0.1 * 3 * n, 1e-9));
    // Saved again, the feed rate is what is kept.
    CHECK(toJson(back)
              .at("setups")
              .at(0)
              .at("operations")
              .at(0)
              .at("preset_overrides")
              .contains("plunge_feed"));
}

TEST_CASE("older files keep the lead feed their turning had", "[document][io]") {
    Project p = testing::sampleProject();
    tooling::Tool insert = tooling::makeDefaultTool(tooling::ToolType::TurningInsert, 9);
    insert.presets.front().feedPerTooth = 0.25;
    p.tools.tools.push_back(insert);
    const auto add = [&](PresetOverrides po) {
        Operation op;
        op.name = "Finish";
        op.type = "turn_finish";
        op.toolId = insert.id;
        op.presetId = insert.presets.front().id;
        op.presetOverrides = po;
        p.setups[0].operations.push_back(op);
    };
    PresetOverrides own;
    own.feedPerTooth = 0.3;
    add(own);
    add({});
    const std::size_t first = p.setups[0].operations.size() - 2;
    Json doc = toJson(p);
    Json& presetJson = doc.at("tools").at("tools").back().at("presets").at(0);

    SECTION("a file from before it had its own feed led at the feed") {
        presetJson.erase("lead_feed_per_rev");
        const Project back = projectFromJson(doc);
        CHECK_THAT(back.tools.tools.back().presets[0].leadFeedPerRev, WithinAbs(0.25, 1e-12));
        CHECK_THAT(*back.setups[0].operations[first].presetOverrides.leadFeedPerRev,
                   WithinAbs(0.3, 1e-12));
        CHECK_FALSE(back.setups[0].operations[first + 1].presetOverrides.leadFeedPerRev);
    }
    SECTION("a file with it keeps it, 0 included") {
        presetJson["lead_feed_per_rev"] = 0.0;
        doc.at("setups").at(0).at("operations").at(first + 1)["preset_overrides"] =
            Json{{"lead_feed_per_rev", 0.0}};
        const Project back = projectFromJson(doc);
        CHECK(back.tools.tools.back().presets[0].leadFeedPerRev == 0.0);
        CHECK_FALSE(back.setups[0].operations[first].presetOverrides.leadFeedPerRev);
        CHECK(*back.setups[0].operations[first + 1].presetOverrides.leadFeedPerRev == 0.0);
    }
}

TEST_CASE("older files keep the end feed their part-offs had", "[document][io]") {
    Project p = testing::sampleProject();
    tooling::Tool parting = tooling::makeDefaultTool(tooling::ToolType::PartingInsert, 9);
    parting.insert.width = 3.0;
    parting.presets.front().feedPerTooth = 0.06;
    p.tools.tools.push_back(parting);
    const auto add = [&](PresetOverrides po) {
        Operation op;
        op.name = "Part off";
        op.type = "turn_partoff";
        op.toolId = parting.id;
        op.presetId = parting.presets.front().id;
        op.presetOverrides = po;
        p.setups[0].operations.push_back(op);
    };
    PresetOverrides own;
    own.feedPerTooth = 0.08;
    add(own);
    add({});
    const std::size_t first = p.setups[0].operations.size() - 2;
    Json doc = toJson(p);
    const auto partingPreset = [](Json& d) -> Json& {
        return d.at("tools").at("tools").back().at("presets").at(0);
    };

    SECTION("a file from before it had its own feed ran at half") {
        partingPreset(doc).erase("part_off_end_feed");
        const Project back = projectFromJson(doc);
        CHECK_THAT(back.tools.tools.back().presets[0].partOffEndFeed, WithinAbs(0.03, 1e-12));
        CHECK_THAT(*back.setups[0].operations[first].presetOverrides.partOffEndFeed,
                   WithinAbs(0.04, 1e-12));
        CHECK_FALSE(back.setups[0].operations[first + 1].presetOverrides.partOffEndFeed);
    }
    SECTION("a file with it keeps it, 0 included") {
        partingPreset(doc)["part_off_end_feed"] = 0.0;
        doc.at("setups").at(0).at("operations").at(first + 1)["preset_overrides"] =
            Json{{"part_off_end_feed", 0.0}};
        const Project back = projectFromJson(doc);
        CHECK(back.tools.tools.back().presets[0].partOffEndFeed == 0.0);
        CHECK_FALSE(back.setups[0].operations[first].presetOverrides.partOffEndFeed);
        CHECK(*back.setups[0].operations[first + 1].presetOverrides.partOffEndFeed == 0.0);
    }
}

TEST_CASE("older files keep the ramp and plunge feeds their operations had", "[document][io]") {
    Project p = testing::sampleProject();
    Json doc = toJson(p);
    // As saved before ramps had their own feed and plunges were a share: the facing
    // operation's preset plunged at 0.4 of the feed and ramped at the feed; the operation runs at
    // 0.1 mm/tooth instead of the preset's 0.05. The pocket keeps the preset's feeds.
    for (Json& t : doc.at("tools").at("tools")) {
        for (Json& pj : t.at("presets")) {
            pj.erase("ramp_feed");
            pj.erase("lead_feed");
            pj.erase("link_feed");
            pj.erase("plunge_feed");
            pj["plunge_feed_factor"] = 0.4;
        }
    }
    Json& ops = doc.at("setups").at(0).at("operations");
    ops.at(0)["preset_overrides"] = Json{{"feed_per_tooth", 0.1}};
    const Project back = projectFromJson(doc);
    const double n = 5000.0 / (kPi * 10.0);
    const double presetFeed = 0.05 * 3 * n;
    const tooling::CuttingPreset& preset = back.tools.tools.front().presets.front();
    CHECK_THAT(preset.rampFeed, WithinAbs(presetFeed, 1e-9));
    CHECK_THAT(preset.leadFeed, WithinAbs(presetFeed, 1e-9));
    // No link feed is made up for them (#331): 0, and 3D roughing refuses until it is set.
    CHECK(preset.linkFeed == 0.0);
    CHECK_THAT(preset.plungeFeed, WithinAbs(0.4 * presetFeed, 1e-9));
    const PresetOverrides& own = back.setups[0].operations[0].presetOverrides;
    CHECK_THAT(*own.rampFeed, WithinAbs(0.1 * 3 * n, 1e-9));
    CHECK_THAT(*own.leadFeed, WithinAbs(0.1 * 3 * n, 1e-9));
    CHECK_FALSE(own.linkFeed.has_value());
    CHECK_THAT(*own.plungeFeed, WithinAbs(0.4 * 0.1 * 3 * n, 1e-9));
    const PresetOverrides& pocket = back.setups[0].operations[1].presetOverrides;
    CHECK_FALSE(pocket.rampFeed.has_value());
    CHECK_FALSE(pocket.leadFeed.has_value());
    CHECK_FALSE(pocket.linkFeed.has_value());
    CHECK_FALSE(pocket.plungeFeed.has_value());
}

TEST_CASE("a link feed of 0 saves and opens again", "[document][io]") {
    // Zero means zero (ADR-0004): it is kept, and generation refuses it, naming the link feed.
    Project p = testing::sampleProject();
    p.tools.tools.front().presets.front().linkFeed = 0.0;
    p.setups[0].operations[0].presetOverrides.linkFeed = 0.0;
    const Project back = projectFromJson(toJson(p));
    CHECK(back.tools.tools.front().presets.front().linkFeed == 0.0);
    REQUIRE(back.setups[0].operations[0].presetOverrides.linkFeed.has_value());
    CHECK(*back.setups[0].operations[0].presetOverrides.linkFeed == 0.0);
}

TEST_CASE("the trial roughing types load as 3D roughing", "[document][io]") {
    const Json doc = toJson(testing::sampleProject());
    {
        Json d = doc;
        Json& ops = d.at("setups").at(0).at("operations");
        REQUIRE(ops.size() >= 2);
        ops.at(0)["type"] = "zlevel_fronts";
        ops.at(1)["type"] = "zlevel_medial";
        ops.at(1)["parameters"]["open_areas"] = "medial";
        const Project back = projectFromJson(d);
        const auto& first = back.setups.front().operations;
        CHECK(first.at(0).type == "zlevel_rough");
        CHECK(first.at(1).type == "zlevel_rough");
        // The medial circles gave way to constant engagement (DL-0093): their choice goes.
        CHECK_FALSE(first.at(1).parameters.contains("open_areas"));
    }
    {
        // The traced clearing's "clearing" choice goes; other operations are untouched.
        Json d = doc;
        Json& ops = d.at("setups").at(0).at("operations");
        const std::string otherType = ops.at(1).at("type").get<std::string>();
        ops.at(0)["type"] = "zlevel_rough";
        ops.at(0)["parameters"]["clearing"] = "offset";
        ops.at(0)["parameters"]["clearing_method"] = "traced";
        ops.at(0)["parameters"]["link_lift"] = 0.1;
        const Project back = projectFromJson(d);
        const auto& first = back.setups.front().operations;
        CHECK(first.at(0).type == "zlevel_rough");
        CHECK_FALSE(first.at(0).parameters.contains("clearing"));
        CHECK_FALSE(first.at(0).parameters.contains("clearing_method"));
        CHECK_FALSE(first.at(0).parameters.contains("link_lift"));
        CHECK(first.at(1).type == otherType);
    }
}

TEST_CASE("3D roughing's engagement opens as a Load limit", "[document][io]") {
    // The width is stored (#440): a saved angle becomes its width on the tool, a 0 is unset (the
    // preset's radial depth), and a radial depth set on the operation becomes its Load limit.
    Project p = testing::sampleProject();
    Operation& op = p.setups.front().operations.front();
    op.type = "zlevel_rough";
    const tooling::Tool* tool = p.tools.findTool(*op.toolId);
    REQUIRE(tool != nullptr);
    const double r = 0.5 * tool->mill.diameter;
    const auto opened = [&](const Json& params, std::optional<double> radialDepth = {}) {
        Project q = p;
        q.setups.front().operations.front().parameters = params;
        q.setups.front().operations.front().presetOverrides.radialDepth = radialDepth;
        return projectFromJson(toJson(q)).setups.front().operations.front();
    };
    {
        const Operation back = opened(Json{{"max_engagement", 40.0}});
        CHECK_FALSE(back.parameters.contains("max_engagement"));
        CHECK_THAT(back.parameters.at("load_limit").get<double>(),
                   WithinRel(r * (1.0 - std::cos(40.0 * std::numbers::pi / 180.0)), 1e-12));
    }
    {
        const Operation back = opened(Json{{"max_engagement", 0.0}, {"load_limit", 0.0}});
        CHECK_FALSE(back.parameters.contains("max_engagement"));
        CHECK_FALSE(back.parameters.contains("load_limit"));
    }
    {
        const Operation back = opened(Json::object(), 0.4 * r);
        CHECK_FALSE(back.presetOverrides.radialDepth.has_value());
        CHECK_THAT(back.parameters.at("load_limit").get<double>(), WithinRel(0.4 * r, 1e-12));
    }
    {
        // A Load limit saved since then opens as it is.
        const Operation back = opened(Json{{"load_limit", 1.25}});
        CHECK(back.parameters.at("load_limit").get<double>() == 1.25);
    }
    {
        // A radial depth's formula goes onto the Load limit, at most the tool's diameter as the
        // stepover was.
        Project q = p;
        q.setups.front().operations.front().presetOverrides.radialDepth = 0.4 * r;
        q.setups.front().operations.front().formulas["radial_depth"] = "#tool_diameter * 0.4";
        const Operation back = projectFromJson(toJson(q)).setups.front().operations.front();
        CHECK(back.formulas.at("load_limit") == "min(#tool_diameter * 0.4, #tool_diameter)");
        CHECK_FALSE(back.formulas.contains("radial_depth"));
    }
    {
        // An older roughing type is 3D roughing by then.
        Json doc = toJson(p);
        Json& o = doc.at("setups").at(0).at("operations").at(0);
        o["type"] = "zlevel_medial";
        o["parameters"] = Json{{"max_engagement", 40.0}};
        const Operation back = projectFromJson(doc).setups.front().operations.front();
        CHECK(back.type == "zlevel_rough");
        CHECK_FALSE(back.parameters.contains("max_engagement"));
        CHECK(back.parameters.contains("load_limit"));
    }
    {
        // Formulas read #max_engagement and #load_limit as the editors show them.
        const Operation back = opened(Json{{"max_engagement", 40.0}});
        std::map<std::string, double> values;
        for (const tooling::FormulaVariable& v : operationVariables(p, back)) {
            if (v.value) {
                values[v.name] = *v.value;
            }
        }
        CHECK_THAT(values.at("max_engagement"), WithinAbs(40.0, 1e-9));
        CHECK_THAT(values.at("load_limit"), // the sample project shows inches
                   WithinRel(r * (1.0 - std::cos(40.0 * std::numbers::pi / 180.0)) / 25.4, 1e-9));
    }
}

TEST_CASE("older files' tool multiples become lengths", "[document][io]") {
    Project p = testing::sampleProject();
    Operation& op = p.setups.front().operations.front();
    const tooling::Tool* tool = p.tools.findTool(*op.toolId);
    REQUIRE(tool != nullptr);
    const double d = tool->mill.diameter;
    Json doc = toJson(p);
    Json& params = doc.at("setups").at(0).at("operations").at(0)["parameters"];
    params["helix_radius_ratio"] = 0.5; // of the radius
    params["lead_radius_ratio"] = 0.25;
    params["peck_ratio"] = 2.0;
    params["pitch_ratio"] = 0.4;
    const Project back = projectFromJson(doc);
    const Json& values = back.setups.front().operations.front().parameters;
    CHECK_THAT(values.at("helix_radius").get<double>(), WithinRel(0.25 * d, 1e-12));
    CHECK_THAT(values.at("lead_radius").get<double>(), WithinRel(0.25 * d, 1e-12));
    CHECK_THAT(values.at("peck_depth").get<double>(), WithinRel(2.0 * d, 1e-12));
    CHECK_THAT(values.at("plunge_spacing").get<double>(), WithinRel(0.4 * d, 1e-12));
    CHECK_FALSE(values.contains("helix_radius_ratio"));
    CHECK_FALSE(values.contains("peck_ratio"));
}

TEST_CASE("older contours' and chamfers' side goes onto their outlines", "[document][io]") {
    Project p = testing::sampleProject();
    Operation& op = p.setups.front().operations.front();
    op.type = "chamfer2d";
    op.geometry = {ShapeRef{p.models.front().id, cad::SubShapeType::Edge, 4, {}},
                   ShapeRef{p.models.front().id, cad::SubShapeType::Edge, 5, {}}};
    op.geometry.back().side = GeometrySide::Outside; // its own side stays
    Json doc = toJson(p);
    doc.at("setups").at(0).at("operations").at(0)["parameters"] = Json{{"side", "inside"}};
    const Project loaded = projectFromJson(doc);
    const Operation& back = loaded.setups.front().operations.front();
    CHECK_FALSE(back.parameters.contains("side"));
    CHECK(back.geometry.at(0).side == GeometrySide::Inside);
    CHECK(back.geometry.at(1).side == GeometrySide::Outside);
    // Contours the same way.
    doc.at("setups").at(0).at("operations").at(0)["type"] = "contour2d";
    const Project contour = projectFromJson(doc);
    const Operation& c = contour.setups.front().operations.front();
    CHECK_FALSE(c.parameters.contains("side"));
    CHECK(c.geometry.at(0).side == GeometrySide::Inside);
}

TEST_CASE("invalid project documents are rejected", "[document][io]") {
    const Json good = toJson(testing::sampleProject());
    auto codeOf = [](Json d) {
        try {
            (void)projectFromJson(std::move(d));
        } catch (const Error& e) {
            return e.code();
        }
        return ErrorCode::Internal;
    };
    CHECK(codeOf(good) == ErrorCode::Internal);

    Json noSetups = good;
    noSetups.erase("setups");
    CHECK(codeOf(noSetups) == ErrorCode::Parse);

    Json badStock = good;
    badStock["setups"][0]["stock"]["kind"] = "sphere";
    CHECK(codeOf(badStock) == ErrorCode::Parse);

    Json badTools = good;
    badTools["tools"]["tools"][0]["type"] = "spork";
    CHECK(codeOf(badTools) == ErrorCode::Parse);

    Json badHash = good;
    badHash["models"][0]["sha256"] = "1234";
    CHECK(codeOf(badHash) == ErrorCode::Parse);

    Json future = good;
    future["version"] = kProjectVersion + 1;
    CHECK(future.at("version") == 12);
    CHECK(codeOf(future) == ErrorCode::Unsupported);

    // A build that reads up to version 3 (0.4.0) refuses a file of this one as newer, before
    // its schema sees the fields added since (issue #344).
    FormatSpec v3 = projectFormat();
    v3.currentVersion = 3;
    v3.migrations.erase(3);
    Json saved = good;
    try {
        (void)v3.upgrade(saved, "project.json");
        FAIL("a file of this version was read as version 3");
    } catch (const Error& e) {
        CHECK(e.code() == ErrorCode::Unsupported);
        CHECK_THAT(e.what(), ContainsSubstring(fmt::format(
                                 "version {} is newer than this build supports", kProjectVersion)));
    }
}

TEST_CASE("archive round-trip and integrity checks", "[document][io]") {
    ArchiveContents in;
    in.projectJson = R"({"hello": "world"})";
    const std::string step = "ISO-10303-21; pretend STEP content";
    in.models.emplace(sha256Hex(step), step);

    const std::string bytes = writeArchive(in);
    const ArchiveContents out = readArchive(bytes, "test.ocam");
    CHECK(out.projectJson == in.projectJson);
    CHECK(out.models == in.models);

    CHECK_THROWS_AS(readArchive("definitely not a zip", "x.ocam"), Error);

    ArchiveContents tampered;
    tampered.projectJson = "{}";
    tampered.models.emplace(std::string(64, 'a'), step); // name does not match content
    CHECK_THROWS_AS(readArchive(writeArchive(tampered), "t.ocam"), Error);
}

TEST_CASE("stock resolution", "[document][stock]") {
    Project p = testing::sampleProject();
    const geom3d::Aabb3 modelBox{Vec3(0, 0, 0), Vec3(100, 60, 30)};
    const ModelBoundsFn bounds = [&](const Uuid&, const Mat3& axes) {
        geom3d::Aabb3 b;
        for (int i = 0; i < 8; ++i) {
            b.extend(axes.transpose() * Vec3((i & 1) ? modelBox.max.x() : modelBox.min.x(),
                                             (i & 2) ? modelBox.max.y() : modelBox.min.y(),
                                             (i & 4) ? modelBox.max.z() : modelBox.min.z()));
        }
        return std::optional(b);
    };

    p.setups[0].stock = Stock{};
    p.setups[0].stock.offsetSide = 2.0;
    p.setups[0].stock.offsetTop = 1.5;
    p.setups[0].stock.offsetBottom = 0.5;
    const auto offset = resolveStock(p, p.setups[0], bounds);
    REQUIRE(offset.has_value());
    CHECK((offset->box.min - Vec3(-2, -2, -0.5)).norm() < 1e-12);
    CHECK((offset->box.max - Vec3(102, 62, 31.5)).norm() < 1e-12);

    // Setup 2 takes its stock from setup 1.
    const auto chained = resolveStock(p, p.setups[1], bounds);
    REQUIRE(chained.has_value());
    CHECK(*chained == *offset);

    // Sizes rounded up to a multiple of 25: the extra on both sides in X and Y, on top in Z.
    p.setups[0].stock.roundTo = 25.0;
    const auto rounded = resolveStock(p, p.setups[0], bounds);
    REQUIRE(rounded.has_value());
    CHECK((rounded->box.min - Vec3(-12.5, -7.5, -0.5)).norm() < 1e-9);
    CHECK((rounded->box.max - Vec3(112.5, 67.5, 49.5)).norm() < 1e-9);
    p.setups[0].stock.roundTo = 0.0;

    // Offsets follow the WCS: with the tool axis along project -Z the top offset goes below.
    const Frame wcs = p.setups[0].wcs;
    p.setups[0].wcs.zAxis = -Vec3::UnitZ();
    p.setups[0].wcs.xAxis = Vec3::UnitX();
    const auto flipped = resolveStock(p, p.setups[0], bounds);
    REQUIRE(flipped.has_value());
    CHECK((flipped->bounds().min - Vec3(-2, -2, -1.5)).norm() < 1e-9);
    CHECK((flipped->bounds().max - Vec3(102, 62, 30.5)).norm() < 1e-9);
    p.setups[0].wcs = wcs;

    // A cylinder of an earlier file, placed in the project frame.
    Stock cyl;
    cyl.kind = StockKind::Cylinder;
    cyl.size = StockSize::Fixed;
    cyl.cylinderPlacement = {Vec3(0, 0, 0), Vec3(1, 0, 0)};
    cyl.diameter = 40;
    cyl.length = 120;
    p.setups[0].stock = cyl;
    const auto c = resolveStock(p, p.setups[0], bounds);
    REQUIRE(c.has_value());
    CHECK(c->kind == StockShape::Kind::Cylinder);
    CHECK((c->bounds().min - Vec3(0, -20, -20)).norm() < 1e-12);
    CHECK((c->bounds().max - Vec3(120, 20, 20)).norm() < 1e-12);

    const ModelBoundsFn none = [](const Uuid&, const Mat3&) {
        return std::optional<geom3d::Aabb3>();
    };
    p.setups[0].stock = Stock{};
    CHECK_FALSE(resolveStock(p, p.setups[0], none).has_value());
}

TEST_CASE("stock from a model: resolution, validation and round-trip", "[document][stock][io]") {
    Project p = testing::sampleProject();
    ModelEntry casting;
    casting.name = "casting";
    casting.sha256 = sha256Hex("casting");
    casting.placement = Frame{{-5, -5, 2}, {0, 1, 0}, {0, 0, 1}};
    p.models.push_back(casting);
    // Both setups take the casting: the first directly, the second (from the first) carries on.
    Stock st;
    st.kind = StockKind::Model;
    st.model = casting.id;
    p.setups[0].stock = st;
    CHECK(p.validate().empty());
    CHECK(isStockModel(p, casting.id));
    CHECK_FALSE(isStockModel(p, p.models[0].id));

    const geom3d::Aabb3 castingBox{Vec3(-5, -5, 2), Vec3(110, 70, 40)};
    const ModelBoundsFn bounds = [&](const Uuid& id, const Mat3&) {
        return id == casting.id ? std::optional(castingBox) : std::nullopt;
    };
    const auto shape = resolveStock(p, p.setups[0], bounds);
    REQUIRE(shape.has_value());
    CHECK(shape->kind == StockShape::Kind::Model);
    CHECK(shape->model == casting.id);
    CHECK(shape->bounds().min == castingBox.min);
    CHECK(shape->bounds().max == castingBox.max);
    const auto carried = resolveStock(p, p.setups[1], bounds);
    REQUIRE(carried.has_value());
    CHECK(*carried == *shape);
    // Another setup may use the same model as its stock.
    Project shared = p;
    shared.setups[1].stock = st;
    CHECK(shared.validate().empty());
    CHECK(resolveStock(shared, shared.setups[1], bounds) == shape);

    // Not the part, not a fixture, not missing.
    Project bad = p;
    bad.setups[0].modelId = casting.id;
    CHECK_FALSE(resolveStock(bad, bad.setups[0], bounds).has_value());
    REQUIRE(bad.validate().size() == 1);
    CHECK_THAT(bad.validate().front(), ContainsSubstring("cannot also be the part"));
    bad = p;
    bad.setups[0].fixtures.push_back(casting.id);
    CHECK_THAT(bad.validate().front(), ContainsSubstring("cannot also be a fixture"));
    bad = p;
    bad.setups[0].stock.model.reset();
    CHECK_FALSE(resolveStock(bad, bad.setups[0], bounds).has_value());
    CHECK_THAT(bad.validate().front(), ContainsSubstring("choose the model"));
    bad.setups[0].stock.model = Uuid::generate();
    CHECK_THAT(bad.validate().front(), ContainsSubstring("missing model"));

    // Saved and read back: the stock model and its placement.
    const Json j = toJson(p);
    CHECK(j.at("setups").at(0).at("stock") ==
          Json{{"shape", "model"}, {"model", casting.id.toString()}});
    const Project back = projectFromJson(j);
    CHECK(back.setups[0].stock == st);
    REQUIRE(back.findModel(casting.id));
    CHECK(back.findModel(casting.id)->placement == casting.placement);
    CHECK(j.at("version") == kProjectVersion);
}

TEST_CASE("stock shapes and sizes", "[document][stock]") {
    Project p = testing::sampleProject();
    Setup& setup = p.setups[0];
    setup.wcs = Frame{Vec3(7, -3, 2), Vec3::UnitX(), Vec3::UnitZ()}; // project axes
    const geom3d::Aabb3 modelBox{Vec3(0, 0, 0), Vec3(100, 60, 30)};  // centre (50, 30, 15)
    const ModelBoundsFn bounds = [&](const Uuid&, const Mat3& axes) {
        geom3d::Aabb3 b;
        for (int i = 0; i < 8; ++i) {
            b.extend(axes.transpose() * Vec3((i & 1) ? modelBox.max.x() : modelBox.min.x(),
                                             (i & 2) ? modelBox.max.y() : modelBox.min.y(),
                                             (i & 4) ? modelBox.max.z() : modelBox.min.z()));
        }
        return std::optional(b);
    };
    // The part's largest radius: 35 about any line (the line asked for is kept).
    Vec3 askedPoint = Vec3::Zero(), askedDirection = Vec3::Zero();
    const ModelRadiusFn radius = [&](const Uuid&, const Vec3& point, const Vec3& direction) {
        askedPoint = point;
        askedDirection = direction;
        return std::optional(35.0);
    };
    auto near = [](const Vec3& a, const Vec3& b) {
        return (a - b).norm() < 1e-9;
    };
    Stock& st = setup.stock;

    SECTION("box") {
        st = Stock{};
        st.size = StockSize::Part; // the part's box, nothing added
        auto b = resolveStock(p, setup, bounds, radius);
        REQUIRE(b);
        CHECK(near(b->box.min, modelBox.min));
        CHECK(near(b->box.max, modelBox.max));
        st.position = centred(Vec3(1, -2, 3)); // Base X, Y, Z of an earlier file
        b = resolveStock(p, setup, bounds, radius);
        CHECK(near(b->box.min, Vec3(1, -2, 3)));
        st.size = StockSize::Fixed;
        st.boxSize = Vec3(120, 80, 40);
        st.position = {};
        b = resolveStock(p, setup, bounds, radius);
        CHECK(near(b->box.min, Vec3(-10, -10, -5)));
        CHECK(near(b->box.max, Vec3(110, 70, 35)));
        // Without a model, fixed stock is centred on the project origin.
        Setup bare = setup;
        bare.modelId.reset();
        b = resolveStock(p, bare, bounds, radius);
        CHECK(near(b->box.min, Vec3(-60, -40, -20)));
        bare.stock.size = StockSize::OffsetFromPart;
        CHECK_FALSE(resolveStock(p, bare, bounds, radius));
    }
    SECTION("cylinder, fixed along X, centred on the part") {
        st = Stock{};
        st.kind = StockKind::Cylinder;
        st.size = StockSize::Fixed;
        st.axis = 0;
        st.diameter = 40;
        st.length = 120;
        auto c = resolveStock(p, setup, bounds, radius);
        REQUIRE(c);
        CHECK(c->kind == StockShape::Kind::Cylinder);
        CHECK(near(c->base, Vec3(-10, 30, 15)));
        CHECK(near(c->axis, Vec3::UnitX()));
        CHECK(c->diameter == 40);
        CHECK(c->length == 120);
        st.position = centred(Vec3(5, 0, -2));
        c = resolveStock(p, setup, bounds, radius);
        CHECK(near(c->base, Vec3(-5, 30, 13)));
    }
    SECTION("cylinder offset from the part, rounded up") {
        st = Stock{};
        st.kind = StockKind::Cylinder;
        st.offsetSide = 2.0;
        st.offsetTop = 1.5;
        st.offsetBottom = 0.5;
        auto c = resolveStock(p, setup, bounds, radius);
        REQUIRE(c);
        // About the line through the part box's centre, along WCS Z.
        CHECK(near(askedPoint, Vec3(50, 30, 15)));
        CHECK(near(askedDirection, Vec3::UnitZ()));
        CHECK(c->diameter == Catch::Approx(74.0));
        CHECK(near(c->base, Vec3(50, 30, -0.5)));
        CHECK(c->length == Catch::Approx(32.0));
        // Along Z the extra length goes to the top; the diameter rounds up too.
        st.roundTo = 25.0;
        c = resolveStock(p, setup, bounds, radius);
        CHECK(c->diameter == Catch::Approx(75.0));
        CHECK(near(c->base, Vec3(50, 30, -0.5)));
        CHECK(c->length == Catch::Approx(50.0));
        // Along X the ends get the end offsets and share the extra.
        st.axis = 0;
        c = resolveStock(p, setup, bounds, radius);
        CHECK(near(askedDirection, Vec3::UnitX()));
        CHECK(c->length == Catch::Approx(125.0));
        CHECK(near(c->base, Vec3(-12, 30, 15)));
        // No radius to measure with: not resolved.
        CHECK_FALSE(resolveStock(p, setup, bounds));
    }
    SECTION("tube with no additional stock") {
        st = Stock{};
        st.kind = StockKind::Tube;
        st.size = StockSize::Part;
        st.axis = 1;
        st.offsetSide = 5.0; // not used: nothing added
        st.innerDiameter = 20.0;
        auto t = resolveStock(p, setup, bounds, radius);
        REQUIRE(t);
        CHECK(t->diameter == Catch::Approx(70.0));
        CHECK(t->innerDiameter == 20.0);
        CHECK(near(t->base, Vec3(50, 0, 15)));
        CHECK(t->length == Catch::Approx(60.0));
        // The bore must be inside the stock.
        st.innerDiameter = 70.0;
        CHECK_FALSE(resolveStock(p, setup, bounds, radius));
        st.innerDiameter = 0.0;
        CHECK_FALSE(resolveStock(p, setup, bounds, radius));
    }
    SECTION("hex bar, fixed along Z, a pair of flats facing WCS Y") {
        st = Stock{};
        st.kind = StockKind::Hex;
        st.size = StockSize::Fixed;
        st.diameter = 50; // across flats
        st.length = 30;
        CHECK(hexFlatsAxis(st) == 1);
        auto h = resolveStock(p, setup, bounds, radius);
        REQUIRE(h);
        CHECK(h->kind == StockShape::Kind::Hex);
        CHECK(h->diameter == 50);
        CHECK(h->outerRadius() == Catch::Approx(50 / std::sqrt(3.0)));
        CHECK(near(h->base, Vec3(50, 30, 0)));
        CHECK(near(h->axis, Vec3::UnitZ()));
        CHECK(near(h->flatNormal, Vec3::UnitY()));
        // Flats at Y ±25, corners at X ±50/√3.
        const geom3d::Aabb3 b = h->bounds();
        CHECK_THAT(b.min.y(), WithinAbs(5.0, 1e-9));
        CHECK_THAT(b.max.y(), WithinAbs(55.0, 1e-9));
        CHECK_THAT(b.max.x() - b.min.x(), WithinAbs(100 / std::sqrt(3.0), 1e-9));
        CHECK_THAT(b.max.z() - b.min.z(), WithinAbs(30.0, 1e-9));
        // Each corner is on the circle through the corners, every edge one side long.
        const auto corners = h->hexCorners();
        for (std::size_t i = 0; i < 6; ++i) {
            const Vec3 radial = corners[i] - h->base;
            CHECK_THAT(radial.norm(), WithinAbs(h->outerRadius(), 1e-9));
            CHECK_THAT((corners[(i + 1) % 6] - corners[i]).norm(),
                       WithinAbs(h->outerRadius(), 1e-9));
            CHECK(near(corners[i + 6] - corners[i], Vec3(0, 0, 30)));
        }
        // Flats facing X; flats facing the bar's own axis face the next axis (X) as well.
        st.flats = 0;
        h = resolveStock(p, setup, bounds, radius);
        CHECK(near(h->flatNormal, Vec3::UnitX()));
        CHECK_THAT(h->bounds().max.x() - h->bounds().min.x(), WithinAbs(50.0, 1e-9));
        st.flats = 2;
        CHECK(hexFlatsAxis(st) == 0);
        CHECK(resolveStock(p, setup, bounds, radius) == h);
        // Its end placed by a side, as a cylinder's.
        st.position[2] = {StockSide::Max, 2.0};
        h = resolveStock(p, setup, bounds, radius);
        CHECK(near(h->base, Vec3(50, 30, 2)));
    }
    SECTION("hex bar sized from the part measures its reach, not its rotated box") {
        // A round part, Ø40 along Z about (50, 30), in the box's place: measured, towards every
        // flat it reaches 20 from the axis; its box would give 10√3 + 10 at ±60°.
        const ModelReachFn reach = [](const Uuid&, const Vec3& point, const Vec3& direction) {
            const Vec3 across(direction.x(), direction.y(), 0.0);
            return std::optional<double>(direction.dot(Vec3(50, 30, 15) - point) +
                                         20.0 * across.norm() + 15.0 * std::abs(direction.z()));
        };
        const auto roundBox = [](const Uuid&, const Mat3& axes) {
            geom3d::Aabb3 out;
            for (int i = 0; i < 8; ++i) {
                out.extend(axes.transpose() *
                           Vec3((i & 1) ? 70 : 30, (i & 2) ? 50 : 10, (i & 4) ? 30 : 0));
            }
            return std::optional<geom3d::Aabb3>(out);
        };
        st = Stock{};
        st.kind = StockKind::Hex;
        st.size = StockSize::Part;
        auto h = resolveStock(p, setup, roundBox, {}, reach);
        REQUIRE(h);
        CHECK(h->diameter == Catch::Approx(40.0));
        CHECK(near(h->base, Vec3(50, 30, 0)));
        st.size = StockSize::OffsetFromPart;
        st.offsetSide = 1.0;
        h = resolveStock(p, setup, roundBox, {}, reach);
        CHECK(h->diameter == Catch::Approx(42.0));
        // Without a reach, the part's box along the flat normals: larger, but holding it.
        h = resolveStock(p, setup, roundBox);
        CHECK(h->diameter == Catch::Approx(2.0 * (10.0 * std::sqrt(3.0) + 10.0 + 1.0)));
        // The part the reach cannot measure: no stock.
        const ModelReachFn none = [](const Uuid&, const Vec3&, const Vec3&) {
            return std::optional<double>();
        };
        CHECK_FALSE(resolveStock(p, setup, roundBox, {}, none));
    }
    SECTION("hex bar offset from the part: the smallest hex about the part, rounded up") {
        st = Stock{};
        st.kind = StockKind::Hex;
        st.offsetSide = 2.0;
        st.offsetTop = 1.5;
        st.offsetBottom = 0.5;
        // The 100 × 60 section: towards the flats at ±60° from Y it reaches 25√3 + 15.
        auto h = resolveStock(p, setup, bounds); // no radius needed
        REQUIRE(h);
        CHECK(h->kind == StockShape::Kind::Hex);
        CHECK(h->diameter == Catch::Approx(2.0 * (25.0 * std::sqrt(3.0) + 15.0 + 2.0)));
        CHECK(near(h->base, Vec3(50, 30, -0.5)));
        CHECK(h->length == Catch::Approx(32.0));
        // Every corner of the part's box is inside, 2 mm from the nearest flat at least.
        const Vec3 a = h->axis;
        for (int i = 0; i < 8; ++i) {
            const Vec3 c((i & 1) ? 100 : 0, (i & 2) ? 60 : 0, (i & 4) ? 30 : 0);
            for (int f = 0; f < 3; ++f) {
                const double t = std::numbers::pi / 3.0 * f;
                const Vec3 n = std::cos(t) * h->flatNormal + std::sin(t) * a.cross(h->flatNormal);
                CHECK(std::abs(n.dot(c - h->base)) <= h->diameter / 2.0 - 2.0 + 1e-9);
            }
        }
        // Flats facing X fit the long side better.
        st.flats = 0;
        h = resolveStock(p, setup, bounds);
        CHECK(h->diameter == Catch::Approx(2.0 * (15.0 * std::sqrt(3.0) + 25.0 + 2.0)));
        // Rounded up across flats and in length.
        st.roundTo = 10.0;
        h = resolveStock(p, setup, bounds);
        CHECK(h->diameter == Catch::Approx(110.0));
        CHECK(h->length == Catch::Approx(40.0));
        // Along Y.
        st = Stock{};
        st.kind = StockKind::Hex;
        st.size = StockSize::Part;
        st.axis = 1;
        h = resolveStock(p, setup, bounds);
        REQUIRE(h);
        CHECK(hexFlatsAxis(st) == 2);
        CHECK(near(h->axis, Vec3::UnitY()));
        CHECK(near(h->flatNormal, Vec3::UnitZ()));
        CHECK(near(h->base, Vec3(50, 0, 15)));
        CHECK(h->length == Catch::Approx(60.0));
    }
}

TEST_CASE("fixed stock placed from its centre or a side", "[document][stock]") {
    Project p = testing::sampleProject();
    Setup& setup = p.setups[0];
    REQUIRE(setup.modelId);
    setup.wcs = Frame{Vec3(7, -3, 2), Vec3::UnitX(), Vec3::UnitZ()}; // project axes
    const geom3d::Aabb3 modelBox{Vec3(0, 0, 0), Vec3(100, 60, 30)};  // centre (50, 30, 15)
    const ModelBoundsFn bounds = [&](const Uuid&, const Mat3&) {
        return std::optional(modelBox);
    };
    const ModelRadiusFn radius = [](const Uuid&, const Vec3&, const Vec3&) {
        return std::optional(35.0);
    };
    auto near = [](const Vec3& a, const Vec3& b) {
        return (a - b).norm() < 1e-9;
    };
    using Side = StockSide;
    Stock& st = setup.stock;

    SECTION("box: each reference along X, Y and Z") {
        st = Stock{};
        st.size = StockSize::Fixed;
        st.boxSize = Vec3(120, 80, 40);
        for (int a = 0; a < 3; ++a) {
            CHECK(stockPositionUse(st, a) == StockPositionUse::Side);
        }
        auto box = [&] {
            const auto b = resolveStock(p, setup, bounds, radius);
            REQUIRE(b);
            return b->box;
        };
        // Centre: the middles together, then moved by the offset.
        CHECK(near(box().min, Vec3(-10, -10, -5)));
        st.position[0] = {Side::Centre, 3.0};
        CHECK(near(box().min, Vec3(-7, -10, -5)));
        // X from the left: the stock's left face 2 left of the part's; from the right: 2 right.
        st.position[0] = {Side::Min, 2.0};
        CHECK(box().min.x() == -2.0);
        CHECK(box().max.x() == 118.0);
        st.position[0] = {Side::Max, 2.0};
        CHECK(box().max.x() == 102.0);
        CHECK(box().min.x() == -18.0);
        // Y from the front flush, from the back 5 beyond.
        st.position[1] = {Side::Min, 0.0};
        CHECK(box().min.y() == 0.0);
        CHECK(box().max.y() == 80.0);
        st.position[1] = {Side::Max, 5.0};
        CHECK(box().max.y() == 65.0);
        CHECK(box().min.y() == -15.0);
        // Z from the top: 1 above the part; from the bottom flush; a negative offset leaves the
        // part sticking out.
        st.position[2] = {Side::Max, 1.0};
        CHECK(box().max.z() == 31.0);
        CHECK(box().min.z() == -9.0);
        st.position[2] = {Side::Min, 0.0};
        CHECK(box().min.z() == 0.0);
        CHECK(box().max.z() == 40.0);
        st.position[2] = {Side::Max, -1.0};
        CHECK(box().max.z() == 29.0);
        // Where the part ends up: the stock beyond its box on each side.
        st.position = {StockPosition{Side::Min, 2.0}, StockPosition{Side::Max, 5.0},
                       StockPosition{Side::Max, 1.0}};
        const auto around = stockAroundPart(p, setup, bounds, radius);
        REQUIRE(around);
        CHECK_THAT((*around)[0][0], WithinAbs(2.0, 1e-9));
        CHECK_THAT((*around)[0][1], WithinAbs(18.0, 1e-9));
        CHECK_THAT((*around)[1][0], WithinAbs(15.0, 1e-9));
        CHECK_THAT((*around)[1][1], WithinAbs(5.0, 1e-9));
        CHECK_THAT((*around)[2][0], WithinAbs(9.0, 1e-9));
        CHECK_THAT((*around)[2][1], WithinAbs(1.0, 1e-9));
        // Without a model, from the project origin: a new setup's 100 x 100 x 20 box with its
        // left, front and top on it.
        Setup bare = setup;
        bare.modelId.reset();
        bare.stock.boxSize = Vec3(100, 100, 20);
        bare.stock.position = {StockPosition{Side::Min, 0.0}, StockPosition{Side::Min, 0.0},
                               StockPosition{Side::Max, 0.0}};
        const auto b = resolveStock(p, bare, bounds, radius);
        REQUIRE(b);
        CHECK(near(b->box.min, Vec3(0, 0, -20)));
        CHECK(near(b->box.max, Vec3(100, 100, 0)));
        CHECK_FALSE(stockAroundPart(p, bare, bounds, radius));
    }
    SECTION("cylinder and tube: each reference along the axis, centred across it") {
        st = Stock{};
        st.kind = StockKind::Cylinder;
        st.size = StockSize::Fixed;
        st.axis = 0;
        st.diameter = 40;
        st.length = 120;
        auto base = [&] {
            const auto c = resolveStock(p, setup, bounds, radius);
            REQUIRE(c);
            CHECK(c->length == 120.0);
            return c->base;
        };
        CHECK(stockPositionUse(st, 0) == StockPositionUse::Side);
        CHECK(near(base(), Vec3(-10, 30, 15)));
        // A 3" bar, the part 0.05" from its free (-X) end: the rest past the part to hold.
        st.position[0] = {Side::Min, 1.27};
        CHECK(near(base(), Vec3(-1.27, 30, 15)));
        auto around = stockAroundPart(p, setup, bounds, radius);
        REQUIRE(around);
        CHECK_THAT((*around)[0][0], WithinAbs(1.27, 1e-9));
        CHECK_THAT((*around)[0][1], WithinAbs(18.73, 1e-9));
        CHECK_THAT((*around)[1][0], WithinAbs(-10.0, 1e-9)); // Ø40 across a part 60 wide
        st.position[0] = {Side::Max, 1.0};
        CHECK(near(base(), Vec3(-19, 30, 15)));
        st.position[0] = {Side::Centre, 4.0};
        CHECK(near(base(), Vec3(-6, 30, 15)));
        // Across the axis: no side, always centred; a centre offset of an earlier file moves it.
        st.position[1] = {Side::Min, 5.0};
        CHECK(stockPositionUse(st, 1) == StockPositionUse::None);
        CHECK(near(base(), Vec3(-6, 30, 15)));
        st.position[1] = {Side::Centre, 2.0};
        CHECK(stockPositionUse(st, 1) == StockPositionUse::Shift);
        CHECK(near(base(), Vec3(-6, 32, 15)));
        st.position[1] = {};
        CHECK(stockPositionUse(st, 1) == StockPositionUse::None);
        // Along Z, a tube: from the top 1 above the part, from the bottom flush.
        st.kind = StockKind::Tube;
        st.position = {};
        st.innerDiameter = 10;
        st.axis = 2;
        st.length = 50;
        st.position[2] = {Side::Max, 1.0};
        auto tube = resolveStock(p, setup, bounds, radius);
        REQUIRE(tube);
        CHECK(near(tube->base, Vec3(50, 30, -19)));
        CHECK(near(tube->axis, Vec3::UnitZ()));
        st.position[2] = {Side::Min, 0.0};
        tube = resolveStock(p, setup, bounds, radius);
        REQUIRE(tube);
        CHECK(near(tube->base, Vec3(50, 30, 0)));
        CHECK(stockPositionUse(st, 0) == StockPositionUse::None); // X is across it now
    }
    SECTION("only fixed stock takes a side") {
        for (const StockKind kind : {StockKind::Box, StockKind::Cylinder, StockKind::Tube}) {
            for (const StockSize size : {StockSize::OffsetFromPart, StockSize::Part}) {
                st = Stock{};
                st.kind = kind;
                st.size = size;
                st.position = {StockPosition{Side::Min, 2.0}, StockPosition{Side::Max, 2.0},
                               StockPosition{Side::Centre, 0.0}};
                for (int a = 0; a < 3; ++a) {
                    CHECK(stockPositionUse(st, a) == StockPositionUse::None);
                }
                // A shift of an earlier file shows, and moves it.
                st.position[2] = {Side::Centre, 1.5};
                CHECK(stockPositionUse(st, 2) == StockPositionUse::Shift);
            }
        }
        st = Stock{};
        st.size = StockSize::Part;
        const auto at = resolveStock(p, setup, bounds, radius);
        st.position[0] = {Side::Min, 2.0}; // no side: not used
        CHECK(resolveStock(p, setup, bounds, radius) == at);
        st.position[2] = {Side::Centre, 1.5};
        const auto moved = resolveStock(p, setup, bounds, radius);
        REQUIRE(moved);
        CHECK(near(moved->box.min, Vec3(0, 0, 1.5)));
        // From an earlier setup, or a box of an earlier file in the project frame: none.
        st = Stock{};
        st.kind = StockKind::FromSetup;
        st.position[0] = {Side::Centre, 1.0};
        CHECK(stockPositionUse(st, 0) == StockPositionUse::None);
        st = Stock{};
        st.size = StockSize::Fixed;
        st.boxCorners = {Vec3(0, 0, 0), Vec3(1, 1, 1)};
        CHECK(stockPositionUse(st, 0) == StockPositionUse::None);
    }
    SECTION("another reference keeps the stock where it is") {
        for (const Side side : {Side::Centre, Side::Min, Side::Max}) {
            for (int a = 0; a < 3; ++a) {
                const StockPosition at = stockPositionFrom(side, -3.0, 117.0, modelBox, a);
                CHECK(at.side == side);
                const auto [lo, hi] = stockExtent(at, 120.0, modelBox, a);
                CHECK_THAT(lo, WithinAbs(-3.0, 1e-9));
                CHECK_THAT(hi, WithinAbs(117.0, 1e-9));
            }
        }
        CHECK(stockPositionFrom(Side::Min, -3.0, 117.0, modelBox, 0).offset == 3.0);
        CHECK(stockPositionFrom(Side::Max, -3.0, 117.0, modelBox, 0).offset == 17.0);
        CHECK(stockPositionFrom(Side::Centre, -3.0, 117.0, modelBox, 0).offset == 7.0);
    }
}

TEST_CASE("stock shapes and sizes round-trip; earlier kinds open as the same stock",
          "[document][stock][io]") {
    const Project p = testing::sampleProject();
    // Every shape and size reads back as written.
    std::vector<Stock> stocks;
    for (const StockKind kind :
         {StockKind::Box, StockKind::Cylinder, StockKind::Tube, StockKind::Hex}) {
        for (const StockSize size :
             {StockSize::Fixed, StockSize::OffsetFromPart, StockSize::Part}) {
            Stock st;
            st.kind = kind;
            st.size = size;
            st.axis = static_cast<int>(stocks.size()) % 3;
            if (kind == StockKind::Hex) {
                st.flats = (st.axis + 2) % 3;
            }
            st.boxSize = Vec3(10, 20, 30);
            st.diameter = 40;
            st.length = 50;
            st.innerDiameter = 12;
            st.offsetSide = 1.25;
            st.offsetTop = 2.5;
            st.offsetBottom = 0.75;
            st.roundTo = 5;
            st.position = {StockPosition{StockSide::Centre, 1}, StockPosition{StockSide::Min, -2},
                           StockPosition{StockSide::Max, 3}};
            stocks.push_back(st);
        }
    }
    Stock legacyBox;
    legacyBox.size = StockSize::Fixed;
    legacyBox.boxCorners = {Vec3(0, 0, 0), Vec3(10, 20, 30)};
    stocks.push_back(legacyBox);
    Stock legacyCylinder;
    legacyCylinder.kind = StockKind::Cylinder;
    legacyCylinder.size = StockSize::Fixed;
    legacyCylinder.cylinderPlacement = {Vec3(1, 2, 3), Vec3(0, 1, 0)};
    stocks.push_back(legacyCylinder);
    for (const Stock& st : stocks) {
        Project q = p;
        q.setups[0].stock = st;
        CHECK(projectFromJson(toJson(q)).setups[0].stock == st);
    }

    // Files of earlier versions: one 'kind', read as the shape and size of the same stock.
    auto read = [&](const Json& stock) {
        Json j = toJson(p);
        j["version"] = 1;
        j.at("setups").at(0)["stock"] = stock;
        return projectFromJson(j).setups[0].stock;
    };
    const Stock offset = read({{"kind", "offset_from_model"},
                               {"box_min", {0, 0, 0}},
                               {"box_max", {0, 0, 0}},
                               {"cylinder_base", {0, 0, 0}},
                               {"cylinder_axis", {0, 0, 1}},
                               {"cylinder_diameter", 0},
                               {"cylinder_length", 0},
                               {"offset_side", 2.0},
                               {"offset_top", 1.5},
                               {"offset_bottom", 0.5},
                               {"round_to", 25.0}});
    CHECK(offset.kind == StockKind::Box);
    CHECK(offset.size == StockSize::OffsetFromPart);
    CHECK(offset.offsetSide == 2.0);
    CHECK(offset.offsetTop == 1.5);
    CHECK(offset.offsetBottom == 0.5);
    CHECK(offset.roundTo == 25.0);
    CHECK(offset.position == centred(Vec3::Zero()));
    CHECK_FALSE(offset.boxCorners);
    const Stock sized = read({{"kind", "box"},
                              {"box_min", {0, 0, 0}},
                              {"box_max", {0, 0, 0}},
                              {"box_size", {110, 70, 40}},
                              {"box_shift", {2, 0, 4}}});
    CHECK(sized.kind == StockKind::Box);
    CHECK(sized.size == StockSize::Fixed);
    CHECK(sized.boxSize == Vec3(110, 70, 40));
    CHECK(sized.position == centred(Vec3(2, 0, 4)));
    // Version 1 files: Base X, Y and Z ('shift') read as from the centre.
    const Stock shifted = read({{"shape", "cylinder"},
                                {"size", "fixed"},
                                {"axis", "x"},
                                {"diameter", 40},
                                {"length", 120},
                                {"shift", {5, 1, -2}}});
    CHECK(shifted.position == centred(Vec3(5, 1, -2)));
    {
        Project q = p;
        q.setups[0].stock = shifted;
        const Json written = toJson(q).at("setups").at(0).at("stock");
        CHECK_FALSE(written.contains("shift"));
        CHECK(written.at("position").at(1) == Json{{"side", "centre"}, {"offset", 1.0}});
        // Version 2: older builds refuse it rather than centre the stock; 'shift' is gone.
        Json v2 = toJson(q);
        CHECK(v2.at("version") >= 2);
        v2.at("setups").at(0).at("stock")["shift"] = {5, 1, -2};
        CHECK_THROWS_AS(projectFromJson(v2), Error);
    }
    CHECK_FALSE(sized.boxCorners);
    const Stock corners =
        read({{"kind", "box"}, {"box_min", {-1, -2, -3}}, {"box_max", {10, 20, 30}}});
    CHECK(corners.size == StockSize::Fixed);
    REQUIRE(corners.boxCorners);
    CHECK((*corners.boxCorners)[0] == Vec3(-1, -2, -3));
    CHECK((*corners.boxCorners)[1] == Vec3(10, 20, 30));
    const Stock cylinder = read({{"kind", "cylinder"},
                                 {"cylinder_base", {0, 0, 0}},
                                 {"cylinder_axis", {1, 0, 0}},
                                 {"cylinder_diameter", 40},
                                 {"cylinder_length", 120}});
    CHECK(cylinder.kind == StockKind::Cylinder);
    CHECK(cylinder.size == StockSize::Fixed);
    CHECK(cylinder.diameter == 40);
    CHECK(cylinder.length == 120);
    REQUIRE(cylinder.cylinderPlacement);
    CHECK((*cylinder.cylinderPlacement)[1] == Vec3::UnitX());
    const Stock source =
        read({{"kind", "from_setup"}, {"source_setup", p.setups[1].id.toString()}});
    CHECK(source.kind == StockKind::FromSetup);
    CHECK(source.sourceSetup == p.setups[1].id);
    // Written again in the new keys only.
    Project q = p;
    q.setups[0].stock = cylinder;
    const Json written = toJson(q).at("setups").at(0).at("stock");
    CHECK(written.at("shape") == "cylinder");
    CHECK_FALSE(written.contains("kind"));
}

TEST_CASE("custom machines travel with the project", "[document][project][machine]") {
    Project p = testing::sampleProject();
    machine::Machine custom = machine::genericMill4A();
    custom.id = "shop-haas-vf2-trt";
    custom.name = "Shop VF-2 with a rotary table";
    custom.axes.back() = {"A", -720, 720, 300.0};
    p.machines.push_back(custom);
    p.setups[0].machine = custom.id;
    CHECK(p.validate().empty());
    CHECK(p.findMachine("shop-haas-vf2-trt") != nullptr);
    CHECK(&machineFor(p, p.setups[0]) == &p.machines.front());
    CHECK(machineFor(p, p.setups[1]).id == machine::genericMill3().id);

    const Project back = projectFromJson(toJson(p));
    REQUIRE(back.machines.size() == 1);
    CHECK(back.machines.front() == custom);
    CHECK(back == p);

    Project unknown = p;
    unknown.setups[0].machine = "no-such-machine";
    CHECK(unknown.validate().size() == 1);
    // Nothing stands in for it, and a project naming it still reads and writes as it was.
    CHECK(findMachineFor(unknown, unknown.setups[0]) == nullptr);
    CHECK_THAT(machineProblem(unknown, unknown.setups[0]), ContainsSubstring("no-such-machine"));
    CHECK_THROWS_WITH(machineFor(unknown, unknown.setups[0]), ContainsSubstring("no-such-machine"));
    CHECK(machineProblem(p, p.setups[0]).empty());
    const Project unknownBack = projectFromJson(toJson(unknown));
    CHECK(unknownBack.setups[0].machine == "no-such-machine");
    // No machine named at all is the generic 3-axis VMC, as the setup's properties show it.
    Project none = p;
    none.setups[0].machine.clear();
    CHECK(&machineFor(none, none.setups[0]) == &machine::genericMill3());
    Project duplicate = p;
    duplicate.machines.push_back(custom);
    CHECK_FALSE(duplicate.validate().empty());
}

TEST_CASE("operation tool orientations: round-trip, older files, validation",
          "[document][io][orientation]") {
    Project p = testing::sampleProject();
    // Older files (and operations at the setup's WCS) write no orientation.
    const Json plain = toJson(p);
    CHECK_FALSE(plain.at("setups").at(0).at("operations").at(0).contains("tool_orientation"));
    CHECK_FALSE(projectFromJson(plain).setups.front().operations.front().orientation);

    Operation& op = p.setups.front().operations.front();
    op.orientation = ToolOrientation{{1, 0, 0}, {0, -1, 0}, 3};
    const Json doc = toJson(p);
    const Json& written = doc.at("setups").at(0).at("operations").at(0).at("tool_orientation");
    CHECK(written.at("work_offset") == 3);
    CHECK(written.at("frame").at("z_axis") == Json::array({0.0, -1.0, 0.0}));
    CHECK(written.at("frame").at("origin") == Json::array({0.0, 0.0, 0.0}));
    const Project back = projectFromJson(doc);
    CHECK(back == p);
    CHECK(dumpJson(toJson(back)) == dumpJson(doc));
    // The frame turns operation coordinates into the WCS about its origin.
    const Transform3 t = operationFrame(back.setups.front().operations.front());
    CHECK((t * Vec3(0, 0, 1) - Vec3(0, -1, 0)).norm() < 1e-12);
    CHECK((t * Vec3(0, 1, 0) - Vec3(0, 0, 1)).norm() < 1e-12);
    CHECK(t.translation().isZero());
    CHECK(operationFrame(back.setups.front().operations.back()).isApprox(Transform3::Identity()));
    CHECK(p.validate().empty());

    Project bad = p;
    bad.setups.front().operations.front().orientation->xAxis = Vec3(0, 2, 0); // along Z
    bad.setups.front().operations.front().orientation->workOffset = -1;
    CHECK(bad.validate().size() == 2);
}

TEST_CASE("an operation's orientation of an older file loads without its origin",
          "[document][io][orientation]") {
    Project p = testing::sampleProject();
    p.setups.front().operations.front().orientation = ToolOrientation{{1, 0, 0}, {0, -1, 0}, 2};
    Json doc = toJson(p);
    // Earlier versions kept an origin of the operation's own (DL-0036), here off the WCS origin.
    doc["setups"][0]["operations"][0]["tool_orientation"]["frame"]["origin"] =
        Json::array({5.0, -1.0, -10.0});
    const Project back = projectFromJson(doc);
    const Operation& op = back.setups.front().operations.front();
    REQUIRE(op.orientation);
    CHECK(*op.orientation == ToolOrientation{{1, 0, 0}, {0, -1, 0}, 2});
    // Only the rotation is left: the operation's frame is the turned WCS, at its origin.
    const Transform3 t = operationFrame(op);
    CHECK(t.translation().isZero());
    CHECK((t.linear() * Vec3::UnitZ() - Vec3(0, -1, 0)).norm() < 1e-12);
    CHECK(back == p);
}

TEST_CASE("an operation's orientation as Tilt, Lean and Spin", "[document][orientation]") {
    const auto deg = [](double d) {
        return degToRad(d);
    };
    const auto axes = [](const ToolOrientation& o, const Vec3& x, const Vec3& z) {
        return (o.xAxis - x).norm() < 1e-12 && (o.zAxis - z).norm() < 1e-12;
    };
    // Each turn alone.
    CHECK(axes(ToolOrientation::fromAngles({}), Vec3::UnitX(), Vec3::UnitZ()));
    // Tilt about the WCS X: 90 turns the tool axis to the front (a 4th axis's A index).
    CHECK(axes(ToolOrientation::fromAngles({deg(90), 0, 0}), Vec3::UnitX(), -Vec3::UnitY()));
    CHECK(axes(ToolOrientation::fromAngles({deg(-90), 0, 0}), Vec3::UnitX(), Vec3::UnitY()));
    CHECK(axes(ToolOrientation::fromAngles({deg(180), 0, 0}), Vec3::UnitX(), -Vec3::UnitZ()));
    // Lean about Y: 90 turns the tool axis to +X.
    CHECK(axes(ToolOrientation::fromAngles({0, deg(90), 0}), -Vec3::UnitZ(), Vec3::UnitX()));
    // Spin about the tool axis turns X only.
    CHECK(axes(ToolOrientation::fromAngles({0, 0, deg(90)}), Vec3::UnitY(), Vec3::UnitZ()));
    // Lean is about the tilted Y, Spin about the new tool axis.
    {
        const ToolOrientation o = ToolOrientation::fromAngles({deg(90), deg(90), 0});
        CHECK(axes(o, Vec3::UnitY(), Vec3::UnitX()));
        const ToolOrientation spun = ToolOrientation::fromAngles({deg(90), deg(90), deg(90)});
        CHECK(axes(spun, Vec3::UnitZ(), Vec3::UnitX()));
    }
    // The work offset is kept.
    CHECK(ToolOrientation::fromAngles({deg(30), 0, 0}, 4).workOffset == 4);

    // Read back as given within their ranges, so typed turns show as typed.
    const OrientationAngles cases[] = {
        {deg(90), 0, 0},
        {deg(180), 0, 0},
        {deg(-135), deg(20), deg(-70)},
        {deg(30), deg(-45), deg(180)},
        {deg(10), deg(89), deg(5)},
        {0, 0, deg(-90)},
    };
    for (const OrientationAngles& a : cases) {
        const OrientationAngles back = ToolOrientation::fromAngles(a).angles();
        INFO(radToDeg(a.tilt) << " " << radToDeg(a.lean) << " " << radToDeg(a.spin));
        CHECK(std::abs(back.tilt - a.tilt) < 1e-9);
        CHECK(std::abs(back.lean - a.lean) < 1e-9);
        CHECK(std::abs(back.spin - a.spin) < 1e-9);
    }
    // The tool axis along X: Tilt and Spin turn about the same axis; it reads as a Spin.
    {
        const ToolOrientation o = ToolOrientation::fromAngles({deg(30), deg(90), deg(20)});
        const OrientationAngles a = o.angles();
        CHECK(a.tilt == 0.0);
        CHECK(std::abs(a.lean - deg(90)) < 1e-9);
        CHECK(axes(ToolOrientation::fromAngles(a), o.xAxis, o.zAxis));
    }
    // Any orientation (a face's normal and an X across it) has turns that give it back.
    const Vec3 z = Vec3(0.3, -0.8, 0.52).normalized();
    const Vec3 x = Vec3(0.2, 0.4, 1.0).cross(z).normalized();
    const ToolOrientation picked{x, z, 0};
    const ToolOrientation typed = ToolOrientation::fromAngles(picked.angles());
    CHECK((typed.xAxis - x).norm() < 1e-12);
    CHECK((typed.zAxis - z).norm() < 1e-12);
    CHECK_THROWS_AS(ToolOrientation({Vec3::UnitZ(), Vec3::UnitZ(), 0}).angles(), Error);
}

TEST_CASE("posts, post choices and option values round-trip", "[document][project][io][post]") {
    Project p = testing::sampleProject();
    p.posts.push_back({"my-vmc.js", "export const manifest = {};"});
    p.setups[0].post = PostChoice{"my-vmc", true};
    p.setups[0].postOptions = Json{{"program", {{"optionalStop", true}}},
                                   {"operations", {{"some-op", {{"smoothing", "finish"}}}}}};
    p.setups[1].post = PostChoice{"fanuc-generic-mill", false};
    const Json doc = toJson(p);
    CHECK(doc.at("posts").at(0).at("file") == "my-vmc.js");
    CHECK(doc.at("setups").at(0).at("post") == Json{{"id", "my-vmc"}, {"source", "project"}});
    CHECK(doc.at("setups").at(1).at("post").at("source") == "builtin");
    const Project back = projectFromJson(doc);
    CHECK(back == p);

    // Projects without posts write none.
    const Json plain = toJson(testing::sampleProject());
    CHECK_FALSE(plain.contains("posts"));
    CHECK_FALSE(plain.at("setups").at(0).contains("post"));
    CHECK_FALSE(plain.at("setups").at(0).contains("post_options"));

    // A machine's default post (machine format version 6).
    machine::Machine m = machine::genericMill3();
    m.id = "my-vmc";
    m.post = "my-vmc";
    const Json mj = machine::toJson(m);
    CHECK(mj.at("version") == machine::kMachineVersion);
    CHECK(mj.at("post") == "my-vmc");
    CHECK(machine::machineFromJson(mj).post == "my-vmc");
    CHECK_FALSE(machine::toJson(machine::genericMill3()).contains("post"));
}

TEST_CASE("version 1 hole depths open as the operations' Bottom heights",
          "[document][io][legacy][holes]") {
    // Written before the depths were heights (tests/fixtures/project-v1; never regenerate it):
    // drilling's and boring's "hole_depth", tapping's and thread milling's "thread_depth".
    const auto file =
        std::filesystem::path(OCAM_SOURCE_DIR) / "tests/fixtures/project-v1/hole_depths.json";
    const Json v1 = parseJson(readFileBytes(file), "hole_depths.json");
    REQUIRE(v1.at("version") == 1);
    const Project p = projectFromJson(v1, "hole_depths.json");
    const auto& ops = p.setups.front().operations;
    REQUIRE(ops.size() == 6);
    auto bottomOf = [&](std::size_t k) {
        return effectiveHeights(ops[k]).bottom;
    };
    // N below each hole's top; the Bottom height the panel had written (unused) is replaced.
    CHECK(bottomOf(0) == HeightSetting{HeightRef::HoleTop, -6.0, std::nullopt});
    CHECK(ops[0].heights.feed == HeightSetting{HeightRef::HoleTop, 3.0, std::nullopt});
    // (With the depths a drilling operation had then, DL-0140, and its automatic cycle, which
    // Document::open resolves, DL-0141.)
    CHECK(ops[0].parameters ==
          Json{{"depth_mode", "tip"}, {"breakthrough", 1.0}, {"cycle", kEarlierAutomaticCycle}});
    // 0, or none: as deep as each hole goes.
    CHECK(bottomOf(1) == HeightSetting{HeightRef::HoleBottom, 0.0, std::nullopt});
    CHECK(ops[1].parameters == Json{{"breakthrough", 1.0},
                                    {"cycle", kEarlierAutomaticCycle},
                                    {"depth_mode", "full_diameter"}});
    CHECK(ops[4].parameters == Json{{"helix_pitch", 0.8}, {"breakthrough", 0.5}});
    CHECK(bottomOf(2) == HeightSetting{HeightRef::HoleTop, -12.0, std::nullopt});
    CHECK(ops[2].parameters == Json{{"breakthrough", 0.5}});
    CHECK(bottomOf(3) == HeightSetting{HeightRef::HoleBottom, 0.0, std::nullopt});
    CHECK(ops[3].parameters == Json{{"side", "external"}});
    CHECK(bottomOf(4) == HeightSetting{HeightRef::HoleBottom, 0.0, std::nullopt});
    // Other operations keep theirs.
    CHECK(ops[5].heights.bottom == HeightSetting{HeightRef::PartTop, -0.5, std::nullopt});
    // Saved again, it is the current version, and reads back the same.
    const Json saved = toJson(p);
    CHECK(saved.at("version") == kProjectVersion);
    CHECK(toJson(projectFromJson(saved, "saved")) == saved);
}

TEST_CASE("version 3 projects open unchanged", "[document][io][legacy][formula]") {
    // Saved by main as version 3 after 0.4.0, with fields 0.4.0 does not know: project
    // variables (one a formula), a setup formula and an operation formula
    // (tests/fixtures/project-v3; never regenerate it).
    const auto file =
        std::filesystem::path(OCAM_SOURCE_DIR) / "tests/fixtures/project-v3/formulas.json";
    const Json v3 = parseJson(readFileBytes(file), "formulas.json");
    REQUIRE(v3.at("version") == 3);
    const Project p = projectFromJson(v3, "formulas.json");
    REQUIRE(p.variables.size() == 2);
    CHECK(p.variables[0].name == "margin");
    CHECK(p.variables[0].value == "2");
    CHECK(p.variables[0].formula == "#part_size_y / 20");
    CHECK(p.variables[1].name == "finish");
    CHECK(p.variables[1].value == "0.2mm");
    CHECK(p.variables[1].formula.empty());
    REQUIRE(p.setups.size() == 1);
    const Setup& s = p.setups.front();
    CHECK(s.formulas == std::map<std::string, std::string>{{"stock_offset_side", "#margin * 2"}});
    CHECK(s.stock.offsetSide == 4.0);
    REQUIRE(s.operations.size() == 1);
    CHECK(s.operations.front().parameters.at("dwell") == 4.0);
    CHECK(s.operations.front().formulas ==
          std::map<std::string, std::string>{{"dwell", "#stock_offset_side"}});
    // Saved again, it is the version 3 file with only its version changed, and its tool
    // library's: version 7, whose presets have a link feed, 0 for one saved without (#331).
    Json saved = toJson(p);
    CHECK(saved.at("version") == kProjectVersion);
    CHECK(kProjectVersion == 11);
    saved["version"] = 3;
    Json& tools = saved.at("tools");
    CHECK(tools.at("version") == 7);
    tools["version"] = v3.at("tools").at("version");
    for (Json& t : tools.at("tools")) {
        for (Json& preset : t.at("presets")) {
            CHECK(preset.at("link_feed") == 0.0);
            preset.erase("link_feed");
        }
    }
    // Its drilling has a Top height now, each hole's; the one it stored was never used.
    Json& heights = saved.at("setups").at(0).at("operations").at(0).at("heights");
    CHECK_FALSE(heights.contains("top"));
    heights["top"] = v3.at("setups").at(0).at("operations").at(0).at("heights").at("top");
    // And the depth and the automatic cycle it had without saying so (DL-0140, DL-0141).
    Json& parameters = saved.at("setups").at(0).at("operations").at(0).at("parameters");
    CHECK(parameters.at("breakthrough") == 1.0);
    CHECK(parameters.at("depth_mode") == "full_diameter");
    CHECK(parameters.at("cycle") == kEarlierAutomaticCycle);
    parameters.erase("cycle");
    parameters.erase("breakthrough");
    parameters.erase("depth_mode");
    CHECK(saved == v3);
}

TEST_CASE("a project whose tool library version is not a number is refused as unreadable",
          "[document][io][legacy]") {
    // Read before the project is upgraded (whether to say a 0 link feed at open, #412): a
    // version that is not a number is left for the reading to refuse, as any other file error.
    Json doc = toJson(testing::sampleProject());
    doc.at("tools")["version"] = "6";
    try {
        (void)projectFromJson(doc, "string-version");
        FAIL("a tool library version \"6\" was read");
    } catch (const Error& e) {
        CHECK(e.code() == ErrorCode::Parse);
    }
}

TEST_CASE("a setup's estimate counts its program's tool changes", "[document][estimate]") {
    // Three operations with tools T1, T1, T2, on a machine taking 15 s for a tool change (#172).
    Project p = testing::sampleProject();
    machine::Machine vmc = machine::genericMill3();
    vmc.id = "vmc-15s";
    vmc.toolChangeTime = 15.0;
    p.machines.push_back(vmc);
    Setup& setup = p.setups[0];
    setup.machine = vmc.id;
    const Uuid t1 = p.tools.tools[0].id;
    const Uuid t2 = p.tools.tools[1].id;
    setup.operations[1].enabled = true;
    Operation drill = p.setups[1].operations[0];
    drill.id = Uuid::generate();
    REQUIRE(drill.toolId == t2);
    setup.operations.push_back(drill);
    REQUIRE(setup.operations[0].toolId == t1);
    REQUIRE(setup.operations[1].toolId == t1);

    SECTION("one change for each new tool, the first one's load included") {
        const ToolChangeEstimate e = toolChangeEstimate(p, setup);
        CHECK(e.count == 2);
        CHECK(e.each == 15.0);
        CHECK(e.total() == 30.0);
    }
    SECTION("an operation turned off is not in the program") {
        // T1, (T2 off), T1: one change.
        setup.operations.insert(setup.operations.begin() + 1, drill);
        setup.operations[1].id = Uuid::generate();
        setup.operations[1].enabled = false;
        setup.operations.pop_back();
        REQUIRE(setup.operations.size() == 3);
        CHECK(toolChangeEstimate(p, setup).count == 1);
        // Turned on, T1, T2, T1: three.
        setup.operations[1].enabled = true;
        CHECK(toolChangeEstimate(p, setup).count == 3);
    }
    SECTION("only the operations counted") {
        const Uuid first = setup.operations[0].id;
        const ToolChangeEstimate e =
            toolChangeEstimate(p, setup, [&](const Operation& op) { return op.id != first; });
        CHECK(e.count == 2); // T1 is still loaded for the second operation
        CHECK(toolChangeEstimate(p, setup, [](const Operation&) { return false; }).count == 0);
    }
    SECTION("a machine without a tool change time adds nothing") {
        p.machines[0].toolChangeTime = 0.0;
        const ToolChangeEstimate e = toolChangeEstimate(p, setup);
        CHECK(e.count == 2);
        CHECK(e.total() == 0.0);
    }
    SECTION("an unknown machine adds nothing") {
        setup.machine = "no-such-machine";
        CHECK(toolChangeEstimate(p, setup).total() == 0.0);
    }
}

TEST_CASE("interpolated back boring opens as its own operation (#185)",
          "[document][io][backbore]") {
    Project p = testing::sampleProject();
    Operation oriented;
    oriented.name = "Back counterbore";
    oriented.type = "backbore";
    oriented.parameters = Json{{"method", "oriented"}, {"depth", 3.0}, {"dwell", 0.2}};
    Operation interpolated;
    interpolated.name = "Back chamfer";
    interpolated.type = "backbore";
    interpolated.parameters = Json{{"method", "interpolated"},
                                   {"feature", "chamfer"},
                                   {"chamfer_width", 0.5},
                                   {"helix_pitch", 0.4},
                                   {"direction", "conventional"}};
    Operation plain;
    plain.name = "Back counterbore 2";
    plain.type = "backbore";
    plain.parameters = Json{{"depth", 2.0}};
    p.setups[0].operations.push_back(oriented);
    p.setups[0].operations.push_back(interpolated);
    p.setups[0].operations.push_back(plain);

    const Project back = projectFromJson(toJson(p));
    const std::vector<Operation>& ops = back.setups[0].operations;
    const Operation& o = ops[ops.size() - 3];
    const Operation& i = ops[ops.size() - 2];
    const Operation& n = ops[ops.size() - 1];
    // The method is the operation now: the choice is gone, every other value kept.
    CHECK(o.type == "backbore");
    CHECK(o.parameters == Json{{"depth", 3.0}, {"dwell", 0.2}});
    CHECK(i.type == "backbore_interpolated");
    CHECK(i.parameters == Json{{"feature", "chamfer"},
                               {"chamfer_width", 0.5},
                               {"helix_pitch", 0.4},
                               {"direction", "conventional"}});
    CHECK(i.id == interpolated.id);
    CHECK(n.type == "backbore");
    CHECK(n.parameters == plain.parameters);
    CHECK(isHoleOperation("backbore_interpolated"));
}

TEST_CASE("an older project's compensated contours keep no vertical leads (DL-0142)",
          "[document][io][legacy][compensation]") {
    // As version 5 has it (tests/fixtures/project-v5; never regenerate it), and so do 7 and 8.
    const int version = GENERATE(5, 7, 8);
    CAPTURE(version);
    const auto file =
        std::filesystem::path(OCAM_SOURCE_DIR) / "tests/fixtures/project-v5/compensated_leads.json";
    Json older = parseJson(readFileBytes(file), "compensated_leads.json");
    REQUIRE(older.at("version") == 5);
    older["version"] = version;
    const Project p = projectFromJson(older, "compensated_leads.json");
    const auto of = [&](const std::string& name) -> const Operation& {
        for (const Operation& op : p.setups.front().operations) {
            if (op.name == name) {
                return op;
            }
        }
        FAIL("no operation " << name);
        return p.setups.front().operations.front();
    };
    for (const char* name : {"Wear", "Inverse wear, held", "In control"}) {
        CAPTURE(name);
        CHECK(of(name).parameters.at("vertical_lead_in") == 0.0);
        CHECK(of(name).parameters.at("vertical_lead_out") == 0.0);
        CHECK(of(name).parameters.at("lead_length") == 6.0);
    }
    // A formula would set the radius again.
    CHECK(of("Inverse wear, held").formulas ==
          std::map<std::string, std::string>{{"lead_length", "2 * 3"}});
    // In computer had them already.
    CHECK_FALSE(of("In computer").parameters.contains("vertical_lead_in"));
    CHECK(of("In computer, set").parameters.at("vertical_lead_in") == 2.0);
    CHECK(of("In computer, set").parameters.at("vertical_lead_out") == 1.0);
}

TEST_CASE("an older project's In control lead radius is the one that was cut (DL-0142)",
          "[document][io][legacy][compensation]") {
    const int version = GENERATE(5, 7, 8);
    CAPTURE(version);
    const auto file =
        std::filesystem::path(OCAM_SOURCE_DIR) / "tests/fixtures/project-v5/compensated_leads.json";
    Json older = parseJson(readFileBytes(file), "compensated_leads.json");
    older["version"] = version;
    const auto opened = [&](Json doc, const char* mode, const Json& radius,
                            const std::string& formula = {}) {
        for (Json& op : doc.at("setups").at(0).at("operations")) {
            if (op.at("name") == "In control") {
                op.at("parameters")["compensation"] = mode;
                op.at("parameters")["lead_radius"] = radius;
                if (!formula.empty()) {
                    op["formulas"] = Json{{"lead_radius", formula}};
                }
            }
        }
        const Project p = projectFromJson(doc, "compensated_leads.json");
        for (const Operation& op : p.setups.front().operations) {
            if (op.name == "In control") {
                return std::pair(op, p.tools.findTool(*op.toolId)->mill.diameter);
            }
        }
        FAIL("no operation");
        return std::pair(Operation{}, 0.0);
    };
    const auto radius = [](const auto& o) {
        return o.first.parameters.at("lead_radius").template get<double>() / o.second;
    };
    const auto small = opened(older, "control", 0.5);
    CHECK_THAT(radius(small), Catch::Matchers::WithinAbs(0.55, 1e-12));
    CHECK_THAT(radius(opened(older, "control", 0.0)), Catch::Matchers::WithinAbs(0.55, 1e-12));
    CHECK(opened(older, "control", 50.0).first.parameters.at("lead_radius") == 50.0);
    CHECK(opened(older, "wear", 0.5).first.parameters.at("lead_radius") == 0.5);
    CHECK(opened(older, "computer", 0.5).first.parameters.at("lead_radius") == 0.5);
    // A formula stays as written: generation refuses it where it gives too little.
    const auto formula = opened(older, "control", 0.5, "1 / 2");
    CHECK(formula.first.parameters.at("lead_radius") == 0.5);
    CHECK(formula.first.formulas.at("lead_radius") == "1 / 2");
    // What this version saves stays as typed: generation refuses it.
    Json saved = toJson(projectFromJson(older, "compensated_leads.json"));
    CHECK(opened(saved, "control", 0.5).first.parameters.at("lead_radius") == 0.5);
}
