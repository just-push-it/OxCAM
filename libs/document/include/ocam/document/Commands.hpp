// SPDX-FileCopyrightText: OxCAM contributors
// SPDX-License-Identifier: GPL-3.0-or-later
//
// The command layer (ADR-0010): every query and edit an agent, the CLI, the Python bindings or
// the GUI can run, by name, with JSON arguments described by a JSON Schema and a JSON result.
// Each command's arguments are declared once (CommandInfo::args); its schema and its argument
// checks both come from that declaration.
//
// Phase 1 has queries only (Kind::Query); the other kinds are named so the catalog can say what
// a command is once they exist.

#pragma once

#include "ocam/document/Document.hpp"

#include <ocam/foundation/Error.hpp>
#include <ocam/foundation/Json.hpp>

#include <exception>
#include <string>
#include <string_view>
#include <vector>

namespace ocam::document::commands {

/// The version of the command catalog's interface (ADR-0010, "Schema versioning"): raised when a
/// command or argument is renamed or removed, or changes meaning.
inline constexpr int kCommandsVersion = 1;

/// What a command works on, and so how it runs (ADR-0010 section 1).
enum class Kind {
    Query,          ///< Reads a Document; changes nothing.
    ProjectEdit,    ///< Changes the Project as one undo step; can be batched.
    DocumentAction, ///< Undo, redo, save: on the Document, never batched.
    LibraryCommand, ///< On a tool library file, outside any project.
};
std::string_view toString(Kind kind) noexcept;

/// The JSON type of an argument.
enum class ArgType {
    String,
    Number,
    Integer,
    Boolean,
    Point,  ///< [x, y, z] in mm.
    Object, ///< A JSON object (another command's arguments, post options).
};

/// One argument of a command, as declared.
struct Arg {
    std::string name;
    ArgType type = ArgType::String;
    bool required = false;
    std::string help;
    std::vector<std::string> choices; ///< Strings: the values allowed; empty = any.
};

struct CommandInfo {
    std::string name;  ///< "<object>.<verb>", e.g. "model.holes".
    std::string label; ///< As shown in an undo step or a list.
    std::string help;  ///< What it does, in a sentence or two.
    Kind kind = Kind::Query;
    std::vector<Arg> args;
    /// Arguments of which exactly one must be given (e.g. setup or operation); empty = none.
    std::vector<std::string> oneOf;

    /// The arguments' JSON Schema (draft-07), generated from `args` and `oneOf`.
    Json schema() const;
};

/// A command that cannot run: a bad argument, an unknown object, a stale geometry id. Nothing
/// was changed. `path` is a JSON pointer into the command's arguments ("/setup"), or empty.
class CommandError : public Error {
public:
    CommandError(ErrorCode code, std::string command, std::string path, const std::string& message)
        : Error(code, message), command_(std::move(command)), path_(std::move(path)) {}

    const std::string& command() const noexcept { return command_; }
    const std::string& path() const noexcept { return path_; }

private:
    std::string command_;
    std::string path_;
};

/// Every command, in catalog order.
const std::vector<CommandInfo>& catalog();
/// The command of that name, or nullptr.
const CommandInfo* findCommand(std::string_view name);

/// One command for a client: {name, kind, label, help, schema}.
Json describe(const CommandInfo& command);
/// The whole catalog: {commands_version, commands: [describe(...)...]}.
Json catalogJson();

/// Checks `args` against the command's declaration: an object, every required argument there,
/// no unknown ones, each of its type and among its choices. Throws CommandError naming the
/// argument (path "/name").
void checkArgs(const CommandInfo& command, const Json& args);

/// Runs a query. Throws CommandError for an unknown command, a command that is not a query,
/// or bad arguments; other ocam::Errors (a model that does not load, ...) pass through.
Json query(const Document& doc, std::string_view name, const Json& args);

/// Runs any command by name, dispatching on its kind. Queries run read-only. Throws like
/// query(); a kind with no entry point yet is refused with Error(Unsupported).
Json run(Document& doc, std::string_view name, const Json& args);

/// The structured form of an error, for JSON output: {code, message} plus command, path and
/// index (a batch position, when >= 0) where known.
Json errorJson(const std::exception& error, std::string_view command = {}, int index = -1);

} // namespace ocam::document::commands
