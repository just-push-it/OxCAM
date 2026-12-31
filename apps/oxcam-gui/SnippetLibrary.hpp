// SPDX-FileCopyrightText: OxCAM contributors
// SPDX-License-Identifier: GPL-3.0-or-later
//
// The user's snippet library (issue #247, DL-0122): G-code templates, one <id>.json file each,
// in a folder of the application data directory, like the post library. A G-code insert uses a
// copy stored in the project (Project::snippets), so projects stay portable.

#pragma once

#include <ocam/document/Project.hpp>

#include <filesystem>
#include <optional>
#include <string>
#include <vector>

namespace ocam::gui {

class SnippetLibrary {
public:
    /// The library folder (created on demand). Settings key "snippetLibraryFolder" overrides the
    /// default <app data>/snippets. A folder created here gets the example snippets.
    static std::filesystem::path folder();

    /// Every snippet file in the folder that loads, by name. Files that do not load are reported
    /// in `problems` (one sentence each) and skipped.
    static std::vector<document::Snippet> load(std::vector<std::string>* problems = nullptr);

    /// The library's snippet `id`, if the folder has one that loads.
    static std::optional<document::Snippet> find(const std::string& id);

    /// Writes `snippet` (stamped with the current time) to the folder as <id>.json. Throws
    /// ocam::Error when it cannot.
    static void save(document::Snippet snippet);
    static void remove(const std::string& id);

    /// The time now, as a snippet's `modified` ("2026-12-14T09:30:00Z").
    static std::string now();
};

} // namespace ocam::gui
