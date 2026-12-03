// SPDX-FileCopyrightText: OxCAM contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#include "AgentLink.hpp"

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

/// The largest message an allowed agent may send: a project's edits are far smaller.
constexpr qsizetype kMaxMessage = qsizetype{64} << 20;
/// Before the user allows it: the handshake and a few tool calls.
constexpr qsizetype kMaxMessageAsking = qsizetype{1} << 20;
constexpr std::size_t kMaxWaiting = 16;
constexpr std::size_t kMaxWaitingBytes = std::size_t{1} << 20;
/// Agents connected at once.
constexpr std::size_t kMaxSessions = 8;

std::string utf8(const std::filesystem::path& path) {
    const std::u8string text = path.u8string();
    return std::string(text.begin(), text.end());
}

QString fromUtf8(const std::string& text) {
    return QString::fromUtf8(text.data(), static_cast<qsizetype>(text.size()));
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

/// "oxcam-cli (process 12), started by claude (process 10)".
QString describe(const agent::Peer& peer) {
    const auto name = [](const std::string& program) {
        if (program.empty()) {
            return AgentLink::tr("an unknown program");
        }
        const std::filesystem::path p(std::u8string(program.begin(), program.end()));
        return fromUtf8(utf8(p.filename()));
    };
    if (peer.pid <= 0) {
        return AgentLink::tr("an unknown program");
    }
    QString text = AgentLink::tr("%1 (process %2)").arg(name(peer.program)).arg(peer.pid);
    if (peer.parentPid > 0) {
        text = AgentLink::tr("%1, started by %2 (process %3)")
                   .arg(text, name(peer.parent))
                   .arg(peer.parentPid);
    }
    return text;
}

} // namespace

AgentLink::AgentLink(QWidget* window, agent::AttachedWindow& attached)
    : QObject(window), window_(window), attached_(attached), index_(++gWindows) {
    clock_.start();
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
    tick_ = new QTimer(this);
    tick_->setInterval(500);
    connect(tick_, &QTimer::timeout, this, &AgentLink::tick);

    try {
        agent::listEndpoints(); // removes what windows that crashed left
    } catch (const std::exception& e) {
        logWarn("AI agents cannot connect to this window: {}", e.what());
    }
    applySettings();
    tick_->start();
}

AgentLink::~AgentLink() {
    tick_->stop();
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
    QSettings settings;
    settings.sync(); // what another OxCAM stored meanwhile
    return settings.value(kSettingKey, false).toBool();
}

void AgentLink::setAllowedInSettings(bool on) {
    QSettings().setValue(kSettingKey, on);
}

void AgentLink::applySettings() {
    settingOn_ = allowedInSettings();
    if (settingOn_) {
        listen();
    } else {
        stop();
    }
    writeEndpoint();
}

void AgentLink::tick() {
    if (allowedInSettings() != settingOn_) {
        applySettings();
    }
    if (permission_ != Permission::Ask && permission_ != Permission::Asking) {
        return;
    }
    // Tool calls do not wait for the user forever: past the time, they are refused, and the
    // agent may try again.
    const qint64 now = clock_.elapsed();
    for (auto& s : sessions_) {
        std::vector<Waiting> kept;
        for (Waiting& w : s->waiting) {
            if (now - w.since < promptWaitMs_) {
                kept.push_back(std::move(w));
                continue;
            }
            s->waitingBytes -= std::min(s->waitingBytes, w.line.size());
            refuse(*s, w.line, "WaitingForUser",
                   "the user has not answered yet whether AI agents may connect to this OxCAM "
                   "window: ask them to answer the question in the window, then try again");
        }
        s->waiting.swap(kept);
    }
}

void AgentLink::setProject(const std::optional<std::filesystem::path>& project) {
    if (project != project_) {
        project_ = project;
        writeEndpoint();
    }
}

void AgentLink::listen() {
    if (server_) {
        return;
    }
    problem_.clear();
    try {
        // A new name each time: on Windows its random part keeps anyone from making it first.
        name_ = agent::endpointName(index_);
    } catch (const std::exception& e) {
        problem_ = e.what();
        logWarn("AI agents cannot connect to this window: {}", problem_);
        emit message(tr("AI agents cannot connect: %1").arg(fromUtf8(problem_)));
        return;
    }
    server_ = new QLocalServer(this);
    // Only the user's account may open it.
    server_->setSocketOptions(QLocalServer::UserAccessOption);
    const QString name = QString::fromStdString(name_);
    QLocalServer::removeServer(name); // a crashed process's socket, of the same id
    if (!server_->listen(name)) {
        problem_ = server_->errorString().toStdString();
        logWarn("AI agents cannot connect to this window: {}", problem_);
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
        // Maybe called from its own newConnection: it goes once that has returned.
        server_->deleteLater();
        server_ = nullptr;
    }
}

void AgentLink::writeEndpoint() {
    agent::Endpoint e = agent::currentEndpoint();
    e.window = index_;
    e.project = project_ ? utf8(*project_) : std::string();
    e.agents = server_ != nullptr;
    e.name = server_ ? name_ : std::string();
    e.problem = settingOn_ && !server_ ? problem_ : std::string();
    try {
        agent::writeEndpoint(e);
    } catch (const std::exception& error) {
        logWarn("cannot write this window's endpoint file: {}", error.what());
    }
}

void AgentLink::accept() {
    QLocalServer* server = server_;
    while (QLocalSocket* socket = server ? server->nextPendingConnection() : nullptr) {
        const agent::Peer peer = agent::connectionPeer(socket->socketDescriptor());
        const auto drop = [socket] {
            socket->abort();
            socket->deleteLater();
        };
        if (peer.remote) {
            // Only programs on this computer: the pipe is not for the network.
            logWarn("refused an AI agent connecting from another computer");
            drop();
            continue;
        }
        if (!allowedInSettings()) {
            // Turned off in another OxCAM since the last look.
            drop();
            applySettings();
            return;
        }
        if (sessions_.size() >= kMaxSessions) {
            logWarn("refused an AI agent: {} are connected already", sessions_.size());
            drop();
            continue;
        }
        auto session = std::make_unique<Session>();
        session->socket = socket;
        session->peer = peer;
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
        } else if (permission_ == Permission::Asking) {
            updateQuestion();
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
        // Before the user allows it, an agent may send little.
        const qsizetype limit =
            permission_ == Permission::Allowed ? kMaxMessage : kMaxMessageAsking;
        const qsizetype end = session.buffer.indexOf('\n');
        if (end < 0) {
            if (session.buffer.size() > limit) {
                // Too large: dropped up to its end, and answered as a parse error.
                session.discarding = true;
                session.buffer.clear();
            }
            return;
        }
        if (session.discarding || end > limit) {
            // Too large: answered with a parse error at once, whatever the permission.
            session.discarding = false;
            session.buffer.remove(0, end + 1);
            session.server->receive("{");
            continue;
        }
        std::string line = session.buffer.left(end).toStdString();
        session.buffer.remove(0, end + 1);
        switch (permission_) {
        case Permission::Allowed:
            if (!take(session, line)) {
                return;
            }
            break;
        case Permission::Ask:
        case Permission::Asking:
            // The handshake goes on while the user is asked: it tells nothing of the project.
            // Tool calls wait for the answer, a few of them.
            if (handshake(line)) {
                if (!take(session, line)) {
                    return;
                }
            } else if (session.waiting.size() >= kMaxWaiting ||
                       session.waitingBytes + line.size() > kMaxWaitingBytes) {
                refuse(session, line, "WaitingForUser",
                       "too many requests wait for the user to answer whether AI agents may "
                       "connect to this OxCAM window: wait for the answers to those first");
            } else {
                session.waitingBytes += line.size();
                session.waiting.push_back(Waiting{std::move(line), clock_.elapsed()});
            }
            break;
        case Permission::Denied:
            refuse(session, line, "NotAllowed",
                   "the user did not let AI agents connect to this OxCAM window. They can allow "
                   "it again by turning Preferences > Let AI agents connect to this window off "
                   "and on, or by starting OxCAM again");
            break;
        }
    }
}

bool AgentLink::take(Session& session, const std::string& line) {
    if (!allowedInSettings()) {
        // Turned off in another OxCAM: nothing more reaches the project.
        applySettings();
        return false;
    }
    session.server->receive(line);
    return true;
}

void AgentLink::refuse(Session& session, const std::string& line, const char* code,
                       const std::string& text) {
    Json message;
    try {
        message = Json::parse(line);
    } catch (const Json::exception&) { // not JSON, or a number out of range
        session.server->receive(line); // answered as a parse error
        return;
    }
    const auto answer = agent::refusalAnswer(message, code, text, true);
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
    // Program names come from the connecting process: shown as they are, never as markup.
    box->setTextFormat(Qt::PlainText);
    QPushButton* allow = box->addButton(tr("Allow"), QMessageBox::AcceptRole);
    QPushButton* deny = box->addButton(tr("Don't Allow"), QMessageBox::RejectRole);
    // It pops up while the user may be typing: Enter, Space or Escape must not let it in.
    box->setDefaultButton(deny);
    box->setEscapeButton(deny);
    deny->setFocus();
    box->setAttribute(Qt::WA_DeleteOnClose);
    box->setWindowModality(Qt::NonModal);
    connect(box, &QMessageBox::finished, this,
            [this, box, allow] { answered(box->clickedButton() == allow); });
    question_ = box;
    updateQuestion();
    box->show();
}

void AgentLink::updateQuestion() {
    if (!question_) {
        return;
    }
    QStringList who;
    for (const auto& s : sessions_) {
        who << describe(s->peer);
    }
    question_->setInformativeText(
        tr("Connected: %1.\n\nOnce allowed, AI agents can read the project open here, change it "
           "(each change is a step you can undo, named \"Agent: ...\"), save it, post it, take "
           "screenshots of this window and edit tool libraries, until OxCAM closes or you "
           "disconnect them from the status bar. They write files (the project, G-code, "
           "pictures, tool libraries) in the project's folder; anywhere else OxCAM asks you "
           "first. While this is allowed, any program running as you can connect. Allow it "
           "only if you started this agent.")
            .arg(who.join(QStringLiteral("; "))));
}

void AgentLink::answered(bool allow) {
    if (permission_ != Permission::Asking) {
        return; // disconnected meanwhile
    }
    permission_ = allow ? Permission::Allowed : Permission::Denied;
    for (auto& s : sessions_) {
        std::vector<Waiting> waiting;
        waiting.swap(s->waiting);
        s->waitingBytes = 0;
        for (const Waiting& w : waiting) {
            if (allow) {
                if (!take(*s, w.line)) {
                    // The setting was turned off meanwhile: every session has gone.
                    updateIndicator();
                    return;
                }
            } else {
                refuse(*s, w.line, "NotAllowed",
                       "the user did not let AI agents connect to this OxCAM window. They can "
                       "allow it again by turning Preferences > Let AI agents connect to this "
                       "window off and on, or by starting OxCAM again");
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
    if (permission_ == Permission::Asking) {
        if (sessions_.empty()) {
            // Nobody waits for the answer: the question goes, so that a later Allow does not
            // let in whoever connects next.
            permission_ = Permission::Ask;
            if (question_) {
                question_->close();
            }
        } else {
            updateQuestion();
        }
    }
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
