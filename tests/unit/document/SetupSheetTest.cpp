// SPDX-FileCopyrightText: OxCAM contributors
// SPDX-License-Identifier: GPL-3.0-or-later
//
// The setup sheet data (ADR-0012, DL-0124): speeds and feeds are the ones the toolpath uses,
// values are in the display unit, the built-in generator runs on it.

#include "DocumentProbe.hpp"
#include "TestProject.hpp"

#include <ocam/document/Generate.hpp>
#include <ocam/document/PostSetup.hpp>
#include <ocam/document/ProjectIo.hpp>
#include <ocam/document/SetupSheet.hpp>
#include <ocam/foundation/Error.hpp>
#include <ocam/post/SheetGenerator.hpp>
#include <ocam/toolpath/Toolpath.hpp>

#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_floating_point.hpp>
#include <catch2/matchers/catch_matchers_string.hpp>

#include <algorithm>
#include <filesystem>

using namespace ocam;
using namespace ocam::document;
using Catch::Matchers::ContainsSubstring;
using Catch::Matchers::WithinAbs;
using Catch::Matchers::WithinRel;

namespace {

struct Sheet {
    Document doc;
    Uuid setupId;
    Uuid toolId;
    Uuid presetId;
    CancelToken cancel;
    NullProgress progress;

    Sheet() {
        tooling::Tool tool = testing::withPreset(tooling::makeFlatEndMill(3, 6.0, 35.0, 50.0));
        tool.name = "6 mm flat";
        toolId = tool.id;
        presetId = tool.presets.front().id;
        const Uuid modelId = ::ocam::test::edit(doc).importModel(
            std::filesystem::path(OCAM_FIXTURE_DIR) / "block_pocket.step", cancel, progress);
        setupId = ::ocam::test::edit(doc).addSetup(modelId);
        ::ocam::test::edit(doc).modify("sheet", [&](Project& p) {
            p.name = "Block";
            p.part = "BP-100 rev B";
            p.material = "6061-T6";
            p.programmer = "A. Machinist";
            p.tools.tools.push_back(tool);
        });
    }

    Uuid addOperation(const std::string& type, bool enabled = true) {
        Operation op;
        op.name = type;
        op.type = type;
        op.enabled = enabled;
        op.toolId = toolId;
        op.presetId = presetId;
        ::ocam::test::edit(doc).modify(
            "op", [&](Project& p) { p.findSetup(setupId)->operations.push_back(op); });
        return op.id;
    }

    Json data() { return setupSheetData(doc, {.time = "2026-01-02T03:04:05Z"}, cancel, progress); }
};

const Json& opNamed(const Json& setup, const std::string& name) {
    const Json& ops = setup.at("operations");
    const auto it = std::ranges::find_if(ops, [&](const Json& o) { return o.at("name") == name; });
    REQUIRE(it != ops.end());
    return *it;
}

} // namespace

TEST_CASE("setup sheet: the project, setup and program", "[document][setup-sheet]") {
    Sheet s;
    s.addOperation("facing");
    const Json d = s.data();
    CHECK(d.at("version") == kSetupSheetDataVersion);
    CHECK(d.at("time") == "2026-01-02T03:04:05Z");
    CHECK(d.at("units").at("length") == "mm");
    CHECK(d.at("units").at("feed") == "mm/min");
    const Json& project = d.at("project");
    CHECK(project.at("name") == "Block");
    CHECK(project.at("part") == "BP-100 rev B");
    CHECK(project.at("material") == "6061-T6");
    CHECK(project.at("programmer") == "A. Machinist");

    REQUIRE(d.at("setups").size() == 1);
    const Json& setup = d.at("setups")[0];
    const Setup& real = s.doc.project().setups.front();
    CHECK(setup.at("id") == real.id.toString());
    CHECK(setup.at("index") == 1);
    CHECK(setup.at("program").at("name") == programName(s.doc.project(), real));
    CHECK(setup.at("program").at("number") == programNumber(0));
    CHECK(setup.at("work_offset").at("code") ==
          workOffsetName(s.doc.project(), real, real.workOffset));
    CHECK(setup.at("stock").at("kind") == "box");
    CHECK(setup.at("stock").at("size").size() == 3);
    REQUIRE(setup.at("tools").size() == 1);
    CHECK(setup.at("tools")[0].at("number") == 3);
    CHECK(setup.at("tools")[0].at("name") == "6 mm flat");
    CHECK(setup.at("tools")[0].at("diameter") == 6.0);
    CHECK(setup.at("tools")[0].at("operations") == Json::array({"facing"}));
}

TEST_CASE("setup sheet: speeds and feeds are the toolpath's", "[document][setup-sheet]") {
    Sheet s;
    const Uuid facing = s.addOperation("facing");
    const Json d = s.data();
    const Json op = opNamed(d.at("setups")[0], "facing");

    const Setup& setup = s.doc.project().setups.front();
    const auto tp =
        cachedToolpath(s.doc, setup, *s.doc.project().findOperation(facing), s.cancel, s.progress);
    REQUIRE(tp);
    double cutFeed = 0.0; // [mm/min]
    for (const auto& m : tp->moves) {
        if (m.kind == toolpath::MoveKind::Linear && m.feedClass == toolpath::FeedClass::Cut) {
            cutFeed = std::max(cutFeed, m.feedRate * 60.0);
        }
    }
    REQUIRE(cutFeed > 0.0);
    const double rpm = tp->spindleSpeed * 60.0;
    CHECK_THAT(op.at("spindle").at("value").get<double>(), WithinAbs(rpm, 1e-6));
    CHECK(op.at("spindle").at("text") == shownNumber(rpm, 0));
    CHECK_THAT(op.at("feeds").at("cut").at("value").get<double>(), WithinAbs(cutFeed, 1e-6));
    CHECK(op.at("feeds").at("cut").at("text") == shownNumber(cutFeed, 0));

    REQUIRE(op.at("time").is_number());
    CHECK(op.at("time").get<double>() > 0.0);
    CHECK(d.at("setups")[0].at("totals").at("time").get<double>() >= op.at("time").get<double>());
    CHECK(d.at("totals").at("tools") == 1);
}

TEST_CASE("setup sheet: inch projects in inches", "[document][setup-sheet]") {
    Sheet s;
    s.addOperation("facing");
    const Json mm = s.data();
    ::ocam::test::edit(s.doc).modify("unit", [](Project& p) { p.displayUnit = LengthUnit::Inch; });
    const Json in = s.data();
    CHECK(in.at("units").at("length") == "in");
    CHECK(in.at("units").at("feed") == "in/min");
    CHECK(in.at("units").at("surface_speed") == "ft/min");
    const Json& inTool = in.at("setups")[0].at("tools")[0];
    CHECK_THAT(inTool.at("diameter").get<double>(), WithinAbs(6.0 / 25.4, 1e-6));
    const Json mmOp = opNamed(mm.at("setups")[0], "facing");
    const Json inOp = opNamed(in.at("setups")[0], "facing");
    CHECK(inOp.at("spindle") == mmOp.at("spindle"));
    const double mmFeed = mmOp.at("feeds").at("cut").at("value").get<double>();
    CHECK_THAT(inOp.at("feeds").at("cut").at("value").get<double>(),
               WithinAbs(mmFeed / 25.4, 1e-6));
    CHECK(inOp.at("feeds").at("cut").at("text") == shownNumber(mmFeed / 25.4, 2));
}

TEST_CASE("setup sheet: operations that are off have no time and no tool use",
          "[document][setup-sheet]") {
    Sheet s;
    s.addOperation("facing", false);
    const Json d = s.data();
    const Json& setup = d.at("setups")[0];
    CHECK(opNamed(setup, "facing").at("enabled") == false);
    CHECK(opNamed(setup, "facing").at("time").is_null());
    CHECK(setup.at("tools").empty());
    CHECK(setup.at("totals").at("tool_changes") == 0);
}

TEST_CASE("setup sheet: a dwell counts in the time, not as a tool", "[document][setup-sheet]") {
    Sheet s;
    s.addOperation("facing");
    ::ocam::test::edit(s.doc).modify("dwell", [&](Project& p) {
        Operation wait;
        wait.name = "Wait";
        wait.type = std::string(kNcInsertType);
        wait.parameters = Json{{"kind", "dwell"}, {"seconds", 30.0}};
        p.findSetup(s.setupId)->operations.push_back(wait);
    });
    const Json d = s.data();
    const Json& setup = d.at("setups")[0];
    REQUIRE(opNamed(setup, "Wait").at("time").is_number());
    CHECK_THAT(opNamed(setup, "Wait").at("time").get<double>(), WithinAbs(30.0, 1e-9));
    const double facing = opNamed(setup, "facing").at("time").get<double>();
    CHECK_THAT(setup.at("totals").at("operations_time").get<double>(),
               WithinAbs(facing + 30.0, 1e-9));
    CHECK(setup.at("tools").size() == 1);
    CHECK(setup.at("totals").at("tool_changes") == 1);
}

TEST_CASE("setup sheet: turning at a constant rpm shows its Spindle speed",
          "[document][setup-sheet]") {
    CancelToken cancel;
    NullProgress progress;
    Document doc = Document::open(std::filesystem::path(OCAM_FIXTURE_DIR) / "shaft_project.ocam");
    const Uuid opId = doc.project().setups.front().operations.front().id;
    REQUIRE(doc.project().setups.front().operations.front().type == "turn_face");
    const auto spindleOf = [&] {
        const Json d = setupSheetData(doc, {.time = "2026-01-02T03:04:05Z"}, cancel, progress);
        return d.at("setups")[0].at("operations")[0];
    };
    ::ocam::test::edit(doc).modify("rpm", [&](Project& p) {
        p.findOperation(opId)->parameters.update(Json{{"css", false}, {"spindle_rpm", 1234}});
    });
    const Json fixed = spindleOf();
    REQUIRE(fixed.contains("spindle"));
    CHECK(fixed.at("spindle").at("text") == "1234");
    ::ocam::test::edit(doc).modify(
        "css", [&](Project& p) { p.findOperation(opId)->parameters.update(Json{{"css", true}}); });
    const Json css = spindleOf();
    CHECK_FALSE(css.contains("spindle"));
    CHECK(css.contains("surface_speed"));
}

TEST_CASE("setup sheet: the part, material and programmer are saved", "[document][setup-sheet]") {
    Project p = testing::sampleProject();
    p.part = "P-1";
    p.material = "1018";
    p.programmer = "Sam";
    const Project back = projectFromJson(toJson(p));
    CHECK(back.part == "P-1");
    CHECK(back.material == "1018");
    CHECK(back.programmer == "Sam");
    const Project none = projectFromJson(toJson(testing::sampleProject()));
    CHECK(none.part.empty());
}

TEST_CASE("setup sheet: where the WCS origin is set from", "[document][setup-sheet]") {
    Sheet s;
    const auto from = [&](const std::optional<WcsOrigin>& origin) {
        ::ocam::test::edit(s.doc).modify(
            "origin", [&](Project& p) { p.findSetup(s.setupId)->originFrom = origin; });
        return s.data().at("setups")[0].at("wcs").at("from");
    };
    CHECK(from(std::nullopt).is_null());
    WcsOrigin origin;
    origin.from = OriginFrom::PartBox;
    origin.box = {0, 1, 2};
    origin.offset = Vec3(0.0, 0.0, 25.4);
    CHECK(from(origin) ==
          Json{{"reference", "part_box"}, {"box", {0, 1, 2}}, {"offset", {0.0, 0.0, 25.4}}});
    ::ocam::test::edit(s.doc).modify("units", [](Project& p) { p.displayUnit = LengthUnit::Inch; });
    CHECK(from(origin).at("offset") == Json{0.0, 0.0, 1.0});
}

TEST_CASE("setup sheet: shown numbers", "[document][setup-sheet]") {
    CHECK(shownNumber(1234.5, 0) == "1235");
    CHECK(shownNumber(-0.0001, 2) == "0.00");
    CHECK(shownNumber(0.125, 2) == "0.13");
    CHECK(shownNumber(25.4, 3) == "25.400");
}

TEST_CASE("setup sheet: the built-in generator runs", "[document][setup-sheet]") {
    Sheet s;
    s.addOperation("facing");
    s.addOperation("pocket2d", false);
    const Json d = s.data();
    const post::SheetGenerator g = post::builtinSheetGenerator(post::kDefaultSheetGenerator);
    std::vector<Json> asked;
    const post::SheetResult r =
        g.run(d, s.cancel, [&](const Json& request) { asked.push_back(request); });
    CHECK_THAT(r.html, ContainsSubstring("Block"));
    CHECK_THAT(r.html, ContainsSubstring("6061-T6"));
    CHECK_THAT(r.html, ContainsSubstring("6 mm flat"));
    CHECK_THAT(r.html, ContainsSubstring("facing"));
    CHECK_THAT(r.html, !ContainsSubstring("pocket2d")); // turned off: not in the program
    CHECK(r.pictures.size() == 2);
    CHECK(asked.size() == 2);
    CHECK(r.warnings.empty());
}
