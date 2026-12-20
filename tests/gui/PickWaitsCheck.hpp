// SPDX-FileCopyrightText: OxCAM contributors
// SPDX-License-Identifier: GPL-3.0-or-later
//
// A pick button waits for a new pick in the 3D view (#437): it never takes what is selected there
// already, and a press outside the view clears the view's selection before it is handled.

#pragma once

#include <QString>

namespace ocam::gui {

class MainWindow;

/// --pick-waits-test (#437), on the sample project (a block whose top is at Z 30). Each time with
/// the block's top face selected in the view, clicked with the mouse:
/// - an inspection characteristic's feature Pick,
/// - a new pocket's Top height Pick,
/// - the pocket's Geometry Select:
/// each leaves the view's selection empty, waits and fills in nothing, until the face is clicked
/// in the view, which fills it in. A right-click on the project tree keeps the view's selection (a
/// context menu's New Sketch uses it).
/// With `screenshots` (--screenshot-window <png>) it checks nothing: the face selected with the
/// pocket's Heights tab shown, then the Top height's Pick clicked, the window saved next to that
/// file at each state, for before and after pictures.
/// Returns the exit code: 0 when every check passed; each check is printed.
int checkPickWaits(MainWindow& window, const QString& screenshots);

} // namespace ocam::gui
