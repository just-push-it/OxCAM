// SPDX-FileCopyrightText: OxCAM contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#include "ocam/post/PostFolder.hpp"

#include <ocam/foundation/Error.hpp>
#include <ocam/foundation/Json.hpp>

#include <fmt/format.h>

#include <algorithm>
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

} // namespace ocam::post
