// SPDX-FileCopyrightText: OxCAM contributors
// SPDX-License-Identifier: GPL-3.0-or-later
//
// Formulas in an operation's and a preset's fields (issue #191): the document computes their
// values, stores them where the fields keep their values, recomputes them when an input changes
// (in the same undo step), and generation refuses a field whose formula cannot be evaluated.

#include "TestProject.hpp"

#include <ocam/document/Commands.hpp>
#include <ocam/document/Document.hpp>
#include <ocam/document/Formulas.hpp>
#include <ocam/document/Generate.hpp>
#include <ocam/document/ProjectIo.hpp>
#include <ocam/foundation/Cancel.hpp>
#include <ocam/foundation/Formula.hpp>
#include <ocam/foundation/Progress.hpp>

#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_floating_point.hpp>
#include <catch2/matchers/catch_matchers_string.hpp>

#include <string>

using namespace ocam;
using namespace ocam::document;
namespace cmd = ocam::document::commands;
using Catch::Matchers::ContainsSubstring;
using Catch::Matchers::WithinAbs;

namespace {

/// A project with a 6 mm drill and a drilling operation "Drill" using it.
Document drillProject(LengthUnit unit = LengthUnit::Millimeter) {
    Project p;
    p.displayUnit = unit;
    Document doc(p);
    (void)cmd::run(doc, "setup.add", Json{{"model", ""}});
    (void)cmd::run(doc, "tool.add", Json{{"type", "drill"}, {"diameter", 6.0}});
    (void)cmd::run(doc, "operation.add",
                   Json{{"setup", doc.project().setups.front().id.toString()},
                        {"type", "drill"},
                        {"name", "Drill"},
                        {"tool", "T1"}});
    return doc;
}

const Operation& drillOp(const Document& doc) {
    return doc.project().setups.front().operations.front();
}

double variable(const Document& doc, std::string_view name) {
    for (const tooling::FormulaVariable& v : operationVariables(doc.project(), drillOp(doc))) {
        if (v.name == name) {
            REQUIRE(v.value);
            return *v.value;
        }
    }
    FAIL("no variable " << name);
    return 0.0;
}

double parameter(const Document& doc, const std::string& key) {
    return drillOp(doc).parameters.at(key).get<double>();
}

/// The message generation refuses the drilling with ("" when it does not refuse for a formula).
std::string generationRefusal(const Document& doc) {
    CancelToken cancel;
    NullProgress progress;
    try {
        (void)generateToolpath(doc, doc.project().setups.front(), drillOp(doc), cancel, progress);
    } catch (const Error& e) {
        return e.what();
    }
    return {};
}

} // namespace

TEST_CASE("a formula on dwell follows the spindle speed", "[document][formula]") {
    Document doc = drillProject();
    (void)cmd::run(doc, "operation.set",
                   Json{{"operation", "Drill"}, {"formulas", {{"dwell", "600 / #spindle_rpm"}}}});
    const double rpm = variable(doc, "spindle_rpm");
    REQUIRE(rpm > 0.0);
    // Rounded to the field's decimals (seconds: 2), as the field shows it.
    CHECK(parameter(doc, "dwell") == roundToDecimals(600.0 / rpm, 2));
    CHECK(drillOp(doc).formulas.at("dwell") == "600 / #spindle_rpm");

    // Half the cutting speed: half the spindle speed, twice the dwell, in the same undo step.
    const std::string undoBefore = doc.undoLabel();
    const double dwellBefore = parameter(doc, "dwell");
    const Json get = cmd::query(doc, "operation.get", Json{{"operation", "Drill"}});
    const double vc = get.at("preset").at("surface_speed_m_min").get<double>();
    (void)cmd::run(
        doc, "operation.set",
        Json{{"operation", "Drill"}, {"preset_overrides", {{"surface_speed_m_min", vc / 2.0}}}});
    const double halfRpm = variable(doc, "spindle_rpm");
    CHECK_THAT(halfRpm, WithinAbs(rpm / 2.0, 1e-6));
    CHECK(parameter(doc, "dwell") == roundToDecimals(600.0 / halfRpm, 2));
    CHECK(parameter(doc, "dwell") != dwellBefore);
    doc.undo();
    CHECK(parameter(doc, "dwell") == dwellBefore);
    CHECK(doc.undoLabel() == undoBefore);

    // A tool of another diameter: another spindle speed, another dwell.
    doc.redo();
    (void)cmd::run(doc, "tool.set",
                   Json{{"tool", "T1"}, {"fields", {{"geometry", {{"diameter", 12.0}}}}}});
    CHECK(parameter(doc, "dwell") == roundToDecimals(600.0 / variable(doc, "spindle_rpm"), 2));

    // operation.get shows the formula and the value it gives.
    const Json after = cmd::query(doc, "operation.get", Json{{"operation", "Drill"}});
    REQUIRE(after.contains("formulas"));
    CHECK(after.at("formulas").at(0).at("field") == "dwell");
    CHECK(after.at("formulas").at(0).at("unit") == "s");
    CHECK_FALSE(after.contains("formula_problems"));
}

TEST_CASE("a value typed for a field with a formula replaces the formula", "[document][formula]") {
    Document doc = drillProject();
    (void)cmd::run(doc, "operation.set",
                   Json{{"operation", "Drill"}, {"formulas", {{"dwell", "600 / #spindle_rpm"}}}});
    (void)cmd::run(doc, "operation.set",
                   Json{{"operation", "Drill"}, {"parameters", {{"dwell", 1.5}}}});
    CHECK(parameter(doc, "dwell") == 1.5);
    CHECK(drillOp(doc).formulas.empty());

    // The same for a cutting value the operation sets for itself.
    (void)cmd::run(doc, "operation.set",
                   Json{{"operation", "Drill"},
                        {"formulas", {{"preset_overrides.plunge_feed", "#tool_diameter * 10"}}}});
    CHECK_THAT(*drillOp(doc).presetOverrides.plungeFeed, WithinAbs(60.0 / 60.0, 1e-12));
    (void)cmd::run(
        doc, "operation.set",
        Json{{"operation", "Drill"}, {"preset_overrides", {{"plunge_feed_mm_min", 120.0}}}});
    CHECK(drillOp(doc).formulas.empty());
    CHECK_THAT(*drillOp(doc).presetOverrides.plungeFeed, WithinAbs(2.0, 1e-12));
}

TEST_CASE("formulas that cannot be evaluated: refused as given, refused by generation",
          "[document][formula]") {
    Document doc = drillProject();

    SECTION("a syntax error, an unknown field or variable, a cycle: the edit is refused") {
        for (const Json& formulas :
             {Json{{"dwell", "600 / "}}, Json{{"no_such_field", "1"}}, Json{{"dwell", "#nope"}},
              Json{{"dwell", "#peck_depth"}, {"peck_depth", "#dwell + 1"}},
              Json{{"dwell", "#dwell + 1"}}}) {
            try {
                (void)cmd::run(doc, "operation.set",
                               Json{{"operation", "Drill"}, {"formulas", formulas}});
                FAIL("refused: " << formulas.dump());
            } catch (const cmd::CommandError& e) {
                CHECK_THAT(e.path(), ContainsSubstring("/formulas"));
            }
        }
        CHECK(drillOp(doc).formulas.empty());
    }

    SECTION("a cycle in the file: both fields are problems, the values stay") {
        const Json before = drillOp(doc).parameters;
        Project p = doc.project();
        Operation& op = p.setups.front().operations.front();
        op.formulas = {{"dwell", "#peck_depth"}, {"peck_depth", "#dwell + 1"}};
        const auto problems = applyFormulas(p);
        REQUIRE(problems.size() == 2);
        CHECK_THAT(problems.front().problem.message, ContainsSubstring("cycle"));
        CHECK(op.parameters == before);
    }

    SECTION("a broken formula makes generation refuse, naming the field and the operation") {
        // As a project file or the GUI's change has it: kept, shown as a problem.
        (void)cmd::run(
            doc, "operation.set",
            Json{{"operation", "Drill"}, {"fields", {{"formulas", {{"dwell", "600 / #nope"}}}}}});
        const std::string refusal = generationRefusal(doc);
        CHECK_THAT(refusal, ContainsSubstring("Dwell"));
        CHECK_THAT(refusal, ContainsSubstring("'Drill'"));
        CHECK_THAT(refusal, ContainsSubstring("#nope"));
        const Json get = cmd::query(doc, "operation.get", Json{{"operation", "Drill"}});
        REQUIRE(get.contains("formula_problems"));
        CHECK_THAT(get.at("formula_problems").at(0).get<std::string>(),
                   ContainsSubstring("character 7"));
    }
}

TEST_CASE("a formula broken by its inputs changing keeps its value and blocks generation",
          "[document][formula]") {
    Document doc = drillProject();
    (void)cmd::run(doc, "operation.set",
                   Json{{"operation", "Drill"}, {"formulas", {{"dwell", "30 / #tool_flutes"}}}});
    const double dwell = parameter(doc, "dwell");
    CHECK(dwell == roundToDecimals(30.0 / doc.project().tools.tools.front().mill.flutes, 2));
    CHECK(generationRefusal(doc).find("formula") == std::string::npos);
    // The operation's tool taken away: the formula has no flutes to divide by.
    (void)cmd::run(doc, "operation.set", Json{{"operation", "Drill"}, {"tool", ""}});
    CHECK(parameter(doc, "dwell") == dwell);
    CHECK_THAT(generationRefusal(doc), ContainsSubstring("#tool_flutes has no value"));
}

TEST_CASE("formulas in an inch project are in inches", "[document][formula]") {
    Document doc = drillProject(LengthUnit::Inch);
    (void)cmd::run(doc, "tool.set",
                   Json{{"tool", "T1"}, {"fields", {{"geometry", {{"diameter", 6.35}}}}}});
    REQUIRE_THAT(doc.project().tools.tools.front().mill.diameter, WithinAbs(6.35, 1e-9));
    (void)cmd::run(doc, "operation.set",
                   Json{{"operation", "Drill"},
                        {"parameters", {{"cycle", "peck"}}},
                        {"formulas", {{"peck_depth", "#tool_diameter / 2"}}}});
    CHECK_THAT(parameter(doc, "peck_depth"), WithinAbs(3.175, 1e-9)); // 0.125 in
    // A length with its unit is that length, in the field's unit.
    (void)cmd::run(doc, "operation.set",
                   Json{{"operation", "Drill"}, {"formulas", {{"peck_depth", "2.54mm"}}}});
    CHECK_THAT(parameter(doc, "peck_depth"), WithinAbs(2.54, 1e-9));
    // Rounded to the field's decimals (4 in an inch field).
    (void)cmd::run(doc, "operation.set",
                   Json{{"operation", "Drill"}, {"formulas", {{"peck_depth", "1 / 3"}}}});
    CHECK_THAT(parameter(doc, "peck_depth"), WithinAbs(0.3333 * 25.4, 1e-9));
}

TEST_CASE("preset formulas follow the tool, in the tool's unit", "[document][formula]") {
    Document doc = drillProject();
    const tooling::Tool& tool = doc.project().tools.tools.front();
    const std::string preset = tool.presets.front().id.toString();
    (void)cmd::run(doc, "preset.set",
                   Json{{"tool", "T1"},
                        {"preset", preset},
                        {"fields", {{"formulas", {{"plunge_feed", "#tool_diameter * 50"}}}}}});
    CHECK_THAT(doc.project().tools.tools.front().presets.front().plungeFeed,
               WithinAbs(300.0 / 60.0, 1e-12)); // 300 mm/min
    (void)cmd::run(doc, "tool.set",
                   Json{{"tool", "T1"}, {"fields", {{"geometry", {{"diameter", 8.0}}}}}});
    CHECK_THAT(doc.project().tools.tools.front().presets.front().plungeFeed,
               WithinAbs(400.0 / 60.0, 1e-12));

    // An operation's formula sees the preset's value through #plunge_feed.
    (void)cmd::run(doc, "operation.set",
                   Json{{"operation", "Drill"}, {"formulas", {{"dwell", "#plunge_feed / 100"}}}});
    CHECK(parameter(doc, "dwell") == 4.0);
}

TEST_CASE("formulas are saved with the project; projects without them are unchanged",
          "[document][formula]") {
    Document doc = drillProject();
    (void)cmd::run(
        doc, "operation.set",
        Json{{"operation", "Drill"},
             {"formulas",
              {{"dwell", "600 / #spindle_rpm"}, {"heights.bottom", "-#tool_diameter"}}}});
    const tooling::Tool& tool = doc.project().tools.tools.front();
    (void)cmd::run(doc, "preset.set",
                   Json{{"tool", "T1"},
                        {"preset", tool.presets.front().id.toString()},
                        {"fields", {{"formulas", {{"ramp_angle", "45 / 10"}}}}}});
    const Project loaded = projectFromJson(toJson(doc.project()));
    CHECK(loaded == doc.project());
    CHECK(loaded.setups.front().operations.front().formulas.size() == 2);
    CHECK(loaded.tools.tools.front().presets.front().formulas.at("ramp_angle") == "45 / 10");

    // A project without formulas writes none.
    const std::string text = dumpJson(toJson(testing::sampleProject()));
    CHECK(text.find("formulas") == std::string::npos);
}

TEST_CASE("the GUI's changes set formulas, and a value typed replaces one", "[document][formula]") {
    Document doc = drillProject();
    // A formula alone: the document gives the field its value.
    cmd::applyChange(doc, "Set formula", [](Project& p) {
        p.setups.front().operations.front().formulas["dwell"] = "1 + 1";
    });
    CHECK(parameter(doc, "dwell") == 2.0);
    // A change of something else keeps it.
    cmd::applyChange(doc, "Rename",
                     [](Project& p) { p.setups.front().operations.front().name = "Drill 2"; });
    CHECK(drillOp(doc).formulas.at("dwell") == "1 + 1");
    // A number typed in the field: the formula goes.
    cmd::applyChange(doc, "Edit dwell", [](Project& p) {
        p.setups.front().operations.front().parameters["dwell"] = 2.5;
    });
    CHECK(parameter(doc, "dwell") == 2.5);
    CHECK(drillOp(doc).formulas.empty());
}
