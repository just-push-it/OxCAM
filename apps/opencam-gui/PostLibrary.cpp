// SPDX-FileCopyrightText: OxCAM contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#include "PostLibrary.hpp"

#include <ocam/foundation/Error.hpp>
#include <ocam/foundation/Json.hpp>
#include <ocam/post/PostFolder.hpp>

#include <QSettings>
#include <QStandardPaths>
#include <algorithm>

namespace ocam::gui {

std::filesystem::path PostLibrary::folder() {
    const QSettings settings;
    QString dir = settings.value(QStringLiteral("postLibraryFolder")).toString();
    if (dir.isEmpty()) {
        dir = QStandardPaths::writableLocation(QStandardPaths::AppDataLocation) +
              QStringLiteral("/posts");
    }
    std::filesystem::path path(dir.toStdU16String());
    std::error_code ec;
    std::filesystem::create_directories(path, ec);
    return path;
}

std::vector<PostLibrary::Entry> PostLibrary::load(std::vector<std::string>* problems) {
    std::vector<std::string> found;
    std::vector<post::PostFile> files;
    try {
        files = post::loadPostFolder(folder(), &found);
        // Built-in ids are reserved: a library post never replaces a built-in one (#261).
        post::dropBuiltinIds(files, &found);
    } catch (const Error& e) {
        // Nothing unchecked: a post whose id could not be checked against the built-in ones
        // might take a built-in's place.
        found.push_back(e.what());
        files.clear();
    }
    if (problems) {
        problems->insert(problems->end(), found.begin(), found.end());
    }
    std::vector<Entry> out;
    for (post::PostFile& f : files) {
        out.push_back({std::move(f.post), std::move(f.source), std::move(f.file)});
    }
    std::sort(out.begin(), out.end(), [](const Entry& a, const Entry& b) {
        return a.post.manifest().name < b.post.manifest().name;
    });
    return out;
}

namespace {

QString defaultsKey(const std::string& postId) {
    return QStringLiteral("postDefaults/") + QString::fromStdString(postId);
}

} // namespace

Json PostLibrary::userDefaults(const std::string& postId) {
    const QString text = QSettings().value(defaultsKey(postId)).toString();
    if (text.isEmpty()) {
        return Json::object();
    }
    try {
        Json values = parseJson(text.toStdString(), "post defaults");
        return values.is_object() ? values : Json::object();
    } catch (const Error&) {
        return Json::object(); // unreadable: as if none were saved
    }
}

void PostLibrary::setUserDefaults(const std::string& postId, const Json& values) {
    QSettings().setValue(defaultsKey(postId), QString::fromStdString(dumpJson(values)));
}

} // namespace ocam::gui
