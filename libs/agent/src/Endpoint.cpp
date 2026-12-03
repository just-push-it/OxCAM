// SPDX-FileCopyrightText: OxCAM contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#include "ocam/agent/Endpoint.hpp"

#include <ocam/document/ProjectLock.hpp>
#include <ocam/foundation/Error.hpp>
#include <ocam/foundation/Json.hpp>

#include <fmt/format.h>

#include <algorithm>
#include <atomic>
#include <cstdlib>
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
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/un.h>
#include <unistd.h>

#include <cerrno>
#include <cstring>
#endif

namespace ocam::agent {

namespace {

std::string text(const std::filesystem::path& path) {
    const std::u8string u = path.u8string();
    return std::string(u.begin(), u.end());
}

long long currentPid() {
#if defined(_WIN32)
    return static_cast<long long>(GetCurrentProcessId());
#else
    return static_cast<long long>(getpid());
#endif
}

std::filesystem::path endpointFile(const std::filesystem::path& dir, long long pid, int window) {
    return dir / fmt::format("agent-{}-{}.json", pid, window);
}

#if !defined(_WIN32)
std::filesystem::path socketFile(const std::filesystem::path& dir, long long pid, int window) {
    return dir / fmt::format("agent-{}-{}.sock", pid, window);
}
#endif

#if defined(_WIN32)
std::filesystem::path fromText(const std::string& s) {
    return std::filesystem::path(std::u8string(s.begin(), s.end()));
}

/// The user's name, as a pipe name may hold it.
std::string userName() {
    wchar_t name[257] = {};
    DWORD size = 257;
    std::string out;
    if (GetUserNameW(name, &size)) {
        for (const wchar_t* c = name; *c; ++c) {
            const bool plain = (*c >= L'a' && *c <= L'z') || (*c >= L'A' && *c <= L'Z') ||
                               (*c >= L'0' && *c <= L'9') || *c == L'-' || *c == L'_';
            out += plain ? static_cast<char>(*c) : '_';
        }
    }
    return out.empty() ? std::string("user") : out;
}
#endif

} // namespace

std::filesystem::path endpointDirectory() {
#if defined(_WIN32)
    std::error_code ec;
    const std::filesystem::path dir = std::filesystem::temp_directory_path(ec) / "oxcam-agents";
    if (ec) {
        throw Error(ErrorCode::Io, fmt::format("no folder for temporary files: {}", ec.message()));
    }
    std::filesystem::create_directories(dir, ec);
    if (ec) {
        throw Error(ErrorCode::Io,
                    fmt::format("cannot make the folder {}: {}", text(dir), ec.message()));
    }
    return dir;
#else
    std::filesystem::path dir;
    const char* runtime = std::getenv("XDG_RUNTIME_DIR");
    if (runtime && *runtime && std::filesystem::is_directory(runtime)) {
        dir = std::filesystem::path(runtime) / "oxcam";
    } else {
        dir = std::filesystem::path("/tmp") / fmt::format("oxcam-{}", getuid());
    }
    if (mkdir(dir.c_str(), 0700) != 0 && errno != EEXIST) {
        throw Error(ErrorCode::Io,
                    fmt::format("cannot make the folder {}: {}", text(dir), std::strerror(errno)));
    }
    // Another user's folder of that name, or one others can read, is not used.
    struct stat st {};
    if (lstat(dir.c_str(), &st) != 0 || !S_ISDIR(st.st_mode) || st.st_uid != getuid() ||
        (st.st_mode & 077) != 0) {
        throw Error(
            ErrorCode::Io,
            fmt::format("{} is not a folder of this user's that only they can open", text(dir)));
    }
    return dir;
#endif
}

std::string endpointName(int window) {
#if defined(_WIN32)
    return fmt::format("oxcam-agent-{}-{}-{}", userName(), currentPid(), window);
#else
    return text(socketFile(endpointDirectory(), currentPid(), window));
#endif
}

Endpoint currentEndpoint() {
    const document::LockOwner me = document::currentLockOwner();
    Endpoint e;
    e.pid = me.pid;
    e.started = me.started;
    return e;
}

void writeEndpoint(const Endpoint& endpoint) {
    const Json j{{"pid", endpoint.pid},       {"started", endpoint.started},
                 {"window", endpoint.window}, {"project", endpoint.project},
                 {"agents", endpoint.agents}, {"endpoint", endpoint.name}};
    writeFileAtomic(endpointFile(endpointDirectory(), endpoint.pid, endpoint.window),
                    j.dump(2) + "\n");
}

void removeEndpoint(int window) {
    std::error_code ec;
    const std::filesystem::path dir = endpointDirectory();
    std::filesystem::remove(endpointFile(dir, currentPid(), window), ec);
#if !defined(_WIN32)
    std::filesystem::remove(socketFile(dir, currentPid(), window), ec);
#endif
}

std::vector<Endpoint> listEndpoints() {
    const std::filesystem::path dir = endpointDirectory();
    std::vector<Endpoint> found;
    std::error_code ec;
    for (const auto& entry : std::filesystem::directory_iterator(dir, ec)) {
        const std::string file = text(entry.path().filename());
        if (!file.starts_with("agent-") || entry.path().extension() != ".json") {
            continue;
        }
        Endpoint e;
        try {
            const Json j = Json::parse(readFileBytes(entry.path()));
            e.pid = j.at("pid").get<long long>();
            e.started = j.value("started", 0LL);
            e.window = j.value("window", 0);
            e.project = j.value("project", std::string());
            e.agents = j.value("agents", false);
            e.name = j.value("endpoint", std::string());
        } catch (const std::exception&) {
            continue; // being written, or not ours
        }
        if (!document::lockOwnerRunning(document::LockOwner{e.pid, e.started, {}})) {
            // A window that crashed: its files go.
            std::error_code removed;
            std::filesystem::remove(entry.path(), removed);
#if !defined(_WIN32)
            std::filesystem::remove(socketFile(dir, e.pid, e.window), removed);
#endif
            continue;
        }
        found.push_back(std::move(e));
    }
    std::sort(found.begin(), found.end(), [](const Endpoint& a, const Endpoint& b) {
        if (a.started != b.started) {
            return a.started < b.started;
        }
        return a.pid != b.pid ? a.pid < b.pid : a.window < b.window;
    });
    return found;
}

namespace {

#if defined(_WIN32)

class PipeConnection final : public Connection {
public:
    explicit PipeConnection(HANDLE pipe) : pipe_(pipe) {}
    ~PipeConnection() override {
        close();
        CloseHandle(pipe_);
    }

    bool readLine(std::string& line) override {
        for (;;) {
            if (const std::size_t end = buffer_.find('\n'); end != std::string::npos) {
                line = buffer_.substr(0, end);
                buffer_.erase(0, end + 1);
                return true;
            }
            char chunk[65536];
            DWORD n = 0;
            if (!transfer(false, chunk, sizeof(chunk), n) || n == 0) {
                return false;
            }
            buffer_.append(chunk, n);
        }
    }

    bool write(const std::string& bytes) override {
        std::size_t done = 0;
        while (done < bytes.size()) {
            DWORD n = 0;
            const DWORD size =
                static_cast<DWORD>(std::min<std::size_t>(bytes.size() - done, 1 << 20));
            if (!transfer(true, const_cast<char*>(bytes.data() + done), size, n) || n == 0) {
                return false;
            }
            done += n;
        }
        return true;
    }

    void close() override {
        closed_ = true;
        CancelIoEx(pipe_, nullptr);
    }

private:
    /// One overlapped read or write, waited for: the two may run at once on two threads.
    bool transfer(bool writing, char* data, DWORD size, DWORD& n) {
        if (closed_) {
            return false;
        }
        OVERLAPPED ov{};
        ov.hEvent = CreateEventW(nullptr, TRUE, FALSE, nullptr);
        if (!ov.hEvent) {
            return false;
        }
        const BOOL started = writing ? WriteFile(pipe_, data, size, nullptr, &ov)
                                     : ReadFile(pipe_, data, size, nullptr, &ov);
        bool ok = started || GetLastError() == ERROR_IO_PENDING;
        if (ok) {
            ok = GetOverlappedResult(pipe_, &ov, &n, TRUE) != 0;
        }
        CloseHandle(ov.hEvent);
        return ok && !closed_;
    }

    HANDLE pipe_;
    std::string buffer_;
    std::atomic<bool> closed_{false};
};

#else

class SocketConnection final : public Connection {
public:
    explicit SocketConnection(int fd) : fd_(fd) {}
    ~SocketConnection() override {
        close();
        ::close(fd_);
    }

    bool readLine(std::string& line) override {
        for (;;) {
            if (const std::size_t end = buffer_.find('\n'); end != std::string::npos) {
                line = buffer_.substr(0, end);
                buffer_.erase(0, end + 1);
                return true;
            }
            char chunk[65536];
            const ssize_t n = recv(fd_, chunk, sizeof(chunk), 0);
            if (n < 0 && errno == EINTR) {
                continue;
            }
            if (n <= 0) {
                return false;
            }
            buffer_.append(chunk, static_cast<std::size_t>(n));
        }
    }

    bool write(const std::string& bytes) override {
        std::size_t done = 0;
        while (done < bytes.size()) {
#if defined(MSG_NOSIGNAL)
            const ssize_t n = send(fd_, bytes.data() + done, bytes.size() - done, MSG_NOSIGNAL);
#else
            const ssize_t n = send(fd_, bytes.data() + done, bytes.size() - done, 0);
#endif
            if (n < 0 && errno == EINTR) {
                continue;
            }
            if (n <= 0) {
                return false;
            }
            done += static_cast<std::size_t>(n);
        }
        return true;
    }

    void close() override { shutdown(fd_, SHUT_RDWR); }

private:
    int fd_;
    std::string buffer_;
};

#endif

} // namespace

std::unique_ptr<Connection> connectEndpoint(const std::string& name, std::string& error) {
#if defined(_WIN32)
    const std::wstring pipe = fromText("\\\\.\\pipe\\" + name).wstring();
    for (int attempt = 0; attempt < 10; ++attempt) {
        HANDLE h = CreateFileW(pipe.c_str(), GENERIC_READ | GENERIC_WRITE, 0, nullptr,
                               OPEN_EXISTING, FILE_FLAG_OVERLAPPED, nullptr);
        if (h != INVALID_HANDLE_VALUE) {
            return std::make_unique<PipeConnection>(h);
        }
        if (GetLastError() != ERROR_PIPE_BUSY || !WaitNamedPipeW(pipe.c_str(), 2000)) {
            error = std::system_category().message(static_cast<int>(GetLastError()));
            return nullptr;
        }
    }
    error = "the window is busy";
    return nullptr;
#else
    sockaddr_un address{};
    address.sun_family = AF_UNIX;
    if (name.size() >= sizeof(address.sun_path)) {
        error = fmt::format("the socket path is too long: {}", name);
        return nullptr;
    }
    std::memcpy(address.sun_path, name.c_str(), name.size() + 1);
    const int fd = socket(AF_UNIX, SOCK_STREAM, 0);
    if (fd < 0) {
        error = std::strerror(errno);
        return nullptr;
    }
#if defined(SO_NOSIGPIPE)
    const int one = 1;
    setsockopt(fd, SOL_SOCKET, SO_NOSIGPIPE, &one, sizeof(one));
#endif
    if (connect(fd, reinterpret_cast<const sockaddr*>(&address), sizeof(address)) != 0) {
        error = std::strerror(errno);
        ::close(fd);
        return nullptr;
    }
    return std::make_unique<SocketConnection>(fd);
#endif
}

} // namespace ocam::agent
