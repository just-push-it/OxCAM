// SPDX-FileCopyrightText: OxCAM contributors
// SPDX-License-Identifier: GPL-3.0-or-later
//
// Files the system asks the running program to open, as macOS does for a double-click (#590).

#pragma once

class QString;

namespace ocam::gui {

class MainWindow;

/// --file-open-test <dir> (#590), on the sample project, copied to `dir`. A QFileOpenEvent opens
/// its project: straight away, in place of the start hub, and after another dialog, a placement or
/// a sketch is done. With unsaved changes the user is asked first, and a project that is already
/// open stays as it is, also when another one is still loading.
/// Returns the exit code: 0 when every check passed; each check is printed.
int checkFileOpen(MainWindow& window, const QString& directory);

} // namespace ocam::gui
