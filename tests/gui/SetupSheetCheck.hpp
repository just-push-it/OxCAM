// SPDX-FileCopyrightText: OxCAM contributors
// SPDX-License-Identifier: GPL-3.0-or-later
//
// Setup sheets (#308): the built-in generator's sheet of the open project, written as a PDF and
// as a standalone HTML file, as File > Export Setup Sheet writes them.

#pragma once

#include <QString>

namespace ocam::gui {

class MainWindow;

/// --setup-sheet-test <dir>, with --smoke-test of the sample project: sets the project's part,
/// writes <dir>/setup-sheet.pdf and <dir>/setup-sheet.html with the built-in generator and checks
/// the PDF is one, and the HTML has the project's name and part and its pictures inside it; saves
/// Libraries > Setup Sheets as <dir>/setup-sheets-dialog.png.
/// Returns the exit code: 0 when every check passed; each check is printed.
int checkSetupSheet(MainWindow& window, const QString& dir);

} // namespace ocam::gui
