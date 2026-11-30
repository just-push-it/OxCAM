// SPDX-FileCopyrightText: OxCAM contributors
// SPDX-License-Identifier: GPL-3.0-or-later
//
// The interface's colour scheme (Edit > Preferences > General > Theme): the system's light or
// dark mode, or always light, or always dark. Kept per user (settings "colorScheme").

#pragma once

#include <QString>

namespace ocam::gui {

enum class ColorSchemeChoice { System, Light, Dark };

ColorSchemeChoice chosenColorScheme();
void setChosenColorScheme(ColorSchemeChoice choice);

/// Applies a choice to the running application: the platform's own light or dark style where
/// it can switch (Qt 6.8 and later), else a dark palette of the application's own for Dark.
void applyColorScheme(ColorSchemeChoice choice);

/// True when the interface shows dark (the window background darker than its text).
bool darkInterface();

} // namespace ocam::gui
