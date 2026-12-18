// SPDX-FileCopyrightText: OxCAM contributors
// SPDX-License-Identifier: GPL-3.0-or-later
//
// Pictures of Libraries > Posts (#262) for its pull request.

#pragma once

class QString;

namespace ocam::gui {

class MainWindow;

/// --posts-screenshots <dir>, on the sample project: post and machine libraries in <dir>/libraries
/// with a post that loads, one that does not and a copy of a built-in post, and the project
/// carrying one. Saves to <dir>: posts_manager.png (the three groups, the failing post selected
/// with its error), posts_details.png (a built-in post's details), posts_your_defaults.png (its
/// options with Line numbers saved as your default, #315), posts_default_of.png (the
/// details of the post a library machine naming no post uses) and post_editor_error.png (the
/// editor after saving an edit that breaks the post). Returns the exit code.
int savePostsScreenshots(MainWindow& window, const QString& directory);

} // namespace ocam::gui
