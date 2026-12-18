// SPDX-FileCopyrightText: OxCAM contributors
// SPDX-License-Identifier: GPL-3.0-or-later
//
// A folder of JavaScript posts: the built-in posts (<data>/posts, #261) and the user's post
// library are both read this way.

#pragma once

#include <ocam/post/Engine.hpp>

#include <filesystem>
#include <string>
#include <vector>

namespace ocam::post {

struct PostFile {
    PostScript post;
    std::string source; ///< The file's text, as a project copies it.
    std::filesystem::path file;
};

/// Every *.js file in `folder` (not its subfolders) that loads, ordered by manifest id. A file
/// that does not load, and one whose id another file of the folder has too (the first by file
/// name keeps it), goes into `problems` as a sentence naming the file; without `problems`, it
/// throws that as Error(Io). A missing folder is an Error(Io) naming it either way.
std::vector<PostFile> loadPostFolder(const std::filesystem::path& folder,
                                     std::vector<std::string>* problems = nullptr);

/// Takes the posts whose id is a built-in post's out of `posts`, each with a sentence in
/// `problems`: built-in ids are reserved, and a user's post never replaces a built-in one
/// (docs/user/posts/writing-posts.md).
void dropBuiltinIds(std::vector<PostFile>& posts, std::vector<std::string>* problems);

} // namespace ocam::post
