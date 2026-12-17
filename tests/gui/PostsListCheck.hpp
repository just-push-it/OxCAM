// SPDX-FileCopyrightText: OxCAM contributors
// SPDX-License-Identifier: GPL-3.0-or-later
//
// Libraries > Posts: the list's three groups (#262).

#pragma once

class QString;

namespace ocam::gui {

class MainWindow;

/// --posts-list-test <dir>, on the sample project, with post and machine libraries in `dir`.
/// Libraries > Posts opens the manager. Its list has Built in (every built-in post), My posts
/// (a post that loads; one that does not, marked, its error in the details; one with a built-in
/// post's id, marked) and In this project (the project's copy). The search and the machine kind
/// filter narrow the list. The project's copy is the same as My posts' post until that file is
/// changed outside OxCAM; then the list follows, the copy differs, Update from Library makes it
/// the same in one undo step, and Undo puts the old copy back. Returns the exit code.
int checkPostsList(MainWindow& window, const QString& directory);

} // namespace ocam::gui
