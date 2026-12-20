// SPDX-FileCopyrightText: OxCAM contributors
// SPDX-License-Identifier: GPL-3.0-or-later
//
// Formulas in numeric fields (issue #191), the tool's part: the variables a tool gives formulas
// (#tool_diameter, ...), the cutting preset fields that can hold a formula, and their evaluation.
// A formula's value is computed in the unit its field is shown in (the tool's unit in the preset
// editor, the project's display unit in an operation), rounded to the field's decimals and stored
// as the field's value (ADR-0004): nothing else ever evaluates a formula. A formula that cannot be
// evaluated leaves the value as it was and is a problem (FormulaProblem), which generation refuses.

#pragma once

#include "ocam/tooling/Tool.hpp"

#include <ocam/foundation/Formula.hpp>
#include <ocam/foundation/Units.hpp>

#include <cstddef>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace ocam::tooling {

/// What a field or variable measures, which gives its unit in a length unit: mm or in, mm/min or
/// in/min, m/min or ft/min, rpm, degrees, seconds, or none.
enum class FieldQuantity {
    Length,
    Feed,
    SurfaceSpeed,
    SpindleSpeed,
    Angle,
    Time,
    Integer,
    Number,
    Area,
};

/// The unit a quantity is shown in, as fields show it after the number ("mm", "in/min", "rpm",
/// "°", "s"); empty for a plain number.
std::string quantityUnit(FieldQuantity quantity, LengthUnit unit);

/// A value in the libraries' units (mm, mm/s for feeds and surface speeds, rev/s, radians,
/// seconds) as a field of the quantity shows it in `unit`, and back.
double toShown(FieldQuantity quantity, double internal, LengthUnit unit) noexcept;
double fromShown(FieldQuantity quantity, double shown, LengthUnit unit) noexcept;

/// The numbers with a length unit a formula takes ("0.01in", "2mm"), as lengths in `unit`.
UnitConstant lengthConstants(LengthUnit unit);

/// A variable a formula can use: its name without "#", what it is and its value as fields show
/// it. One without a value (a tool without a diameter) says why in `missing`.
struct FormulaVariable {
    std::string name;
    std::string description;
    FieldQuantity quantity = FieldQuantity::Number;
    std::optional<double> value;
    std::string missing;
};

/// The tool's variables, in `unit`: #tool_diameter, #tool_corner_radius, #tool_flutes,
/// #tool_flute_length, #tool_length (stick-out), #tool_tip_angle, #tool_pitch, #tool_width. A
/// turning tool's are its insert's (#tool_corner_radius its nose radius, #tool_pitch a threading
/// insert's pitch, #tool_width a grooving or parting insert's width); the milling ones have no
/// value on it.
std::vector<FormulaVariable> toolVariables(const Tool& tool, LengthUnit unit);

/// The value of the variable `name` among `variables`. Throws ocam::Error naming it when it is not
/// there or has no value (a FormulaError at the variable's place, from Formula::evaluate).
double variableValue(const std::vector<FormulaVariable>& variables, std::string_view name);

/// A field with a formula that cannot be evaluated: which field (its key and label), its formula,
/// and what is wrong where (a byte offset into the formula).
struct FormulaProblem {
    std::string field;
    std::string label;
    std::string formula;
    std::string message;
    std::size_t position = 0;

    /// "Dwell: division by zero (at character 4 of '60 / #spindle_rpm')".
    std::string text() const;
};

/// A field of a cutting preset that can hold a formula.
struct PresetField {
    std::string key;   ///< As CuttingPreset::formulas has it ("surface_speed", "spindle_rpm").
    std::string label; ///< As the preset editor shows it.
    FieldQuantity quantity = FieldQuantity::Length;
    double max = 0.0; ///< The largest value the field takes, as shown (the least is 0).
};

/// Every preset field that can hold a formula, in the order they are evaluated. The spindle speed
/// sets the cutting speed and the feed rate the feed per tooth, for the tool's diameter and
/// flutes: a preset with formulas for both takes the later one.
const std::vector<PresetField>& presetFormulaFields();
const PresetField* findPresetField(std::string_view key);

/// How many decimals a preset field shows in `unit` (its value is rounded to them).
int presetFieldDecimals(const PresetField& field, LengthUnit unit);

/// A preset field's value as the preset editor shows it in `unit` (the spindle speed and feed
/// rate for this tool's diameter and flutes).
double presetFieldValue(const PresetField& field, const CuttingPreset& preset, const Tool& tool,
                        LengthUnit unit);

/// Evaluates the formulas of the tool's presets in the tool's unit (Tool::unit), with the tool's
/// variables, and stores each value, rounded to its field's decimals. A formula that cannot be
/// evaluated (or gives a value outside its field's range, or is of a field that is not there)
/// leaves the value as it was and is returned as a problem.
std::vector<FormulaProblem> applyPresetFormulas(Tool& tool);

/// The problems of a preset's formulas (as applyPresetFormulas finds them), the preset unchanged.
std::vector<FormulaProblem> presetFormulaProblems(const Tool& tool, const CuttingPreset& preset);

} // namespace ocam::tooling
