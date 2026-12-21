// SPDX-FileCopyrightText: OxCAM contributors
// SPDX-License-Identifier: GPL-3.0-or-later
//
// The project edits of the command layer (ADR-0010 phase 2): a project built by commands alone,
// batches as one undo step (all or none), geometry by revision-bound ids (stale ones refused),
// parameters checked against their ParamDefs, and the document actions.

#include "DocumentProbe.hpp"
#include "FixtureSpecs.hpp"

#include <ocam/document/Commands.hpp>
#include <ocam/document/Generate.hpp>
#include <ocam/document/GeometryIds.hpp>
#include <ocam/document/ProjectIo.hpp>
#include <ocam/foundation/Cancel.hpp>
#include <ocam/foundation/Error.hpp>
#include <ocam/foundation/Progress.hpp>
#include <ocam/machine/Machine.hpp>
#include <ocam/strategies/Common.hpp>

#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>
#include <catch2/matchers/catch_matchers_floating_point.hpp>
#include <catch2/matchers/catch_matchers_string.hpp>

#include <filesystem>
#include <string>

using namespace ocam;
using namespace ocam::document;
namespace cmd = ocam::document::commands;
using Catch::Matchers::ContainsSubstring;
using Catch::Matchers::WithinAbs;

namespace {

std::string fixture(const char* name) {
    const std::u8string text = (std::filesystem::path(OCAM_FIXTURE_DIR) / name).u8string();
    return std::string(text.begin(), text.end());
}

/// Runs an edit expecting a refusal; returns it.
cmd::CommandError refused(Document& doc, std::string_view name, const Json& args) {
    try {
        (void)cmd::run(doc, name, args);
    } catch (const cmd::CommandError& e) {
        return e;
    }
    FAIL("expected " << name << " to be refused");
    return cmd::CommandError(ErrorCode::Internal, "", "", "");
}

const Json* parameter(const Json& op, const std::string& key) {
    for (const Json& p : op.at("parameters")) {
        if (p.at("key") == key) {
            return &p;
        }
    }
    return nullptr;
}

/// hole_levels.step in a new project, with a setup and a drill, all by commands.
struct Built {
    Document doc;
    Json model;
    Json setup;
    Json tool;

    Built() : doc(cmd::newProject(Json{{"name", "Plate"}})) {
        model = cmd::run(doc, "model.import", Json{{"path", fixture("hole_levels.step")}});
        setup = cmd::run(doc, "setup.add", Json{{"name", "Op 1"}});
        tool = cmd::run(doc, "tool.add",
                        Json{{"type", "drill"},
                             {"diameter", fixtures::hole_levels::kDiameter},
                             {"name", "6 mm drill"}});
    }
};

} // namespace

TEST_CASE("a drilling project built by commands alone, each one undo step",
          "[document][commands][edits]") {
    using namespace fixtures::hole_levels;
    Built f;
    CHECK(f.doc.project().name == "Plate");
    CHECK(f.model.at("revision").get<std::string>().size() == 6);
    CHECK(f.setup.at("name") == "Op 1");
    CHECK(f.setup.at("part") == f.model.at("ref"));

    // ADR-0004: the new tool is the GUI's New tool, and the result shows every value it has.
    CHECK(f.tool.at("number") == 1);
    REQUIRE(f.tool.at("presets").size() == 1);
    CHECK(f.tool.at("presets")[0].at("name") == "Default");
    CHECK(f.tool.at("presets")[0].at("surface_speed").get<double>() > 0.0);

    // Pick the holes of one size by a query's id, as an agent does.
    const Json holes = cmd::query(f.doc, "model.holes", Json{{"setup", "Op 1"}});
    std::string sixMm;
    for (const Json& h : holes.at("holes")) {
        if (std::abs(h.at("diameter").get<double>() - kDiameter) < 1e-6) {
            sixMm = h.at("id").get<std::string>();
        }
    }
    REQUIRE_FALSE(sixMm.empty());
    const Json op = cmd::run(f.doc, "operation.add",
                             Json{{"setup", "Op 1"},
                                  {"type", "drill"},
                                  {"name", "Drill 6"},
                                  {"parameters", {{"peck_depth", 2.0}}},
                                  {"geometry", {{"same_size_as", sixMm}}}});
    CHECK(op.at("tool").at("name") == "6 mm drill"); // the first suitable tool
    CHECK(op.at("preset").at("name") == "Default");
    CHECK(op.at("geometry").size() == 6); // every through hole of the size, both levels
    REQUIRE(parameter(op, "peck_depth"));
    CHECK(parameter(op, "peck_depth")->at("value") == 2.0);
    CHECK(parameter(op, "peck_depth")->at("from") == "operation");

    // It generates.
    const Setup& setup = f.doc.project().setups.front();
    CancelToken cancel;
    NullProgress progress;
    CHECK_FALSE(
        generateToolpath(f.doc, setup, setup.operations.front(), cancel, progress).moves.empty());

    // Each command is one undo step.
    const Json undone = cmd::runAction(f.doc, "undo", Json::object());
    CHECK(undone.at("undone") == "Add Drill 6");
    CHECK(f.doc.project().setups.front().operations.empty());
    CHECK(cmd::runAction(f.doc, "redo", Json::object()).at("redone") == "Add Drill 6");
    CHECK(f.doc.project().setups.front().operations.size() == 1);
}

TEST_CASE("a batch is one undo step, all or none", "[document][commands][edits]") {
    Built f;
    const Json batch = Json::array({
        Json{{"command", "operation.add"},
             {"args", {{"setup", "Op 1"}, {"type", "drill"}, {"name", "Spot"}}}},
        Json{{"command", "operation.set"},
             {"args", {{"operation", "Spot"}, {"comment", "first"}}}}, // sees the new one
    });
    const Json r = cmd::runBatch(f.doc, batch, "Agent: two edits");
    CHECK(r.at("results").size() == 2);
    CHECK(f.doc.project().setups.front().operations.front().comment == "first");
    (void)cmd::runAction(f.doc, "undo", Json::object());
    CHECK(f.doc.project().setups.front().operations.empty()); // both undone at once

    SECTION("a refusal names the command's place and changes nothing") {
        const Project before = f.doc.project();
        const std::string label = f.doc.undoLabel();
        const Json bad = Json::array({
            Json{{"command", "operation.add"},
                 {"args", {{"setup", "Op 1"}, {"type", "drill"}, {"name", "Spot"}}}},
            Json{{"command", "operation.set"},
                 {"args", {{"operation", "Spot"}, {"parameters", {{"no_such", 1}}}}}},
        });
        try {
            (void)cmd::runBatch(f.doc, bad);
            FAIL("accepted");
        } catch (const cmd::CommandError& e) {
            CHECK(e.index() == 1);
            CHECK(e.command() == "operation.set");
            CHECK(e.path() == "/parameters/no_such");
            const Json j = cmd::errorJson(e);
            CHECK(j.at("index") == 1);
        }
        CHECK(f.doc.project() == before);
        CHECK(f.doc.undoLabel() == label);
    }
    SECTION("no document action inside: a batch never writes a file") {
        const Json withSave = Json::array({
            Json{{"command", "project.set"}, {"args", {{"name", "Renamed"}}}},
            Json{{"command", "save"}, {"args", {{"path", "x.ocam"}}}},
        });
        try {
            (void)cmd::runBatch(f.doc, withSave);
            FAIL("accepted");
        } catch (const cmd::CommandError& e) {
            CHECK(e.index() == 1);
            CHECK_THAT(std::string(e.what()), ContainsSubstring("cannot be part of a batch"));
        }
        CHECK(f.doc.project().name == "Plate");
        CHECK_FALSE(std::filesystem::exists("x.ocam"));
        // And a save inside a transaction is refused by the document itself.
        CHECK_THROWS_AS(f.doc.transaction("t", [&] { f.doc.save("x.ocam"); }), Error);
        CHECK_FALSE(std::filesystem::exists("x.ocam"));
    }
}

TEST_CASE("geometry ids are resolved and stale ones refused", "[document][commands][edits]") {
    Built f;
    (void)cmd::run(f.doc, "operation.add",
                   Json{{"setup", "Op 1"}, {"type", "drill"}, {"name", "Drill"}});
    const Json faces =
        cmd::query(f.doc, "model.faces", Json{{"model", f.model.at("ref")}, {"kind", "cylinder"}});
    const std::string face = faces.at("faces")[0].at("id").get<std::string>();

    const Json added =
        cmd::run(f.doc, "operation.geometry", Json{{"operation", "Drill"}, {"add", {face}}});
    REQUIRE(added.at("geometry").size() == 1);
    CHECK(added.at("geometry")[0].at("id") == face); // stored as the GUI's pick, read back
    // Adding it again changes nothing; removing it empties the selection.
    CHECK(cmd::run(f.doc, "operation.geometry", Json{{"operation", "Drill"}, {"add", {face}}})
              .at("geometry")
              .size() == 1);
    CHECK(cmd::run(f.doc, "operation.geometry", Json{{"operation", "Drill"}, {"remove", {face}}})
              .at("geometry")
              .empty());

    SECTION("an unknown index or model") {
        const std::string ref = f.model.at("ref").get<std::string>();
        const std::string rev = f.model.at("revision").get<std::string>();
        CHECK(refused(f.doc, "operation.geometry",
                      Json{{"operation", "Drill"}, {"add", {ref + "@" + rev + ":f9999"}}})
                  .path() == "/add/0");
        CHECK(refused(f.doc, "operation.geometry",
                      Json{{"operation", "Drill"}, {"set", {face, "nope@abcdef:f1"}}})
                  .path() == "/set/1");
    }
    SECTION("model.replace re-matches what is picked") {
        (void)cmd::run(f.doc, "operation.geometry", Json{{"operation", "Drill"}, {"add", {face}}});
        const Json r =
            cmd::run(f.doc, "model.replace",
                     Json{{"model", f.model.at("ref")}, {"path", fixture("hole_levels.step")}});
        CHECK(r.at("revision") == r.at("previous_revision")); // the same file
        CHECK(r.at("kept") == 1);
        CHECK(r.at("moved").empty());
        CHECK(r.at("broken").empty());
        // The same file again changes nothing, so there is nothing to undo either.
        CHECK(f.doc.undoLabel() == "Select geometry of Drill");
    }
    SECTION("fields may not bring in a face: ids only") {
        (void)cmd::run(f.doc, "operation.geometry", Json{{"operation", "Drill"}, {"add", {face}}});
        const Operation& op = f.doc.project().setups.front().operations.front();
        Json geometry = operationToJson(op).at("geometry");
        // As it is: fine (a panel change of another field carries it along).
        CHECK_NOTHROW(cmd::run(f.doc, "operation.set",
                               Json{{"operation", "Drill"}, {"fields", {{"geometry", geometry}}}}));
        geometry[0]["index"] = geometry[0].at("index").get<int>() + 1;
        CHECK(refused(f.doc, "operation.set",
                      Json{{"operation", "Drill"}, {"fields", {{"geometry", geometry}}}})
                  .path() == "/fields");
        // The property panel's own picks go that way.
        CHECK_NOTHROW(cmd::applyChange(f.doc, "Pick", [&](Project& p) {
            p.setups.front().operations.front().geometry.front().index += 1;
        }));
    }
    SECTION("an id of another revision of the model") {
        ::ocam::test::edit(f.doc).modify(
            "revise", [&](Project& p) { p.models.front().sha256 = std::string(64, 'c'); });
        const cmd::CommandError e =
            refused(f.doc, "operation.geometry", Json{{"operation", "Drill"}, {"add", {face}}});
        CHECK(e.path() == "/add/0");
        CHECK_THAT(std::string(e.what()), ContainsSubstring("stale id " + face));
        CHECK_THAT(std::string(e.what()), ContainsSubstring("query again"));
    }
}

TEST_CASE("operation parameters are checked against their definitions",
          "[document][commands][edits]") {
    Built f;
    (void)cmd::run(f.doc, "operation.add",
                   Json{{"setup", "Op 1"}, {"type", "drill"}, {"name", "Drill"}});
    const auto* info = strategies::findStrategy("drill");
    REQUIRE(info);
    const strategies::ParamDef* peck = info->find("peck_depth");
    REQUIRE(peck);

    const cmd::CommandError unknown = refused(
        f.doc, "operation.set", Json{{"operation", "Drill"}, {"parameters", {{"speed", 1}}}});
    CHECK(unknown.path() == "/parameters/speed");
    CHECK_THAT(std::string(unknown.what()), ContainsSubstring("peck_depth"));

    const cmd::CommandError above =
        refused(f.doc, "operation.set",
                Json{{"operation", "Drill"}, {"parameters", {{"peck_depth", peck->max + 1}}}});
    CHECK(above.path() == "/parameters/peck_depth");
    CHECK_THAT(std::string(above.what()), ContainsSubstring("above the maximum"));
    CHECK_THAT(std::string(above.what()), ContainsSubstring("of Drill"));

    CHECK(refused(f.doc, "operation.set",
                  Json{{"operation", "Drill"}, {"parameters", {{"peck_depth", "deep"}}}})
              .path() == "/parameters/peck_depth");

    // Set, then unset with null: its default again, and shown as such.
    Json op = cmd::run(f.doc, "operation.set",
                       Json{{"operation", "Drill"}, {"parameters", {{"peck_depth", 1.5}}}});
    CHECK(parameter(op, "peck_depth")->at("value") == 1.5);
    op = cmd::run(f.doc, "operation.set",
                  Json{{"operation", "Drill"}, {"parameters", {{"peck_depth", nullptr}}}});
    CHECK(parameter(op, "peck_depth")->at("from") != "operation");
    CHECK_FALSE(
        f.doc.project().setups.front().operations.front().parameters.contains("peck_depth"));

    // Preset overrides, in the editor's units, shown back exactly as set.
    op = cmd::run(
        f.doc, "operation.set",
        Json{{"operation", "Drill"}, {"preset_overrides", {{"surface_speed_m_min", 55.0}}}});
    CHECK_THAT(op.at("preset_overrides").at("surface_speed_m_min").get<double>(),
               WithinAbs(55.0, 1e-9));
    CHECK(refused(f.doc, "operation.set",
                  Json{{"operation", "Drill"}, {"preset_overrides", {{"rpm", 1000}}}})
              .path() == "/preset_overrides/rpm");

    // Heights: from a reference with an offset.
    op = cmd::run(f.doc, "operation.set",
                  Json{{"operation", "Drill"},
                       {"heights", {{"clearance", {{"from", "stock_top"}, {"offset", 12.5}}}}}});
    const OperationHeights& h = f.doc.project().setups.front().operations.front().heights;
    CHECK(h.clearance.from == HeightRef::StockTop);
    CHECK(h.clearance.offset == 12.5);
    CHECK(refused(f.doc, "operation.set",
                  Json{{"operation", "Drill"}, {"heights", {{"clearance", {{"from", "moon"}}}}}})
              .path() == "/heights/clearance/from");
}

TEST_CASE("setups, tools and presets by command", "[document][commands][edits]") {
    Built f;
    SECTION("stock and fields of a setup, merged into its file form") {
        const Json s = cmd::run(
            f.doc, "setup.stock",
            Json{{"setup", "Op 1"},
                 {"stock", {{"shape", "box"}, {"size", "fixed"}, {"box_size", {100, 50, 30}}}}});
        CHECK_THAT(s.at("stock").at("size")[0].get<double>(), WithinAbs(100.0, 1e-9));
        CHECK(cmd::run(f.doc, "setup.set", Json{{"setup", "Op 1"}, {"work_offset", 2}})
                  .at("work_offset") == "G55");
        CHECK(refused(f.doc, "setup.set", Json{{"setup", "Op 1"}, {"fields", {{"id", "x"}}}})
                  .path() == "/fields/id");
        CHECK(refused(f.doc, "setup.set",
                      Json{{"setup", "Op 1"}, {"fields", {{"work_offset", "G54"}}}})
                  .path() == "/fields");
        CHECK(refused(f.doc, "setup.set", Json{{"setup", "Op 1"}, {"machine", "no-such"}}).path() ==
              "/machine");
    }
    SECTION("a duplicate tool number is a consistency problem: refused") {
        (void)cmd::run(f.doc, "tool.add", Json{{"type", "flat_end_mill"}, {"number", 2}});
        CHECK_THAT(
            std::string(
                refused(f.doc, "tool.add", Json{{"type", "flat_end_mill"}, {"number", 2}}).what()),
            ContainsSubstring("inconsistent"));
        const cmd::CommandError e = refused(f.doc, "tool.set", Json{{"tool", "T2"}, {"number", 1}});
        CHECK_THAT(std::string(e.what()), ContainsSubstring("inconsistent"));
    }
    SECTION("presets: added from the Default, set by fields") {
        const Json t = cmd::run(f.doc, "preset.add", Json{{"tool", "T1"}, {"name", "Aluminium"}});
        REQUIRE(t.at("presets").size() == 2);
        const Json set = cmd::run(f.doc, "preset.set",
                                  Json{{"tool", "T1 6 mm drill"},
                                       {"preset", "Aluminium"},
                                       {"fields", {{"surface_speed", 120.0}}}});
        CHECK_THAT(set.at("presets")[1].at("surface_speed").get<double>(), WithinAbs(120.0, 1e-9));
    }
    SECTION("removing a tool leaves its operations without one") {
        (void)cmd::run(f.doc, "operation.add",
                       Json{{"setup", "Op 1"}, {"type", "drill"}, {"name", "Drill"}});
        const Json r = cmd::run(f.doc, "tool.remove", Json{{"tool", "T1"}});
        REQUIRE(r.at("operations_without_tool").size() == 1);
        CHECK(r.at("operations_without_tool")[0].at("name") == "Drill");
        CHECK(cmd::query(f.doc, "operation.get", Json{{"operation", "Drill"}}).at("tool") ==
              nullptr);
    }
    SECTION("operations move, duplicate and go") {
        (void)cmd::run(f.doc, "operation.add",
                       Json{{"setup", "Op 1"}, {"type", "drill"}, {"name", "A"}});
        (void)cmd::run(f.doc, "operation.duplicate", Json{{"operation", "A"}, {"name", "B"}});
        (void)cmd::run(f.doc, "operation.move", Json{{"operation", "B"}, {"index", 0}});
        const auto& ops = f.doc.project().setups.front().operations;
        REQUIRE(ops.size() == 2);
        CHECK(ops[0].name == "B");
        CHECK(ops[0].id != ops[1].id);
        (void)cmd::run(f.doc, "operation.remove", Json{{"operation", "A"}});
        CHECK(f.doc.project().setups.front().operations.size() == 1);
        // An operation's post options are kept by its id: the copy's are under its new id.
        const std::string opId = f.doc.project().setups.front().operations.front().id.toString();
        ::ocam::test::edit(f.doc).modify("options", [&](Project& p) {
            p.setups.front().postOptions =
                Json{{"operations", {{opId, {{"comment", "first"}}}, {"gone", {{"x", 1}}}}}};
        });
        const Json copy = cmd::run(f.doc, "setup.duplicate", Json{{"setup", "Op 1"}});
        CHECK(copy.at("name") == "Op 1 (copy)");
        const Setup& copied = f.doc.project().setups.back();
        CHECK(copied.postOptions.at("operations") ==
              Json{{copied.operations.front().id.toString(), {{"comment", "first"}}}});
        (void)cmd::run(f.doc, "setup.remove", Json{{"setup", "Op 1 (copy)"}});
        CHECK(f.doc.project().setups.size() == 1);
    }
}

TEST_CASE("a new operation starts from the previous operation's tool and preset when it suits",
          "[document][commands][edits]") {
    Built f; // T1 is the drill
    (void)cmd::run(f.doc, "tool.add",
                   Json{{"type", "flat_end_mill"}, {"diameter", 10.0}, {"name", "10 mm end mill"}});
    (void)cmd::run(f.doc, "tool.add",
                   Json{{"type", "flat_end_mill"}, {"diameter", 6.0}, {"name", "6 mm end mill"}});
    (void)cmd::run(f.doc, "preset.add", Json{{"tool", "6 mm end mill"}, {"name", "Aluminium"}});
    const Project& p = f.doc.project();
    const auto op = [&](const char* name) -> const Operation& {
        const Operation* o = p.findOperation(
            *Uuid::parse(cmd::query(f.doc, "operation.get", Json{{"operation", name}})
                             .at("id")
                             .get<std::string>()));
        REQUIRE(o);
        return *o;
    };
    // The tools as they are now (T1 the drill, T2 and T3 the end mills).
    const tooling::Tool drill = p.tools.tools[0];
    const tooling::Tool first = p.tools.tools[1];
    const tooling::Tool six = p.tools.tools[2];
    REQUIRE(six.presets.size() == 2);

    // The first operation of a setup: the first suitable tool, its first preset, as before.
    (void)cmd::run(f.doc, "operation.add", Json{{"setup", "Op 1"}, {"type", "zlevel_rough"}});
    CHECK(op("3D roughing").toolId == first.id);
    CHECK(op("3D roughing").presetId == first.presets.front().id);
    // The roughing runs the 6 mm end mill's second preset, with an override of its own.
    (void)cmd::run(f.doc, "operation.set",
                   Json{{"operation", "3D roughing"},
                        {"tool", "6 mm end mill"},
                        {"preset", "Aluminium"},
                        {"preset_overrides", {{"axial_depth_mm", 2.0}}}});
    REQUIRE(op("3D roughing").presetOverrides.axialDepth);

    SECTION("a 2D contour after it keeps its end mill and preset, not its overrides") {
        (void)cmd::run(f.doc, "operation.add", Json{{"setup", "Op 1"}, {"type", "contour2d"}});
        const Operation& contour = op("2D contour");
        CHECK(contour.toolId == six.id);
        CHECK(contour.presetId == six.presets.back().id);
        CHECK_FALSE(contour.presetOverrides.axialDepth);
    }
    SECTION("a drilling after it gets the first drill, as before") {
        (void)cmd::run(f.doc, "operation.add", Json{{"setup", "Op 1"}, {"type", "drill"}});
        CHECK(op("Drilling").toolId == drill.id);
        CHECK(op("Drilling").presetId == drill.presets.front().id);
    }
    SECTION("a tool given to operation.add wins") {
        (void)cmd::run(f.doc, "operation.add",
                       Json{{"setup", "Op 1"}, {"type", "contour2d"}, {"tool", "10 mm end mill"}});
        CHECK(op("2D contour").toolId == first.id);
        CHECK(op("2D contour").presetId == first.presets.front().id);
    }
    SECTION("a preset given to operation.add wins") {
        (void)cmd::run(f.doc, "operation.add",
                       Json{{"setup", "Op 1"}, {"type", "contour2d"}, {"preset", "Default"}});
        CHECK(op("2D contour").toolId == six.id);
        CHECK(op("2D contour").presetId == six.presets.front().id);
    }
    SECTION("the first operation of another setup gets the first suitable tool") {
        (void)cmd::run(f.doc, "setup.add", Json{{"name", "Op 2"}});
        (void)cmd::run(f.doc, "operation.add",
                       Json{{"setup", "Op 2"}, {"type", "contour2d"}, {"name", "Other"}});
        CHECK(op("Other").toolId == first.id);
        CHECK(op("Other").presetId == first.presets.front().id);
    }
}

TEST_CASE("document actions: save writes the file, undo and redo report the history",
          "[document][commands][edits]") {
    Built f;
    const auto path = std::filesystem::temp_directory_path() / "oxcam-edits-test.ocam";
    std::filesystem::remove(path);
    CHECK(refused(f.doc, "save", Json::object()).command() == "save"); // an action, not an edit
    try {
        (void)cmd::runAction(f.doc, "save", Json::object());
        FAIL("saved without a path");
    } catch (const cmd::CommandError& e) {
        CHECK(e.path() == "/path");
    }
    const std::u8string text = path.u8string();
    const Json saved =
        cmd::runAction(f.doc, "save_as", Json{{"path", std::string(text.begin(), text.end())}});
    CHECK(saved.at("modified") == false);
    CHECK(std::filesystem::exists(path));
    const Document reopened = [&] {
        CancelToken cancel;
        NullProgress progress;
        return Document::open(path, cancel, progress);
    }();
    CHECK(reopened.project().tools.tools.size() == 1);
    CHECK(reopened.project().setups.front().name == "Op 1");
    std::filesystem::remove(path);

    // Nothing to undo is not an error.
    Document empty = cmd::newProject(Json::object());
    CHECK(cmd::runAction(empty, "undo", Json::object()).at("undone") == nullptr);
}

TEST_CASE("setups and operations read back from their project-file form exactly",
          "[document][commands][edits]") {
    // What the GUI's changes go through (applyChange): the fields of the file form.
    for (const auto& entry : std::filesystem::directory_iterator(OCAM_FIXTURE_DIR)) {
        if (entry.path().extension() != ".ocam") {
            continue;
        }
        const Document doc = Document::open(entry.path());
        for (const Setup& s : doc.project().setups) {
            INFO(entry.path().filename().string() << " " << s.name);
            // Written while unset: 2D step downs (off) and 3D finishing's boundary (none).
            const auto unsetAgain = [](const Operation& op, Operation& read) {
                for (const char* key : {"multiple_step_downs", "boundary"}) {
                    if (!op.parameters.contains(key)) {
                        read.parameters.erase(key);
                    }
                }
            };
            Setup back = setupFromJson(setupToJson(s));
            REQUIRE(back.operations.size() == s.operations.size());
            for (std::size_t k = 0; k < s.operations.size(); ++k) {
                unsetAgain(s.operations[k], back.operations[k]);
            }
            CHECK(back == s);
            for (const Operation& op : s.operations) {
                INFO(op.name);
                Operation read = operationFromJson(operationToJson(op));
                unsetAgain(op, read);
                CHECK(read == op);
            }
        }
    }
}

TEST_CASE("a GUI change run as commands gives the project the change gives",
          "[document][commands][edits]") {
    const auto file = std::filesystem::path(OCAM_FIXTURE_DIR) /
                      GENERATE("sample_project.ocam", "vise_project.ocam", "turret_project.ocam");
    INFO(file.filename().string());
    Document byCommands = Document::open(file);
    Document byModify = Document::open(file);
    REQUIRE_FALSE(byCommands.project().setups.empty());
    const Uuid setupId = byCommands.project().setups.front().id;

    const auto both = [&](const std::string& label, const std::function<void(Project&)>& change) {
        CHECK_NOTHROW(cmd::applyChange(byCommands, label, change)); // by commands, exactly
        ::ocam::test::edit(byModify).modify(label, change);
        // What differs in the file, if anything.
        INFO(label << ": "
                   << Json::diff(toJson(byModify.project()), toJson(byCommands.project())).dump());
        CHECK(byCommands.project() == byModify.project());
    };
    both("Rename project", [](Project& p) { p.name = "Renamed"; });
    both("Edit notes", [](Project& p) { p.notes = "notes"; });
    if (!byCommands.project().models.empty()) {
        both("Move model", [](Project& p) { p.models.front().placement.origin.x() += 1.25; });
        both("Rename model", [](Project& p) { p.models.front().name = "Part 2"; });
    }
    both("Change work offset", [&](Project& p) { p.findSetup(setupId)->workOffset = 3; });
    both("Rename setup", [&](Project& p) { p.findSetup(setupId)->name += " 2"; });
    const Setup& setup = *byModify.project().findSetup(setupId);
    if (!setup.operations.empty()) {
        const Uuid opId = setup.operations.front().id;
        both("Change comment", [&](Project& p) { p.findOperation(opId)->comment = "c"; });
        both("Change override",
             [&](Project& p) { p.findOperation(opId)->presetOverrides.plungeFeed = 500.0 / 60.0; });
        both("Change heights", [&](Project& p) {
            Operation& op = *p.findOperation(opId);
            op.heights.clearance.from = HeightRef::StockTop;
            op.heights.clearance.offset = 7.5;
        });
        both("Disable", [&](Project& p) { p.findOperation(opId)->enabled = false; });
        // A parameter set to its default (so it is set), then unset again.
        const Operation& first = *byModify.project().findOperation(opId);
        const strategies::StrategyInfo* info = strategies::findStrategy(first.type);
        REQUIRE(info);
        for (const strategies::ParamDef& d : info->params) {
            if (d.kind == strategies::ParamKind::Length &&
                (!first.parameters.is_object() || !first.parameters.contains(d.key))) {
                both("Set " + d.key, [&](Project& p) {
                    p.findOperation(opId)->parameters[d.key] = d.defaultValue;
                });
                both("Unset " + d.key,
                     [&](Project& p) { p.findOperation(opId)->parameters.erase(d.key); });
                break;
            }
        }
        // Multiple step downs on and off, where the type has it (written while unset).
        if (info->find(std::string(strategies::kMultipleStepDownsKey))) {
            const std::string key(strategies::kMultipleStepDownsKey);
            const Json& now = byModify.project().findOperation(opId)->parameters;
            const bool on = now.is_object() && now.value(key, false);
            both("Step downs toggled",
                 [&](Project& p) { p.findOperation(opId)->parameters[key] = !on; });
            both("Step downs back",
                 [&](Project& p) { p.findOperation(opId)->parameters[key] = on; });
            both("Step downs unset",
                 [&](Project& p) { p.findOperation(opId)->parameters.erase(key); });
        }
        // Added at the front, as the soft jaw boring is; its id is the command's own.
        const auto addFront = [&](Project& p) {
            Operation op;
            op.name = "Front";
            op.type = p.findOperation(opId)->type;
            Setup& s = *p.findSetup(setupId);
            s.operations.insert(s.operations.begin(), op);
        };
        cmd::applyChange(byCommands, "Add an operation", addFront);
        ::ocam::test::edit(byModify).modify("Add an operation", addFront);
        const Operation& added = byCommands.project().findSetup(setupId)->operations.front();
        CHECK(added.name == "Front");
        ::ocam::test::edit(byModify).modify(
            "same id", [&](Project& p) { p.findSetup(setupId)->operations.front().id = added.id; });
        CHECK(byCommands.project() == byModify.project());
        both("Delete", [&](Project& p) {
            auto& ops = p.findSetup(setupId)->operations;
            ops.erase(ops.begin());
        });
    }
    // A refused change changes nothing.
    const Project before = byCommands.project();
    CHECK_THROWS_AS(cmd::applyChange(byCommands, "bad",
                                     [&](Project& p) { p.findSetup(setupId)->machine = "nope"; }),
                    cmd::CommandError);
    CHECK(byCommands.project() == before);
}

TEST_CASE("the property panel may leave a problem it shows; an agent's edit may not",
          "[document][commands][edits]") {
    Document doc = Document::open(std::filesystem::path(OCAM_FIXTURE_DIR) / "sample_project.ocam");
    REQUIRE_FALSE(doc.project().setups.empty());
    const Uuid setupId = doc.project().setups.front().id;
    // Stock "From model", before the model is chosen: the panel's first step.
    const auto fromModel = [&](Project& p) {
        Stock& stock = p.findSetup(setupId)->stock;
        stock.kind = StockKind::Model;
        stock.model.reset();
    };
    Project after = doc.project();
    fromModel(after);
    const Json fields{{"stock", setupToJson(*after.findSetup(setupId)).at("stock")}};
    const Project before = doc.project();
    CHECK_THROWS_WITH(
        cmd::run(doc, "setup.set", Json{{"setup", setupId.toString()}, {"fields", fields}}),
        Catch::Matchers::ContainsSubstring("would make the project inconsistent"));
    CHECK(doc.project() == before);

    cmd::applyChange(doc, "Change stock", fromModel);
    CHECK(doc.project().findSetup(setupId)->stock.kind == StockKind::Model);
    CHECK(doc.undoLabel() == "Change stock");
    CHECK_FALSE(doc.project().validate().empty()); // shown as a problem, as before
}

TEST_CASE("a sized, prepared box stock changed to stock from a model",
          "[document][commands][edits]") {
    Document doc = Document::open(std::filesystem::path(OCAM_FIXTURE_DIR) / "sample_project.ocam");
    REQUIRE_FALSE(doc.project().setups.empty());
    const Uuid setupId = doc.project().setups.front().id;
    // A box of its own size, placed and prepared: values the file keeps for a box only.
    cmd::applyChange(doc, "Box", [&](Project& p) {
        Stock& stock = p.findSetup(setupId)->stock;
        stock.kind = StockKind::Box;
        stock.size = StockSize::Fixed;
        stock.boxSize = Vec3(50, 60, 70);
        stock.position[0] = {StockSide::Min, 2.5};
        stock.prepared = true;
    });
    REQUIRE(doc.project().findSetup(setupId)->stock.boxSize == Vec3(50, 60, 70));
    // From model, as the setup page's Shape list does it: the box's values are not a model
    // stock's, and are not in the change.
    CHECK_NOTHROW(cmd::applyChange(doc, "Change stock shape", [&](Project& p) {
        Stock& stock = p.findSetup(setupId)->stock;
        stock.kind = StockKind::Model;
        stock.prepared = false;
    }));
    CHECK(doc.project().findSetup(setupId)->stock.kind == StockKind::Model);
    // And from an earlier setup's.
    doc.undo();
    CHECK_NOTHROW(cmd::applyChange(doc, "Change stock shape", [&](Project& p) {
        p.findSetup(setupId)->stock.kind = StockKind::FromSetup;
    }));
    CHECK(doc.project().findSetup(setupId)->stock.kind == StockKind::FromSetup);
}

TEST_CASE("a change elsewhere leaves a stock that holds more than its kind writes",
          "[document][commands][edits]") {
    Document doc = Document::open(std::filesystem::path(OCAM_FIXTURE_DIR) / "sample_project.ocam");
    REQUIRE_FALSE(doc.project().setups.empty());
    const Uuid setupId = doc.project().setups.front().id;
    // A stock from an earlier setup that still has a box's size: not what the file keeps for it.
    ::ocam::test::edit(doc).modify("left over", [&](Project& p) {
        Stock& stock = p.findSetup(setupId)->stock;
        stock.kind = StockKind::FromSetup;
        stock.boxSize = Vec3(50, 60, 70);
    });
    const Stock was = doc.project().findSetup(setupId)->stock;
    REQUIRE_FALSE(setupFromJson(setupToJson(*doc.project().findSetup(setupId))).stock == was);
    // A change that leaves the setup alone: its stock is not compared as the file would keep it.
    CHECK_NOTHROW(cmd::applyChange(doc, "Rename", [&](Project& p) { p.name = "Other name"; }));
    CHECK(doc.project().name == "Other name");
    CHECK(doc.project().findSetup(setupId)->stock == was);
    // Nor where the document changes the setup itself, with no command on it: its machine made
    // a lathe, which takes the setup's stock axes away.
    ::ocam::test::edit(doc).modify("a mill", [&](Project& p) {
        machine::Machine mill = machine::genericMill3();
        mill.id = "the-machine";
        p.machines.push_back(mill);
        p.findSetup(setupId)->machine = mill.id;
    });
    REQUIRE(doc.project().findSetup(setupId)->stockAxes);
    const Stock kept = doc.project().findSetup(setupId)->stock;
    REQUIRE_FALSE(setupFromJson(setupToJson(*doc.project().findSetup(setupId))).stock == kept);
    CHECK_NOTHROW(cmd::applyChange(doc, "Lathe", [&](Project& p) {
        machine::Machine lathe = machine::genericLathe2();
        lathe.id = "the-machine";
        p.machines.back() = lathe;
    }));
    CHECK(doc.project().machines.back().isLathe());
    CHECK_FALSE(doc.project().findSetup(setupId)->stockAxes);
    CHECK(doc.project().findSetup(setupId)->stock == kept);
    // One that sets the setup: the commands take it as the file has it, the stock too.
    CHECK_NOTHROW(cmd::applyChange(
        doc, "Rename", [&](Project& p) { p.findSetup(setupId)->name = "Other setup"; }));
    CHECK(doc.project().findSetup(setupId)->name == "Other setup");
}

TEST_CASE("integer arguments fit an int, and a batch's args are objects",
          "[document][commands][edits]") {
    Built f;
    (void)cmd::run(f.doc, "operation.add",
                   Json{{"setup", "Op 1"}, {"type", "drill"}, {"name", "Drill"}});
    CHECK(refused(f.doc, "operation.move", Json{{"operation", "Drill"}, {"index", 1e30}}).path() ==
          "/index");
    CHECK(refused(f.doc, "tool.add",
                  Json{{"type", "drill"}, {"diameter", 3.0}, {"number", 4294967297LL}})
              .path() == "/number");
    CHECK(refused(f.doc, "setup.set", Json{{"setup", "Op 1"}, {"work_offset", -4294967295LL}})
              .path() == "/work_offset");
    CHECK(refused(f.doc, "operation.move", Json{{"operation", "Drill"}, {"index", 0.5}}).path() ==
          "/index");
    try {
        (void)cmd::runBatch(f.doc, Json::array({Json{{"command", "project.set"}, {"args", 5}}}));
        FAIL("a batch with args that are not an object ran");
    } catch (const cmd::CommandError& e) {
        CHECK(e.index() == 0);
    }
}

TEST_CASE("names a command chooses are free; a problem like one there is still added",
          "[document][commands][edits]") {
    Built f;
    const Json a = cmd::run(f.doc, "operation.add", Json{{"setup", "Op 1"}, {"type", "drill"}});
    const Json b = cmd::run(f.doc, "operation.add", Json{{"setup", "Op 1"}, {"type", "drill"}});
    CHECK(a.at("name") != b.at("name"));
    const Json c1 = cmd::run(f.doc, "operation.duplicate", Json{{"operation", a.at("id")}});
    const Json c2 = cmd::run(f.doc, "operation.duplicate", Json{{"operation", a.at("id")}});
    CHECK(c1.at("name") != c2.at("name"));
    const Json s1 = cmd::run(f.doc, "setup.duplicate", Json{{"setup", "Op 1"}});
    const Json s2 = cmd::run(f.doc, "setup.duplicate", Json{{"setup", "Op 1"}});
    CHECK(s1.at("name") == "Op 1 (copy)");
    CHECK(s2.at("name") == "Op 1 (copy 2)");
    // A name given is taken as given (the GUI adds "Pocket" twice), and names refer only
    // while one object has them.
    (void)cmd::run(f.doc, "operation.add",
                   Json{{"setup", "Op 1"}, {"type", "drill"}, {"name", "Same"}});
    (void)cmd::run(f.doc, "operation.add",
                   Json{{"setup", "Op 1"}, {"type", "drill"}, {"name", "Same"}});
    CHECK(refused(f.doc, "operation.set", Json{{"operation", "Same"}, {"comment", "x"}}).path() ==
          "/operation");

    // Two tools of one number is a problem; a third is that problem again, and refused.
    (void)cmd::run(f.doc, "tool.add", Json{{"type", "drill"}, {"diameter", 3.0}});
    (void)cmd::run(f.doc, "tool.add", Json{{"type", "drill"}, {"diameter", 4.0}});
    ::ocam::test::edit(f.doc).modify(
        "same numbers", [](Project& p) { p.tools.tools[1].number = p.tools.tools[0].number; });
    REQUIRE_FALSE(f.doc.project().validate().empty());
    const Json third{{"tool", f.doc.project().tools.tools[2].id.toString()},
                     {"number", f.doc.project().tools.tools[0].number}};
    CHECK_THAT(std::string(refused(f.doc, "tool.set", third).what()),
               ContainsSubstring("would make the project inconsistent"));
}

TEST_CASE("project.check lists problems and picks that broke", "[document][commands][edits]") {
    Built f;
    const Json faces =
        cmd::query(f.doc, "model.faces", Json{{"model", f.model.at("ref")}, {"kind", "cylinder"}});
    (void)cmd::run(f.doc, "operation.add",
                   Json{{"setup", "Op 1"},
                        {"type", "drill"},
                        {"name", "Drill"},
                        {"geometry", {{"set", {faces.at("faces")[0].at("id")}}}}});
    Json check = cmd::query(f.doc, "project.check", Json::object());
    CHECK(check.at("broken").empty());
    // A pick no face matches any more, as after a replace that lost it.
    ::ocam::test::edit(f.doc).modify("lose it", [](Project& p) {
        ShapeRef& r = p.setups.front().operations.front().geometry.front();
        r.index = 9999;
        r.signature.centroid = Vec3(1.0e4, 1.0e4, 1.0e4);
    });
    check = cmd::query(f.doc, "project.check", Json::object());
    REQUIRE(check.at("broken").size() == 1);
    CHECK(check.at("broken")[0].at("operation").at("name") == "Drill");
    CHECK(check.at("broken")[0].at("what") == "geometry");
    CHECK(check.at("ok") == false);
}

TEST_CASE("a pick that broke on the face it kept is repaired by picking that face again",
          "[document][commands][edits]") {
    Built f;
    const Json faces =
        cmd::query(f.doc, "model.faces", Json{{"model", f.model.at("ref")}, {"kind", "cylinder"}});
    const Json face = faces.at("faces")[0].at("id");
    (void)cmd::run(f.doc, "operation.add",
                   Json{{"setup", "Op 1"},
                        {"type", "drill"},
                        {"name", "Drill"},
                        {"geometry", {{"set", {face}}}},
                        {"start_point", face}});
    // The face keeps its index, but no longer looks as it did when it was picked (a replace
    // that changed its size).
    const auto breakIt = [&] {
        ::ocam::test::edit(f.doc).modify("change it", [](Project& p) {
            Operation& op = p.setups.front().operations.front();
            op.geometry.front().signature.centroid = Vec3(1.0e4, 1.0e4, 1.0e4);
            op.startPoint->signature.centroid = Vec3(1.0e4, 1.0e4, 1.0e4);
        });
        REQUIRE(cmd::query(f.doc, "project.check", Json::object()).at("broken").size() == 2);
    };
    const auto repaired = [&] {
        const Json check = cmd::query(f.doc, "project.check", Json::object());
        INFO(check.dump());
        CHECK(check.at("broken").empty());
        CHECK(f.doc.project().setups.front().operations.front().geometry.size() == 1);
    };
    breakIt();
    (void)cmd::run(f.doc, "operation.geometry", Json{{"operation", "Drill"}, {"add", {face}}});
    (void)cmd::run(f.doc, "operation.set", Json{{"operation", "Drill"}, {"start_point", face}});
    repaired();
    breakIt();
    (void)cmd::run(f.doc, "operation.geometry", Json{{"operation", "Drill"}, {"set", {face}}});
    (void)cmd::run(f.doc, "operation.set", Json{{"operation", "Drill"}, {"start_point", face}});
    repaired();
}

TEST_CASE("changing an operation's type drops the parameters the new type lacks; "
          "setup.stock names itself in errors",
          "[document][commands][edits]") {
    Built f;
    (void)cmd::run(f.doc, "operation.add",
                   Json{{"setup", "Op 1"},
                        {"type", "drill"},
                        {"name", "Drill"},
                        {"parameters", {{"peck_depth", 2.0}}}});
    (void)cmd::run(f.doc, "operation.set", Json{{"operation", "Drill"}, {"type", "pocket2d"}});
    const Operation& op = f.doc.project().setups.front().operations.front();
    CHECK_FALSE(op.parameters.contains("peck_depth"));
    CHECK(refused(f.doc, "setup.stock", Json{{"setup", "Op 1"}, {"stock", {{"shape", "nope"}}}})
              .command() == "setup.stock");
}

TEST_CASE("preset overrides: a feed per revolution is per revolution, and rates of 0 or more",
          "[document][commands][edits]") {
    Built f;
    (void)cmd::run(f.doc, "tool.set",
                   Json{{"tool", "6 mm drill"}, {"fields", {{"geometry", {{"flutes", 2}}}}}});
    (void)cmd::run(
        f.doc, "operation.add",
        Json{{"setup", "Op 1"}, {"type", "drill"}, {"name", "Drill"}, {"tool", "6 mm drill"}});
    const auto overrides = [&](const Json& given) {
        return Json{{"operation", "Drill"}, {"preset_overrides", given}};
    };
    // operation.get derives a 2-flute drill's feed per revolution as twice its feed per tooth:
    // setting that back as feed_per_rev_mm would feed it twice as fast. It is refused.
    const cmd::CommandError perRev =
        refused(f.doc, "operation.set", overrides({{"feed_per_rev_mm", 0.2}}));
    CHECK(perRev.path() == "/preset_overrides/feed_per_rev_mm");
    CHECK_THAT(std::string(perRev.what()), ContainsSubstring("feed_per_tooth_mm"));
    CHECK(refused(f.doc, "operation.set",
                  overrides({{"feed_per_tooth_mm", 0.1}, {"feed_per_rev_mm", 0.2}}))
              .path() == "/preset_overrides/feed_per_rev_mm");
    Json op = cmd::run(f.doc, "operation.set", overrides({{"feed_per_tooth_mm", 0.1}}));
    CHECK_THAT(op.at("derived").at("feed_per_rev_mm").get<double>(), WithinAbs(0.2, 1e-12));
    // A drill of no flutes feeds at 0, and shows 0 per revolution next to it (generation's
    // value, not one of a flute it does not have).
    ::ocam::test::edit(f.doc).modify("no flutes", [](Project& p) {
        for (tooling::Tool& t : p.tools.tools) {
            t.mill.flutes = 0;
        }
    });
    const Json none = cmd::query(f.doc, "operation.get", Json{{"operation", "Drill"}});
    CHECK(none.at("derived").at("feed_per_rev_mm").get<double>() == 0.0);
    CHECK(none.at("derived").at("cut_feed_mm_min").get<double>() == 0.0);
    ::ocam::test::edit(f.doc).modify("two flutes", [](Project& p) {
        for (tooling::Tool& t : p.tools.tools) {
            t.mill.flutes = 2;
        }
    });

    // A rate of 0 is a value like any other (ADR-0004, #368): it is set; below 0 is refused,
    // naming the field.
    for (const char* key : {"surface_speed_m_min", "plunge_feed_mm_min", "ramp_feed_mm_min",
                            "lead_feed_mm_min", "link_feed_mm_min", "pull_feed_mm_min"}) {
        INFO(key);
        (void)cmd::run(f.doc, "operation.set", overrides({{key, 0}}));
        const cmd::CommandError negative = refused(f.doc, "operation.set", overrides({{key, -1}}));
        CHECK(negative.path() == std::string("/preset_overrides/") + key);
        CHECK_THAT(std::string(negative.what()), ContainsSubstring("0 or more"));
    }
    const PresetOverrides& zeros =
        f.doc.project().setups.front().operations.front().presetOverrides;
    CHECK(zeros.surfaceSpeed == 0.0);
    CHECK(zeros.plungeFeed == 0.0);
    CHECK(zeros.rampFeed == 0.0);
    CHECK(zeros.leadFeed == 0.0);
    CHECK(zeros.linkFeed == 0.0);
    CHECK(zeros.pullFeed == 0.0);

    // What an agent can set, the program opens again: every override at its least value, 0.
    (void)cmd::run(f.doc, "operation.set",
                   overrides({{"surface_speed_m_min", 0},
                              {"feed_per_tooth_mm", 0},
                              {"axial_depth_mm", 0},
                              {"radial_depth_mm", 0},
                              {"plunge_feed_mm_min", 0},
                              {"ramp_feed_mm_min", 0},
                              {"lead_feed_mm_min", 0},
                              {"link_feed_mm_min", 0},
                              {"part_off_end_feed_per_rev_mm", 0},
                              {"lead_feed_per_rev_mm", 0},
                              {"pull_feed_mm_min", 0}}));
    const auto path = std::filesystem::temp_directory_path() / "oxcam-overrides-test.ocam";
    std::filesystem::remove(path);
    const std::u8string text = path.u8string();
    (void)cmd::runAction(f.doc, "save_as", Json{{"path", std::string(text.begin(), text.end())}});
    CancelToken cancel;
    NullProgress progress;
    const Document reopened = Document::open(path, cancel, progress);
    CHECK(reopened.project().setups.front().operations.front().presetOverrides ==
          f.doc.project().setups.front().operations.front().presetOverrides);
    std::filesystem::remove(path);

    // A turning tool's feed is per revolution: feed_per_rev_mm, and not feed_per_tooth_mm.
    (void)cmd::run(f.doc, "tool.add",
                   Json{{"type", "turning_insert"}, {"name", "Turning"}, {"number", 9}});
    (void)cmd::run(f.doc, "operation.set", Json{{"operation", "Drill"}, {"tool", "Turning"}});
    op = cmd::run(f.doc, "operation.set", overrides({{"feed_per_rev_mm", 0.25}}));
    CHECK(f.doc.project().setups.front().operations.front().presetOverrides.feedPerTooth == 0.25);
    CHECK(refused(f.doc, "operation.set", overrides({{"feed_per_tooth_mm", 0.25}})).path() ==
          "/preset_overrides/feed_per_tooth_mm");
}

TEST_CASE("a type changed through fields drops the old type's parameters, as type does",
          "[document][commands][edits]") {
    Built f;
    (void)cmd::run(f.doc, "operation.add",
                   Json{{"setup", "Op 1"},
                        {"type", "drill"},
                        {"name", "Drill"},
                        {"parameters", {{"peck_depth", 1.5}}}});
    const auto* bore = strategies::findStrategy("bore");
    REQUIRE(bore);
    REQUIRE_FALSE(bore->find("peck_depth"));
    (void)cmd::run(f.doc, "operation.set",
                   Json{{"operation", "Drill"}, {"fields", {{"type", "bore"}}}});
    const Operation& op = f.doc.project().setups.front().operations.front();
    CHECK(op.type == "bore");
    CHECK_FALSE(op.parameters.contains("peck_depth"));
    CHECK(refused(f.doc, "operation.set",
                  Json{{"operation", "Drill"}, {"fields", {{"type", "no_such_type"}}}})
              .path()
              .starts_with("/fields"));
}

TEST_CASE("CodeRabbit review: renames, kept values and explicit parameters",
          "[document][commands][edits]") {
    Built f;
    SECTION("renaming keeps a problem there already, under the new name") {
        // A problem that names the setup: a machine the project does not have.
        ::ocam::test::edit(f.doc).modify("machine",
                                         [](Project& p) { p.setups.front().machine = "gone"; });
        REQUIRE_FALSE(f.doc.project().validate().empty());
        CHECK_NOTHROW(cmd::run(f.doc, "setup.set", Json{{"setup", "Op 1"}, {"name", "First"}}));
        CHECK(f.doc.project().setups.front().name == "First");
    }
    SECTION("a fixture clearance of a setup without fixtures stays through other edits") {
        (void)cmd::run(f.doc, "setup.set",
                       Json{{"setup", "Op 1"}, {"fields", {{"fixture_clearance", 3.0}}}});
        (void)cmd::run(f.doc, "setup.set", Json{{"setup", "Op 1"}, {"name", "Renamed"}});
        CHECK(f.doc.project().setups.front().fixtureClearance == 3.0);
    }
    SECTION("an operation has no Live value of its own: it is the tool's") {
        CHECK_THROWS_AS(cmd::run(f.doc, "operation.add",
                                 Json{{"setup", "Op 1"},
                                      {"type", "drill"},
                                      {"name", "Live"},
                                      {"parameters", {{"live_tool", true}}}}),
                        cmd::CommandError);
    }
    SECTION("a type change by the panel drops the old type's parameters") {
        (void)cmd::run(f.doc, "operation.add",
                       Json{{"setup", "Op 1"},
                            {"type", "drill"},
                            {"name", "Drill"},
                            {"parameters", {{"peck_depth", 2.0}}}});
        CHECK_NOTHROW(cmd::applyChange(f.doc, "Type", [](Project& p) {
            Operation& op = p.setups.front().operations.front();
            op.type = "pocket2d";
            // Only the new type's parameters stay, as the commands keep them.
            const strategies::StrategyInfo& info = *strategies::findStrategy("pocket2d");
            Json kept = Json::object();
            for (const auto& [key, value] : op.parameters.items()) {
                if (info.find(key)) {
                    kept[key] = value;
                }
            }
            op.parameters = kept;
        }));
        CHECK(f.doc.project().setups.front().operations.front().type == "pocket2d");
    }
    SECTION("a project made with a model keeps the name given, even Untitled") {
        const Document named =
            cmd::newProject(Json{{"name", "Untitled"}, {"model", fixture("hole_levels.step")}});
        CHECK(named.project().name == "Untitled");
        const Document unnamed = cmd::newProject(Json{{"model", fixture("hole_levels.step")}});
        CHECK(unnamed.project().name != "Untitled");
    }
}

TEST_CASE("an operation's orientation by command turns the WCS, never moves it",
          "[document][commands][edits][orientation]") {
    Built f;
    (void)cmd::run(f.doc, "operation.add",
                   Json{{"setup", "Op 1"}, {"type", "facing"}, {"name", "Front"}});
    const auto op = [&]() -> const Operation& {
        return f.doc.project().setups.front().operations.front();
    };
    // Turns in degrees: a Tilt of 90 is the front face (the A index of a 4th axis).
    (void)cmd::run(f.doc, "operation.set",
                   Json{{"operation", "Front"}, {"tool_orientation", {{"tilt", 90.0}}}});
    REQUIRE(op().orientation);
    CHECK((op().orientation->zAxis - Vec3(0, -1, 0)).norm() < 1e-12);
    CHECK((op().orientation->xAxis - Vec3(1, 0, 0)).norm() < 1e-12);
    CHECK(operationFrame(op()).translation().isZero());
    // A turn not given stays; the work offset too.
    (void)cmd::run(
        f.doc, "operation.set",
        Json{{"operation", "Front"}, {"tool_orientation", {{"spin", 90.0}, {"work_offset", 2}}}});
    CHECK(std::abs(radToDeg(op().orientation->angles().tilt) - 90.0) < 1e-9);
    CHECK(std::abs(radToDeg(op().orientation->angles().spin) - 90.0) < 1e-9);
    CHECK(op().orientation->workOffset == 2);
    // No origin of its own, and axes or turns, not both.
    CHECK(refused(f.doc, "operation.set",
                  Json{{"operation", "Front"},
                       {"tool_orientation", {{"origin", Json::array({1.0, 2.0, 3.0})}}}})
              .path() == "/tool_orientation/origin");
    CHECK(refused(f.doc, "operation.set",
                  Json{{"operation", "Front"},
                       {"tool_orientation",
                        {{"tilt", 10.0}, {"z_axis", Json::array({0.0, 0.0, 1.0})}}}})
              .path() == "/tool_orientation");
    // The axes, as before.
    (void)cmd::run(f.doc, "operation.set",
                   Json{{"operation", "Front"},
                        {"tool_orientation",
                         {{"z_axis", Json::array({1.0, 0.0, 0.0})},
                          {"x_axis", Json::array({0.0, 1.0, 0.0})}}}});
    CHECK((op().orientation->zAxis - Vec3(1, 0, 0)).norm() < 1e-12);
    CHECK(operationFrame(op()).translation().isZero());
    // {} resets it: the setup's WCS again.
    (void)cmd::run(f.doc, "operation.set",
                   Json{{"operation", "Front"}, {"tool_orientation", Json::object()}});
    CHECK_FALSE(op().orientation);
}

TEST_CASE("a 3D finishing operation's heights change with its boundary left unset",
          "[document][commands][edits]") {
    Built f;
    (void)cmd::run(f.doc, "operation.add",
                   Json{{"setup", "Op 1"}, {"type", "flat3d"}, {"name", "Flats"}});
    const Uuid id = f.doc.project().setups.front().operations.back().id;
    REQUIRE_FALSE(f.doc.project().findOperation(id)->parameters.contains("boundary"));
    // The file writes the boundary while unset ("none"): set through its fields, the operation
    // keeps it unset, so the change is exactly the heights.
    CHECK_NOTHROW(cmd::applyChange(f.doc, "Change operation heights", [&](Project& p) {
        Operation* o = p.findOperation(id);
        o->heights = effectiveHeights(*o);
        o->heights.top.offset += 1.0;
    }));
    CHECK_FALSE(f.doc.project().findOperation(id)->parameters.contains("boundary"));
    // Set in the patch, it is kept.
    (void)cmd::run(
        f.doc, "operation.set",
        Json{{"operation", "Flats"}, {"fields", {{"parameters", {{"boundary", "none"}}}}}});
    CHECK(f.doc.project().findOperation(id)->parameters.value("boundary", "") == "none");
}

TEST_CASE("coolant: the operation's from its preset or its own, one of its machine's options",
          "[document][commands][edits][coolant]") {
    using tooling::Coolant;
    using tooling::CoolantSet;
    Built f;
    const Json holes = cmd::query(f.doc, "model.holes", Json{{"setup", "Op 1"}});
    (void)cmd::run(f.doc, "operation.add",
                   Json{{"setup", "Op 1"},
                        {"type", "drill"},
                        {"name", "Drill"},
                        {"geometry", {{"set", Json::array({holes.at("holes").at(0).at("id")})}}}});
    const auto overrides = [&](const Json& given) {
        return Json{{"operation", "Drill"}, {"preset_overrides", given}};
    };
    const auto op = [&]() -> const Operation& {
        return f.doc.project().setups.front().operations.front();
    };
    // The preset's (a new tool's: flood), until the operation changes it.
    Json got = cmd::query(f.doc, "operation.get", Json{{"operation", "Drill"}});
    CHECK(got.at("coolant").at("coolant") == "flood");
    CHECK(got.at("coolant").at("name") == "Flood");
    CHECK(got.at("coolant").at("on_machine") == true);

    // The machine's options: a built-in machine has flood, mist, air and through the spindle.
    Json setup = cmd::query(f.doc, "setup.get", Json{{"setup", "Op 1"}});
    CHECK(setup.at("machine").at("coolant").at("coolants") ==
          Json::array({"flood", "mist", "air", "through_tool"}));
    CHECK(setup.at("machine").at("coolant").at("options").size() == 5); // and off

    // A combination is one only as a group of the machine.
    cmd::CommandError no =
        refused(f.doc, "operation.set", overrides({{"coolant", "flood+through_tool"}}));
    CHECK(no.path() == "/preset_overrides/coolant");
    CHECK_THAT(std::string(no.what()), ContainsSubstring("has no coolant flood+through_tool"));
    CHECK(refused(f.doc, "operation.set", overrides({{"coolant", "vacuum"}})).path() ==
          "/preset_overrides/coolant");
    CHECK(refused(f.doc, "operation.set", overrides({{"coolant", "fog"}})).path() ==
          "/preset_overrides/coolant");
    const Json machine =
        cmd::run(f.doc, "setup.machine_coolant",
                 Json{{"setup", "Op 1"},
                      {"coolants", Json::array({"flood", "through_tool", "air", "vacuum"})},
                      {"groups",
                       Json::array({Json{{"name", "Flood + TSC"},
                                         {"coolants", Json::array({"through_tool", "flood"})}}})}});
    CHECK(machine.at("options").back().at("name") == "Flood + TSC");
    CHECK(refused(f.doc, "setup.machine_coolant",
                  Json{{"setup", "Op 1"},
                       {"groups", Json::array({Json{{"name", "Mist + air"},
                                                    {"coolants", Json::array({"mist", "air"})}}})}})
              .path() == "/groups");
    got = cmd::run(f.doc, "operation.set",
                   overrides({{"coolant", Json::array({"through_tool", "flood"})}}));
    CHECK(op().presetOverrides.coolant == CoolantSet{Coolant::Flood, Coolant::ThroughTool});
    CHECK(got.at("preset_overrides").at("coolant") == "flood+through_tool");
    CHECK(got.at("coolant").at("name") == "Flood + TSC");

    // It generates, with its coolant; saved and opened again, it is the same.
    const auto generate = [&] {
        CancelToken cancel;
        NullProgress progress;
        return cachedToolpath(f.doc, f.doc.project().setups.front(), op(), cancel, progress);
    };
    CHECK(generate()->coolant == CoolantSet{Coolant::Flood, Coolant::ThroughTool});
    const auto path = std::filesystem::temp_directory_path() / "oxcam-coolant-test.ocam";
    std::filesystem::remove(path);
    const std::u8string text = path.u8string();
    (void)cmd::runAction(f.doc, "save_as", Json{{"path", std::string(text.begin(), text.end())}});
    {
        CancelToken cancel;
        NullProgress progress;
        const Document reopened = Document::open(path, cancel, progress);
        const Operation& again = reopened.project().setups.front().operations.front();
        CHECK(again.presetOverrides.coolant == op().presetOverrides.coolant);
        CHECK(reopened.project().machines == f.doc.project().machines);
    }
    std::filesystem::remove(path);

    // The machine loses the group: the kept toolpath is refused, naming all three.
    (void)cmd::run(f.doc, "setup.machine_coolant",
                   Json{{"setup", "Op 1"}, {"groups", Json::array()}});
    try {
        (void)generate();
        FAIL("expected the coolant to be refused");
    } catch (const Error& e) {
        CHECK_THAT(std::string(e.what()),
                   ContainsSubstring("operation 'Drill' uses coolant Flood + Through spindle, "
                                     "which machine '"));
        CHECK_THAT(std::string(e.what()), ContainsSubstring("as a coolant group"));
    }

    // Reset to preset: no override, the preset's coolant again.
    (void)cmd::run(f.doc, "operation.set", overrides({{"coolant", nullptr}}));
    CHECK(op().presetOverrides.empty());
    CHECK(generate()->coolant == Coolant::Flood);
    // A preset's coolant the machine lacks is refused as well.
    (void)cmd::run(
        f.doc, "preset.set",
        Json{{"tool", "6 mm drill"}, {"preset", "Default"}, {"fields", {{"coolant", "mql"}}}});
    CHECK_THROWS_WITH(generate(), ContainsSubstring("uses coolant MQL"));
}

TEST_CASE("small refusals and an open contour by command (#483)", "[document][commands][edits]") {
    Built f;
    SECTION("a WCS origin Origin from would put back is refused") {
        const cmd::CommandError e =
            refused(f.doc, "setup.set",
                    Json{{"setup", "Op 1"}, {"fields", {{"wcs", {{"origin", {1, 2, 3}}}}}}});
        CHECK(e.path() == "/fields/wcs/origin");
        CHECK_THAT(std::string(e.what()), ContainsSubstring("origin_from"));
    }
    SECTION("geometry for an operation that reads none is refused") {
        (void)cmd::run(f.doc, "operation.add",
                       Json{{"setup", "Op 1"}, {"type", "rotary_pocket"}, {"name", "Wrapped"}});
        const Json faces = cmd::query(f.doc, "model.faces", Json{{"model", f.model.at("ref")}});
        const std::string face = faces.at("faces")[0].at("id").get<std::string>();
        const cmd::CommandError e =
            refused(f.doc, "operation.geometry", Json{{"operation", "Wrapped"}, {"add", {face}}});
        CHECK(e.path() == "/add");
        CHECK_THAT(std::string(e.what()), ContainsSubstring("uses no selected geometry"));
    }
    SECTION("edges picked as one open contour") {
        (void)cmd::run(f.doc, "operation.add",
                       Json{{"setup", "Op 1"}, {"type", "contour2d"}, {"name", "Contour"}});
        const Json edges = cmd::query(f.doc, "model.edges", Json{{"model", f.model.at("ref")}});
        const Json two = {edges.at("edges")[0].at("id"), edges.at("edges")[1].at("id")};
        (void)cmd::run(f.doc, "operation.geometry",
                       Json{{"operation", "Contour"}, {"set", two}, {"open", true}});
        const Operation* op = nullptr;
        for (const Setup& s : f.doc.project().setups) {
            for (const Operation& o : s.operations) {
                if (o.name == "Contour") {
                    op = &o;
                }
            }
        }
        REQUIRE(op);
        REQUIRE(op->geometry.size() == 2);
        CHECK(op->geometry[0].contour == 1);
        CHECK(op->geometry[1].contour == 1);
        CHECK(refused(f.doc, "operation.geometry", Json{{"operation", "Contour"}, {"open", true}})
                  .path() == "/open");
    }
}
