// SPDX-FileCopyrightText: OxCAM contributors
// SPDX-License-Identifier: GPL-3.0-or-later
//
// The commands of ADR-0010 phase 5: what a project carries besides its setups (holders, machines,
// posts, workholding, lathe fittings), setup.move and setup.workholding, model.import of a file
// the GUI imported in the background, the property panel's changes of those (applyChange), the
// tool-library commands, and the face-to-edge query (on_face, loop_of). Each edit is one undo
// step that undo and redo restore exactly; a refusal changes nothing.

#include "DocumentProbe.hpp"

#include <ocam/cad/SubShape.hpp>
#include <ocam/document/Commands.hpp>
#include <ocam/document/GeometryIds.hpp>
#include <ocam/document/LatheFitting.hpp>
#include <ocam/document/PostSetup.hpp>
#include <ocam/document/Workholding.hpp>
#include <ocam/foundation/Cancel.hpp>
#include <ocam/foundation/Error.hpp>
#include <ocam/foundation/Json.hpp>
#include <ocam/foundation/Progress.hpp>
#include <ocam/foundation/Units.hpp>
#include <ocam/machine/Machine.hpp>
#include <ocam/tooling/ToolLibrary.hpp>

#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_string.hpp>

#include <algorithm>
#include <filesystem>
#include <string>
#include <vector>

using namespace ocam;
using namespace ocam::document;
namespace cmd = ocam::document::commands;
using Catch::Matchers::ContainsSubstring;

namespace {

const std::filesystem::path kFixtures = OCAM_FIXTURE_DIR;
const std::filesystem::path kData = std::filesystem::path(OCAM_SOURCE_DIR) / "data";

std::string utf8(const std::filesystem::path& p) {
    const std::u8string text = p.u8string();
    return {text.begin(), text.end()};
}

/// Runs an edit; undo puts the project back exactly, redo makes it again exactly.
Json exactly(Document& doc, std::string_view name, const Json& args) {
    const Project before = doc.project();
    const Json result = cmd::run(doc, name, args);
    const Project after = doc.project();
    INFO(name);
    CHECK_FALSE(after == before);
    doc.undo();
    CHECK(doc.project() == before);
    doc.redo();
    CHECK(doc.project() == after);
    return result;
}

/// Runs an edit expecting a refusal that changes nothing; returns it.
cmd::CommandError refused(Document& doc, std::string_view name, const Json& args) {
    const Project before = doc.project();
    const std::string step = doc.undoLabel();
    try {
        (void)cmd::run(doc, name, args);
    } catch (const cmd::CommandError& e) {
        CHECK(doc.project() == before);
        CHECK(doc.undoLabel() == step);
        return e;
    }
    FAIL("expected " << name << " to be refused");
    return cmd::CommandError(ErrorCode::Internal, "", "", "");
}

/// A plate with a setup, by commands.
Document plate() {
    Document doc = cmd::newProject(Json{{"name", "Plate"}});
    (void)cmd::run(doc, "model.import", Json{{"path", utf8(kFixtures / "hole_levels.step")}});
    (void)cmd::run(doc, "setup.add", Json{{"name", "Op 1"}});
    return doc;
}

Json holderForm(const tooling::Holder& h) {
    tooling::ToolLibrary lib;
    lib.holders.push_back(h);
    return tooling::toJson(lib).at("holders").at(0);
}

} // namespace

TEST_CASE("holders: added, changed and removed by command", "[document][commands][items]") {
    const Document withHolders = Document::open(kFixtures / "holders_project.ocam");
    REQUIRE_FALSE(withHolders.project().tools.holders.empty());
    tooling::Holder holder = withHolders.project().tools.holders.front();
    holder.id = Uuid::generate();
    Document doc = plate();

    const Json added = exactly(doc, "holder.add", Json{{"fields", holderForm(holder)}});
    CHECK(added.at("id") == holder.id.toString());
    CHECK(*doc.project().tools.findHolder(holder.id) == holder);
    (void)exactly(doc, "holder.set", Json{{"holder", holder.id.toString()}, {"name", "BT40 ER32"}});
    CHECK(doc.project().tools.findHolder(holder.id)->name == "BT40 ER32");
    CHECK_THAT(refused(doc, "holder.add", Json{{"fields", holderForm(holder)}}).what(),
               ContainsSubstring("already"));
    CHECK(refused(doc, "holder.set",
                  Json{{"holder", "BT40 ER32"}, {"fields", {{"id", Uuid::generate().toString()}}}})
              .path() == "/fields/id");

    // One a tool uses stays.
    const Json tool = cmd::run(doc, "tool.add", Json{{"type", "drill"}, {"diameter", 6.0}});
    (void)cmd::run(doc, "tool.set",
                   Json{{"tool", tool.at("id")}, {"fields", {{"holder", holder.id.toString()}}}});
    CHECK_THAT(refused(doc, "holder.remove", Json{{"holder", "BT40 ER32"}}).what(),
               ContainsSubstring("used by tool T"));
    (void)cmd::run(doc, "tool.remove", Json{{"tool", tool.at("id")}});
    (void)exactly(doc, "holder.remove", Json{{"holder", "BT40 ER32"}});
    CHECK(doc.project().tools.holders.empty());
}

TEST_CASE("machines: from a machine file with its models, by command",
          "[document][commands][items]") {
    Document doc = plate();
    const Json added = exactly(
        doc, "machine.add", Json{{"library", utf8(kFixtures / "machines" / "trunnion-demo.json")}});
    const std::string id = added.at("id").get<std::string>();
    REQUIRE(doc.project().machines.size() == 1);
    const auto loaded = [&] {
        const machine::Machine& m = doc.project().machines.front();
        return !m.model.parts.empty() &&
               std::all_of(m.model.parts.begin(), m.model.parts.end(),
                           [](const machine::ModelPart& p) { return p.geometry != nullptr; });
    };
    CHECK(loaded());
    CHECK_THAT(refused(doc, "machine.add",
                       Json{{"library", utf8(kFixtures / "machines" / "trunnion-demo.json")}})
                   .what(),
               ContainsSubstring("already"));
    // Fields with a library would not be read: refused, not ignored.
    CHECK(refused(doc, "machine.add",
                  Json{{"library", utf8(kFixtures / "machines" / "trunnion-demo.json")},
                       {"fields", {{"name", "Mine"}}}})
              .path() == "/fields");

    // Changed by its file form: its models stay loaded.
    (void)exactly(doc, "machine.set", Json{{"machine", id}, {"name", "Trunnion (shop)"}});
    CHECK(doc.project().machines.front().name == "Trunnion (shop)");
    CHECK(loaded());
    CHECK(refused(doc, "machine.set", Json{{"machine", id}, {"fields", {{"axes", "x"}}}}).path() ==
          "/fields");

    (void)cmd::run(doc, "setup.set", Json{{"setup", "Op 1"}, {"machine", id}});
    CHECK_THAT(refused(doc, "machine.remove", Json{{"machine", id}}).what(),
               ContainsSubstring("setup Op 1"));
    (void)cmd::run(doc, "setup.set", Json{{"setup", "Op 1"}, {"machine", ""}});
    (void)exactly(doc, "machine.remove", Json{{"machine", "Trunnion (shop)"}});
    CHECK(doc.project().machines.empty());
    CHECK(refused(doc, "machine.add", Json{{"library", utf8(kFixtures / "nope.json")}}).path() ==
          "/library");
}

TEST_CASE("posts: a JavaScript post copied into the project, by command",
          "[document][commands][items]") {
    Document doc = plate();
    const std::filesystem::path file = kData / "posts" / "fanuc-generic-mill.js";
    (void)exactly(doc, "post.add", Json{{"path", utf8(file)}});
    REQUIRE(doc.project().posts.size() == 1);
    CHECK(doc.project().posts.front().file == "fanuc-generic-mill.js");
    CHECK(doc.project().posts.front().source == readFileBytes(file));
    // A setup posts with it by its manifest id: it stays while the setup does.
    (void)cmd::run(
        doc, "setup.set",
        Json{{"setup", "Op 1"},
             {"fields", {{"post", {{"id", "fanuc-generic-mill"}, {"source", "project"}}}}}});
    CHECK_THAT(refused(doc, "post.remove", Json{{"post", "fanuc-generic-mill.js"}}).what(),
               ContainsSubstring("setup Op 1"));
    (void)cmd::run(doc, "setup.set", Json{{"setup", "Op 1"}, {"fields", {{"post", nullptr}}}});
    const std::string mine = readFileBytes(file) + "// mine\n";
    (void)exactly(doc, "post.set",
                  Json{{"post", "fanuc-generic-mill.js"}, {"fields", {{"source", mine}}}});
    CHECK(doc.project().posts.front().source == mine);
    CHECK(
        refused(doc, "post.add", Json{{"fields", {{"file", "a/b.js"}, {"source", "x"}}}}).path() ==
        "/fields");
    CHECK(refused(doc, "post.set",
                  Json{{"post", "fanuc-generic-mill.js"}, {"fields", {{"file", "other.js"}}}})
              .path() == "/fields/file");
    const std::string second = readFileBytes(kData / "posts" / "fanuc-generic-lathe.js");
    (void)exactly(doc, "post.add", Json{{"fields", {{"file", "second.js"}, {"source", second}}}});
    (void)exactly(doc, "post.remove", Json{{"post", "second.js"}});
    CHECK(doc.project().posts.size() == 1);
}

TEST_CASE("workholding: a template from its library file, placed in a setup, by command",
          "[document][commands][items]") {
    Document doc = plate();
    const std::string vise = utf8(kFixtures / "vise.ocamhold");
    const Json added = exactly(doc, "workholding.add", Json{{"library", vise}});
    const std::string id = added.at("id").get<std::string>();
    REQUIRE(doc.project().workholdings.size() == 1);
    for (const WorkholdingPart& b : doc.project().workholdings.front().parts) {
        CHECK(doc.modelData(b.sha256) != nullptr);
    }
    (void)exactly(doc, "workholding.set", Json{{"workholding", id}, {"name", "Shop vise"}});
    CHECK(doc.project().workholdings.front().name == "Shop vise");

    (void)exactly(doc, "setup.workholding", Json{{"setup", "Op 1"}, {"workholding", id}});
    REQUIRE(doc.project().setups.front().workholding);
    CHECK(doc.project().setups.front().workholding->templateId.toString() == id);
    CHECK_THAT(refused(doc, "workholding.remove", Json{{"workholding", id}}).what(),
               ContainsSubstring("setup Op 1"));
    CHECK(refused(doc, "setup.workholding", Json{{"setup", "Op 1"}, {"jaw_set", id}}).path() ==
          "/jaw_set");

    // Taken away: the template no setup uses goes too.
    (void)exactly(doc, "setup.workholding", Json{{"setup", "Op 1"}, {"workholding", ""}});
    CHECK_FALSE(doc.project().setups.front().workholding);
    CHECK(doc.project().workholdings.empty());

    // From the library file straight into the setup.
    (void)exactly(doc, "setup.workholding", Json{{"setup", "Op 1"}, {"library", vise}});
    CHECK(doc.project().workholdings.size() == 1);

    // A template whose body file the project has not is refused.
    Json form = toJson(doc.project().workholdings.front());
    form["id"] = Uuid::generate().toString();
    form["parts"][0]["sha256"] = std::string(64, 'a');
    CHECK_THAT(refused(doc, "workholding.add", Json{{"fields", form}}).what(),
               ContainsSubstring("is not in the project"));
}

TEST_CASE("lathe fittings: from the examples, by command", "[document][commands][items]") {
    Document doc = plate();
    REQUIRE_FALSE(builtinFittings().empty());
    const LatheFitting& example = builtinFittings().front().fitting;
    (void)exactly(doc, "fitting.add", Json{{"source", example.name}});
    REQUIRE(doc.project().fittings.size() == 1);
    CHECK(doc.modelData(example.sha256) != nullptr);
    (void)exactly(doc, "fitting.set",
                  Json{{"fitting", example.id.toString()}, {"name", "Block A"}});
    CHECK(refused(doc, "fitting.add", Json{{"source", "no such fitting"}}).path() == "/source");
    CHECK(refused(doc, "fitting.add", Json{{"library", utf8(kFixtures)}}).path() == "/library");
    (void)exactly(doc, "fitting.remove", Json{{"fitting", "Block A"}});
    CHECK(doc.project().fittings.empty());
}

TEST_CASE("setups are reordered by command", "[document][commands][items]") {
    Document doc = plate();
    (void)cmd::run(doc, "setup.add", Json{{"name", "Op 2"}});
    // A new setup carries on from the one before it, so it cannot go before it.
    CHECK_THAT(refused(doc, "setup.move", Json{{"setup", "Op 2"}, {"index", 0}}).what(),
               ContainsSubstring("stock must come from an earlier setup"));
    (void)cmd::run(
        doc, "setup.stock",
        Json{{"setup", "Op 2"},
             {"stock", {{"shape", "box"}, {"size", "fixed"}, {"box_size", {50, 50, 20}}}}});
    (void)exactly(doc, "setup.move", Json{{"setup", "Op 2"}, {"index", 0}});
    CHECK(doc.project().setups.front().name == "Op 2");
    CHECK(refused(doc, "setup.move", Json{{"setup", "Op 2"}, {"index", -1}}).path() == "/index");
}

TEST_CASE("model.import takes a file the document has imported already",
          "[document][commands][items]") {
    Document doc = plate();
    CancelToken cancel;
    NullProgress progress;
    const std::filesystem::path step = kFixtures / "block_pocket.step";
    ImportedModel imported = importModelFile(step, cancel, progress);
    const std::string sha = imported.sha256;
    doc.keepImported(std::move(imported));
    CHECK(doc.project().models.size() == 1); // kept, not added
    const Json fixture = exactly(
        doc, "model.import", Json{{"path", utf8(step)}, {"name", "Clamp"}, {"fixture_of", "Op 1"}});
    REQUIRE(doc.project().models.size() == 2);
    CHECK(doc.project().models.back().sha256 == sha);
    const Uuid fixtureId = *Uuid::parse(fixture.at("id").get<std::string>());
    CHECK(doc.project().setups.front().fixtures == std::vector<Uuid>{fixtureId});
    CHECK(refused(doc, "model.import", Json{{"path", utf8(step)}, {"fixture_of", "Op 9"}}).path() ==
          "/fixture_of");
}

TEST_CASE("the editors' changes of what a project carries run as commands",
          "[document][commands][items][edits]") {
    Document byCommands = Document::open(kFixtures / "holders_project.ocam");
    Document byModify = byCommands.snapshot();
    const auto both = [&](const std::string& label, const std::function<void(Project&)>& change) {
        CHECK_NOTHROW(cmd::applyChange(byCommands, label, change));
        ::ocam::test::edit(byModify).modify(label, change);
        CHECK(byCommands.project() == byModify.project());
        CHECK(byCommands.undoLabel() == label);
    };
    REQUIRE(byCommands.project().tools.tools.size() >= 2);
    const Uuid copyId = Uuid::generate(); // the same in both runs
    both("Edit project tools", [&](Project& p) {
        tooling::Tool copy = p.tools.tools.front();
        copy.id = copyId;
        copy.number = p.tools.nextFreeNumber();
        copy.name = "Copy";
        p.tools.tools.push_back(copy);
        p.tools.tools.front().name = "Renamed";
        std::swap(p.tools.tools[0].number, p.tools.tools[1].number);
    });
    const std::string post = readFileBytes(kData / "posts" / "fanuc-generic-mill.js");
    both("Add post", [&](Project& p) { p.posts.push_back({"mine.js", post}); });
    both("Edit post", [&](Project& p) { p.posts.back().source = post + "// changed\n"; });
    byCommands.keepFittingFile(builtinFittings().front());
    byModify.keepFittingFile(builtinFittings().front());
    both("Use fitting",
         [](Project& p) { p.fittings.push_back(builtinFittings().front().fitting); });

    // A deleted tool leaves its operations without one, as tool.remove does.
    const Uuid gone = byCommands.project().tools.tools.front().id;
    cmd::applyChange(byCommands, "Delete tool", [&](Project& p) {
        std::erase_if(p.tools.tools, [&](const tooling::Tool& t) { return t.id == gone; });
    });
    for (const Setup& s : byCommands.project().setups) {
        for (const Operation& op : s.operations) {
            CHECK(op.toolId != gone);
        }
    }

    // A change the commands cannot make is refused, changing nothing.
    const Project before = byCommands.project();
    CHECK_THROWS_AS(
        cmd::applyChange(byCommands, "Add setup", [](Project& p) { p.setups.push_back(Setup{}); }),
        Error);
    CHECK(byCommands.project() == before);
}

TEST_CASE("tool-library commands edit a library file, outside any project",
          "[document][commands][toollib]") {
    const std::filesystem::path dir =
        std::filesystem::temp_directory_path() / "oxcam-toollib-commands";
    std::filesystem::remove_all(dir);
    std::filesystem::create_directories(dir);
    const std::filesystem::path file = dir / "shop.ocamtools";

    CHECK(cmd::runLibrary(file, "toollib.new", Json{{"name", "Shop"}}).at("name") == "Shop");
    CHECK_THROWS_AS(cmd::runLibrary(file, "toollib.new", Json::object()), cmd::CommandError);
    const Json drill = cmd::runLibrary(
        file, "toollib.add", Json{{"type", "drill"}, {"diameter", 6.8}, {"name", "6.8 drill"}});
    CHECK(drill.at("number") == 1);
    (void)cmd::runLibrary(file, "toollib.add", Json{{"type", "flat_end_mill"}, {"number", 4}});
    (void)cmd::runLibrary(file, "toollib.set", Json{{"tool", "T1"}, {"name", "Jobber 6.8"}});
    (void)cmd::runLibrary(file, "toollib.set", Json{{"name", "Shop tools"}});
    tooling::ToolLibrary lib = tooling::loadToolLibrary(file);
    CHECK(lib.name == "Shop tools");
    CHECK(lib.tools.size() == 2);
    CHECK(lib.findToolByNumber(1)->name == "Jobber 6.8");

    // A refusal writes nothing.
    const std::string bytes = readFileBytes(file);
    CHECK_THROWS_AS(cmd::runLibrary(file, "toollib.add", Json{{"type", "drill"}, {"number", -1}}),
                    cmd::CommandError);
    CHECK_THROWS_AS(cmd::runLibrary(file, "toollib.remove", Json{{"tool", "T9"}}),
                    cmd::CommandError);
    CHECK_THROWS_AS(cmd::runLibrary(file, "tool.add", Json{{"type", "drill"}}), cmd::CommandError);
    CHECK(readFileBytes(file) == bytes);
    Document doc = plate();
    CHECK_THROWS_AS(cmd::run(doc, "toollib.add", Json{{"type", "drill"}}), cmd::CommandError);

    (void)cmd::runLibrary(file, "toollib.remove", Json{{"tool", "T4"}});
    CHECK(tooling::loadToolLibrary(file).tools.size() == 1);

    // The window's save: the commands that make what it edited, the file's id kept.
    const Document withHolders = Document::open(kFixtures / "holders_project.ocam");
    tooling::ToolLibrary edited = tooling::loadToolLibrary(file);
    edited.holders.push_back(withHolders.project().tools.holders.front());
    tooling::Tool second = edited.tools.front();
    second.id = Uuid::generate();
    second.number = 2;
    second.name = "Second";
    edited.tools.push_back(second);
    std::swap(edited.tools[0].number, edited.tools[1].number);
    edited.name = "Renamed";
    cmd::saveLibraryChange(file, edited);
    CHECK(tooling::loadToolLibrary(file) == edited);

    // A new file from the window.
    const std::filesystem::path other = dir / "other.ocamtools";
    cmd::saveLibraryChange(other, edited);
    CHECK(tooling::loadToolLibrary(other) == edited);
    std::filesystem::remove_all(dir);
}

TEST_CASE("the edges of a face, and an outline from one edge", "[document][commands][geometry]") {
    Document doc = cmd::newProject(Json{{"name", "Pocket"}});
    const Json model =
        cmd::run(doc, "model.import", Json{{"path", utf8(kFixtures / "block_pocket.step")}});
    (void)cmd::run(doc, "setup.add", Json{{"name", "Op 1"}});
    const cad::Model& m = *doc.model(doc.project().models.front().id);

    // The top face, around the pocket: its outline and the pocket's.
    const Json faces = cmd::query(doc, "model.faces",
                                  Json{{"model", model.at("id")},
                                       {"kind", "plane"},
                                       {"near", {0.0, 0.0, 1000.0}},
                                       {"limit", 1}});
    const std::string top = faces.at("faces").at(0).at("id").get<std::string>();
    const int topIndex = parseGeometryId(top)->index;
    const std::vector<std::vector<int>> loops = cad::faceEdgeLoops(m, topIndex);
    REQUIRE(loops.size() == 2);
    const std::string prefix = top.substr(0, top.rfind(':') + 1);
    const auto edgeId = [&](int index) {
        return prefix + "e" + std::to_string(index);
    };

    const Json edges =
        cmd::query(doc, "model.edges", Json{{"model", model.at("id")}, {"on_face", top}});
    const std::vector<int> onTop = cad::faceEdges(m, topIndex);
    CHECK(edges.at("total").get<std::size_t>() == loops[0].size() + loops[1].size());
    CHECK(onTop.size() == loops[0].size() + loops[1].size());
    for (const Json& e : edges.at("edges")) {
        const int index = parseGeometryId(e.at("id").get<std::string>())->index;
        CHECK(std::find(onTop.begin(), onTop.end(), index) != onTop.end());
    }

    (void)cmd::run(doc, "tool.add", Json{{"type", "flat_end_mill"}, {"diameter", 6.0}});
    const auto outline = [&](const std::string& name, const Json& geometry) {
        Json args{{"setup", "Op 1"}, {"type", "contour2d"}, {"name", name}};
        (void)cmd::run(doc, "operation.add", args);
        Json select = geometry;
        select["operation"] = name;
        (void)exactly(doc, "operation.geometry", select);
        std::vector<int> picked;
        for (const Setup& s : doc.project().setups) {
            for (const Operation& op : s.operations) {
                if (op.name == name) {
                    for (const ShapeRef& r : op.geometry) {
                        picked.push_back(r.index);
                    }
                }
            }
        }
        std::sort(picked.begin(), picked.end());
        return picked;
    };
    const auto sorted = [](std::vector<int> v) {
        std::sort(v.begin(), v.end());
        return v;
    };
    // As a click selects: the loop of the face across the tool axis, without loop_face.
    CHECK(outline("Outside", Json{{"loop_of", edgeId(loops[0][0])}}) == sorted(loops[0]));
    CHECK(outline("Pocket", Json{{"loop_of", edgeId(loops[1][0])}}) == sorted(loops[1]));
    // The face's inner loop, named by the face.
    CHECK(outline("Pocket 2", Json{{"loop_of", edgeId(loops[1][1])}, {"loop_face", top}}) ==
          sorted(loops[1]));

    CHECK(refused(doc, "operation.geometry", Json{{"operation", "Outside"}, {"loop_of", top}})
              .path() == "/loop_of");
    CHECK(refused(doc, "operation.geometry", Json{{"operation", "Outside"}, {"loop_face", top}})
              .path() == "/loop_face");
    // An outline edge that does not bound the face named.
    const Json walls = cmd::query(doc, "model.faces",
                                  Json{{"model", model.at("id")},
                                       {"kind", "plane"},
                                       {"near", {0.0, 0.0, -1000.0}},
                                       {"limit", 1}});
    CHECK(refused(doc, "operation.geometry",
                  Json{{"operation", "Outside"},
                       {"loop_of", edgeId(loops[1][0])},
                       {"loop_face", walls.at("faces").at(0).at("id")}})
              .path() == "/loop_of");
    // Ids of another revision of the model, and an edge where a face is meant: refused.
    const std::string stale = model.at("ref").get<std::string>() + "@000000:";
    CHECK(refused(doc, "operation.geometry",
                  Json{{"operation", "Outside"}, {"loop_of", stale + "e1"}})
              .path() == "/loop_of");
    CHECK_THROWS_AS(
        cmd::query(doc, "model.edges", Json{{"model", model.at("id")}, {"on_face", stale + "f1"}}),
        cmd::CommandError);
    CHECK_THROWS_AS(cmd::query(doc, "model.edges",
                               Json{{"model", model.at("id")}, {"on_face", edgeId(loops[0][0])}}),
                    cmd::CommandError);
}

TEST_CASE("a round face's edges: its seam once", "[document][commands][geometry]") {
    Document doc = cmd::newProject(Json{{"name", "Holes"}});
    const Json model =
        cmd::run(doc, "model.import", Json{{"path", utf8(kFixtures / "hole_levels.step")}});
    const cad::Model& m = *doc.model(doc.project().models.front().id);
    const Json faces =
        cmd::query(doc, "model.faces", Json{{"model", model.at("id")}, {"kind", "cylinder"}});
    REQUIRE(faces.at("total").get<int>() > 0);
    const std::string wall = faces.at("faces").at(0).at("id").get<std::string>();
    std::vector<int> edges = cad::faceEdges(m, parseGeometryId(wall)->index);
    const std::size_t count = edges.size();
    std::sort(edges.begin(), edges.end());
    CHECK(std::unique(edges.begin(), edges.end()) == edges.end());
    CHECK(cmd::query(doc, "model.edges", Json{{"model", model.at("id")}, {"on_face", wall}})
              .at("total")
              .get<std::size_t>() == count);
}

TEST_CASE("tool values the file form does not give back exactly apply and save",
          "[document][commands][toollib]") {
    // 64 m/min as the GUI keeps it (mm/s), and 75 degrees: m/min and back, or degrees and
    // back, is not always the same double.
    const auto odd = [](tooling::Tool& t) {
        REQUIRE_FALSE(t.presets.empty());
        t.presets.front().surfaceSpeed = 64.0 / 0.06;
        t.presets.front().rampAngle = degToRad(75.0);
        t.insert.cuttingEdgeAngle = degToRad(75.0);
        t.insert.reliefAngle = degToRad(69.0);
    };
    Document doc = Document::open(kFixtures / "holders_project.ocam");
    const Uuid id = doc.project().tools.tools.front().id;
    CHECK_NOTHROW(cmd::applyChange(doc, "Edit project tools",
                                   [&](Project& p) { odd(*p.tools.findTool(id)); }));
    CHECK(doc.undoLabel() == "Edit project tools");
    for (const double mPerMin : {65.0, 130.0, 257.0, 260.0}) {
        CHECK_NOTHROW(cmd::applyChange(doc, "Edit project tools", [&](Project& p) {
            p.tools.findTool(id)->presets.front().surfaceSpeed = mPerMin / 0.06;
        }));
        // A later edit of the same tool.
        CHECK_NOTHROW(cmd::applyChange(doc, "Edit project tools",
                                       [&](Project& p) { p.tools.findTool(id)->name += "+"; }));
    }

    const std::filesystem::path dir =
        std::filesystem::temp_directory_path() / "oxcam-toollib-round-trip";
    std::filesystem::remove_all(dir);
    std::filesystem::create_directories(dir);
    const std::filesystem::path file = dir / "odd.ocamtools";
    tooling::ToolLibrary lib = doc.project().tools;
    tooling::ToolLibrary written = cmd::saveLibraryChange(file, lib);
    CHECK(written == tooling::loadToolLibrary(file));
    odd(lib.tools.front());
    lib.tools.front().presets.front().surfaceSpeed = 850.0 * 0.3048 / 0.06; // 850 ft/min
    CHECK_NOTHROW(written = cmd::saveLibraryChange(file, lib));
    CHECK(written == tooling::loadToolLibrary(file));
    CHECK_FALSE(cmd::libraryFileChanged(file, written));

    // Checked as the file is read to be written: a change since it was opened is refused,
    // writing nothing.
    tooling::ToolLibrary elsewhere = written;
    elsewhere.name = "changed by an agent";
    tooling::saveToolLibrary(elsewhere, file);
    lib.name = "the window's";
    CHECK_THROWS_AS(cmd::saveLibraryChange(file, lib, &written), cmd::LibraryFileChanged);
    CHECK(tooling::loadToolLibrary(file).name == "changed by an agent");

    // Saved as another library's file: this one replaces it, keeping its own id.
    tooling::ToolLibrary other;
    other.id = Uuid::generate();
    other.name = "another library";
    const std::filesystem::path otherFile = dir / "other.ocamtools";
    tooling::saveToolLibrary(other, otherFile);
    REQUIRE(lib.id != other.id);
    written = cmd::saveLibraryChange(otherFile, lib, nullptr, true);
    CHECK(written.id == lib.id);
    CHECK(tooling::loadToolLibrary(otherFile).id == lib.id);
    CHECK(tooling::loadToolLibrary(otherFile).tools.size() == lib.tools.size());
    std::filesystem::remove_all(dir);
}

TEST_CASE("clearing a tool's or a holder's optional fields applies and saves",
          "[document][commands][toollib]") {
    Document doc = Document::open(kFixtures / "holders_project.ocam");
    const tooling::Tool* held = nullptr;
    for (const tooling::Tool& t : doc.project().tools.tools) {
        if (t.holderId) {
            held = &t;
        }
    }
    REQUIRE(held);
    const Uuid id = held->id;
    const Uuid holderId = *held->holderId;
    const auto holderOf = [&](tooling::ToolLibrary& tools) -> tooling::Holder& {
        return *std::find_if(tools.holders.begin(), tools.holders.end(),
                             [&](const tooling::Holder& h) { return h.id == holderId; });
    };
    const auto fill = [&](tooling::ToolLibrary& tools) {
        tooling::Tool& t = *tools.findTool(id);
        t.productUrl = "https://example.com/tool";
        t.insertUrl = "https://example.com/insert";
        t.live = true;
        t.unit = LengthUnit::Inch;
        holderOf(tools).vendor = "Maker";
        holderOf(tools).partNumber = "H-1";
    };
    const auto clear = [&](tooling::ToolLibrary& tools) {
        tooling::Tool& t = *tools.findTool(id);
        t.holderId.reset();
        t.productUrl.clear();
        t.insertUrl.clear();
        t.live = false;
        t.unit = LengthUnit::Millimeter;
        holderOf(tools).vendor.clear();
        holderOf(tools).partNumber.clear();
    };
    CHECK_NOTHROW(cmd::applyChange(doc, "Edit project tools", [&](Project& p) { fill(p.tools); }));
    CHECK_NOTHROW(cmd::applyChange(doc, "Edit project tools", [&](Project& p) { clear(p.tools); }));
    const tooling::Tool& t = *doc.project().tools.findTool(id);
    CHECK_FALSE(t.holderId);
    CHECK_FALSE(t.live);
    CHECK(t.productUrl.empty());
    CHECK(doc.project().tools.findHolder(holderId)->vendor.empty());

    // A tool new to the project with what a new tool has and it has not.
    tooling::Tool fresh = tooling::makeDefaultTool(tooling::ToolType::FlatEndMill, 40);
    fresh.name = "Bare";
    CHECK_NOTHROW(cmd::applyChange(doc, "Edit project tools",
                                   [&](Project& p) { p.tools.tools.push_back(fresh); }));

    const std::filesystem::path dir =
        std::filesystem::temp_directory_path() / "oxcam-toollib-clear";
    std::filesystem::remove_all(dir);
    std::filesystem::create_directories(dir);
    const std::filesystem::path file = dir / "clear.ocamtools";
    Document source = Document::open(kFixtures / "holders_project.ocam");
    tooling::ToolLibrary lib = source.project().tools;
    (void)cmd::saveLibraryChange(file, lib);
    fill(lib);
    CHECK_NOTHROW(cmd::saveLibraryChange(file, lib));
    clear(lib);
    tooling::ToolLibrary written;
    CHECK_NOTHROW(written = cmd::saveLibraryChange(file, lib));
    CHECK_FALSE(written.findTool(id)->holderId);
    CHECK_FALSE(written.findTool(id)->live);

    // A number another tool has, and no number: a library's tools get theirs in the project that
    // uses them (DL-0110), so the window and an agent's command both save them.
    lib = written;
    lib.tools.back().number = lib.tools.front().number;
    CHECK_NOTHROW(written = cmd::saveLibraryChange(file, lib));
    CHECK_NOTHROW(cmd::runLibrary(file, "toollib.add",
                                  Json{{"type", "drill"}, {"number", lib.tools.front().number}}));
    CHECK(
        cmd::runLibrary(file, "toollib.add", Json{{"type", "drill"}, {"number", 0}}).at("number") ==
        0);
    // The number alone no longer says which tool is meant.
    CHECK_THROWS_AS(cmd::runLibrary(file, "toollib.set",
                                    Json{{"tool", "T" + std::to_string(lib.tools.front().number)},
                                         {"name", "Which"}}),
                    cmd::CommandError);
    CHECK(cmd::libraryFileChanged(file, source.project().tools));
    std::filesystem::remove_all(dir);
}

TEST_CASE("a library's folders are saved by the window and set by commands",
          "[document][commands][toollib][folders]") {
    const std::filesystem::path dir =
        std::filesystem::temp_directory_path() / "oxcam-toollib-folders";
    std::filesystem::remove_all(dir);
    std::filesystem::create_directories(dir);
    const std::filesystem::path file = dir / "folders.ocamtools";

    // The window's save of a library as an import leaves it: folders, one of them empty, tools
    // that share a number and tools without one.
    tooling::ToolLibrary lib;
    lib.id = Uuid::generate();
    lib.name = "Imported";
    for (const char* folder : {"Drills/Carbide", "Drills/Carbide", "End mills", ""}) {
        tooling::Tool t = tooling::makeDefaultTool(tooling::ToolType::FlatEndMill, 1);
        t.number = lib.tools.size() < 2 ? 1 : 0;
        t.name = "Tool " + std::to_string(lib.tools.size());
        t.folder = folder;
        lib.tools.push_back(t);
    }
    lib.folders = {"Empty"};
    lib.normalizeFolders();
    REQUIRE(lib.folders ==
            std::vector<std::string>{"Drills", "Drills/Carbide", "Empty", "End mills"});
    tooling::ToolLibrary written;
    REQUIRE_NOTHROW(written = cmd::saveLibraryChange(file, lib));
    CHECK(written == tooling::loadToolLibrary(file));
    CHECK(written.folders == lib.folders);
    CHECK(written.tools.at(1).folder == "Drills/Carbide");
    CHECK(written.tools.at(3).number == 0);

    // Edited again: a folder renamed with its tools, one deleted, a tool moved.
    lib = written;
    lib.moveFolder("Drills", "Hole making");
    lib.removeFolder("Empty");
    lib.tools.at(3).folder = lib.addFolder("End mills/Long");
    REQUIRE_NOTHROW(written = cmd::saveLibraryChange(file, lib, &written));
    CHECK(written == tooling::loadToolLibrary(file));
    CHECK(written.folders == std::vector<std::string>{"End mills", "End mills/Long", "Hole making",
                                                      "Hole making/Carbide"});
    CHECK(written.tools.at(0).folder == "Hole making/Carbide");

    // An agent's commands: a tool's folder is a field, and makes the folder; the library's list
    // keeps the folders tools are in.
    const std::string id = written.tools.at(2).id.toString();
    CHECK(cmd::runLibrary(file, "toollib.set",
                          Json{{"tool", id}, {"fields", Json{{"folder", " Steel / Roughing "}}}})
              .at("folder") == "Steel/Roughing");
    const Json set = cmd::runLibrary(file, "toollib.set", Json{{"folders", Json::array({"New"})}});
    CHECK(set.at("folders") ==
          Json::array({"End mills", "End mills/Long", "Hole making", "Hole making/Carbide", "New",
                       "Steel", "Steel/Roughing"}));
    CHECK(cmd::runLibrary(file, "toollib.add",
                          Json{{"type", "drill"}, {"fields", Json{{"folder", "Drills"}}}})
              .at("folder") == "Drills");
    const tooling::ToolLibrary after = tooling::loadToolLibrary(file);
    CHECK(std::count(after.folders.begin(), after.folders.end(), "Drills") == 1);
    CHECK_THROWS_AS(
        cmd::runLibrary(file, "toollib.set", Json{{"tool", id}, {"folders", Json::array()}}),
        cmd::CommandError);
    std::filesystem::remove_all(dir);
}

TEST_CASE("a preset a command gives without its other feeds leaves them at 0 (ADR-0004)",
          "[document][commands][toollib]") {
    const std::filesystem::path dir =
        std::filesystem::temp_directory_path() / "oxcam-toollib-feeds";
    std::filesystem::remove_all(dir);
    std::filesystem::create_directories(dir);
    const std::filesystem::path file = dir / "feeds.ocamtools";
    (void)cmd::runLibrary(file, "toollib.new", Json::object());
    const auto onlyCutting = [](const Json& tool) {
        return Json{{"presets", Json::array({Json{{"id", tool.at("presets").at(0).at("id")},
                                                  {"name", "Mine"},
                                                  {"surface_speed", 120.0},
                                                  {"feed_per_tooth", 0.05}}})}};
    };
    for (const char* type : {"flat_end_mill", "parting_insert", "turning_insert"}) {
        const Json tool = cmd::runLibrary(file, "toollib.add", Json{{"type", type}});
        (void)cmd::runLibrary(file, "toollib.set",
                              Json{{"tool", tool.at("id")}, {"fields", onlyCutting(tool)}});
    }
    for (const tooling::Tool& t : tooling::loadToolLibrary(file).tools) {
        INFO(std::string(tooling::toString(t.type)));
        const tooling::CuttingPreset& p = t.presets.at(0);
        CHECK(p.rampFeed == 0.0);
        CHECK(p.leadFeed == 0.0);
        CHECK(p.plungeFeed == 0.0);
        CHECK(p.partOffEndFeed == 0.0);
        CHECK(p.leadFeedPerRev == 0.0);
    }
    // In a project the same.
    Document doc = plate();
    const Json tool = cmd::run(doc, "tool.add", Json{{"type", "flat_end_mill"}});
    (void)cmd::run(doc, "tool.set", Json{{"tool", tool.at("id")}, {"fields", onlyCutting(tool)}});
    const tooling::CuttingPreset& p = doc.project().tools.tools.back().presets.at(0);
    CHECK(p.rampFeed == 0.0);
    CHECK(p.leadFeed == 0.0);
    std::filesystem::remove_all(dir);
}

TEST_CASE("posts are checked as the GUI checks them", "[document][commands][items]") {
    Document doc = plate();
    const std::string source = readFileBytes(kData / "posts" / "fanuc-generic-mill.js");
    // One that does not load is refused.
    CHECK(refused(doc, "post.add",
                  Json{{"fields", {{"file", "broken.js"}, {"source", "no_such_name;"}}}})
              .path() == "/fields");
    (void)cmd::run(doc, "post.add", Json{{"fields", {{"file", "mine.js"}, {"source", source}}}});
    // A second of the same id is a problem of the project: refused for an agent.
    CHECK_THROWS_AS(
        cmd::run(doc, "post.add", Json{{"fields", {{"file", "copy.js"}, {"source", source}}}}),
        cmd::CommandError);
    CHECK(refused(doc, "post.set", Json{{"post", "mine.js"}, {"fields", {{"source", "x("}}}})
              .path() == "/fields");
    CHECK(refused(doc, "post.set", Json{{"post", "mine.js"}, {"name", "other.js"}}).path() ==
          "/name");

    // In use, its id cannot change.
    (void)cmd::run(
        doc, "setup.set",
        Json{{"setup", "Op 1"},
             {"fields", {{"post", {{"id", "fanuc-generic-mill"}, {"source", "project"}}}}}});
    std::string renamed = source;
    const std::string id = "id: \"fanuc-generic-mill\"";
    REQUIRE(renamed.find(id) != std::string::npos);
    renamed.replace(renamed.find(id), id.size(), "id: \"my-mill\"");
    CHECK(refused(doc, "post.set", Json{{"post", "mine.js"}, {"fields", {{"source", renamed}}}})
              .path() == "/fields/source");

    // The GUI replaces it with a library copy of the same id under its own file name.
    CHECK_NOTHROW(cmd::applyChange(doc, "Use post", [&](Project& p) {
        p.posts.front() = ProjectPost{"fanuc-generic-mill.js", source + "// newer" + "\n"};
    }));
    REQUIRE(doc.project().posts.size() == 1);
    CHECK(doc.project().posts.front().file == "fanuc-generic-mill.js");
    CHECK(doc.project().validate().empty());
}

TEST_CASE("setup.workholding's fields are the setup's workholding", "[document][commands][items]") {
    Document doc = plate();
    const std::string vise = utf8(kFixtures / "vise.ocamhold");
    (void)exactly(doc, "setup.workholding",
                  Json{{"setup", "Op 1"}, {"library", vise}, {"fields", {{"rotation", 90}}}});
    CHECK(doc.project().setups.front().workholding->rotation == 90);
    const cmd::CommandError e =
        refused(doc, "setup.workholding", Json{{"setup", "Op 1"}, {"fields", {{"rotation", 45}}}});
    CHECK(e.command() == "setup.workholding");
    CHECK(e.path().starts_with("/fields"));
    CHECK(e.path().find("workholding") == std::string::npos);
}
