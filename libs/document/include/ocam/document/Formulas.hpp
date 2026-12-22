// SPDX-FileCopyrightText: OxCAM contributors
// SPDX-License-Identifier: GPL-3.0-or-later
//
// Formulas in numeric fields (issue #191, DL-0120; scopes #311, DL-0126): which fields can hold
// one, the variables they can use, and their evaluation. Values and variables are in the
// project's display unit, as the fields show them.
//
// Every field is in a scope, which gives the variables its formula can use: a project variable
// sees the other project variables and the models; a setup's field also its setup's fields and
// its part in its WCS; an operation's field also its tool, cutting values and own fields. A
// tool's presets have their own scope (the tool's).
//
// A formula is the user's own rule for a field's value (ADR-0004): its result, rounded to the
// field's decimals, is stored as the field's value (Operation::parameters, its preset overrides,
// heights and limits; a setup's stock, WCS and the rest; a project variable's value) and is what
// generation, posting and every client read. The document recomputes them whenever the project
// changes (Document::modify, opening a project), in the same undo step. A formula that cannot be
// evaluated leaves its value as it was and is a problem: generation refuses the operation, or
// every operation of the setup, naming the field (checkFormulas). Nothing falls back to another
// value.

#pragma once

#include "ocam/document/Project.hpp"
#include "ocam/document/Stock.hpp"

#include <ocam/tooling/Formulas.hpp>

#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace ocam::document {

class Document;

/// What the part variables are measured on (DL-0126): a model's bounds along axes (as
/// Document::modelBounds) and its largest distance from a line (as Document::modelRadius), with
/// the models placed as the project being evaluated has them. Without them (a project without a
/// document) the part variables have no value.
struct FormulaGeometry {
    ModelBoundsFn bounds;
    ModelRadiusFn radius;
};

/// The document's models, measured as the document's project places them.
FormulaGeometry formulaGeometry(const Document& doc);

/// How many decimals an operation's parameter field of `quantity` shows in `unit` (its value is
/// rounded to them): lengths 3 (mm) or 4 (in), angles and times 2, feeds 0 (mm/min) or 2
/// (in/min), surface speeds 0, integers 0, plain numbers 3.
int parameterDecimals(tooling::FieldQuantity quantity, LengthUnit unit) noexcept;

/// A field of an operation that can hold a formula. Its key is how Operation::formulas names it:
/// a parameter's key ("dwell"); "preset_overrides.<field>" for the cutting values the operation
/// sets for itself (surface_speed, spindle_rpm, feed_per_tooth, feed_rate, feed_per_rev,
/// plunge_feed, ramp_feed, lead_feed, link_feed, pull_feed, lead_feed_per_rev, part_off_end_feed,
/// axial_depth, radial_depth); "heights.<height>" (clearance, retract, feed, top, bottom) and
/// "limits.<limit>" (front, back) for their offsets; "orientation.<turn>" (tilt, lean, spin) for
/// the turns of its own tool orientation [deg], while it has one; "contour.<n>.extend_start" and
/// "contour.<n>.extend_end" for how far contour n of its geometry runs on past its ends (#345).
struct OperationField {
    std::string key;
    std::string label;
    tooling::FieldQuantity quantity = tooling::FieldQuantity::Length;
    int decimals = 3; ///< In the project's display unit.
    double min = 0.0; ///< As shown.
    double max = 1e6; ///< As shown.
};

/// A field of a setup that can hold a formula (DL-0126), keyed as Setup::formulas names it.
using SetupField = OperationField;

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
/// Sets an operation field to `value`, as its editor shows it; false when it cannot be stored.
bool setOperationFieldValue(const Project& project, Operation& op, const OperationField& field,
                            double value);

/// The variables an operation's formulas can use, with their current values in the project's
/// display unit: the tool's (tooling::toolVariables), the cutting values after the preset and the
/// overrides (#spindle_rpm, #surface_speed, #feed_per_tooth, #feed_rate, #plunge_feed,
/// #ramp_feed, #axial_depth, #radial_depth), the operation's numeric parameters by key, then its
/// setup's (setupVariables).
std::vector<tooling::FormulaVariable> operationVariables(const Project& project,
                                                         const Operation& op,
                                                         const FormulaGeometry& geometry = {});

/// The fields of a setup that can hold a formula, as its pages show them (DL-0126): the stock's
/// (stock_width, stock_length, stock_height, stock_diameter, stock_inner_diameter,
/// stock_offset_side, stock_offset_top, stock_offset_bottom, stock_round_to,
/// stock_position_x/y/z), the WCS origin's (wcs_offset_x/y/z, or wcs_origin_x/y/z as set),
/// fixture_clearance, the lathe supports' (tailstock_*, steady_rest_*), the workholding's
/// (workholding_opening, workholding_shift, workholding_stop_offset, workholding_grip_depth), the
/// soft jaws' bore (workholding_bore_diameter or workholding_bore_clearance,
/// workholding_bore_depth, workholding_bore_clamp_diameter), a member's travel
/// (workholding.travel.<member>), the placement's (placement_offset_x/y/z, placement_rotation_x/y/z
/// in degrees), a turret tool's (turret.<tool id>.overhang, .tip_x,
/// .tip_z) and a pattern folder's (pattern.<folder id>.count_1, .spacing_1, .count_2,
/// .spacing_2, .count, .angle, .centre_x, .centre_y). Only those the setup has now.
std::vector<SetupField> setupFormulaFields(const Project& project, const Setup& setup);
/// One of them by key, or nullopt.
std::optional<SetupField> findSetupField(const Project& project, const Setup& setup,
                                         std::string_view key);
/// A setup field's value as its page shows it, in the display unit; nullopt when it has none.
std::optional<double> setupFieldValue(const Project& project, const Setup& setup,
                                      const SetupField& field);
/// Sets a setup field to `value`, in the display unit as its page shows it; false when the setup
/// does not have it.
bool setSetupFieldValue(const Project& project, Setup& setup, const SetupField& field,
                        double value);

/// Evaluates `setup`'s formulas as applyFormulas does (the project around it as it is, `setup` in
/// place of the project's) and stores the values in it; returns what cannot be evaluated. For an
/// editor of a setup not in the project yet (the placement panel's).
std::vector<tooling::FormulaProblem> applySetupFormulas(const Project& project, Setup& setup,
                                                        const FormulaGeometry& geometry = {});

/// A field of a model's placement that can hold a formula (#345), keyed as ModelEntry::formulas
/// names it: origin_x/y/z (the model's origin in the project frame) and rotation_x/y/z (its turns
/// about the project X, then Y, then Z [deg], as placementAngles reads them: X and Z within
/// -180 to 180, Y within -90 to 90). Its formulas see the project scope's variables.
using ModelField = OperationField;

/// The fields of a model's placement that can hold a formula, in the display unit.
std::vector<ModelField> modelFormulaFields(const Project& project);
/// One of them by key, or nullopt.
std::optional<ModelField> findModelField(const Project& project, std::string_view key);
/// A model field's value as the model's page shows it, in the display unit; nullopt for a
/// placement whose turns cannot be read.
std::optional<double> modelFieldValue(const Project& project, const ModelEntry& model,
                                      const ModelField& field);
/// Sets a model field to `value`, in the display unit as its page shows it.
void setModelFieldValue(const Project& project, ModelEntry& model, const ModelField& field,
                        double value);
/// The problems of a model's formulas (as applyFormulas finds them); the project is not changed.
std::vector<tooling::FormulaProblem> modelFormulaProblems(const Project& project,
                                                          const ModelEntry& model,
                                                          const FormulaGeometry& geometry = {});

/// The variables a setup's formulas can use (DL-0126): its fields whose keys are variable names
/// (#stock_length, #wcs_offset_x), its part measured along its WCS axes from its WCS origin
/// (#part_size_x/y/z, #part_min_x/y/z, #part_max_x/y/z; on a lathe also #part_length and
/// #part_diameter), then the project's (projectScopeVariables).
std::vector<tooling::FormulaVariable> setupVariables(const Project& project, const Setup& setup,
                                                     const FormulaGeometry& geometry = {});

/// The variables a project variable's formula can use (DL-0126): the models' (each named by
/// modelVariableNames: #<name>_size_x, #<name>_min_x, #<name>_max_x and the others, in the
/// model's own frame), the project's part (#part_size_x and the others: the model the setups take
/// as their part, else the only model), and the project variables (projectVariables).
std::vector<tooling::FormulaVariable> projectScopeVariables(const Project& project,
                                                            const FormulaGeometry& geometry = {});

/// What each model's variables are named by (DL-0126): its name in lower case, without a .step or
/// .stp extension, each run of other characters than letters and digits made one '_' ("model_"
/// before a digit); in the project's order, a name another model has, "part", or one whose
/// variables a project variable or a built-in has gets the first free of "_2", "_3"... A
/// numbered name a model keeps (ModelEntry::variableName) stays its own while it is free.
std::vector<std::pair<Uuid, std::string>> modelVariableNames(const Project& project);
/// Stores in each model the numbered name it was given (ModelEntry::variableName), so it keeps it
/// when another model is renamed or removed; a plain name is not stored.
void keepModelVariableNames(Project& project);
/// As above, after a change from `before`: a model added whose variables' name another model had
/// in `before` and the formulas still read (that model renamed or removed) gets a numbered one, so
/// those formulas keep failing rather than read the model added (DL-0126).
void keepModelVariableNames(Project& project, const Project& before);

/// Project variables (issue #302): names of the project's own, which its operations' formulas use
/// like the built-in ones (#wall). Not in the tools' preset formulas.

/// Whether `name` (without '#') is a name a formula reads as a variable: a letter or '_', then
/// letters, digits and '_'.
bool isVariableName(std::string_view name) noexcept;

/// Whether `name` (lower case, without '#') is a built-in variable's: a tool's, a cutting value's,
/// a numeric parameter's key of any strategy, a setup field's or a part's (DL-0126).
bool isBuiltinVariable(std::string_view name);

/// The value of a project variable's text in `unit`: a number, optionally signed, read like a
/// constant in a formula (in `unit`, or a length with its unit right after it: "0.2mm").
/// Nullopt for anything else.
std::optional<double> projectVariableValue(std::string_view text, LengthUnit unit);

/// `text` with `with` in place of each #name it reads.
std::string replaceInFormula(std::string text, const std::string& name, const std::string& with);

/// A length [mm] as a formula writes it in `unit`, in brackets where it is negative.
std::string formulaLength(double mm, LengthUnit unit);

/// The project's variables with their values in its display unit. One whose value cannot be read,
/// or whose formula cannot be evaluated (DL-0126), has none (the formulas using it cannot be
/// evaluated either).
std::vector<tooling::FormulaVariable> projectVariables(const Project& project,
                                                       const FormulaGeometry& geometry = {});

/// The problems of the project variables' formulas (FormulaProblem::field is the variable's name).
std::vector<tooling::FormulaProblem> variableFormulaProblems(const Project& project,
                                                             const FormulaGeometry& geometry = {});

/// Throws ocam::Error saying what is wrong with a new name for a project variable (`name` without
/// '#'): not a variable name, a built-in variable's, a model's variable's, or another of the
/// project's variables' than `renaming`. Returns the name in lower case, as formulas read it.
std::string checkProjectVariableName(const Project& project, std::string_view name,
                                     std::string_view renaming = {});

/// A problem of a formula of an operation, of a setup (no operation), of a project variable
/// (neither: the problem's field is the variable's name) or of a preset of the project's tools.
struct ProjectFormulaProblem {
    std::optional<Uuid> operation;
    std::optional<Uuid> tool; ///< A preset's formula: its tool.
    std::optional<Uuid> preset;
    tooling::FormulaProblem problem;
    std::optional<Uuid> setup; ///< A setup's formula.
    std::optional<Uuid> model; ///< A model's placement formula (#345).
};

/// Evaluates every formula of the project, the tools' presets first (in each tool's unit), then
/// the project variables', the models' placements, each setup's and each operation's in
/// dependency order (in the display unit), and stores the values. Removes the formulas of fields
/// a setup, a model or an operation's orientation or contour no longer has. Returns what cannot
/// be evaluated: an unknown variable or one without a value, a reference cycle, a result outside
/// the field's range, a field the operation does not have. `setupsChanged` is set when a setup's
/// value or a model's placement changed (a WCS origin may then be measured again).
std::vector<ProjectFormulaProblem> applyFormulas(Project& project,
                                                 const FormulaGeometry& geometry = {},
                                                 bool* setupsChanged = nullptr);
/// The operations' formulas alone (applyFormulas' last step), with the setups' values as they are.
std::vector<ProjectFormulaProblem> applyOperationFormulas(Project& project,
                                                          const FormulaGeometry& geometry = {});

/// The problems of an operation's formulas (as applyFormulas finds them, `op` as given), and of
/// the formulas of the cutting preset it uses unless `withPreset` is false. The project is not
/// changed. `setup` is the setup of an operation not in the project yet (being added to it).
std::vector<tooling::FormulaProblem>
operationFormulaProblems(const Project& project, const Operation& op, bool withPreset = true,
                         const FormulaGeometry& geometry = {}, const Setup* setup = nullptr);

/// The problems of a setup's formulas (as applyFormulas finds them, `setup` as given), and with
/// `settled` a stored value its formula does not give again: one that does not settle (DL-0126).
/// The project is not changed.
std::vector<tooling::FormulaProblem> setupFormulaProblems(const Project& project,
                                                          const Setup& setup,
                                                          const FormulaGeometry& geometry = {},
                                                          bool settled = true);

/// Throws ocam::Error naming the field and the operation (or its setup, or a model) when the
/// operation's formulas, its preset's, its setup's or those of the placement of a model its setup
/// takes as its part or stock cannot be evaluated: generation refuses then (ADR-0004).
void checkFormulas(const Project& project, const Operation& op,
                   const FormulaGeometry& geometry = {});

} // namespace ocam::document
