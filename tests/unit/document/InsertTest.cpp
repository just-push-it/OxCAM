// SPDX-FileCopyrightText: OxCAM contributors
// SPDX-License-Identifier: GPL-3.0-or-later
//
// G-code inserts and snippets (issue #247, DL-0122): an insert is an operation with no tool that
// posts at its place; snippets fill in their placeholders, live in a library folder, are copied
// into the project and travel with it.

#include "FixtureSpecs.hpp"

#include <ocam/document/Commands.hpp>
#include <ocam/document/Generate.hpp>
#include <ocam/document/PostSetup.hpp>
#include <ocam/document/ProjectIo.hpp>
#include <ocam/document/Simulate.hpp>
#include <ocam/document/Snippets.hpp>
#include <ocam/foundation/Cancel.hpp>
#include <ocam/foundation/Error.hpp>
#include <ocam/foundation/Progress.hpp>

#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_string.hpp>
#include <fmt/format.h>
#include <fmt/ranges.h>

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <filesystem>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

using namespace ocam;
using namespace ocam::document;
namespace cmd = ocam::document::commands;
using Catch::Matchers::ContainsSubstring;

namespace {

std::string fixture(const char* name) {
    const std::u8string text = (std::filesystem::path(OCAM_FIXTURE_DIR) / name).u8string();
    return std::string(text.begin(), text.end());
}

Snippet pallet() {
    Snippet s;
    s.id = "pallet-change";
    s.name = "Pallet change";
    s.text = "(PALLET {pallet})\nM60 P{pallet}\n#{var}=1";
    s.parameters = {{"pallet", "Pallet", true, "1"}};
    s.modified = "2026-12-01T10:00:00Z";
    return s;
}

/// hole_levels.step, setup Op 1 with drill A, inserts and drill B, posting.
struct Program {
    Document doc;

    Program() : doc(cmd::newProject(Json{{"name", "Plate"}})) {
        (void)cmd::run(doc, "model.import", Json{{"path", fixture("hole_levels.step")}});
        (void)cmd::run(doc, "setup.add", Json{{"name", "Op 1"}});
        (void)cmd::run(doc, "tool.add",
                       Json{{"type", "drill"},
                            {"diameter", fixtures::hole_levels::kDiameter},
                            {"name", "6 mm drill"}});
        std::string sixMm;
        const Json holes = cmd::query(doc, "model.holes", Json{{"setup", "Op 1"}});
        for (const Json& h : holes.at("holes")) {
            if (std::abs(h.at("diameter").get<double>() - fixtures::hole_levels::kDiameter) <
                1e-6) {
                sixMm = h.at("id").get<std::string>();
            }
        }
        REQUIRE_FALSE(sixMm.empty());
        (void)cmd::run(doc, "snippet.add", Json{{"fields", toJson(pallet())}});
        const auto drill = [&](const char* name) {
            (void)cmd::run(doc, "operation.add",
                           Json{{"setup", "Op 1"},
                                {"type", "drill"},
                                {"name", name},
                                {"geometry", {{"same_size_as", sixMm}}}});
        };
        const auto add = [&](const char* name, const Json& parameters) {
            (void)cmd::run(doc, "operation.add",
                           Json{{"setup", "Op 1"},
                                {"type", "nc_insert"},
                                {"name", name},
                                {"parameters", parameters}});
        };
        drill("A");
        add("Check", Json{{"kind", "optional_stop"}, {"message", "Check the holes"}});
        add("Wait", Json{{"kind", "dwell"}, {"seconds", 2.0}});
        add("Conveyor", Json{{"kind", "raw"}, {"text", "M31\n"}});
        add("Change",
            Json{{"kind", "snippet"}, {"snippet", "pallet-change"}, {"values", {{"pallet", "2"}}}});
        drill("B");
    }

    const Setup& setup() const { return doc.project().setups.front(); }
    const Operation& op(const char* name) const {
        for (const Operation& o : setup().operations) {
            if (o.name == name) {
                return o;
            }
        }
        FAIL("no operation " << name);
        return setup().operations.front();
    }

    PostOutput post() const {
        CancelToken cancel;
        NullProgress progress;
        return postSetup(doc, setup().id, machineFor(doc.project(), setup()), cancel, progress);
    }
};

} // namespace

TEST_CASE("snippets fill their placeholders", "[inserts]") {
    const Snippet s = pallet();
    CHECK(placeholdersIn(s.text) == std::vector<std::string>{"pallet", "var"});
    // Braces that are not a parameter's stay as they are.
    CHECK(fillSnippet(s, Json::object()) == "(PALLET 1)\nM60 P1\n#{var}=1");
    CHECK(fillSnippet(s, Json{{"pallet", "3"}}) == "(PALLET 3)\nM60 P3\n#{var}=1");
    CHECK_THROWS_WITH(fillSnippet(s, Json{{"pallet", "two"}}),
                      ContainsSubstring("'Pallet' is a number, not 'two'"));
    Snippet empty = s;
    empty.parameters.front().defaultValue.clear();
    CHECK_THROWS_WITH(fillSnippet(empty, Json::object()), ContainsSubstring("has no value"));

    // A value in a comment cannot close it and put words outside; outside, it is G-code.
    Snippet note;
    note.id = "note";
    note.name = "Note";
    note.text = "({message})\n{code} ; {tail}\nM01";
    note.parameters = {SnippetParameter{"message", "Message", false, "CHECK"},
                       SnippetParameter{"code", "Code", false, "M05"},
                       SnippetParameter{"tail", "Tail", false, "END"}};
    CHECK(fillSnippet(note, Json::object()) == "(CHECK)\nM05 ; END\nM01");
    CHECK_THROWS_WITH(fillSnippet(note, Json{{"message", "CHECK ) M03 S12000 ("}}),
                      ContainsSubstring("'Message' is in a comment"));
    CHECK_THROWS_WITH(fillSnippet(note, Json{{"message", "A\nM03"}}),
                      ContainsSubstring("'Message' is in a comment"));
    CHECK_THROWS_WITH(fillSnippet(note, Json{{"tail", "X\nM03"}}),
                      ContainsSubstring("'Tail' is in a comment"));
    CHECK(fillSnippet(note, Json{{"code", "G0 X1 (MOVE)"}}) == "(CHECK)\nG0 X1 (MOVE) ; END\nM01");

    CHECK(snippetProblem(s).empty());
    Snippet bad = s;
    bad.id = "Pallet Change";
    CHECK_FALSE(snippetProblem(bad).empty());
    bad = s;
    bad.parameters.push_back(bad.parameters.front());
    CHECK_THAT(snippetProblem(bad), ContainsSubstring("two parameters 'pallet'"));

    CHECK(snippetIdFor("Pallet change!", {}) == "pallet-change");
    CHECK(snippetIdFor("Pallet change", {s}) == "pallet-change-2");

    Snippet newer = s;
    newer.modified = "2026-12-02T10:00:00Z";
    CHECK_FALSE(libraryIsNewer(newer, s)); // the same text
    newer.text += "\nM01";
    CHECK(libraryIsNewer(newer, s));
    CHECK_FALSE(libraryIsNewer(s, newer));
    // Changed and saved again in the same second as the project's copy: still an update.
    Snippet sameSecond = newer;
    sameSecond.text += "\nM00";
    CHECK(libraryIsNewer(sameSecond, newer));
    CHECK_FALSE(libraryIsNewer(newer, newer));
}

TEST_CASE("a snippet file's fields have their types", "[inserts]") {
    Json j = snippetFileJson(pallet());
    j["description"] = 5;
    // A Parse error naming the file, as the library and the import catch, not a JSON type error.
    try {
        (void)snippetFromJson(j, "pallet.json");
        FAIL("a description of 5 reads");
    } catch (const Error& e) {
        CHECK(e.code() == ErrorCode::Parse);
        CHECK_THAT(e.what(), ContainsSubstring("pallet.json") && ContainsSubstring("description"));
    }
}

TEST_CASE("a snippet file with machine_specific still opens", "[inserts]") {
    // Written up to #357; read and ignored, and not written again.
    Json j = snippetFileJson(pallet());
    j["machine_specific"] = true;
    const Snippet read = snippetFromJson(j, "pallet-change.json");
    CHECK(read.name == pallet().name);
    CHECK(read.text == pallet().text);
    CHECK(read.parameters == pallet().parameters);
    CHECK_FALSE(snippetFileJson(read).contains("machine_specific"));
}

TEST_CASE("a snippet library is a folder of files", "[inserts]") {
    const auto folder = std::filesystem::temp_directory_path() /
                        fmt::format("oxcam-snippets-{}", Uuid::generate().toString());
    std::filesystem::create_directories(folder);
    for (const Snippet& s : exampleSnippets()) {
        CHECK(snippetProblem(s).empty());
        saveSnippetFile(folder, s);
    }
    saveSnippetFile(folder, pallet());
    writeFileAtomic(folder / "broken.json", "{ nope");
    std::vector<std::string> problems;
    const std::vector<Snippet> read = loadSnippetFolder(folder, &problems);
    CHECK(read.size() == exampleSnippets().size() + 1);
    CHECK(problems.size() == 1);
    const auto found = std::find_if(read.begin(), read.end(),
                                    [](const Snippet& s) { return s.id == "pallet-change"; });
    REQUIRE(found != read.end());
    CHECK(*found == pallet());
    removeSnippetFile(folder, "pallet-change");
    CHECK(loadSnippetFolder(folder).size() == exampleSnippets().size());
    removeSnippetFile(folder, "pallet-change"); // not there: nothing to do
    // A folder that cannot be listed is said, not an empty library without a word.
    std::vector<std::string> missing;
    CHECK(loadSnippetFolder(folder / "not-there", &missing).empty());
    CHECK(missing.size() == 1);
    // A snippet that cannot be deleted is said: here a folder in the place of the file.
    std::filesystem::create_directories(folder / "stuck.json" / "inside");
    CHECK_THROWS_AS(removeSnippetFile(folder, "stuck"), Error);
    std::filesystem::remove_all(folder);
}

TEST_CASE("inserts post at their place between the operations", "[inserts]") {
    Program f;
    CHECK_FALSE(f.op("Check").toolId);
    CHECK(insertSummary(f.doc.project(), f.op("Check")) == "M01: Check the holes");
    CHECK(insertSummary(f.doc.project(), f.op("Wait")) == "Dwell 2 s");
    CHECK(insertSummary(f.doc.project(), f.op("Conveyor")) == "M31");
    CHECK(insertSummary(f.doc.project(), f.op("Change")) == "Pallet change");

    const PostOutput out = f.post();
    INFO(fmt::format("{}", fmt::join(out.errors, "\n")));
    REQUIRE(out.errors.empty());
    const std::string& g = out.gcode;
    INFO(g);
    const auto at = [&](const std::string& what, std::size_t from) {
        const std::size_t p = g.find(what, from);
        INFO("looking for " << what);
        REQUIRE(p != std::string::npos);
        return p;
    };
    std::size_t p = at("(A)", 0);
    p = at("G80", p); // the cycle ends before the insert
    p = at("(CHECK THE HOLES)", p);
    p = at("M01", p);
    p = at("G4 P2000", p);
    p = at("M31", p);
    p = at("(PALLET 2)", p);
    p = at("M60 P2", p);
    p = at("#{var}=1", p); // written as typed
    p = at("(B)", p);
    // After the raw code, B starts as after a tool change.
    p = at("G43 H", p);
    CHECK(g.find("G81", p) != std::string::npos);
}

TEST_CASE("posting says each insert, and its progress always rises", "[inserts][post]") {
    // Each step (operation or insert) has its share below lowering's (#271): no stage is dropped
    // for being at or below the last one.
    struct Stages final : ProgressSink {
        std::vector<std::pair<double, std::string>> said;
        void report(double fraction, std::string_view stage) override {
            if (said.empty() || said.back().second != stage) {
                said.emplace_back(fraction, std::string(stage));
            }
        }
    } stages;
    Program f;
    CancelToken cancel;
    const PostOutput out =
        postSetup(f.doc, f.setup().id, machineFor(f.doc.project(), f.setup()), cancel, stages);
    REQUIRE(out.errors.empty());
    std::vector<std::string> names;
    for (std::size_t k = 0; k < stages.said.size(); ++k) {
        names.push_back(stages.said[k].second);
        if (k > 0) {
            INFO(stages.said[k - 1].second << " then " << stages.said[k].second);
            CHECK(stages.said[k].first > stages.said[k - 1].first);
        }
    }
    INFO(fmt::format("{}", fmt::join(names, " | ")));
    std::size_t p = 0;
    for (const char* stage : {"Solving A", "Insert Check", "Insert Wait", "Insert Conveyor",
                              "Insert Change", "Solving B", "Lowering the program"}) {
        const auto found = std::find(names.begin() + static_cast<std::ptrdiff_t>(p), names.end(),
                                     std::string(stage));
        INFO(stage);
        REQUIRE(found != names.end());
        p = static_cast<std::size_t>(found - names.begin());
    }
    CHECK(names.back() == "Posted");
}

TEST_CASE("a program with inserts back-plots as its toolpaths", "[inserts]") {
    Program f;
    const PostOutput out = f.post();
    REQUIRE(out.errors.empty());
    INFO(out.gcode);
    post::BackplotOptions options = out.backplot.value();
    options.machine = &machineFor(f.doc.project(), f.setup());
    options.skip = out.rawText;     // "#{var}=1" is the user's
    CHECK(out.rawText.size() == 2); // the conveyor's M31 and the pallet change
    // A, the dwell where A ended (verified with its seconds), B.
    REQUIRE(out.toolpaths.size() == 3);
    REQUIRE(out.toolpaths[1].moves.size() == 1);
    CHECK(out.toolpaths[1].moves.front().kind == toolpath::MoveKind::Dwell);
    CHECK(out.toolpaths[1].moves.front().dwell == 2.0);
    const post::BackplotResult plotted = post::backplot(out.gcode, options);
    double deviation = 0.0;
    const auto diff = post::compareBackplot(out.toolpaths, plotted.path, 0.0015, &deviation);
    INFO(diff.value_or(std::string()));
    CHECK_FALSE(diff.has_value());
}

TEST_CASE("a dwell insert is verified after raw code and before the first toolpath", "[inserts]") {
    // One hole drilled twice: the second drill starts where the first one ended, with raw code
    // and a dwell between them, and a dwell before the first.
    Document doc = cmd::newProject(Json{{"name", "Plate"}});
    (void)cmd::run(doc, "model.import", Json{{"path", fixture("hole_levels.step")}});
    (void)cmd::run(doc, "setup.add", Json{{"name", "Op 1"}});
    (void)cmd::run(doc, "tool.add",
                   Json{{"type", "drill"},
                        {"diameter", fixtures::hole_levels::kDiameter},
                        {"name", "6 mm drill"}});
    std::string hole;
    const Json holes = cmd::query(doc, "model.holes", Json{{"setup", "Op 1"}});
    for (const Json& h : holes.at("holes")) {
        if (std::abs(h.at("diameter").get<double>() - fixtures::hole_levels::kDiameter) < 1e-6) {
            hole = h.at("id").get<std::string>();
            break;
        }
    }
    REQUIRE_FALSE(hole.empty());
    const auto drill = [&](const char* name) {
        (void)cmd::run(doc, "operation.add",
                       Json{{"setup", "Op 1"},
                            {"type", "drill"},
                            {"name", name},
                            {"geometry", {{"set", {hole}}}}});
    };
    const auto add = [&](const char* name, const Json& parameters) {
        (void)cmd::run(doc, "operation.add",
                       Json{{"setup", "Op 1"},
                            {"type", "nc_insert"},
                            {"name", name},
                            {"parameters", parameters}});
    };
    add("First", Json{{"kind", "dwell"}, {"seconds", 1.5}});
    drill("A");
    add("Macro", Json{{"kind", "raw"}, {"text", "G65 P9001\n"}});
    add("Wait", Json{{"kind", "dwell"}, {"seconds", 2.0}});
    drill("Again");
    const Setup& setup = doc.project().setups.front();
    CancelToken cancel;
    NullProgress progress;
    const PostOutput out =
        postSetup(doc, setup.id, machineFor(doc.project(), setup), cancel, progress);
    INFO(fmt::format("{}", fmt::join(out.errors, "\n")));
    REQUIRE(out.errors.empty());
    INFO(out.gcode);
    // The first dwell, A, the dwell after the raw code, the drill again from where A ended.
    REQUIRE(out.toolpaths.size() == 4);
    CHECK(out.toolpaths[0].moves.front().dwell == 1.5);
    CHECK(out.toolpaths[2].moves.front().dwell == 2.0);
    const toolpath::Toolpath& a = out.toolpaths[1];
    CHECK((out.toolpaths[3].start - a.moves.back().end).norm() < 1e-9);

    post::BackplotOptions options = out.backplot.value();
    options.machine = &machineFor(doc.project(), setup);
    options.skip = out.rawText;
    const auto compare = [&](const std::string& gcode) {
        const post::BackplotResult plotted = post::backplot(gcode, options);
        return post::compareBackplot(out.toolpaths, plotted.path, 0.0015, nullptr);
    };
    const auto diff = compare(out.gcode);
    INFO(diff.value_or(std::string()));
    CHECK_FALSE(diff.has_value());

    // A program without one of the dwells, or with another time, is not the toolpaths.
    const auto without = [&](const std::string& what, const std::string& with) {
        std::string g = out.gcode;
        const std::size_t p = g.find(what);
        REQUIRE(p != std::string::npos);
        g.replace(p, what.size(), with);
        return g;
    };
    CHECK(compare(without("G4 P1500", "")).has_value());
    CHECK(compare(without("G4 P2000", "")).has_value());
    CHECK(compare(without("G4 P2000", "G4 P2500")).has_value());
    // A feed move before a dwell is not in the toolpaths; a rapid or a block that goes nowhere
    // may come before it.
    const auto extraFeed = compare(without("G4 P2000", "G1 X123.4 F100.\nG4 P2000"));
    REQUIRE(extraFeed.has_value());
    CHECK_THAT(*extraFeed, ContainsSubstring("before its dwell"));
    CHECK(compare(without("G4 P1500", "G1 X123.4 F100.\nG4 P1500")).has_value());
    CHECK_FALSE(compare(without("G4 P2000", "G0 Z50.\nG4 P2000")).has_value());
    CHECK_FALSE(compare(without("G4 P2000", "G1 F100.\nG4 P2000")).has_value());
}

TEST_CASE("an insert's problems are said, and posting refuses", "[inserts]") {
    Program f;
    (void)cmd::run(f.doc, "operation.set",
                   Json{{"operation", "Change"}, {"parameters", {{"values", {{"pallet", "x"}}}}}});
    CancelToken cancel;
    NullProgress progress;
    CHECK_THROWS_WITH(generateToolpath(f.doc, f.setup(), f.op("Change"), cancel, progress),
                      ContainsSubstring("is a number"));
    const PostOutput out = f.post();
    REQUIRE(out.errors.size() == 1);
    CHECK_THAT(out.errors.front(), ContainsSubstring("Change: "));
    // Turned off, it is not posted.
    (void)cmd::run(f.doc, "operation.set", Json{{"operation", "Change"}, {"enabled", false}});
    CHECK(f.post().errors.empty());
    // A snippet an insert uses stays.
    try {
        (void)cmd::run(f.doc, "snippet.remove", Json{{"snippet", "pallet-change"}});
        FAIL("removed a snippet in use");
    } catch (const cmd::CommandError& e) {
        CHECK_THAT(std::string(e.what()), ContainsSubstring("used by setup Op 1"));
    }
}

TEST_CASE("a dwell insert's time is in its toolpath; the simulation passes over inserts",
          "[inserts]") {
    Program f;
    CancelToken cancel;
    NullProgress progress;
    const toolpath::Toolpath wait =
        generateToolpath(f.doc, f.setup(), f.op("Wait"), cancel, progress);
    REQUIRE(wait.moves.size() == 1);
    CHECK(wait.moves.front().kind == toolpath::MoveKind::Dwell);
    CHECK(toolpath::computeStats(wait).totalTime == 2.0);
    CHECK(generateToolpath(f.doc, f.setup(), f.op("Conveyor"), cancel, progress).moves.empty());

    SimulationOptions options;
    options.compare = false;
    options.resolution = 1.0;
    const SetupSimulation sim = simulateSetup(f.doc, f.setup().id, options, cancel, progress);
    REQUIRE(sim.operations.size() == 6);
    for (std::size_t k = 1; k <= 4; ++k) {
        INFO(sim.operations[k].name);
        CHECK(sim.operations[k].error.empty());
        CHECK_FALSE(sim.operations[k].tool);
        CHECK(sim.operations[k].stockAfter.volume() == sim.operations[0].stockAfter.volume());
    }
    CHECK(sim.operations[2].toolpath.moves.size() == 1); // the dwell, for the timeline
    CHECK(sim.operations[0].removedVolume > 0.0);
    // B drills A's holes again: it runs, with its tool, on the stock A left.
    CHECK(sim.operations[5].error.empty());
    CHECK(sim.operations[5].tool);
    CHECK_FALSE(sim.operations[5].toolpath.moves.empty());
}

TEST_CASE("inserts and their snippets travel with the project", "[inserts]") {
    Program f;
    const Project& before = f.doc.project();
    const Project after = projectFromJson(toJson(before));
    CHECK(after.snippets == before.snippets);
    CHECK(after.setups.front().operations == before.setups.front().operations);
    REQUIRE(after.findSnippet("pallet-change"));
    CHECK(after.findSnippet("pallet-change")->parameters.front().number);
}

TEST_CASE("a project whose snippets have machine_specific still opens", "[inserts]") {
    // Written up to #357; read and ignored, and not written again.
    Program f;
    Json old = toJson(f.doc.project());
    REQUIRE(old.contains("snippets"));
    for (Json& s : old["snippets"]) {
        s["machine_specific"] = true;
    }
    const Project after = projectFromJson(old);
    CHECK(after.snippets == f.doc.project().snippets);
    const Json written = toJson(after);
    for (const Json& s : written.at("snippets")) {
        CHECK_FALSE(s.contains("machine_specific"));
    }
}

TEST_CASE("a setup whose formula cannot be evaluated posts no insert either",
          "[inserts][formula]") {
    Program f;
    for (const char* drill : {"A", "B"}) {
        (void)cmd::run(f.doc, "operation.set", Json{{"operation", drill}, {"enabled", false}});
    }
    (void)cmd::run(f.doc, "variable.add", Json{{"name", "margin"}, {"value", "2"}});
    (void)cmd::run(f.doc, "setup.set",
                   Json{{"setup", "Op 1"}, {"formulas", {{"stock_offset_side", "#margin"}}}});
    REQUIRE(f.post().errors.empty()); // the inserts alone post
    (void)cmd::run(f.doc, "variable.remove", Json{{"variable", "margin"}});
    CancelToken cancel;
    NullProgress progress;
    CHECK_THROWS_WITH(generateToolpath(f.doc, f.setup(), f.op("Wait"), cancel, progress),
                      ContainsSubstring("cannot be evaluated"));
    const PostOutput out = f.post();
    REQUIRE_FALSE(out.errors.empty());
    CHECK_THAT(out.errors.front(), ContainsSubstring("cannot be evaluated"));
}
