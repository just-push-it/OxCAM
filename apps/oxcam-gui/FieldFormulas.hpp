// SPDX-FileCopyrightText: OxCAM contributors
// SPDX-License-Identifier: GPL-3.0-or-later
//
// What a field needs to take a formula (UnitSpinBox::enableFormulas, DL-0126), for the editors
// outside the property panel too: the setup's workholding dialog, the placement panel and an
// open contour's settings (#345).

#pragma once

#include "Units.hpp"

#include <ocam/document/Document.hpp>
#include <ocam/tooling/Formulas.hpp>

#include <QString>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <vector>

namespace ocam::gui {

/// Makes a change to the project as one edit (PropertyPanel::commit, or a dialog's own).
using FormulaCommit = std::function<void(const std::string& label,
                                         const std::function<void(document::Project&)>& change)>;

/// "Division by zero (at character 4)": the problem of field `key` among `problems`; empty when
/// it has none.
QString formulaProblemOf(const std::vector<tooling::FormulaProblem>& problems,
                         const std::string& key);

/// What a field needs to take a formula: its formula (`shown`, null when none) and problem, the
/// variables of its scope for the '#' list, and `put`, which sets the formula in the project
/// being changed (or removes it, nullopt), false when the field is gone. Setting it, and making
/// the variables its formula asks for (FieldFormula::create), is `commit`ed. `doc` gives the
/// document the field is in when it is asked (null: none).
FieldFormula
formulaField(std::function<const document::Document*()> doc, LengthUnit unit,
             const std::string& key, const std::string* shown, const QString& problem,
             std::function<std::vector<tooling::FormulaVariable>()> variables,
             std::function<bool(document::Project&, const std::optional<std::string>&)> put,
             FormulaCommit commit);

/// What the field of the setup's formula `key` (document::setupFormulaFields) needs; nullopt when
/// the setup has no such field, unless `prepare` makes it: it runs on the setup in the edit that
/// sets the formula.
std::optional<FieldFormula> setupFieldFormula(std::function<const document::Document*()> doc,
                                              LengthUnit unit, const document::Setup& setup,
                                              const std::string& key, FormulaCommit commit,
                                              std::function<void(document::Setup&)> prepare = {});

/// What a field of an editor accepted as a whole needs to take a formula (a dialog with OK and
/// Cancel, a panel with Done): its formula and problem now, the variables of its scope, and
/// `entered`, which the editor keeps until it is accepted: the formula typed (nullopt: removed)
/// and the variables it asked for (name, value), to make with it (makeVariables).
FieldFormula editorFormulaField(
    std::function<const document::Document*()> doc, LengthUnit unit, const std::string* shown,
    const QString& problem, std::function<std::vector<tooling::FormulaVariable>()> variables,
    std::function<void(const std::optional<std::string>&, const FieldFormula::NewVariables&)>
        entered);

/// Makes `variables` (name, value) in `project`, checked as when they are made from a field,
/// skipping a name the project has; throws ocam::Error for one that cannot be made.
void makeVariables(document::Project& project, const FieldFormula::NewVariables& variables);

} // namespace ocam::gui
