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
// user's own) on Unix; %TEMP%\oxcam-agents on Windows, made with a DACL for the user alone and
// checked to be the user's own. Unlike %APPDATA%, it is the same for packaged (MSIX) programs,
// such as an agent's desktop app, as for others.
//
// The bridge checks whom it reached: the pipe's server process must be the window's and the pipe
// the user's (on Linux, the socket's peer must be the window's process and the user's), so that
// a pipe another account made first under the name is not taken for the window. A pipe's name
// also carries a random part, written only in the endpoint file, so that nobody can make it
// before the window does.

#pragma once

#include <cstdint>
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
    /// Why the window does not listen although the setting is on (it could not), else empty.
    std::string problem;
};

/// The folder of the endpoint files; made when missing. Throws Error (Io) when it cannot be made
/// or is not the user's own.
std::filesystem::path endpointDirectory();

/// An endpoint name for a window of this process: <dir>/agent-<pid>-<window>.sock, or
/// oxcam-agent-<user>-<pid>-<window>-<random>, a new one each call.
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

/// Connects to a window's endpoint; nullptr when it cannot, or when what answers is not that
/// window's process or not the user's (`error` says why).
std::unique_ptr<Connection> connectEndpoint(const Endpoint& endpoint, std::string& error);

/// The program at the other end of a connection a window accepted.
struct Peer {
    long long pid = 0;   ///< 0: unknown.
    std::string program; ///< Its executable (UTF-8), empty when unknown.
    long long parentPid = 0;
    std::string parent;  ///< The executable of the program that started it.
    bool remote = false; ///< It came over the network (a Windows pipe opened through SMB).
};

/// The peer of an accepted connection, by its native handle (a socket, or a pipe's HANDLE).
Peer connectionPeer(std::intptr_t handle);

} // namespace ocam::agent
