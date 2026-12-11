// SPDX-FileCopyrightText: OxCAM contributors
// SPDX-License-Identifier: GPL-3.0-or-later
//
// Reading the tools of a tool library that Autodesk Fusion exported as JSON (DL-0110). The reader
// is written from the names and values in such files only (docs/ip/IP-POLICY.md, "Importing a
// user's own data"). Autodesk and Fusion are trademarks of Autodesk, Inc.; OxCAM is not
// affiliated with it.

#pragma once

#include "ocam/tooling/ToolLibrary.hpp"

#include <ocam/foundation/Json.hpp>

#include <filesystem>
#include <string>
#include <string_view>
#include <vector>

namespace ocam::tooling {

/// One of ImportedTools::notes in its parts, for a list that groups the notes and goes to the
/// tool one is about.
struct ImportNote {
    enum class Kind {
        LeftOut, ///< A tool or holder of the file that was not imported.
        Needs,   ///< An imported tool that needs a value before it can be used.
        Changed, ///< Imported, as something else than the file states it.
        Check,   ///< Imported and usable, with values the file does not give or disagrees on.
    };
    /// What the note is about. The names do not tell: a tool or a preset may have no name.
    enum class About {
        Tool,   ///< A tool or a holder of the file.
        Preset, ///< A cutting preset of a tool.
        File,   ///< The file's tools together.
    };
    Kind kind = Kind::Changed;
    About about = About::Tool;
    std::string name;   ///< The tool's or holder's name in the file; empty for About::File.
    std::string preset; ///< The cutting preset's name, for About::Preset.
    std::string text;   ///< The note without the names.
    Uuid tool;          ///< The imported tool the note is about; nil when it was left out.
};

/// The tools and holders read from one exported library.
struct ImportedTools {
    std::vector<Tool> tools;
    std::vector<Holder> holders; ///< The tools' holders, and the holders the file lists alone.
    /// What the import left out or changed and what the tools need before they can be used, one
    /// sentence each, for the user to read.
    std::vector<std::string> notes;
    /// The same notes in the same order, in their parts.
    std::vector<ImportNote> details;
};

/// Reads the tools of `doc`, a tool library exported as JSON. Every value is taken as the file
/// states it: a value the file does not give stays 0, and no speed or feed is made up (ADR-0004).
/// A tool of a type OxCAM does not have is left out, with a note. Tools and holders keep the ids
/// the file gives them, so that importing a file again finds them. Throws Error(Parse) when
/// `doc` is not such a library.
ImportedTools importFusionTools(const Json& doc, std::string_view sourceName);
/// The same for a file.
ImportedTools importFusionTools(const std::filesystem::path& path);

struct ImportCounts {
    int tools = 0;   ///< Tools added.
    int holders = 0; ///< Holders added.
    int present = 0; ///< Tools the library had already (by id): left as they are.
};

/// Adds `imported` to `library`, its tools in `folder` (made when it is not there; "" = the top
/// level). A tool whose id the library has is not added again. A holder the library has (the
/// same id and outline) is used, not added again.
ImportCounts addImported(ToolLibrary& library, ImportedTools imported, std::string_view folder);

} // namespace ocam::tooling
