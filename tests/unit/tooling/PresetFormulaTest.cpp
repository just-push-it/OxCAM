// SPDX-FileCopyrightText: OxCAM contributors
// SPDX-License-Identifier: GPL-3.0-or-later
//
// Formulas in a cutting preset's fields (issue #191): evaluated in the tool's unit with the
// tool's variables, each value rounded as its field shows it and stored as the preset's value.

#include <ocam/foundation/Error.hpp>
#include <ocam/tooling/Formulas.hpp>
#include <ocam/tooling/ToolLibrary.hpp>

#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_floating_point.hpp>
#include <catch2/matchers/catch_matchers_string.hpp>

using namespace ocam;
using namespace ocam::tooling;
using Catch::Matchers::ContainsSubstring;
using Catch::Matchers::WithinAbs;

namespace {

Tool endMill(LengthUnit unit) {
    Tool t = makeFlatEndMill(1, 12.7, 25.0, 75.0); // 1/2"
    t.mill.flutes = 4;
    t.unit = unit;
    t.presets.push_back(defaultPreset(t));
    return t;
}

} // namespace

TEST_CASE("preset formulas use the tool's variables, in the tool's unit", "[tooling][formula]") {
    SECTION("millimetres") {
        Tool t = endMill(LengthUnit::Millimeter);
        CuttingPreset& p = t.presets.front();
        p.formulas = {{"plunge_feed", "#tool_diameter * 20"},
                      {"axial_depth", "#tool_diameter / 4"}};
        CHECK(applyPresetFormulas(t).empty());
        CHECK_THAT(p.plungeFeed, WithinAbs(254.0 / 60.0, 1e-12)); // 254 mm/min
        CHECK_THAT(p.axialDepth, WithinAbs(3.175, 1e-12));        // rounded to 4 decimals
    }
    SECTION("inches") {
        Tool t = endMill(LengthUnit::Inch);
        CuttingPreset& p = t.presets.front();
        p.formulas = {{"plunge_feed", "#tool_diameter * 20"},
                      {"axial_depth", "#tool_diameter / 4"}};
        CHECK(applyPresetFormulas(t).empty());
        CHECK_THAT(p.plungeFeed, WithinAbs(10.0 * 25.4 / 60.0, 1e-12)); // 10 in/min
        CHECK_THAT(p.axialDepth, WithinAbs(0.125 * 25.4, 1e-12));
    }
}

TEST_CASE("a spindle speed or feed rate formula sets the cutting speed or feed per tooth",
          "[tooling][formula]") {
    Tool t = endMill(LengthUnit::Millimeter);
    CuttingPreset& p = t.presets.front();
    p.formulas = {{"spindle_rpm", "10000"}, {"feed_rate", "2000"}};
    CHECK(applyPresetFormulas(t).empty());
    CHECK_THAT(p.spindleSpeed(t.mill.diameter) * 60.0, WithinAbs(10000.0, 1e-9));
    CHECK_THAT(p.feedRate(t.mill.diameter, 4) * 60.0, WithinAbs(2000.0, 1e-9));
    const PresetField* rpm = findPresetField("spindle_rpm");
    REQUIRE(rpm);
    CHECK_THAT(presetFieldValue(*rpm, p, t, t.unit), WithinAbs(10000.0, 1e-9));
}

TEST_CASE("preset formulas that cannot be evaluated leave the value and say why",
          "[tooling][formula]") {
    Tool t = endMill(LengthUnit::Millimeter);
    CuttingPreset& p = t.presets.front();
    const double ramp = p.rampAngle;
    p.formulas = {{"ramp_angle", "#tool_pitch"},
                  {"axial_depth", "-1"},
                  {"nope", "1"},
                  {"plunge_feed", "60 / (#tool_flutes - 4)"}};
    const std::vector<FormulaProblem> problems = applyPresetFormulas(t);
    REQUIRE(problems.size() == 4);
    CHECK(p.rampAngle == ramp);
    std::string all;
    for (const FormulaProblem& f : problems) {
        all += f.text() + "\n";
    }
    CHECK_THAT(all, ContainsSubstring("Ramp angle: #tool_pitch has no value"));
    CHECK_THAT(all, ContainsSubstring("outside the field's range"));
    CHECK_THAT(all, ContainsSubstring("no such field"));
    CHECK_THAT(all, ContainsSubstring("division by zero (at character 4"));
}

TEST_CASE("preset formulas are saved in tool libraries", "[tooling][formula]") {
    ToolLibrary lib;
    lib.tools.push_back(endMill(LengthUnit::Millimeter));
    lib.tools.front().presets.front().formulas = {{"plunge_feed", "#tool_diameter * 20"}};
    for (const LengthUnit unit : {LengthUnit::Millimeter, LengthUnit::Inch}) {
        const ToolLibrary back = toolLibraryFromJson(toJson(lib, unit));
        CHECK(back.tools.front().presets.front().formulas ==
              lib.tools.front().presets.front().formulas);
    }
    // None written for a preset without formulas.
    lib.tools.front().presets.front().formulas.clear();
    CHECK(dumpJson(toJson(lib)).find("formulas") == std::string::npos);
}

namespace {

double toolVar(const Tool& t, std::string_view name, LengthUnit unit = LengthUnit::Millimeter) {
    return variableValue(toolVariables(t, unit), name);
}

std::string toolVarError(const Tool& t, std::string_view name) {
    try {
        variableValue(toolVariables(t, LengthUnit::Millimeter), name);
    } catch (const Error& e) {
        return e.what();
    }
    return {};
}

} // namespace

TEST_CASE("a turning tool's variables are its insert's (issue #395)", "[tooling][formula]") {
    SECTION("a turning insert's nose radius is its corner radius") {
        Tool t = makeDefaultTool(ToolType::TurningInsert, 1); // a CNMG 120408
        t.insert.noseRadius = 0.8;
        CHECK_THAT(toolVar(t, "tool_corner_radius"), WithinAbs(0.8, 1e-12));
        CHECK_THAT(toolVar(t, "tool_corner_radius", LengthUnit::Inch),
                   WithinAbs(0.8 / 25.4, 1e-12));
        // The milling values it does not have say so, not 0 or a default.
        CHECK_THAT(toolVarError(t, "tool_flutes"), ContainsSubstring("turning tool"));
        CHECK_THAT(toolVarError(t, "tool_diameter"), ContainsSubstring("turning tool"));
        CHECK_THAT(toolVarError(t, "tool_width"),
                   ContainsSubstring("not a grooving or parting insert"));
        CHECK_THAT(toolVarError(t, "tool_pitch"), ContainsSubstring("not a tap"));
    }
    SECTION("a grooving insert's width") {
        Tool t = makeDefaultTool(ToolType::GroovingInsert, 2);
        t.insert.width = 3.0;
        CHECK_THAT(toolVar(t, "tool_width"), WithinAbs(3.0, 1e-12));
        t.insert.width = 0.0;
        CHECK_THAT(toolVarError(t, "tool_width"), ContainsSubstring("has no width"));
        Tool parting = makeDefaultTool(ToolType::PartingInsert, 3);
        parting.insert.width = 2.5;
        CHECK_THAT(toolVar(parting, "tool_width"), WithinAbs(2.5, 1e-12));
    }
    SECTION("a threading insert's pitch") {
        Tool t = makeDefaultTool(ToolType::ThreadingInsert, 4);
        t.insert.threadPitch = 2.0;
        CHECK_THAT(toolVar(t, "tool_pitch"), WithinAbs(2.0, 1e-12));
        t.insert.threadPitch = 0.0;
        CHECK_THAT(toolVarError(t, "tool_pitch"), ContainsSubstring("has no thread pitch"));
    }
    SECTION("an end mill has no width") {
        CHECK_THAT(toolVarError(endMill(LengthUnit::Millimeter), "tool_width"),
                   ContainsSubstring("not a grooving or parting insert"));
    }
}
