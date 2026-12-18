// SPDX-FileCopyrightText: OxCAM contributors
// SPDX-License-Identifier: GPL-3.0-or-later
//
// Writes the tables of the user documentation's formulas page (docs/user/formulas.md, issue
// #310) from the code: the variables a formula can use (the tool's, the cutting values and each
// strategy's numeric parameters) and the fields that take a formula besides the parameters (the
// cutting values an operation sets for itself, the heights and the limits). A build tool, never
// part of the shipped programs (ADR-0009).
//
//   oxcam-docs-variables <file.md>            writes the tables to the file
//   oxcam-docs-variables --check <file.md>    fails when the file is not what it would write

#include <ocam/document/Formulas.hpp>
#include <ocam/document/Project.hpp>
#include <ocam/machine/Machine.hpp>
#include <ocam/strategies/Common.hpp>
#include <ocam/tooling/Formulas.hpp>

#include <algorithm>
#include <fstream>
#include <iostream>
#include <iterator>
#include <sstream>
#include <string>
#include <string_view>
#include <vector>

namespace {

using ocam::LengthUnit;
using ocam::tooling::FieldQuantity;
using ocam::tooling::FormulaVariable;

/// Text for a Markdown table cell: one line, no column breaks.
std::string cell(std::string_view text) {
    std::string out;
    for (const char c : text) {
        if (c == '|') {
            out += "\\|";
        } else if (c == '\n' || c == '\r') {
            out += ' ';
        } else {
            out += c;
        }
    }
    return out;
}

/// "mm or in" as the fields show the quantity in a millimetre and an inch project; "number" for
/// a plain or whole number.
std::string units(FieldQuantity q) {
    if (q == FieldQuantity::Integer) {
        return "whole number";
    }
    const std::string mm = ocam::tooling::quantityUnit(q, LengthUnit::Millimeter);
    const std::string in = ocam::tooling::quantityUnit(q, LengthUnit::Inch);
    if (mm.empty()) {
        return "number";
    }
    return mm == in ? mm : mm + " or " + in;
}

/// The tab of the operation's page its editor is on.
std::string tab(ocam::strategies::ParamPlace place) {
    switch (place) {
    case ocam::strategies::ParamPlace::Cutting:
        return "Cutting";
    case ocam::strategies::ParamPlace::Heights:
        return "Heights";
    case ocam::strategies::ParamPlace::Geometry:
        return "Geometry";
    case ocam::strategies::ParamPlace::Settings:
        break;
    }
    return "Settings";
}

std::string code(std::string_view name) {
    return "`#" + std::string(name) + "`";
}

/// A project with one tool and one cutting preset, and an operation of `type` that uses them.
struct Sample {
    ocam::document::Project project;
    ocam::document::Operation op;

    explicit Sample(std::string type) {
        ocam::tooling::Tool tool;
        ocam::tooling::CuttingPreset preset;
        tool.presets.push_back(preset);
        op.type = std::move(type);
        op.toolId = tool.id;
        op.presetId = preset.id;
        project.tools.tools.push_back(std::move(tool));
    }
};

/// Adds `v` to `list`, or its label to the entry of its name when that has another ("Length (Y)",
/// "Length": a box's and a bar's).
void addLabelled(std::vector<FormulaVariable>& list, FormulaVariable v) {
    const auto it = std::find_if(list.begin(), list.end(),
                                 [&](const FormulaVariable& o) { return o.name == v.name; });
    if (it == list.end()) {
        list.push_back(std::move(v));
    } else if (it->description != v.description &&
               it->description.find("; " + v.description) == std::string::npos) {
        it->description += "; " + v.description;
    }
}

/// The setup fields that are variables, of setups with every kind of stock, both kinds of WCS
/// origin, a workholding with all its fields (soft jaws bored both ways), a placement and the
/// lathe supports.
std::vector<FormulaVariable> setupFieldVariables() {
    using namespace ocam::document;
    std::vector<Setup> setups(4);
    setups[0].stock.kind = StockKind::Box;
    setups[0].stock.size = StockSize::Fixed;
    setups[0].originFrom = WcsOrigin{};
    setups[1].stock.kind = StockKind::Cylinder;
    setups[1].stock.size = StockSize::Fixed;
    setups[2].stock.kind = StockKind::Tube;
    setups[2].stock.size = StockSize::OffsetFromPart;
    setups[3].stock.kind = StockKind::Hex;
    setups[3].stock.size = StockSize::Fixed;
    for (Setup& s : setups) {
        SetupWorkholding w;
        w.jaws = JawSetting::Opening;
        w.jawSet = ocam::Uuid::generate();
        w.gripDepth = 0.0;
        // Soft jaws bored to a typed diameter in the first, to the held one in the others.
        w.softBore = SoftBore{};
        if (&s == &setups.front()) {
            w.softBore->diameter = 1.0;
        }
        s.workholding = w;
        s.placement = SetupPlacement{};
        s.tailstock = LatheTailstock{};
        s.steadyRest = LatheSteadyRest{};
    }
    const Project project;
    std::vector<FormulaVariable> out;
    for (const Setup& s : setups) {
        for (const SetupField& f : setupFormulaFields(project, s)) {
            if (isVariableName(f.key)) {
                addLabelled(out, FormulaVariable{f.key, f.label, f.quantity, std::nullopt, {}});
            }
        }
    }
    // Grouped as the setup's page has them, in the order the samples gave within a group.
    constexpr std::string_view groups[] = {
        "stock_", "wcs_", "fixture_", "tailstock_", "steady_rest_", "workholding_", "placement_"};
    const auto group = [&](const FormulaVariable& v) {
        const auto it = std::find_if(std::begin(groups), std::end(groups),
                                     [&](std::string_view g) { return v.name.starts_with(g); });
        return std::distance(std::begin(groups), it);
    };
    std::stable_sort(
        out.begin(), out.end(),
        [&](const FormulaVariable& a, const FormulaVariable& b) { return group(a) < group(b); });
    return out;
}

/// The part's variables in a lathe setup (a mill's are the same without the length and diameter).
std::vector<FormulaVariable> setupPartVariables() {
    using namespace ocam::document;
    Project project;
    Setup setup;
    for (const ocam::machine::Machine* m : ocam::machine::builtinMachines()) {
        if (m->isLathe()) {
            setup.machine = m->id;
            break;
        }
    }
    std::vector<FormulaVariable> out;
    const std::vector<FormulaVariable> scope = projectScopeVariables(project);
    const std::vector<SetupField> fields = setupFormulaFields(project, setup);
    for (FormulaVariable& v : setupVariables(project, setup)) {
        const bool field = std::any_of(fields.begin(), fields.end(),
                                       [&](const SetupField& f) { return f.key == v.name; });
        const bool fromScope =
            std::any_of(scope.begin(), scope.end(), [&](const FormulaVariable& s) {
                return s.name == v.name && s.description == v.description;
            });
        if (!field && !fromScope) {
            out.push_back(std::move(v));
        }
    }
    return out;
}

/// A project variable's built-in variables: the part's and those of a model `bracket.step`.
std::vector<FormulaVariable> projectScope() {
    using namespace ocam::document;
    Project project;
    ModelEntry model;
    model.name = "bracket.step";
    project.models.push_back(std::move(model));
    return projectScopeVariables(project);
}

std::string tables() {
    std::ostringstream out;
    out << "<!-- Generated by tools/docs-variables from the code: do not edit. Run\n"
           "     `cmake --build --preset <preset> --target docs_variables` to write it again. "
           "-->\n\n";

    // An operation without a strategy: the tool's variables and the cutting values.
    const Sample none{std::string()};
    const std::vector<FormulaVariable> common =
        ocam::document::operationVariables(none.project, none.op);
    const std::vector<FormulaVariable> tool =
        ocam::tooling::toolVariables(ocam::tooling::Tool{}, LengthUnit::Millimeter);
    const auto isTool = [&](const FormulaVariable& v) {
        return std::any_of(tool.begin(), tool.end(),
                           [&](const FormulaVariable& t) { return t.name == v.name; });
    };

    out << "### Tool variables\n\n"
           "Every operation's formulas can use these, and so can the fields of a cutting preset "
           "in the tool library.\n\n"
           "| Variable | Meaning | Unit |\n|---|---|---|\n";
    for (const FormulaVariable& v : tool) {
        out << "| " << code(v.name) << " | " << cell(v.description) << " | " << units(v.quantity)
            << " |\n";
    }

    // The setup's and the project's variables, which every operation sees too (DL-0126).
    const std::vector<FormulaVariable> setup = setupFieldVariables();
    const std::vector<FormulaVariable> part = setupPartVariables();
    const std::vector<FormulaVariable> project = projectScope();
    const auto isScope = [&](const FormulaVariable& v) {
        for (const std::vector<FormulaVariable>* list : {&setup, &part, &project}) {
            if (std::any_of(list->begin(), list->end(),
                            [&](const FormulaVariable& s) { return s.name == v.name; })) {
                return true;
            }
        }
        return false;
    };

    std::vector<std::string> cutting;
    out << "\n### Cutting values\n\n"
           "The operation's cutting values: its cutting preset's, with the values the operation "
           "sets for itself in their place. An operation's formulas can use these.\n\n"
           "| Variable | Meaning | Unit |\n|---|---|---|\n";
    for (const FormulaVariable& v : common) {
        if (isTool(v) || isScope(v)) {
            continue;
        }
        cutting.push_back(v.name);
        out << "| " << code(v.name) << " | " << cell(v.description) << " | " << units(v.quantity)
            << " |\n";
    }

    out << "\n### Strategy parameters\n\n"
           "An operation's formulas can use its own strategy's numeric parameters, by the names "
           "below. A parameter with the name of a cutting value takes its place.\n";
    for (const ocam::strategies::StrategyInfo& info : ocam::strategies::strategies()) {
        if (ocam::document::isNcInsert(info.id)) {
            continue; // a G-code insert's fields take no formula
        }
        const Sample sample{info.id};
        const std::vector<FormulaVariable> all =
            ocam::document::operationVariables(sample.project, sample.op);
        std::vector<const ocam::strategies::ParamDef*> numeric;
        for (const ocam::strategies::ParamDef& def : info.params) {
            if (def.kind != ocam::strategies::ParamKind::Boolean &&
                def.kind != ocam::strategies::ParamKind::Choice) {
                numeric.push_back(&def);
            }
        }
        out << "\n#### " << cell(info.label) << "\n\n";
        if (numeric.empty()) {
            out << "No numeric parameters.\n";
            continue;
        }
        out << "| Variable | Field | Tab | Unit | Notes |\n|---|---|---|---|---|\n";
        for (const ocam::strategies::ParamDef* def : numeric) {
            const auto v = std::find_if(all.begin(), all.end(), [&](const FormulaVariable& x) {
                return x.name == def->key;
            });
            std::string notes = def->help;
            if (std::find(cutting.begin(), cutting.end(), def->key) != cutting.end()) {
                notes = "In place of the cutting value of this name. " + notes;
            }
            out << "| " << code(def->key) << " | " << cell(def->label) << " | " << tab(def->place)
                << " | " << (v == all.end() ? std::string("number") : units(v->quantity)) << " | "
                << cell(notes) << " |\n";
        }
    }

    // The fields besides the parameters: an operation with a tool and preset has the cutting
    // values; every one has the heights; some have the limits.
    out << "\n### Other fields that take a formula\n\n"
           "Besides its strategy's numeric parameters, an operation's formula fields are these. "
           "They are fields, not variables: a formula elsewhere uses the cutting values by the "
           "names above.\n\n"
           "| Field | Unit | Where |\n|---|---|---|\n";
    std::vector<std::string> limitStrategies;
    for (const ocam::strategies::StrategyInfo& info : ocam::strategies::strategies()) {
        if (ocam::document::usesAxialLimits(info.id)) {
            limitStrategies.push_back(info.label);
        }
    }
    std::string limitList;
    for (const std::string& s : limitStrategies) {
        limitList += (limitList.empty() ? "" : ", ") + s;
    }
    const Sample fields{std::string()};
    for (const ocam::document::OperationField& f :
         ocam::document::operationFormulaFields(fields.project, fields.op)) {
        const bool height = f.key.rfind("heights.", 0) == 0;
        out << "| " << cell(f.label) << " | " << units(f.quantity) << " | "
            << (height ? "Heights tab: the height's offset" : "With a tool and a cutting preset")
            << " |\n";
    }
    for (const ocam::strategies::StrategyInfo& info : ocam::strategies::strategies()) {
        if (!ocam::document::usesAxialLimits(info.id)) {
            continue;
        }
        const Sample withLimits{info.id};
        for (const ocam::document::OperationField& f :
             ocam::document::operationFormulaFields(withLimits.project, withLimits.op)) {
            if (f.key.rfind("limits.", 0) == 0) {
                out << "| " << cell(f.label) << " | " << units(f.quantity) << " | "
                    << "The limit's offset, on these operations: " << cell(limitList) << " |\n";
            }
        }
        break;
    }
    // An operation with a tool orientation has its turns; an open contour its extends (#345).
    {
        Sample turned{std::string()};
        turned.op.orientation = ocam::document::ToolOrientation{};
        ocam::document::ShapeRef edge;
        edge.type = ocam::cad::SubShapeType::Edge;
        edge.contour = 1;
        turned.op.geometry.push_back(edge);
        for (const ocam::document::OperationField& f :
             ocam::document::operationFormulaFields(turned.project, turned.op)) {
            if (f.key.rfind("orientation.", 0) == 0) {
                out << "| " << cell(f.label) << " | " << units(f.quantity) << " | "
                    << "Orientation tab |\n";
            } else if (f.key.rfind("contour.", 0) == 0) {
                // One pair per contour, by its number.
                std::string label = f.label;
                label.replace(label.find("(contour 1)"), 11, "(contour n)");
                out << "| " << cell(label) << " | " << units(f.quantity) << " | "
                    << "An open contour's settings, on the Geometry tab |\n";
            }
        }
    }

    out << "\n### Model fields\n\n"
           "A model's position and turns, on its page, take a formula of the project's scope: "
           "project variables and the models' and the part's variables. They are fields, not "
           "variables. An agent sets them by these keys (model.set's `formulas`).\n\n"
           "| Key | Field | Unit |\n|---|---|---|\n";
    {
        ocam::document::Project withModel;
        withModel.models.emplace_back();
        for (const ocam::document::ModelField& f : ocam::document::modelFormulaFields(withModel)) {
            out << "| `" << f.key << "` | " << cell(f.label) << " | " << units(f.quantity)
                << " |\n";
        }
    }

    out << "\n### Setup variables\n\n"
           "A setup's formulas can use its fields by these names, and so can its operations' "
           "formulas. Each is a field of the setup's page that takes a formula too. A setup has "
           "only the fields its stock, WCS origin, workholding, placement and lathe supports "
           "have now.\n\n"
           "| Variable | Field | Unit |\n|---|---|---|\n";
    for (const FormulaVariable& v : setup) {
        out << "| " << code(v.name) << " | " << cell(v.description) << " | " << units(v.quantity)
            << " |\n";
    }

    out << "\n### The part in a setup\n\n"
           "A setup's formulas and its operations' can use the setup's part, measured along the "
           "setup's WCS axes from its WCS origin. `#part_length` and `#part_diameter` are a "
           "lathe setup's only.\n\n"
           "| Variable | Meaning | Unit |\n|---|---|---|\n";
    for (const FormulaVariable& v : part) {
        out << "| " << code(v.name) << " | " << cell(v.description) << " | " << units(v.quantity)
            << " |\n";
    }

    out << "\n### The part and the models in the project\n\n"
           "A project variable's formula can use the project's part and each model, measured in "
           "the model's own coordinates. The setups' and the operations' formulas can use the "
           "models' too; their `#part_` variables are the setup's. A model's variables are named "
           "after it: for a model `bracket.step`, these.\n\n"
           "| Variable | Meaning | Unit |\n|---|---|---|\n";
    for (const FormulaVariable& v : project) {
        out << "| " << code(v.name) << " | " << cell(v.description) << " | " << units(v.quantity)
            << " |\n";
    }
    return out.str();
}

std::string readFile(const std::string& path) {
    std::ifstream in(path, std::ios::binary);
    return {std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>()};
}

} // namespace

int main(int argc, char** argv) {
    const std::vector<std::string> args(argv + 1, argv + argc);
    const bool check = !args.empty() && args.front() == "--check";
    if (args.size() != (check ? 2u : 1u)) {
        std::cerr << "usage: oxcam-docs-variables [--check] <file.md>\n";
        return 2;
    }
    const std::string& path = args.back();
    const std::string text = tables();
    if (check) {
        if (readFile(path) != text) {
            std::cerr << path
                      << " is out of date: the formula variables in the code have changed.\n"
                         "Write it again with `cmake --build --preset <preset> --target "
                         "docs_variables` and commit it.\n";
            return 1;
        }
        std::cout << path << " is up to date\n";
        return 0;
    }
    std::ofstream out(path, std::ios::binary);
    out << text;
    out.close();
    if (!out) {
        std::cerr << "cannot write " << path << "\n";
        return 1;
    }
    return 0;
}
