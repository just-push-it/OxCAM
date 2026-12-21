// SPDX-FileCopyrightText: OxCAM contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#include "ocam/post/PostFolder.hpp"

#include "ScriptFolder.hpp"

#include <ocam/foundation/Error.hpp>
#include <ocam/foundation/Json.hpp>

#include <fmt/format.h>

#include <cstdlib>
#include <filesystem>
#include <string>
#include <string_view>
#include <system_error>

namespace ocam::post {
namespace {

const std::string& idOf(const PostFile& p) {
    return p.post.manifest().id;
}

} // namespace

std::vector<PostFile> loadPostFolder(const std::filesystem::path& folder,
                                     std::vector<std::string>* problems) {
    return detail::loadScriptFolder<PostFile>(
        folder, problems, "post",
        [](std::string source, std::string name) {
            CancelToken cancel;
            PostScript post = PostScript::load(source, std::move(name), cancel);
            return PostFile{std::move(post), std::move(source), {}};
        },
        idOf);
}

void dropBuiltinIds(std::vector<PostFile>& posts, std::vector<std::string>* problems) {
    detail::dropReservedIds(posts, builtinPostIds(), problems, "post", idOf);
}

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

std::filesystem::path userPostFolder() {
    // Where QStandardPaths::AppDataLocation is for the organization and application "OxCAM".
    std::filesystem::path base;
#if defined(_WIN32)
    base = environmentPath("APPDATA");
#elif defined(__APPLE__)
    if (const std::filesystem::path home = environmentPath("HOME"); !home.empty()) {
        base = home / "Library" / "Application Support";
    }
#else
    base = environmentPath("XDG_DATA_HOME");
    if (base.empty() || !base.is_absolute()) {
        const std::filesystem::path home = environmentPath("HOME");
        base = home.empty() ? std::filesystem::path() : home / ".local" / "share";
    }
#endif
    if (base.empty()) {
        return {};
    }
    return base / "OxCAM" / "OxCAM" / "posts";
}

std::filesystem::path postDefaultsFile(const std::filesystem::path& folder,
                                       const std::string& postId) {
    const std::string name = postId + ".defaults.json";
    return folder / std::filesystem::path(std::u8string(name.begin(), name.end()));
}

Json readPostDefaults(const std::filesystem::path& folder, const std::string& postId,
                      std::vector<std::string>* problems) {
    if (folder.empty()) {
        return Json::object();
    }
    const std::filesystem::path file = postDefaultsFile(folder, postId);
    std::error_code ec;
    if (!std::filesystem::is_regular_file(file, ec)) {
        return Json::object();
    }
    // Unreadable: as if none were saved, which the user is told (#486).
    const auto unreadable = [&](std::string_view why) {
        if (problems) {
            problems->push_back(fmt::format(
                "{} {}: post '{}' was reset to its own defaults; save your defaults for it again",
                detail::pathText(file), why, postId));
        }
        return Json::object();
    };
    std::string bytes;
    try {
        bytes = readFileBytes(file);
    } catch (const Error&) {
        return unreadable("could not be read");
    }
    try {
        Json values = parseJson(bytes, detail::pathText(file));
        return values.is_object() ? values : unreadable("is not a JSON object");
    } catch (const Error&) {
        return unreadable("is not valid JSON");
    }
}

void writePostDefaults(const std::filesystem::path& folder, const std::string& postId,
                       const Json& values) {
    const std::filesystem::path file = postDefaultsFile(folder, postId);
    if (!values.is_object() || values.empty()) {
        std::error_code ec;
        std::filesystem::remove(file, ec);
        if (ec) {
            throw Error(ErrorCode::Io, fmt::format("{} could not be removed: {}",
                                                   detail::pathText(file), ec.message()));
        }
        return;
    }
    std::error_code ec;
    std::filesystem::create_directories(folder, ec);
    writeFileAtomic(file, dumpJson(values));
}

} // namespace ocam::post
