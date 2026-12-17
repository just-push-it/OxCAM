// SPDX-FileCopyrightText: OxCAM contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#include "SnippetLibrary.hpp"

#include <ocam/document/Snippets.hpp>
#include <ocam/foundation/Error.hpp>

#include <fmt/format.h>

#include <QDateTime>
#include <QSettings>
#include <QStandardPaths>
#include <utility>

namespace ocam::gui {

namespace {

/// The library folder, and whether it is there: a new one is made with the examples. When they
/// cannot be read, it is not made (so a repaired data folder gives them the next time), and the
/// reason goes to `problems`.
std::pair<std::filesystem::path, bool> libraryFolder(std::vector<std::string>* problems) {
    const QSettings settings;
    QString dir = settings.value(QStringLiteral("snippetLibraryFolder")).toString();
    if (dir.isEmpty()) {
        dir = QStandardPaths::writableLocation(QStandardPaths::AppDataLocation) +
              QStringLiteral("/snippets");
    }
    std::filesystem::path path(dir.toStdU16String());
    std::error_code ec;
    if (std::filesystem::exists(path, ec)) {
        return {path, true};
    }
    // A new library starts with the examples, to copy or change.
    std::vector<document::Snippet> examples;
    try {
        examples = document::exampleSnippets();
    } catch (const Error& e) {
        if (problems) {
            problems->push_back(fmt::format("the example snippets: {}", e.what()));
        }
        return {path, false};
    }
    std::filesystem::create_directories(path, ec);
    for (const document::Snippet& s : examples) {
        try {
            document::saveSnippetFile(path, s);
        } catch (const Error&) {
            // An example that cannot be written is only missing from the list.
        }
    }
    return {path, true};
}

} // namespace

std::filesystem::path SnippetLibrary::folder() {
    return libraryFolder(nullptr).first;
}

std::vector<document::Snippet> SnippetLibrary::load(std::vector<std::string>* problems) {
    const auto [path, there] = libraryFolder(problems);
    if (!there) {
        return {};
    }
    return document::loadSnippetFolder(path, problems);
}

std::optional<document::Snippet> SnippetLibrary::find(const std::string& id) {
    for (document::Snippet& s : load()) {
        if (s.id == id) {
            return std::move(s);
        }
    }
    return std::nullopt;
}

void SnippetLibrary::save(document::Snippet snippet) {
    snippet.modified = now();
    const std::filesystem::path path = folder();
    std::error_code ec;
    std::filesystem::create_directories(path, ec); // not made when the examples were missing
    document::saveSnippetFile(path, snippet);
}

void SnippetLibrary::remove(const std::string& id) {
    document::removeSnippetFile(folder(), id);
}

std::string SnippetLibrary::now() {
    return QDateTime::currentDateTimeUtc()
        .toString(QStringLiteral("yyyy-MM-ddTHH:mm:ssZ"))
        .toStdString();
}

} // namespace ocam::gui
