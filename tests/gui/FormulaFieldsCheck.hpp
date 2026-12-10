// SPDX-FileCopyrightText: OxCAM contributors
// SPDX-License-Identifier: GPL-3.0-or-later
//
// Drives a field that takes a formula (issue #191) the way a user does: focused it shows its
// formula, left its value; a formula typed is set, a number typed replaces the formula, and '#'
// lists the variables with their values.

#pragma once

namespace ocam::gui {

/// Returns the number of failed checks; each check is printed.
int checkFormulaFields();

} // namespace ocam::gui
