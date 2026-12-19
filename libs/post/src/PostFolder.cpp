// SPDX-FileCopyrightText: OxCAM contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#include "ocam/post/PostFolder.hpp"

#include <ocam/foundation/Error.hpp>
#include <ocam/foundation/Json.hpp>

#include <fmt/format.h>

#include <algorithm>
#include <cstdlib>
#include <string>
#include <system_error>

namespace ocam::post {
namespace {

std::string text(const std::filesystem::path& p) {
    const std::u8string u = p.u8string();
    return std::string(u.begin(), u.end());
}

} // namespace

std::vector<PostFile> loadPostFolder(const std::filesystem::path& folder,
                                     std::vector<std::string>* problems) {
    auto problem = [&](std::string sentence) {
        if (!problems) {
            throw Error(ErrorCode::Io, std::move(sentence));
        }
        problems->push_back(std::move(sentence));
    };
    std::error_code ec;
    if (!std::filesystem::is_directory(folder, ec)) {
        throw Error(ErrorCode::Io, fmt::format("the post folder {} is missing", text(folder)));
    }
    std::vector<std::filesystem::path> files;
    for (std::filesystem::directory_iterator it(folder, ec), end; !ec && it != end;
         it.increment(ec)) {
        if (it->path().extension() != ".js") {
            continue;
        }
        std::error_code entry; // one file's, apart from the folder's
        if (it->is_regular_file(entry)) {
            files.push_back(it->path());
        } else if (entry) {
            problem(fmt::format("{}: cannot read it: {}", text(it->path()), entry.message()));
        }
    }
    if (ec) {
        throw Error(ErrorCode::Io,
                    fmt::format("cannot read the post folder {}: {}", text(folder), ec.message()));
    }
    std::sort(files.begin(), files.end()); // the first of two with one id is the same each time
    std::vector<PostFile> out;
    for (const std::filesystem::path& file : files) {
        const std::string name = text(file.filename());
        try {
            std::string source = readFileBytes(file);
            CancelToken cancel;
            PostScript post = PostScript::load(source, name, cancel);
            const auto same = std::ranges::find_if(
                out, [&](const PostFile& p) { return p.post.manifest().id == post.manifest().id; });
            if (same != out.end()) {
                problem(fmt::format("{}: its id '{}' is also {}'s, in {}: give one of them "
                                    "another id in its manifest",
                                    text(file), post.manifest().id, text(same->file.filename()),
                                    text(folder)));
                continue;
            }
            out.push_back({std::move(post), std::move(source), file});
        } catch (const Error& e) {
            problem(fmt::format("{}: {}", text(file), e.what()));
        }
    }
    std::ranges::sort(out, {}, [](const PostFile& p) { return p.post.manifest().id; });
    return out;
}

void dropBuiltinIds(std::vector<PostFile>& posts, std::vector<std::string>* problems) {
    const std::vector<std::string> builtins = builtinPostIds();
    std::erase_if(posts, [&](const PostFile& p) {
        if (std::ranges::find(builtins, p.post.manifest().id) == builtins.end()) {
            return false;
        }
        if (problems) {
            problems->push_back(fmt::format("{}: its id '{}' is a built-in post's: give the post "
                                            "another id in its manifest",
                                            text(p.file), p.post.manifest().id));
        }
        return true;
    });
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

Json readPostDefaults(const std::filesystem::path& folder, const std::string& postId) {
    if (folder.empty()) {
        return Json::object();
    }
    const std::filesystem::path file = postDefaultsFile(folder, postId);
    std::error_code ec;
    if (!std::filesystem::is_regular_file(file, ec)) {
        return Json::object();
    }
    try {
        Json values = parseJson(readFileBytes(file), text(file));
        return values.is_object() ? values : Json::object();
    } catch (const Error&) {
        return Json::object(); // unreadable: as if none were saved
    }
}

void writePostDefaults(const std::filesystem::path& folder, const std::string& postId,
                       const Json& values) {
    const std::filesystem::path file = postDefaultsFile(folder, postId);
    if (!values.is_object() || values.empty()) {
        std::error_code ec;
        std::filesystem::remove(file, ec);
        if (ec) {
            throw Error(ErrorCode::Io,
                        fmt::format("{} could not be removed: {}", text(file), ec.message()));
        }
        return;
    }
    std::error_code ec;
    std::filesystem::create_directories(folder, ec);
    writeFileAtomic(file, dumpJson(values));
}

} // namespace ocam::post
