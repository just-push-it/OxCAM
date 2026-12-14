// SPDX-FileCopyrightText: OxCAM contributors
// SPDX-License-Identifier: GPL-3.0-or-later
//
// Copy to Project on a tool library's Holders tab (#257).

#pragma once

class QString;

namespace ocam::gui {

class MainWindow;

/// --copy-holders-test <dir> (#257), on the sample project. A tool library in `dir` has two
/// holders, A and B. In the tool library window, on the library's Holders tab, Copy to Project is
/// shown and enabled: A copied, then A and B, then both again, the project has each once, and
/// each copy that added something is one undo step (the last added nothing). While simulating,
/// the window lists no project and the button is not shown. Saves the window to `dir`. Returns
/// the exit code: 0 when every check passed; each check is printed.
int checkCopyHolders(MainWindow& window, const QString& directory);

} // namespace ocam::gui
