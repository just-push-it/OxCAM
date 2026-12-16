// SPDX-FileCopyrightText: OxCAM contributors
// SPDX-License-Identifier: GPL-3.0-or-later
//
// A picture of one of the window's menus, opened, for pull requests' before and after pictures.

#pragma once

class QString;

namespace ocam::gui {

class MainWindow;

/// --menu-screenshot <png> with --menu-title <title> ("&Libraries"): opens that menu of the menu
/// bar and saves it as shown. Returns the exit code (1 when there is no such menu).
int saveMenuScreenshot(MainWindow& window, const QString& title, const QString& png);

} // namespace ocam::gui
