// SPDX-FileCopyrightText: OxCAM contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#include "ocam/document/Commands.hpp"

#include "Edits.hpp"
#include "Queries.hpp"
#include "ocam/document/ProjectLock.hpp"

#include <ocam/foundation/Cancel.hpp>
#include <ocam/foundation/Progress.hpp>
#include <ocam/strategies/Common.hpp>

#include <fmt/format.h>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <filesystem>
#include <functional>
#include <limits>
#include <map>

namespace ocam::document::commands {

namespace {

using QueryFn = std::function<Json(const Document&, const Json&)>;
using EditFn = std::function<Json(Document&, const Json&)>;

struct Entry {
    CommandInfo info;
    QueryFn query;
    EditFn edit; ///< Project edits and document actions.
};

Arg arg(std::string name, ArgType type, bool required, std::string help,
        std::vector<std::string> choices = {}) {
    return Arg{std::move(name), type, required, std::move(help), std::move(choices)};
}

const std::vector<std::string> kFaceKinds{"plane", "cylinder", "cone", "sphere", "surface"};
const std::vector<std::string> kEdgeKinds{"line", "circle", "curve"};
const std::vector<std::string> kSides{"default", "inside", "outside"};

void addEdit(std::vector<Entry>& r, std::string name, std::string label, std::string help,
             std::vector<Arg> args, EditFn fn, std::vector<std::string> oneOf = {}) {
    r.push_back({{std::move(name), std::move(label), std::move(help), Kind::ProjectEdit,
                  std::move(args), std::move(oneOf)},
                 {},
                 std::move(fn)});
}

// The arguments operation.add and operation.set share.
std::vector<Arg> operationArgs() {
    return {
        arg("name", ArgType::String, false, "Its name."),
        arg("comment", ArgType::String, false, "A comment (written to the NC program)."),
        arg("enabled", ArgType::Boolean, false, "Whether it is generated and posted."),
        arg("tool", ArgType::String, false,
            "The tool: id, unique name, T<number> or \"T<number> <name>\"; \"\" for none. A new "
            "tool brings its first cutting preset."),
        arg("preset", ArgType::String, false,
            "The tool's cutting preset: id or unique name; \"\" for none."),
        arg("parameters", ArgType::Object, false,
            "Strategy parameters as {key: value}, in the units the editor shows (mm, degrees, "
            "m/min, mm/min); null unsets one (its default applies). Each is checked against "
            "the strategy's definition: see parameters_by_type in describe_command."),
        arg("preset_overrides", ArgType::Object, false,
            "Values of this operation in place of its preset's, as operation.get names them "
            "(surface_speed_m_min, feed_per_tooth_mm, axial_depth_mm, radial_depth_mm, "
            "plunge_feed_mm_min, ramp_feed_mm_min, lead_feed_mm_min, ...); null removes one."),
        arg("heights", ArgType::Object, false,
            "{clearance|retract|feed|top|bottom: {from, offset, shape}}: from is stock_top, "
            "stock_bottom, part_top, part_bottom, geometry, origin, clearance, retract, "
            "top_height, picked, hole_top or hole_bottom; offset in mm; shape a geometry id for "
            "picked. null puts a height back to the operation's default."),
        arg("start_point", ArgType::String, false,
            "A vertex or edge id where the cut starts; \"\" for none."),
        arg("tool_orientation", ArgType::Object, false,
            "{origin, x_axis, z_axis, work_offset}: a tool axis of its own; {} for the setup's."),
    };
}

std::vector<Arg> geometryArgs() {
    return {
        arg("set", ArgType::StringList, false,
            "Geometry ids to select, in place of what is selected. A hole id (h) selects its "
            "first wall face, as a click does."),
        arg("add", ArgType::StringList, false, "Geometry ids to add to the selection."),
        arg("remove", ArgType::StringList, false, "Geometry ids to take out of the selection."),
        arg("clear", ArgType::Boolean, false, "Clear the selection first."),
        arg("same_size_as", ArgType::String, false,
            "A hole (or a wall face of one): add every hole of its size the tool can enter "
            "along the operation's tool axis, as the GUI's Select same size does."),
        arg("same_z", ArgType::Boolean, false, "With same_size_as: only holes at its height."),
        arg("side", ArgType::String, false,
            "Which side of the selected geometry the tool cuts (contours).", kSides),
    };
}

std::vector<std::string> toolTypes() {
    std::vector<std::string> v;
    for (const tooling::ToolType t : tooling::allToolTypes()) {
        v.emplace_back(tooling::toString(t));
    }
    return v;
}

std::vector<Arg> with(std::vector<Arg> front, const std::vector<Arg>& more) {
    front.insert(front.end(), more.begin(), more.end());
    return front;
}

void addEdits(std::vector<Entry>& r) {
    namespace e = edits;
    addEdit(r, "project.set", "Edit project", "Sets the project's name, display unit or notes.",
            {arg("name", ArgType::String, false, "The project's name."),
             arg("display_unit", ArgType::String, false, "The unit the GUI shows lengths in.",
                 {"mm", "in"}),
             arg("notes", ArgType::String, false, "Notes kept with the project.")},
            e::projectSet);
    addEdit(r, "model.import", "Import model",
            "Imports a STEP (or other CAD) file into the project and returns the model with its "
            "ref and revision, for geometry ids.",
            {arg("path", ArgType::String, true, "The file to import."),
             arg("name", ArgType::String, false, "Its name (default: the file's).")},
            e::modelImport);
    addEdit(r, "model.replace", "Replace model",
            "Replaces a model's file with a revised one. References picked on it are matched "
            "again (DL-0005): the result lists those that moved to a new id and those not found "
            "(broken). Ids of the old revision are refused afterwards: query again.",
            {arg("model", ArgType::String, true, "The model's id or unique name."),
             arg("path", ArgType::String, true, "The revised file.")},
            e::modelReplace);
    addEdit(r, "model.remove", "Remove model",
            "Removes a model and every reference to it (setup parts, fixtures, stock, operation "
            "geometry, heights and start points picked on it).",
            {arg("model", ArgType::String, true, "The model's id or unique name.")},
            e::modelRemove);
    addEdit(r, "model.set", "Edit model",
            "Renames a model or moves it in the project frame: its placement (origin and axes, "
            "mm; axes not unit or square to each other are made so).",
            {arg("model", ArgType::String, true, "The model's id or unique name."),
             arg("name", ArgType::String, false, "Its name."),
             arg("origin", ArgType::Point, false, "Where the model's origin goes."),
             arg("x_axis", ArgType::Point, false, "The direction of the model's X axis."),
             arg("z_axis", ArgType::Point, false, "The direction of the model's Z axis.")},
            e::modelSet);

    const std::vector<Arg> setupFields{
        arg("name", ArgType::String, false, "Its name."),
        arg("model", ArgType::String, false, "The part: a model's id or unique name; \"\" none."),
        arg("machine", ArgType::String, false,
            "The machine's id (as the machines list names it); \"\" for none."),
        arg("work_offset", ArgType::Integer, false, "1 = G54, 2 = G55, ..., 7 = G54.1 P1."),
        arg("fixture_clearance", ArgType::Number, false,
            "How far toolpaths keep from fixtures [mm]."),
        arg("stock", ArgType::Object, false,
            "The stock, merged into the setup's (the project file's stock object, schemas/"
            "project.v2.schema.json): e.g. {\"shape\": \"box\", \"size\": \"offset_from_part\", "
            "\"offset_side\": 2, \"offset_top\": 1}."),
        arg("fields", ArgType::Object, false,
            "Any other fields of the setup as the project file has them (wcs, orientation, "
            "origin_from, clearance_height, ...), merged in (RFC 7386: null removes one)."),
    };
    addEdit(r, "setup.add", "Add setup",
            "Adds a setup, on the first model unless another (or \"\") is given, as the GUI's Add "
            "setup does, and returns it.",
            setupFields, e::setupAdd);
    addEdit(
        r, "setup.set", "Edit setup",
        "Sets a setup's part, machine, work offset, WCS, stock and other fields.",
        with({arg("setup", ArgType::String, true, "The setup's id or unique name.")}, setupFields),
        e::setupSet);
    addEdit(r, "setup.stock", "Edit stock",
            "Sets a setup's stock: the stock object of the project file, merged into the "
            "setup's.",
            {arg("setup", ArgType::String, true, "The setup's id or unique name."),
             arg("stock", ArgType::Object, true,
                 "e.g. {\"shape\": \"box\", \"size\": \"fixed\", \"box_size\": [100, 60, 25]}.")},
            e::setupStock);
    addEdit(r, "setup.remove", "Delete setup", "Deletes a setup and its operations.",
            {arg("setup", ArgType::String, true, "The setup's id or unique name.")},
            e::setupRemove);
    addEdit(r, "setup.duplicate", "Duplicate setup", "Copies a setup and its operations after it.",
            {arg("setup", ArgType::String, true, "The setup's id or unique name."),
             arg("name", ArgType::String, false, "The copy's name (default: \"<name> (copy)\").")},
            e::setupDuplicate);

    addEdit(r, "tool.add", "Add tool",
            "Adds a tool to the project as the GUI's New tool does: its starting sizes and a "
            "Default cutting preset, all returned. fields sets any of them.",
            {arg("type", ArgType::String, true, "The tool type.", toolTypes()),
             arg("number", ArgType::Integer, false, "Its tool number (default: the next free)."),
             arg("diameter", ArgType::Number, false, "Its diameter [mm]."),
             arg("name", ArgType::String, false, "Its name."),
             arg("fields", ArgType::Object, false,
                 "Fields of the tool as a tool library has them, merged in.")},
            e::toolAdd);
    addEdit(r, "tool.set", "Edit tool",
            "Sets a tool's fields (its tool-library form, merged in: null removes one).",
            {arg("tool", ArgType::String, true, "The tool."),
             arg("name", ArgType::String, false, "Its name."),
             arg("number", ArgType::Integer, false, "Its tool number."),
             arg("fields", ArgType::Object, false, "Fields of the tool, merged in.")},
            e::toolSet);
    addEdit(r, "tool.remove", "Delete tool",
            "Deletes a tool; operations that used it have no tool afterwards.",
            {arg("tool", ArgType::String, true, "The tool.")}, e::toolRemove);
    addEdit(r, "tool.from_library", "Add tool from library",
            "Copies a tool (and its holder) from a tool library file into the project.",
            {arg("library", ArgType::String, true, "The tool library file."),
             arg("tool", ArgType::String, true, "The tool in it: id, name or T<number>."),
             arg("number", ArgType::Integer, false, "Its number in the project.")},
            e::toolFromLibrary);
    addEdit(r, "preset.add", "Add preset",
            "Adds a cutting preset to a tool, starting from the tool's Default values, and "
            "returns the tool.",
            {arg("tool", ArgType::String, true, "The tool."),
             arg("name", ArgType::String, false, "The preset's name."),
             arg("fields", ArgType::Object, false,
                 "Fields of the preset as a tool library has them (surface_speed m/min, "
                 "feed_per_tooth mm, ...), merged in.")},
            e::presetAdd);
    addEdit(r, "preset.set", "Edit preset", "Sets fields of a tool's cutting preset.",
            {arg("tool", ArgType::String, true, "The tool."),
             arg("preset", ArgType::String, true, "The preset's id or unique name."),
             arg("name", ArgType::String, false, "Its name."),
             arg("fields", ArgType::Object, false, "Fields of the preset, merged in.")},
            e::presetSet);

    addEdit(
        r, "operation.add", "Add operation",
        "Adds an operation at the end of a setup, as the GUI's Add operation does (the first "
        "suitable tool and its first preset, measured heights) with the values given, and "
        "returns it with every value it uses.",
        with(with({arg("setup", ArgType::String, true, "The setup's id or unique name."),
                   arg("type", ArgType::String, true, "The strategy (see parameters_by_type).")},
                  operationArgs()),
             {arg("geometry", ArgType::Object, false,
                  "Its geometry, as operation.geometry takes it: {set, add, same_size_as, "
                  "same_z, side}.")}),
        e::operationAdd);
    addEdit(
        r, "operation.set", "Edit operation",
        "Sets an operation's name, tool, preset, parameters, overrides, heights and more.",
        with(with({arg("operation", ArgType::String, true, "The operation's id or unique name."),
                   arg("type", ArgType::String, false, "Change its strategy.")},
                  operationArgs()),
             {arg("fields", ArgType::Object, false,
                  "Fields of the operation as the project file has them (internal units: "
                  "mm, mm/s, radians where the file has them; geometry as shape "
                  "references), merged in first (RFC 7386: null removes one). The other "
                  "arguments apply after it.")}),
        e::operationSet);
    addEdit(r, "operation.geometry", "Select geometry",
            "Selects an operation's geometry by ids from model.faces, model.edges and "
            "model.holes.",
            with({arg("operation", ArgType::String, true, "The operation's id or unique name.")},
                 geometryArgs()),
            e::operationGeometry);
    addEdit(r, "operation.move", "Move operation",
            "Moves an operation in front of position index (from 0, counted before the move; "
            "past the end appends), in its setup or another.",
            {arg("operation", ArgType::String, true, "The operation's id or unique name."),
             arg("index", ArgType::Integer, true, "Its new place."),
             arg("setup", ArgType::String, false, "Another setup to move it to.")},
            e::operationMove);
    addEdit(r, "operation.duplicate", "Duplicate operation", "Copies an operation after it.",
            {arg("operation", ArgType::String, true, "The operation's id or unique name."),
             arg("name", ArgType::String, false, "The copy's name (default: \"<name> (copy)\").")},
            e::operationDuplicate);
    addEdit(r, "operation.remove", "Delete operation", "Deletes an operation.",
            {arg("operation", ArgType::String, true, "The operation's id or unique name.")},
            e::operationRemove);
}

void addActions(std::vector<Entry>& r) {
    auto action = [&](std::string name, std::string label, std::string help,
                      std::vector<Arg> args) {
        r.push_back({{std::move(name),
                      std::move(label),
                      std::move(help),
                      Kind::DocumentAction,
                      std::move(args),
                      {}},
                     {},
                     {}});
    };
    action("project.new", "New project",
           "A new project, with a STEP file imported when given. Nothing is written until saved.",
           {arg("name", ArgType::String, false, "The project's name."),
            arg("model", ArgType::String, false, "A STEP file to import.")});
    action("undo", "Undo", "Undoes the last change; returns what it undid.", {});
    action("redo", "Redo", "Redoes the change last undone.", {});
    const Arg ignoreLock = arg("ignore_lock", ArgType::Boolean, false,
                               "Write even though another OxCAM holds the file's lock (one that "
                               "crashed on another computer). Default false.");
    action("save", "Save",
           "Saves the project to its file (or to path). Refused while another OxCAM has the "
           "file open.",
           {arg("path", ArgType::String, false, "Where to save (default: its file)."), ignoreLock});
    action("save_as", "Save as",
           "Saves the project to another file, which it then is. Refused while another OxCAM "
           "has the file open.",
           {arg("path", ArgType::String, true, "Where to save."), ignoreLock});
}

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
    r.push_back({{"project.check",
                  "Check project",
                  "The project's consistency problems, and every pick (an operation's geometry, "
                  "start point or height, a setup's origin point) no face or edge of its model "
                  "matches any more, as after model.replace: where it is and the id it had.",
                  Kind::Query,
                  {},
                  {}},
                 queries::projectCheck});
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
    addEdits(r);
    addActions(r);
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
        return "an integer from -2147483648 to 2147483647";
    case ArgType::Boolean:
        return "true or false";
    case ArgType::Point:
        return "a point [x, y, z]";
    case ArgType::Object:
        return "an object";
    case ArgType::StringList:
        return "an array of strings";
    case ArgType::ObjectList:
        return "an array of objects";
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
        // As JSON Schema: 200.0 is an integer too. And one that fits an int, as the edits read
        // it.
        if (value.is_number_unsigned()) {
            return value.get<std::uint64_t>() <=
                   static_cast<std::uint64_t>(std::numeric_limits<int>::max());
        }
        if (value.is_number_integer()) {
            const std::int64_t v = value.get<std::int64_t>();
            return v >= std::numeric_limits<int>::min() && v <= std::numeric_limits<int>::max();
        }
        return value.is_number_float() && std::isfinite(value.get<double>()) &&
               std::trunc(value.get<double>()) == value.get<double>() &&
               value.get<double>() >= std::numeric_limits<int>::min() &&
               value.get<double>() <= std::numeric_limits<int>::max();
    case ArgType::Boolean:
        return value.is_boolean();
    case ArgType::Point:
        return value.is_array() && value.size() == 3 &&
               std::all_of(value.begin(), value.end(), [](const Json& v) {
                   return v.is_number() && std::isfinite(v.get<double>());
               });
    case ArgType::Object:
        return value.is_object();
    case ArgType::StringList:
        return value.is_array() &&
               std::all_of(value.begin(), value.end(), [](const Json& v) { return v.is_string(); });
    case ArgType::ObjectList:
        return value.is_array() &&
               std::all_of(value.begin(), value.end(), [](const Json& v) { return v.is_object(); });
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
        s["minimum"] = std::numeric_limits<int>::min();
        s["maximum"] = std::numeric_limits<int>::max();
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
    case ArgType::StringList:
        s["type"] = "array";
        s["items"] = Json{{"type", "string"}};
        break;
    case ArgType::ObjectList:
        s["type"] = "array";
        s["items"] = Json{{"type", "object"}};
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

namespace {

/// A strategy parameter as JSON Schema, in the units of the parameter object.
Json parameterSchema(const strategies::ParamDef& d) {
    std::string unit;
    Json s = Json::object();
    switch (d.kind) {
    case strategies::ParamKind::Boolean:
        s["type"] = "boolean";
        s["default"] = d.defaultValue != 0.0;
        break;
    case strategies::ParamKind::Choice: {
        s["type"] = "string";
        Json values = Json::array();
        for (const auto& [value, label] : d.choices) {
            values.push_back(value);
        }
        s["enum"] = values;
        s["default"] = d.defaultChoice;
        break;
    }
    case strategies::ParamKind::Integer:
        s["type"] = "integer";
        break;
    case strategies::ParamKind::Length:
        unit = "mm";
        break;
    case strategies::ParamKind::Angle:
        unit = "degrees";
        break;
    case strategies::ParamKind::Time:
        unit = "s";
        break;
    case strategies::ParamKind::SurfaceSpeed:
        unit = "m/min";
        break;
    case strategies::ParamKind::Feed:
        unit = "mm/min";
        break;
    }
    if (!s.contains("type")) {
        s["type"] = "number";
    }
    if (s["type"] == "number" || s["type"] == "integer") {
        s["minimum"] = d.min;
        s["maximum"] = d.max;
        if (d.kind == strategies::ParamKind::Integer) {
            s["default"] = std::lround(d.defaultValue);
        } else {
            s["default"] = d.defaultValue;
        }
    }
    std::string text = d.label;
    if (!unit.empty()) {
        text += " [" + unit + "]";
    }
    if (d.toolDefault) {
        text += ". Unset, it follows the tool (operation.get shows the value)";
    }
    if (!d.onlyWhen.key.empty()) {
        std::string values;
        for (const std::string& v : d.onlyWhen.values) {
            values += values.empty() ? v : " or " + v;
        }
        text += fmt::format(". Only when {} is {}", d.onlyWhen.key, values);
    }
    if (!d.help.empty()) {
        text += ". " + d.help;
    }
    s["description"] = text;
    return s;
}

/// operation.add publishes the parameters of every strategy (ADR-0010 section 1).
Json parametersByType() {
    Json types = Json::object();
    for (const strategies::StrategyInfo& info : strategies::strategies()) {
        Json properties = Json::object();
        for (const strategies::ParamDef& d : info.params) {
            properties[d.key] = parameterSchema(d);
        }
        types[info.id] = Json{
            {"label", info.label},
            {"description", info.description},
            {"parameters",
             {{"type", "object"}, {"properties", properties}, {"additionalProperties", false}}}};
    }
    return types;
}

} // namespace

Json describe(const CommandInfo& command, bool details) {
    Json d{{"name", command.name},
           {"kind", toString(command.kind)},
           {"label", command.label},
           {"help", command.help},
           {"schema", command.schema()}};
    if (details && (command.name == "operation.add" || command.name == "operation.set")) {
        static const Json types = parametersByType();
        d["parameters_by_type"] = types;
    }
    return d;
}

Json catalogJson() {
    Json commands = Json::array();
    for (const CommandInfo& c : catalog()) {
        commands.push_back(describe(c, false));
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

namespace {

const Entry& entryFor(std::string_view name) {
    const Entry* e = findEntry(name);
    if (!e) {
        throw CommandError(ErrorCode::InvalidArgument, std::string(name), "",
                           fmt::format("no command '{}' (list them with 'commands')", name));
    }
    return *e;
}

/// Runs one project edit inside the transaction a caller opened. `checkProblems`: refused when
/// it adds a consistency problem (the GUI's property panel alone passes false).
Json runEdit(Document& doc, const Entry& e, const Json& args, bool checkProblems = true) {
    const Json given = args.is_null() ? Json::object() : args;
    checkArgs(e.info, given);
    if (!checkProblems) {
        return e.edit(doc, given);
    }
    // Problems by count: a second one like one already there is a problem added too.
    std::map<std::string, int> before;
    for (const std::string& problem : doc.project().validate()) {
        ++before[problem];
    }
    Json result = e.edit(doc, given);
    // An edit may not add a consistency problem (ADR-0010 section 1).
    std::string added;
    for (const std::string& problem : doc.project().validate()) {
        if (--before[problem] < 0) {
            added += added.empty() ? problem : "; " + problem;
        }
    }
    if (!added.empty()) {
        throw CommandError(
            ErrorCode::InvalidArgument, e.info.name, "",
            fmt::format("{} would make the project inconsistent: {}", e.info.name, added));
    }
    return result;
}

std::string pathText(const std::filesystem::path& path) {
    const std::u8string text = path.u8string();
    return std::string(text.begin(), text.end());
}

std::filesystem::path pathArg(const Json& value) {
    const std::string text = value.get<std::string>();
    return std::filesystem::path(std::u8string(text.begin(), text.end()));
}

Json historyJson(const Document& doc) {
    return Json{{"can_undo", doc.canUndo()},
                {"can_redo", doc.canRedo()},
                {"undo", doc.canUndo() ? Json(doc.undoLabel()) : Json()},
                {"redo", doc.canRedo() ? Json(doc.redoLabel()) : Json()},
                {"modified", doc.isModified()}};
}

} // namespace

Json run(Document& doc, std::string_view name, const Json& args, const std::string& label) {
    const Entry& e = entryFor(name);
    switch (e.info.kind) {
    case Kind::Query:
        return query(doc, name, args);
    case Kind::ProjectEdit: {
        Json result;
        doc.transaction(label, [&] { result = runEdit(doc, e, args); });
        return result;
    }
    case Kind::DocumentAction:
        throw CommandError(ErrorCode::InvalidArgument, e.info.name, "",
                           fmt::format("{} is a document action, not an edit", e.info.name));
    case Kind::LibraryCommand:
        break;
    }
    throw CommandError(ErrorCode::Unsupported, e.info.name, "",
                       fmt::format("{} commands cannot run yet", toString(e.info.kind)));
}

Json runPanelEdit(Document& doc, std::string_view name, const Json& args) {
    const Entry& e = entryFor(name);
    if (e.info.kind != Kind::ProjectEdit) {
        throw CommandError(ErrorCode::InvalidArgument, e.info.name, "",
                           fmt::format("{} is not a project edit", e.info.name));
    }
    const PanelEditScope panel;
    Json result;
    doc.transaction({}, [&] { result = runEdit(doc, e, args, false); });
    return result;
}

Json runBatch(Document& doc, const Json& commands, const std::string& label) {
    if (!commands.is_array() || commands.empty()) {
        throw CommandError(ErrorCode::InvalidArgument, "", "",
                           "a batch is a non-empty array of {\"command\": name, \"args\": {...}}");
    }
    Json results = Json::array();
    doc.transaction(label, [&] {
        for (std::size_t i = 0; i < commands.size(); ++i) {
            const int index = static_cast<int>(i);
            const Json& item = commands[i];
            std::string name;
            try {
                if (!item.is_object() || !item.contains("command") ||
                    !item.at("command").is_string()) {
                    throw CommandError(ErrorCode::InvalidArgument, "", "",
                                       "each command of a batch is {\"command\": name, "
                                       "\"args\": {...}}");
                }
                for (const auto& [key, value] : item.items()) {
                    if (key != "command" && key != "args") {
                        throw CommandError(ErrorCode::InvalidArgument, "", "/" + key,
                                           fmt::format("a batch command has command and args, "
                                                       "not '{}'",
                                                       key));
                    }
                }
                name = item.at("command").get<std::string>();
                const Entry& e = entryFor(name);
                if (e.info.kind != Kind::ProjectEdit) {
                    throw CommandError(
                        ErrorCode::InvalidArgument, e.info.name, "",
                        fmt::format("{} cannot be part of a batch: a batch has project edits "
                                    "only{}",
                                    e.info.name,
                                    e.info.kind == Kind::DocumentAction ? " (run it after it)"
                                                                        : ""));
                }
                results.push_back(runEdit(doc, e, item.value("args", Json::object())));
            } catch (const CommandError& c) {
                throw CommandError(c.code(), c.command().empty() ? name : c.command(), c.path(),
                                   c.what(), index);
            } catch (const Error& o) {
                throw CommandError(o.code(), name, "", o.what(), index);
            }
        }
    });
    return Json{{"results", results}};
}

Json runAction(Document& doc, std::string_view name, const Json& args) {
    const Entry& e = entryFor(name);
    if (e.info.kind != Kind::DocumentAction) {
        throw CommandError(ErrorCode::InvalidArgument, e.info.name, "",
                           fmt::format("{} is not a document action", e.info.name));
    }
    const Json given = args.is_null() ? Json::object() : args;
    checkArgs(e.info, given);
    if (name == "undo" || name == "redo") {
        const bool undo = name == "undo";
        Json result = Json::object();
        if (undo ? doc.canUndo() : doc.canRedo()) {
            result[undo ? "undone" : "redone"] = undo ? doc.undoLabel() : doc.redoLabel();
            undo ? doc.undo() : doc.redo();
        } else {
            result[undo ? "undone" : "redone"] = nullptr; // nothing to undo: not an error
        }
        result.update(historyJson(doc));
        return result;
    }
    if (name == "save" || name == "save_as") {
        std::filesystem::path path;
        if (given.contains("path")) {
            path = pathArg(given.at("path"));
        } else if (doc.path()) {
            path = *doc.path();
        } else {
            throw CommandError(ErrorCode::InvalidArgument, e.info.name, "/path",
                               "the project has no file yet: give path");
        }
        // Not behind the back of an OxCAM window that has it open (ADR-0010 section 3).
        try {
            checkLockForWrite(path, given.value("ignore_lock", false));
        } catch (const CommandError&) {
            throw;
        } catch (const Error& held) {
            throw CommandError(held.code(), e.info.name, given.contains("path") ? "/path" : "",
                               held.what());
        }
        doc.save(path);
        Json result{{"saved", pathText(path)}};
        result.update(historyJson(doc));
        return result;
    }
    throw CommandError(ErrorCode::InvalidArgument, e.info.name, "",
                       fmt::format("{} makes a new document: newProject", e.info.name));
}

Document newProject(const Json& args) {
    const CommandInfo& info = entryFor("project.new").info;
    const Json given = args.is_null() ? Json::object() : args;
    checkArgs(info, given);
    Project project;
    if (given.contains("name")) {
        project.name = given.at("name").get<std::string>();
    }
    Document doc(std::move(project));
    if (given.contains("model")) {
        try {
            (void)run(doc, "model.import", Json{{"path", given.at("model")}});
        } catch (const CommandError& c) {
            throw CommandError(c.code(), info.name, c.path() == "/path" ? "/model" : c.path(),
                               c.what());
        }
    }
    return doc;
}

Json errorJson(const std::exception& error, std::string_view command, int index) {
    Json e{{"message", error.what()}};
    if (const auto* c = dynamic_cast<const CommandError*>(&error)) {
        e["code"] = codeName(c->code());
        if (!c->command().empty()) {
            e["command"] = c->command();
        }
        if (!c->path().empty()) {
            e["path"] = c->path();
        }
        if (index < 0) {
            index = c->index();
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
