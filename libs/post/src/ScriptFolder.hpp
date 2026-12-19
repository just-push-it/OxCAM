// SPDX-FileCopyrightText: OxCAM contributors
// SPDX-License-Identifier: GPL-3.0-or-later
//
// Reading a folder of JavaScript programs, posts or setup sheet generators (DL-0123, DL-0124):
// one walk, one order and one id rule for both. Internal to libs/post.

#pragma once

#include <ocam/foundation/Error.hpp>
#include <ocam/foundation/Json.hpp>

#include <fmt/format.h>

#include <algorithm>
#include <filesystem>
#include <string>
#include <string_view>
#include <system_error>
#include <vector>

namespace ocam::post::detail {

inline std::string pathText(const std::filesystem::path& p) {
    const std::u8string u = p.u8string();
    return std::string(u.begin(), u.end());
}

/// Every *.js file in `folder` (not its subfolders) that `load(source, file name)` makes a File
/// of, ordered by `idOf`. A file that does not load, and one whose id another file of the folder
/// has too (the first by file name keeps it), goes into `problems` as a sentence naming the
/// file; without `problems`, it throws that as Error(Io). A missing folder is an Error(Io) naming
/// it either way. `kind` names the folder in messages ("post", "setup sheet").
template <typename File, typename Load, typename IdOf>
std::vector<File> loadScriptFolder(const std::filesystem::path& folder,
                                   std::vector<std::string>* problems, std::string_view kind,
                                   Load load, IdOf idOf) {
    auto problem = [&](std::string sentence) {
        if (!problems) {
            throw Error(ErrorCode::Io, std::move(sentence));
        }
        problems->push_back(std::move(sentence));
    };
    std::error_code ec;
    if (!std::filesystem::is_directory(folder, ec)) {
        throw Error(ErrorCode::Io,
                    fmt::format("the {} folder {} is missing", kind, pathText(folder)));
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
            problem(fmt::format("{}: cannot read it: {}", pathText(it->path()), entry.message()));
        }
    }
    if (ec) {
        throw Error(ErrorCode::Io, fmt::format("cannot read the {} folder {}: {}", kind,
                                               pathText(folder), ec.message()));
    }
    std::sort(files.begin(), files.end()); // the first of two with one id is the same each time
    std::vector<File> out;
    for (const std::filesystem::path& file : files) {
        try {
            File loaded = load(readFileBytes(file), pathText(file.filename()));
            loaded.file = file;
            const auto same =
                std::ranges::find_if(out, [&](const File& f) { return idOf(f) == idOf(loaded); });
            if (same != out.end()) {
                problem(fmt::format("{}: its id '{}' is also {}'s, in {}: give one of them "
                                    "another id in its manifest",
                                    pathText(file), idOf(loaded), pathText(same->file.filename()),
                                    pathText(folder)));
                continue;
            }
            out.push_back(std::move(loaded));
        } catch (const OperationCancelled&) {
            throw; // the rest are not loaded, and none of them is wrong
        } catch (const Error& e) {
            problem(fmt::format("{}: {}", pathText(file), e.what()));
        }
    }
    std::ranges::sort(out, {}, [&](const File& f) { return idOf(f); });
    return out;
}

/// Takes the files whose id is in `reserved` out of `files`, each with a sentence in `problems`
/// ("<file>: its id '<id>' is a built-in <kind>'s: give the <kind> another id in its manifest").
template <typename File, typename IdOf>
void dropReservedIds(std::vector<File>& files, const std::vector<std::string>& reserved,
                     std::vector<std::string>* problems, std::string_view kind, IdOf idOf) {
    std::erase_if(files, [&](const File& f) {
        if (std::ranges::find(reserved, idOf(f)) == reserved.end()) {
            return false;
        }
        if (problems) {
            problems->push_back(fmt::format("{}: its id '{}' is a built-in {}'s: give the {} "
                                            "another id in its manifest",
                                            pathText(f.file), idOf(f), kind, kind));
        }
        return true;
    });
}

} // namespace ocam::post::detail
