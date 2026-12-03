// SPDX-FileCopyrightText: OxCAM contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#include "Mcp.hpp"

#include "Reports.hpp"

#include <ocam/document/Commands.hpp>
#include <ocam/foundation/Error.hpp>
#include <ocam/foundation/Log.hpp>
#include <ocam/foundation/Version.hpp>

#include <fmt/format.h>

#include <algorithm>
#include <cstdint>
#include <filesystem>
#include <istream>
#include <map>
#include <ostream>
#include <string>
#include <vector>

namespace ocam::cli {

namespace cmd = document::commands;

namespace {

/// The protocol versions this server speaks, newest first.
const std::vector<std::string> kProtocolVersions{"2025-06-18", "2025-03-26", "2024-11-05"};

constexpr const char* kInstructions =
    "OxCAM projects (*.ocam): open one (or make one with new), query it, edit it, then "
    "generate toolpaths, simulate a setup and post G-code. list_commands names the queries and "
    "edits; describe_command gives one's arguments (for operation.add, every strategy's "
    "parameters). An edit, or a batch of them, is one undo step, all or none, and changes only "
    "the project in memory: save writes it. Lengths are mm. Geometry ids look like "
    "bracket@3f9a1c:f12 (from model.faces, model.edges, model.holes) and are bound to the model "
    "file's revision: query again after a model changes. Speeds and feeds are never filled in: "
    "what an edit leaves unset is shown in its result, and generation refuses a zero.";

cmd::Arg arg(std::string name, cmd::ArgType type, bool required, std::string help) {
    return cmd::Arg{std::move(name), type, required, std::move(help), {}};
}

cmd::Arg projectArg() {
    return arg("project", cmd::ArgType::String, false,
               "The open project's path (default: the only one open).");
}

/// The tools, declared like commands so that their input schemas and checks come from one
/// declaration.
std::vector<cmd::CommandInfo> makeTools() {
    using T = cmd::ArgType;
    std::vector<cmd::CommandInfo> t;
    const auto tool = [&](std::string name, std::string help, std::vector<cmd::Arg> args) {
        cmd::CommandInfo c;
        c.name = std::move(name);
        c.label = c.name;
        c.help = std::move(help);
        c.args = std::move(args);
        t.push_back(std::move(c));
    };
    tool("open",
         "Opens a project file (*.ocam) and returns its summary (as project.get). A project "
         "already open is read again, unless it has unsaved changes.",
         {arg("path", T::String, true, "The project file.")});
    tool("new",
         "Makes a new project, to be saved at path (nothing is written until save), with a STEP "
         "file imported when given. Returns its summary (as project.get).",
         {arg("path", T::String, true, "Where it will be saved (*.ocam)."),
          arg("name", T::String, false, "Its name."),
          arg("model", T::String, false, "A STEP file to import.")});
    tool("close", "Closes an open project (unsaved changes are dropped).", {projectArg()});
    tool("list_commands",
         "The command catalog: every command with its kind, help and argument schema.", {});
    tool("describe_command", "One command's kind, help and argument schema.",
         {arg("name", T::String, true, "The command, e.g. model.holes.")});
    tool("query",
         "Runs a query on an open project: project.get, project.check, setup.get, operation.get, "
         "model.faces, model.edges, model.holes. Changes nothing.",
         {projectArg(), arg("command", T::String, true, "The query's name."),
          arg("args", T::Object, false, "Its arguments (see describe_command).")});
    tool("edit",
         "Runs a project edit (command and args), or a batch of them (commands), as one undo "
         "step: all or none. A refusal says which command (index), which argument (path) and "
         "why, and changes nothing. Never saves.",
         {projectArg(), arg("command", T::String, false, "The edit, e.g. operation.add."),
          arg("args", T::Object, false, "Its arguments (see describe_command)."),
          arg("commands", T::ObjectList, false,
              "A batch: [{\"command\": name, \"args\": {...}}, ...]. Later commands see what "
              "earlier ones made, by name or by the ids their results give."),
          arg("label", T::String, false, "The undo step's label (default: the first change's).")});
    // args belongs to command; with commands, each command has its own.
    t.back().oneOf = {"command", "commands"};
    tool("undo", "Undoes the last change of an open project.", {projectArg()});
    tool("redo", "Redoes the change last undone.", {projectArg()});
    tool("save",
         "Writes an open project to its file, or to path (which it then is). Refused while the "
         "file is open in another OxCAM.",
         {projectArg(), arg("path", T::String, false, "Another file to save to."),
          arg("ignore_lock", T::Boolean, false,
              "Write even though another OxCAM holds the file's lock (one that crashed on "
              "another computer). Default false.")});
    tool("generate",
         "Generates the toolpaths of every enabled operation, or of one setup or operation: "
         "moves, lengths, times, warnings and errors per operation.",
         {projectArg(), arg("setup", T::String, false, "Only this setup (id or name)."),
          arg("operation", T::String, false, "Only this operation (id or name).")});
    tool("simulate",
         "Simulates a setup's material removal and compares the result with the part: removed "
         "volume, collisions, gouges and stock left per operation.",
         {projectArg(), arg("setup", T::String, false, "The setup (default: the first)."),
          arg("resolution", T::Number, false, "Ray spacing in mm (default: from the stock)."),
          arg("tolerance", T::Number, false, "Comparison tolerance in mm (default 0.02)."),
          arg("max_excess", T::Number, false,
              "Report a problem when more stock than this is left on the part [mm].")});
    tool("post",
         "Posts a setup to G-code with its post (or another), returning the program text or "
         "writing it to a file.",
         {projectArg(), arg("setup", T::String, false, "The setup (default: the first)."),
          arg("post", T::String, false, "A built-in post id or a post file (*.js)."),
          arg("options", T::Object, false, "Post option values for the program, {name: value}."),
          arg("machine", T::String, false, "A machine definition file (default: the setup's)."),
          arg("output", T::String, false, "Write the G-code to this file instead of returning it."),
          arg("nc_program", T::Boolean, false, "Also return the NC program the post receives."),
          arg("verify", T::Boolean, false,
              "Back-plot the G-code and compare it with the "
              "toolpaths."),
          arg("tolerance", T::Number, false, "The largest deviation verify accepts [mm].")});
    tool("render",
         "A PNG of the project as the GUI's 3D view shows it, drawn without a window: the part, "
         "the stock, fixtures and workholding, toolpaths, or the simulated stock at a position. "
         "The picture comes back as image content (and is written to path when given).",
         {projectArg(), arg("path", T::String, false, "Also write the PNG to this file."),
          arg("setup", T::String, false, "The setup (id or name; default: the first)."),
          arg("view", T::String, false,
              "iso (default), top, bottom, front, back, left or right, as the setup's machine "
              "stands."),
          arg("width", T::Integer, false, "Width in pixels, 16 to 4096 (default 1200)."),
          arg("height", T::Integer, false, "Height in pixels, 16 to 4096 (default 800)."),
          arg("part", T::Boolean, false, "Show the part (default true)."),
          arg("stock", T::Boolean, false, "Show the stock (default true)."),
          arg("fixtures", T::Boolean, false, "Show fixtures and workholding (default true)."),
          arg("toolpaths", T::String, false,
              "all (default: every enabled operation of the setup), none, or one operation (id "
              "or name), drawn emphasized."),
          arg("simulation", T::Object, false,
              "Show the simulated stock instead of the stock: {\"operation\": id or name, "
              "\"move\": moves of it done (default: all), \"tool\": show the tool (default "
              "true)}.")});
    return t;
}

const std::vector<cmd::CommandInfo>& tools() {
    static const std::vector<cmd::CommandInfo> all = makeTools();
    return all;
}

Json toolList() {
    Json list = Json::array();
    for (const cmd::CommandInfo& t : tools()) {
        Json schema = t.schema();
        schema.erase("$schema");
        list.push_back(Json{{"name", t.name}, {"description", t.help}, {"inputSchema", schema}});
    }
    return list;
}

Json rpcError(const Json& id, int code, const std::string& message) {
    return Json{{"jsonrpc", "2.0"}, {"id", id}, {"error", {{"code", code}, {"message", message}}}};
}

Json rpcResult(const Json& id, Json result) {
    return Json{{"jsonrpc", "2.0"}, {"id", id}, {"result", std::move(result)}};
}

std::string dump(const Json& j) {
    return j.dump(-1, ' ', false, Json::error_handler_t::replace);
}

/// A tool's answer: the structured content, and the same as text for clients that read only
/// text.
Json toolResult(const Json& content, bool isError) {
    return Json{{"content", Json::array({Json{{"type", "text"}, {"text", dump(content)}}})},
                {"structuredContent", content},
                {"isError", isError}};
}

std::string base64(const std::vector<std::uint8_t>& bytes) {
    static constexpr char kDigits[] =
        "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
    std::string text;
    text.reserve((bytes.size() + 2) / 3 * 4);
    for (std::size_t i = 0; i < bytes.size(); i += 3) {
        const std::uint32_t n = (std::uint32_t{bytes[i]} << 16) |
                                (i + 1 < bytes.size() ? std::uint32_t{bytes[i + 1]} << 8 : 0u) |
                                (i + 2 < bytes.size() ? std::uint32_t{bytes[i + 2]} : 0u);
        text += kDigits[(n >> 18) & 63];
        text += kDigits[(n >> 12) & 63];
        text += i + 1 < bytes.size() ? kDigits[(n >> 6) & 63] : '=';
        text += i + 2 < bytes.size() ? kDigits[n & 63] : '=';
    }
    return text;
}

/// Copies an optional argument into `field`, which keeps its default (the CLI's too) when the
/// argument is absent. checkArgs has checked its type.
template <typename T> void readArg(const Json& args, const char* key, T& field) {
    if (args.contains(key)) {
        field = args.at(key).get<T>();
    }
}

/// A tool's successful result, in the CLI's --json envelope.
Json okEnvelope(Json result) {
    Report r;
    r.json = std::move(result);
    return envelope(r);
}

std::string pathKey(const std::string& path) {
    std::error_code ec;
    const std::filesystem::path absolute =
        std::filesystem::weakly_canonical(pathFromUtf8(path), ec);
    return utf8(ec ? pathFromUtf8(path) : absolute);
}

/// Open projects by path: on Windows, as its file system does, whatever the letters' case.
struct PathLess {
    bool operator()(const std::string& a, const std::string& b) const {
#if defined(_WIN32)
        const auto lower = [](unsigned char c) {
            return static_cast<unsigned char>(c >= 'A' && c <= 'Z' ? c - 'A' + 'a' : c);
        };
        return std::lexicographical_compare(
            a.begin(), a.end(), b.begin(), b.end(), [&](char x, char y) {
                return lower(static_cast<unsigned char>(x)) < lower(static_cast<unsigned char>(y));
            });
#else
        return a < b;
#endif
    }
};

using Documents = std::map<std::string, document::Document, PathLess>;

} // namespace

struct McpServer::State {
    Documents documents;

    /// The open project the arguments name (or the only one), with its key: its path.
    Documents::iterator find(const Json& args, std::string_view tool) {
        if (args.contains("project")) {
            const auto it = documents.find(pathKey(args.at("project").get<std::string>()));
            if (it == documents.end()) {
                throw cmd::CommandError(ErrorCode::InvalidArgument, std::string(tool), "/project",
                                        fmt::format("'{}' is not open: open it first",
                                                    args.at("project").get<std::string>()));
            }
            return it;
        }
        if (documents.size() != 1) {
            throw cmd::CommandError(ErrorCode::InvalidArgument, std::string(tool), "/project",
                                    documents.empty()
                                        ? std::string("no project is open: open one first")
                                        : std::string("several projects are open: name one"));
        }
        return documents.begin();
    }

    document::Document& documentFor(const Json& args, std::string_view tool) {
        return find(args, tool)->second;
    }

    /// The PNG the last render drew, for its image content.
    std::vector<std::uint8_t> picture;

    /// Runs a tool: its structured result, or throws.
    Json call(const cmd::CommandInfo& tool, const Json& args, bool& isError) {
        cmd::checkArgs(tool, args);
        const std::string& name = tool.name;
        if (name == "open") {
            // Opened and summarised aside: a project already open stays as it is if this fails.
            std::string key = pathKey(args.at("path").get<std::string>());
            if (const auto open = documents.find(key);
                open != documents.end() && open->second.isModified()) {
                throw cmd::CommandError(
                    ErrorCode::InvalidArgument, name, "/path",
                    fmt::format("{} is open with unsaved changes: save or close it first",
                                open->first));
            }
            document::Document doc = document::Document::open(pathFromUtf8(key));
            if (const auto open = documents.find(key); open != documents.end()) {
                key = open->first; // read again, under the name it has
                documents.erase(open);
            }
            Json summary = cmd::query(doc, "project.get", Json::object());
            summary["project"] = key;
            documents.emplace(key, std::move(doc));
            return okEnvelope(std::move(summary));
        }
        if (name == "new") {
            const std::string key = pathKey(args.at("path").get<std::string>());
            if (documents.contains(key)) {
                throw cmd::CommandError(ErrorCode::InvalidArgument, name, "/path",
                                        fmt::format("{} is open: close it first", key));
            }
            Json given = Json::object();
            for (const char* k : {"name", "model"}) {
                if (args.contains(k)) {
                    given[k] = args.at(k);
                }
            }
            document::Document doc = cmd::newProject(given);
            Json summary = cmd::query(doc, "project.get", Json::object());
            summary["project"] = key;
            documents.insert_or_assign(key, std::move(doc));
            return okEnvelope(std::move(summary));
        }
        if (name == "close") {
            const auto it = find(args, name);
            const std::string key = it->first;
            documents.erase(it);
            return okEnvelope(Json{{"closed", key}});
        }
        if (name == "edit") {
            document::Document& doc = documentFor(args, name);
            const std::string label = args.value("label", std::string());
            if (args.contains("commands")) {
                if (args.contains("args")) {
                    throw cmd::CommandError(ErrorCode::InvalidArgument, name, "/args",
                                            "args goes with command; in a batch each of the "
                                            "commands has its own");
                }
                return okEnvelope(cmd::runBatch(doc, args.at("commands"), label));
            }
            const std::string command = args.at("command").get<std::string>();
            const cmd::CommandInfo* info = cmd::findCommand(command);
            if (info && info->kind != cmd::Kind::ProjectEdit) {
                throw cmd::CommandError(ErrorCode::InvalidArgument, command, "",
                                        fmt::format("{} is not an edit: {}", command,
                                                    info->kind == cmd::Kind::Query
                                                        ? "run it with query"
                                                        : "it is a tool of its own"));
            }
            return okEnvelope(cmd::run(doc, command, args.value("args", Json::object()), label));
        }
        if (name == "undo" || name == "redo") {
            return okEnvelope(cmd::runAction(documentFor(args, name), name, Json::object()));
        }
        if (name == "save") {
            const auto it = find(args, name);
            const std::string key =
                args.contains("path") ? pathKey(args.at("path").get<std::string>()) : it->first;
            const bool same = !PathLess{}(key, it->first) && !PathLess{}(it->first, key);
            if (!same && documents.contains(key)) {
                throw cmd::CommandError(ErrorCode::InvalidArgument, name, "/path",
                                        fmt::format("{} is open: close it first", key));
            }
            // Refused while another OxCAM has it open (ADR-0010 section 3).
            Json saveArgs{{"path", key}};
            if (args.contains("ignore_lock")) {
                saveArgs["ignore_lock"] = args.at("ignore_lock");
            }
            Json result;
            try {
                result = cmd::runAction(it->second, "save", saveArgs);
            } catch (const cmd::CommandError& c) {
                throw cmd::CommandError(c.code(), name, args.contains("path") ? c.path() : "",
                                        c.what());
            }
            if (!same) {
                // Saved as another file: it is now that one.
                auto node = documents.extract(it);
                node.key() = key;
                documents.insert(std::move(node));
            }
            return okEnvelope(std::move(result));
        }
        if (name == "list_commands") {
            return okEnvelope(cmd::catalogJson());
        }
        if (name == "describe_command") {
            const cmd::CommandInfo* c = cmd::findCommand(args.at("name").get<std::string>());
            if (!c) {
                throw cmd::CommandError(
                    ErrorCode::InvalidArgument, name, "/name",
                    fmt::format("no command '{}'", args.at("name").get<std::string>()));
            }
            return okEnvelope(cmd::describe(*c));
        }
        if (name == "query") {
            const document::Document& doc = documentFor(args, name);
            return okEnvelope(cmd::query(doc, args.at("command").get<std::string>(),
                                         args.value("args", Json::object())));
        }
        Report report;
        if (name == "generate") {
            std::string setup;
            std::string operation;
            readArg(args, "setup", setup);
            readArg(args, "operation", operation);
            report = projectToolpaths(documentFor(args, name), {}, setup, operation);
        } else if (name == "simulate") {
            SimulateArgs s;
            readArg(args, "setup", s.setup);
            readArg(args, "resolution", s.resolution);
            readArg(args, "tolerance", s.tolerance);
            readArg(args, "max_excess", s.maxExcess);
            report = projectSimulate(documentFor(args, name), s);
        } else if (name == "post") {
            PostArgs p;
            readArg(args, "setup", p.setup);
            readArg(args, "post", p.post);
            readArg(args, "options", p.optionValues);
            readArg(args, "machine", p.machine);
            readArg(args, "output", p.output);
            readArg(args, "nc_program", p.includeProgram);
            readArg(args, "verify", p.verify);
            readArg(args, "tolerance", p.tolerance);
            report = projectPost(documentFor(args, name), p);
        } else if (name == "render") {
            Json options = args;
            options.erase("project");
            options.erase("path");
            std::string output;
            readArg(args, "path", output);
            report = projectRender(documentFor(args, name), options, output, &picture);
        } else {
            throw Error(ErrorCode::Internal, fmt::format("tool {} has no handler", name));
        }
        isError = !report.error.is_null();
        return envelope(report);
    }
};

McpServer::McpServer() : state_(std::make_unique<State>()) {}
McpServer::~McpServer() = default;

namespace {

/// `object[key]` when it is a string; empty when absent or of another type.
std::string stringField(const Json& object, const char* key) {
    const auto it = object.find(key);
    return it != object.end() && it->is_string() ? it->get<std::string>() : std::string();
}

/// A request's id when it is one JSON-RPC allows (a string or a number); null otherwise.
Json requestId(const Json& message) {
    if (!message.is_object()) {
        return Json();
    }
    const auto it = message.find("id");
    return it != message.end() && (it->is_string() || it->is_number()) ? *it : Json();
}

} // namespace

std::optional<Json> McpServer::handle(const Json& message) {
    if (!message.is_object() || stringField(message, "jsonrpc") != "2.0" ||
        stringField(message, "method").empty()) {
        return rpcError(requestId(message), -32600, "invalid request");
    }
    const std::string method = stringField(message, "method");
    if (!message.contains("id")) {
        return std::nullopt; // a notification (initialized, cancelled): nothing to answer
    }
    const Json& id = message.at("id");
    if (!id.is_string() && !id.is_number()) {
        return rpcError(Json(), -32600, "invalid request: the id must be a string or a number");
    }
    const Json params = message.value("params", Json::object());
    if (!params.is_object()) {
        return rpcError(id, -32602, "invalid params: an object is expected");
    }
    if (method == "initialize") {
        const std::string asked = stringField(params, "protocolVersion");
        const bool known = std::find(kProtocolVersions.begin(), kProtocolVersions.end(), asked) !=
                           kProtocolVersions.end();
        return rpcResult(id, Json{{"protocolVersion", known ? asked : kProtocolVersions.front()},
                                  {"capabilities", {{"tools", {{"listChanged", false}}}}},
                                  {"serverInfo", {{"name", "oxcam"}, {"version", kVersionString}}},
                                  {"instructions", kInstructions}});
    }
    if (method == "ping") {
        return rpcResult(id, Json::object());
    }
    if (method == "tools/list") {
        return rpcResult(id, Json{{"tools", toolList()}});
    }
    if (method == "tools/call") {
        const std::string name = stringField(params, "name");
        const auto it = std::find_if(tools().begin(), tools().end(),
                                     [&](const cmd::CommandInfo& t) { return t.name == name; });
        if (it == tools().end()) {
            return rpcError(id, -32602, fmt::format("unknown tool '{}'", name));
        }
        const Json args = params.value("arguments", Json::object());
        if (!args.is_object()) {
            return rpcError(id, -32602, "invalid params: the arguments must be an object");
        }
        try {
            bool isError = false;
            state_->picture.clear();
            const Json result = state_->call(*it, args, isError);
            Json answer = toolResult(result, isError);
            if (!state_->picture.empty()) {
                answer["content"].push_back(Json{{"type", "image"},
                                                 {"data", base64(state_->picture)},
                                                 {"mimeType", "image/png"}});
                state_->picture.clear();
            }
            return rpcResult(id, answer);
        } catch (const std::exception& e) {
            const bool internal = dynamic_cast<const Error*>(&e) == nullptr;
            return rpcResult(id, toolResult(errorEnvelope(internal ? kExitInternal : kExitRefused,
                                                          cmd::errorJson(e, name)),
                                            true));
        }
    }
    return rpcError(id, -32601, fmt::format("method '{}' not found", method));
}

int runMcp(std::istream& in, std::ostream& out) {
    // stdout belongs to the protocol: the subcommands print no text.
    setJsonOutput(true);
    McpServer server;
    std::string line;
    while (std::getline(in, line)) {
        if (!line.empty() && line.back() == '\r') {
            line.pop_back();
        }
        if (line.find_first_not_of(" \t") == std::string::npos) {
            continue;
        }
        std::optional<Json> answer;
        Json message;
        try {
            message = Json::parse(line);
        } catch (const Json::parse_error& e) {
            answer = rpcError(Json(), -32700, fmt::format("parse error: {}", e.what()));
        }
        if (!answer) {
            // Nothing a client sends may end the session: what handle() does not answer itself
            // is an internal error of that request.
            try {
                answer = server.handle(message);
            } catch (const std::exception& e) {
                answer = rpcError(requestId(message), -32603,
                                  fmt::format("internal error: {}", e.what()));
            }
        }
        if (answer) {
            out << dump(*answer) << '\n';
            out.flush();
        }
    }
    return kExitOk;
}

} // namespace ocam::cli
