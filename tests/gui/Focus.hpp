// SPDX-FileCopyrightText: OxCAM contributors
// SPDX-License-Identifier: GPL-3.0-or-later
//
// Gives a widget the keyboard focus and waits for it. A widget takes the focus only in the
// active window, and a window is activated only once it is on the screen: under xvfb (no window
// manager, other tests' windows on the same display) setFocus right after show() can come too
// early and the focus never arrives.

#pragma once

#include <Qt>

class QWidget;

namespace ocam::gui::test {

/// Waits for the widget's window to be exposed, activates it, focuses the widget and waits until
/// it (or a child of it) has the focus, activating the window again if another one took it.
/// Returns whether it has the focus, false after `timeoutMs`.
bool takeFocus(QWidget* widget, Qt::FocusReason reason, int timeoutMs = 10000);

} // namespace ocam::gui::test
