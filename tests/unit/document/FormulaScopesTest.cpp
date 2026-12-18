// SPDX-FileCopyrightText: OxCAM contributors
// SPDX-License-Identifier: GPL-3.0-or-later
//
// Formulas by scope (issue #311, DL-0126): project variables see the part and the models, a
// setup's fields see the part in its frame and the project's variables, an operation sees its
// setup's fields too. Results are stored as values; a formula that cannot be evaluated blocks
// generation and names the field.

#include "DocumentProbe.hpp"
#include "FixtureSpecs.hpp"

#include <ocam/document/Commands.hpp>
#include <ocam/document/Document.hpp>
#include <ocam/document/Formulas.hpp>
#include <ocam/document/ProjectIo.hpp>
#include <ocam/foundation/Error.hpp>

#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_floating_point.hpp>

#include <algorithm>
#include <filesystem>
#include <optional>
#include <string>
#include <vector>

using namespace ocam;
using namespace ocam::document;
namespace cmd = ocam::document::commands;
namespace hl = ocam::fixtures::hole_levels;
using Catch::Matchers::WithinAbs;

namespace {

/// hole_levels.step (80 x 40 x 20) with a setup on it, a 6 mm drill and a drilling "Drill".
struct ScopeProject {
    Document doc;
    Uuid setupId;

    ScopeProject() {
        CancelToken cancel;
        NullProgress progress;
        const Uuid modelId = ::ocam::test::edit(doc).importModel(
            std::filesystem::path(OCAM_FIXTURE_DIR) / "hole_levels.step", cancel, progress);
        setupId = ::ocam::test::edit(doc).addSetup(modelId);
        (void)cmd::run(doc, "tool.add", Json{{"type", "drill"}, {"diameter", 6.0}});
        (void)cmd::run(doc, "operation.add",
                       Json{{"setup", setupId.toString()},
                            {"type", "drill"},
                            {"name", "Drill"},
                            {"tool", "T1"}});
    }

    const Setup& setup() const { return *doc.project().findSetup(setupId); }
    const Operation& drill() const { return setup().operations.front(); }
    double dwell() const { return drill().parameters.at("dwell").get<double>(); }
    const ProjectVariable& variable(const std::string& name) const {
        const auto& vs = doc.project().variables;
        return *std::find_if(vs.begin(), vs.end(),
                             [&](const ProjectVariable& v) { return v.name == name; });
    }
};

std::optional<double> valueOf(const std::vector<tooling::FormulaVariable>& vars,
                              const std::string& name) {
    for (const tooling::FormulaVariable& v : vars) {
        if (v.name == name) {
            return v.value;
        }
    }
    return std::nullopt;
}

bool listed(const std::vector<tooling::FormulaVariable>& vars, const std::string& name) {
    return std::any_of(vars.begin(), vars.end(),
                       [&](const tooling::FormulaVariable& v) { return v.name == name; });
}

} // namespace

TEST_CASE("each scope lists its own variables", "[document][formula][scopes]") {
    ScopeProject f;
    const FormulaGeometry geometry = formulaGeometry(f.doc);
    const Project& p = f.doc.project();

    const auto project = projectScopeVariables(p, geometry);
    CHECK_THAT(valueOf(project, "part_size_x").value_or(-1), WithinAbs(hl::kLength, 1e-6));
    CHECK_THAT(valueOf(project, "part_size_y").value_or(-1), WithinAbs(hl::kWidth, 1e-6));
    CHECK_THAT(valueOf(project, "hole_levels_size_x").value_or(-1), WithinAbs(hl::kLength, 1e-6));
    CHECK_FALSE(listed(project, "stock_offset_side"));
    CHECK_FALSE(listed(project, "tool_diameter"));

    const auto setup = setupVariables(p, f.setup(), geometry);
    CHECK(listed(setup, "stock_offset_side"));
    CHECK(listed(setup, "part_size_z"));
    CHECK_FALSE(listed(setup, "tool_diameter"));

    const auto op = operationVariables(p, f.drill(), geometry);
    CHECK(listed(op, "stock_offset_side"));
    CHECK(listed(op, "tool_diameter"));
}

TEST_CASE("formulas follow from project variables through setups to operations",
          "[document][formula][scopes]") {
    ScopeProject f;
    (void)cmd::run(f.doc, "variable.add",
                   Json{{"name", "margin"}, {"formula", "#part_size_y / 20"}});
    CHECK(f.variable("margin").formula == "#part_size_y / 20");
    CHECK_THAT(std::stod(f.variable("margin").value), WithinAbs(hl::kWidth / 20, 1e-6));

    (void)cmd::run(f.doc, "setup.set",
                   Json{{"setup", f.setupId.toString()},
                        {"formulas", {{"stock_offset_side", "#margin * 2"}}}});
    CHECK_THAT(f.setup().stock.offsetSide, WithinAbs(4.0, 1e-9));
    CHECK(f.setup().formulas.at("stock_offset_side") == "#margin * 2");

    (void)cmd::run(f.doc, "operation.set",
                   Json{{"operation", "Drill"}, {"formulas", {{"dwell", "#stock_offset_side"}}}});
    CHECK_THAT(f.dwell(), WithinAbs(4.0, 1e-9));
    CHECK_NOTHROW(checkFormulas(f.doc.project(), f.drill(), formulaGeometry(f.doc)));

    // A new value at the top recomputes every scope below, in one undo step.
    (void)cmd::run(f.doc, "variable.set", Json{{"variable", "margin"}, {"value", "3"}});
    CHECK(f.variable("margin").formula.empty()); // a value replaces the formula
    CHECK_THAT(f.setup().stock.offsetSide, WithinAbs(6.0, 1e-9));
    CHECK_THAT(f.dwell(), WithinAbs(6.0, 1e-9));
    f.doc.undo();
    CHECK(f.variable("margin").formula == "#part_size_y / 20");
    CHECK_THAT(f.setup().stock.offsetSide, WithinAbs(4.0, 1e-9));
    CHECK_THAT(f.dwell(), WithinAbs(4.0, 1e-9));

    // Saved and read back: the formulas and their values.
    const Project loaded = projectFromJson(toJson(f.doc.project()));
    const Setup& s = *loaded.findSetup(f.setupId);
    CHECK(s.formulas.at("stock_offset_side") == "#margin * 2");
    CHECK(loaded.variables.front().formula == "#part_size_y / 20");
    CHECK_THAT(s.stock.offsetSide, WithinAbs(4.0, 1e-9));

    // A value typed in the field replaces its formula.
    Json fields = setupToJson(f.setup());
    fields["stock"]["offset_side"] = 5.0;
    (void)cmd::run(f.doc, "setup.set",
                   Json{{"setup", f.setupId.toString()}, {"fields", {{"stock", fields["stock"]}}}});
    CHECK(f.setup().formulas.count("stock_offset_side") == 0);
    CHECK_THAT(f.setup().stock.offsetSide, WithinAbs(5.0, 1e-9));
}

TEST_CASE("formulas that cannot be evaluated are refused or block generation",
          "[document][formula][scopes]") {
    ScopeProject f;

    // Refused at the command: an unknown name, a cycle between variables.
    CHECK_THROWS_AS(cmd::run(f.doc, "setup.set",
                             Json{{"setup", f.setupId.toString()},
                                  {"formulas", {{"stock_offset_side", "#nothing"}}}}),
                    Error);
    CHECK_THROWS_AS(
        cmd::run(f.doc, "setup.set",
                 Json{{"setup", f.setupId.toString()}, {"formulas", {{"no_such_field", "1"}}}}),
        Error);
    (void)cmd::run(f.doc, "variable.add", Json{{"name", "a"}, {"value", "1"}});
    (void)cmd::run(f.doc, "variable.add", Json{{"name", "b"}, {"formula", "#a + 1"}});
    CHECK(f.variable("b").value == "2");
    CHECK_THROWS_AS(cmd::run(f.doc, "variable.set", Json{{"variable", "a"}, {"formula", "#b"}}),
                    Error);

    // Made otherwise (a variable deleted): the problem names the field, generation refuses it,
    // and the stored value stays as it was.
    (void)cmd::run(
        f.doc, "setup.set",
        Json{{"setup", f.setupId.toString()}, {"formulas", {{"stock_offset_side", "#a * 3"}}}});
    CHECK_THAT(f.setup().stock.offsetSide, WithinAbs(3.0, 1e-9));
    (void)cmd::run(f.doc, "variable.remove", Json{{"variable", "a"}});
    const FormulaGeometry geometry = formulaGeometry(f.doc);
    const auto problems = setupFormulaProblems(f.doc.project(), f.setup(), geometry);
    REQUIRE(problems.size() == 1);
    CHECK(problems.front().field == "stock_offset_side");
    CHECK_THAT(f.setup().stock.offsetSide, WithinAbs(3.0, 1e-9));
    CHECK_THROWS_AS(checkFormulas(f.doc.project(), f.drill(), geometry), Error);
    CHECK_FALSE(variableFormulaProblems(f.doc.project(), geometry).empty()); // b uses #a too
}

TEST_CASE("a cycle between project variables names each of them", "[document][formula][scopes]") {
    Project p;
    p.variables.push_back({"a", "0", "#b + 1"});
    p.variables.push_back({"b", "0", "#a + 1"});
    const auto problems = variableFormulaProblems(p);
    CHECK(problems.size() == 2);
}

TEST_CASE("model variable names never take a name already read", "[document][formula][scopes]") {
    Project p;
    for (const char* name : {"Plate", "Plate.step", "Plate_2", "Part", "Jaw"}) {
        ModelEntry m;
        m.id = Uuid::generate();
        m.name = name;
        p.models.push_back(m);
    }
    p.variables.push_back({"jaw_size_x", "2", {}});
    std::vector<std::string> names;
    for (const auto& [id, name] : modelVariableNames(p)) {
        names.push_back(name);
    }
    CHECK(names == std::vector<std::string>{"plate", "plate_2", "plate_2_2", "part_2", "jaw_2"});
    // The project variable keeps its own value, in the list and in formulas.
    const auto values = projectVariables(p);
    REQUIRE(values.size() == 1);
    CHECK(values.front().value == 2.0);
}

TEST_CASE("a value given replaces its formula, even the one it computes",
          "[document][formula][scopes]") {
    ScopeProject f;
    (void)cmd::run(f.doc, "setup.set",
                   Json{{"setup", f.setupId.toString()},
                        {"formulas", {{"stock_offset_side", "#part_size_y / 10"}}}});
    REQUIRE(f.setup().formulas.count("stock_offset_side") == 1);
    const double now = f.setup().stock.offsetSide;
    (void)cmd::run(
        f.doc, "setup.set",
        Json{{"setup", f.setupId.toString()}, {"fields", {{"stock", {{"offset_side", now}}}}}});
    CHECK(f.setup().formulas.count("stock_offset_side") == 0);
    // A field the patch does not set keeps its formula.
    (void)cmd::run(f.doc, "setup.set",
                   Json{{"setup", f.setupId.toString()},
                        {"formulas", {{"stock_offset_top", "#part_size_z / 10"}}}});
    (void)cmd::run(
        f.doc, "setup.set",
        Json{{"setup", f.setupId.toString()}, {"fields", {{"stock", {{"offset_side", 2.0}}}}}});
    CHECK(f.setup().formulas.count("stock_offset_top") == 1);
}

TEST_CASE("pattern formulas: checked as a pattern, replaced by values, carried with the folder",
          "[document][formula][scopes][patterns]") {
    ScopeProject f;
    const Json row{{"type", "linear"},
                   {"direction1", {{"axis", "x"}, {"count", 2}, {"spacing", 12.0}}}};
    const Json r = cmd::run(f.doc, "folder.add",
                            Json{{"setup", f.setupId.toString()},
                                 {"name", "Row"},
                                 {"operations", {"Drill"}},
                                 {"pattern", row}});
    const std::string folder = r.at("id").get<std::string>();
    const std::string spacing = "pattern." + folder + ".spacing_1";

    // A spacing of 0 for two instances is no pattern: refused as given.
    CHECK_THROWS_AS(cmd::run(f.doc, "setup.set",
                             Json{{"setup", f.setupId.toString()},
                                  {"formulas", {{spacing, "#part_size_x * 0"}}}}),
                    Error);
    (void)cmd::run(
        f.doc, "setup.set",
        Json{{"setup", f.setupId.toString()}, {"formulas", {{spacing, "#part_size_x / 4"}}}});
    CHECK_THAT(f.setup().folders.front().pattern->first.spacing, WithinAbs(hl::kLength / 4, 1e-9));

    // Duplicated, with its setup or alone: the copies keep the formula under their own ids.
    (void)cmd::run(f.doc, "folder.duplicate", Json{{"folder", folder}});
    REQUIRE(f.setup().folders.size() == 2);
    const std::string copy = f.setup().folders.back().id.toString();
    CHECK(f.setup().formulas.count("pattern." + copy + ".spacing_1") == 1);
    (void)cmd::run(f.doc, "setup.duplicate", Json{{"setup", f.setupId.toString()}});
    const Setup& twin = f.doc.project().setups.back();
    REQUIRE(twin.folders.size() == 2);
    for (const OperationFolder& folderCopy : twin.folders) {
        CHECK(twin.formulas.count("pattern." + folderCopy.id.toString() + ".spacing_1") == 1);
    }

    // A value given through folder.set replaces it, whatever the value (20 is the formula's
    // 13 plus 7: no mark is taken for a value given).
    (void)cmd::run(
        f.doc, "setup.set",
        Json{{"setup", f.setupId.toString()}, {"formulas", {{spacing, "#part_size_x / 4 - 7"}}}});
    REQUIRE_THAT(f.setup().folders.front().pattern->first.spacing, WithinAbs(13.0, 1e-9));
    const Json wider{{"direction1", {{"spacing", 20.0}}}};
    (void)cmd::run(f.doc, "folder.set", Json{{"folder", folder}, {"pattern", wider}});
    CHECK(f.setup().formulas.count(spacing) == 0);
    CHECK_THAT(f.setup().folders.front().pattern->first.spacing, WithinAbs(20.0, 1e-9));
}

TEST_CASE("a model renamed never hands its variables' name to another",
          "[document][formula][scopes]") {
    Project p;
    for (const char* name : {"Plate", "Plate.step"}) {
        ModelEntry m;
        m.name = name;
        m.sha256 = std::string(64, 'a'); // no file: a name to read, no geometry
        p.models.push_back(m);
    }
    Document doc(p);
    const auto names = [&] {
        std::vector<std::string> out;
        for (const auto& [id, name] : modelVariableNames(doc.project())) {
            out.push_back(name);
        }
        return out;
    };
    REQUIRE(names() == std::vector<std::string>{"plate", "plate_2"});
    CHECK(doc.project().models.back().variableName == "plate_2"); // kept, and saved
    ::ocam::test::edit(doc).modify("rename", [](Project& pr) { pr.models.front().name = "Base"; });
    CHECK(names() == std::vector<std::string>{"base", "plate_2"}); // #plate_* reads none
    const Project loaded = projectFromJson(toJson(doc.project()));
    CHECK(loaded.models.back().variableName == "plate_2");
}

TEST_CASE("values that do not settle keep theirs from before the edit, and so do the operations "
          "that cannot be evaluated with them",
          "[document][formula][scopes]") {
    ScopeProject f;
    REQUIRE(f.setup().originFrom); // the WCS at the stock's top: its top offset moves it
    (void)cmd::run(f.doc, "variable.add", Json{{"name", "gain"}, {"value", "0"}});
    (void)cmd::run(f.doc, "variable.add", Json{{"name", "threshold"}, {"value", "0"}});
    // The part's top is the top offset below the WCS: with a gain, each pass adds to it.
    (void)cmd::run(f.doc, "setup.set",
                   Json{{"setup", f.setupId.toString()},
                        {"formulas", {{"stock_offset_top", "1 + #gain * (1 - #part_max_z)"}}}});
    (void)cmd::run(
        f.doc, "operation.set",
        Json{{"operation", "Drill"}, {"formulas", {{"dwell", "#stock_offset_top - #threshold"}}}});
    REQUIRE_THAT(f.setup().stock.offsetTop, WithinAbs(1.0, 1e-9));
    REQUIRE_THAT(f.dwell(), WithinAbs(1.0, 1e-9));

    // Both at once: the offset does not settle (3, 5, 7...), so it keeps 1; the dwell, which the
    // passes gave 3 and more, cannot be evaluated with it (1 - 2 is below 0): it keeps 1 too.
    ::ocam::test::edit(f.doc).modify("both", [](Project& p) {
        for (ProjectVariable& v : p.variables) {
            v.value = v.name == "gain" ? "1" : "2";
        }
    });
    CHECK_THAT(f.setup().stock.offsetTop, WithinAbs(1.0, 1e-9));
    CHECK_THAT(f.dwell(), WithinAbs(1.0, 1e-9));
    const FormulaGeometry geometry = formulaGeometry(f.doc);
    CHECK_FALSE(setupFormulaProblems(f.doc.project(), f.setup(), geometry).empty());
    CHECK_FALSE(operationFormulaProblems(f.doc.project(), f.drill(), true, geometry).empty());

    // An edit made as a whole (the GUI's) settles them as the commands do: the project renamed.
    cmd::applyChange(f.doc, "Rename project", [](Project& p) { p.name = "Renamed"; });
    CHECK(f.doc.project().name == "Renamed");
    CHECK_THAT(f.setup().stock.offsetTop, WithinAbs(1.0, 1e-9));
}

TEST_CASE("a value whose formula fails only once the passes are done keeps its value",
          "[document][formula][scopes]") {
    ScopeProject f;
    REQUIRE(f.setup().originFrom);
    (void)cmd::run(f.doc, "variable.add", Json{{"name", "gain"}, {"value", "0"}});
    (void)cmd::run(
        f.doc, "setup.set",
        Json{{"setup", f.setupId.toString()}, {"formulas", {{"stock_offset_top", "1"}}}});
    // The offset itself (the part's top is that far below the WCS), plus the gain: each pass
    // adds it, until 5 divides by zero.
    (void)cmd::run(
        f.doc, "setup.set",
        Json{{"setup", f.setupId.toString()},
             {"formulas", {{"stock_offset_top", "-#part_max_z + #gain + 0 / (5 + #part_max_z)"}}}});
    REQUIRE_THAT(f.setup().stock.offsetTop, WithinAbs(1.0, 1e-9));
    ::ocam::test::edit(f.doc).modify("gain", [](Project& p) { p.variables.front().value = "1"; });
    CHECK_THAT(f.setup().stock.offsetTop, WithinAbs(1.0, 1e-9));
    CHECK_FALSE(setupFormulaProblems(f.doc.project(), f.setup(), formulaGeometry(f.doc)).empty());
}

TEST_CASE("a placement formula does not undo a value kept from before the edit",
          "[document][formula][scopes]") {
    ScopeProject f;
    REQUIRE(f.setup().originFrom);
    (void)cmd::run(f.doc, "variable.add", Json{{"name", "gain"}, {"value", "0"}});
    ::ocam::test::edit(f.doc).modify(
        "placed", [&](Project& p) { p.findSetup(f.setupId)->placement = SetupPlacement{}; });
    (void)cmd::run(f.doc, "setup.set",
                   Json{{"setup", f.setupId.toString()},
                        {"formulas",
                         {{"stock_offset_top", "1 + #gain * (1 - #part_max_z)"},
                          {"placement_offset_x", "0"}}}});
    REQUIRE_THAT(f.setup().stock.offsetTop, WithinAbs(1.0, 1e-9));
    const Vec3 origin = f.setup().wcs.origin;

    // The offset does not settle: it keeps 1, and the placement's formula, evaluated again
    // after the placement is kept in place, leaves it so; the origin is the one measured at 1.
    ::ocam::test::edit(f.doc).modify("gain", [](Project& p) { p.variables.front().value = "1"; });
    CHECK_THAT(f.setup().stock.offsetTop, WithinAbs(1.0, 1e-9));
    CHECK((f.setup().wcs.origin - origin).norm() < 1e-9);
    CHECK_FALSE(setupFormulaProblems(f.doc.project(), f.setup(), formulaGeometry(f.doc)).empty());
}

TEST_CASE("a project opened measures the WCS origin again when a formula moves what it is "
          "measured from",
          "[document][formula][scopes]") {
    ScopeProject f;
    REQUIRE(f.setup().originFrom);
    (void)cmd::run(
        f.doc, "setup.set",
        Json{{"setup", f.setupId.toString()}, {"formulas", {{"stock_offset_top", "2"}}}});
    const Vec3 atTwo = f.setup().wcs.origin;
    // Saved with the value 5 and the origin measured at 5, as a file of another version could
    // be: opened, the formula gives 2 again and the origin follows it.
    ::ocam::test::edit(f.doc).modify("five", [&](Project& p) {
        Setup& s = *p.findSetup(f.setupId);
        s.formulas.erase("stock_offset_top");
        s.stock.offsetTop = 5.0;
    });
    REQUIRE((f.setup().wcs.origin - atTwo).norm() > 1.0);
    Project stale = f.doc.project();
    stale.findSetup(f.setupId)->formulas["stock_offset_top"] = "2";
    ::ocam::test::edit(f.doc).putProject(stale);
    const std::filesystem::path path =
        std::filesystem::temp_directory_path() / "oxcam-formula-open-origin.ocam";
    f.doc.save(path);
    CancelToken cancel;
    NullProgress progress;
    const Document opened = Document::open(path, cancel, progress);
    std::filesystem::remove(path);
    const Setup& setup = *opened.project().findSetup(f.setupId);
    CHECK_THAT(setup.stock.offsetTop, WithinAbs(2.0, 1e-9));
    CHECK((setup.wcs.origin - atTwo).norm() < 1e-6);
}

TEST_CASE("a model added never takes the name of another's variables that formulas still read",
          "[document][formula][scopes]") {
    Project p;
    ModelEntry bracket;
    bracket.name = "Bracket.step";
    bracket.sha256 = std::string(64, 'a'); // no file: a name to read, no geometry
    p.models.push_back(bracket);
    ProjectVariable width;
    width.name = "width";
    width.formula = "#bracket_size_x";
    width.value = "0";
    p.variables.push_back(width);
    Document doc(p);
    // The model renamed: #bracket_size_x reads no model.
    ::ocam::test::edit(doc).modify("rename", [](Project& pr) { pr.models.front().name = "Base"; });
    // Another bracket.step added: numbered, so the formula still reads none.
    ::ocam::test::edit(doc).modify("add", [&](Project& pr) {
        ModelEntry added;
        added.name = "bracket.step";
        added.sha256 = std::string(64, 'b');
        pr.models.push_back(added);
    });
    const auto names = modelVariableNames(doc.project());
    REQUIRE(names.size() == 2);
    CHECK(names[0].second == "base");
    CHECK(names[1].second == "bracket_2");
    CHECK(doc.project().models.back().variableName == "bracket_2"); // kept, and saved
    // A model added with a name no formula reads keeps its plain name.
    ::ocam::test::edit(doc).modify("add", [&](Project& pr) {
        ModelEntry added;
        added.name = "Clamp.step";
        added.sha256 = std::string(64, 'c');
        pr.models.push_back(added);
    });
    CHECK(modelVariableNames(doc.project()).back().second == "clamp");
}

namespace {

/// A project with a model Bracket.step and a variable reading #bracket_size_x.
Project bracketProject() {
    Project p;
    ModelEntry bracket;
    bracket.name = "Bracket.step";
    bracket.sha256 = std::string(64, 'a'); // no file: a name to read, no geometry
    p.models.push_back(bracket);
    ProjectVariable width;
    width.name = "width";
    width.formula = "#bracket_size_x";
    width.value = "0";
    p.variables.push_back(width);
    return p;
}

ModelEntry addedBracket() {
    ModelEntry added;
    added.name = "bracket.step";
    added.sha256 = std::string(64, 'b');
    return added;
}

} // namespace

TEST_CASE("a model renamed and another added in one edit leaves the old name's formulas reading "
          "none",
          "[document][formula][scopes]") {
    Document doc(bracketProject());
    ::ocam::test::edit(doc).modify("rename and add", [](Project& pr) {
        pr.models.front().name = "Base";
        pr.models.push_back(addedBracket());
    });
    const auto names = modelVariableNames(doc.project());
    REQUIRE(names.size() == 2);
    CHECK(names[0].second == "base");
    CHECK(names[1].second == "bracket_2");
    // The model still named Bracket: one added with its name is numbered as before.
    Document kept(bracketProject());
    ::ocam::test::edit(kept).modify("add",
                                    [](Project& pr) { pr.models.push_back(addedBracket()); });
    const auto keptNames = modelVariableNames(kept.project());
    REQUIRE(keptNames.size() == 2);
    CHECK(keptNames[0].second == "bracket");
    CHECK(keptNames[1].second == "bracket_2");
}

TEST_CASE("a model added is not given a number whose variables are a project variable's",
          "[document][formula][scopes]") {
    Project p = bracketProject();
    ProjectVariable taken;
    taken.name = "bracket_2_size_x";
    taken.value = "4";
    p.variables.push_back(taken);
    Document doc(p);
    ::ocam::test::edit(doc).modify("rename", [](Project& pr) { pr.models.front().name = "Base"; });
    ::ocam::test::edit(doc).modify("add", [](Project& pr) { pr.models.push_back(addedBracket()); });
    const auto names = modelVariableNames(doc.project());
    REQUIRE(names.size() == 2);
    CHECK(names[0].second == "base");
    CHECK(names[1].second == "bracket_3");
    CHECK(doc.project().models.back().variableName == "bracket_3");
}

TEST_CASE("a milling setup's formulas do not measure the part's diameter",
          "[document][formula][scopes]") {
    ScopeProject f;
    int radii = 0;
    FormulaGeometry geometry = formulaGeometry(f.doc);
    const auto radius = geometry.radius;
    geometry.radius = [&](const Uuid& id, const Vec3& point, const Vec3& direction) {
        ++radii;
        return radius(id, point, direction);
    };
    const auto vars = setupVariables(f.doc.project(), f.setup(), geometry);
    CHECK(listed(vars, "part_size_x"));
    CHECK_FALSE(listed(vars, "part_diameter"));
    CHECK(radii == 0);
}
