// SPDX-FileCopyrightText: OxCAM contributors
// SPDX-License-Identifier: GPL-3.0-or-later
//
// An AI agent for the checks of `oxcam-cli mcp --attach` (ADR-0010 section 5): it starts
// oxcam-cli and speaks MCP over its stdio, while the check's event loop runs (the window it
// attaches to lives in the same process). Header only: oxcam-gui-test and
// oxcam-agent-endpoint-check use it.

#pragma once

#include <ocam/foundation/Json.hpp>

#include <QElapsedTimer>
#include <QEventLoop>
#include <QProcess>
#include <QTimer>
#include <cstdio>
#include <functional>
#include <string>
#include <vector>

namespace ocam::agenttest {

/// Runs the event loop for up to `ms` milliseconds, until `done` holds.
inline bool pumpUntil(const std::function<bool()>& done, int ms) {
    QElapsedTimer timer;
    timer.start();
    while (!done()) {
        if (timer.elapsed() > ms) {
            return false;
        }
        QEventLoop loop;
        QTimer::singleShot(10, &loop, &QEventLoop::quit);
        loop.exec();
    }
    return true;
}

/// An agent: `oxcam-cli mcp --attach ...`, driven over its stdio.
class Agent {
public:
    Agent(const QString& cli, const QStringList& args, const QString& workingDirectory = {}) {
        process_.setProgram(cli);
        process_.setArguments(QStringList{QStringLiteral("mcp"), QStringLiteral("--attach")} +
                              args);
        if (!workingDirectory.isEmpty()) {
            process_.setWorkingDirectory(workingDirectory);
        }
        process_.setProcessChannelMode(QProcess::SeparateChannels);
        QObject::connect(&process_, &QProcess::readyReadStandardOutput, [this] { read(); });
        process_.start();
        process_.waitForStarted(10000);
    }

    ~Agent() {
        if (process_.state() != QProcess::NotRunning) {
            process_.closeWriteChannel();
            pumpUntil([this] { return process_.state() == QProcess::NotRunning; }, 10000);
            if (process_.state() != QProcess::NotRunning) {
                process_.kill();
                process_.waitForFinished(5000);
            }
        }
    }

    Agent(const Agent&) = delete;
    Agent& operator=(const Agent&) = delete;

    void send(const Json& message) { sendLine(message.dump()); }
    void sendLine(const std::string& line) {
        process_.write(QByteArray::fromStdString(line + "\n"));
    }

    static Json call(const Json& id, const std::string& tool, const Json& arguments,
                     const Json& meta = nullptr) {
        Json params{{"name", tool}, {"arguments", arguments}};
        if (!meta.is_null()) {
            params["_meta"] = meta;
        }
        return Json{{"jsonrpc", "2.0"}, {"id", id}, {"method", "tools/call"}, {"params", params}};
    }

    static Json ping(const Json& id) {
        return Json{{"jsonrpc", "2.0"}, {"id", id}, {"method", "ping"}};
    }

    static Json cancel(const Json& id) {
        return Json{{"jsonrpc", "2.0"},
                    {"method", "notifications/cancelled"},
                    {"params", {{"requestId", id}}}};
    }

    static Json initialize(const Json& id) {
        return Json{{"jsonrpc", "2.0"},
                    {"id", id},
                    {"method", "initialize"},
                    {"params",
                     {{"protocolVersion", "2025-06-18"},
                      {"capabilities", Json::object()},
                      {"clientInfo", {{"name", "oxcam-check"}, {"version", "1"}}}}}};
    }

    /// The answer to request `id`, waited for up to `ms`; null when none came.
    Json answer(const Json& id, int ms = 60000) {
        Json found;
        pumpUntil(
            [&] {
                for (auto it = messages_.begin(); it != messages_.end(); ++it) {
                    if (!it->contains("method") && it->contains("id") && it->at("id") == id) {
                        found = *it;
                        messages_.erase(it);
                        return true;
                    }
                }
                return false;
            },
            ms);
        return found;
    }

    /// The progress notifications for `token` so far, in order.
    std::vector<Json> progress(const std::string& token) const {
        std::vector<Json> out;
        for (const Json& m : messages_) {
            if (m.value("method", std::string()) == "notifications/progress" &&
                m.at("params").value("progressToken", std::string()) == token) {
                out.push_back(m.at("params"));
            }
        }
        return out;
    }

    /// Whether a progress notification for `token` came within `ms`.
    bool progressed(const std::string& token, int ms) {
        return pumpUntil([&] { return !progress(token).empty(); }, ms);
    }

    /// Whether oxcam-cli ended within `ms`.
    bool ended(int ms) {
        return pumpUntil([&] { return process_.state() == QProcess::NotRunning; }, ms);
    }

    void kill() {
        process_.kill();
        process_.waitForFinished(5000);
    }

    QProcess& process() { return process_; }

private:
    void read() {
        buffer_ += process_.readAllStandardOutput();
        for (qsizetype end = buffer_.indexOf('\n'); end >= 0; end = buffer_.indexOf('\n')) {
            const QByteArray line = buffer_.left(end);
            buffer_.remove(0, end + 1);
            try {
                messages_.push_back(Json::parse(line.toStdString()));
            } catch (const std::exception&) {
                std::printf("not JSON from oxcam-cli: %s\n", line.left(200).constData());
            }
        }
    }

    QProcess process_;
    QByteArray buffer_;
    std::vector<Json> messages_;
};

/// A tool call's structured content (the CLI's --json envelope), or null.
inline Json structured(const Json& answer) {
    return answer.is_object() && answer.contains("result")
               ? answer.at("result").value("structuredContent", Json())
               : Json();
}

inline bool ok(const Json& answer) {
    const Json s = structured(answer);
    return s.is_object() && s.value("ok", false);
}

/// A tool error's code ("AgentsOff", "NotAllowed", ...), or empty.
inline std::string errorCode(const Json& answer) {
    const Json s = structured(answer);
    return s.is_object() && s.contains("error") && s.at("error").is_object()
               ? s.at("error").value("code", std::string())
               : std::string();
}

/// A tool error's message, or empty.
inline std::string errorText(const Json& answer) {
    const Json s = structured(answer);
    return s.is_object() && s.contains("error") && s.at("error").is_object()
               ? s.at("error").value("message", std::string())
               : std::string();
}

/// A JSON-RPC error's code, or 0.
inline int rpcErrorCode(const Json& answer) {
    return answer.is_object() && answer.contains("error") ? answer.at("error").value("code", 0) : 0;
}

} // namespace ocam::agenttest
