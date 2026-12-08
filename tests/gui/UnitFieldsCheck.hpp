// SPDX-FileCopyrightText: OxCAM contributors
// SPDX-License-Identifier: GPL-3.0-or-later
//
// Types values with units into the operation editor's fields (issue #158) the way a user does:
// another unit of the same quantity converts on Enter, any other is refused, focusing selects
// the number.

#pragma once

namespace ocam::gui {

/// Returns the number of failed checks; each check is printed.
int checkUnitFields();

} // namespace ocam::gui
