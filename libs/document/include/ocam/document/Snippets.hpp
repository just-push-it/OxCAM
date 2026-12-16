// SPDX-FileCopyrightText: OxCAM contributors
// SPDX-License-Identifier: GPL-3.0-or-later
//
// NC inserts and their snippets (issue #247, DL-0122). An NC insert is an operation of type
// kNcInsertType that puts something into the program between two operations: an optional stop,
// a program stop, a dwell, a comment, raw G-code, or a snippet from the user's snippet library
// with its placeholders filled in. Its fields are in Operation::parameters:
//
//   kind     "optional_stop", "stop", "dwell", "comment", "raw" or "snippet" (a ParamDef)
//   seconds  a dwell's time [s] (a ParamDef)
//   message  a stop's message, a comment's text
//   text     raw G-code, one block per line
//   snippet  the id of a snippet in Project::snippets
//   values   {placeholder key: value as typed} of the snippet's parameters
//
// Snippets live in a folder of files (one JSON file per snippet, "<id>.json") and are copied into
// the project when an insert uses one, as posts are.

#pragma once

#include "ocam/document/Project.hpp"

#include <ocam/foundation/Json.hpp>

#include <filesystem>
#include <string>
#include <string_view>
#include <vector>

namespace ocam::document {

// -- Inserts -------------------------------------------------------------------------------------

enum class InsertKind { OptionalStop, Stop, Dwell, Comment, Raw, Snippet };

std::string_view toString(InsertKind kind) noexcept;
std::optional<InsertKind> parseInsertKind(std::string_view text) noexcept;

/// What an insert puts into the program.
struct ResolvedInsert {
    InsertKind kind = InsertKind::OptionalStop;
    std::string message; ///< A stop's message (may be empty), a comment's text.
    double seconds = 0.0;
    /// Raw code and snippets: the G-code written, its placeholders filled in, lines separated by
    /// '\n' (no '\r', no trailing empty line).
    std::string text;
};

/// The insert's fields as the program gets them. Throws Error(InvalidArgument) with a
/// user-facing message when they cannot be posted: a dwell of no time, no raw text, a snippet the
/// project does not have, a number placeholder whose value is not a number.
ResolvedInsert resolveInsert(const Project& project, const Operation& op);

/// What the project tree shows of an insert: "M01", "M00: Check the part", "Dwell 2 s", the
/// comment, the first line of its raw text, the snippet's name.
std::string insertSummary(const Project& project, const Operation& op);

// -- Snippets ------------------------------------------------------------------------------------

/// The `{key}` placeholders in a snippet's text, in order of first appearance, each once.
std::vector<std::string> placeholdersIn(std::string_view text);

/// The text with each placeholder of a parameter replaced by its value in `values` ({key: text}),
/// else its default. Braces that are not a parameter's placeholder stay as they are; a parameter's
/// key in braces is always its placeholder, a macro's `#{key}` included. Throws
/// Error(InvalidArgument) for a number parameter whose value is not a number, a parameter with
/// no value, or a value with a parenthesis or a line break where the placeholder is in a comment.
std::string fillSnippet(const Snippet& snippet, const Json& values);

/// What is wrong with a snippet (empty: nothing): its id, name, parameter keys.
std::string snippetProblem(const Snippet& snippet);

/// The project file's form of a snippet.
Json toJson(const Snippet& snippet);
/// From the project's or a library file's form; throws Error(Parse) naming `source`.
Snippet snippetFromJson(const Json& json, std::string_view source);

/// A snippet library file's form: toJson with its format and version.
inline constexpr int kSnippetFileVersion = 1;
Json snippetFileJson(const Snippet& snippet);

/// The snippets of a library folder ("<id>.json" files; the id is the file name), by name.
/// Files that do not read, and a folder that cannot be listed, are said in `problems`; such files
/// are left out.
std::vector<Snippet> loadSnippetFolder(const std::filesystem::path& folder,
                                       std::vector<std::string>* problems = nullptr);
/// Writes `<folder>/<id>.json`. Throws Error(InvalidArgument) for a snippet with a problem.
void saveSnippetFile(const std::filesystem::path& folder, const Snippet& snippet);
/// Deletes `<folder>/<id>.json` (nothing when it is not there). Throws Error(Io) when it cannot.
void removeSnippetFile(const std::filesystem::path& folder, std::string_view id);

/// The example snippets OxCAM ships (data/snippets), for a new library.
std::vector<Snippet> exampleSnippets();

/// An id for a snippet named `name` that none of `taken` has: the name in lower case with
/// '-' between words, numbered when needed ("pallet-change-2").
std::string snippetIdFor(std::string_view name, const std::vector<Snippet>& taken);

/// Whether the library's copy of a snippet is newer than the project's: different, and saved
/// later or in the same second (the project's copy only changes by copying the library's).
bool libraryIsNewer(const Snippet& library, const Snippet& inProject);

} // namespace ocam::document
