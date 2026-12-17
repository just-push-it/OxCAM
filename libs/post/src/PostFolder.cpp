// SPDX-FileCopyrightText: OxCAM contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#include "ocam/post/PostFolder.hpp"

#include "ScriptFolder.hpp"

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

} // namespace ocam::post
