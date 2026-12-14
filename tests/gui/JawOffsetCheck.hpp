// SPDX-FileCopyrightText: OxCAM contributors
// SPDX-License-Identifier: GPL-3.0-or-later
//
// A jaw set's stock set in past its stop, in the workholding dialog (#265).

#pragma once

class QString;

namespace ocam::gui {

class MainWindow;

/// --jaw-offset-test (#265), on the chuck project with its setup selected: the test jaw sets are
/// put on its chuck and its bar made Ø42 (too big for the chuck's Ø40 bore). In the workholding
/// dialog, the hard set's field is "Offset from stop face", says so in its tooltip, and takes
/// -10: the jaws go 10 down the stock (the stock 10 deeper into the chuck), nothing said. -60 goes
/// past the chuck's body (50 in): said under the view, naming it. Back at -10, the dialog is saved
/// to `screenshot` (when given) and OK keeps it. Opened again, the soft set's field is "Offset
/// from bore floor" and takes no negative value (cancelled). Returns the exit code: 0 when every
/// check passed; each is printed.
int checkJawOffset(MainWindow& window, const QString& screenshot);

} // namespace ocam::gui
