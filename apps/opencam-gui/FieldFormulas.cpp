// SPDX-FileCopyrightText: OxCAM contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#include "FieldFormulas.hpp"

#include <ocam/document/Formulas.hpp>
#include <ocam/foundation/Error.hpp>

#include <QCoreApplication>
#include <algorithm>
#include <utility>

namespace ocam::gui {
namespace {

/// What FieldFormula needs to ask for a variable a formula uses that the project has not (#302).
void canMakeVariables(FieldFormula& f, const std::function<const document::Document*()>& doc) {
    f.canCreate = [doc](const std::string& name) {
        const document::Document* d = doc();
        if (!d) {
            return false;
        }
        try {
            (void)document::checkProjectVariableName(d->project(), name);
            return true;
        } catch (const Error&) {
            return false;
        }
    };
    f.readsAsValue = [doc](const std::string& value) {
        const document::Document* d = doc();
        return d && document::projectVariableValue(value, d->project().displayUnit).has_value();
    };
}

} // namespace

QString formulaProblemOf(const std::vector<tooling::FormulaProblem>& problems,
                         const std::string& key) {
    for (const tooling::FormulaProblem& problem : problems) {
        if (problem.field == key) {
            return QCoreApplication::translate("ocam::gui::PropertyPanel", "%1 (at character %2)")
                .arg(QString::fromStdString(problem.message))
                .arg(static_cast<qulonglong>(problem.position + 1));
        }
    }
    return {};
}

void makeVariables(document::Project& project, const FieldFormula::NewVariables& variables) {
    for (const auto& [name, value] : variables) {
        // One asked for twice, or made since it was asked for: the project's is the one read.
        if (std::any_of(project.variables.begin(), project.variables.end(),
                        [&](const auto& v) { return v.name == name; })) {
            continue;
        }
        const std::string checked = document::checkProjectVariableName(project, name);
        if (!document::projectVariableValue(value, project.displayUnit)) {
            throw Error(ErrorCode::InvalidArgument, "'" + value + "' is not a number");
        }
        project.variables.push_back({checked, value, {}});
    }
}

FieldFormula
formulaField(std::function<const document::Document*()> doc, LengthUnit unit,
             const std::string& key, const std::string* shown, const QString& problem,
             std::function<std::vector<tooling::FormulaVariable>()> variables,
             std::function<bool(document::Project&, const std::optional<std::string>&)> put,
             FormulaCommit commit) {
    FieldFormula f;
    f.unit = unit;
    if (shown) {
        f.formula = QString::fromStdString(*shown);
        f.problem = problem;
    }
    f.variables = std::move(variables);
    f.set = [key, put, commit](const std::optional<std::string>& formula) {
        commit(formula ? "Set formula of " + key : "Remove formula of " + key,
               [&](document::Project& pr) { (void)put(pr, formula); });
    };
    // A variable the formula uses that the project does not have (issue #302): made with it.
    f.create = [key, put, commit](const std::string& formula,
                                  const FieldFormula::NewVariables& made) {
        commit("Set formula of " + key, [&](document::Project& pr) {
            document::Project next = pr;
            makeVariables(next, made);
            if (put(next, formula)) {
                pr = std::move(next); // nothing made for a field gone since it asked
            }
        });
    };
    canMakeVariables(f, doc);
    return f;
}

std::optional<FieldFormula> setupFieldFormula(std::function<const document::Document*()> doc,
                                              LengthUnit unit, const document::Setup& setup,
                                              const std::string& key, FormulaCommit commit,
                                              std::function<void(document::Setup&)> prepare) {
    const document::Document* d = doc();
    if (!d || (!prepare && !document::findSetupField(d->project(), setup, key))) {
        return std::nullopt;
    }
    const auto it = setup.formulas.find(key);
    const QString problem =
        it == setup.formulas.end()
            ? QString()
            : formulaProblemOf(document::setupFormulaProblems(d->project(), setup,
                                                              document::formulaGeometry(*d)),
                               key);
    const Uuid id = setup.id;
    // The values when the list is shown: the field may be older than the project.
    auto variables = [doc, id]() -> std::vector<tooling::FormulaVariable> {
        const document::Document* now = doc();
        const document::Setup* s = now ? now->project().findSetup(id) : nullptr;
        return s ? document::setupVariables(now->project(), *s, document::formulaGeometry(*now))
                 : std::vector<tooling::FormulaVariable>{};
    };
    auto put = [id, key, prepare](document::Project& pr,
                                  const std::optional<std::string>& formula) {
        document::Setup* s = pr.findSetup(id);
        if (!s) {
            return false;
        }
        if (formula) {
            if (prepare) {
                prepare(*s);
            }
            s->formulas[key] = *formula;
        } else {
            s->formulas.erase(key);
        }
        return true;
    };
    return formulaField(std::move(doc), unit, key,
                        it == setup.formulas.end() ? nullptr : &it->second, problem,
                        std::move(variables), std::move(put), std::move(commit));
}

FieldFormula editorFormulaField(
    std::function<const document::Document*()> doc, LengthUnit unit, const std::string* shown,
    const QString& problem, std::function<std::vector<tooling::FormulaVariable>()> variables,
    std::function<void(const std::optional<std::string>&, const FieldFormula::NewVariables&)>
        entered) {
    FieldFormula f;
    f.unit = unit;
    if (shown) {
        f.formula = QString::fromStdString(*shown);
        f.problem = problem;
    }
    f.variables = std::move(variables);
    f.set = [entered](const std::optional<std::string>& formula) {
        entered(formula, {});
    };
    f.create = [entered](const std::string& formula, const FieldFormula::NewVariables& made) {
        entered(formula, made);
    };
    canMakeVariables(f, doc);
    return f;
}

} // namespace ocam::gui
