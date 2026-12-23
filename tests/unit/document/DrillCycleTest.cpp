// SPDX-FileCopyrightText: OxCAM contributors
// SPDX-License-Identifier: GPL-3.0-or-later
//
// Drilling's cycle (DL-0141): set when a tool is picked, used as set, and in earlier projects the
// one their Automatic chose.

#include "DocumentProbe.hpp"
#include "FixtureSpecs.hpp"
#include "TestProject.hpp"

#include <ocam/cad/Features.hpp>
#include <ocam/cad/SubShape.hpp>
#include <ocam/document/Commands.hpp>
#include <ocam/document/Generate.hpp>
#include <ocam/document/ProjectIo.hpp>

#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_string.hpp>

#include <cmath>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <string>
#include <tuple>
#include <utility>
#include <vector>

using namespace ocam;
using namespace ocam::document;
using namespace ocam::fixtures::hole_ends;
namespace cmd = ocam::document::commands;
using Catch::Matchers::EndsWith;
using tooling::ToolType;
using toolpath::CycleType;

namespace {

/// A project with one tool of each kind Drilling's cycle depends on, and hole_ends.step.
struct Fixture {
    Document doc;
    Uuid modelId;
    Uuid setupId;
    CancelToken cancel;
    NullProgress progress;

    Fixture() {
        modelId = ::ocam::test::edit(doc).importModel(
            std::filesystem::path(OCAM_FIXTURE_DIR) / "hole_ends.step", cancel, progress);
        setupId = ::ocam::test::edit(doc).addSetup(modelId);
        ::ocam::test::edit(doc).modify("tools", [&](Project& p) {
            int number = 0;
            for (const auto& [type, diameter, name] : {std::tuple{ToolType::Drill, 6.0, "drill"},
                                                       {ToolType::Drill, 5.0, "drill 2"},
                                                       {ToolType::Tap, 8.0, "tap"},
                                                       {ToolType::Reamer, 8.0, "reamer"},
                                                       {ToolType::BoringBar, 8.0, "bar"},
                                                       {ToolType::FlatEndMill, 6.0, "mill"}}) {
                tooling::Tool t =
                    testing::withPreset(tooling::makeDefaultTool(type, ++number, diameter));
                t.name = name;
                p.tools.tools.push_back(t);
            }
        });
    }

    std::string setup() const { return doc.project().findSetup(setupId)->name; }
    const Operation& op() const { return doc.project().findSetup(setupId)->operations.back(); }
    /// The operation's stored cycle, as its field shows it; empty when none is stored.
    std::string cycle() const { return op().parameters.value("cycle", std::string()); }
    void add(Json args) {
        args["setup"] = setup();
        args["type"] = "drill";
        cmd::run(doc, "operation.add", args);
    }
    void set(Json args) {
        args["operation"] = op().id.toString();
        cmd::run(doc, "operation.set", args);
    }

    /// Adds a drilling operation on the holes at `xs`, as a project of an earlier version has it.
    void addOnHoles(const std::string& name, const std::string& tool, const std::vector<double>& xs,
                    Json parameters) {
        const cad::Model& model = *doc.model(modelId);
        Operation o;
        o.name = name;
        o.type = "drill";
        for (const tooling::Tool& t : doc.project().tools.tools) {
            if (t.name == tool) {
                o.toolId = t.id;
                o.presetId = t.presets.front().id;
            }
        }
        o.parameters = std::move(parameters);
        o.heights = defaultHeights(o);
        for (const cad::Hole& h : cad::findHoles(model)) {
            for (const double x : xs) {
                if (std::abs(h.entry.x() - x) < 1e-6 && std::abs(h.diameter - kDiameter) < 1e-6) {
                    const int face = h.faces.front();
                    o.geometry.push_back({modelId, cad::SubShapeType::Face, face,
                                          cad::signatureOf(model, cad::SubShapeType::Face, face)});
                }
            }
        }
        REQUIRE(o.geometry.size() == xs.size());
        ::ocam::test::edit(doc).modify(
            "op", [&](Project& p) { p.findSetup(setupId)->operations.push_back(o); });
    }
};

/// The project saved, marked as of format `version` and opened again.
Document reopened(Document& doc, int version) {
    const auto file = std::filesystem::temp_directory_path() /
                      ("oxcam-drill-cycle-" + Uuid::generate().toString() + ".ocam");
    doc.save(file);
    std::string bytes;
    {
        std::ifstream in(file, std::ios::binary);
        bytes.assign(std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>());
    }
    ArchiveContents archive = readArchive(bytes, "project");
    Json project = parseJson(archive.projectJson, "project.json");
    project["version"] = version;
    archive.projectJson = dumpJson(project);
    {
        std::ofstream out(file, std::ios::binary);
        out << writeArchive(archive);
    }
    Document back = Document::open(file);
    std::filesystem::remove(file);
    return back;
}

} // namespace

TEST_CASE("picking a tool of another type sets drilling's cycle", "[document][drill][cycle]") {
    Fixture f;
    f.add(Json::object());
    CHECK(f.cycle() == "drill"); // the first suitable tool, a drill
    for (const auto& [tool, cycle] : {std::pair{"tap", "tap"},
                                      {"drill", "drill"},
                                      {"reamer", "bore"},
                                      {"mill", "drill"},
                                      {"bar", "bore"},
                                      {"tap", "tap"}}) {
        CAPTURE(tool);
        f.set({{"tool", tool}});
        CHECK(f.cycle() == cycle);
    }

    // From no tool to a tap.
    f.set({{"tool", ""}});
    f.set({{"parameters", {{"cycle", "peck"}}}});
    f.set({{"tool", "tap"}});
    CHECK(f.cycle() == "tap");

    // Tool and cycle go back together.
    f.doc.undo();
    CHECK_FALSE(f.op().toolId);
    CHECK(f.cycle() == "peck");
}

TEST_CASE("another tool of the same type leaves the cycle chosen", "[document][drill][cycle]") {
    Fixture f;
    f.add({{"tool", "drill"}});
    f.set({{"parameters", {{"cycle", "peck"}}}});
    f.set({{"tool", "drill 2"}});
    CHECK(f.cycle() == "peck");
    // A cycle given with the tool is the one asked for.
    f.set({{"tool", "tap"}, {"parameters", {{"cycle", "chip_break"}}}});
    CHECK(f.cycle() == "chip_break");
    // However it is given: here as a patch of the stored form, with the tool beside it or in it.
    f.set({{"tool", "drill"}, {"fields", {{"parameters", {{"cycle", "peck"}}}}}});
    CHECK(f.cycle() == "peck");
    const std::string tap = f.doc.project().tools.tools[2].id.toString();
    f.set({{"fields",
            {{"tool", tap}, {"preset", nullptr}, {"parameters", {{"cycle", "chip_break"}}}}}});
    CHECK(f.cycle() == "chip_break");
    // A copy is as its original.
    cmd::run(f.doc, "operation.duplicate", {{"operation", f.op().id.toString()}});
    CHECK(f.cycle() == "chip_break");
    // Making the tool another type is not picking one.
    cmd::run(f.doc, "tool.set", {{"tool", "tap"}, {"fields", {{"type", "reamer"}}}});
    CHECK(f.cycle() == "chip_break");
}

TEST_CASE("a new drilling operation starts with its tool's cycle", "[document][drill][cycle]") {
    Fixture f;
    f.add({{"tool", "tap"}});
    CHECK(f.cycle() == "tap");
    f.set({{"parameters", {{"cycle", "drill"}}}});
    f.add(Json::object()); // a drill: the tap before it is not a drilling operation's first choice
    CHECK(f.cycle() == "drill");
    f.add({{"tool", "reamer"}, {"parameters", {{"cycle", "drill"}}}});
    CHECK(f.cycle() == "drill");
    // As a patch of the operation's stored form too.
    const std::string tap = f.doc.project().tools.tools[2].id.toString();
    f.set({{"fields", {{"tool", tap}, {"preset", nullptr}}}});
    CHECK(f.cycle() == "tap");
}

TEST_CASE("projects saved with the automatic cycle open with the one it chose",
          "[document][drill][cycle][io][legacy]") {
    Fixture f;
    // Of a 6 mm drill's holes, the 20 mm one was pecked and the 8 mm one was not.
    f.addOnHoles("deep", "drill", {kThroughX}, Json::object());
    f.addOnHoles("shallow", "drill", {kUnderX}, Json::object());
    f.addOnHoles("both", "drill", {kThroughX, kUnderX}, Json::object());
    f.addOnHoles("both again", "drill", {kUnderX, kThroughX}, Json::object());
    f.addOnHoles("dwelling", "drill", {kThroughX}, {{"dwell", 0.5}});
    f.addOnHoles("tapping", "tap", {kThroughX}, Json::object());
    f.addOnHoles("reaming", "reamer", {kThroughX}, Json::object());
    f.addOnHoles("chosen", "drill", {kThroughX}, {{"cycle", "drill"}});
    f.addOnHoles("null", "drill", {kThroughX}, {{"cycle", nullptr}}); // not set
    for (const int version : {5, 6}) {
        CAPTURE(version);
        const Document back = reopened(f.doc, version);
        std::vector<std::string> cycles;
        for (const Operation& o : back.project().setups.front().operations) {
            cycles.push_back(o.parameters.value("cycle", std::string()));
        }
        CHECK(cycles == std::vector<std::string>{"peck", "drill", "peck", "peck", "dwell", "tap",
                                                 "bore", "drill", "peck"});
        // Only those whose cuts change are named, all in one note.
        REQUIRE(back.openNotes().size() == 1);
        CHECK_THAT(back.openNotes().front(), EndsWith(": both, both again"));
    }
    // This version's own files have no Automatic: a missing cycle is Drill, at any depth.
    const Document same = reopened(f.doc, kProjectVersion);
    CHECK(same.openNotes().empty());
    const Setup& setup = same.project().setups.front();
    CHECK_FALSE(setup.operations[2].parameters.contains("cycle"));
    const auto tp = generateToolpath(same, setup, setup.operations[2], f.cancel, f.progress);
    REQUIRE_FALSE(tp.cycles.empty());
    for (const toolpath::DrillCycle& c : tp.cycles) {
        CHECK(c.type == CycleType::Drill);
    }
}
