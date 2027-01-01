// SPDX-FileCopyrightText: OxCAM contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#include "ocam/post/PostFolder.hpp"

#include "ScriptFolder.hpp"

#include <ocam/foundation/Error.hpp>
#include <ocam/foundation/Json.hpp>
#include <ocam/foundation/UserFolder.hpp>

#include <fmt/format.h>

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

std::filesystem::path userPostFolder() {
    const std::filesystem::path folder = userFolder();
    return folder.empty() ? folder : folder / "posts";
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
