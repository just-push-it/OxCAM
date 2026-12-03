// SPDX-FileCopyrightText: OxCAM contributors
// SPDX-License-Identifier: GPL-3.0-or-later
//
// A change of the project's fields, as the GUI's property panel makes it, run as the commands
// that make it (ADR-0010 section 1, "The GUI moves onto commands").

#include "Edits.hpp"
#include "ocam/document/Commands.hpp"
#include "ocam/document/ProjectIo.hpp"

#include <fmt/format.h>

#include <algorithm>
#include <optional>

namespace ocam::document::commands {

namespace {

/// The RFC 7386 merge patch that makes `to` from `from`.
Json mergePatch(const Json& from, const Json& to) {
    if (!from.is_object() || !to.is_object()) {
        return to;
    }
    Json patch = Json::object();
    for (const auto& [key, value] : from.items()) {
        if (!to.contains(key)) {
            patch[key] = nullptr;
        }
    }
    for (const auto& [key, value] : to.items()) {
        const auto it = from.find(key);
        if (it == from.end()) {
            patch[key] = value;
        } else if (*it != value) {
            patch[key] = it->is_object() && value.is_object() ? mergePatch(*it, value) : value;
        }
    }
    return patch;
}

Json setupFields(const Setup& s) {
    Json j = setupToJson(s);
    j.erase("operations");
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

/// Whether the commands can make `after` from `before`: the same models; setups only removed;
/// operations not moved between setups. (The rest the GUI does from its tree, by command.)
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
    for (std::size_t i = 0; i < kept.size(); ++i) {
        if (after.setups[i].id != kept[i]) {
            return false; // reordered
        }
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

} // namespace

bool applyChange(Document& doc, const std::string& label,
                 const std::function<void(Project&)>& change) {
    const Project before = doc.project();
    Project after = before;
    change(after);
    if (after == before) {
        return true;
    }
    if (!expressible(before, after)) {
        // Models, setups added or reordered: the GUI's tree does these by command; a property
        // panel change of this kind is taken as it is.
        doc.modify(label, change);
        return false;
    }
    Project expected = after;
    try {
        doc.transaction(label, [&] {
            // What no command covers yet (ADR-0010 phase 5), first: a setup may choose a machine
            // the change adds.
            doc.modify(label, [&](Project& p) {
                p.tools = after.tools;
                p.machines = after.machines;
                p.workholdings = after.workholdings;
                p.fittings = after.fittings;
                p.posts = after.posts;
            });
            const auto exec = [&](std::string_view name, const Json& args) {
                return runPanelEdit(doc, name, args);
            };
            if (after.name != before.name || after.displayUnit != before.displayUnit ||
                after.notes != before.notes) {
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
                exec("project.set", args);
            }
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
                if (args.size() > 1) {
                    exec("model.set", args);
                }
            }
            for (const Setup& s : before.setups) {
                if (!byId(after.setups, s.id)) {
                    exec("setup.remove", Json{{"setup", s.id.toString()}});
                }
            }
            for (const Setup& a : after.setups) {
                const Setup& b = *byId(before.setups, a.id);
                const Json setupPatch = mergePatch(setupFields(b), setupFields(a));
                if (!setupPatch.empty()) {
                    exec("setup.set", Json{{"setup", a.id.toString()}, {"fields", setupPatch}});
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
                    Json fields = mergePatch(from, operationFields(op));
                    fields.erase("parameters");
                    const Json parameters = parameterChanges(
                        doc.project().findOperation(id)->parameters, op.parameters);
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
            // Exactly the change, but for what the document keeps itself: a WCS origin where its
            // Origin from puts it.
            for (Setup& s : expected.setups) {
                if (s.originFrom) {
                    s.wcs.origin = doc.project().findSetup(s.id)->wcs.origin;
                }
            }
            if (!(doc.project() == expected)) {
                throw NotTheChange{};
            }
        });
    } catch (const NotTheChange&) {
        doc.modify(label, change); // as it is, rather than lose a field
        return false;
    }
    return true;
}

} // namespace ocam::document::commands
