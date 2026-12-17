// SPDX-FileCopyrightText: OxCAM contributors
// SPDX-License-Identifier: GPL-3.0-or-later
//
// Libraries > Posts: copying a built-in post to My posts (#262).

#pragma once

class QString;

namespace ocam::gui {

class MainWindow;

/// --post-copy-test <dir>, with post and machine libraries in `dir`. A built-in post opens
/// read-only in the post editor, offering "Edit a Copy". Copying it to My posts writes
/// <id>.js, listed in My posts, which loads with the new id and name and differs from the
/// built-in post only in its id and name lines. A copy's id must be free: a built-in post's is
/// refused. Duplicating the copy makes another. Returns the exit code.
int checkPostCopy(MainWindow& window, const QString& directory);

} // namespace ocam::gui
