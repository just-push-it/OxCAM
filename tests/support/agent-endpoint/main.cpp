// SPDX-FileCopyrightText: OxCAM contributors
// SPDX-License-Identifier: GPL-3.0-or-later
//
// oxcam-agent-endpoint-check <oxcam-cli> <project.ocam>: the transport of `oxcam-cli mcp
// --attach` without a window (ADR-0010 section 5), so that it runs where GUI tests do not (the
// Windows named pipe). It listens as OxCAM's window does (QLocalServer, only the user's account,
// the endpoint file), serves the MCP server without a window on it, and drives oxcam-cli
// against it: a session through the pipe or socket, an agent killed in the middle of a
// simulation (the server goes on), and the refusal once it no longer lets agents connect.
// Prints each check; exits 0 when all hold.

#include <ocam/agent/Endpoint.hpp>
#include <ocam/agent/McpServer.hpp>
#include <ocam/foundation/Json.hpp>

#include <QCoreApplication>
#include <QElapsedTimer>
#include <QEventLoop>
#include <QLocalServer>
#include <QLocalSocket>
#include <QPointer>
#include <QProcess>
#include <QTimer>
#include <cstdio>
#include <functional>
#include <list>
#include <memory>

namespace {

using ocam::Json;

bool pumpUntil(const std::function<bool()>& done, int ms) {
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

/// The MCP sessions of the endpoint, one per connection, served as OxCAM's window serves them.
class Endpoint : public QObject {
public:
    explicit Endpoint(const std::string& name) {
        server_.setSocketOptions(QLocalServer::UserAccessOption);
        QLocalServer::removeServer(QString::fromStdString(name));
        listening_ = server_.listen(QString::fromStdString(name));
        connect(&server_, &QLocalServer::newConnection, this, [this] {
            while (QLocalSocket* socket = server_.nextPendingConnection()) {
                auto s = std::make_unique<Session>();
                QPointer<QLocalSocket> to(socket);
                s->socket = socket;
                s->server = std::make_unique<ocam::agent::McpServer>(
                    [this, to](const Json& message) {
                        const QByteArray line =
                            QByteArray::fromStdString(ocam::agent::messageLine(message));
                        QMetaObject::invokeMethod(
                            this,
                            [to, line] {
                                if (to) {
                                    to->write(line);
                                }
                            },
                            Qt::QueuedConnection);
                    },
                    [this](std::function<void()> task) {
                        QMetaObject::invokeMethod(this, std::move(task), Qt::QueuedConnection);
                    });
                Session* raw = s.get();
                connect(socket, &QLocalSocket::readyRead, this, [raw] {
                    raw->buffer += raw->socket->readAll();
                    for (qsizetype end = raw->buffer.indexOf('\n'); end >= 0;
                         end = raw->buffer.indexOf('\n')) {
                        raw->server->receive(raw->buffer.left(end).toStdString());
                        raw->buffer.remove(0, end + 1);
                    }
                });
                connect(socket, &QLocalSocket::disconnected, this, [raw] {
                    raw->server->cancelAll();
                    raw->gone = true;
                });
                sessions_.push_back(std::move(s));
                ++connections_;
            }
        });
    }

    bool listening() const { return listening_; }
    int connections() const { return connections_; }
    /// Sessions whose agent went away and that still run something.
    bool idle() const {
        for (const auto& s : sessions_) {
            if (s->gone && s->server->pending() != 0) {
                return false;
            }
        }
        return true;
    }
    void close() { server_.close(); }

private:
    struct Session {
        QLocalSocket* socket = nullptr;
        std::unique_ptr<ocam::agent::McpServer> server;
        QByteArray buffer;
        bool gone = false;
    };
    QLocalServer server_;
    bool listening_ = false;
    int connections_ = 0;
    std::list<std::unique_ptr<Session>> sessions_;
};

/// An agent: oxcam-cli mcp --attach.
class Agent {
public:
    Agent(const QString& cli, const QStringList& args) {
        process_.setProgram(cli);
        process_.setArguments(QStringList{QStringLiteral("mcp"), QStringLiteral("--attach")} +
                              args);
        QObject::connect(&process_, &QProcess::readyReadStandardOutput, [this] {
            buffer_ += process_.readAllStandardOutput();
            for (qsizetype end = buffer_.indexOf('\n'); end >= 0; end = buffer_.indexOf('\n')) {
                try {
                    messages_.push_back(Json::parse(buffer_.left(end).toStdString()));
                } catch (const std::exception&) {
                    std::printf("not JSON: %s\n", buffer_.left(end).constData());
                }
                buffer_.remove(0, end + 1);
            }
        });
        process_.start();
        process_.waitForStarted(10000);
    }
    ~Agent() {
        if (process_.state() != QProcess::NotRunning) {
            process_.closeWriteChannel();
            pumpUntil([this] { return process_.state() == QProcess::NotRunning; }, 10000);
            process_.kill();
            process_.waitForFinished(5000);
        }
    }
    void send(const Json& m) { process_.write(QByteArray::fromStdString(m.dump() + "\n")); }
    Json call(int id, const std::string& tool, const Json& arguments, const Json& meta = nullptr) {
        Json params{{"name", tool}, {"arguments", arguments}};
        if (!meta.is_null()) {
            params["_meta"] = meta;
        }
        return Json{{"jsonrpc", "2.0"}, {"id", id}, {"method", "tools/call"}, {"params", params}};
    }
    Json answer(int id, int ms = 60000) {
        Json found;
        pumpUntil(
            [&] {
                for (auto it = messages_.begin(); it != messages_.end(); ++it) {
                    if (!it->contains("method") && it->value("id", Json()) == Json(id)) {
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
    bool progressed(int ms) {
        return pumpUntil(
            [&] {
                for (const Json& m : messages_) {
                    if (m.value("method", std::string()) == "notifications/progress") {
                        return true;
                    }
                }
                return false;
            },
            ms);
    }
    void kill() {
        process_.kill();
        process_.waitForFinished(5000);
    }

private:
    QProcess process_;
    QByteArray buffer_;
    std::vector<Json> messages_;
};

bool ok(const Json& answer) {
    return answer.contains("result") &&
           answer.at("result").value("structuredContent", Json::object()).value("ok", false);
}

std::string code(const Json& answer) {
    if (!answer.contains("result")) {
        return {};
    }
    const Json s = answer.at("result").value("structuredContent", Json::object());
    return s.contains("error") ? s.at("error").value("code", std::string()) : std::string();
}

} // namespace

int main(int argc, char** argv) {
    QCoreApplication app(argc, argv);
    if (argc != 3) {
        std::fprintf(stderr, "usage: oxcam-agent-endpoint-check <oxcam-cli> <project.ocam>\n");
        return 2;
    }
    const QString cli = QString::fromLocal8Bit(argv[1]);
    const QString project = QString::fromLocal8Bit(argv[2]);
    int failed = 0;
    auto check = [&](bool good, const char* what) {
        std::printf("%s: %s\n", good ? "ok" : "FAILED", what);
        std::fflush(stdout);
        failed += good ? 0 : 1;
    };

    constexpr int kWindow = 1;
    const std::string name = ocam::agent::endpointName(kWindow);
    ocam::agent::Endpoint file = ocam::agent::currentEndpoint();
    file.window = kWindow;
    file.agents = true;
    file.name = name;
    Endpoint endpoint(name);
    check(endpoint.listening(), "listens on the endpoint");
    ocam::agent::writeEndpoint(file);
    {
        Agent agent(cli, {});
        agent.send(Json{{"jsonrpc", "2.0"}, {"id", 1}, {"method", "ping"}});
        check(agent.answer(1).contains("result"), "a ping goes through the endpoint");
        check(endpoint.connections() == 1, "oxcam-cli connected to it");
        agent.send(agent.call(2, "open", {{"path", project.toStdString()}}));
        check(ok(agent.answer(2)), "a project opens through it");
        agent.send(agent.call(3, "simulate", {{"resolution", 0.1}}, {{"progressToken", "s"}}));
        check(agent.progressed(60000), "progress comes through it");
        agent.kill();
        check(pumpUntil([&] { return endpoint.idle(); }, 60000),
              "an agent killed during a simulation: what it ran stops");
    }
    {
        Agent agent(cli, {});
        agent.send(Json{{"jsonrpc", "2.0"}, {"id", 1}, {"method", "ping"}});
        check(agent.answer(1).contains("result"), "the endpoint goes on after that");
        check(endpoint.connections() == 2, "a second connection");
    }
    // No longer letting agents connect: oxcam-cli says so.
    endpoint.close();
    file.agents = false;
    ocam::agent::writeEndpoint(file);
    {
        Agent agent(cli, {});
        agent.send(agent.call(1, "query", {{"command", "project.get"}}));
        check(code(agent.answer(1)) == "AgentsOff", "with agents off, AgentsOff");
    }
    ocam::agent::removeEndpoint(kWindow);
    check(ocam::agent::listEndpoints().empty(), "the endpoint file is removed");
    std::printf("%s\n", failed == 0 ? "endpoint check: passed" : "endpoint check: failed");
    return failed == 0 ? 0 : 1;
}
