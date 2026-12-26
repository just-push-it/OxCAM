// SPDX-FileCopyrightText: OxCAM contributors
// SPDX-License-Identifier: GPL-3.0-or-later
//
// Leaving a project while a sketch or a placement is being edited (#601).

#pragma once

class QString;

namespace ocam::gui {

class MainWindow;

/// --unfinished-edits-test <dir> (#601), on the sample project, copied to `dir`. With a sketch or
/// a placement on the machine changed and not finished, New Project, Open Project, Open Recent, the
/// start hub and closing the window ask about unsaved changes: Save puts the edits in the file,
/// Discard drops them and Cancel leaves the editor as it was. Unchanged, nothing is asked.
/// Returns the exit code: 0 when every check passed; each check is printed.
int checkUnfinishedEdits(MainWindow& window, const QString& directory);

} // namespace ocam::gui
