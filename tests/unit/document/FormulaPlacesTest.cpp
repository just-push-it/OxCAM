// SPDX-FileCopyrightText: OxCAM contributors
// SPDX-License-Identifier: GPL-3.0-or-later
//
// Formulas in the fields that took only numbers after #321 (issue #345, DL-0126): the setup's
// workholding (the soft jaws' bore, a member's travel), the placement's rotations, a model's
// position and rotation, an open contour's extensions and an operation's orientation angles.

#include "DocumentProbe.hpp"

#include <ocam/cad/SubShape.hpp>
#include <ocam/document/Commands.hpp>
#include <ocam/document/Document.hpp>
#include <ocam/document/Formulas.hpp>
#include <ocam/document/ModelPlacement.hpp>
#include <ocam/document/ProjectIo.hpp>
#include <ocam/foundation/Error.hpp>

#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_floating_point.hpp>

#include <algorithm>
#include <filesystem>
#include <string>
#include <vector>

using namespace ocam;
using namespace ocam::document;
namespace cmd = ocam::document::commands;
using Catch::Matchers::WithinAbs;

namespace {

/// hole_levels.step with a setup on it, a 6 mm drill, a drilling "Drill" and a project variable
/// #w = 2.
struct PlacesProject {
    Document doc;
    Uuid modelId;
    Uuid setupId;

    PlacesProject() {
        CancelToken cancel;
        NullProgress progress;
        modelId = ::ocam::test::edit(doc).importModel(
            std::filesystem::path(OCAM_FIXTURE_DIR) / "hole_levels.step", cancel, progress);
        setupId = ::ocam::test::edit(doc).addSetup(modelId);
        (void)cmd::run(doc, "tool.add", Json{{"type", "drill"}, {"diameter", 6.0}});
        (void)cmd::run(doc, "operation.add",
                       Json{{"setup", setupId.toString()},
                            {"type", "drill"},
                            {"name", "Drill"},
                            {"tool", "T1"}});
        (void)cmd::run(doc, "variable.add", Json{{"name", "w"}, {"value", "2"}});
    }

    const ModelEntry& model() const { return *doc.project().findModel(modelId); }
    const Setup& setup() const { return *doc.project().findSetup(setupId); }
    const Operation& drill() const { return setup().operations.front(); }
    double angle(int axis) const { return radToDeg(placementAngles(model().placement)[axis]); }
};

/// A project of its own (no document): a setup on a vise with a moving member "Slide" and soft
/// jaws, placed on its machine, and an operation with an open contour of two edges.
Project handMade() {
    Project p;
    WorkholdingTemplate vise;
    vise.name = "Vise";
    WorkholdingMember slide;
    slide.name = "Slide";
    slide.minTravel = 0.0;
    slide.maxTravel = 50.0;
    vise.members.push_back(slide);
    WorkholdingPart body; // the file wants one
    body.name = "Body";
    body.sha256 = std::string(64, 'a');
    vise.parts.push_back(body);
    p.workholdings.push_back(vise);
    Setup s;
    SetupWorkholding w;
    w.templateId = vise.id;
    w.travel["Slide"] = 5.0;
    w.softBore = SoftBore{std::nullopt, 0.1, 12.0, 30.0};
    s.workholding = w;
    s.placement = SetupPlacement{};
    Operation op;
    op.type = "contour2d";
    op.name = "Contour";
    for (int i = 0; i < 2; ++i) {
        ShapeRef r;
        r.type = cad::SubShapeType::Edge;
        r.index = i + 1;
        r.contour = 1;
        op.geometry.push_back(r);
    }
    s.operations.push_back(op);
    p.setups.push_back(s);
    p.variables.push_back({"w", "2", {}});
    return p;
}

} // namespace

TEST_CASE("the workholding's bore, a member's travel and the placement's turns take formulas",
          "[document][formula][scopes]") {
    Project p = handMade();
    Setup& s = p.setups.front();
    CHECK(findSetupField(p, s, "workholding_bore_clearance"));
    CHECK(findSetupField(p, s, "workholding_bore_depth"));
    CHECK(findSetupField(p, s, "workholding_bore_clamp_diameter"));
    CHECK_FALSE(findSetupField(p, s, "workholding_bore_diameter")); // bored to the held one
    CHECK(findSetupField(p, s, "workholding.travel.Slide"));
    CHECK(findSetupField(p, s, "placement_rotation_z"));
    // The bore's and the placement's are variables; a member's travel is named by its item.
    const std::vector<tooling::FormulaVariable> variables = setupVariables(p, s);
    const auto listed = [&](const std::string& name) {
        return std::any_of(variables.begin(), variables.end(),
                           [&](const tooling::FormulaVariable& v) { return v.name == name; });
    };
    CHECK(listed("workholding_bore_depth"));
    CHECK(listed("placement_rotation_z"));
    CHECK_FALSE(listed("workholding.travel.Slide"));
    CHECK(isBuiltinVariable("workholding_bore_clamp_diameter"));

    s.formulas["workholding_bore_depth"] = "#w * 7";
    s.formulas["workholding_bore_clamp_diameter"] = "#workholding_bore_depth + 1";
    s.formulas["workholding.travel.Slide"] = "#w * 10";
    s.formulas["placement_rotation_z"] = "#w * 45";
    CHECK(applyFormulas(p).empty());
    const Setup& done = p.setups.front();
    CHECK_THAT(done.workholding->softBore->depth, WithinAbs(14.0, 1e-9));
    CHECK_THAT(done.workholding->softBore->clampDiameter, WithinAbs(15.0, 1e-9));
    CHECK_THAT(done.workholding->travel.at("Slide"), WithinAbs(20.0, 1e-9));
    CHECK_THAT(done.placement->rotation.z(), WithinAbs(90.0, 1e-9));

    // A travel outside the member's range is its formula's problem: the value stays.
    p.variables.front().value = "9";
    const std::vector<ProjectFormulaProblem> problems = applyFormulas(p);
    REQUIRE(problems.size() == 2); // the travel (90) and the turn (405)
    CHECK_THAT(p.setups.front().workholding->travel.at("Slide"), WithinAbs(20.0, 1e-9));

    // Saved and read back.
    const Project loaded = projectFromJson(toJson(p));
    CHECK(loaded.setups.front().formulas.at("workholding.travel.Slide") == "#w * 10");
    CHECK(loaded.setups.front().formulas.at("placement_rotation_z") == "#w * 45");

    // Bored to a typed diameter: its field takes the clearance's place, whose formula goes.
    p.setups.front().workholding->softBore->diameter = 20.0;
    p.setups.front().formulas["workholding_bore_clearance"] = "0.2";
    p.setups.front().formulas["workholding_bore_diameter"] = "#w * 3";
    (void)applyFormulas(p);
    CHECK_FALSE(p.setups.front().formulas.contains("workholding_bore_clearance"));
    CHECK_THAT(*p.setups.front().workholding->softBore->diameter, WithinAbs(27.0, 1e-9));
}

TEST_CASE("an open contour's extensions and an operation's turns take formulas",
          "[document][formula][scopes]") {
    Project p = handMade();
    Operation& op = p.setups.front().operations.front();
    CHECK(findOperationField(p, op, "contour.1.extend_start"));
    CHECK(findOperationField(p, op, "contour.1.extend_end"));
    CHECK_FALSE(findOperationField(p, op, "contour.2.extend_start"));
    CHECK_FALSE(findOperationField(p, op, "orientation.tilt")); // no orientation of its own

    op.formulas["contour.1.extend_start"] = "#w + 0.5";
    op.formulas["contour.1.extend_end"] = "#w * 2";
    op.orientation = ToolOrientation{};
    op.formulas["orientation.tilt"] = "#w * 15";
    op.formulas["orientation.spin"] = "-#w * 45";
    CHECK(applyFormulas(p).empty());
    const Operation& done = p.setups.front().operations.front();
    for (const ShapeRef& r : done.geometry) {
        CHECK_THAT(r.extendStart, WithinAbs(2.5, 1e-9));
        CHECK_THAT(r.extendEnd, WithinAbs(4.0, 1e-9));
    }
    const OrientationAngles angles = done.orientation->angles();
    CHECK_THAT(radToDeg(angles.tilt), WithinAbs(30.0, 1e-9));
    CHECK_THAT(radToDeg(angles.lean), WithinAbs(0.0, 1e-9));
    CHECK_THAT(radToDeg(angles.spin), WithinAbs(-90.0, 1e-9));
    // The stored turns give the same values again.
    CHECK(operationFormulaProblems(p, done).empty());

    // Saved and read back.
    const Project loaded = projectFromJson(toJson(p));
    CHECK(loaded.setups.front().operations.front().formulas.at("orientation.tilt") == "#w * 15");

    // The orientation reset and the contour gone take their formulas with them.
    Operation& again = p.setups.front().operations.front();
    again.orientation.reset();
    again.geometry.clear();
    CHECK(applyFormulas(p).empty());
    CHECK(p.setups.front().operations.front().formulas.empty());
}

TEST_CASE("a model's position and rotation take formulas of the project's variables",
          "[document][formula][scopes]") {
    PlacesProject f;
    const Project& p = f.doc.project();
    CHECK(findModelField(p, "origin_x"));
    CHECK(findModelField(p, "rotation_z"));
    CHECK_FALSE(findModelField(p, "rotation_w"));

    (void)cmd::run(f.doc, "model.set",
                   Json{{"model", f.modelId.toString()},
                        {"formulas",
                         {{"origin_x", "#w * 5"},
                          {"origin_z", "-#hole_levels_size_z"},
                          {"rotation_z", "#w * 45"}}}});
    CHECK_THAT(f.model().placement.origin.x(), WithinAbs(10.0, 1e-9));
    CHECK_THAT(f.model().placement.origin.z(), WithinAbs(-20.0, 1e-9));
    CHECK_THAT(f.angle(2), WithinAbs(90.0, 1e-9));

    // A new value of the variable moves it, in one undo step.
    (void)cmd::run(f.doc, "variable.set", Json{{"variable", "w"}, {"value", "1"}});
    CHECK_THAT(f.model().placement.origin.x(), WithinAbs(5.0, 1e-9));
    CHECK_THAT(f.angle(2), WithinAbs(45.0, 1e-9));
    f.doc.undo();
    CHECK_THAT(f.model().placement.origin.x(), WithinAbs(10.0, 1e-9));

    // A value given replaces its own formula, not the others'.
    (void)cmd::run(
        f.doc, "model.set",
        Json{{"model", f.modelId.toString()}, {"origin", Json::array({3.0, 0.0, -20.0})}});
    CHECK_FALSE(f.model().formulas.contains("origin_x"));
    CHECK(f.model().formulas.contains("origin_z"));
    CHECK(f.model().formulas.contains("rotation_z"));
    CHECK_THAT(f.model().placement.origin.x(), WithinAbs(3.0, 1e-9));

    // A formula that cannot be evaluated is refused; an unknown field too.
    CHECK_THROWS_AS(
        cmd::run(f.doc, "model.set",
                 Json{{"model", f.modelId.toString()}, {"formulas", {{"origin_y", "#nothing"}}}}),
        Error);
    CHECK_THROWS_AS(
        cmd::run(f.doc, "model.set",
                 Json{{"model", f.modelId.toString()}, {"formulas", {{"origin_w", "1"}}}}),
        Error);

    // The GUI's way (a change made as a whole): a formula set in the field.
    cmd::applyChange(f.doc, "Set formula of origin_y",
                     [&](Project& pr) { pr.models.front().formulas["origin_y"] = "#w"; });
    CHECK_THAT(f.model().placement.origin.y(), WithinAbs(2.0, 1e-9));

    // Saved and opened again: the formulas and their values.
    const std::filesystem::path path =
        std::filesystem::temp_directory_path() / "oxcam-formula-model-placement.ocam";
    f.doc.save(path);
    CancelToken cancel;
    NullProgress progress;
    const Document opened = Document::open(path, cancel, progress);
    std::filesystem::remove(path);
    const ModelEntry& m = *opened.project().findModel(f.modelId);
    CHECK(m.formulas.at("rotation_z") == "#w * 45");
    CHECK_THAT(m.placement.origin.y(), WithinAbs(2.0, 1e-9));
    CHECK_THAT(radToDeg(placementAngles(m.placement).z()), WithinAbs(90.0, 1e-9));

    // A formula broken after the fact keeps the value and stops the setup's operations.
    (void)cmd::run(f.doc, "variable.remove", Json{{"variable", "w"}});
    CHECK_THAT(f.model().placement.origin.y(), WithinAbs(2.0, 1e-9));
    CHECK_FALSE(modelFormulaProblems(f.doc.project(), f.model(), formulaGeometry(f.doc)).empty());
    CHECK_THROWS_AS(checkFormulas(f.doc.project(), f.drill(), formulaGeometry(f.doc)), Error);
}

TEST_CASE("an open contour's extension takes a formula as the contour's settings commit it",
          "[document][formula][scopes]") {
    PlacesProject f;
    const cad::Model& model = *f.doc.model(f.modelId);
    ShapeRef edge;
    for (int i = 1; i <= cad::subShapeCount(model, cad::SubShapeType::Edge); ++i) {
        const cad::ShapeSignature sig = cad::signatureOf(model, cad::SubShapeType::Edge, i);
        if (!sig.direction.isZero()) {
            edge = {f.modelId, cad::SubShapeType::Edge, i, sig};
            break;
        }
    }
    edge.contour = 1;
    (void)cmd::run(f.doc, "operation.add",
                   Json{{"setup", f.setupId.toString()}, {"type", "contour2d"}, {"name", "Edge"}});
    const Uuid opId = f.setup().operations.back().id;
    cmd::applyChange(f.doc, "Pick",
                     [&](Project& pr) { pr.findOperation(opId)->geometry = {edge}; });
    // As OK in the settings: the formula, then the values the dialog shows (the old one).
    cmd::applyChange(f.doc, "Contour settings", [&](Project& pr) {
        Operation& o = *pr.findOperation(opId);
        o.formulas["contour.1.extend_start"] = "#w / 4";
        for (ShapeRef& r : o.geometry) {
            r.extendStart = 0.0;
            r.extendEnd = 0.0;
        }
    });
    const Operation& op = *f.doc.project().findOperation(opId);
    CHECK(op.formulas.count("contour.1.extend_start") == 1);
    CHECK_THAT(op.geometry.front().extendStart, WithinAbs(0.5, 1e-9));
}

TEST_CASE("a fixture's placement formula broken stops the setup's operations",
          "[document][formula][scopes]") {
    PlacesProject f;
    CancelToken cancel;
    NullProgress progress;
    const Uuid fixture = ::ocam::test::edit(f.doc).importModel(
        std::filesystem::path(OCAM_FIXTURE_DIR) / "hole_levels.step", cancel, progress);
    cmd::applyChange(f.doc, "Fixture", [&](Project& pr) {
        pr.findSetup(f.setupId)->fixtures = {fixture};
        for (ModelEntry& m : pr.models) {
            if (m.id == fixture) {
                m.formulas["origin_x"] = "#w * 50";
            }
        }
    });
    CHECK_THAT(f.doc.project().findModel(fixture)->placement.origin.x(), WithinAbs(100.0, 1e-9));
    CHECK_NOTHROW(checkFormulas(f.doc.project(), f.drill(), formulaGeometry(f.doc)));
    (void)cmd::run(f.doc, "variable.remove", Json{{"variable", "w"}});
    CHECK_THROWS_AS(checkFormulas(f.doc.project(), f.drill(), formulaGeometry(f.doc)), Error);
}

TEST_CASE("a turn given to operation.set replaces its formula unless the formula is given too",
          "[document][formula][scopes]") {
    PlacesProject f;
    (void)cmd::run(
        f.doc, "operation.add",
        Json{{"setup", f.setupId.toString()}, {"type", "contour2d"}, {"name", "Turned"}});
    const auto spin = [&] {
        return radToDeg(f.setup().operations.back().orientation->angles().spin);
    };
    const auto formulas = [&] {
        return f.setup().operations.back().formulas;
    };
    (void)cmd::run(f.doc, "operation.set",
                   Json{{"operation", "Turned"}, {"tool_orientation", {{"spin", 10.0}}}});
    (void)cmd::run(f.doc, "operation.set",
                   Json{{"operation", "Turned"}, {"formulas", {{"orientation.spin", "#w * 15"}}}});
    CHECK_THAT(spin(), WithinAbs(30.0, 1e-9));
    (void)cmd::run(f.doc, "operation.set",
                   Json{{"operation", "Turned"}, {"tool_orientation", {{"spin", 60.0}}}});
    CHECK_FALSE(formulas().contains("orientation.spin"));
    CHECK_THAT(spin(), WithinAbs(60.0, 1e-9));
    (void)cmd::run(f.doc, "operation.set",
                   Json{{"operation", "Turned"},
                        {"tool_orientation", {{"spin", 5.0}}},
                        {"formulas", {{"orientation.spin", "#w"}}}});
    CHECK(formulas().at("orientation.spin") == "#w");
    CHECK_THAT(spin(), WithinAbs(2.0, 1e-9));
}
