// SPDX-FileCopyrightText: OxCAM contributors
// SPDX-License-Identifier: GPL-3.0-or-later
//
// What every start of the application does, shared by oxcam-gui and the GUI test program
// (tests/gui): the style, the application's name and version, the settings and the theme.

#pragma once

#include "Appearance.hpp"

#include <QString>
#include <optional>
#include <string>
#include <vector>

class QApplication;

namespace ocam::gui {

/// Once the QApplication exists, before the command line is read: the style, the wheel guard,
/// the application's name and version (for --version).
void prepareApplication();

struct AppOptions {
    /// Keep the settings in this folder (INI files) and leave the user's data folders alone.
    std::optional<QString> settingsDir;
    /// Choose this theme, as Preferences does, and keep it.
    std::optional<ColorSchemeChoice> colorScheme;
};

/// What a start has to tell the user.
struct StartupNotes {
    /// Why the user folder could not be made (useUserFolder); empty when all is well.
    QString userFolderProblem;
    /// The operation types whose saved default lost its machining boundary
    /// (migrateOperationDefaults), for MainWindow::showDroppedBoundaryDefaults.
    std::vector<std::string> droppedBoundaries;
};

/// After the command line is read: the settings (copied from an earlier version's or OpenCAM's on
/// a first start), the STEP mesh cache, the operation defaults, translations, tooltips and the
/// theme.
StartupNotes configureApplication(QApplication& app, const AppOptions& options = {});

} // namespace ocam::gui
