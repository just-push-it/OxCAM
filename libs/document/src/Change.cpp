// SPDX-FileCopyrightText: OxCAM contributors
// SPDX-License-Identifier: GPL-3.0-or-later
//
// A change of the project's fields, as the GUI's property panel makes it, run as the commands
// that make it (ADR-0010 section 1, "The GUI moves onto commands").

#include "DocumentEditor.hpp"
#include "Edits.hpp"
#include "ocam/document/Commands.hpp"
#include "ocam/document/Folders.hpp"
#include "ocam/document/Formulas.hpp"
#include "ocam/document/Inspection.hpp"
#include "ocam/document/LatheFitting.hpp"
#include "ocam/document/ProjectIo.hpp"
#include "ocam/document/Snippets.hpp"
#include "ocam/document/SoftJaws.hpp"
#include "ocam/document/Wcs.hpp"
#include "ocam/document/Workholding.hpp"

#include <ocam/machine/Machine.hpp>
#include <ocam/tooling/ToolLibrary.hpp>

#include <fmt/format.h>

#include <algorithm>
#include <optional>
#include <set>
#include <string>
#include <tuple>
#include <utility>
#include <vector>

namespace ocam::document::commands {

namespace {

Json setupFields(const Setup& s) {
    Json j = setupToJson(s);
    j.erase("operations");
    j.erase("worked_out_stock"); // the document's own
    return j;
}

Json operationFields(const Operation& op) {
    Json j = operationToJson(op);
    j.erase("id");
    return j;
}

/// What makes parameters `to` from `from`: changed values, and null for the ones it removes.
Json parameterChanges(const Json& from, const Json& to) {
    const Json none = Json::object();
    const Json& a = from.is_object() ? from : none;
    const Json& b = to.is_object() ? to : none;
    Json changes = Json::object();
    for (const auto& [key, value] : a.items()) {
        if (!b.contains(key)) {
            changes[key] = nullptr;
        }
    }
    for (const auto& [key, value] : b.items()) {
        if (!a.contains(key) || a.at(key) != value) {
            changes[key] = value;
        }
    }
    return changes;
}

Json vec(const Vec3& v) {
    return Json::array({v.x(), v.y(), v.z()});
}

template <typename T, typename Id> const T* byId(const std::vector<T>& items, const Id& id) {
    const auto it =
        std::find_if(items.begin(), items.end(), [&](const T& item) { return item.id == id; });
    return it == items.end() ? nullptr : &*it;
}

/// Whether the commands can make `after` from `before`: the same models (renamed or placed); setups
/// removed or reordered, none added; operations not moved between setups. (The GUI's tree and its
/// import do the rest by command.)
bool expressible(const Project& before, const Project& after) {
    if (before.id != after.id || before.models.size() != after.models.size()) {
        return false;
    }
    for (std::size_t i = 0; i < before.models.size(); ++i) {
        const ModelEntry& b = before.models[i];
        ModelEntry a = after.models[i];
        if (a.id != b.id) {
            return false;
        }
        a.name = b.name;
        a.placement = b.placement;
        a.formulas = b.formulas;
        if (!(a == b)) {
            return false; // its file
        }
    }
    std::vector<Uuid> kept;
    for (const Setup& s : before.setups) {
        if (byId(after.setups, s.id)) {
            kept.push_back(s.id);
        }
    }
    if (kept.size() != after.setups.size()) {
        return false; // a setup added
    }
    for (const Setup& s : after.setups) {
        for (const Operation& op : s.operations) {
            const Setup* was = nullptr;
            if (before.findOperation(op.id, &was) && was->id != s.id) {
                return false; // moved to another setup
            }
        }
    }
    return true;
}

/// The commands made something else than the change: a field the project-file form does not
/// carry. Rolls the commands back.
struct NotTheChange {};

using Exec = std::function<Json(std::string_view, const Json&)>;

/// The commands that make the items `after` from `before` (by key): adds and sets now, removes
/// into `removes` for later (once nothing uses them).
template <typename T, typename Key, typename Form>
void diffItems(const std::vector<T>& before, const std::vector<T>& after, const std::string& noun,
               Key key, Form form, const Exec& exec,
               std::vector<std::pair<std::string, Json>>* removes) {
    const auto find = [&](const std::vector<T>& items, const std::string& k) -> const T* {
        const auto it =
            std::find_if(items.begin(), items.end(), [&](const T& item) { return key(item) == k; });
        return it == items.end() ? nullptr : &*it;
    };
    for (const T& a : after) {
        const T* b = find(before, key(a));
        if (!b) {
            exec(noun + ".add", Json{{"fields", form(a)}});
        } else if (!(*b == a)) {
            const Json patch = edits::mergePatch(form(*b), form(a));
            if (!patch.empty()) {
                exec(noun + ".set", Json{{noun, key(a)}, {"fields", patch}});
            }
        }
    }
    if (removes) {
        for (const T& b : before) {
            if (!find(after, key(b))) {
                removes->emplace_back(noun + ".remove", Json{{noun, key(b)}});
            }
        }
    }
}

std::string uuidKey(const auto& item) {
    return item.id.toString();
}

/// The tools: holders added and changed, tools removed (freeing their numbers), changed and
/// added, then holders removed.
void diffTools(const tooling::ToolLibrary& before, const tooling::ToolLibrary& after,
               tooling::ToolLibrary& expected, const Exec& exec) {
    if (before.id != after.id || before.name != after.name) {
        throw Error(ErrorCode::InvalidArgument,
                    "the project's tool library cannot be renamed or replaced by commands");
    }
    std::vector<std::pair<std::string, Json>> holderRemoves;
    diffItems(before.holders, after.holders, "holder", uuidKey<tooling::Holder>, edits::holderJson,
              exec, &holderRemoves);
    for (const tooling::Tool& b : before.tools) {
        if (!after.findTool(b.id)) {
            exec("tool.remove", Json{{"tool", b.id.toString()}});
        }
    }
    for (const tooling::Tool& a : after.tools) {
        const tooling::Tool* b = before.findTool(a.id);
        const Json form = edits::toolJson(a);
        if (!b) {
            exec("tool.add", Json{{"type", form.at("type")}, {"fields", edits::toolAddFields(a)}});
        } else if (!(*b == a)) {
            const Json patch = edits::mergePatch(edits::toolJson(*b), form);
            if (!patch.empty()) {
                exec("tool.set", Json{{"tool", a.id.toString()}, {"fields", patch}});
            }
        }
    }
    // What the commands make of the changed and added tools and holders: their values as the
    // form gives them back (a speed in m/min and back is not always the same double).
    for (tooling::Tool& t : expected.tools) {
        const tooling::Tool* b = before.findTool(t.id);
        if (!b || !(*b == t)) {
            t = edits::toolThroughForm(t);
        }
    }
    for (tooling::Holder& h : expected.holders) {
        const tooling::Holder* b = before.findHolder(h.id);
        if (!b || !(*b == h)) {
            h = edits::holderThroughForm(h);
        }
    }
    for (const auto& [name, args] : holderRemoves) {
        exec(name, args);
    }
}

/// The project variables' commands (issue #302): a variable changed in its place is
/// variable.set, else those gone are removed and the new ones added at the end.
void diffVariables(const std::vector<ProjectVariable>& before,
                   const std::vector<ProjectVariable>& after, const Exec& exec) {
    if (before == after) {
        return;
    }
    if (before.size() == after.size()) {
        for (std::size_t i = 0; i < after.size(); ++i) {
            Json args{{"variable", before[i].name}};
            if (after[i].name != before[i].name) {
                args["name"] = after[i].name;
            }
            if (!after[i].formula.empty() && after[i].formula != before[i].formula) {
                args["formula"] = after[i].formula; // its value is what it computes
            } else if (after[i].formula.empty() &&
                       (after[i].value != before[i].value || !before[i].formula.empty())) {
                args["value"] = after[i].value; // and a value replaces a formula
            }
            if (args.size() > 1) {
                exec("variable.set", args);
            }
        }
        return;
    }
    const auto find = [](const std::vector<ProjectVariable>& list, const std::string& name) {
        return std::find_if(list.begin(), list.end(),
                            [&](const ProjectVariable& v) { return v.name == name; });
    };
    for (const ProjectVariable& v : before) {
        if (find(after, v.name) == after.end()) {
            exec("variable.remove", Json{{"variable", v.name}});
        }
    }
    for (const ProjectVariable& v : after) {
        const auto was = find(before, v.name);
        if (was == before.end()) {
            exec("variable.add", v.formula.empty()
                                     ? Json{{"name", v.name}, {"value", v.value}}
                                     : Json{{"name", v.name}, {"formula", v.formula}});
        } else if (!v.formula.empty() && v.formula != was->formula) {
            exec("variable.set", Json{{"variable", v.name}, {"formula", v.formula}});
        } else if (v.formula.empty() && (was->value != v.value || !was->formula.empty())) {
            exec("variable.set", Json{{"variable", v.name}, {"value", v.value}});
        }
    }
}

} // namespace

void applyChange(Document& doc, const std::string& label,
                 const std::function<void(Project&)>& change) {
    const Project before = doc.project();
    Project after = before;
    change(after);
    if (after == before) {
        return;
    }
    if (!expressible(before, after)) {
        throw Error(ErrorCode::InvalidArgument,
                    fmt::format("{}: the change adds models or setups, or moves an operation to "
                                "another setup, which is done by its own command",
                                label));
    }
    // A tool the change deletes leaves the operations that had it without one, as tool.remove
    // does (they do not name a tool that is gone).
    for (const tooling::Tool& t : before.tools.tools) {
        if (after.tools.findTool(t.id)) {
            continue;
        }
        for (Setup& s : after.setups) {
            for (Operation& op : s.operations) {
                if (op.toolId == t.id) {
                    op.toolId.reset();
                    op.presetId.reset();
                }
            }
            std::erase_if(s.turret, [&](const TurretEntry& e) { return e.tool == t.id; });
        }
    }
    // Machine parts' files, for the commands that put machines in.
    for (const machine::Machine& m : after.machines) {
        doc.keepMachineFiles(m);
    }
    Project expected = after;
    try {
        doc.transaction(label, [&] {
            const Exec exec = [&](std::string_view name, const Json& args) {
                return runPanelEdit(doc, name, args);
            };
            // What setups use first (a setup may choose a machine the change adds), then the
            // project, models and setups, then what no setup uses any more.
            diffTools(before.tools, after.tools, expected.tools, exec);
            std::vector<std::pair<std::string, Json>> removes;
            diffItems(
                before.machines, after.machines, "machine",
                [](const machine::Machine& m) { return m.id; },
                [](const machine::Machine& m) { return machine::toJson(m); }, exec, &removes);
            diffItems(
                before.posts, after.posts, "post", [](const ProjectPost& p) { return p.file; },
                [](const ProjectPost& p) { return Json{{"file", p.file}, {"source", p.source}}; },
                exec, &removes);
            diffItems(
                before.snippets, after.snippets, "snippet", [](const Snippet& s) { return s.id; },
                [](const Snippet& s) { return toJson(s); }, exec, &removes);
            diffItems(
                before.fittings, after.fittings, "fitting", uuidKey<LatheFitting>,
                [](const LatheFitting& f) { return toJson(f); }, exec, &removes);
            diffItems(
                before.workholdings, after.workholdings, "workholding",
                uuidKey<WorkholdingTemplate>,
                [](const WorkholdingTemplate& w) { return toJson(w); }, exec, &removes);
            // The inspection plan, then the parts (their values name its characteristics); a
            // characteristic removed goes last, with what is left of its values (DL-0124).
            std::vector<std::pair<std::string, Json>> characteristicRemoves;
            diffItems(
                before.inspection.characteristics, after.inspection.characteristics,
                "characteristic", uuidKey<Characteristic>,
                [](const Characteristic& c) { return toJson(c); }, exec, &characteristicRemoves);
            diffItems(
                before.inspection.parts, after.inspection.parts, "inspected_part",
                uuidKey<InspectedPart>, [](const InspectedPart& part) { return toJson(part); },
                exec, &removes);
            removes.insert(removes.end(), characteristicRemoves.begin(),
                           characteristicRemoves.end());
            // As the file's form gives them back: a tolerance keeps only its form's values.
            for (Characteristic& c : expected.inspection.characteristics) {
                c = characteristicFromJson(toJson(c));
            }
            for (InspectedPart& part : expected.inspection.parts) {
                part = inspectedPartFromJson(toJson(part));
            }
            if (after.name != before.name || after.displayUnit != before.displayUnit ||
                after.notes != before.notes || after.part != before.part ||
                after.material != before.material || after.programmer != before.programmer) {
                Json args = Json::object();
                if (after.name != before.name) {
                    args["name"] = after.name;
                }
                if (after.displayUnit != before.displayUnit) {
                    args["display_unit"] = after.displayUnit == LengthUnit::Inch ? "in" : "mm";
                }
                if (after.notes != before.notes) {
                    args["notes"] = after.notes;
                }
                for (const auto& [key, a, b] :
                     {std::tuple{"part", &after.part, &before.part},
                      std::tuple{"material", &after.material, &before.material},
                      std::tuple{"programmer", &after.programmer, &before.programmer}}) {
                    if (*a != *b) {
                        args[key] = *a;
                    }
                }
                exec("project.set", args);
            }
            diffVariables(before.variables, after.variables, exec);
            for (std::size_t i = 0; i < after.models.size(); ++i) {
                const ModelEntry& b = before.models[i];
                const ModelEntry& a = after.models[i];
                Json args{{"model", a.id.toString()}};
                if (a.name != b.name) {
                    args["name"] = a.name;
                }
                if (a.placement.origin != b.placement.origin) {
                    args["origin"] = vec(a.placement.origin);
                }
                if (a.placement.xAxis != b.placement.xAxis ||
                    a.placement.zAxis != b.placement.zAxis) {
                    args["x_axis"] = vec(a.placement.xAxis);
                    args["z_axis"] = vec(a.placement.zAxis);
                }
                // Its placement's formulas (#345): those set or changed, null for one removed.
                Json formulas = Json::object();
                for (const auto& [key, formula] : a.formulas) {
                    const auto was = b.formulas.find(key);
                    if (was == b.formulas.end() || was->second != formula) {
                        formulas[key] = formula;
                    }
                }
                for (const auto& [key, formula] : b.formulas) {
                    if (!a.formulas.contains(key)) {
                        formulas[key] = nullptr;
                    }
                }
                if (!formulas.empty()) {
                    args["formulas"] = std::move(formulas);
                }
                if (args.size() > 1) {
                    exec("model.set", args);
                }
            }
            for (const Setup& s : before.setups) {
                if (!byId(after.setups, s.id)) {
                    exec("setup.remove", Json{{"setup", s.id.toString()}});
                }
            }
            std::set<Uuid> rebuilt; // the setups setup.set ran on
            for (const Setup& a : after.setups) {
                const Setup& b = *byId(before.setups, a.id);
                const Json setupPatch = edits::mergePatch(setupFields(b), setupFields(a));
                if (!setupPatch.empty()) {
                    exec("setup.set", Json{{"setup", a.id.toString()}, {"fields", setupPatch}});
                    rebuilt.insert(a.id);
                }
                for (const Operation& op : b.operations) {
                    if (!byId(a.operations, op.id)) {
                        exec("operation.remove", Json{{"operation", op.id.toString()}});
                    }
                }
                // Each operation as the change makes it; a new one is added, then given its fields.
                std::vector<Uuid> order;
                for (const Operation& op : a.operations) {
                    Uuid id = op.id;
                    Json from;
                    if (const Operation* was = byId(b.operations, op.id)) {
                        from = operationFields(*was);
                    } else {
                        const Json added = exec(
                            "operation.add",
                            Json{{"setup", a.id.toString()}, {"type", op.type}, {"name", op.name}});
                        id = *Uuid::parse(added.at("id").get<std::string>());
                        from = operationFields(*doc.project().findOperation(id));
                    }
                    // The parameters as operation.set's own argument, diffed on the operation: the
                    // file form writes "multiple_step_downs": false while it is unset.
                    Json fields = edits::mergePatch(from, operationFields(op));
                    fields.erase("parameters");
                    Json parameters = parameterChanges(doc.project().findOperation(id)->parameters,
                                                       op.parameters);
                    // A field whose formula the change keeps, and whose value it does not
                    // change, is not given its old value: the commands before (a variable, a
                    // tool) may have recomputed it, and a value given replaces the formula.
                    if (const Operation* was = byId(b.operations, op.id)) {
                        for (const auto& [key, formula] : op.formulas) {
                            const auto kept = was->formulas.find(key);
                            const bool inWas = was->parameters.contains(key);
                            const bool same =
                                inWas == op.parameters.contains(key) &&
                                (!inWas || was->parameters.at(key) == op.parameters.at(key));
                            if (kept != was->formulas.end() && kept->second == formula && same) {
                                parameters.erase(key);
                            }
                        }
                    }
                    Json args{{"operation", id.toString()}};
                    if (!fields.empty()) {
                        args["fields"] = fields;
                    }
                    if (!parameters.empty()) {
                        args["parameters"] = parameters;
                    }
                    if (args.size() > 1) {
                        exec("operation.set", args);
                    }
                    order.push_back(id);
                }
                // In the change's order.
                for (std::size_t i = 0; i < order.size(); ++i) {
                    const Setup& now = *doc.project().findSetup(a.id);
                    if (now.operations[i].id != order[i]) {
                        exec("operation.move", Json{{"operation", order[i].toString()},
                                                    {"index", static_cast<int>(i)}});
                    }
                }
                for (std::size_t i = 0; i < order.size(); ++i) {
                    expected.findSetup(a.id)->operations[i].id =
                        order[i]; // added: the command's id
                }
            }
            // In the change's order of setups.
            for (std::size_t i = 0; i < after.setups.size(); ++i) {
                if (doc.project().setups[i].id != after.setups[i].id) {
                    exec("setup.move", Json{{"setup", after.setups[i].id.toString()},
                                            {"index", static_cast<int>(i)}});
                }
            }
            for (const auto& [name, args] : removes) {
                exec(name, args);
            }
            // Exactly the change, but for what the document keeps itself: the stock axes and
            // what follows them (DL-0103), the default Origin from of a setup's machine (issue
            // #392), a WCS origin where its Origin from puts it.
            keepStockAxes(expected, &before);
            keepDefaultWcsOrigins(expected, before);
            // A stock as its kind keeps it: stock from a model or from an earlier setup has no
            // box size, sides or offsets of its own, so a box changed to one of them leaves
            // those behind (the file would not bring them back either).
            // Only in a setup the commands set (setup.set takes the setup as the file has it):
            // one they leave alone keeps what it has, also where the document changes it
            // itself (its stock axes).
            for (Setup& s : expected.setups) {
                if (rebuilt.contains(s.id)) {
                    s.stock = setupFromJson(setupToJson(s)).stock;
                }
            }
            for (Setup& s : expected.setups) {
                s.workedOut = doc.project().findSetup(s.id)->workedOut; // DL-0143
                if (s.originFrom) {
                    s.wcs.origin = doc.project().findSetup(s.id)->wcs.origin;
                }
            }
            // A placement by the WCS origin kept on the machine through the change (issue #70),
            // measured on the project as the commands made it.
            keepPlacementsInPlace(doc, before, expected);
            // The grip depths parallels give (DL-0144).
            settleParallels(expected);
            settleSoftJaws(expected);
            // And the linked workholdings (DL-0101), from the sources' origins as now kept.
            keepLinkedWorkholdings(expected, &before);
            // Each folder's operations follow one another, and a folder the change empties keeps
            // its place, as Document::modify does (#194).
            for (Setup& s : expected.setups) {
                if (const Setup* was = before.findSetup(s.id)) {
                    keepEmptiedFolders(*was, s);
                }
                normalizeFolders(s);
            }
            // And the values formulas set, from the change's inputs (issue #191). A value the
            // change gives a field with a formula it keeps replaces the formula (operation.set).
            // A model's as well (model.set, #345).
            for (ModelEntry& m : expected.models) {
                const ModelEntry* was = before.findModel(m.id);
                const ModelEntry* now = doc.project().findModel(m.id);
                if (!was || !now) {
                    continue;
                }
                for (auto it = m.formulas.begin(); it != m.formulas.end();) {
                    const auto kept = was->formulas.find(it->first);
                    const bool dropped = kept != was->formulas.end() &&
                                         kept->second == it->second &&
                                         !now->formulas.contains(it->first);
                    it = dropped ? m.formulas.erase(it) : std::next(it);
                }
            }
            for (Setup& s : expected.setups) {
                // A setup's as well (setup.set, DL-0126).
                const Setup* wasSetup = before.findSetup(s.id);
                const Setup* nowSetup = doc.project().findSetup(s.id);
                if (wasSetup && nowSetup) {
                    for (auto it = s.formulas.begin(); it != s.formulas.end();) {
                        const auto kept = wasSetup->formulas.find(it->first);
                        const bool dropped = kept != wasSetup->formulas.end() &&
                                             kept->second == it->second &&
                                             !nowSetup->formulas.contains(it->first);
                        it = dropped ? s.formulas.erase(it) : std::next(it);
                    }
                }
                for (Operation& op : s.operations) {
                    const Operation* was = before.findOperation(op.id);
                    const Operation* now = doc.project().findOperation(op.id);
                    if (!was || !now) {
                        continue;
                    }
                    for (auto it = op.formulas.begin(); it != op.formulas.end();) {
                        const auto kept = was->formulas.find(it->first);
                        const bool dropped = kept != was->formulas.end() &&
                                             kept->second == it->second &&
                                             !now->formulas.contains(it->first);
                        it = dropped ? op.formulas.erase(it) : std::next(it);
                    }
                }
            }
            // Settled as the commands' edits settled them, from the project before the change.
            DocumentEditor::settleFormulas(doc, expected, before);
            if (!(doc.project() == expected)) {
                throw NotTheChange{};
            }
        });
    } catch (const NotTheChange&) {
        // Rolled back: an edit agents could not make the same way is not made (ADR-0010).
        throw Error(ErrorCode::Internal,
                    fmt::format("{}: the commands did not make this change exactly; nothing was "
                                "changed (please report this)",
                                label));
    }
}

} // namespace ocam::document::commands
