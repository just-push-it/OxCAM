// SPDX-FileCopyrightText: OxCAM contributors
// SPDX-License-Identifier: GPL-3.0-or-later
//
// The MCP server (ADR-0010 section 5): JSON-RPC 2.0, one message per line. `oxcam-cli mcp` serves
// it on stdio with projects of its own (open, new, close, list_commands, describe_command,
// query, edit, undo, redo, save, generate, simulate, post, render). The GUI serves it on its
// local socket attached to its window (`oxcam-cli mcp --attach` bridges to it): the same tools act
// on the window's project, and get_selection, select and screenshot appear.
//
// Requests are answered while others run: generate, simulate and post work on a snapshot of the
// project on a thread of their own, report progress (notifications/progress, when the request
// gives a progressToken) and stop on notifications/cancelled (a cancelled request gets no
// answer, as MCP says). Everything else runs where the documents live, one request after
// another, in the order received.

#pragma once

#include <ocam/cad/SubShape.hpp>
#include <ocam/document/Document.hpp>
#include <ocam/foundation/Json.hpp>
#include <ocam/foundation/Uuid.hpp>

#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <functional>
#include <iosfwd>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace ocam::agent {

/// A face, edge or vertex of a project model, as a window selects it.
struct WindowShape {
    Uuid model;
    cad::SubShapeType type = cad::SubShapeType::Face;
    int index = 0; ///< 1-based.
};

/// What a window has selected: an item of its project tree ("project", "model", "tool", "setup",
/// "operation" or "folder" with its id, or "inspection") and faces, edges and vertices in its 3D
/// view.
struct WindowSelection {
    std::string kind; ///< Empty: nothing in the tree.
    Uuid id;          ///< The current item.
    /// With several items of `kind` selected (operations, #140): all of them, in the tree's
    /// order; else empty.
    std::vector<Uuid> ids;
    std::vector<WindowShape> shapes;
};

/// The window an MCP session is attached to: its document, selection and picture. The server
/// calls it only where the documents live (the window's own thread).
class AttachedWindow {
public:
    virtual ~AttachedWindow() = default;
    virtual document::Document& document() = 0;
    /// Why the project cannot be edited now (the window is simulating, or a dialog of it is
    /// open), or empty.
    virtual std::string editBlocked() = 0;
    /// Saves the window's project as the window does: to `path` when given (it is then that
    /// file), else to its file. Throws Error.
    virtual void save(const std::optional<std::string>& path, bool ignoreLock) = 0;
    virtual WindowSelection selection() = 0;
    /// Selects this in the window, as the user would: the item in the tree (none: kind empty),
    /// then the shapes in the 3D view.
    virtual void select(const WindowSelection& selection) = 0;
    /// The window as the user sees it (`view` false), or its 3D view, as PNG. Throws Error.
    virtual std::vector<std::uint8_t> screenshot(bool view) = 0;
    /// Asks the user whether an agent may write `path`, a file outside the project's folder
    /// (`what` says which: "the project", "G-code", ...); true when they allow it.
    virtual bool allowWrite(const std::string& what, const std::filesystem::path& path) = 0;
    /// The window's post library folder, where the user's defaults for the options of posts
    /// are (post::readPostDefaults, #315). Called where the documents live.
    virtual std::filesystem::path postLibraryFolder() = 0;
};

class McpServer {
public:
    /// Sends one message (an answer or a notification). Called from any thread, possibly at the
    /// same time: it must be thread-safe and write each message whole.
    using Send = std::function<void(const Json&)>;
    /// Runs a task where the documents live, after the ones posted before it.
    using Post = std::function<void(std::function<void()>)>;

    /// With `window`, attached to it (it must outlive the server); without, the server keeps
    /// projects of its own, and posts with the user's defaults of post::userPostFolder().
    McpServer(Send send, Post onDocuments, AttachedWindow* window = nullptr);
    /// Cancels what runs and waits for it.
    ~McpServer();
    McpServer(const McpServer&) = delete;
    McpServer& operator=(const McpServer&) = delete;

    /// Takes one line (one message) from the client; from one thread at a time. Never throws:
    /// what is malformed is answered as a JSON-RPC error.
    void receive(std::string_view line);
    /// Requests taken and not answered (or cancelled) yet.
    std::size_t pending() const;
    /// Waits until no request is pending (the input has ended).
    void waitIdle();
    /// Asks every running tool to stop; none is answered (whoever asked has gone).
    void cancelAll();

private:
    struct State;
    std::shared_ptr<State> state_;
};

/// The answer to `message` from a server that cannot serve it: a tool call gets a tool error
/// whose structured content is the CLI's error envelope {code, message}; any other request a
/// JSON-RPC error with the message; initialize, ping and tools/list are answered as usual
/// (`attached` lists the attached tools too). Nullopt for a notification.
std::optional<Json> refusalAnswer(const Json& message, std::string_view code,
                                  const std::string& text, bool attached);

/// A JSON message as one line.
std::string messageLine(const Json& message);

/// `oxcam-cli mcp`: serves stdio until it ends, then waits for what is still running. Returns
/// the exit code.
int runMcp(std::istream& in, std::ostream& out);

/// `oxcam-cli mcp --attach`: bridges stdio to a running OxCAM window, chosen by `window` (its
/// project's path or its process id; empty: the one window that lets agents connect). What the
/// window cannot answer is answered with a structured error: NoWindow (none runs, or none has
/// that project), AgentsOff (the window does not let agents connect), SeveralWindows (say which)
/// and Disconnected (the window closed during the request). Returns the exit code.
int runMcpAttached(std::istream& in, std::ostream& out, const std::string& window);

} // namespace ocam::agent
