// SPDX-FileCopyrightText: OxCAM contributors
// SPDX-License-Identifier: GPL-3.0-or-later
//
// Libraries > Posts: your defaults for a post's options (#315).

#pragma once

class QString;

namespace ocam::gui {

class MainWindow;

/// --post-defaults-test <dir>, with post and machine libraries in `dir`. Defaults an earlier
/// version kept in the settings move to <post id>.defaults.json in the post library, unless the
/// post has a file already. The Posts manager shows a built-in post's program options from your
/// defaults; a value changed there stays while the folder is read again, and Save as My
/// Defaults writes every program option to the file. Use Post's Defaults removes the file.
/// Renaming a post of My posts takes its defaults to the new id. Returns the exit code.
int checkPostDefaults(MainWindow& window, const QString& directory);

} // namespace ocam::gui
