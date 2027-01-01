// SPDX-FileCopyrightText: OxCAM contributors
// SPDX-License-Identifier: GPL-3.0-or-later
//
// AI agents in OxCAM's window (ADR-0010 section 5). With Preferences > "Let AI agents connect to
// this window" on (it is off by default), the window listens on a local endpoint that only the
// user's account can open (a Unix domain socket in the user's runtime folder, or a named pipe on
// Windows that turns away clients from the network; never TCP), and `oxcam-cli mcp --attach`
// bridges an agent to it. The setting is read again while the window runs, so turning it off in
// any OxCAM window stops every one. The first time an agent connects after OxCAM starts, the
// window asks the user, naming the program that connected; once allowed, agents may connect
// until OxCAM closes or the user disconnects them from the status bar, which asks again next
// time. Each connection is an MCP session (agent::McpServer) attached to the window: its tools
// act on the window's project on this (the GUI) thread, each edit one step of the window's undo
// stack labelled "Agent: ...".

#pragma once

#include <ocam/agent/Endpoint.hpp>
#include <ocam/agent/McpServer.hpp>

#include <QByteArray>
#include <QElapsedTimer>
#include <QObject>
#include <QPointer>
#include <filesystem>
#include <list>
#include <memory>
#include <optional>
#include <string>
#include <vector>

class QLabel;
class QLocalServer;
class QLocalSocket;
class QMessageBox;
class QTimer;
class QToolButton;
class QWidget;

namespace ocam::gui {

namespace test {
class AgentLinkProbe;
}

class AgentLink : public QObject {
    Q_OBJECT
    friend class test::AgentLinkProbe;

public:
    /// `window` is where the question and the status bar show; `attached` is what the sessions
    /// act on. Both outlive this.
    AgentLink(QWidget* window, agent::AttachedWindow& attached);
    ~AgentLink() override;

    /// The Preferences setting (off by default), as stored now: another OxCAM may change it.
    static bool allowedInSettings();
    static void setAllowedInSettings(bool on);

    /// Listens, or stops and disconnects every agent, as the setting says.
    void applySettings();
    /// The window's project changed (opened, saved as): `oxcam-cli mcp --attach --window` finds
    /// the window by it.
    void setProject(const std::optional<std::filesystem::path>& project);

    /// The status bar's indicator: shows while agents are connected or allowed, with a button
    /// that disconnects them.
    QWidget* indicator() const { return indicator_; }

signals:
    /// Something to tell the user in the status bar.
    void message(const QString& text);

private:
    enum class Permission { Ask, Asking, Allowed, Denied };
    struct Waiting {
        std::string line;
        qint64 since = 0; ///< clock_ when it came.
    };
    struct Session {
        QPointer<QLocalSocket> socket;
        std::unique_ptr<agent::McpServer> server;
        agent::Peer peer;
        QByteArray buffer;
        bool discarding = false;      ///< Dropping a message that is too large.
        std::vector<Waiting> waiting; ///< Tool calls read while the user is asked.
        std::size_t waitingBytes = 0;
    };

    void listen();
    void stop();
    void writeEndpoint();
    void accept();
    void read(Session& session);
    /// Hands a line to the session's server; false when the setting was turned off meanwhile.
    bool take(Session& session, const std::string& line);
    /// Answers a request with a tool error `code`, without running it.
    void refuse(Session& session, const std::string& line, const char* code,
                const std::string& text);
    void ask();
    void updateQuestion();
    void answered(bool allow);
    /// Disconnects every agent; `withdraw`: and asks again next time.
    void disconnectAll(bool withdraw);
    void closed(QLocalSocket* socket);
    void updateIndicator();
    void reap();
    /// Every half second: the setting as stored, and tool calls that waited too long for the
    /// user's answer.
    void tick();

    QWidget* window_;
    agent::AttachedWindow& attached_;
    int index_;        ///< This window among the process's.
    std::string name_; ///< The endpoint's name.
    std::optional<std::filesystem::path> project_;
    QLocalServer* server_ = nullptr;
    bool settingOn_ = false; ///< The setting as last applied.
    std::string problem_;    ///< Why it could not listen.
    Permission permission_ = Permission::Ask;
    QPointer<QMessageBox> question_;
    std::list<std::unique_ptr<Session>> sessions_;
    /// Sessions whose agent went away, kept until what they ran has stopped.
    std::list<std::unique_ptr<Session>> closing_;
    QTimer* reaper_ = nullptr;
    QTimer* tick_ = nullptr;
    QElapsedTimer clock_;
    /// How long a tool call waits for the user's answer before it is refused.
    int promptWaitMs_ = 120000;
    QWidget* indicator_ = nullptr;
    QLabel* indicatorText_ = nullptr;
    QToolButton* disconnect_ = nullptr;
};

} // namespace ocam::gui
