// SPDX-FileCopyrightText: OxCAM contributors
// SPDX-License-Identifier: GPL-3.0-or-later
//
// Libraries > Posts: deleting a post of My posts (#262).

#pragma once

class QString;

namespace ocam::gui {

class MainWindow;

/// --post-delete-test <dir>, on the sample project, with post and machine libraries in `dir`.
/// A post copied to My posts and carried by the project. Deleting it moves its file out of the
/// folder (to the trash) and off the list; the project keeps its copy. Built-in posts cannot be
/// deleted. Returns the exit code.
int checkPostDelete(MainWindow& window, const QString& directory);

} // namespace ocam::gui
