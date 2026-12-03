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
#include <filesystem>
#include <istream>
#include <map>
#include <ostream>
#include <string>

namespace ocam::cli {

namespace cmd = document::commands;

namespace {

/// The protocol versions this server speaks, newest first.
const std::vector<std::string> kProtocolVersions{"2025-06-18", "2025-03-26", "2024-11-05"};

constexpr const char* kInstructions =
    "OxCAM projects (*.ocam): open one, then query it (list_commands names the queries and "
    "describe_command gives their arguments), generate toolpaths, simulate a setup and post "
    "G-code. Lengths are mm. Geometry ids look like bracket@3f9a1c:f12 and are bound to the "
    "model file's revision: query again after a model changes. Phase 1: no edits yet.";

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
    tool("open", "Opens a project file (*.ocam) and returns its summary (as project.get).",
         {arg("path", T::String, true, "The project file.")});
    tool("close", "Closes an open project.", {projectArg()});
    tool("list_commands",
         "The command catalog: every command with its kind, help and argument schema.", {});
    tool("describe_command", "One command's kind, help and argument schema.",
         {arg("name", T::String, true, "The command, e.g. model.holes.")});
    tool("query",
         "Runs a query on an open project: project.get, setup.get, operation.get, model.faces, "
         "model.edges, model.holes. Changes nothing.",
         {projectArg(), arg("command", T::String, true, "The query's name."),
          arg("args", T::Object, false, "Its arguments (see describe_command).")});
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

} // namespace

struct McpServer::State {
    std::map<std::string, document::Document> documents;

    const document::Document& documentFor(const Json& args, std::string_view tool) {
        if (args.contains("project")) {
            const auto it = documents.find(pathKey(args.at("project").get<std::string>()));
            if (it == documents.end()) {
                throw cmd::CommandError(ErrorCode::InvalidArgument, std::string(tool), "/project",
                                        fmt::format("'{}' is not open: open it first",
                                                    args.at("project").get<std::string>()));
            }
            return it->second;
        }
        if (documents.size() != 1) {
            throw cmd::CommandError(ErrorCode::InvalidArgument, std::string(tool), "/project",
                                    documents.empty()
                                        ? std::string("no project is open: open one first")
                                        : std::string("several projects are open: name one"));
        }
        return documents.begin()->second;
    }

    /// Runs a tool: its structured result, or throws.
    Json call(const cmd::CommandInfo& tool, const Json& args, bool& isError) {
        cmd::checkArgs(tool, args);
        const std::string& name = tool.name;
        if (name == "open") {
            // Opened and summarised aside: a project already open stays as it is if this fails.
            const std::string key = pathKey(args.at("path").get<std::string>());
            document::Document doc = document::Document::open(pathFromUtf8(key));
            Json summary = cmd::query(doc, "project.get", Json::object());
            summary["project"] = key;
            documents.insert_or_assign(key, std::move(doc));
            return okEnvelope(std::move(summary));
        }
        if (name == "close") {
            const document::Document& doc = documentFor(args, name);
            const auto it = std::find_if(documents.begin(), documents.end(),
                                         [&](const auto& d) { return &d.second == &doc; });
            const std::string key = it->first;
            documents.erase(it);
            return okEnvelope(Json{{"closed", key}});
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
            const Json result = state_->call(*it, args, isError);
            return rpcResult(id, toolResult(result, isError));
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
