// SPDX-FileCopyrightText: OxCAM contributors
// SPDX-License-Identifier: GPL-3.0-or-later
//
// Closed contour picking on a cylinder for a wrapped contour (#274).

#pragma once

namespace ocam::gui {

class MainWindow;

/// --wrapped-pick-test (#274), on the barrel cam project (a ball groove around a shaft, one
/// wrapped contour without geometry). The operation selected, its geometry's Select pressed and
/// the pick bar on Closed, one click on a rim edge of the groove at the top of the shaft takes
/// that rim's whole outline around the rotary axis: all its edges (the short one that closes it
/// included), none of the other rim's, listed as one contour (not an open one), drawn as one
/// closed run. Returns the exit code: 0 when every check passed; each check is printed.
int checkWrappedPick(MainWindow& window);

} // namespace ocam::gui
