// SPDX-FileCopyrightText: OxCAM contributors
// SPDX-License-Identifier: GPL-3.0-or-later
//
// The user's setup sheet generators: JavaScript files (*.js) in a folder of the application
// data directory, next to the built-in ones of the data folder (ADR-0012).

#pragma once

#include <ocam/post/SheetGenerator.hpp>

#include <QString>
#include <filesystem>
#include <optional>
#include <string>
#include <vector>

namespace ocam::gui {

class SetupSheetLibrary {
public:
    /// The user's folder (created on demand). Settings key "setupSheetLibraryFolder" overrides
    /// the default <app data>/setup-sheets.
    static std::filesystem::path folder();

    /// A generator the export can run: built in or the user's.
    struct Entry {
        post::SheetGenerator generator;
        std::filesystem::path file; ///< Empty for built-in generators.
        bool builtin = false;
    };
    /// The built-in generators, then the user's that load (their problems in `problems`).
    /// Cancelling `cancel` leaves out the user's generators not loaded yet.
    static std::vector<Entry> load(std::vector<std::string>* problems = nullptr,
                                   CancelToken* cancel = nullptr);

    /// One file of the user's folder, whether it loads or not.
    struct File {
        std::filesystem::path file;
        std::string source;
        std::optional<post::SheetGenerator> generator; ///< None when it does not load.
        std::string error;                             ///< Why it is not loaded.
    };
    /// Every .js file in the user's folder, by file name.
    static std::vector<File> scan();

    /// <folder>/<id>.js.
    static std::filesystem::path fileFor(const std::string& id);
    /// A free id for a copy of `id`: "<id>-copy", "<id>-copy-2", ...
    static std::string copyId(const std::string& id);
    /// A copy of `source` with its manifest's id and name changed, written to the user's folder.
    /// Throws ocam::Error when the copy does not load or cannot be written.
    static std::filesystem::path writeCopy(const std::string& source, const std::string& id,
                                           const std::string& name);

    /// The id of the generator last exported with ("" when none).
    static std::string lastUsed();
    static void setLastUsed(const std::string& id);
};

} // namespace ocam::gui
