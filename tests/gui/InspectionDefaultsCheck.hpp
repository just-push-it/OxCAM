// SPDX-FileCopyrightText: OxCAM contributors
// SPDX-License-Identifier: GPL-3.0-or-later
//
// The tolerance a new inspection measurement starts with (issue #436, DL-0124).

#pragma once

#include <QString>

namespace ocam::gui {

class MainWindow;

/// --inspection-defaults-test, on hole_plate.step, with settings of its own:
/// - Preferences: ±0 to start with; values typed in inches are kept in mm, angles in degrees; a
///   look at them in the other unit changes nothing, kept or shown; Cancel keeps nothing;
/// - each new measurement takes its type's default, not another measurement's tolerance;
/// - another type chosen for a new one brings that type's default, and one undo takes both
///   back; not once its tolerance (its form too) was edited or another measurement was shown;
/// - Preferences changed afterwards change no measurement; nor does a type change bring a default
///   to one that was just added when the project was saved and opened again.
/// With `screenshots` (a file name), saves the preferences page and the window, "_preferences"
/// and "_plan" put before its extension.
/// Returns the exit code: 0 when every check passed; each check is printed.
int checkInspectionDefaults(MainWindow& window, const QString& screenshots);

} // namespace ocam::gui
