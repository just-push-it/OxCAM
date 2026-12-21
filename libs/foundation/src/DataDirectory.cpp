// SPDX-FileCopyrightText: OxCAM contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#include "ocam/foundation/DataDirectory.hpp"

#include "ocam/foundation/Error.hpp"

#include <fmt/format.h>

#include <cstdint>
#include <string>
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
#include <dlfcn.h>
#if defined(__linux__)
#include <link.h>
#endif
#if defined(__APPLE__)
#include <mach-o/dyld.h>
#endif
#endif

namespace ocam {
namespace {

std::string text(const std::filesystem::path& p) {
    const std::u8string u = p.u8string();
    return std::string(u.begin(), u.end());
}

/// The file of the binary (program or shared module) this function is in.
std::filesystem::path binaryFile() {
#if defined(_WIN32)
    HMODULE module = nullptr;
    if (GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS |
                               GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                           reinterpret_cast<LPCWSTR>(&binaryFile), &module) == 0) {
        module = nullptr; // the program's own
    }
    std::wstring buffer(MAX_PATH, L'\0');
    while (true) {
        const DWORD n =
            GetModuleFileNameW(module, buffer.data(), static_cast<DWORD>(buffer.size()));
        if (n == 0) {
            return {};
        }
        if (n < buffer.size()) {
            buffer.resize(n);
            return std::filesystem::path(buffer);
        }
        buffer.resize(buffer.size() * 2);
    }
#elif defined(__linux__)
    // In a shared module (the Python module) dladdr names the module's file. In the program
    // itself it names argv[0], which a launcher sets as it likes: an AppImage passes the path of
    // the .AppImage file. The program's own link map has no name; then ask the kernel.
    Dl_info info{};
    link_map* map = nullptr;
    if (dladdr1(reinterpret_cast<void*>(&binaryFile), &info, reinterpret_cast<void**>(&map),
                RTLD_DL_LINKMAP) != 0 &&
        map != nullptr && map->l_name != nullptr && map->l_name[0] != '\0' &&
        std::filesystem::path(map->l_name).is_absolute()) {
        return std::filesystem::path(map->l_name);
    }
    std::error_code ec;
    return std::filesystem::read_symlink("/proc/self/exe", ec);
#else
    Dl_info info{};
    if (dladdr(reinterpret_cast<void*>(&binaryFile), &info) != 0 && info.dli_fname &&
        std::filesystem::path(info.dli_fname).is_absolute()) {
        return std::filesystem::path(info.dli_fname);
    }
#if defined(__APPLE__)
    std::uint32_t size = 0;
    _NSGetExecutablePath(nullptr, &size);
    std::string buffer(size, '\0');
    if (_NSGetExecutablePath(buffer.data(), &size) == 0) {
        return std::filesystem::path(buffer.c_str());
    }
    return {};
#else
    std::error_code ec;
    return std::filesystem::read_symlink("/proc/self/exe", ec);
#endif
#endif
}

} // namespace

std::vector<std::filesystem::path> dataDirectoryCandidates(const std::filesystem::path& binary) {
    return {(binary / ".." / "share" / "oxcam").lexically_normal(),
            (binary / ".." / ".." / "share" / "oxcam").lexically_normal(),
            (binary / ".." / "Resources").lexically_normal()};
}

std::optional<std::filesystem::path> findDataDirectory(const std::filesystem::path& binary) {
    for (const std::filesystem::path& candidate : dataDirectoryCandidates(binary)) {
        std::error_code ec;
        if (std::filesystem::is_directory(candidate, ec)) {
            return candidate;
        }
    }
    return std::nullopt;
}

std::filesystem::path binaryFolder() {
    std::filesystem::path file = binaryFile();
    std::error_code ec;
    // A link to the program (/usr/local/bin/oxcam-cli -> /opt/oxcam/bin/oxcam-cli): where it is.
    if (const auto real = std::filesystem::canonical(file, ec); !ec) {
        file = real;
    }
    return file.parent_path();
}

const std::filesystem::path& dataDirectory() {
    static const std::optional<std::filesystem::path> found = findDataDirectory(binaryFolder());
    if (!found) {
        std::string places;
        for (const std::filesystem::path& p : dataDirectoryCandidates(binaryFolder())) {
            places += (places.empty() ? "" : ", ") + text(p);
        }
        throw Error(ErrorCode::Io,
                    fmt::format("OxCAM's data folder (its built-in posts, machines and fittings) "
                                "is missing: looked in {}. Reinstall OxCAM, or build it again",
                                places));
    }
    return *found;
}

std::filesystem::path dataPath(std::string_view relative) {
    const std::filesystem::path path =
        dataDirectory() / std::filesystem::path(std::u8string(relative.begin(), relative.end()));
    std::error_code ec;
    if (!std::filesystem::exists(path, ec)) {
        throw Error(ErrorCode::Io,
                    fmt::format("{} is missing from OxCAM's data folder: reinstall OxCAM, or "
                                "build it again",
                                text(path)));
    }
    return path;
}

} // namespace ocam
