// SPDX-FileCopyrightText: OxCAM contributors
// SPDX-License-Identifier: GPL-3.0-or-later
//
// The folder with the user's libraries (posts, machines, workholding, tools, ...), and on Windows
// the settings too (docs/design-log/0147-user-folder-on-windows.md). oxcam-gui, oxcam-cli and its
// MCP server find it here. On Windows it is in the user's profile, because Windows gives a program
// from the Microsoft Store private copies of new %APPDATA% folders and of the registry, and deletes
// them with the program.

#pragma once

#include <array>
#include <filesystem>
#include <optional>
#include <string_view>

namespace ocam {

/// The file that says a folder is OxCAM's user folder. A folder without it and without
/// kUserFolderSettings is somebody else's (a copy of the source code, projects), whatever it is
/// called, and OxCAM leaves it alone.
inline constexpr std::string_view kUserFolderMarker = "oxcam-user-folder.txt";
/// What it says.
inline constexpr std::string_view kUserFolderMarkerText =
    "OxCAM keeps your settings and libraries in this folder.\n";
/// The settings, which every user folder has from the start: they tell it is OxCAM's when the user
/// deleted the marker.
inline constexpr std::string_view kUserFolderSettings = "OxCAM.ini";

/// Where the user folder may be in a Windows profile: "OxCAM", else, when that is somebody else's,
/// "OxCAM files\OxCAM". The last part is the same because Qt names the settings file by it.
std::array<std::filesystem::path, 2> userFolderPlaces(const std::filesystem::path& profile);

/// The first of userFolderPlaces(profile) that is OxCAM's: with the marker, else with the settings.
std::optional<std::filesystem::path> findUserFolder(const std::filesystem::path& profile);

/// The user's profile folder (%USERPROFILE%, or $HOME). Empty when there is none.
std::filesystem::path userProfile();

/// The user's library folder. Windows: findUserFolder(), or before oxcam-gui has made it
/// %APPDATA%\OxCAM\OxCAM, where the libraries still are. macOS: ~/Library/Application Support/
/// OxCAM/OxCAM. Else $XDG_DATA_HOME/OxCAM/OxCAM, by default ~/.local/share/OxCAM/OxCAM. It is not
/// created. Empty when the user has no such folder.
std::filesystem::path userFolder();

} // namespace ocam
