// SPDX-FileCopyrightText: OxCAM contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#include "ocam/document/Commands.hpp"

#include "Queries.hpp"

#include <fmt/format.h>

#include <algorithm>
#include <cmath>
#include <functional>

namespace ocam::document::commands {

namespace {

using QueryFn = std::function<Json(const Document&, const Json&)>;

struct Entry {
    CommandInfo info;
    QueryFn query;
};

Arg arg(std::string name, ArgType type, bool required, std::string help,
        std::vector<std::string> choices = {}) {
    return Arg{std::move(name), type, required, std::move(help), std::move(choices)};
}

const std::vector<std::string> kFaceKinds{"plane", "cylinder", "cone", "sphere", "surface"};
const std::vector<std::string> kEdgeKinds{"line", "circle", "curve"};

std::vector<Entry> makeRegistry() {
    std::vector<Entry> r;
    r.push_back({{"project.get",
                  "Project",
                  "The project: its name and units, its models (with their revisions), tools and "
                  "setups, and its consistency problems.",
                  Kind::Query,
                  {},
                  {}},
                 queries::projectGet});
    r.push_back({{"setup.get",
                  "Setup",
                  "A setup: machine, work offset, WCS, stock, part, fixtures, workholding and "
                  "its operations.",
                  Kind::Query,
                  {arg("setup", ArgType::String, true, "The setup's id or unique name.")},
                  {}},
                 queries::setupGet});
    r.push_back({{"operation.get",
                  "Operation",
                  "An operation with the values it uses: every parameter (set, or its default), "
                  "its heights, tool, cutting preset and overrides, the spindle speed and feeds "
                  "they give, and its selected geometry as ids.",
                  Kind::Query,
                  {arg("operation", ArgType::String, true, "The operation's id or unique name.")},
                  {}},
                 queries::operationGet});
    r.push_back(
        {{"model.faces",
          "Faces",
          "The faces of a model: id, kind, point, direction, radius and area. In the setup's WCS "
          "when a setup is given, else in the project frame. With near, nearest first.",
          Kind::Query,
          {arg("model", ArgType::String, true, "The model's id or unique name."),
           arg("setup", ArgType::String, false, "Give coordinates in this setup's WCS."),
           arg("kind", ArgType::String, false, "Only faces of this kind.", kFaceKinds),
           arg("near", ArgType::Point, false, "Sort by distance from this point [x, y, z] mm."),
           arg("limit", ArgType::Integer, false, "At most this many (default 200).")},
          {}},
         queries::modelFaces});
    r.push_back(
        {{"model.edges",
          "Edges",
          "The edges of a model: id, kind, point, direction, radius and length. In the setup's "
          "WCS when a setup is given, else in the project frame. With near, nearest first.",
          Kind::Query,
          {arg("model", ArgType::String, true, "The model's id or unique name."),
           arg("setup", ArgType::String, false, "Give coordinates in this setup's WCS."),
           arg("kind", ArgType::String, false, "Only edges of this kind.", kEdgeKinds),
           arg("near", ArgType::Point, false, "Sort by distance from this point [x, y, z] mm."),
           arg("limit", ArgType::Integer, false, "At most this many (default 200).")},
          {}},
         queries::modelEdges});
    r.push_back(
        {{"model.holes",
          "Holes",
          "The holes a tool can enter along the tool axis of a setup or an operation: id, entry "
          "point, direction, diameter, depth, bottom and wall faces, in that frame. With "
          "bosses, the bosses a tool can go around instead.",
          Kind::Query,
          {arg("setup", ArgType::String, false, "The setup's id or unique name."),
           arg("operation", ArgType::String, false,
               "The operation's id or unique name (its tool axis)."),
           arg("model", ArgType::String, false, "The model (default: the setup's part)."),
           arg("bosses", ArgType::Boolean, false, "Bosses instead of holes.")},
          {"setup", "operation"}},
         queries::modelHoles});
    return r;
}

const std::vector<Entry>& registry() {
    static const std::vector<Entry> entries = makeRegistry();
    return entries;
}

const Entry* findEntry(std::string_view name) {
    const auto& r = registry();
    const auto it =
        std::find_if(r.begin(), r.end(), [&](const Entry& e) { return e.info.name == name; });
    return it == r.end() ? nullptr : &*it;
}

std::string_view typeName(ArgType type) {
    switch (type) {
    case ArgType::String:
        return "a string";
    case ArgType::Number:
        return "a number";
    case ArgType::Integer:
        return "an integer";
    case ArgType::Boolean:
        return "true or false";
    case ArgType::Point:
        return "a point [x, y, z]";
    case ArgType::Object:
        return "an object";
    }
    return "a value";
}

bool hasType(const Json& value, ArgType type) {
    switch (type) {
    case ArgType::String:
        return value.is_string();
    case ArgType::Number:
        return value.is_number() && std::isfinite(value.get<double>());
    case ArgType::Integer:
        // As JSON Schema: 200.0 is an integer too.
        return value.is_number_integer() ||
               (value.is_number_float() && std::isfinite(value.get<double>()) &&
                std::trunc(value.get<double>()) == value.get<double>());
    case ArgType::Boolean:
        return value.is_boolean();
    case ArgType::Point:
        return value.is_array() && value.size() == 3 &&
               std::all_of(value.begin(), value.end(), [](const Json& v) {
                   return v.is_number() && std::isfinite(v.get<double>());
               });
    case ArgType::Object:
        return value.is_object();
    }
    return false;
}

Json argSchema(const Arg& a) {
    Json s{{"description", a.help}};
    switch (a.type) {
    case ArgType::String:
        s["type"] = "string";
        if (!a.choices.empty()) {
            s["enum"] = a.choices;
        }
        break;
    case ArgType::Number:
        s["type"] = "number";
        break;
    case ArgType::Integer:
        s["type"] = "integer";
        break;
    case ArgType::Boolean:
        s["type"] = "boolean";
        break;
    case ArgType::Point:
        s["type"] = "array";
        s["items"] = Json{{"type", "number"}};
        s["minItems"] = 3;
        s["maxItems"] = 3;
        break;
    case ArgType::Object:
        s["type"] = "object";
        break;
    }
    return s;
}

/// The ErrorCode as a stable name for JSON (ocam::toString gives words for people).
std::string_view codeName(ErrorCode code) {
    switch (code) {
    case ErrorCode::InvalidArgument:
        return "InvalidArgument";
    case ErrorCode::Io:
        return "Io";
    case ErrorCode::Parse:
        return "Parse";
    case ErrorCode::Unsupported:
        return "Unsupported";
    case ErrorCode::Cancelled:
        return "Cancelled";
    case ErrorCode::Internal:
        return "Internal";
    }
    return "Internal";
}

[[noreturn]] void refuse(const CommandInfo& command, std::string path, const std::string& message) {
    throw CommandError(ErrorCode::InvalidArgument, command.name, std::move(path), message);
}

} // namespace

std::string_view toString(Kind kind) noexcept {
    switch (kind) {
    case Kind::Query:
        return "query";
    case Kind::ProjectEdit:
        return "project_edit";
    case Kind::DocumentAction:
        return "document_action";
    case Kind::LibraryCommand:
        return "library_command";
    }
    return "query";
}

Json CommandInfo::schema() const {
    Json properties = Json::object();
    Json required = Json::array();
    for (const Arg& a : args) {
        properties[a.name] = argSchema(a);
        if (a.required) {
            required.push_back(a.name);
        }
    }
    Json s{{"$schema", "http://json-schema.org/draft-07/schema#"},
           {"type", "object"},
           {"properties", properties},
           {"additionalProperties", false}};
    if (!required.empty()) {
        s["required"] = required;
    }
    if (!oneOf.empty()) {
        Json alternatives = Json::array();
        for (const std::string& alternative : oneOf) {
            alternatives.push_back(Json{{"required", Json::array({alternative})}});
        }
        s["oneOf"] = alternatives;
    }
    return s;
}

const std::vector<CommandInfo>& catalog() {
    static const std::vector<CommandInfo> infos = [] {
        std::vector<CommandInfo> v;
        for (const Entry& e : registry()) {
            v.push_back(e.info);
        }
        return v;
    }();
    return infos;
}

const CommandInfo* findCommand(std::string_view name) {
    const auto& infos = catalog();
    const auto it = std::find_if(infos.begin(), infos.end(),
                                 [&](const CommandInfo& c) { return c.name == name; });
    return it == infos.end() ? nullptr : &*it;
}

Json describe(const CommandInfo& command) {
    return Json{{"name", command.name},
                {"kind", toString(command.kind)},
                {"label", command.label},
                {"help", command.help},
                {"schema", command.schema()}};
}

Json catalogJson() {
    Json commands = Json::array();
    for (const CommandInfo& c : catalog()) {
        commands.push_back(describe(c));
    }
    return Json{{"commands_version", kCommandsVersion}, {"commands", commands}};
}

void checkArgs(const CommandInfo& command, const Json& args) {
    if (args.is_null()) {
        checkArgs(command, Json::object());
        return;
    }
    if (!args.is_object()) {
        refuse(command, "", fmt::format("the arguments of {} must be a JSON object", command.name));
    }
    for (const auto& [key, value] : args.items()) {
        const auto it = std::find_if(command.args.begin(), command.args.end(),
                                     [&](const Arg& a) { return a.name == key; });
        if (it == command.args.end()) {
            std::string known;
            for (const Arg& a : command.args) {
                known += known.empty() ? a.name : ", " + a.name;
            }
            refuse(command, "/" + key,
                   fmt::format("{} has no argument '{}'{}", command.name, key,
                               known.empty() ? std::string(" (it takes none)")
                                             : fmt::format(" (it takes {})", known)));
        }
        if (!hasType(value, it->type)) {
            refuse(command, "/" + key, fmt::format("{} must be {}", key, typeName(it->type)));
        }
        if (!it->choices.empty() && std::find(it->choices.begin(), it->choices.end(),
                                              value.get<std::string>()) == it->choices.end()) {
            std::string allowed;
            for (const std::string& c : it->choices) {
                allowed += allowed.empty() ? c : ", " + c;
            }
            refuse(command, "/" + key,
                   fmt::format("{} must be one of {}, not '{}'", key, allowed,
                               value.get<std::string>()));
        }
    }
    for (const Arg& a : command.args) {
        if (a.required && !args.contains(a.name)) {
            refuse(command, "/" + a.name, fmt::format("{} needs {}", command.name, a.name));
        }
    }
    if (!command.oneOf.empty()) {
        const auto given = std::count_if(command.oneOf.begin(), command.oneOf.end(),
                                         [&](const std::string& n) { return args.contains(n); });
        if (given != 1) {
            std::string names;
            for (const std::string& n : command.oneOf) {
                names += names.empty() ? n : " or " + n;
            }
            refuse(command, "", fmt::format("{} needs exactly one of {}", command.name, names));
        }
    }
}

Json query(const Document& doc, std::string_view name, const Json& args) {
    const Entry* e = findEntry(name);
    if (!e) {
        throw CommandError(ErrorCode::InvalidArgument, std::string(name), "",
                           fmt::format("no command '{}' (list them with 'commands')", name));
    }
    if (e->info.kind != Kind::Query) {
        throw CommandError(ErrorCode::InvalidArgument, e->info.name, "",
                           fmt::format("{} is not a query", e->info.name));
    }
    const Json given = args.is_null() ? Json::object() : args;
    checkArgs(e->info, given);
    return e->query(doc, given);
}

Json run(Document& doc, std::string_view name, const Json& args) {
    const CommandInfo* info = findCommand(name);
    if (!info) {
        throw CommandError(ErrorCode::InvalidArgument, std::string(name), "",
                           fmt::format("no command '{}' (list them with 'commands')", name));
    }
    switch (info->kind) {
    case Kind::Query:
        return query(doc, name, args);
    case Kind::ProjectEdit:
    case Kind::DocumentAction:
    case Kind::LibraryCommand:
        break;
    }
    throw CommandError(ErrorCode::Unsupported, info->name, "",
                       fmt::format("{} commands cannot run yet", toString(info->kind)));
}

Json errorJson(const std::exception& error, std::string_view command, int index) {
    Json e{{"message", error.what()}};
    if (const auto* c = dynamic_cast<const CommandError*>(&error)) {
        e["code"] = codeName(c->code());
        e["command"] = c->command();
        if (!c->path().empty()) {
            e["path"] = c->path();
        }
    } else if (const auto* o = dynamic_cast<const Error*>(&error)) {
        e["code"] = codeName(o->code());
    } else {
        e["code"] = "Internal";
    }
    if (!command.empty() && !e.contains("command")) {
        e["command"] = command;
    }
    if (index >= 0) {
        e["index"] = index;
    }
    return e;
}

} // namespace ocam::document::commands
