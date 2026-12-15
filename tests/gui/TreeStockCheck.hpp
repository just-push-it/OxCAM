// SPDX-FileCopyrightText: OxCAM contributors
// SPDX-License-Identifier: GPL-3.0-or-later
//
// The project tree shows how far each operation's in-process stock has got (#251).

#pragma once

#include <QString>

namespace ocam::gui {

class MainWindow;

/// --tree-stock-test (#251), on the sample project (Face top, Pocket, Profile) with In-Process
/// off (the tree shows the stock state either way). The tree is looked at each time the panel
/// says the stock moved on, so no state it shows is missed:
/// - a background run at a spacing no cached simulation has starts with Face top computing and
///   the others waiting ("· stock 0/3"); an operation's stock, once ready, stays ready, to every
///   one, and the setup's line then has nothing extra. Face top seen ready while Pocket is
///   computed is reported, not required: the worker may be ahead of the event loop (#249);
/// - Pocket changed: Face top stays ready all along, Pocket and Profile go back; the run that
///   goes on from Face top's stock shows Face top ready, Pocket computing and Profile waiting,
///   with "· stock 1/3" and each tooltip's stock line saying so; then every one is ready again.
/// With `screenshots` (a .png path), the window and the tree are saved next to it at each state
/// ("<name>-start.png", "<name>-tree-start.png", "-ready", "-edited", "-computing"); a failed
/// save fails the check.
/// Returns the exit code: 0 when every check passed; each check is printed.
int checkTreeStock(MainWindow& window, const QString& screenshots);

} // namespace ocam::gui
