// SPDX-FileCopyrightText: OxCAM contributors
// SPDX-License-Identifier: GPL-3.0-or-later
//
// The interface's colour scheme (Edit > Preferences > General > Theme): the system's light or
// dark mode, or always light, or always dark. Kept per user (settings "colorScheme").
//
// OxCAM draws its own widgets (AppStyle, on Qt's Fusion style) the same on every platform: flat
// fields and buttons with rounded corners, one accent colour, thin scroll bars. The colours of
// the light and dark themes are here; the shapes are in AppStyle.

#pragma once

#include <QColor>
#include <QPalette>
#include <QString>

namespace ocam::gui {

enum class ColorSchemeChoice { System, Light, Dark };

ColorSchemeChoice chosenColorScheme();
void setChosenColorScheme(ColorSchemeChoice choice);

/// Applies a choice to the running application: the light or dark theme below, following the
/// system's mode while the choice is System.
void applyColorScheme(ColorSchemeChoice choice);

/// True when the interface shows dark (the window background darker than its text).
bool darkInterface();

/// The colours of one theme. The palette carries most of them; the rest (hover, borders, the
/// soft accent) are what AppStyle and the application's style sheet draw with.
struct ThemeColors {
    bool dark = false;
    QColor window;        ///< Window and panel background.
    QColor surface;       ///< Raised areas: tool bar, dock titles, headers.
    QColor field;         ///< Text fields, lists and trees.
    QColor alternate;     ///< Alternate rows.
    QColor button;        ///< Buttons at rest.
    QColor buttonHover;   ///< Buttons and items under the pointer.
    QColor buttonPressed; ///< Buttons held down.
    QColor border;        ///< Frames and separators.
    QColor borderStrong;  ///< Check boxes and radio buttons.
    QColor text;
    QColor mutedText; ///< Captions and arrows.
    QColor disabledText;
    QColor accent;
    QColor accentHover;
    QColor accentPressed;
    QColor accentText; ///< Text on the accent colour.
    QColor accentSoft; ///< Checked tool buttons, selection where the view has no focus.
    QColor toolTip;
    QColor toolTipText;
    QColor link;
};

/// The theme the interface shows now.
const ThemeColors& currentTheme();

/// The palette of a theme.
QPalette themePalette(const ThemeColors& theme);

/// The corner radius of buttons, fields and frames, in device-independent pixels.
inline constexpr double kCornerRadius = 5.0;

} // namespace ocam::gui
