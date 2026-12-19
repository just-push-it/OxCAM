// SPDX-FileCopyrightText: OxCAM contributors
// SPDX-License-Identifier: GPL-3.0-or-later
//
// Formulas in the places #345 added: a model's position, an operation's orientation, an open
// contour's extends, the placement on the machine and the workholding dialog.

#pragma once

#include <QString>

namespace ocam::gui {

class MainWindow;

/// --formula-places-test, on the vise project (a model, a setup in a vise, a 2D contour). With
/// the project variable #w = 12, a formula is entered in each place and the project gets it with
/// its value:
/// - the model's X position "#w" (12 mm);
/// - the Profile operation's Spin "#w" (12 degrees);
/// - its open contour's Extend start "#w / 4" (3 mm), OK in the contour's settings;
/// - Place on machine's offset X "#w" (12 mm), Done;
/// - the workholding dialog's Shift along jaws "#w / 6" (2 mm), OK.
/// With `screenshots` (a folder), each place is saved there with its formula entered. Returns
/// the exit code: 0 when every check passed; each check is printed.
int checkFormulaPlaces(MainWindow& window, const QString& screenshots);

} // namespace ocam::gui
