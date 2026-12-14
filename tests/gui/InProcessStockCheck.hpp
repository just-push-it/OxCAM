// SPDX-FileCopyrightText: OxCAM contributors
// SPDX-License-Identifier: GPL-3.0-or-later
//
// The stock with View > In-Process Stock on (#238): the initial stock box is never drawn, and the
// view shows the selected operation's in-process stock only once it is fully computed. It is
// computed in the background, operation by operation, without a click (#240).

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

/// --in-process-background-test (#240), on the sample project with View > Show Stock and
/// In-Process on: the in-process stock is computed in the background without a click, and each
/// operation's stock is ready as soon as it is done. The setup selected, no operation:
/// - a computation runs; the operations ready only grow, to every one (one seen ready while the
///   setup is computed is reported, not required: it depends on the event loop's timing);
/// - when one was seen ready part way, selecting an operation neither starts nor restarts the
///   computation, and one not done yet waits for it ("Updating…");
/// - once complete, selecting the last operation shows its stock at once: ready on selection,
///   drawn with no "Updating…" and no computation started.
/// - Regenerate Toolpaths: that stock goes at once (the simulation forgotten is not reused), and
///   the simulation dock's Close while it is worked out again does not stop the computation.
/// Returns the exit code: 0 when every check passed; each check is printed.
int checkInProcessBackground(MainWindow& window);

} // namespace ocam::gui
