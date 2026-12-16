// SPDX-FileCopyrightText: OxCAM contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#include "SnippetLibrary.hpp"

#include <ocam/document/Snippets.hpp>
#include <ocam/foundation/Error.hpp>

#include <QDateTime>
#include <QSettings>
#include <QStandardPaths>

namespace ocam::gui {

std::filesystem::path SnippetLibrary::folder() {
    const QSettings settings;
    QString dir = settings.value(QStringLiteral("snippetLibraryFolder")).toString();
    if (dir.isEmpty()) {
        dir = QStandardPaths::writableLocation(QStandardPaths::AppDataLocation) +
              QStringLiteral("/snippets");
    }
    std::filesystem::path path(dir.toStdU16String());
    std::error_code ec;
    if (!std::filesystem::exists(path, ec)) {
        // A new library starts with the examples, to copy or change.
        std::filesystem::create_directories(path, ec);
        for (const document::Snippet& s : document::exampleSnippets()) {
            try {
                document::saveSnippetFile(path, s);
            } catch (const Error&) {
                // An example that cannot be written is only missing from the list.
            }
        }
    }
    return path;
}

std::vector<document::Snippet> SnippetLibrary::load(std::vector<std::string>* problems) {
    return document::loadSnippetFolder(folder(), problems);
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
    document::saveSnippetFile(folder(), snippet);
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
