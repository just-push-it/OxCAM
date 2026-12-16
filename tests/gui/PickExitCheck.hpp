// SPDX-FileCopyrightText: OxCAM contributors
// SPDX-License-Identifier: GPL-3.0-or-later
//
// Picking an operation's geometry ends where the user leaves it (#275): leaving the Geometry tab
// ends it as Done does, and a click outside the 3D view clears the view's selection.

#pragma once

#include <QString>

namespace ocam::gui {

class MainWindow;

/// --pick-exit-test (#275), on the sample project (a block whose top is at Z 30), on new 2D
/// contours and a new pocket:
/// - an open contour of two edges being picked, then another tab: the contour is finished (one
///   contour of both edges) and picking is off;
/// - Select, an outline clicked, then the Heights tab: picking is off, the outline is kept and the
///   prompt is gone; back on the Geometry tab, picking stays off;
/// - a click in the property panel while picking leaves it on;
/// - picking, an edge of an open contour clicked, then a click on the project tree: the contour
///   is finished, picking is off, the view's selection is empty;
/// - a face selected in the view (not picking), then a click on the project tree: the view's
///   selection is empty;
/// - a pocket: a face picked, then the Heights tab, then a face picked and the tree clicked: the
///   faces are kept and picking is off.
/// With `screenshots` (--screenshot-window <png>) it checks nothing: it takes an open contour
/// through the Heights tab and back, then a selected face through a click on the tree, and saves
/// the window at each state next to that file, for before and after pictures.
/// Returns the exit code: 0 when every check passed; each check is printed.
int checkPickExit(MainWindow& window, const QString& screenshots);

} // namespace ocam::gui
