// SPDX-FileCopyrightText: OxCAM contributors
// SPDX-License-Identifier: GPL-3.0-or-later
//
// G-code inserts (issue #247): added from the G-code menu and from a snippet of the library,
// shown in the project tree and on their page, and posted.

#pragma once

namespace ocam::gui {

class MainWindow;

/// --insert-test, on the sample project: with a snippet library in a new folder (the examples
/// installed, and a snippet of the check's own saved there):
/// - G-code > Optional stop adds an insert: the tree shows its summary "M01";
/// - an insert from the library's snippet copies the snippet into the project; its page shows
///   the snippet's output, and a value typed on it changes the output;
/// - the setup posts: the snippet's text, filled with the value, and the M01 are in the program,
///   in the order of the operations;
/// - the snippet saved again in the library with other text: the insert's page offers Update
///   From Library, which puts the library's copy in the project.
/// Returns the exit code: 0 when every check passed; each check is printed.
int checkInserts(MainWindow& window);

} // namespace ocam::gui
