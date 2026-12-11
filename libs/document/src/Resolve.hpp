// SPDX-FileCopyrightText: OxCAM contributors
// SPDX-License-Identifier: GPL-3.0-or-later
//
// How the commands find what an argument names (ADR-0010 section 1, "Objects by id or name"):
// a setup, operation, model, tool or cutting preset by its id or its unique name. A name two
// objects share is refused, asking for the id. Every refusal is a CommandError naming the
// argument.

#pragma once

#include "ocam/document/Commands.hpp"
#include "ocam/document/Project.hpp"

#include <ocam/foundation/Json.hpp>

#include <optional>
#include <string>
#include <string_view>

namespace ocam::document::commands::detail {

[[noreturn]] void refuse(std::string_view command, std::string_view path,
                         const std::string& message);

const Setup& findSetupArg(const Project& p, const Json& value, std::string_view command,
                          std::string_view path);

struct OperationIn {
    const Setup* setup = nullptr;
    const Operation* op = nullptr;
};
OperationIn findOperationArg(const Project& p, const Json& value, std::string_view command,
                             std::string_view path);

struct FolderIn {
    const Setup* setup = nullptr;
    const OperationFolder* folder = nullptr;
};
/// A folder by id or unique name; with `in`, only one of that setup.
FolderIn findFolderArg(const Project& p, const Json& value, std::string_view command,
                       std::string_view path, const Setup* in = nullptr);

/// An operation or a folder of `setup` by id or unique name (in the setup): its id, and whether
/// it is a folder. With `folder` given, only folders (true) or only operations (false).
struct ItemIn {
    Uuid id;
    bool isFolder = false;
    std::string name;
};
ItemIn findItemArg(const Setup& setup, const Json& value, std::string_view command,
                   std::string_view path, std::optional<bool> folder = std::nullopt);

const ModelEntry& findModelArg(const Project& p, const Json& value, std::string_view command,
                               std::string_view path);

/// A project tool by id, unique name, "T<number>" (its tool number) or "T<number> <name>".
const tooling::Tool& findToolArg(const Project& p, const Json& value, std::string_view command,
                                 std::string_view path);

/// A cutting preset of `tool` by id or unique name.
const tooling::CuttingPreset& findPresetArg(const tooling::Tool& tool, const Json& value,
                                            std::string_view command, std::string_view path);

/// A machine's coolants as the commands show them (DL-0116): its basic coolants, its groups and
/// its options, each with the value an operation's preset_overrides take and its name.
Json machineCoolantJson(const machine::Machine& machine);

} // namespace ocam::document::commands::detail
