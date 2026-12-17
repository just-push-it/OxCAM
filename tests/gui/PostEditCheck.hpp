// SPDX-FileCopyrightText: OxCAM contributors
// SPDX-License-Identifier: GPL-3.0-or-later
//
// Libraries > Posts: editing a post, in the post editor and outside OxCAM (#262).

#pragma once

class QString;

namespace ocam::gui {

class MainWindow;

/// --post-edit-test <dir>, with post and machine libraries in `dir`. A new post from the mill
/// template loads and opens in the post editor, editable. An edit that breaks it is saved
/// anyway: the editor shows the error with its line and marks that line, and the list marks the
/// post as not loading with the error in its details. Fixing it clears both. A change made to
/// the file outside OxCAM shows in the list without reopening it, and the open editor offers to
/// reload, which shows the new text. Returns the exit code.
int checkPostEdit(MainWindow& window, const QString& directory);

} // namespace ocam::gui
