// SPDX-FileCopyrightText: OxCAM contributors
// SPDX-License-Identifier: GPL-3.0-or-later
//
// oxcam-capped-run <program> <args...>
//
// Runs a shipped program under the test memory cap, so the program itself carries no test code
// (ADR-0009). The cap is OCAM_MEMORY_CAP_GB in the environment, or else
// OCAM_MEMORY_CAP_DEFAULT_GB from the build (OCAM_TEST_MEMORY_CAP_GB); 0 means no cap. It is the
// same cap as tests/support/MemoryCap.cpp, which the test programs compile in.
//
// Windows: the program runs in a job object with a process memory limit; the launcher waits for
// it, says so when it reached the cap and returns its exit code (99 when the cap stopped it).
// Linux: the launcher sets RLIMIT_AS and replaces itself with the program. Elsewhere, and under
// sanitizers, it runs the program uncapped, as MemoryCap.cpp does.

#include <cstdio>
#include <cstdlib>

#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>

#include <string>
#else
#include <unistd.h>

#include <cerrno>
#include <cstring>
#ifdef __linux__
#include <sys/resource.h>
#endif
#endif

#if defined(__SANITIZE_ADDRESS__) || defined(__SANITIZE_THREAD__)
#define OCAM_MEMORY_CAP_SANITIZED 1
#elif defined(__has_feature)
#if __has_feature(address_sanitizer) || __has_feature(thread_sanitizer)
#define OCAM_MEMORY_CAP_SANITIZED 1
#endif
#endif

namespace {

[[maybe_unused]] double requestedCapGb() { // unused under sanitizers
#ifdef _WIN32
    char text[32];
    const DWORD length = GetEnvironmentVariableA("OCAM_MEMORY_CAP_GB", text, sizeof(text));
    const char* value = length > 0 && length < sizeof(text) ? text : nullptr;
#else
    const char* value = std::getenv("OCAM_MEMORY_CAP_GB");
#endif
    if (value) {
        char* end = nullptr;
        const double gb = std::strtod(value, &end);
        if (end != value && gb >= 0.0) {
            return gb;
        }
    }
    return OCAM_MEMORY_CAP_DEFAULT_GB;
}

double capGb() {
#if defined(OCAM_MEMORY_CAP_SANITIZED)
    return 0.0; // sanitizers reserve far more address space than the program uses
#else
    return requestedCapGb();
#endif
}

#ifdef _WIN32

/// Appends one argument to a command line, quoted the way the C runtime splits it again.
void appendArgument(std::wstring& line, const wchar_t* argument) {
    if (!line.empty()) {
        line += L' ';
    }
    const std::wstring text = argument;
    if (!text.empty() && text.find_first_of(L" \t\n\v\"") == std::wstring::npos) {
        line += text;
        return;
    }
    line += L'"';
    std::size_t backslashes = 0;
    for (const wchar_t c : text) {
        if (c == L'\\') {
            ++backslashes;
            continue;
        }
        // Backslashes are literal unless they come before a quote.
        line.append(c == L'"' ? backslashes * 2 + 1 : backslashes, L'\\');
        backslashes = 0;
        line += c;
    }
    line.append(backslashes * 2, L'\\');
    line += L'"';
}

int run(int argc, wchar_t** argv) {
    std::wstring commandLine;
    for (int i = 1; i < argc; ++i) {
        appendArgument(commandLine, argv[i]);
    }

    // The job keeps the program from outliving the launcher (a CTest timeout stops the launcher).
    const HANDLE job = CreateJobObjectW(nullptr, nullptr);
    const HANDLE port = CreateIoCompletionPort(INVALID_HANDLE_VALUE, nullptr, 0, 1);
    if (!job || !port) {
        std::fprintf(stderr, "oxcam-capped-run: cannot create a job object\n");
        return 125;
    }
    const double gb = capGb();
    JOBOBJECT_EXTENDED_LIMIT_INFORMATION limits{};
    limits.BasicLimitInformation.LimitFlags = JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE;
    if (gb > 0.0) {
        limits.BasicLimitInformation.LimitFlags |= JOB_OBJECT_LIMIT_PROCESS_MEMORY;
        limits.ProcessMemoryLimit = static_cast<SIZE_T>(gb * 1024.0 * 1024.0 * 1024.0);
    }
    JOBOBJECT_ASSOCIATE_COMPLETION_PORT association{};
    association.CompletionKey = job;
    association.CompletionPort = port;
    if (!SetInformationJobObject(job, JobObjectExtendedLimitInformation, &limits, sizeof(limits)) ||
        !SetInformationJobObject(job, JobObjectAssociateCompletionPortInformation, &association,
                                 sizeof(association))) {
        std::fprintf(stderr, "oxcam-capped-run: cannot set the memory cap\n");
        return 125;
    }

    STARTUPINFOW startup{};
    startup.cb = sizeof(startup);
    PROCESS_INFORMATION process{};
    // A path, as for execv: no search, and "bin/x.exe" works as well as "bin\x.exe".
    wchar_t program[MAX_PATH * 4];
    const DWORD programLength = GetFullPathNameW(argv[1], MAX_PATH * 4, program, nullptr);
    if (programLength == 0 || programLength >= MAX_PATH * 4 ||
        !CreateProcessW(program, commandLine.data(), nullptr, nullptr, TRUE, CREATE_SUSPENDED,
                        nullptr, nullptr, &startup, &process)) {
        std::fprintf(stderr, "oxcam-capped-run: cannot start %ls (error %lu)\n", argv[1],
                     GetLastError());
        return 127;
    }
    // Suspended until it is in the job, so it cannot allocate past the cap first.
    if (!AssignProcessToJobObject(job, process.hProcess)) {
        std::fprintf(stderr, "oxcam-capped-run: cannot cap %ls (error %lu)\n", argv[1],
                     GetLastError());
        TerminateProcess(process.hProcess, 125);
        return 125;
    }
    ResumeThread(process.hThread);
    WaitForSingleObject(process.hProcess, INFINITE);
    DWORD exitCode = 0;
    GetExitCodeProcess(process.hProcess, &exitCode);

    // The job posts its messages in order: a memory limit message comes before the exit message.
    bool capReached = false;
    DWORD message = 0;
    ULONG_PTR key = 0;
    LPOVERLAPPED data = nullptr;
    while (GetQueuedCompletionStatus(port, &message, &key, &data, 1000)) {
        if (message == JOB_OBJECT_MSG_PROCESS_MEMORY_LIMIT) {
            capReached = true;
        } else if (message == JOB_OBJECT_MSG_EXIT_PROCESS ||
                   message == JOB_OBJECT_MSG_ABNORMAL_EXIT_PROCESS ||
                   message == JOB_OBJECT_MSG_ACTIVE_PROCESS_ZERO) {
            break;
        }
    }
    if (capReached && exitCode != 0) {
        std::fprintf(stderr,
                     "Test stopped: it reached the memory cap of %g GB (OCAM_MEMORY_CAP_GB). This "
                     "usually means a runaway allocation.\n",
                     gb);
        return 99;
    }
    return static_cast<int>(exitCode);
}

#else

int run(int /*argc*/, char** argv) {
    const double gb = capGb();
#ifdef __linux__
    if (gb > 0.0) {
        const auto bytes = static_cast<rlim_t>(gb * 1024.0 * 1024.0 * 1024.0);
        const rlimit limit{bytes, bytes};
        if (setrlimit(RLIMIT_AS, &limit) != 0) {
            std::fprintf(stderr, "oxcam-capped-run: cannot set the memory cap: %s\n",
                         std::strerror(errno));
            return 125;
        }
    }
#else
    (void)gb; // no cap here, as in MemoryCap.cpp
#endif
    execv(argv[1], argv + 1);
    std::fprintf(stderr, "oxcam-capped-run: cannot start %s: %s\n", argv[1], std::strerror(errno));
    return 127;
}

#endif

} // namespace

#ifdef _WIN32
int wmain(int argc, wchar_t** argv) {
#else
int main(int argc, char** argv) {
#endif
    if (argc < 2) {
        std::fprintf(stderr, "usage: oxcam-capped-run <program> <args...>\n");
        return 125;
    }
    return run(argc, argv);
}
