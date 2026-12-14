// SPDX-FileCopyrightText: OxCAM contributors
// SPDX-License-Identifier: GPL-3.0-or-later
//
// The project tree shows how far each operation's in-process stock has got (#251).

#pragma once

#include <QString>

namespace ocam::gui {

class MainWindow;

/// --tree-stock-test (#251), on the sample project (Face top, Pocket, Profile) with In-Process
/// off (the tree shows the stock state either way): during a background run of the in-process
/// stock, at a resolution no cached simulation has,
/// - the tree's lines follow it with no click: Face top ready while Pocket is computed and
///   Profile waits, the setup's line "· stock 1/3" and each tooltip's stock line saying so;
/// - an operation's stock, once ready, stays ready until the run is complete;
/// - complete: every operation ready, nothing extra on the setup's line;
/// - Pocket changed: Face top stays ready, Pocket and Profile are not, until computed again.
/// With `screenshots` (a .png path), the window and the tree are saved next to it at each state
/// ("<name>-computing.png", "<name>-tree-computing.png", "-ready", "-edited").
/// Returns the exit code: 0 when every check passed; each check is printed.
int checkTreeStock(MainWindow& window, const QString& screenshots);

} // namespace ocam::gui
