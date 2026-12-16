// SPDX-FileCopyrightText: OxCAM contributors
// SPDX-License-Identifier: GPL-3.0-or-later
//
// The Libraries menu, which was the Tools menu (#257).

#pragma once

class QString;

namespace ocam::gui {

class MainWindow;

/// --libraries-menu-test <dir> (#257), on the sample project. The menu bar has "Libraries" and
/// no "Tools", each menu with a mnemonic of its own; Libraries lists Tool Libraries, then the
/// machine library, Posts (#262), the workholding and turret block libraries. The commands keep
/// their ids, in the category "Libraries". Project Tools is in no menu but stays a command of the
/// window and an entry of the project tree's Tools menu, with Tool Libraries. Tool Libraries and
/// Project Tools open the tool library window on the project's tools, the tree's Tool Libraries on
/// the default library (a library written to `dir`). While simulating, Tool Libraries still opens,
/// on that library. Returns the exit code: 0 when every check passed; each check is printed.
int checkLibrariesMenu(MainWindow& window, const QString& directory);

} // namespace ocam::gui
