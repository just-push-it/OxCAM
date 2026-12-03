// SPDX-FileCopyrightText: OxCAM contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#include "AgentLink.hpp"

#include <ocam/agent/Endpoint.hpp>
#include <ocam/foundation/Json.hpp>
#include <ocam/foundation/Log.hpp>

#include <QHBoxLayout>
#include <QLabel>
#include <QLocalServer>
#include <QLocalSocket>
#include <QMessageBox>
#include <QPushButton>
#include <QSettings>
#include <QTimer>
#include <QToolButton>
#include <algorithm>
#include <atomic>

namespace ocam::gui {

namespace {

const QString kSettingKey = QStringLiteral("agents/allowConnections");

/// The largest message an agent may send: a project's edits are far smaller.
constexpr qsizetype kMaxMessage = qsizetype{64} << 20;

std::string utf8(const std::filesystem::path& path) {
    const std::u8string text = path.u8string();
    return std::string(text.begin(), text.end());
}

std::atomic<int> gWindows{0};

/// initialize, ping, tools/list and notifications/initialized.
bool handshake(const std::string& line) {
    try {
        const Json message = Json::parse(line);
        const std::string method =
            message.is_object() ? message.value("method", std::string()) : std::string();
        return method == "initialize" || method == "ping" || method == "tools/list" ||
               method == "notifications/initialized";
    } catch (const std::exception&) {
        return false;
    }
}

} // namespace

AgentLink::AgentLink(QWidget* window, agent::AttachedWindow& attached)
    : QObject(window), window_(window), attached_(attached), index_(++gWindows) {
    indicator_ = new QWidget;
    auto* row = new QHBoxLayout(indicator_);
    row->setContentsMargins(0, 0, 0, 0);
    indicatorText_ = new QLabel;
    indicatorText_->setObjectName(QStringLiteral("agentIndicator"));
    disconnect_ = new QToolButton;
    disconnect_->setObjectName(QStringLiteral("agentDisconnect"));
    disconnect_->setText(tr("Disconnect"));
    disconnect_->setToolTip(tr("Disconnect AI agents from this window. The next agent that "
                               "connects is asked about again."));
    row->addWidget(indicatorText_);
    row->addWidget(disconnect_);
    indicator_->hide();
    connect(disconnect_, &QToolButton::clicked, this, [this] { disconnectAll(true); });

    reaper_ = new QTimer(this);
    reaper_->setInterval(100);
    connect(reaper_, &QTimer::timeout, this, &AgentLink::reap);

    try {
        name_ = agent::endpointName(index_);
        agent::listEndpoints(); // removes what windows that crashed left
    } catch (const std::exception& e) {
        logWarn("AI agents cannot connect to this window: {}", e.what());
    }
    applySettings();
}

AgentLink::~AgentLink() {
    // What agents run stops before the window goes.
    for (auto& s : sessions_) {
        s->server->cancelAll();
    }
    sessions_.clear();
    closing_.clear();
    stop();
    try {
        agent::removeEndpoint(index_);
    } catch (const std::exception&) {
        // No folder: nothing to remove.
    }
}

bool AgentLink::allowedInSettings() {
    return QSettings().value(kSettingKey, false).toBool();
}

void AgentLink::setAllowedInSettings(bool on) {
    QSettings().setValue(kSettingKey, on);
}

void AgentLink::applySettings() {
    if (allowedInSettings()) {
        listen();
    } else {
        stop();
    }
    writeEndpoint();
}

void AgentLink::setProject(const std::optional<std::filesystem::path>& project) {
    if (project != project_) {
        project_ = project;
        writeEndpoint();
    }
}

void AgentLink::listen() {
    if (server_ || name_.empty()) {
        return;
    }
    server_ = new QLocalServer(this);
    // Only the user's account may open it.
    server_->setSocketOptions(QLocalServer::UserAccessOption);
    const QString name = QString::fromStdString(name_);
    QLocalServer::removeServer(name); // a crashed process's, of the same id
    if (!server_->listen(name)) {
        logWarn("AI agents cannot connect to this window: {}",
                server_->errorString().toStdString());
        emit message(tr("AI agents cannot connect: %1").arg(server_->errorString()));
        delete server_;
        server_ = nullptr;
        return;
    }
    connect(server_, &QLocalServer::newConnection, this, &AgentLink::accept);
}

void AgentLink::stop() {
    disconnectAll(true);
    if (server_) {
        server_->close();
        delete server_;
        server_ = nullptr;
    }
}

void AgentLink::writeEndpoint() {
    if (name_.empty()) {
        return;
    }
    agent::Endpoint e = agent::currentEndpoint();
    e.window = index_;
    e.project = project_ ? utf8(*project_) : std::string();
    e.agents = server_ != nullptr;
    e.name = name_;
    try {
        agent::writeEndpoint(e);
    } catch (const std::exception& error) {
        logWarn("cannot write this window's endpoint file: {}", error.what());
    }
}

void AgentLink::accept() {
    while (QLocalSocket* socket = server_->nextPendingConnection()) {
        auto session = std::make_unique<Session>();
        session->socket = socket;
        QPointer<QLocalSocket> to(socket);
        // Answers may come from a worker thread: they are written here, on the GUI thread.
        auto send = [this, to](const Json& message) {
            QByteArray line = QByteArray::fromStdString(agent::messageLine(message));
            QMetaObject::invokeMethod(
                this,
                [to, line] {
                    if (to) {
                        to->write(line);
                    }
                },
                Qt::QueuedConnection);
        };
        auto post = [this](std::function<void()> task) {
            QMetaObject::invokeMethod(this, std::move(task), Qt::QueuedConnection);
        };
        session->server = std::make_unique<agent::McpServer>(send, post, &attached_);
        Session* s = session.get();
        sessions_.push_back(std::move(session));
        connect(socket, &QLocalSocket::readyRead, this, [this, s] { read(*s); });
        connect(socket, &QLocalSocket::disconnected, this, [this, socket] { closed(socket); });
        if (permission_ == Permission::Ask) {
            ask();
        }
        updateIndicator();
        read(*s);
    }
}

void AgentLink::read(Session& session) {
    if (!session.socket) {
        return;
    }
    session.buffer += session.socket->readAll();
    for (;;) {
        const qsizetype end = session.buffer.indexOf('\n');
        if (end < 0) {
            if (session.buffer.size() > kMaxMessage) {
                // Too large: dropped up to its end, and answered as a parse error.
                session.discarding = true;
                session.buffer.clear();
            }
            return;
        }
        std::string line = session.buffer.left(end).toStdString();
        session.buffer.remove(0, end + 1);
        if (session.discarding) {
            session.discarding = false;
            line = "{"; // not JSON: answered with a parse error
        }
        switch (permission_) {
        case Permission::Allowed:
            take(session, line);
            break;
        case Permission::Ask:
        case Permission::Asking:
            // The handshake goes on while the user is asked: it tells nothing of the project.
            // Tool calls wait for the answer.
            if (handshake(line)) {
                take(session, line);
            } else {
                session.waiting.push_back(std::move(line));
            }
            break;
        case Permission::Denied:
            refuse(session, line);
            break;
        }
    }
}

void AgentLink::take(Session& session, const std::string& line) {
    session.server->receive(line);
}

void AgentLink::refuse(Session& session, const std::string& line) {
    Json message;
    try {
        message = Json::parse(line);
    } catch (const Json::parse_error&) {
        session.server->receive(line); // answered as a parse error
        return;
    }
    const auto answer = agent::refusalAnswer(
        message, "NotAllowed",
        "the user did not let AI agents connect to this OxCAM window. They can allow it again by "
        "turning Preferences > Let AI agents connect to this window off and on, or by "
        "starting OxCAM again",
        true);
    if (answer && session.socket) {
        session.socket->write(QByteArray::fromStdString(agent::messageLine(*answer)));
    }
}

void AgentLink::ask() {
    permission_ = Permission::Asking;
    auto* box = new QMessageBox(QMessageBox::Question, tr("AI agent"),
                                tr("An AI agent asks to connect to this window."),
                                QMessageBox::NoButton, window_);
    box->setObjectName(QStringLiteral("agentPermission"));
    box->setInformativeText(
        tr("A program of yours started `oxcam-cli mcp --attach`. Once allowed, AI agents can read "
           "the project open here, change it (each change is a step you can undo, named "
           "\"Agent: ...\"), save it and take screenshots of this window, until OxCAM closes or "
           "you disconnect them from the status bar."));
    QPushButton* allow = box->addButton(tr("Allow"), QMessageBox::AcceptRole);
    box->addButton(tr("Don't Allow"), QMessageBox::RejectRole);
    box->setDefaultButton(allow);
    box->setAttribute(Qt::WA_DeleteOnClose);
    box->setWindowModality(Qt::NonModal);
    connect(box, &QMessageBox::finished, this,
            [this, box, allow] { answered(box->clickedButton() == allow); });
    question_ = box;
    box->show();
}

void AgentLink::answered(bool allow) {
    if (permission_ != Permission::Asking) {
        return; // disconnected meanwhile
    }
    permission_ = allow ? Permission::Allowed : Permission::Denied;
    for (auto& s : sessions_) {
        std::vector<std::string> waiting;
        waiting.swap(s->waiting);
        for (const std::string& line : waiting) {
            if (allow) {
                take(*s, line);
            } else {
                refuse(*s, line);
            }
        }
    }
    if (!allow) {
        emit message(tr("AI agents are not allowed to connect to this window."));
    }
    updateIndicator();
}

void AgentLink::disconnectAll(bool withdraw) {
    if (withdraw) {
        permission_ = Permission::Ask;
    }
    if (question_) {
        question_->close(); // unanswered: no longer asked
    }
    for (auto& s : sessions_) {
        s->server->cancelAll();
        if (s->socket) {
            disconnect(s->socket, nullptr, this, nullptr);
            s->socket->disconnectFromServer();
            s->socket->deleteLater();
        }
        closing_.push_back(std::move(s));
    }
    sessions_.clear();
    if (!closing_.empty()) {
        reaper_->start();
    }
    updateIndicator();
}

void AgentLink::closed(QLocalSocket* socket) {
    // The agent went away, maybe in the middle of a request: what it ran stops, the window goes
    // on.
    const auto it = std::find_if(sessions_.begin(), sessions_.end(),
                                 [&](const auto& s) { return s->socket == socket; });
    if (it == sessions_.end()) {
        return;
    }
    (*it)->server->cancelAll();
    disconnect(socket, nullptr, this, nullptr);
    socket->deleteLater();
    closing_.push_back(std::move(*it));
    sessions_.erase(it);
    reaper_->start();
    updateIndicator();
}

void AgentLink::reap() {
    closing_.remove_if([](const auto& s) { return s->server->pending() == 0; });
    if (closing_.empty()) {
        reaper_->stop();
    }
}

void AgentLink::updateIndicator() {
    const auto connected = static_cast<int>(sessions_.size());
    if (permission_ == Permission::Allowed && connected > 0) {
        indicatorText_->setText(connected == 1 ? tr("AI agent connected")
                                               : tr("%n AI agents connected", "", connected));
    } else if (permission_ == Permission::Allowed) {
        indicatorText_->setText(tr("AI agents allowed"));
    } else if (permission_ == Permission::Asking) {
        indicatorText_->setText(tr("AI agent asking to connect"));
    }
    indicator_->setVisible(permission_ == Permission::Allowed || permission_ == Permission::Asking);
}

} // namespace ocam::gui
