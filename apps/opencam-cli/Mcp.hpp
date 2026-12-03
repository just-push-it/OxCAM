// SPDX-FileCopyrightText: OxCAM contributors
// SPDX-License-Identifier: GPL-3.0-or-later
//
// `oxcam-cli mcp`: an MCP server over stdio (ADR-0010 section 5). JSON-RPC 2.0, one message per
// line. It keeps projects open in memory and offers the tools open, new, close, list_commands,
// describe_command, query, edit, undo, redo, save, generate, simulate and post. Nothing else may
// write to stdout while it runs: logs go to stderr.

#pragma once

#include <ocam/foundation/Json.hpp>

#include <iosfwd>
#include <memory>
#include <optional>

namespace ocam::cli {

/// Answers one JSON-RPC message; nullopt for a notification (no answer).
class McpServer {
public:
    McpServer();
    ~McpServer();
    McpServer(const McpServer&) = delete;
    McpServer& operator=(const McpServer&) = delete;

    std::optional<Json> handle(const Json& message);

private:
    struct State;
    std::unique_ptr<State> state_;
};

/// Reads messages from `in` until it ends and writes the answers to `out`. Returns the exit code.
int runMcp(std::istream& in, std::ostream& out);

} // namespace ocam::cli
