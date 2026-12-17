// SPDX-FileCopyrightText: OxCAM contributors
// SPDX-License-Identifier: GPL-3.0-or-later
//
// Project variables (issue #302): names of the project's own that its operations' formulas use
// like the built-in ones, edited through the command layer, saved with the project. Renaming or
// deleting one leaves the formulas that use it as they are, unable to be evaluated.

#include "TestProject.hpp"

#include <ocam/document/Commands.hpp>
#include <ocam/document/Document.hpp>
#include <ocam/document/Formulas.hpp>
#include <ocam/document/Generate.hpp>
#include <ocam/document/ProjectIo.hpp>

#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_floating_point.hpp>

#include <string>
#include <vector>

using namespace ocam;
using namespace ocam::document;
namespace cmd = ocam::document::commands;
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

double dwell(const Document& doc) {
    return drillOp(doc).parameters.at("dwell").get<double>();
}

/// Whether the drilling's dwell formula cannot be evaluated; generation refuses it then
/// (checkFormulas, which generation calls first).
bool dwellBroken(const Document& doc) {
    bool problem = false;
    for (const tooling::FormulaProblem& p : operationFormulaProblems(doc.project(), drillOp(doc))) {
        problem = problem || p.field == "dwell";
    }
    if (problem) {
        CHECK_THROWS_AS(checkFormulas(doc.project(), drillOp(doc)), Error);
    } else {
        CHECK_NOTHROW(checkFormulas(doc.project(), drillOp(doc)));
    }
    return problem;
}

} // namespace

TEST_CASE("operation formulas use project variables and follow their values",
          "[document][formula][variables]") {
    Document doc = drillProject();
    (void)cmd::run(doc, "variable.add", Json{{"name", "wall"}, {"value", "1.5"}});
    (void)cmd::run(doc, "operation.set",
                   Json{{"operation", "Drill"}, {"formulas", {{"dwell", "#wall * 2"}}}});
    CHECK(dwell(doc) == 3.0);
    CHECK_FALSE(dwellBroken(doc));

    // The '#' list has it, with its value.
    bool listed = false;
    for (const tooling::FormulaVariable& v : operationVariables(doc.project(), drillOp(doc))) {
        if (v.name == "wall") {
            listed = v.value && *v.value == 1.5;
        }
    }
    CHECK(listed);

    // A new value recomputes the field, in the same undo step.
    (void)cmd::run(doc, "variable.set", Json{{"variable", "wall"}, {"value", "2"}});
    CHECK(dwell(doc) == 4.0);
    doc.undo();
    CHECK(dwell(doc) == 3.0);
    CHECK(doc.project().variables.front().value == "1.5");
    doc.redo();
    CHECK(dwell(doc) == 4.0);
}

TEST_CASE("renaming or deleting a variable leaves its formulas unchanged and broken",
          "[document][formula][variables]") {
    Document doc = drillProject();
    (void)cmd::run(doc, "variable.add", Json{{"name", "wall"}, {"value", "1.5"}});
    (void)cmd::run(doc, "operation.set",
                   Json{{"operation", "Drill"}, {"formulas", {{"dwell", "#wall * 2"}}}});

    (void)cmd::run(doc, "variable.set", Json{{"variable", "wall"}, {"name", "thick"}});
    CHECK(drillOp(doc).formulas.at("dwell") == "#wall * 2");
    CHECK(dwellBroken(doc));
    CHECK(dwell(doc) == 3.0); // the value stays as it was

    (void)cmd::run(doc, "variable.set", Json{{"variable", "thick"}, {"name", "wall"}});
    CHECK_FALSE(dwellBroken(doc));

    (void)cmd::run(doc, "variable.remove", Json{{"variable", "wall"}});
    CHECK(doc.project().variables.empty());
    CHECK(drillOp(doc).formulas.at("dwell") == "#wall * 2");
    CHECK(dwellBroken(doc));
}

TEST_CASE("project variable names and values", "[document][formula][variables]") {
    Document doc = drillProject();
    // A built-in variable's name: the tool's, a cutting value's, any strategy's parameter.
    for (const char* name : {"tool_diameter", "spindle_rpm", "dwell", "helix_radius"}) {
        CHECK_THROWS_AS(cmd::run(doc, "variable.add", Json{{"name", name}, {"value", "1"}}), Error);
    }
    // Not a name a formula reads.
    for (const char* name : {"", "2x", "a-b", "a b"}) {
        CHECK_THROWS_AS(cmd::run(doc, "variable.add", Json{{"name", name}, {"value", "1"}}), Error);
    }
    // Not a number.
    for (const char* value : {"", "abc", "1 + 1", "#wall", "2 em"}) {
        CHECK_THROWS_AS(cmd::run(doc, "variable.add", Json{{"name", "x"}, {"value", value}}),
                        Error);
    }
    CHECK(doc.project().variables.empty());

    // Names are read as formulas read them, in lower case; a second of the same is refused.
    (void)cmd::run(doc, "variable.add", Json{{"name", "Wall"}, {"value", "-0.5"}});
    CHECK(doc.project().variables.front().name == "wall");
    CHECK_THROWS_AS(cmd::run(doc, "variable.add", Json{{"name", "WALL"}, {"value", "1"}}), Error);
    (void)cmd::run(doc, "variable.add", Json{{"name", "_t2"}, {"value", ".25"}});
    CHECK_THROWS_AS(cmd::run(doc, "variable.set", Json{{"variable", "_t2"}, {"name", "wall"}}),
                    Error);
    CHECK_THROWS_AS(cmd::run(doc, "variable.set", Json{{"variable", "none"}, {"value", "1"}}),
                    Error);

    // A number is in the display unit; a length with its unit is that length.
    CHECK(projectVariableValue("0.5", LengthUnit::Millimeter) == 0.5);
    CHECK(projectVariableValue("0.5", LengthUnit::Inch) == 0.5);
    CHECK_THAT(*projectVariableValue("25.4mm", LengthUnit::Inch), WithinAbs(1.0, 1e-12));
    CHECK_THAT(*projectVariableValue("0.01in", LengthUnit::Millimeter), WithinAbs(0.254, 1e-12));
    CHECK_THAT(*projectVariableValue("0.01\"", LengthUnit::Millimeter), WithinAbs(0.254, 1e-12));
    CHECK_FALSE(projectVariableValue("0.01\"\"", LengthUnit::Millimeter));
    CHECK_THAT(*projectVariableValue("1e-3", LengthUnit::Millimeter), WithinAbs(0.001, 1e-15));
    CHECK_FALSE(projectVariableValue("2rpm", LengthUnit::Millimeter));

    Document inch = drillProject(LengthUnit::Inch);
    (void)cmd::run(inch, "variable.add", Json{{"name", "half"}, {"value", "12.7mm"}});
    (void)cmd::run(inch, "operation.set",
                   Json{{"operation", "Drill"}, {"formulas", {{"dwell", "#half * 4"}}}});
    CHECK(dwell(inch) == 2.0);
}

TEST_CASE("project variables are listed, saved and loaded", "[document][formula][variables]") {
    Document doc = drillProject();
    (void)cmd::run(doc, "variable.add", Json{{"name", "wall"}, {"value", "0.2mm"}});
    (void)cmd::run(doc, "variable.add", Json{{"name", "count"}, {"value", "3"}});

    const Json list = cmd::query(doc, "variable.list", Json::object());
    REQUIRE(list.at("variables").size() == 2);
    CHECK(list.at("variables").at(0).at("name") == "wall");
    CHECK(list.at("variables").at(0).at("value") == "0.2mm");
    CHECK(list.at("variables").at(1).at("name") == "count");
    CHECK(cmd::query(doc, "project.get", Json::object()).at("variables") == list.at("variables"));

    const Project loaded = projectFromJson(toJson(doc.project()));
    CHECK(loaded.variables == doc.project().variables);
    CHECK(loaded == doc.project());

    // A file with a name twice (as formulas read it) is refused.
    Json twice = toJson(doc.project());
    twice["variables"].push_back({{"name", "WALL"}, {"value", "1"}});
    CHECK_THROWS_AS(projectFromJson(twice), Error);

    // A project without variables writes none.
    CHECK_FALSE(toJson(testing::sampleProject()).contains("variables"));
}

TEST_CASE("a variable and the formula that uses it can be one undo step",
          "[document][formula][variables]") {
    Document doc = drillProject();
    const std::string before = doc.undoLabel();
    cmd::applyChange(doc, "Set formula of dwell", [](Project& p) {
        p.variables.push_back({"wall", "1.25"});
        p.setups.front().operations.front().formulas["dwell"] = "#wall";
    });
    CHECK(dwell(doc) == 1.25);
    doc.undo();
    CHECK(doc.project().variables.empty());
    CHECK(drillOp(doc).formulas.empty());
    CHECK(doc.undoLabel() == before);
}

TEST_CASE("a variable changed by the panel keeps the formulas that use it",
          "[document][formula][variables]") {
    Document doc = drillProject();
    (void)cmd::run(doc, "variable.add", Json{{"name", "wall"}, {"value", "1.5"}});
    (void)cmd::run(doc, "operation.set",
                   Json{{"operation", "Drill"}, {"formulas", {{"dwell", "#wall * 2"}}}});
    cmd::applyChange(doc, "Edit variable #wall",
                     [](Project& p) { p.variables.front().value = "2"; });
    CHECK(drillOp(doc).formulas.at("dwell") == "#wall * 2");
    CHECK(dwell(doc) == 4.0);

    // A value the change gives the field still replaces its formula.
    cmd::applyChange(doc, "Set dwell", [](Project& p) {
        p.variables.front().value = "3";
        p.setups.front().operations.front().parameters["dwell"] = 1.0;
    });
    CHECK_FALSE(drillOp(doc).formulas.contains("dwell"));
    CHECK(dwell(doc) == 1.0);
}

TEST_CASE("a variable made valid by the panel keeps the formula that waited for it",
          "[document][formula][variables]") {
    // A formula entered before its variable is there (as a field keeps it), its field unset.
    Project p = drillProject().project();
    Operation& op = p.setups.front().operations.front();
    op.parameters.erase("dwell");
    op.formulas["dwell"] = "#wall * 2";
    Document doc(p);
    REQUIRE(dwellBroken(doc));
    cmd::applyChange(doc, "Add variable #wall",
                     [](Project& pr) { pr.variables.push_back({"wall", "2"}); });
    CHECK(drillOp(doc).formulas.at("dwell") == "#wall * 2");
    CHECK(dwell(doc) == 4.0);
}

TEST_CASE("a loaded variable with a built-in's name is not read",
          "[document][formula][variables]") {
    Json file = toJson(drillProject().project());
    file["setups"][0]["operations"][0]["formulas"] = Json{{"dwell", "#helix_radius"}};
    file["variables"] = Json::array({Json{{"name", "helix_radius"}, {"value", "2"}}});
    Document loaded(projectFromJson(file));
    CHECK(loaded.project().variables.size() == 1); // kept, so the file opens
    CHECK(dwellBroken(loaded));
}

TEST_CASE("the variables a formula uses are inputs of its toolpath",
          "[document][formula][variables]") {
    // The field keeps its value (0) whether #wall is 0 or missing: only the variable differs.
    Project p = drillProject().project();
    Operation& op = p.setups.front().operations.front();
    op.parameters["dwell"] = 0.0;
    op.formulas["dwell"] = "#WALL";
    // A second setup on the stock the first left, with no formulas of its own.
    Setup second;
    second.stock.kind = StockKind::FromSetup;
    second.stock.sourceSetup = p.setups.front().id;
    Operation drill;
    drill.type = "drill";
    second.operations.push_back(drill);
    p.setups.push_back(second);
    const auto keys = [](const Project& project) {
        const Document doc(project);
        std::vector<std::string> out;
        for (const Setup& setup : doc.project().setups) {
            out.push_back(toolpathInputKey(doc, setup, setup.operations.front()));
        }
        return out;
    };
    const std::vector<std::string> missing = keys(p);
    p.variables.push_back({"wall", "0"});
    const std::vector<std::string> zero = keys(p);
    CHECK(zero[0] != missing[0]);
    CHECK(zero[1] != missing[1]);
    p.variables.back().value = "1";
    CHECK(keys(p)[0] != zero[0]);
    CHECK(keys(p)[1] != zero[1]);
    p.variables.back().value = "0";
    p.variables.push_back({"other", "1"});
    CHECK(keys(p) == zero);
}

TEST_CASE("on a lathe the variables of every earlier operation are inputs of a toolpath",
          "[document][formula][variables]") {
    // The face's toolpath key leaves the earlier one out, but it cuts the stock the face works
    // on, and a formula of it that cannot be evaluated leaves its cut out of that stock.
    Project p = drillProject().project();
    Setup& setup = p.setups.front();
    setup.machine = "generic-2axis-lathe";
    Operation earlier;
    earlier.type = "turn_face";
    earlier.formulas["dwell"] = "#wall";
    Operation face;
    face.type = "turn_face";
    setup.operations = {earlier, face};
    const auto key = [](const Project& project) {
        const Document doc(project);
        const Setup& s = doc.project().setups.front();
        return toolpathInputKey(doc, s, s.operations.back());
    };
    const std::string missing = key(p);
    p.variables.push_back({"wall", "0"});
    CHECK(key(p) != missing);
}

TEST_CASE("the variables of the operations after a spindle transfer are inputs of it",
          "[document][formula][variables]") {
    // A transfer's key holds its whole setup (a part-off must follow it): the operation after it
    // is there only through that.
    Project p = drillProject().project();
    Setup& setup = p.setups.front();
    setup.machine = "generic-2axis-lathe";
    Operation transfer;
    transfer.type = "spindle_transfer";
    Operation after;
    after.type = "turn_face";
    after.formulas["dwell"] = "#wall";
    setup.operations = {transfer, after};
    const auto key = [](const Project& project) {
        const Document doc(project);
        const Setup& s = doc.project().setups.front();
        return toolpathInputKey(doc, s, s.operations.front());
    };
    const std::string missing = key(p);
    p.variables.push_back({"wall", "0"});
    CHECK(key(p) != missing);
}
