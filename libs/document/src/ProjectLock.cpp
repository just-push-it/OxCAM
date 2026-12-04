// SPDX-FileCopyrightText: OxCAM contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#include "ocam/document/ProjectLock.hpp"

#include <ocam/foundation/Error.hpp>
#include <ocam/foundation/Json.hpp>
#include <ocam/foundation/Log.hpp>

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
#include <winternl.h>

#include <algorithm>
#include <cstring>
#include <vector>
#else
#include <signal.h>
#include <unistd.h>
#if defined(__APPLE__)
#include <sys/sysctl.h>
#include <sys/time.h>
#include <sys/types.h>
#endif

#include <cerrno>
#include <climits>
#endif

namespace ocam::document {

namespace {

std::string pathText(const std::filesystem::path& path) {
    const std::u8string text = path.u8string();
    return std::string(text.begin(), text.end());
}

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

#if defined(_WIN32)
/// When process `pid` started (FILETIME units), from the system's list of processes: it needs
/// no access to the process (one of another user, or protected). 0 when it cannot be told.
long long listedProcessStarted(long long pid) {
    using Query = LONG(NTAPI*)(SYSTEM_INFORMATION_CLASS, PVOID, ULONG, PULONG);
    const HMODULE ntdll = GetModuleHandleW(L"ntdll.dll");
    const auto query = ntdll ? reinterpret_cast<Query>(reinterpret_cast<void*>(
                                   GetProcAddress(ntdll, "NtQuerySystemInformation")))
                             : nullptr;
    if (!query) {
        return 0;
    }
    std::vector<unsigned char> buffer(std::size_t{1} << 20);
    for (int attempt = 0; attempt < 4; ++attempt) {
        ULONG needed = 0;
        const LONG status = query(SystemProcessInformation, buffer.data(),
                                  static_cast<ULONG>(buffer.size()), &needed);
        if (status == static_cast<LONG>(0xC0000004L)) { // STATUS_INFO_LENGTH_MISMATCH
            buffer.resize(std::max<std::size_t>(buffer.size() * 2, needed + 65536));
            continue;
        }
        if (status < 0) {
            return 0;
        }
        // SYSTEM_PROCESS_INFORMATION: CreateTime is 32 bytes in (winternl.h leaves it reserved).
        constexpr std::size_t kCreateTime = 32;
        std::size_t offset = 0;
        for (;;) {
            const auto* info =
                reinterpret_cast<const SYSTEM_PROCESS_INFORMATION*>(buffer.data() + offset);
            if (reinterpret_cast<ULONG_PTR>(info->UniqueProcessId) == static_cast<ULONG_PTR>(pid)) {
                long long created = 0;
                std::memcpy(&created, buffer.data() + offset + kCreateTime, sizeof(created));
                return created;
            }
            if (info->NextEntryOffset == 0) {
                return 0;
            }
            offset += info->NextEntryOffset;
        }
    }
    return 0;
}
#endif

/// When process `pid` started, in the system's units; 0 when it cannot be told.
long long processStarted(long long pid) {
    if (pid <= 0) {
        return 0;
    }
#if defined(_WIN32)
    HANDLE process = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, static_cast<DWORD>(pid));
    if (!process) {
        return GetLastError() == ERROR_ACCESS_DENIED ? listedProcessStarted(pid) : 0;
    }
    FILETIME created{}, exited{}, kernel{}, user{};
    long long started = 0;
    if (GetProcessTimes(process, &created, &exited, &kernel, &user)) {
        started =
            static_cast<long long>((static_cast<unsigned long long>(created.dwHighDateTime) << 32) |
                                   created.dwLowDateTime);
    }
    CloseHandle(process);
    return started;
#elif defined(__linux__)
    // Field 22 of /proc/<pid>/stat: clock ticks after boot. The name (field 2) may hold spaces
    // and parentheses, so count from its closing one.
    std::ifstream in("/proc/" + std::to_string(pid) + "/stat");
    std::string text;
    std::getline(in, text);
    const std::size_t close = text.rfind(')');
    if (close == std::string::npos) {
        return 0;
    }
    std::istringstream fields(text.substr(close + 1));
    std::string field;
    for (int i = 3; i <= 22 && fields >> field; ++i) {
        if (i == 22) {
            try {
                return std::stoll(field);
            } catch (const std::exception&) {
                return 0;
            }
        }
    }
    return 0;
#elif defined(__APPLE__)
    // The kernel's process list, which any user may read (proc_pidinfo refuses another user's
    // processes, launchd's among them).
    int mib[4] = {CTL_KERN, KERN_PROC, KERN_PROC_PID, static_cast<int>(pid)};
    kinfo_proc info{};
    size_t size = sizeof(info);
    if (sysctl(mib, 4, &info, &size, nullptr, 0) != 0 || size == 0) {
        return 0;
    }
    const timeval& started = info.kp_proc.p_starttime;
    return static_cast<long long>(started.tv_sec) * 1000000 +
           static_cast<long long>(started.tv_usec);
#else
    return 0;
#endif
}

bool processRunning(const LockOwner& owner) {
    if (owner.pid <= 0) {
        return false;
    }
#if defined(_WIN32)
    HANDLE process =
        OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, static_cast<DWORD>(owner.pid));
    if (!process) {
        // Gone, or not ours to look at (another user's, or protected): then its start time,
        // from the system's list, tells whether it is the one that wrote the lock.
        if (GetLastError() != ERROR_ACCESS_DENIED) {
            return false;
        }
        const long long started = listedProcessStarted(owner.pid);
        return owner.started == 0 || started == 0 || started == owner.started;
    }
    DWORD code = 0;
    const bool running = GetExitCodeProcess(process, &code) && code == STILL_ACTIVE;
    CloseHandle(process);
    if (!running) {
        return false;
    }
#else
    if (owner.pid > INT_MAX) {
        return false;
    }
    if (kill(static_cast<pid_t>(owner.pid), 0) != 0 && errno != EPERM) {
        return false;
    }
#endif
    // The same process, not another one given its id since.
    const long long started = processStarted(owner.pid);
    return owner.started == 0 || started == 0 || started == owner.started;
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
        owner.started = j.value("started", 0LL);
        owner.computer = j.at("computer").get<std::string>();
        return owner;
    } catch (const std::exception&) {
        return std::nullopt;
    }
}

bool sameProcess(const LockOwner& a, const LockOwner& b) {
    return a.pid == b.pid && a.computer == b.computer &&
           (a.started == 0 || b.started == 0 || a.started == b.started);
}

/// Moves `from` to `to` unless `to` exists, in one step: no reader sees a half-written lock, and
/// of two programs taking the lock at once only one does.
bool publishExclusive(const std::filesystem::path& from, const std::filesystem::path& to) {
#if defined(_WIN32)
    return MoveFileExW(from.c_str(), to.c_str(), MOVEFILE_WRITE_THROUGH) != 0;
#else
    if (link(from.c_str(), to.c_str()) != 0) {
        return false;
    }
    std::error_code ec;
    std::filesystem::remove(from, ec);
    return true;
#endif
}

/// Moves a stale lock out of the way in one step, so that of two programs taking it over at
/// once only one removes it. A lock that is not the stale one `stale` read (another program's,
/// published since) is put back.
void takeOverStale(const std::filesystem::path& file, const LockOwner& stale, const LockOwner& me) {
    std::filesystem::path aside = file;
    aside += fmt::format(".{}.stale", me.pid);
    std::error_code ec;
    std::filesystem::remove(aside, ec);
    std::filesystem::rename(file, aside, ec);
    if (ec) {
        return; // another program moved it first
    }
    const std::optional<LockOwner> moved = readLock(aside);
    const bool same = moved ? moved->pid == stale.pid && moved->started == stale.started &&
                                  moved->computer == stale.computer
                            : stale.pid == 0; // an unreadable one, read as such
    if (!same) {
        publishExclusive(aside, file); // a live lock: back where it was, unless one is there
    }
    std::filesystem::remove(aside, ec);
}

} // namespace

LockOwner currentLockOwner() {
#if defined(_WIN32)
    const long long pid = static_cast<long long>(GetCurrentProcessId());
#else
    const long long pid = static_cast<long long>(getpid());
#endif
    return LockOwner{pid, processStarted(pid), computerName()};
}

bool lockOwnerRunning(const LockOwner& owner) {
    return processRunning(owner);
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
    if (sameProcess(*found, currentLockOwner())) {
        return LockState::Own;
    }
    if (found->computer != computerName()) {
        return LockState::Held; // another computer's program: assume it still runs
    }
    return processRunning(*found) ? LockState::Held : LockState::Stale;
}

std::string heldMessage(const std::filesystem::path& project) {
    return fmt::format("{} is open in OxCAM. Edit it there with `oxcam-cli mcp --attach`, or "
                       "close it first.",
                       pathText(project.filename()));
}

void checkLockForWrite(const std::filesystem::path& project, bool ignoreLock) {
    switch (projectLockState(project)) {
    case LockState::Held:
        if (!ignoreLock) {
            throw Error(ErrorCode::InvalidArgument, heldMessage(project));
        }
        logWarn("{} is held by another OxCAM; writing anyway, as asked",
                pathText(lockFilePath(project)));
        break;
    case LockState::Stale:
        logWarn("{} was left by an OxCAM that is no longer running; writing anyway",
                pathText(lockFilePath(project)));
        break;
    case LockState::None:
    case LockState::Own:
        break;
    }
}

ProjectLock::ProjectLock(std::filesystem::path project) : project_(std::move(project)) {
    const LockOwner me = currentLockOwner();
    const std::filesystem::path file = lockFilePath(project_);
    // Written aside, then moved in place only while no lock is there.
    std::filesystem::path temp = file;
    temp += fmt::format(".{}.tmp", me.pid);
    {
        std::ofstream out(temp, std::ios::binary | std::ios::trunc);
        if (!out) {
            return; // a folder we cannot write: open without a lock
        }
        out << Json{{"pid", me.pid},
                    {"started", me.started},
                    {"computer", me.computer},
                    {"program", "OxCAM"}}
                   .dump()
            << '\n';
        if (!out) {
            return;
        }
    }
    std::error_code ec;
    for (int attempt = 0; attempt < 2 && !held_; ++attempt) {
        if (publishExclusive(temp, file)) {
            held_ = true;
            created_ = true;
            break;
        }
        LockOwner owner;
        switch (projectLockState(project_, &owner)) {
        case LockState::Own:
            held_ = true; // already ours (opened again in this process): the first one's file
            break;
        case LockState::Held:
            heldBy_ = owner; // another program's: leave it as it is
            attempt = 2;
            break;
        case LockState::Stale:
            takeOverStale(file, owner, me);
            break;
        case LockState::None:
            break; // removed meanwhile: publish again
        }
    }
    std::filesystem::remove(temp, ec);
}

ProjectLock::~ProjectLock() {
    if (!created_) {
        return;
    }
    // Only our own: another program may have taken it over after a stale one was ignored.
    const std::filesystem::path file = lockFilePath(project_);
    const std::optional<LockOwner> owner = readLock(file);
    if (owner && sameProcess(*owner, currentLockOwner())) {
        std::error_code ec;
        std::filesystem::remove(file, ec);
    }
}

} // namespace ocam::document
