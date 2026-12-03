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
// After windows.h:
#include <aclapi.h>
#include <bcrypt.h>
#include <sddl.h>
#include <tlhelp32.h>
#else
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/types.h>
#include <sys/un.h>
#include <unistd.h>
#if defined(__APPLE__)
#include <libproc.h>
#include <sys/proc_info.h>
#endif

#include <cerrno>
#include <climits>
#include <cstring>
#include <fstream>
#include <sstream>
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

/// The longest socket file name in a folder: agent-<pid>-<window>.sock.
constexpr std::size_t kLongestSocketFile = sizeof("/agent-4294967295-9999.sock");

/// A folder of this user's that only they can open, made when missing.
std::filesystem::path privateFolder(const std::filesystem::path& dir) {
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
}

#if defined(__APPLE__)
/// A process's executable, and its parent.
std::string programOf(long long pid) {
    char path[PROC_PIDPATHINFO_MAXSIZE] = {};
    const int size = proc_pidpath(static_cast<int>(pid), path, sizeof(path));
    return size > 0 ? std::string(path, static_cast<std::size_t>(size)) : std::string();
}

long long parentOf(long long pid) {
    proc_bsdinfo info{};
    if (proc_pidinfo(static_cast<int>(pid), PROC_PIDTBSDINFO, 0, &info, PROC_PIDTBSDINFO_SIZE) !=
        PROC_PIDTBSDINFO_SIZE) {
        return 0;
    }
    return static_cast<long long>(info.pbi_ppid);
}
#else
std::string readText(const std::filesystem::path& file) {
    std::ifstream in(file, std::ios::binary);
    std::stringstream s;
    s << in.rdbuf();
    return s.str();
}

/// A process's executable, and its parent (Linux /proc).
std::string programOf(long long pid) {
    std::error_code ec;
    const auto exe = std::filesystem::read_symlink(fmt::format("/proc/{}/exe", pid), ec);
    return ec ? std::string() : text(exe);
}

long long parentOf(long long pid) {
    // /proc/<pid>/stat: pid (comm) state ppid ...; comm may hold spaces and parentheses.
    const std::string stat = readText(fmt::format("/proc/{}/stat", pid));
    const std::size_t close = stat.rfind(')');
    if (close == std::string::npos) {
        return 0;
    }
    std::istringstream rest(stat.substr(close + 1));
    std::string state;
    long long ppid = 0;
    rest >> state >> ppid;
    return ppid;
}
#endif

/// The process at the other end of a connected Unix socket, and its user; false when the
/// system cannot say.
bool socketPeer(int fd, long long& pid, uid_t& uid) {
#if defined(SO_PEERCRED)
    ucred peer{};
    socklen_t size = sizeof(peer);
    if (getsockopt(fd, SOL_SOCKET, SO_PEERCRED, &peer, &size) != 0) {
        return false;
    }
    pid = static_cast<long long>(peer.pid);
    uid = peer.uid;
    return true;
#elif defined(LOCAL_PEERPID)
    pid_t peer = 0;
    socklen_t size = sizeof(peer);
    gid_t gid = 0;
    if (getsockopt(fd, SOL_LOCAL, LOCAL_PEERPID, &peer, &size) != 0 ||
        getpeereid(fd, &uid, &gid) != 0) {
        return false;
    }
    pid = static_cast<long long>(peer);
    return true;
#else
    (void)fd;
    (void)pid;
    (void)uid;
    return false;
#endif
}
#endif

#if defined(_WIN32)
std::filesystem::path fromText(const std::string& s) {
    return std::filesystem::path(std::u8string(s.begin(), s.end()));
}

std::string fromWide(const std::wstring& w) {
    return text(std::filesystem::path(w));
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

/// This process's user (its SID, kept in the buffer).
class UserSid {
public:
    UserSid() {
        HANDLE token = nullptr;
        if (!OpenProcessToken(GetCurrentProcess(), TOKEN_QUERY, &token)) {
            return;
        }
        DWORD size = 0;
        GetTokenInformation(token, TokenUser, nullptr, 0, &size);
        buffer_.resize(size);
        if (size == 0 || !GetTokenInformation(token, TokenUser, buffer_.data(), size, &size)) {
            buffer_.clear();
        }
        CloseHandle(token);
    }

    PSID sid() const {
        return buffer_.empty() ? nullptr
                               : reinterpret_cast<const TOKEN_USER*>(buffer_.data())->User.Sid;
    }

    std::string text() const {
        LPSTR s = nullptr;
        if (!sid() || !ConvertSidToStringSidA(sid(), &s)) {
            return {};
        }
        std::string out(s);
        LocalFree(s);
        return out;
    }

    bool owns(PSID owner) const { return sid() && owner && EqualSid(owner, sid()); }

private:
    std::vector<unsigned char> buffer_;
};

std::string windowsError(DWORD code) {
    return std::system_category().message(static_cast<int>(code));
}

/// The folder, made when missing with only the user (and the system) let in; refused when it is
/// another account's or a link.
std::filesystem::path privateFolder(const std::filesystem::path& dir) {
    const UserSid user;
    const std::string sid = user.text();
    if (sid.empty()) {
        throw Error(ErrorCode::Io, "cannot tell which user this program runs as");
    }
    const std::string sddl = fmt::format("O:{0}D:P(A;OICI;FA;;;{0})(A;OICI;FA;;;SY)", sid);
    PSECURITY_DESCRIPTOR descriptor = nullptr;
    if (!ConvertStringSecurityDescriptorToSecurityDescriptorA(sddl.c_str(), SDDL_REVISION_1,
                                                              &descriptor, nullptr)) {
        throw Error(ErrorCode::Io, fmt::format("cannot describe the folder {}'s access: {}",
                                               text(dir), windowsError(GetLastError())));
    }
    SECURITY_ATTRIBUTES attributes{sizeof(SECURITY_ATTRIBUTES), descriptor, FALSE};
    const BOOL made = CreateDirectoryW(dir.c_str(), &attributes);
    const DWORD madeError = GetLastError();
    LocalFree(descriptor);
    if (!made && madeError != ERROR_ALREADY_EXISTS) {
        throw Error(ErrorCode::Io, fmt::format("cannot make the folder {}: {}", text(dir),
                                               windowsError(madeError)));
    }
    const DWORD attributesNow = GetFileAttributesW(dir.c_str());
    PSID owner = nullptr;
    PSECURITY_DESCRIPTOR found = nullptr;
    const bool ours =
        attributesNow != INVALID_FILE_ATTRIBUTES &&
        (attributesNow & FILE_ATTRIBUTE_DIRECTORY) != 0 &&
        (attributesNow & FILE_ATTRIBUTE_REPARSE_POINT) == 0 &&
        GetNamedSecurityInfoW(dir.c_str(), SE_FILE_OBJECT, OWNER_SECURITY_INFORMATION, &owner,
                              nullptr, nullptr, nullptr, &found) == ERROR_SUCCESS &&
        user.owns(owner);
    if (found) {
        LocalFree(found);
    }
    if (!ours) {
        throw Error(ErrorCode::Io,
                    fmt::format("{} is not a folder of this user's: another account may have made "
                                "it. Remove it, or set TEMP to a folder of your own",
                                text(dir)));
    }
    return dir;
}

/// A process's executable (UTF-8), empty when it cannot be read.
std::string programOf(long long pid) {
    HANDLE process = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, static_cast<DWORD>(pid));
    if (!process) {
        return {};
    }
    wchar_t path[MAX_PATH * 4] = {};
    DWORD size = MAX_PATH * 4;
    std::string out;
    if (QueryFullProcessImageNameW(process, 0, path, &size)) {
        out = fromWide(std::wstring(path, size));
    }
    CloseHandle(process);
    return out;
}

long long parentOf(long long pid) {
    HANDLE snapshot = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
    if (snapshot == INVALID_HANDLE_VALUE) {
        return 0;
    }
    PROCESSENTRY32W entry{};
    entry.dwSize = sizeof(entry);
    long long parent = 0;
    for (BOOL more = Process32FirstW(snapshot, &entry); more;
         more = Process32NextW(snapshot, &entry)) {
        if (static_cast<long long>(entry.th32ProcessID) == pid) {
            parent = static_cast<long long>(entry.th32ParentProcessID);
            break;
        }
    }
    CloseHandle(snapshot);
    return parent;
}
#endif

} // namespace

std::filesystem::path endpointDirectory() {
#if defined(_WIN32)
    std::error_code ec;
    const std::filesystem::path temp = std::filesystem::temp_directory_path(ec);
    if (ec) {
        throw Error(ErrorCode::Io, fmt::format("no folder for temporary files: {}", ec.message()));
    }
    return privateFolder(temp / "oxcam-agents");
#else
    const std::filesystem::path fallback =
        std::filesystem::path("/tmp") / fmt::format("oxcam-{}", getuid());
    const char* runtime = std::getenv("XDG_RUNTIME_DIR");
    if (runtime && *runtime && std::filesystem::is_directory(runtime)) {
        const std::filesystem::path dir = std::filesystem::path(runtime) / "oxcam";
        // A socket's path must fit in sockaddr_un: a runtime folder too deep for it is not used.
        if (dir.native().size() + kLongestSocketFile <= sizeof(sockaddr_un::sun_path)) {
            return privateFolder(dir);
        }
    }
    return privateFolder(fallback);
#endif
}

std::string endpointName(int window) {
#if defined(_WIN32)
    // A random part nobody can guess: the pipe cannot be made before the window makes it.
    unsigned char random[16] = {};
    if (!BCRYPT_SUCCESS(
            BCryptGenRandom(nullptr, random, sizeof(random), BCRYPT_USE_SYSTEM_PREFERRED_RNG))) {
        throw Error(ErrorCode::Io, "cannot make a random name for the window's pipe");
    }
    std::string hex;
    for (const unsigned char b : random) {
        hex += fmt::format("{:02x}", b);
    }
    return fmt::format("oxcam-agent-{}-{}-{}-{}", userName(), currentPid(), window, hex);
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
    Json j{{"pid", endpoint.pid},       {"started", endpoint.started},
           {"window", endpoint.window}, {"project", endpoint.project},
           {"agents", endpoint.agents}, {"endpoint", endpoint.name}};
    if (!endpoint.problem.empty()) {
        j["problem"] = endpoint.problem;
    }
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
            e.problem = j.value("problem", std::string());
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
    explicit PipeConnection(HANDLE pipe)
        : pipe_(pipe), closed_(CreateEventW(nullptr, TRUE, FALSE, nullptr)) {}
    ~PipeConnection() override {
        close();
        CloseHandle(pipe_);
        if (closed_) {
            CloseHandle(closed_);
        }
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
        if (closed_) {
            SetEvent(closed_);
        }
    }

private:
    /// One overlapped read or write, waited for together with close(): the two may run at once
    /// on two threads, and a close() at any moment ends both.
    bool transfer(bool writing, char* data, DWORD size, DWORD& n) {
        if (!closed_ || WaitForSingleObject(closed_, 0) == WAIT_OBJECT_0) {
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
            const HANDLE events[2] = {ov.hEvent, closed_};
            const DWORD woke = WaitForMultipleObjects(2, events, FALSE, INFINITE);
            if (woke != WAIT_OBJECT_0) {
                CancelIoEx(pipe_, &ov);
                ok = false;
            }
            // Waits for the I/O to end (done or cancelled) before `ov` and `data` go.
            const bool done = GetOverlappedResult(pipe_, &ov, &n, TRUE) != 0;
            ok = ok && done;
        }
        CloseHandle(ov.hEvent);
        return ok;
    }

    HANDLE pipe_;
    HANDLE closed_; ///< Set by close(); manual reset.
    std::string buffer_;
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

std::unique_ptr<Connection> connectEndpoint(const Endpoint& endpoint, std::string& error) {
#if defined(_WIN32)
    const std::wstring pipe = fromText("\\\\.\\pipe\\" + endpoint.name).wstring();
    for (int attempt = 0; attempt < 10; ++attempt) {
        // SECURITY_IDENTIFICATION: whoever serves the pipe may learn who connected, but may not
        // act as the user.
        HANDLE h = CreateFileW(
            pipe.c_str(), GENERIC_READ | GENERIC_WRITE, 0, nullptr, OPEN_EXISTING,
            FILE_FLAG_OVERLAPPED | SECURITY_SQOS_PRESENT | SECURITY_IDENTIFICATION, nullptr);
        if (h != INVALID_HANDLE_VALUE) {
            // What answers must be the window's process, and the pipe the user's: a pipe of the
            // name that another program made first is not the window.
            ULONG server = 0;
            if (!GetNamedPipeServerProcessId(h, &server) ||
                static_cast<long long>(server) != endpoint.pid) {
                error = fmt::format("the pipe {} is served by process {}, not by OxCAM's window "
                                    "(process {}): not connecting to it",
                                    endpoint.name, server, endpoint.pid);
                CloseHandle(h);
                return nullptr;
            }
            const UserSid user;
            PSID owner = nullptr;
            PSECURITY_DESCRIPTOR descriptor = nullptr;
            const bool ours =
                GetSecurityInfo(h, SE_KERNEL_OBJECT, OWNER_SECURITY_INFORMATION, &owner, nullptr,
                                nullptr, nullptr, &descriptor) == ERROR_SUCCESS &&
                user.owns(owner);
            if (descriptor) {
                LocalFree(descriptor);
            }
            if (!ours) {
                error = fmt::format("the pipe {} is not this user's: not connecting to it",
                                    endpoint.name);
                CloseHandle(h);
                return nullptr;
            }
            return std::make_unique<PipeConnection>(h);
        }
        if (GetLastError() != ERROR_PIPE_BUSY || !WaitNamedPipeW(pipe.c_str(), 2000)) {
            error = windowsError(GetLastError());
            return nullptr;
        }
    }
    error = "the window is busy";
    return nullptr;
#else
    const std::string& name = endpoint.name;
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
    // What answers must be the window's process, and the user's.
    long long peerPid = 0;
    uid_t peerUid = 0;
    if (!socketPeer(fd, peerPid, peerUid) || peerUid != getuid() || peerPid != endpoint.pid) {
        error = fmt::format("the socket {} is served by process {}, not by OxCAM's window "
                            "(process {}): not connecting to it",
                            name, peerPid, endpoint.pid);
        ::close(fd);
        return nullptr;
    }
    return std::make_unique<SocketConnection>(fd);
#endif
}

Peer connectionPeer(std::intptr_t handle) {
    Peer p;
#if defined(_WIN32)
    const auto pipe = reinterpret_cast<HANDLE>(handle);
    wchar_t computer[256] = {};
    // Succeeds only for a client on another computer (or one that came through SMB); a local
    // one fails with ERROR_PIPE_LOCAL. Any other failure cannot tell: taken as remote.
    p.remote = GetNamedPipeClientComputerNameW(pipe, computer, sizeof(computer)) != 0 ||
               GetLastError() != ERROR_PIPE_LOCAL;
    ULONG pid = 0;
    if (GetNamedPipeClientProcessId(pipe, &pid)) {
        p.pid = static_cast<long long>(pid);
    }
#else
    long long pid = 0;
    uid_t uid = 0;
    if (socketPeer(static_cast<int>(handle), pid, uid)) {
        p.pid = pid;
    }
#endif
    if (p.pid > 0 && !p.remote) {
        p.program = programOf(p.pid);
        p.parentPid = parentOf(p.pid);
        if (p.parentPid > 0) {
            p.parent = programOf(p.parentPid);
        }
    }
    return p;
}

} // namespace ocam::agent
