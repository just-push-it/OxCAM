// SPDX-FileCopyrightText: OxCAM contributors
// SPDX-License-Identifier: GPL-3.0-or-later
//
// Picks from the tool library's lists of tool types (issue #426): the type filter, the New Tool
// menu and the tool's Type field.

#pragma once

#include <QString>

namespace ocam::gui {

/// Checks that each list is sorted by the names it shows, and that each entry filters by, adds or
/// sets the type it names. Saves a picture of each open list in `directory`. Returns 1 when a
/// check failed.
int checkToolTypes(const QString& directory);

} // namespace ocam::gui
