// SPDX-FileCopyrightText: OxCAM contributors
// SPDX-License-Identifier: GPL-3.0-or-later
//
// The stock with View > In-Process Stock on (#238): the initial stock box is never drawn, and the
// view shows the selected operation's in-process stock only once it is fully computed.

#pragma once

namespace ocam::gui {

class MainWindow;

/// --in-process-no-box-test (#238), on the sample project (Face top, Pocket, Profile) with View >
/// Show Stock and In-Process on: the stock box is never drawn, and the view shows the selected
/// operation's in-process stock only once it is fully computed, never part of one, another
/// operation's or the box. The simulation runs at a fine resolution so it takes a while:
/// - opening (nothing computed): Profile selected, no stock until it is ready, then its stock;
/// - Pocket changed: Face top's stock is unchanged and shows while the rest is simulated again;
///   Profile and Pocket show none until they are ready;
/// - leaving a simulation paused part way: no playback frame stays, Pocket's stock comes back;
/// - In-Process off: the box is drawn.
/// Returns the exit code: 0 when every check passed; each check is printed.
int checkInProcessNoBox(MainWindow& window);

} // namespace ocam::gui
