// SPDX-FileCopyrightText: OxCAM contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#include "UserFiles.hpp"

#include "OpenCamSettings.hpp"

#include <ocam/foundation/Error.hpp>
#include <ocam/foundation/UserFolder.hpp>
#include <ocam/foundation/Uuid.hpp>

#include <QCoreApplication>
#include <QDir>
#include <QFile>
#include <QLockFile>
#include <QSettings>
#include <QStandardPaths>
#include <algorithm>
#include <system_error>

#ifdef Q_OS_WIN
#include <qt_windows.h>

#include <QThread>
#endif

namespace ocam::gui {
namespace {

namespace fs = std::filesystem;

/// The copy while it is made: this name and a random part, beside the user folder.
const std::string kCopying = "OxCAM.copying-";
/// kUserFolderMarker's name until the copy is complete.
const std::string kUnfinished = "oxcam-user-folder.unfinished";

/// userDataFolder() once useUserFolder() has taken one.
QString& chosenFolder() {
    static QString folder;
    return folder;
}

QString shown(const fs::path& path) {
    return QDir::toNativeSeparators(QString::fromStdU16String(path.u16string()));
}

[[noreturn]] void fail(const QString& what) {
    throw Error(ErrorCode::Io, what.toStdString());
}

QString tr(const char* text) {
    return QCoreApplication::translate("ocam::gui::UserFiles", text);
}

void check(const std::error_code& ec, const fs::path& path) {
    if (ec) {
        fail(QStringLiteral("%1: %2").arg(shown(path), QString::fromLocal8Bit(ec.message())));
    }
}

bool isThere(const fs::path& path) {
    std::error_code ec;
    const fs::file_status status = fs::symlink_status(path, ec);
    // A place that can't be looked at isn't free.
    return status.type() != fs::file_type::not_found;
}

/// Whether it is a folder; false when there is nothing. Throws when it can't be looked at.
bool isFolder(const fs::path& path) {
    std::error_code ec;
    const fs::file_type type = fs::status(path, ec).type();
    if (type != fs::file_type::not_found) {
        check(ec, path);
    }
    return type == fs::file_type::directory;
}

/// Where the new user folder goes: the first of userFolderPlaces() that is free. A folder with
/// subfolders named like OxCAM's libraries may be the user folder without its marker and settings:
/// then this stops, so that a new one with old files does not take its place.
fs::path newUserFolderPlace(const fs::path& profile) {
    const auto places = userFolderPlaces(profile);
    for (const fs::path& place : places) {
        if (!isThere(place)) {
            return place;
        }
        for (const char* library : {"fittings", "machines", "posts", "setup-sheets", "snippets",
                                    "tool-libraries", "workholding"}) {
            if (isFolder(place / library)) {
                fail(tr("OxCAM can't tell whether the folder %1 is its own, because the file %2 is "
                        "missing. If it is, make an empty file with that name in it. If not, "
                        "rename the folder.")
                         .arg(shown(place), QString::fromUtf8(kUserFolderMarker.data())));
            }
        }
    }
    fail(tr("%1 and %2 are there already and are not OxCAM's.")
             .arg(shown(places[0]), shown(places[1])));
}

/// Writes a copied file through to the disk: the folder must not look complete after a power cut
/// while its files are still empty.
void flush([[maybe_unused]] const fs::path& file) {
#ifdef Q_OS_WIN
    const HANDLE handle = CreateFileW(file.c_str(), GENERIC_WRITE, FILE_SHARE_READ, nullptr,
                                      OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (handle != INVALID_HANDLE_VALUE) { // else a read-only file: Windows writes it by itself
        FlushFileBuffers(handle);
        CloseHandle(handle);
    }
#endif
}

void copyFolder(const fs::path& from, const fs::path& to) {
    std::error_code ec;
    // A library folder may be a link to a synchronised folder: its files are copied too.
    fs::recursive_directory_iterator it(from, fs::directory_options::follow_directory_symlink, ec);
    check(ec, from);
    for (; it != fs::recursive_directory_iterator(); it.increment(ec), check(ec, from)) {
        const fs::path target = to / it->path().lexically_relative(from);
        const bool folder = it->is_directory(ec);
        check(ec, it->path());
        if (folder) {
            fs::create_directories(target, ec);
        } else {
            fs::copy_file(it->path(), target, ec);
            flush(target);
        }
        check(ec, it->path());
    }
}

void writeFile(const fs::path& path, const QByteArray& bytes) {
    QFile file(path);
    if (!file.open(QIODevice::WriteOnly) || file.write(bytes) != bytes.size() || !file.flush()) {
        fail(QStringLiteral("%1: %2").arg(shown(path), file.errorString()));
    }
    file.close();
    flush(path);
}

/// Renames a folder, never onto one that is there.
void putInPlace(const fs::path& from, const fs::path& to) {
#ifdef Q_OS_WIN
    // A virus scanner may still hold a file that was just written.
    for (int attempt = 0; !MoveFileExW(from.c_str(), to.c_str(), 0); ++attempt) {
        const DWORD error = GetLastError();
        const bool held = error == ERROR_ACCESS_DENIED || error == ERROR_SHARING_VIOLATION;
        if (!held || attempt == 40 || isThere(to)) {
            fail(QStringLiteral("%1: %2").arg(shown(to), qt_error_string(static_cast<int>(error))));
        }
        QThread::msleep(250);
    }
#else
    std::error_code ec =
        isThere(to) ? std::make_error_code(std::errc::file_exists) : std::error_code();
    if (!ec) {
        fs::rename(from, to, ec);
    }
    check(ec, to);
#endif
}

/// Deletes copies that earlier starts did not finish. Only while no other program copies.
void removeUnfinished(const fs::path& parent) {
    std::error_code ec;
    std::vector<fs::path> left;
    for (fs::directory_iterator it(parent, ec); !ec && it != fs::directory_iterator();
         it.increment(ec)) {
        std::error_code unreadable;
        if (it->path().filename().u8string().starts_with(
                std::u8string(kCopying.begin(), kCopying.end())) &&
            (fs::is_regular_file(it->path() / kUnfinished, unreadable) ||
             fs::is_regular_file(it->path() / kUserFolderMarker, unreadable))) {
            left.push_back(it->path());
        }
    }
    for (const fs::path& folder : left) {
        fs::remove_all(folder, ec);
    }
}

bool hasAnything(const EarlierUserFiles& earlier) {
    if (!earlier.settings->allKeys().isEmpty()) {
        return true;
    }
    if (!isFolder(earlier.data)) {
        return false;
    }
    std::error_code ec;
    const bool empty = fs::is_empty(earlier.data, ec);
    check(ec, earlier.data);
    return !empty;
}

/// Fills the new folder `copy`, which will be `folder`.
void fill(const fs::path& copy, const fs::path& folder, const EarlierUserFiles* earlier) {
    writeFile(copy / kUnfinished, QByteArray(kUserFolderMarkerText.data(),
                                             static_cast<qsizetype>(kUserFolderMarkerText.size())));
    const fs::path file = copy / kUserFolderSettings;
    writeFile(file, {});
    if (earlier) {
        if (isThere(earlier->data)) {
            copyFolder(earlier->data, copy);
        }
        QSettings settings(shown(file), QSettings::IniFormat);
        const QStringList keys = earlier->settings->allKeys();
        for (const QString& key : keys) {
            settings.setValue(
                key, repointed(earlier->settings->value(key), shown(earlier->data), shown(folder)));
        }
        settings.sync();
        if (earlier->settings->status() != QSettings::NoError ||
            settings.status() != QSettings::NoError) {
            fail(tr("The settings could not be written to %1.").arg(shown(file)));
        }
        flush(file);
    }
    std::error_code ec;
    fs::rename(copy / kUnfinished, copy / kUserFolderMarker, ec);
    check(ec, copy);
}

} // namespace

fs::path makeUserFolder(const fs::path& profile, const std::vector<EarlierUserFiles>& earlier) {
    if (auto folder = findUserFolder(profile)) {
        if (!isThere(*folder / kUserFolderMarker)) { // found by its settings: the user deleted it
            QFile marker(*folder / kUserFolderMarker);
            if (marker.open(QIODevice::WriteOnly)) {
                marker.write(kUserFolderMarkerText.data(),
                             static_cast<qsizetype>(kUserFolderMarkerText.size()));
            }
        }
        return *folder;
    }
    if (profile.empty()) {
        fail(tr("Windows does not say where your user folder is."));
    }
    QLockFile lock(shown(profile / ".oxcam-user-folder.lock"));
    // However long the other one copies: only a program that has ended gives up its lock.
    lock.setStaleLockTime(0);
    if (!lock.lock()) {
        fail(tr("OxCAM can't write to %1.").arg(shown(profile)));
    }
    // Made by another OxCAM meanwhile.
    if (auto folder = findUserFolder(profile)) {
        return *folder;
    }
    const fs::path place = newUserFolderPlace(profile);
    const fs::path parent = place.parent_path();
    std::error_code ec;
    fs::create_directories(parent, ec);
    check(ec, parent);
    removeUnfinished(parent);

    const fs::path copy = parent / (kCopying + Uuid::generate().toString());
    fs::create_directory(copy, ec);
    check(ec, copy);
    try {
        const auto source = std::find_if(earlier.begin(), earlier.end(), hasAnything);
        fill(copy, place, source == earlier.end() ? nullptr : &*source);
        putInPlace(copy, place);
    } catch (...) {
        fs::remove_all(copy, ec);
        throw;
    }
    return place;
}

QString useUserFolder() {
#ifdef Q_OS_WIN
    const auto data = [](const QString& name) {
        return fs::path(applicationDataFolder(name).toStdU16String());
    };
    const QString oxcam = QStringLiteral("OxCAM");
    const QString opencam = QStringLiteral("OpenCAM"); // its name before (ADR-0005)
    QSettings registry(QSettings::NativeFormat, QSettings::UserScope, oxcam, oxcam);
    QSettings openCamRegistry(QSettings::NativeFormat, QSettings::UserScope, opencam, opencam);
    registry.setFallbacksEnabled(false);
    openCamRegistry.setFallbacksEnabled(false);
    try {
        const fs::path folder = makeUserFolder(
            userProfile(), {{data(oxcam), &registry}, {data(opencam), &openCamRegistry}});
        // The settings file is <path>/<organization>/<application>.ini: OxCAM.ini in the folder.
        QSettings::setDefaultFormat(QSettings::IniFormat);
        QSettings::setPath(QSettings::IniFormat, QSettings::UserScope, shown(folder.parent_path()));
        chosenFolder() = QString::fromStdU16String(folder.generic_u16string());
    } catch (const std::exception& e) {
        return tr("Your settings and libraries could not be copied to %1.\n\n%2\n\nOxCAM uses the "
                  "ones in %3 and tries again the next time it starts.")
            .arg(shown(userFolderPlaces(userProfile())[0]), QString::fromUtf8(e.what()),
                 shown(data(oxcam)));
    }
#endif
    return {};
}

QString userDataFolder() {
    return chosenFolder().isEmpty()
               ? QStandardPaths::writableLocation(QStandardPaths::AppDataLocation)
               : chosenFolder();
}

} // namespace ocam::gui
