// SPDX-FileCopyrightText: OxCAM contributors
// SPDX-License-Identifier: GPL-3.0-or-later
//
// F2 renames a project tree item in its line, not in a dialog (#322).

#pragma once

#include <QString>

namespace ocam::gui {

class MainWindow;

/// --tree-rename-test (#322), on the sample project, once its first operation has a toolpath
/// (its line then shows its time after its name):
/// - Edit > Rename (F2) on the operation opens an editor in its line holding its name alone, all
///   of it selected; Esc closes it and the name stays, with nothing to undo;
/// - F2, a new name typed and Enter: the operation has the new name, as one undo step "Rename",
///   and its line is still the one selected; Undo puts the old name back;
/// - F2, a name typed and the focus moved to the tree: renamed as with Enter; F2, an empty name
///   and Enter: nothing changes;
/// - F2 on the setup: the editor holds its name without its total;
/// - a double-click on the operation's line, or on a folder's, opens no editor and changes
///   nothing.
/// With `screenshot` (a .png path), the tree is saved there with the operation's editor open
/// before the checks.
/// Returns the exit code: 0 when every check passed; each check is printed.
int checkTreeRename(MainWindow& window, const QString& screenshot);

} // namespace ocam::gui
