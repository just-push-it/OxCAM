// SPDX-FileCopyrightText: OxCAM contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#include "ocam/foundation/UserFolder.hpp"

#include <cstdlib>
#include <string>
#include <system_error>

namespace ocam {
namespace {

/// An environment variable's value as a path; empty when it is not set or empty.
std::filesystem::path environmentPath(const char* name) {
#if defined(_WIN32)
    const std::wstring wide(name, name + std::char_traits<char>::length(name));
    wchar_t* value = nullptr;
    std::size_t size = 0;
    if (_wdupenv_s(&value, &size, wide.c_str()) != 0 || !value) {
        return {};
    }
    std::filesystem::path path(value);
    std::free(value);
    return path;
#else
    const char* value = std::getenv(name); // NOLINT(concurrency-mt-unsafe): read only
    return value && *value ? std::filesystem::path(value) : std::filesystem::path();
#endif
}

} // namespace

std::array<std::filesystem::path, 2> userFolderPlaces(const std::filesystem::path& profile) {
    return {profile / "OxCAM", profile / "OxCAM files" / "OxCAM"};
}

std::optional<std::filesystem::path> findUserFolder(const std::filesystem::path& profile) {
    if (profile.empty()) {
        return std::nullopt;
    }
    for (const std::string_view sign : {kUserFolderMarker, kUserFolderSettings}) {
        for (const std::filesystem::path& place : userFolderPlaces(profile)) {
            std::error_code ec;
            if (std::filesystem::is_regular_file(place / sign, ec)) {
                return place;
            }
        }
    }
    return std::nullopt;
}

std::filesystem::path userProfile() {
#if defined(_WIN32)
    return environmentPath("USERPROFILE");
#else
    return environmentPath("HOME");
#endif
}

std::filesystem::path userFolder() {
    // The last resort is where QStandardPaths::AppDataLocation is for the organization and
    // application "OxCAM".
    std::filesystem::path base;
#if defined(_WIN32)
    if (const auto folder = findUserFolder(userProfile())) {
        return *folder;
    }
    base = environmentPath("APPDATA");
#elif defined(__APPLE__)
    if (const std::filesystem::path home = userProfile(); !home.empty()) {
        base = home / "Library" / "Application Support";
    }
#else
    base = environmentPath("XDG_DATA_HOME");
    if (base.empty() || !base.is_absolute()) {
        const std::filesystem::path home = userProfile();
        base = home.empty() ? std::filesystem::path() : home / ".local" / "share";
    }
#endif
    if (base.empty()) {
        return {};
    }
    return base / "OxCAM" / "OxCAM";
}

} // namespace ocam
