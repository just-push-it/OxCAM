// SPDX-FileCopyrightText: OxCAM contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#include "AppStartup.hpp"

#include "AppStyle.hpp"
#include "OpenCamSettings.hpp"
#include "OperationDefaults.hpp"
#include "PostLibrary.hpp"
#include "ToolTips.hpp"
#include "Translations.hpp"
#include "UserFiles.hpp"
#include "WheelGuard.hpp"

#include <ocam/document/StepBodies.hpp>
#include <ocam/foundation/Version.hpp>

#include <QApplication>
#include <QDir>
#include <QSettings>
#include <QStandardPaths>
#include <filesystem>

namespace ocam::gui {

void prepareApplication() {
    QApplication::setStyle(new AppStyle);
    // The wheel changes a field only when it has the focus: scrolling a page does not.
    WheelGuard::install();
    QApplication::setApplicationName(QStringLiteral("OxCAM"));
    QApplication::setOrganizationName(QStringLiteral("OxCAM"));
    QApplication::setApplicationVersion(QString::fromUtf8(
        ocam::kVersionString.data(), static_cast<int>(ocam::kVersionString.size())));
    // The ox (docs/branding): window, taskbar and dialog icon. 16 and 24 px are a simpler
    // drawing that stays readable. On Linux the desktop file (oxcam.desktop) names it too.
    QIcon icon;
    for (const int size : {16, 24, 32, 48, 64, 128, 256}) {
        icon.addFile(QStringLiteral(":/icons/oxcam-%1.png").arg(size), QSize(size, size));
    }
    QApplication::setWindowIcon(icon);
    QGuiApplication::setDesktopFileName(QStringLiteral("oxcam"));
}

StartupNotes configureApplication(QApplication& app, const AppOptions& options) {
    StartupNotes notes;
    if (options.settingsDir) {
        QSettings::setDefaultFormat(QSettings::IniFormat);
        QSettings::setPath(QSettings::IniFormat, QSettings::UserScope, *options.settingsDir);
    } else {
        notes.userFolderProblem = useUserFolder();
    }
    // Settings of their own (tests) leave the user's data folders alone.
    importOpenCamSettings(!options.settingsDir);
    // Meshes made from STEP parts, kept between sessions (a real machine loads in about 2 s
    // from STEP, 0.1 s from these). Always safe to delete.
    {
        const QString cache =
            options.settingsDir
                ? QDir(*options.settingsDir).filePath(QStringLiteral("step-meshes"))
                : QDir(QStandardPaths::writableLocation(QStandardPaths::CacheLocation))
                      .filePath(QStringLiteral("step-meshes"));
        ocam::document::setStepMeshCacheFolder(std::filesystem::path(cache.toStdU16String()));
    }
    notes.droppedBoundaries = migrateOperationDefaults();
    PostLibrary::moveDefaultsOutOfSettings();
    installTranslations();
    installToolTipFormatting(app);
    if (options.colorScheme) {
        setChosenColorScheme(*options.colorScheme);
    }
    applyColorScheme(chosenColorScheme());
    return notes;
}

} // namespace ocam::gui
