// SPDX-FileCopyrightText: OxCAM contributors
// SPDX-License-Identifier: GPL-3.0-or-later
//
// The tool-library commands (ADR-0010 section 1): toollib.add, toollib.set and toollib.remove on
// a tool library outside any project, its tools and holders in the file's own form. Commands.cpp
// loads the *.ocamtools file, runs one and saves it back (runLibrary); toollib.new is there.

#include "Edits.hpp"
#include "Resolve.hpp"
#include "ocam/document/Commands.hpp"

#include <ocam/tooling/Tool.hpp>
#include <ocam/tooling/ToolLibrary.hpp>

#include <fmt/format.h>

#include <algorithm>
#include <optional>
#include <string>

namespace ocam::document::commands::edits {

using detail::refuse;

namespace {

Json holderForm(const tooling::Holder& holder) {
    tooling::ToolLibrary lib;
    lib.holders.push_back(holder);
    return tooling::toJson(lib).at("holders").at(0);
}

tooling::Holder holderFromForm(const Json& form, std::string_view command, std::string_view path) {
    tooling::ToolLibrary lib;
    Json doc = tooling::toJson(lib);
    doc["holders"] = Json::array({form});
    try {
        return tooling::toolLibraryFromJson(doc, "the holder").holders.at(0);
    } catch (const std::exception& e) {
        refuse(command, path, e.what());
    }
}

/// A tool of the library by id, unique name, "T<number>" or "T<number> <name>".
const tooling::Tool& findTool(const tooling::ToolLibrary& lib, const Json& value,
                              std::string_view command) {
    Project in; // the project-side lookup, on the library's tools
    in.tools = lib;
    const Uuid id = detail::findToolArg(in, value, command, "/tool").id;
    return *lib.findTool(id);
}

const tooling::Holder& findHolder(const tooling::ToolLibrary& lib, const Json& value,
                                  std::string_view command) {
    const std::string ref = value.get<std::string>();
    if (const auto id = Uuid::parse(ref)) {
        if (const tooling::Holder* h = lib.findHolder(*id)) {
            return *h;
        }
    }
    const tooling::Holder* found = nullptr;
    for (const tooling::Holder& h : lib.holders) {
        if (h.name == ref) {
            if (found) {
                refuse(command, "/holder",
                       fmt::format("several holders are named '{}': use the holder's id", ref));
            }
            found = &h;
        }
    }
    if (!found) {
        refuse(command, "/holder", fmt::format("the library has no holder '{}'", ref));
    }
    return *found;
}

std::optional<Uuid> idOf(const Json& fields, std::string_view command, std::string_view path) {
    if (!fields.contains("id")) {
        return std::nullopt;
    }
    const auto id = fields.at("id").is_string() ? Uuid::parse(fields.at("id").get<std::string>())
                                                : std::nullopt;
    if (!id) {
        refuse(command, fmt::format("{}/id", path), "id is a UUID");
    }
    return id;
}

std::string toolLabel(const tooling::Tool& tool) {
    return fmt::format("T{} {}", tool.number, tool.name);
}

} // namespace

Json toollibAdd(tooling::ToolLibrary& lib, const Json& args) {
    constexpr std::string_view command = "toollib.add";
    if (args.contains("holder")) {
        Json form = args.at("holder");
        const std::optional<Uuid> id = idOf(form, command, "/holder");
        if (id && lib.findHolder(*id)) {
            refuse(command, "/holder/id",
                   fmt::format("the library has a holder {} already", id->toString()));
        }
        if (!id) {
            form["id"] = Uuid::generate().toString();
        }
        const tooling::Holder holder = holderFromForm(form, command, "/holder");
        lib.holders.push_back(holder);
        return holderForm(holder);
    }
    if (!args.contains("type")) {
        refuse(command, "", "give the tool's type (or holder: a holder's fields)");
    }
    const auto type = tooling::parseToolType(args.at("type").get<std::string>());
    if (!type) {
        refuse(command, "/type",
               fmt::format("no tool type '{}'", args.at("type").get<std::string>()));
    }
    int number = lib.nextFreeNumber();
    if (args.contains("number")) {
        number = args.at("number").get<int>();
        if (number < 1) {
            refuse(command, "/number", "a tool number is 1 or more");
        }
        if (lib.findToolByNumber(number)) {
            refuse(command, "/number", fmt::format("the library has a T{} already", number));
        }
    }
    tooling::Tool tool =
        args.contains("diameter")
            ? tooling::makeDefaultTool(*type, number, args.at("diameter").get<double>())
            : tooling::makeDefaultTool(*type, number);
    if (args.contains("name")) {
        tool.name = checkedName(args.at("name"), command, "/name");
    }
    if (args.contains("fields")) {
        Json fields = args.at("fields");
        if (const std::optional<Uuid> id = idOf(fields, command, "/fields")) {
            if (lib.findTool(*id)) {
                refuse(command, "/fields/id",
                       fmt::format("the library has a tool {} already", id->toString()));
            }
            tool.id = *id;
            fields.erase("id");
        }
        tool = patchTool(tool, fields, command, "/fields");
    }
    if (tool.number != number && lib.findToolByNumber(tool.number)) {
        refuse(command, "/fields/number",
               fmt::format("the library has a T{} already", tool.number));
    }
    lib.tools.push_back(tool);
    return toolJson(tool);
}

Json toollibSet(tooling::ToolLibrary& lib, const Json& args) {
    constexpr std::string_view command = "toollib.set";
    if (args.contains("tool") && args.contains("holder")) {
        refuse(command, "/holder", "give a tool or a holder, not both");
    }
    if (args.contains("holder")) {
        if (args.contains("number")) {
            refuse(command, "/number", "a holder has no number");
        }
        const tooling::Holder& was = findHolder(lib, args.at("holder"), command);
        Json patch = args.value("fields", Json::object());
        if (args.contains("name")) {
            patch["name"] = checkedName(args.at("name"), command, "/name");
        }
        if (patch.contains("id")) {
            refuse(command, "/fields/id", "id cannot be changed");
        }
        Json form = holderForm(was);
        form.merge_patch(patch);
        const tooling::Holder next = holderFromForm(form, command, "/fields");
        const Uuid id = was.id;
        for (tooling::Holder& h : lib.holders) {
            if (h.id == id) {
                h = next;
            }
        }
        return holderForm(next);
    }
    if (args.contains("tool")) {
        const tooling::Tool& was = findTool(lib, args.at("tool"), command);
        Json patch = args.value("fields", Json::object());
        if (args.contains("name")) {
            patch["name"] = checkedName(args.at("name"), command, "/name");
        }
        if (args.contains("number")) {
            patch["number"] = args.at("number");
        }
        const tooling::Tool next = patchTool(was, patch, command, "/fields");
        if (next.number != was.number) {
            if (const tooling::Tool* other = lib.findToolByNumber(next.number)) {
                refuse(command, args.contains("number") ? "/number" : "/fields/number",
                       fmt::format("the library has a T{} already ({})", next.number,
                                   toolLabel(*other)));
            }
        }
        const Uuid id = was.id;
        for (tooling::Tool& t : lib.tools) {
            if (t.id == id) {
                t = next;
            }
        }
        return toolJson(next);
    }
    // The library itself: its name.
    for (const char* other : {"number", "fields"}) {
        if (args.contains(other)) {
            refuse(command, fmt::format("/{}", other),
                   fmt::format("{} is of a tool or holder: give tool or holder", other));
        }
    }
    if (!args.contains("name")) {
        refuse(command, "", "give tool or holder, or the library's new name");
    }
    lib.name = checkedName(args.at("name"), command, "/name");
    return Json{{"name", lib.name}};
}

Json toollibRemove(tooling::ToolLibrary& lib, const Json& args) {
    constexpr std::string_view command = "toollib.remove";
    if (args.contains("tool") == args.contains("holder")) {
        refuse(command, "", "give a tool or a holder");
    }
    if (args.contains("holder")) {
        const tooling::Holder& holder = findHolder(lib, args.at("holder"), command);
        const Uuid id = holder.id;
        const std::string name = holder.name;
        std::string users;
        for (const tooling::Tool& t : lib.tools) {
            if (t.holderId == id) {
                users += (users.empty() ? "" : ", ") + toolLabel(t);
            }
        }
        if (!users.empty()) {
            refuse(command, "/holder",
                   fmt::format("holder '{}' is used by {}: give them another first", name, users));
        }
        std::erase_if(lib.holders, [&](const tooling::Holder& h) { return h.id == id; });
        return Json{{"removed", name}};
    }
    const tooling::Tool& tool = findTool(lib, args.at("tool"), command);
    const Uuid id = tool.id;
    const std::string name = toolLabel(tool);
    std::erase_if(lib.tools, [&](const tooling::Tool& t) { return t.id == id; });
    return Json{{"removed", name}};
}

} // namespace ocam::document::commands::edits
