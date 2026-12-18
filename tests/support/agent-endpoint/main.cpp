// SPDX-FileCopyrightText: OxCAM contributors
// SPDX-License-Identifier: GPL-3.0-or-later
//
// oxcam-agent-endpoint-check <oxcam-cli> <project.ocam> <work folder>: the window's side of
// `oxcam-cli mcp --attach` (ADR-0010 section 5), AgentLink itself, on a window that is not
// OxCAM's main window, so that it runs where GUI tests do not: on Windows through the named pipe,
// with Qt's offscreen platform (no window shows). It drives oxcam-cli against it: the setting
// (off by default, turned on and off by another OxCAM), the question (who connected, Don't
// Allow by default, a second agent while asking, the question gone with its agents, tool calls
// that wait too long, a refusal), the caps on what waits and on a message's size, edits and
// undo, progress that always increases, cancellation, the window closing during a request,
// several windows and --window, and an endpoint whose pipe or socket is not the window's.
// Prints each check; exits 0 when all hold.
//
// oxcam-agent-endpoint-check --sleep: waits two minutes; the check uses it as another process.

#include "AgentLink.hpp"
#include "DocumentProbe.hpp"
#include "probes/Probes.hpp"

#include <ocam/agent/Endpoint.hpp>
#include <ocam/agent/McpServer.hpp>
#include <ocam/document/Document.hpp>
#include <ocam/foundation/Json.hpp>

#include <agent-client/AgentClient.hpp>
#include <fmt/format.h>

#include <QApplication>
#include <QBuffer>
#include <QDir>
#include <QFile>
#include <QImage>
#include <QSettings>
#include <QWidget>
#include <chrono>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <memory>
#include <thread>

#if defined(_WIN32)
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
// After windows.h:
#include <aclapi.h>
#else
#include <sys/stat.h>
#endif

namespace {

using namespace ocam;
using agenttest::Agent;
using agenttest::errorCode;
using agenttest::errorText;
using agenttest::ok;
using agenttest::pumpUntil;
using agenttest::rpcErrorCode;
using gui::AgentLink;
using gui::test::AgentLinkProbe;

std::filesystem::path pathOf(const QString& s) {
    return std::filesystem::path(s.toStdU16String());
}

std::string utf8(const std::filesystem::path& p) {
    const std::u8string u = p.u8string();
    return std::string(u.begin(), u.end());
}

/// A window for AgentLink: a project of its own, a selection, a small picture.
class StubWindow final : public agent::AttachedWindow {
public:
    explicit StubWindow(const std::filesystem::path& project)
        : doc_(document::Document::open(project)) {}

    document::Document& document() override { return doc_; }
    std::string editBlocked() override { return blocked; }
    void save(const std::optional<std::string>& path, bool /*ignoreLock*/) override {
        doc_.save(path ? std::filesystem::path(std::u8string(path->begin(), path->end()))
                       : *doc_.path());
    }
    agent::WindowSelection selection() override { return selected_; }
    void select(const agent::WindowSelection& s) override { selected_ = s; }
    std::vector<std::uint8_t> screenshot(bool /*view*/) override {
        QImage image(8, 8, QImage::Format_RGB32);
        image.fill(Qt::darkCyan);
        QByteArray bytes;
        QBuffer buffer(&bytes);
        buffer.open(QIODevice::WriteOnly);
        image.save(&buffer, "PNG");
        return std::vector<std::uint8_t>(bytes.begin(), bytes.end());
    }

    bool allowWrite(const std::string& what, const std::filesystem::path& path) override {
        asked.emplace_back(what, path);
        return allowWrites;
    }
    std::filesystem::path postLibraryFolder() override { return {}; }

    std::string blocked;
    bool allowWrites = false;
    std::vector<std::pair<std::string, std::filesystem::path>> asked;

private:
    document::Document doc_;
    agent::WindowSelection selected_;
};

void setSetting(bool on) {
    QSettings settings;
    settings.setValue(QStringLiteral("agents/allowConnections"), on);
    settings.sync();
}

#if defined(_WIN32)
/// Whether the pipe of a connection is the user's and lets only the user in.
bool pipeIsTheUsers(qintptr handle) {
    HANDLE token = nullptr;
    if (!OpenProcessToken(GetCurrentProcess(), TOKEN_QUERY, &token)) {
        return false;
    }
    DWORD size = 0;
    GetTokenInformation(token, TokenUser, nullptr, 0, &size);
    std::vector<unsigned char> user(size);
    const bool gotUser = GetTokenInformation(token, TokenUser, user.data(), size, &size) != 0;
    CloseHandle(token);
    if (!gotUser) {
        return false;
    }
    const PSID me = reinterpret_cast<TOKEN_USER*>(user.data())->User.Sid;
    PSID owner = nullptr;
    PACL dacl = nullptr;
    PSECURITY_DESCRIPTOR sd = nullptr;
    if (GetSecurityInfo(reinterpret_cast<HANDLE>(handle), SE_KERNEL_OBJECT,
                        OWNER_SECURITY_INFORMATION | DACL_SECURITY_INFORMATION, &owner, nullptr,
                        &dacl, nullptr, &sd) != ERROR_SUCCESS) {
        return false;
    }
    bool good = owner && EqualSid(owner, me) && dacl && dacl->AceCount >= 1;
    for (DWORD i = 0; good && i < dacl->AceCount; ++i) {
        void* ace = nullptr;
        if (!GetAce(dacl, i, &ace)) {
            good = false;
            break;
        }
        const auto* header = static_cast<ACE_HEADER*>(ace);
        if (header->AceType == ACCESS_ALLOWED_ACE_TYPE) {
            const auto* allowed = static_cast<ACCESS_ALLOWED_ACE*>(ace);
            good = EqualSid(const_cast<DWORD*>(&allowed->SidStart), me) != 0;
        }
    }
    LocalFree(sd);
    return good;
}
#endif

/// A notification (no answer is due) of about `size` bytes: the bridge passes it on.
Json padded(std::size_t size) {
    return Json{{"jsonrpc", "2.0"},
                {"method", "notifications/padding"},
                {"params", {{"pad", std::string(size, 'x')}}}};
}

/// Whether this process still has endpoint files.
bool ownFilesLeft() {
    const std::string prefix = fmt::format("agent-{}-", agent::currentEndpoint().pid);
    std::error_code ec;
    for (const auto& entry : std::filesystem::directory_iterator(agent::endpointDirectory(), ec)) {
        if (utf8(entry.path().filename()).starts_with(prefix)) {
            return true;
        }
    }
    return false;
}

} // namespace

int main(int argc, char** argv) {
    if (argc == 2 && std::strcmp(argv[1], "--sleep") == 0) {
        std::this_thread::sleep_for(std::chrono::minutes(2));
        return 0;
    }
    QApplication app(argc, argv);
    if (argc != 4) {
        std::fprintf(stderr,
                     "usage: oxcam-agent-endpoint-check <oxcam-cli> <project.ocam> <work dir>\n");
        return 2;
    }
    const QString cli = QString::fromLocal8Bit(argv[1]);
    const QString source = QString::fromLocal8Bit(argv[2]);
    const QString work = QString::fromLocal8Bit(argv[3]);
    QDir(work).removeRecursively();
    QDir().mkpath(work);
    // Settings of the check's own: the user's are not touched.
    QApplication::setOrganizationName(QStringLiteral("OxCAM"));
    QApplication::setApplicationName(QStringLiteral("OxCAM"));
    QSettings::setDefaultFormat(QSettings::IniFormat);
    QSettings::setPath(QSettings::IniFormat, QSettings::UserScope, work + "/settings");

    int failed = 0;
    auto check = [&](bool good, const std::string& what) {
        std::printf("%s: %s\n", good ? "ok" : "FAILED", what.c_str());
        std::fflush(stdout);
        failed += good ? 0 : 1;
    };

    const QString fileA = work + "/a.ocam";
    const QString fileB = work + "/4242"; // a project file whose name is a number
    QFile::copy(source, fileA);
    QFile::copy(source, fileB);
    const std::filesystem::path projectA = pathOf(fileA);
    const std::filesystem::path projectB = pathOf(fileB);
    const QString pid = QString::number(agent::currentEndpoint().pid);
    const std::string operation = [&] {
        const auto doc = document::Document::open(projectA);
        return doc.project().setups.front().operations.front().name;
    }();
    const Json projectGet{{"command", "project.get"}};
    QWidget host;

    auto stubA = std::make_unique<StubWindow>(projectA);
    auto linkA = std::make_unique<AgentLink>(&host, *stubA);
    linkA->setProject(projectA);

    // -- Off by default.
    {
        AgentLinkProbe p(*linkA);
        check(!p.listening(), "off by default: the window does not listen");
        Agent a(cli, {});
        a.send(Agent::call(1, "query", projectGet));
        check(errorCode(a.answer(1)) == "AgentsOff", "with the setting off, AgentsOff");
    }

    // -- Turned on in another OxCAM: this one listens too.
    setSetting(true);
    {
        AgentLinkProbe p(*linkA);
        check(pumpUntil([&] { return p.listening(); }, 5000),
              "the setting turned on elsewhere is picked up");
#if defined(_WIN32)
        const std::string name = p.endpointName();
        check(name.size() > 32 &&
                  name.find_first_not_of("0123456789abcdef", name.size() - 32) == std::string::npos,
              "the pipe's name ends in a random part: " + name);
#else
        struct stat st {};
        check(stat(p.endpointName().c_str(), &st) == 0 && (st.st_mode & 077) == 0,
              "the socket is the user's alone");
#endif
    }

    // -- The question: who connected, Don't Allow by default; a second agent while asking.
    {
        AgentLinkProbe p(*linkA);
        auto first = std::make_unique<Agent>(cli, QStringList{QStringLiteral("--window"), pid});
        first->send(Agent::initialize(1));
        check(first->answer(1, 20000).contains("result"),
              "initialize is answered while the user is asked");
        check(p.question() != nullptr, "the window asks the user");
        check(p.questionText().contains(QStringLiteral("oxcam-cli")),
              "the question names the program that connected: " + p.questionText().toStdString());
        check(p.defaultIsDontAllow() && p.escapeIsDontAllow(),
              "Don't Allow is the default and the escape button");
#if defined(_WIN32)
        check(pipeIsTheUsers(p.firstConnection()), "the pipe is the user's and lets only them in");
#endif
        first->send(Agent::call(2, "query", projectGet));
        check(first->answer(2, 500).is_null(), "a tool call waits for the user's answer");

        auto second = std::make_unique<Agent>(cli, QStringList{});
        second->send(Agent::ping(1));
        check(second->answer(1, 20000).contains("result"), "a second agent while asking");
        check(pumpUntil([&] { return p.questionText().count(QStringLiteral("oxcam-cli")) >= 2; },
                        5000),
              "the question names both");
        // Before the user allows it, an agent may send little: 2 MiB is too much.
        second->send(padded(2 << 20));
        check(rpcErrorCode(second->answer(nullptr, 20000)) == -32700,
              "a 2 MiB message before Allow is a parse error");
        int refused = 0;
        for (int id = 100; id < 120; ++id) {
            second->send(Agent::call(id, "query", projectGet));
        }
        pumpUntil([] { return false; }, 3000);
        for (int id = 100; id < 120; ++id) {
            refused += errorCode(second->answer(id, 0)) == "WaitingForUser";
        }
        check(refused == 4, fmt::format("16 tool calls wait, the next are refused ({})", refused));
        second->send(Agent::ping(3));
        check(second->answer(3, 5000).contains("result"), "and the session goes on");

        first->kill();
        check(pumpUntil([&] { return p.connected() == 1; }, 10000) && p.question() != nullptr,
              "one agent gone: the question stays for the other");
        second->kill();
        check(pumpUntil([&] { return p.question() == nullptr; }, 10000),
              "both gone: the question goes, so a later Allow lets in nobody");
        check(!p.indicatorShown(), "and the indicator goes");
    }

    // -- A tool call that waits too long; the user's refusal; the setting off and on.
    {
        AgentLinkProbe p(*linkA);
        p.setPromptWait(1000);
        Agent a(cli, {});
        a.send(Agent::call(2, "query", projectGet));
        check(pumpUntil([&] { return p.question() != nullptr; }, 20000), "asked again");
        check(errorCode(a.answer(2, 10000)) == "WaitingForUser",
              "unanswered for too long: WaitingForUser");
        p.answer(false);
        a.send(Agent::call(3, "query", projectGet));
        check(errorCode(a.answer(3)) == "NotAllowed", "the user's refusal: NotAllowed");
        setSetting(false);
        check(pumpUntil([&] { return !p.listening(); }, 5000),
              "the setting turned off elsewhere is picked up");
        a.send(Agent::call(4, "query", projectGet));
        check(errorCode(a.answer(4)) == "AgentsOff", "the agent is disconnected: AgentsOff");
        setSetting(true);
        check(pumpUntil([&] { return p.listening(); }, 5000), "on again");
        a.send(Agent::call(5, "query", projectGet));
        check(pumpUntil([&] { return p.question() != nullptr; }, 20000),
              "off and on: the next agent is asked again");
        p.setPromptWait(120000);
        p.answer(true);
        check(ok(a.answer(5)), "allowed: the query is answered");

        // An allowed agent's large message: a parse error, and the session goes on.
        a.send(padded((64 << 20) + 16));
        check(rpcErrorCode(a.answer(nullptr, 60000)) == -32700,
              "a message over 64 MiB is a parse error");
        a.send(Agent::ping(6));
        check(a.answer(6, 20000).contains("result"), "and the session goes on");

        // Edits are the agent's steps; the user's are not its to undo.
        a.send(Agent::call(7, "edit",
                           {{"command", "operation.set"},
                            {"args", {{"operation", operation}, {"name", "Agent pocket"}}}}));
        const bool edited = ok(a.answer(7));
        const std::string label = stubA->document().undoLabel();
        check(edited && label == "Agent: Edit operation",
              "an edit is an \"Agent:\" step: " + label);
        ::ocam::test::edit(stubA->document()).modify("User step", [](document::Project& pr) {
            pr.name += " 2";
        });
        a.send(Agent::call(8, "undo", Json::object()));
        const Json usersStep = a.answer(8);
        check(errorCode(usersStep) == "InvalidArgument" &&
                  errorText(usersStep).find("User step") != std::string::npos,
              "undo of the user's step is refused: " + errorText(usersStep));
        stubA->document().undo();
        a.send(Agent::call(9, "undo", Json::object()));
        const Json undone = a.answer(9);
        check(ok(undone) && undone.dump().find("Agent: Edit operation") != std::string::npos,
              "undo of the agent's own step, named in the answer");
        stubA->blocked = "the window is busy for the check";
        a.send(Agent::call(10, "edit",
                           {{"command", "operation.set"},
                            {"args", {{"operation", operation}, {"name", "Blocked"}}}}));
        check(errorText(a.answer(10)).find("busy for the check") != std::string::npos,
              "an edit while the window blocks edits is refused with its reason");
        stubA->blocked.clear();

        // Files: in the project's folder freely, elsewhere only when the user allows it; never
        // over a file without overwrite, and only of the kind the tool writes.
        {
            const std::filesystem::path shot = pathOf(work) / "agent.png";
            a.send(Agent::call(101, "screenshot", {{"path", utf8(shot)}}));
            check(ok(a.answer(101)) && std::filesystem::exists(shot) && stubA->asked.empty(),
                  "a picture in the project's folder is written without asking");
            a.send(Agent::call(102, "screenshot", {{"path", utf8(shot)}}));
            check(errorText(a.answer(102)).find("overwrite") != std::string::npos,
                  "not over a file that is there");
            a.send(Agent::call(103, "screenshot", {{"path", utf8(shot)}, {"overwrite", true}}));
            check(ok(a.answer(103)), "over it with overwrite");
            a.send(Agent::call(104, "screenshot", {{"path", utf8(pathOf(work) / "agent.bat")}}));
            check(errorText(a.answer(104)).find(".png") != std::string::npos,
                  "a picture must be a .png");
            a.send(Agent::call(105, "screenshot", {{"path", "relative.png"}}));
            check(errorText(a.answer(105)).find("absolute") != std::string::npos,
                  "a relative path is refused");
            a.send(Agent::call(106, "save", {{"path", utf8(pathOf(work) / "copy.txt")}}));
            check(errorText(a.answer(106)).find(".ocam") != std::string::npos,
                  "a project is saved as .ocam only");
            a.send(Agent::call(107, "render", {{"path", utf8(pathOf(work) / "r.exe")}}));
            check(errorText(a.answer(107)).find(".png") != std::string::npos,
                  "render writes a .png only");
            a.send(Agent::call(108, "post", {{"output", utf8(pathOf(work) / "program.bat")}}));
            check(errorText(a.answer(108, 120000)).find("extension of the post") !=
                      std::string::npos,
                  "G-code is written with the post's extension only");

            const std::filesystem::path outside =
                pathOf(QDir::tempPath()) /
                fmt::format("oxcam-agent-outside-{}.png", agent::currentEndpoint().pid);
            std::filesystem::remove(outside);
            a.send(Agent::call(109, "screenshot", {{"path", utf8(outside)}}));
            check(errorText(a.answer(109)).find("did not allow") != std::string::npos &&
                      !std::filesystem::exists(outside) && stubA->asked.size() == 1 &&
                      stubA->asked.front().second == outside,
                  "outside the project's folder the user is asked; their No refuses it");
            stubA->allowWrites = true;
            a.send(Agent::call(110, "screenshot", {{"path", utf8(outside)}}));
            check(ok(a.answer(110)) && std::filesystem::exists(outside), "and their Yes writes it");
            stubA->allowWrites = false;
            std::filesystem::remove(outside);
            const std::filesystem::path sneaky =
                pathOf(work) / ".." /
                fmt::format("oxcam-agent-up-{}.png", agent::currentEndpoint().pid);
            a.send(Agent::call(111, "screenshot", {{"path", utf8(sneaky)}}));
            check(errorText(a.answer(111)).find("did not allow") != std::string::npos &&
                      !std::filesystem::exists(sneaky),
                  "a path that climbs out of the project's folder is outside it");
            stubA->asked.clear();
        }

        // Progress always increases; a cancelled request is not answered.
        a.send(Agent::call(11, "simulate", {{"resolution", 0.2}}, {{"progressToken", "p11"}}));
        check(a.answer(11, 300000).contains("result"), "a simulation is answered");
        const auto steps = a.progress("p11");
        bool rising = !steps.empty();
        for (std::size_t i = 1; i < steps.size(); ++i) {
            rising = rising && steps[i].at("progress").get<double>() >
                                   steps[i - 1].at("progress").get<double>();
        }
        check(rising, fmt::format("its {} progress notifications always increase", steps.size()));
        a.send(Agent::call(12, "simulate", {{"resolution", 0.1}}, {{"progressToken", "p12"}}));
        check(a.progressed("p12", 120000), "a second simulation reports progress");
        a.send(Agent::ping(13));
        check(a.answer(13, 5000).contains("result"), "a ping is answered while it runs");
        a.send(Agent::cancel(12));
        check(a.answer(12, 3000).is_null(), "cancelled: it gets no answer");

        // The window closes during a request: the agent hears so.
        a.send(Agent::call(14, "simulate", {{"resolution", 0.1}}, {{"progressToken", "p14"}}));
        check(a.progressed("p14", 120000), "a third simulation runs");
        linkA.reset();
        check(errorCode(a.answer(14, 30000)) == "Disconnected",
              "the window closed during it: Disconnected");
        a.send(Agent::call(15, "query", projectGet));
        check(errorCode(a.answer(15)) == "NoWindow", "and the next request finds no window");
    }
    check(!ownFilesLeft(), "a window that closes removes its endpoint file");

    // -- An agent killed in the middle of a request: the window goes on.
    linkA = std::make_unique<AgentLink>(&host, *stubA);
    linkA->setProject(projectA);
    {
        AgentLinkProbe p(*linkA);
        Agent a(cli, {});
        a.send(Agent::call(1, "simulate", {{"resolution", 0.1}}, {{"progressToken", "k"}}));
        check(pumpUntil([&] { return p.question() != nullptr; }, 20000), "a new window asks");
        p.answer(true);
        check(a.progressed("k", 120000), "the simulation runs");
        a.kill();
        check(pumpUntil([&] { return p.connected() == 0 && p.closing() == 0; }, 60000),
              "the agent killed during it: its session ends");
    }

    // -- Several windows: --window by project path, a numbered project file, a process id.
    auto stubB = std::make_unique<StubWindow>(projectB);
    auto linkB = std::make_unique<AgentLink>(&host, *stubB);
    linkB->setProject(projectB);
    {
        AgentLinkProbe pb(*linkB);
        check(pumpUntil([&] { return pb.listening(); }, 5000), "a second window listens");
        {
            Agent a(cli, {});
            a.send(Agent::call(1, "query", projectGet));
            const Json several = a.answer(1);
            check(errorCode(several) == "SeveralWindows" &&
                      errorText(several).find("4242") != std::string::npos,
                  "two windows: SeveralWindows, listing them");
        }
        {
            Agent a(cli, {QStringLiteral("--window"), fileB});
            a.send(Agent::call(1, "query", projectGet));
            check(pumpUntil([&] { return pb.question() != nullptr; }, 20000),
                  "--window <project> reaches its window");
            pb.answer(true);
            check(ok(a.answer(1)), "and is answered there");
        }
        {
            Agent a(cli, {QStringLiteral("--window"), QStringLiteral("4242")}, work);
            a.send(Agent::call(1, "query", projectGet));
            check(ok(a.answer(1)) && pb.connected() == 1,
                  "--window naming a project file called 4242 is that file, not a process");
        }
        {
            Agent a(cli, {QStringLiteral("--window"), pid});
            a.send(Agent::call(1, "query", projectGet));
            check(errorCode(a.answer(1)) == "SeveralWindows",
                  "--window <process> with two windows in it: SeveralWindows");
        }
        {
            Agent a(cli, {QStringLiteral("--window"), QStringLiteral("99999999999999999999999")});
            a.send(Agent::call(1, "query", projectGet));
            check(errorCode(a.answer(1)) == "NoWindow", "--window too large a number: NoWindow");
        }
    }

    // -- An endpoint whose pipe or socket is not served by its window's process.
    {
        QProcess other;
        other.start(QCoreApplication::applicationFilePath(), {QStringLiteral("--sleep")});
        other.waitForStarted(10000);
        const long long otherPid = other.processId();
        AgentLinkProbe pa(*linkA);
        agent::Endpoint fake;
        fake.pid = otherPid;
        fake.window = 77;
        fake.agents = true;
        fake.name = pa.endpointName(); // served by this process, not by otherPid
        agent::writeEndpoint(fake);
        {
            Agent a(cli, {QStringLiteral("--window"), QString::number(otherPid)});
            a.send(Agent::call(1, "query", projectGet));
            const Json refused = a.answer(1);
            check(errorCode(refused) == "EndpointError" &&
                      errorText(refused).find("not by OxCAM's window") != std::string::npos,
                  "a pipe or socket served by another process is not taken for the window: " +
                      errorText(refused));
        }
        fake.agents = false;
        fake.name.clear();
        fake.problem = "it could not listen, for the check";
        agent::writeEndpoint(fake);
        {
            Agent a(cli, {QStringLiteral("--window"), QString::number(otherPid)});
            a.send(Agent::call(1, "query", projectGet));
            const Json refused = a.answer(1);
            check(errorCode(refused) == "EndpointError" &&
                      errorText(refused).find("for the check") != std::string::npos,
                  "a window that cannot listen: EndpointError, with why");
        }
        other.kill();
        other.waitForFinished(5000);
        std::error_code ec;
        std::filesystem::remove(
            agent::endpointDirectory() / fmt::format("agent-{}-77.json", otherPid), ec);
    }

    linkA.reset();
    linkB.reset();
    check(!ownFilesLeft(), "the windows' endpoint files are removed");
    std::printf("%s\n", failed == 0 ? "endpoint check: passed" : "endpoint check: failed");
    return failed == 0 ? 0 : 1;
}
