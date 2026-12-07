// SPDX-FileCopyrightText: OxCAM contributors
// SPDX-License-Identifier: GPL-3.0-or-later
//
// The command layer (ADR-0010): every query and edit an agent, the CLI, the Python bindings or
// the GUI can run, by name, with JSON arguments described by a JSON Schema and a JSON result.
// Each command's arguments are declared once (CommandInfo::args); its schema and its argument
// checks both come from that declaration.
//
// Queries read a Document; project edits change it as one undo step (run, runBatch); document
// actions (undo, redo, save) move along or mark its history (runAction); tool-library commands
// edit a tool library file, outside any project (runLibrary).

#pragma once

#include "ocam/document/Document.hpp"

#include <ocam/foundation/Error.hpp>
#include <ocam/foundation/Json.hpp>

#include <exception>
#include <filesystem>
#include <functional>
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
    Point,      ///< [x, y, z] in mm.
    Object,     ///< A JSON object (another command's arguments, post options).
    StringList, ///< An array of strings (geometry ids).
    NumberList, ///< An array of numbers (positions in mm).
    ObjectList, ///< An array of objects (a batch's commands).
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
    CommandError(ErrorCode code, std::string command, std::string path, const std::string& message,
                 int index = -1)
        : Error(code, message), command_(std::move(command)), path_(std::move(path)),
          index_(index) {}

    const std::string& command() const noexcept { return command_; }
    const std::string& path() const noexcept { return path_; }
    /// The command's place in a batch (from 0), or -1.
    int index() const noexcept { return index_; }

private:
    std::string command_;
    std::string path_;
    int index_ = -1;
};

/// Every command, in catalog order.
const std::vector<CommandInfo>& catalog();
/// The command of that name, or nullptr.
const CommandInfo* findCommand(std::string_view name);

/// One command for a client: {name, kind, label, help, schema}; with details, operation.add and
/// operation.set add parameters_by_type, each strategy's parameters as JSON Schema.
Json describe(const CommandInfo& command, bool details = true);
/// The whole catalog: {commands_version, commands: [describe(...)...]}.
Json catalogJson();

/// Checks `args` against the command's declaration: an object, every required argument there,
/// no unknown ones, each of its type and among its choices. Throws CommandError naming the
/// argument (path "/name").
void checkArgs(const CommandInfo& command, const Json& args);

/// Runs a query. Throws CommandError for an unknown command, a command that is not a query,
/// or bad arguments; other ocam::Errors (a model that does not load, ...) pass through.
Json query(const Document& doc, std::string_view name, const Json& args);

/// Runs a query or a project edit by name. An edit is one undo step labelled as its first change
/// ("Edit Rough pocket"), or `label` when one is given: its arguments are checked, the names and
/// ids in them resolved (stale geometry ids refused), and the project checked afterwards
/// (Project::validate): an edit may not add a consistency problem. A refused edit changes
/// nothing and throws CommandError; other ocam::Errors pass through, also changing nothing.
/// Document actions go to runAction.
Json run(Document& doc, std::string_view name, const Json& args, const std::string& label = {});

/// Runs project edits as one undo step, all or none (ADR-0010): `commands` is an array of
/// {"command": name, "args": {...}}. Later commands see what earlier ones made, by name or by the
/// ids their results give. A refusal names the command's place (CommandError::index) and
/// changes nothing. Returns {"results": [each command's result]}.
Json runBatch(Document& doc, const Json& commands, const std::string& label = {});

/// Runs a document action: undo, redo, save {path?}, save_as {path}. Never inside a batch.
Json runAction(Document& doc, std::string_view name, const Json& args);

/// A change of the project as the GUI's editors make one: `change` is applied to a copy of the
/// project, and the difference is run as the commands that make it (project.set, model.set,
/// setup.set, operation.set, tool.set, machine.set, workholding.add, ... with their project-file
/// `fields`) as one undo step labelled `label`, checked as an agent's edit is, except that it may
/// leave a consistency problem the panel shows (a setup is built in steps). A tool the change
/// deletes leaves the operations that had it without one (tool.remove). Throws, changing nothing,
/// when a command refuses (CommandError), for a change that adds models or setups or moves an
/// operation to another setup (the GUI does those by their own commands), and for one the commands
/// would not make exactly (Error(Internal)).
void applyChange(Document& doc, const std::string& label,
                 const std::function<void(Project&)>& change);

/// Runs a tool-library command on a *.ocamtools file (ADR-0010 section 1): toollib.new makes the
/// file (refused when there is one); the others load it, change it and save it back. A command may
/// not add a problem the library did not have (ToolLibrary::validate). A refused command changes
/// nothing and throws CommandError; a file that cannot be read or written throws ocam::Error.
Json runLibrary(const std::filesystem::path& path, std::string_view name, const Json& args);
/// The library file changed since the window opened it (saveLibraryChange with `unchangedSince`).
class LibraryFileChanged : public Error {
public:
    explicit LibraryFileChanged(const std::string& message)
        : Error(ErrorCode::InvalidArgument, message) {}
};

/// Writes `edited` to the library file `path` (a new one when there is none) as the tool-library
/// commands that make it from the file as it is, as the GUI's tool library window saves, and
/// returns the library as written (its values as the file's form gives them back). The file's own
/// library id is kept; with `replace`, a file that is there (another library, saved over) is
/// replaced by `edited`, its id and all. With `unchangedSince`, throws LibraryFileChanged when
/// the file read just before writing is no longer that library (another program or an agent
/// changed it), writing nothing. Throws CommandError when a command refuses and Error(Internal)
/// when the commands would not make `edited` exactly, writing nothing.
tooling::ToolLibrary saveLibraryChange(const std::filesystem::path& path,
                                       const tooling::ToolLibrary& edited,
                                       const tooling::ToolLibrary* unchangedSince = nullptr,
                                       bool replace = false);
/// Whether the library file `path` is no longer `opened` (another program or an AI agent changed
/// or removed it since): saving over it would drop that change.
bool libraryFileChanged(const std::filesystem::path& path, const tooling::ToolLibrary& opened);

/// project.new: a new project, named `name` when given, with the STEP file `model` imported
/// when given. Nothing is written until it is saved.
Document newProject(const Json& args);

/// The structured form of an error, for JSON output: {code, message} plus command, path and
/// index (a batch position, when >= 0) where known.
Json errorJson(const std::exception& error, std::string_view command = {}, int index = -1);

} // namespace ocam::document::commands
