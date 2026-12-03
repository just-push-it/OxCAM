// SPDX-FileCopyrightText: OxCAM contributors
// SPDX-License-Identifier: GPL-3.0-or-later
//
// AI agents in OxCAM's window (ADR-0010 section 5). With Preferences > "Let AI agents connect to
// this window" on (it is off by default), the window listens on a local endpoint that only the
// user's account can open (a Unix domain socket in the user's runtime folder, or a named pipe on
// Windows; never TCP), and `oxcam-cli mcp --attach` bridges an agent to it. The first time an
// agent connects after OxCAM starts, the window asks the user; once allowed, agents may connect
// until OxCAM closes or the user disconnects them from the status bar, which asks again next
// time. Each connection is an MCP session (agent::McpServer) attached to the window: its tools
// act on the window's project on this (the GUI) thread, each edit one step of the window's undo
// stack labelled "Agent: ...".

#pragma once

#include <ocam/agent/McpServer.hpp>

#include <QByteArray>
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

    /// The Preferences setting (off by default).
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
    struct Session {
        QPointer<QLocalSocket> socket;
        std::unique_ptr<agent::McpServer> server;
        QByteArray buffer;
        bool discarding = false;          ///< Dropping a message that is too large.
        std::vector<std::string> waiting; ///< Lines read while the user is asked.
    };

    void listen();
    void stop();
    void writeEndpoint();
    void accept();
    void read(Session& session);
    void take(Session& session, const std::string& line);
    void refuse(Session& session, const std::string& line);
    void ask();
    void answered(bool allow);
    /// Disconnects every agent; `withdraw`: and asks again next time.
    void disconnectAll(bool withdraw);
    void closed(QLocalSocket* socket);
    void updateIndicator();
    void reap();

    QWidget* window_;
    agent::AttachedWindow& attached_;
    int index_;        ///< This window among the process's.
    std::string name_; ///< The endpoint's name.
    std::optional<std::filesystem::path> project_;
    QLocalServer* server_ = nullptr;
    Permission permission_ = Permission::Ask;
    QPointer<QMessageBox> question_;
    std::list<std::unique_ptr<Session>> sessions_;
    /// Sessions whose agent went away, kept until what they ran has stopped.
    std::list<std::unique_ptr<Session>> closing_;
    QTimer* reaper_ = nullptr;
    QWidget* indicator_ = nullptr;
    QLabel* indicatorText_ = nullptr;
    QToolButton* disconnect_ = nullptr;
};

} // namespace ocam::gui
