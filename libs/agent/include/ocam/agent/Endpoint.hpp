// SPDX-FileCopyrightText: OxCAM contributors
// SPDX-License-Identifier: GPL-3.0-or-later
//
// How `oxcam-cli mcp --attach` finds OxCAM's windows (ADR-0010 section 5). Every OxCAM window
// writes a small file, agent-<pid>-<window>.json, in a folder only the user can read: it names the
// window's project, whether it lets agents connect (Preferences) and its local endpoint. The
// endpoint is a Unix domain socket in the same folder, or on Windows a named pipe that only the
// user's account can open; never TCP. The files of a GUI that crashed are removed by whoever
// lists them next.
//
// The folder: $XDG_RUNTIME_DIR/oxcam (else /tmp/oxcam-<uid>, made 0700 and checked to be the
// user's own) on Unix; %TEMP%\oxcam-agents on Windows, which is the user's own and, unlike
// %APPDATA%, the same for packaged (MSIX) programs, such as an agent's desktop app, as for others.

#pragma once

#include <filesystem>
#include <memory>
#include <optional>
#include <string>
#include <vector>

namespace ocam::agent {

/// One running OxCAM window.
struct Endpoint {
    long long pid = 0;
    long long started = 0; ///< When the process started, in the system's units (0: unknown).
    int window = 0;        ///< Which window of the process.
    std::string project;   ///< Its project file (UTF-8), empty for an unsaved one.
    bool agents = false;   ///< It lets agents connect (Preferences).
    std::string name;      ///< The endpoint: a socket path, or a pipe name without \\.\pipe\.
};

/// The folder of the endpoint files; made when missing. Throws Error (Io) when it cannot be made
/// or is not the user's own.
std::filesystem::path endpointDirectory();

/// The endpoint name of a window of this process: <dir>/agent-<pid>-<window>.sock, or
/// oxcam-agent-<user>-<pid>-<window>.
std::string endpointName(int window);

/// Writes (or rewrites) a window's endpoint file, atomically.
void writeEndpoint(const Endpoint& endpoint);
/// Removes the endpoint file of a window of this process (and its socket).
void removeEndpoint(int window);

/// The running windows, oldest first. Files of processes that are gone are removed.
std::vector<Endpoint> listEndpoints();

/// This process as an endpoint names it (pid and start time).
Endpoint currentEndpoint();

/// A connection to an endpoint, for the bridge: one line at a time each way. Reading and writing
/// may run on two threads at once; close() from any thread ends a read that waits.
class Connection {
public:
    virtual ~Connection() = default;
    /// Reads one line without its '\n'; false at the end or on an error.
    virtual bool readLine(std::string& line) = 0;
    /// Writes all of `bytes`; false on an error.
    virtual bool write(const std::string& bytes) = 0;
    virtual void close() = 0;
};

/// Connects to an endpoint; nullptr when it cannot (`error` says why).
std::unique_ptr<Connection> connectEndpoint(const std::string& name, std::string& error);

} // namespace ocam::agent
