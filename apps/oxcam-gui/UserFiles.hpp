// SPDX-FileCopyrightText: OxCAM contributors
// SPDX-License-Identifier: GPL-3.0-or-later
//
// The user's settings and library folder (<ocam/foundation/UserFolder.hpp>), and on Windows
// making it on the first start: a copy of the settings and libraries earlier versions kept in the
// registry and in %APPDATA% (docs/design-log/0147-user-folder-on-windows.md).

#pragma once

#include <QString>
#include <filesystem>
#include <vector>

class QSettings;

namespace ocam::gui {

/// Settings and libraries of an earlier version.
struct EarlierUserFiles {
    std::filesystem::path data; ///< Its library folder, there or not.
    QSettings* settings = nullptr;
};

/// The user folder in `profile` (findUserFolder), made when there is none: a copy of the first of
/// `earlier` that has settings or files, or empty when none has. Settings that name files in the
/// earlier library folder name the copies. Nothing of `earlier` changes.
///
/// The folder appears complete or not at all: the copy is made beside it and renamed. Programs
/// that start together wait for the one that copies. Throws Error(Io) saying what failed; then
/// there is no new folder and the next start tries again.
std::filesystem::path makeUserFolder(const std::filesystem::path& profile,
                                     const std::vector<EarlierUserFiles>& earlier);

/// Windows, once the application and organization names are set: makes the user folder when
/// needed and keeps QSettings' settings and userDataFolder() in it. When it can't be made, the
/// earlier places stay in use, and the return value says so to the user. Nothing elsewhere.
QString useUserFolder();

/// The folder with the user's libraries: the one useUserFolder() took, else
/// QStandardPaths::AppDataLocation. This process keeps to one from its start to its end.
QString userDataFolder();

} // namespace ocam::gui
