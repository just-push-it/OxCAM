// SPDX-FileCopyrightText: OxCAM contributors
// SPDX-License-Identifier: GPL-3.0-or-later
//
// Formulas in an operation's numeric fields (issue #191): which fields can hold one, the
// variables they can use (#spindle_rpm, #tool_diameter, another field's key), and their
// evaluation. Values and variables are in the project's display unit, as the fields show them.
//
// A formula is the user's own rule for a field's value (ADR-0004): its result, rounded to the
// field's decimals, is stored as the field's value (Operation::parameters, its preset overrides,
// heights and limits) and is what generation, posting and every client read. The document
// recomputes them whenever the project changes (Document::modify, opening a project), in the same
// undo step. A formula that cannot be evaluated leaves its value as it was and is a problem:
// generation refuses the operation, naming the field (checkFormulas). Nothing falls back to
// another value.

#pragma once

#include "ocam/document/Project.hpp"

#include <ocam/tooling/Formulas.hpp>

#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace ocam::document {

/// How many decimals an operation's parameter field of `quantity` shows in `unit` (its value is
/// rounded to them): lengths 3 (mm) or 4 (in), angles and times 2, feeds 0 (mm/min) or 2
/// (in/min), surface speeds 0, integers 0, plain numbers 3.
int parameterDecimals(tooling::FieldQuantity quantity, LengthUnit unit) noexcept;

/// A field of an operation that can hold a formula. Its key is how Operation::formulas names it:
/// a parameter's key ("dwell"); "preset_overrides.<field>" for the cutting values the operation
/// sets for itself (surface_speed, spindle_rpm, feed_per_tooth, feed_rate, feed_per_rev,
/// plunge_feed, ramp_feed, lead_feed, pull_feed, lead_feed_per_rev, part_off_end_feed,
/// axial_depth, radial_depth); "heights.<height>" (clearance, retract, feed, top, bottom) and
/// "limits.<limit>" (front, back) for their offsets.
struct OperationField {
    std::string key;
    std::string label;
    tooling::FieldQuantity quantity = tooling::FieldQuantity::Length;
    int decimals = 3; ///< In the project's display unit.
    double min = 0.0; ///< As shown.
    double max = 1e6; ///< As shown.
};

/// The fields of an operation that can hold a formula, in the project's display unit. Cutting
/// values only with a tool and a cutting preset.
std::vector<OperationField> operationFormulaFields(const Project& project, const Operation& op);
/// One of them by key, or nullopt.
std::optional<OperationField> findOperationField(const Project& project, const Operation& op,
                                                 std::string_view key);

/// A field's value as the operation's editor shows it, in the project's display unit: the value
/// set, else what the operation takes (the preset's, the parameter's default). Nullopt when it has
/// none (a cutting value without a preset).
std::optional<double> operationFieldValue(const Project& project, const Operation& op,
                                          const OperationField& field);

/// The variables an operation's formulas can use, with their current values in the project's
/// display unit: the tool's (tooling::toolVariables), the cutting values after the preset and the
/// overrides (#spindle_rpm, #surface_speed, #feed_per_tooth, #feed_rate, #plunge_feed,
/// #ramp_feed, #axial_depth, #radial_depth), the operation's numeric parameters by key, and the
/// project's variables (projectVariables).
std::vector<tooling::FormulaVariable> operationVariables(const Project& project,
                                                         const Operation& op);

/// Project variables (issue #302): names of the project's own, which its operations' formulas use
/// like the built-in ones (#wall). Not in the tools' preset formulas.

/// Whether `name` (without '#') is a name a formula reads as a variable: a letter or '_', then
/// letters, digits and '_'.
bool isVariableName(std::string_view name) noexcept;

/// Whether `name` (lower case, without '#') is a built-in variable's: a tool's, a cutting value's,
/// or a numeric parameter's key of any strategy.
bool isBuiltinVariable(std::string_view name);

/// The value of a project variable's text in `unit`: a number, optionally signed, read like a
/// constant in a formula (in `unit`, or a length with its unit right after it: "0.2mm").
/// Nullopt for anything else.
std::optional<double> projectVariableValue(std::string_view text, LengthUnit unit);

/// The project's variables with their values in its display unit. One whose value cannot be read
/// has none (its formulas cannot be evaluated).
std::vector<tooling::FormulaVariable> projectVariables(const Project& project);

/// Throws ocam::Error saying what is wrong with a new name for a project variable (`name` without
/// '#'): not a variable name, a built-in variable's, or another of the project's variables' than
/// `renaming`. Returns the name in lower case, as formulas read it.
std::string checkProjectVariableName(const Project& project, std::string_view name,
                                     std::string_view renaming = {});

/// A problem of a formula of an operation, or of a preset of the project's tools (no operation).
struct ProjectFormulaProblem {
    std::optional<Uuid> operation;
    std::optional<Uuid> tool; ///< A preset's formula: its tool.
    std::optional<Uuid> preset;
    tooling::FormulaProblem problem;
};

/// Evaluates every formula of the project, the tools' presets first (in each tool's unit), then
/// each operation's in dependency order (in the display unit), and stores the values. Returns
/// what cannot be evaluated: an unknown variable or one without a value, a reference cycle, a
/// result outside the field's range, a field the operation does not have.
std::vector<ProjectFormulaProblem> applyFormulas(Project& project);

/// The problems of an operation's formulas (as applyFormulas finds them, `op` as given), and of
/// the formulas of the cutting preset it uses unless `withPreset` is false. The project is not
/// changed.
std::vector<tooling::FormulaProblem>
operationFormulaProblems(const Project& project, const Operation& op, bool withPreset = true);

/// Throws ocam::Error naming the field and the operation when the operation's formulas, or its
/// preset's, cannot be evaluated: generation refuses then (ADR-0004).
void checkFormulas(const Project& project, const Operation& op);

} // namespace ocam::document
