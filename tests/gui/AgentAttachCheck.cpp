// SPDX-FileCopyrightText: OxCAM contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#include "AgentAttachCheck.hpp"

#include "AgentLink.hpp"
#include "MainWindow.hpp"
#include "OcctView.hpp"
#include "probes/Probes.hpp"

#include <ocam/agent/Endpoint.hpp>
#include <ocam/document/ProjectLock.hpp>
#include <ocam/foundation/Json.hpp>

#include <QApplication>
#include <QElapsedTimer>
#include <QEventLoop>
#include <QImage>
#include <QMessageBox>
#include <QProcess>
#include <QSettings>
#include <QTimer>
#include <QTreeWidget>
#include <QTreeWidgetItemIterator>
#include <cstdio>
#include <filesystem>
#include <functional>
#include <set>

namespace ocam::gui {

namespace {

std::string utf8(const std::filesystem::path& path) {
    const std::u8string text = path.u8string();
    return std::string(text.begin(), text.end());
}

/// Runs the event loop for `ms` milliseconds, or until `done` holds.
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

/// An agent: `oxcam-cli mcp --attach ...`, driven over its stdio.
class Agent {
public:
    Agent(const QString& cli, const QStringList& args) {
        process_.setProgram(cli);
        process_.setArguments(QStringList{QStringLiteral("mcp"), QStringLiteral("--attach")} +
                              args);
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

    void send(const Json& message) { sendLine(message.dump()); }
    void sendLine(const std::string& line) {
        process_.write(QByteArray::fromStdString(line + "\n"));
    }

    Json call(int id, const std::string& tool, const Json& arguments, const Json& meta = nullptr) {
        Json params{{"name", tool}, {"arguments", arguments}};
        if (!meta.is_null()) {
            params["_meta"] = meta;
        }
        return Json{{"jsonrpc", "2.0"}, {"id", id}, {"method", "tools/call"}, {"params", params}};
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

    /// Whether a progress notification for `token` came.
    bool progressed(const std::string& token, int ms) {
        return pumpUntil(
            [&] {
                for (const Json& m : messages_) {
                    if (m.value("method", std::string()) == "notifications/progress" &&
                        m.at("params").value("progressToken", std::string()) == token) {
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
                std::printf("not JSON from oxcam-cli: %s\n", line.constData());
            }
        }
    }

    QProcess process_;
    QByteArray buffer_;
    std::vector<Json> messages_;
};

Json initialize(int id) {
    return Json{{"jsonrpc", "2.0"},
                {"id", id},
                {"method", "initialize"},
                {"params",
                 {{"protocolVersion", "2025-06-18"},
                  {"capabilities", Json::object()},
                  {"clientInfo", {{"name", "oxcam-gui-test"}, {"version", "1"}}}}}};
}

Json structured(const Json& answer) {
    return answer.is_object() && answer.contains("result")
               ? answer.at("result").value("structuredContent", Json())
               : Json();
}

std::string errorCode(const Json& answer) {
    const Json s = structured(answer);
    return s.is_object() && s.contains("error") ? s.at("error").value("code", std::string())
                                                : std::string();
}

/// The picture of a screenshot's answer (its image content).
QImage picture(const Json& answer) {
    if (!answer.is_object() || !answer.contains("result")) {
        return {};
    }
    for (const Json& c : answer.at("result").value("content", Json::array())) {
        if (c.value("type", std::string()) == "image") {
            const QByteArray png =
                QByteArray::fromBase64(QByteArray::fromStdString(c.at("data").get<std::string>()));
            return QImage::fromData(png, "PNG");
        }
    }
    return {};
}

/// How many colours an image has (a blank one has one or two).
int colours(const QImage& image) {
    std::set<QRgb> seen;
    for (int y = 0; y < image.height(); y += 4) {
        for (int x = 0; x < image.width(); x += 4) {
            seen.insert(image.pixel(x, y));
            if (seen.size() > 64) {
                return 64;
            }
        }
    }
    return static_cast<int>(seen.size());
}

bool treeShows(QWidget& window, const QString& text) {
    for (QTreeWidget* tree : window.findChildren<QTreeWidget*>()) {
        for (QTreeWidgetItemIterator it(tree); *it; ++it) {
            if ((*it)->text(0).contains(text)) {
                return true;
            }
        }
    }
    return false;
}

const agent::Endpoint* thisWindow(const std::vector<agent::Endpoint>& all) {
    const agent::Endpoint me = agent::currentEndpoint();
    for (const agent::Endpoint& e : all) {
        if (e.pid == me.pid) {
            return &e;
        }
    }
    return nullptr;
}

} // namespace

int agentAttachTest(MainWindow& window, const QString& cli) {
    using namespace ocam;
    test::MainWindowProbe probe(window);
    test::AgentLinkProbe link(probe.agentLink());
    int failed = 0;
    auto check = [&](bool ok, const std::string& what) {
        std::printf("%s: %s\n", ok ? "ok" : "FAILED", what.c_str());
        std::fflush(stdout);
        failed += ok ? 0 : 1;
    };

    const document::Document& doc = *probe.document();
    if (!doc.path() || doc.project().setups.empty() ||
        doc.project().setups.front().operations.empty()) {
        std::fprintf(stderr, "the project needs a file and an operation\n");
        return 2;
    }
    const std::filesystem::path to = *doc.path();
    const QString copy = QString::fromStdU16String(to.u16string());
    const std::string project = utf8(to);
    std::error_code ec;
    const std::string operation = doc.project().setups.front().operations.front().name;

    // -- Off by default: not listening, and a refusal that says how to turn it on.
    check(!link.listening(), "off by default: the window does not listen");
    {
        const auto all = agent::listEndpoints();
        const agent::Endpoint* me = thisWindow(all);
        check(me && !me->agents, "the window's endpoint file says agents may not connect");
        check(me && std::filesystem::equivalent(to,
                                                std::filesystem::path(std::u8string(
                                                    me->project.begin(), me->project.end())),
                                                ec),
              "the window's endpoint file names its project");
        Agent agent(cli, {});
        agent.send(initialize(1));
        agent.send(agent.call(2, "query", {{"command", "project.get"}}));
        const Json refused = agent.answer(2);
        check(errorCode(refused) == "AgentsOff",
              "with the setting off, a tool call gets AgentsOff");
        check(refused.dump().find("Let AI agents connect to this window") != std::string::npos,
              "the refusal names the setting");
    }

    // -- On: the first agent is asked about; the handshake goes on meanwhile.
    QSettings().setValue(QStringLiteral("agents/allowConnections"), true);
    probe.agentLink().applySettings();
    check(link.listening(), "with the setting on, the window listens");
    {
        const auto all = agent::listEndpoints();
        const agent::Endpoint* me = thisWindow(all);
        check(me && me->agents, "the endpoint file says agents may connect");
    }
    {
        Agent agent(cli, {QStringLiteral("--window"), copy});
        agent.send(initialize(1));
        const Json hello = agent.answer(1, 20000);
        check(hello.contains("result") &&
                  hello.at("result").value("instructions", std::string()).find("Attached") !=
                      std::string::npos,
              "initialize is answered, attached, while the user is asked");
        check(link.question() != nullptr, "the window asks the user");
        check(link.indicatorShown(), "the status bar shows the agent asking");
        agent.send(agent.call(2, "query", {{"command", "project.get"}}));
        check(agent.answer(2, 500).is_null(), "a tool call waits for the user's answer");
        link.answer(true);
        const Json summary = agent.answer(2);
        check(structured(summary).value("ok", false), "allowed: the query is answered");
        check(link.indicatorText().contains(QStringLiteral("connected")),
              "the status bar says an agent is connected");
        check(link.question() == nullptr, "the question is gone");

        // A malformed message: answered, and the session goes on.
        agent.sendLine("{not json");
        agent.send(Json{{"jsonrpc", "2.0"}, {"id", 3}, {"method", "ping"}});
        check(agent.answer(3).contains("result"), "after a malformed message, a ping is answered");

        // An edit: one undo step of the window's, the agent's.
        agent.send(agent.call(4, "edit",
                              {{"command", "operation.set"},
                               {"args", {{"operation", operation}, {"name", "Agent pocket"}}}}));
        const Json edited = agent.answer(4);
        check(structured(edited).value("ok", false), "the edit is done");
        check(doc.undoLabel() == "Agent: Edit operation",
              "its undo step is \"Agent: Edit operation\": " + doc.undoLabel());
        pumpUntil([&] { return treeShows(window, QStringLiteral("Agent pocket")); }, 5000);
        check(treeShows(window, QStringLiteral("Agent pocket")), "the window shows the edit");
        agent.send(agent.call(5, "edit",
                              {{"command", "operation.set"},
                               {"label", "Rename back"},
                               {"args", {{"operation", "Agent pocket"}, {"name", operation}}}}));
        agent.answer(5);
        check(doc.undoLabel() == "Agent: Rename back",
              "a label given is the step's: " + doc.undoLabel());
        agent.send(agent.call(6, "undo", Json::object()));
        check(structured(agent.answer(6)).value("ok", false), "undo is done");
        pumpUntil([&] { return treeShows(window, QStringLiteral("Agent pocket")); }, 5000);
        check(doc.project().setups.front().operations.front().name == "Agent pocket",
              "undo takes the window's last step back");
        check(treeShows(window, QStringLiteral("Agent pocket")), "the window shows the undo");
        agent.send(agent.call(70, "save", Json::object()));
        check(structured(agent.answer(70)).value("ok", false) && !doc.isModified(),
              "save writes the window's project");
        check(!window.windowTitle().contains(QLatin1Char('*')), "the window shows it saved");
        agent.send(agent.call(7, "open", {{"path", project}}));
        check(errorCode(agent.answer(7)) == "InvalidArgument", "open is refused when attached");

        // select and get_selection: what the agent picks shows in the window.
        agent.send(
            agent.call(8, "query",
                       {{"command", "model.faces"},
                        {"args", {{"model", doc.project().models.front().name}, {"limit", 2}}}}));
        const Json faces = structured(agent.answer(8));
        std::string face;
        if (faces.contains("result") && !faces.at("result").value("faces", Json::array()).empty()) {
            face = faces.at("result").at("faces").at(0).value("id", std::string());
        }
        check(!face.empty(), "model.faces gives a geometry id");
        agent.send(agent.call(
            9, "select",
            {{"item", doc.project().setups.front().name}, {"geometry", Json::array({face})}}));
        const Json selected = structured(agent.answer(9));
        check(selected.value("ok", false), "select is done");
        check(probe.view()->selectedShapes().size() == 1, "the view shows the picked face");
        agent.send(agent.call(10, "get_selection", Json::object()));
        const Json selection = structured(agent.answer(10));
        const Json item =
            selection.contains("result") ? selection.at("result").value("item", Json()) : Json();
        check(item.is_object() && item.value("kind", std::string()) == "setup" &&
                  selection.at("result").value("geometry", Json()) == Json::array({face}),
              "get_selection gives what was selected: " + selection.dump());

        // Screenshots: the window and its 3D view, as the user sees them.
        const std::filesystem::path shotFile = to.parent_path() / "agent-window.png";
        agent.send(agent.call(11, "screenshot", {{"path", utf8(shotFile)}}));
        const QImage shot = picture(agent.answer(11));
        check(QImage(QString::fromStdU16String(shotFile.u16string())) == shot,
              "the screenshot is written to the path given");
        const qreal ratio = window.devicePixelRatioF();
        check(!shot.isNull() && std::abs(shot.width() - window.width() * ratio) <= 2 &&
                  colours(shot) > 8,
              "the window's screenshot is the window");
        agent.send(agent.call(12, "screenshot", {{"view", true}}));
        const QImage view = picture(agent.answer(12));
        check(!view.isNull() && std::abs(view.width() - probe.view()->width() * ratio) <= 2 &&
                  colours(view) > 8,
              "the view's screenshot is the view");

        // A long tool: progress, then cancelled; requests are answered meanwhile.
        agent.send(
            agent.call(13, "simulate", {{"resolution", 0.1}}, {{"progressToken", "sim-13"}}));
        check(agent.progressed("sim-13", 60000), "the simulation reports progress");
        agent.send(Json{{"jsonrpc", "2.0"}, {"id", 14}, {"method", "ping"}});
        check(agent.answer(14, 5000).contains("result"), "a ping is answered while it runs");
        agent.send(agent.call(15, "query", {{"command", "project.get"}}));
        check(structured(agent.answer(15, 5000)).value("ok", false),
              "a query is answered while it runs");
        agent.send(Json{{"jsonrpc", "2.0"},
                        {"method", "notifications/cancelled"},
                        {"params", {{"requestId", 13}}}});
        check(agent.answer(13, 3000).is_null(), "a cancelled simulation is not answered");

        // The agent goes away in the middle of a request: the window goes on.
        agent.send(
            agent.call(16, "simulate", {{"resolution", 0.1}}, {{"progressToken", "sim-16"}}));
        agent.progressed("sim-16", 60000);
        agent.kill();
        check(pumpUntil([&] { return link.connected() == 0 && link.closing() == 0; }, 60000),
              "an agent killed during a simulation: its session ends");
    }
    {
        // Allowed until disconnected: the next agent is not asked about.
        Agent agent(cli, {});
        agent.send(initialize(1));
        agent.send(agent.call(2, "query", {{"command", "project.get"}}));
        check(structured(agent.answer(2, 20000)).value("ok", false),
              "the next agent is answered without asking");
        check(link.question() == nullptr, "and the user is not asked again");

        // Disconnect in the status bar: the agent goes, and the next connection is asked about.
        link.clickDisconnect();
        check(pumpUntil([&] { return link.connected() == 0; }, 5000),
              "Disconnect ends the agent's session");
        check(!link.indicatorShown(), "the indicator goes");
        QApplication::processEvents();
        agent.send(agent.call(3, "query", {{"command", "project.get"}}));
        check(pumpUntil([&] { return link.question() != nullptr; }, 20000),
              "after Disconnect, the window asks again");
        link.answer(false);
        const Json refused = agent.answer(3);
        check(errorCode(refused) == "NotAllowed", "the user's No: the call gets NotAllowed");
    }

    // The setting off again: no longer listening, and the endpoint file says so.
    QSettings().setValue(QStringLiteral("agents/allowConnections"), false);
    probe.agentLink().applySettings();
    check(!link.listening(), "the setting off: the window stops listening");
    {
        const auto all = agent::listEndpoints();
        const agent::Endpoint* me = thisWindow(all);
        check(me && !me->agents, "and its endpoint file says so");
    }
    return failed == 0 ? 0 : 16;
}

} // namespace ocam::gui
