// SPDX-FileCopyrightText: OxCAM contributors
// SPDX-License-Identifier: GPL-3.0-or-later
//
// `oxcam-cli mcp --attach`: stdio to a running OxCAM window's endpoint, a line each way. What
// the window cannot answer (none runs, it does not let agents connect, it closed during a
// request) is answered here, as a structured error the agent can act on.

#include "ocam/agent/Endpoint.hpp"
#include "ocam/agent/McpServer.hpp"
#include "ocam/agent/Reports.hpp"

#include <ocam/foundation/Error.hpp>

#include <fmt/format.h>

#include <charconv>
#include <condition_variable>
#include <filesystem>
#include <istream>
#include <list>
#include <map>
#include <mutex>
#include <optional>
#include <ostream>
#include <thread>
#include <variant>

namespace ocam::agent {

namespace {

constexpr const char* kSetting = "Preferences > Let AI agents connect to this window";

std::string idKey(const Json& id) {
    return id.dump();
}

std::string describe(const Endpoint& e) {
    return fmt::format("{} (process {})",
                       e.project.empty() ? std::string("an unsaved project") : e.project, e.pid);
}

bool sameFile(const std::string& a, const std::string& b) {
    if (a.empty() || b.empty()) {
        return false;
    }
    std::error_code ec;
    const auto pa = std::filesystem::path(std::u8string(a.begin(), a.end()));
    const auto pb = std::filesystem::path(std::u8string(b.begin(), b.end()));
    if (std::filesystem::equivalent(pa, pb, ec)) {
        return true;
    }
    return std::filesystem::weakly_canonical(pa, ec) == std::filesystem::weakly_canonical(pb, ec);
}

struct Refusal {
    std::string code;
    std::string text;
};

/// A process id, when `window` is one: digits that do not name a file.
std::optional<long long> pidOf(const std::string& window) {
    if (window.empty() || window.find_first_not_of("0123456789") != std::string::npos) {
        return std::nullopt;
    }
    std::error_code ec;
    if (std::filesystem::exists(std::filesystem::path(std::u8string(window.begin(), window.end())),
                                ec)) {
        return std::nullopt; // a project file whose name is a number
    }
    long long pid = 0;
    const auto [end, error] = std::from_chars(window.data(), window.data() + window.size(), pid);
    if (error != std::errc() || end != window.data() + window.size()) {
        return -1; // too large for a process id: matches none
    }
    return pid;
}

/// The window to attach to: `window` names it by project path or process id; without it, the
/// one window that lets agents connect.
std::variant<Endpoint, Refusal> chooseWindow(const std::string& window) {
    std::vector<Endpoint> all;
    try {
        all = listEndpoints();
    } catch (const std::exception& e) {
        return Refusal{"NoWindow", fmt::format("cannot look for OxCAM's windows: {}", e.what())};
    }
    std::vector<Endpoint> candidates;
    if (!window.empty()) {
        const std::optional<long long> pid = pidOf(window);
        for (const Endpoint& e : all) {
            if ((pid && e.pid == *pid) || (!pid && sameFile(e.project, window))) {
                candidates.push_back(e);
            }
        }
        if (candidates.empty()) {
            std::string open;
            for (const Endpoint& e : all) {
                open += (open.empty() ? "" : ", ") + describe(e);
            }
            return Refusal{
                "NoWindow",
                all.empty()
                    ? fmt::format("OxCAM is not running, so no window has {} open: "
                                  "start OxCAM and open it",
                                  window)
                    : fmt::format("no OxCAM window has {} open; open windows: {}", window, open)};
        }
    } else {
        candidates = all;
        if (candidates.empty()) {
            return Refusal{"NoWindow",
                           fmt::format("OxCAM is not running: start it, open the project and turn "
                                       "on {} (or use `oxcam-cli mcp` without --attach to work on "
                                       "project files without a window)",
                                       kSetting)};
        }
    }
    std::vector<Endpoint> allowing;
    for (const Endpoint& e : candidates) {
        if (e.agents) {
            allowing.push_back(e);
        }
    }
    if (allowing.empty()) {
        for (const Endpoint& e : candidates) {
            if (!e.problem.empty()) {
                return Refusal{"EndpointError",
                               fmt::format("OxCAM's window {} lets AI agents connect but cannot "
                                           "listen for them: {}",
                                           describe(e), e.problem)};
            }
        }
        return Refusal{"AgentsOff",
                       fmt::format("OxCAM is running ({}) but does not let AI agents connect: the "
                                   "user can turn on {}",
                                   describe(candidates.front()), kSetting)};
    }
    if (allowing.size() > 1) {
        std::string list;
        for (const Endpoint& e : allowing) {
            list += (list.empty() ? "" : "; ") + describe(e);
        }
        return Refusal{"SeveralWindows",
                       fmt::format("{} OxCAM windows let agents connect: start `oxcam-cli mcp "
                                   "--attach --window <project path or process id>` for one: {}",
                                   allowing.size(), list)};
    }
    return allowing.front();
}

class Bridge {
public:
    Bridge(std::ostream& out, std::string window) : out_(out), window_(std::move(window)) {}

    ~Bridge() {
        std::list<std::thread> readers;
        {
            std::lock_guard lock(mutex_);
            if (connection_) {
                connection_->close();
            }
            readers.swap(readers_);
        }
        for (auto& r : readers) {
            r.join();
        }
    }

    void fromClient(const std::string& line) {
        if (line.find_first_not_of(" \t\r") == std::string::npos) {
            return;
        }
        Json message;
        try {
            message = Json::parse(line);
        } catch (const Json::exception& e) { // not JSON, or a number out of range (4e720)
            send(Json{{"jsonrpc", "2.0"},
                      {"id", nullptr},
                      {"error",
                       {{"code", -32700}, {"message", fmt::format("parse error: {}", e.what())}}}});
            return;
        }
        const bool request =
            message.is_object() && message.contains("id") && message.contains("method");
        // A cancellation as the server takes one: a notification (no id) of JSON-RPC 2.0. A
        // method of another type is the server's to refuse, not the bridge's to end on.
        const bool cancellation = message.is_object() && !message.contains("id") &&
                                  message.contains("jsonrpc") && message.at("jsonrpc") == "2.0" &&
                                  message.contains("method") &&
                                  message.at("method") == "notifications/cancelled";
        if (cancellation) {
            // A cancelled request gets no answer: it is no longer waited for.
            const Json params = message.value("params", Json::object());
            if (params.is_object() && params.contains("requestId")) {
                std::lock_guard lock(mutex_);
                pending_.erase(idKey(params.at("requestId")));
            }
            idle_.notify_all();
        }
        std::shared_ptr<Connection> connection;
        Refusal refusal;
        bool duplicate = false;
        {
            std::lock_guard lock(mutex_);
            if (!connection_ && request) {
                attach(refusal);
            }
            connection = connection_;
            if (connection && request) {
                duplicate = !pending_.emplace(idKey(message.at("id")), message).second;
            }
        }
        if (duplicate) {
            // Its answer would end the wait for the request of that id still running.
            send(Json{{"jsonrpc", "2.0"},
                      {"id", message.at("id")},
                      {"error",
                       {{"code", -32600},
                        {"message", "invalid request: a request with this id is running"}}}});
            return;
        }
        if (connection) {
            if (!connection->write(line + "\n")) {
                connection->close(); // the reader answers what is pending
            }
            return;
        }
        if (request) {
            if (const auto answer = refusalAnswer(message, refusal.code, refusal.text, true)) {
                send(*answer);
            }
        }
    }

    /// Waits for the answers to what was asked.
    void finish() {
        std::unique_lock lock(mutex_);
        idle_.wait(lock, [&] { return pending_.empty(); });
    }

private:
    /// Connects, or says why not. Under mutex_.
    void attach(Refusal& refusal) {
        auto chosen = chooseWindow(window_);
        if (auto* r = std::get_if<Refusal>(&chosen)) {
            refusal = *r;
            return;
        }
        const Endpoint& e = std::get<Endpoint>(chosen);
        std::string error;
        std::shared_ptr<Connection> connection = connectEndpoint(e, error);
        if (!connection) {
            refusal =
                Refusal{"EndpointError",
                        fmt::format("cannot connect to OxCAM's window {}: {}", describe(e), error)};
            return;
        }
        connection_ = connection;
        readers_.emplace_back([this, connection] { fromWindow(connection); });
    }

    void fromWindow(std::shared_ptr<Connection> connection) {
        std::string line;
        while (connection->readLine(line)) {
            try {
                const Json message = Json::parse(line);
                if (message.is_object() && message.contains("id") && !message.contains("method")) {
                    std::lock_guard lock(mutex_);
                    pending_.erase(idKey(message.at("id")));
                }
            } catch (const std::exception&) {
                // Passed on as it is.
            }
            sendLine(line + "\n");
            idle_.notify_all();
        }
        // The window closed, or ended the connection: what it did not answer is answered here,
        // and the next request looks for a window again.
        std::map<std::string, Json> unanswered;
        {
            std::lock_guard lock(mutex_);
            if (connection_ == connection) {
                connection_.reset();
            }
            unanswered.swap(pending_);
        }
        for (const auto& [key, request] : unanswered) {
            if (const auto answer = refusalAnswer(
                    request, "Disconnected",
                    "OxCAM's window closed the connection before answering (it was closed, or the "
                    "user disconnected the agent); the next request connects again if it can",
                    true)) {
                send(*answer);
            }
        }
        idle_.notify_all();
    }

    void send(const Json& message) { sendLine(messageLine(message)); }

    void sendLine(const std::string& line) {
        std::lock_guard lock(outMutex_);
        out_ << line;
        out_.flush();
    }

    std::ostream& out_;
    std::string window_;
    std::mutex outMutex_;
    std::mutex mutex_;
    std::condition_variable idle_;
    std::shared_ptr<Connection> connection_;
    std::map<std::string, Json> pending_; ///< Requests sent and not answered, by id.
    std::list<std::thread> readers_;
};

} // namespace

int runMcpAttached(std::istream& in, std::ostream& out, const std::string& window) {
    setJsonOutput(true);
    Bridge bridge(out, window);
    std::string line;
    while (std::getline(in, line)) {
        bridge.fromClient(line);
    }
    bridge.finish();
    return kExitOk;
}

} // namespace ocam::agent
