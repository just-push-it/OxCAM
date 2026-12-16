// SPDX-FileCopyrightText: OxCAM contributors
// SPDX-License-Identifier: GPL-3.0-or-later
//
// A turning operation's spindle settings on its Cutting tab (#266): Constant surface speed and
// Spindle limit under the cutting speed, with the spindle speed they come to.

#pragma once

namespace ocam::gui {

class MainWindow;

/// --turning-spindle-test (#266), on a project with turning operations (and optionally others,
/// such as live-tool milling on a lathe). Every operation is selected in turn:
/// - a turning operation's Cutting tab has, in this order, Cutting speed, Constant surface speed,
///   Spindle limit (rpm), Spindle speed (a text, with the limit and where it applies) and Feed
///   per revolution; the Settings tab has neither field;
/// - any other operation shows neither field (a live tool's speed is its own);
/// - on the first turning operation: the Constant surface speed box sets the saved value and the
///   Spindle speed text follows it; a Spindle limit above the machine's spindle max says that
///   toolpaths are not generated.
/// Returns the exit code: 0 when every check passed; each check is printed.
int checkTurningSpindle(MainWindow& window);

} // namespace ocam::gui
