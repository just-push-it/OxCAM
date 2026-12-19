// SPDX-FileCopyrightText: OxCAM contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include "ocam/tooling/Tool.hpp"

#include <ocam/foundation/Json.hpp>
#include <ocam/foundation/Units.hpp>

#include <filesystem>
#include <optional>
#include <string>
#include <vector>

namespace ocam::tooling {

/// What a tool list asks of its tool numbers. A project's tools each have their own number, 1 or
/// more: the program calls them by it. A library file's tools may have none (0) or share one:
/// they get theirs in the project that uses them (DL-0110).
enum class ToolNumbers { Required, Optional };

/// A folder path as libraries keep it: its names trimmed and joined by '/', empty names dropped.
/// "" is the library's top level.
std::string normalizedFolder(std::string_view path);
/// The folder `path` is in: "Drills" for "Drills/Carbide", "" for "Drills".
std::string parentFolder(std::string_view path);
/// The last name of `path`: "Carbide" for "Drills/Carbide".
std::string folderName(std::string_view path);
/// True when `path` is `folder` or a folder below it. Every path is in "".
bool isInFolder(std::string_view path, std::string_view folder);

/// A named collection of tools and holders: either a user library file (*.ocamtools) or the
/// snapshot of tools embedded in a project.
struct ToolLibrary {
    Uuid id = Uuid::generate();
    std::string name;
    std::vector<Tool> tools;
    std::vector<Holder> holders;
    /// The folders its tools are organized in (Tool::folder), empty ones too: normalized paths,
    /// sorted, each one's parents before it.
    std::vector<std::string> folders;

    /// Adds the folder `path` and its parents, when they are not there. Returns its normalized
    /// path.
    std::string addFolder(std::string_view path);
    /// Moves the folder `from`, its folders and their tools to `to` (a rename, or a move into
    /// another folder). Throws Error(InvalidArgument) when `from` is not a folder, `to` is empty,
    /// inside `from` or a folder already.
    void moveFolder(std::string_view from, std::string_view to);
    /// Removes the folder `path` and the folders in it. Their tools stay, in the folder `path`
    /// was in.
    void removeFolder(std::string_view path);
    /// Adds the folders that tools are in and `folders` lacks, and puts `folders` in order.
    void normalizeFolders();

    const Tool* findTool(const Uuid& toolId) const;
    Tool* findTool(const Uuid& toolId);
    const Tool* findToolByNumber(int number) const;
    const Holder* findHolder(const Uuid& holderId) const;

    /// Smallest positive tool number not yet used.
    int nextFreeNumber() const;

    /// Library-level problems: invalid tools or holders, duplicate ids, references to missing
    /// holders and, with ToolNumbers::Required, tools without a number of their own. Empty =
    /// valid.
    std::vector<std::string> validate(ToolNumbers numbers = ToolNumbers::Required) const;

    bool operator==(const ToolLibrary&) const = default;
};

/// Which tools a tool list shows. Empty fields match every tool.
struct ToolFilter {
    /// Case-insensitive: part of the name, vendor, part number or insert part number, or the
    /// tool number ("12" or "T12").
    std::string text;
    std::optional<ToolFamily> family;
    std::optional<ToolType> type;
    double minDiameter = 0.0; ///< [mm]; 0 = no lower limit.
    double maxDiameter = 0.0; ///< [mm]; 0 = no upper limit.
    /// The tools of this folder and of the folders in it; not set = every folder's.
    std::optional<std::string> folder;

    /// True when no field narrows the list.
    bool empty() const noexcept;
    /// True when `tool` passes every set field. With a diameter limit, tools without a
    /// diameter (turning inserts) do not.
    bool matches(const Tool& tool) const;
};

/// Which holders a holder list shows. An empty text matches every holder.
struct HolderFilter {
    /// Case-insensitive: part of the name, vendor, part number, comment or ISO designation.
    std::string text;

    /// True when the text narrows the list.
    bool empty() const noexcept;
    bool matches(const Holder& holder) const;
};

/// A coolant setting in files (tool libraries, projects, machines; DL-0116): a name for none or
/// one ("off", "flood"), an array of names for two or more, in basicCoolants() order.
Json coolantJson(CoolantSet coolant);
/// coolantJson()'s form; also takes a "+"-joined string (parseCoolantSet). nullopt for anything
/// else (an unknown name, "off" in an array, an empty array).
std::optional<CoolantSet> coolantFromJson(const Json& j);

/// File format identity: "oxcam.toollib", current version. Version 6 added the coolants of
/// DL-0116 and presets with a set of them.
inline constexpr int kToolLibraryVersion = 7;
const FormatSpec& toolLibraryFormat();

/// The JSON Schema for tool library documents (schemas/toollib.v7.schema.json).
const SchemaValidator& toolLibrarySchema();

/// Serializes with lengths in `fileUnit`, angles in degrees, surface speed in m/min (mm files)
/// or ft/min (inch files).
Json toJson(const ToolLibrary& library, LengthUnit fileUnit = LengthUnit::Millimeter);

/// Migrates, validates against the schema and converts. Throws ocam::Error (Parse/Unsupported).
ToolLibrary toolLibraryFromJson(Json doc, std::string_view sourceName = "tool library");
/// The same for what a command is given in the file's form: read as it is, without the
/// migrations of older files that fill a value left out from another (ADR-0004).
ToolLibrary toolLibraryFromForm(Json doc, std::string_view sourceName);

ToolLibrary loadToolLibrary(const std::filesystem::path& path);
void saveToolLibrary(const ToolLibrary& library, const std::filesystem::path& path,
                     LengthUnit fileUnit = LengthUnit::Millimeter);

} // namespace ocam::tooling
