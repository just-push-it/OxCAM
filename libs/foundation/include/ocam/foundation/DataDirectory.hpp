// SPDX-FileCopyrightText: OxCAM contributors
// SPDX-License-Identifier: GPL-3.0-or-later
//
// Where OxCAM's data is: the built-in posts, machines, fittings, G-code snippets and tool
// libraries, read at run time from the installed data folder (#261). Nothing in data/ is
// compiled into the programs.

#pragma once

#include <filesystem>
#include <optional>
#include <string_view>
#include <vector>

namespace ocam {

/// The places the data folder is looked for, in order, from the folder of the binary that holds
/// this code (`binaryFolder`: the program's, or the Python module's):
///   <binary>/../share/oxcam     an installed program (bin/), and a build tree's programs, which
///                               the build gives a copy of data/ there
///   <binary>/../../share/oxcam  the Python module (python/oxcam/)
///   <binary>/../Resources       a macOS app bundle (Contents/MacOS/)
std::vector<std::filesystem::path>
dataDirectoryCandidates(const std::filesystem::path& binaryFolder);

/// The first of dataDirectoryCandidates(binaryFolder) that is a folder, or nullopt.
std::optional<std::filesystem::path> findDataDirectory(const std::filesystem::path& binaryFolder);

/// The folder of the binary that holds this code.
std::filesystem::path binaryFolder();

/// The data folder (findDataDirectory of binaryFolder()), found once. Throws Error(Io) naming
/// every place looked in when there is none.
const std::filesystem::path& dataDirectory();

/// dataDirectory() / `relative` (a folder or a file in it, "posts" or "fittings/live-centre.step").
/// Throws Error(Io) naming the full path when it is not there.
std::filesystem::path dataPath(std::string_view relative);

} // namespace ocam
