// SPDX-FileCopyrightText: OxCAM contributors
// SPDX-License-Identifier: GPL-3.0-or-later
//
// A folder of JavaScript posts: the built-in posts (<data>/posts, #261) and the user's post
// library are both read this way. The user's default option values of a post are a file of
// its library folder (#315).

#pragma once

#include <ocam/foundation/Json.hpp>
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

/// The user's post library folder as OxCAM's window has it by default: "posts" in OxCAM's data
/// folder of the user (%APPDATA%\OxCAM\OxCAM on Windows, ~/Library/Application Support/OxCAM/
/// OxCAM on macOS, $XDG_DATA_HOME/OxCAM/OxCAM else, by default ~/.local/share/OxCAM/OxCAM). It is
/// not created. Empty when there is no such folder for the user (no home folder).
std::filesystem::path userPostFolder();

/// The file of the user's own default values for the program options of the post `postId`, in
/// a post library folder: <folder>/<post id>.defaults.json (#315), {option id: value}.
std::filesystem::path postDefaultsFile(const std::filesystem::path& folder,
                                       const std::string& postId);
/// The values of postDefaultsFile: an empty object when `folder` is empty, there is no file, or
/// it is not a JSON object (as if none were saved). A file there that cannot be read or is not a
/// JSON object adds a sentence naming it to `problems` (#486): the post then posts with its own
/// defaults, and the user is told so.
Json readPostDefaults(const std::filesystem::path& folder, const std::string& postId,
                      std::vector<std::string>* problems = nullptr);
/// Writes the values to postDefaultsFile, or removes the file when `values` is empty. Throws
/// Error(Io) when it cannot.
void writePostDefaults(const std::filesystem::path& folder, const std::string& postId,
                       const Json& values);

} // namespace ocam::post
