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

std::filesystem::path fromUtf8(const std::string& text) {
    return std::filesystem::path(std::u8string(text.begin(), text.end()));
}

std::string pathKey(const std::string& path) {
    std::error_code ec;
    const std::filesystem::path absolute = std::filesystem::weakly_canonical(fromUtf8(path), ec);
    const std::u8string text = (ec ? fromUtf8(path) : absolute).u8string();
    return std::string(text.begin(), text.end());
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
            const std::string key = pathKey(args.at("path").get<std::string>());
            documents.erase(key);
            const auto it = documents.emplace(key, document::Document::open(fromUtf8(key))).first;
            Json summary = cmd::query(it->second, "project.get", Json::object());
            summary["project"] = key;
            return summary;
        }
        if (name == "close") {
            const document::Document& doc = documentFor(args, name);
            const auto it = std::find_if(documents.begin(), documents.end(),
                                         [&](const auto& d) { return &d.second == &doc; });
            const std::string key = it->first;
            documents.erase(it);
            return Json{{"closed", key}};
        }
        if (name == "list_commands") {
            return cmd::catalogJson();
        }
        if (name == "describe_command") {
            const cmd::CommandInfo* c = cmd::findCommand(args.at("name").get<std::string>());
            if (!c) {
                throw cmd::CommandError(
                    ErrorCode::InvalidArgument, name, "/name",
                    fmt::format("no command '{}'", args.at("name").get<std::string>()));
            }
            return cmd::describe(*c);
        }
        if (name == "query") {
            const document::Document& doc = documentFor(args, name);
            return cmd::query(doc, args.at("command").get<std::string>(),
                              args.value("args", Json::object()));
        }
        Report report;
        if (name == "generate") {
            report = projectToolpaths(documentFor(args, name), {}, args.value("setup", ""),
                                      args.value("operation", ""));
        } else if (name == "simulate") {
            SimulateArgs s;
            s.setup = args.value("setup", "");
            s.resolution = args.value("resolution", 0.0);
            s.tolerance = args.value("tolerance", 0.02);
            s.maxExcess = args.value("max_excess", -1.0);
            report = projectSimulate(documentFor(args, name), s);
        } else if (name == "post") {
            PostArgs p;
            p.setup = args.value("setup", "");
            p.post = args.value("post", "");
            p.optionValues = args.value("options", Json::object());
            p.machine = args.value("machine", "");
            p.output = args.value("output", "");
            p.includeProgram = args.value("nc_program", false);
            p.verify = args.value("verify", false);
            p.tolerance = args.value("tolerance", 0.0015);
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

std::optional<Json> McpServer::handle(const Json& message) {
    if (!message.is_object() || message.value("jsonrpc", "") != "2.0" ||
        !message.contains("method") || !message.at("method").is_string()) {
        return rpcError(message.is_object() ? message.value("id", Json()) : Json(), -32600,
                        "invalid request");
    }
    const std::string method = message.at("method").get<std::string>();
    if (!message.contains("id")) {
        return std::nullopt; // a notification (initialized, cancelled): nothing to answer
    }
    const Json& id = message.at("id");
    const Json params = message.value("params", Json::object());
    if (method == "initialize") {
        const std::string asked = params.value("protocolVersion", "");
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
        const std::string name = params.value("name", "");
        const auto it = std::find_if(tools().begin(), tools().end(),
                                     [&](const cmd::CommandInfo& t) { return t.name == name; });
        if (it == tools().end()) {
            return rpcError(id, -32602, fmt::format("unknown tool '{}'", name));
        }
        const Json args = params.value("arguments", Json::object());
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
        try {
            answer = server.handle(Json::parse(line));
        } catch (const Json::parse_error& e) {
            answer = rpcError(Json(), -32700, fmt::format("parse error: {}", e.what()));
        }
        if (answer) {
            out << dump(*answer) << '\n';
            out.flush();
        }
    }
    return kExitOk;
}

} // namespace ocam::cli
