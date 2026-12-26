// SPDX-FileCopyrightText: OxCAM contributors
// SPDX-License-Identifier: GPL-3.0-or-later
//
// The 3D view keeps its shape when the window is resized (#584), also while the view turns.

#pragma once

namespace ocam::gui {

class MainWindow;

/// --view-resize-test (#584), with a project open: the window is made narrower, then wider again,
/// each during an animated turn to a standard view. After the turn the camera's aspect is the
/// view's, and it looks where the turn was going. Resizes in a row are also followed by one more
/// redraw a moment after the last, and then by none. Returns the exit code: 0 when every check
/// passed; each check is printed.
int checkViewResize(MainWindow& window);

} // namespace ocam::gui
