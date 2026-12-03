// SPDX-FileCopyrightText: OxCAM contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#include "ocam/document/ProjectLock.hpp"

#include <ocam/foundation/Json.hpp>

#include <fmt/format.h>

#include <fstream>
#include <sstream>
#include <system_error>

#if defined(_WIN32)
#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#else
#include <signal.h>
#include <unistd.h>

#include <cerrno>
#include <climits>
#endif

namespace ocam::document {

namespace {

std::string computerName() {
#if defined(_WIN32)
    wchar_t name[MAX_COMPUTERNAME_LENGTH + 1];
    DWORD size = MAX_COMPUTERNAME_LENGTH + 1;
    if (!GetComputerNameW(name, &size)) {
        return {};
    }
    const int bytes =
        WideCharToMultiByte(CP_UTF8, 0, name, static_cast<int>(size), nullptr, 0, nullptr, nullptr);
    std::string text(static_cast<std::size_t>(bytes), '\0');
    WideCharToMultiByte(CP_UTF8, 0, name, static_cast<int>(size), text.data(), bytes, nullptr,
                        nullptr);
    return text;
#else
    char name[256] = {};
    if (gethostname(name, sizeof(name) - 1) != 0) {
        return {};
    }
    return name;
#endif
}

bool processRunning(long long pid) {
    if (pid <= 0) {
        return false;
    }
#if defined(_WIN32)
    HANDLE process = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, static_cast<DWORD>(pid));
    if (!process) {
        // Gone, or not ours to look at: only a missing process is certain.
        return GetLastError() == ERROR_ACCESS_DENIED;
    }
    DWORD code = 0;
    const bool running = GetExitCodeProcess(process, &code) && code == STILL_ACTIVE;
    CloseHandle(process);
    return running;
#else
    if (pid > INT_MAX) {
        return false;
    }
    return kill(static_cast<pid_t>(pid), 0) == 0 || errno == EPERM;
#endif
}

std::optional<LockOwner> readLock(const std::filesystem::path& file) {
    std::ifstream in(file, std::ios::binary);
    if (!in) {
        return std::nullopt;
    }
    std::stringstream text;
    text << in.rdbuf();
    try {
        const Json j = Json::parse(text.str());
        LockOwner owner;
        owner.pid = j.at("pid").get<long long>();
        owner.computer = j.at("computer").get<std::string>();
        return owner;
    } catch (const std::exception&) {
        return std::nullopt;
    }
}

} // namespace

LockOwner currentLockOwner() {
#if defined(_WIN32)
    return LockOwner{static_cast<long long>(GetCurrentProcessId()), computerName()};
#else
    return LockOwner{static_cast<long long>(getpid()), computerName()};
#endif
}

std::filesystem::path lockFilePath(const std::filesystem::path& project) {
    std::filesystem::path lock = project;
    lock += ".lock";
    return lock;
}

LockState projectLockState(const std::filesystem::path& project, LockOwner* owner) {
    const std::filesystem::path file = lockFilePath(project);
    std::error_code ec;
    if (!std::filesystem::exists(file, ec)) {
        return LockState::None;
    }
    const std::optional<LockOwner> found = readLock(file);
    if (!found) {
        return LockState::Stale;
    }
    if (owner) {
        *owner = *found;
    }
    if (found->computer != computerName()) {
        return LockState::Held; // another computer's program: assume it still runs
    }
    return processRunning(found->pid) ? LockState::Held : LockState::Stale;
}

std::string heldMessage(const std::filesystem::path& project) {
    const std::u8string name = project.filename().u8string();
    const std::string text(name.begin(), name.end());
    return fmt::format("{} is open in OxCAM. Edit it there with `oxcam-cli mcp --attach`, or "
                       "close it first.",
                       text);
}

ProjectLock::ProjectLock(std::filesystem::path project) : project_(std::move(project)) {
    const LockOwner me = currentLockOwner();
    std::ofstream out(lockFilePath(project_), std::ios::binary | std::ios::trunc);
    if (!out) {
        return;
    }
    out << Json{{"pid", me.pid}, {"computer", me.computer}, {"program", "OxCAM"}}.dump() << '\n';
    held_ = static_cast<bool>(out);
}

ProjectLock::~ProjectLock() {
    if (!held_) {
        return;
    }
    // Only our own: another program may have taken it over after a stale one was ignored.
    const std::filesystem::path file = lockFilePath(project_);
    const std::optional<LockOwner> owner = readLock(file);
    const LockOwner me = currentLockOwner();
    if (owner && owner->pid == me.pid && owner->computer == me.computer) {
        std::error_code ec;
        std::filesystem::remove(file, ec);
    }
}

} // namespace ocam::document
