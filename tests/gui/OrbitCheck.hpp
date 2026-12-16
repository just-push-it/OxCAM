// SPDX-FileCopyrightText: OxCAM contributors
// SPDX-License-Identifier: GPL-3.0-or-later
//
// The 3D view's turntable orbit (#254): a left drag turns about the point under the cursor and
// never rolls the view.

#pragma once

#include <QString>

namespace ocam::gui {

class MainWindow;

/// --orbit-test (#254), on the rotary project: in the 4th axis setup, a 3-axis one, one with its
/// WCS turned (Z towards the operator), a lathe one and the simulation with the machine fixed,
/// from the isometric view (Alt+7), the up the orbit keeps is the view cube's top (the machine's
/// up as it stands; the WCS Z on a mill). Left drags in circles, three times round, never roll the
/// view (the camera's up stays in the plane of that up and the line of sight, never upside down),
/// keep the point under the cursor where they started there as the orbit's centre (the model's
/// surface where one can be picked), with its marker shown while dragging and gone after, and come
/// back to the camera they started from. A long drag down stops at straight down and turns back as
/// soon as the mouse does; a long drag up stops at straight up. A drag started over empty space
/// turns about the middle of the view or a point under the cursor. `screenshot`: the window is
/// saved there while the last drag shows its marker (none when empty). Returns the exit code: 0
/// when every check passed; each check is printed.
int checkOrbit(MainWindow& window, const QString& screenshot);

} // namespace ocam::gui
