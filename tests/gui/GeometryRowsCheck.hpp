// SPDX-FileCopyrightText: OxCAM contributors
// SPDX-License-Identifier: GPL-3.0-or-later
//
// The rows selected in an operation's geometry list stay highlighted in the view (#665).

#pragma once

#include <QString>

namespace ocam::gui {

class MainWindow;

/// --geometry-rows-test (#665), on the sample project, with mouse presses and releases sent to the
/// rows of a new 2D contour's list (two outlines) and a new pocket's (a face):
/// - a row clicked is highlighted in the view once the button is released; with Ctrl or Shift both
///   rows are, and the arrow keys move the highlight;
/// - it stays when the row's settings open, are clicked in, and close with Cancel or OK;
/// - it goes, and the row with it, on a click elsewhere in the panel or on the project tree, on
///   another tab, on a click in the view (which selects the face clicked) and with Remove.
/// With `screenshots` (--screenshot-window <png>) it checks nothing: it saves the window after a
/// click on a row, for before and after pictures.
/// Returns the exit code: 0 when every check passed; each check is printed.
int checkGeometryRows(MainWindow& window, const QString& screenshots);

} // namespace ocam::gui
