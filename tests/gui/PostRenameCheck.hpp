// SPDX-FileCopyrightText: OxCAM contributors
// SPDX-License-Identifier: GPL-3.0-or-later
//
// Libraries > Posts: renaming a post of My posts (#262).

#pragma once

class QString;

namespace ocam::gui {

class MainWindow;

/// --post-rename-test <dir>, with post and machine libraries in `dir`. A built-in post copied
/// to My posts as "shop-a", and a library machine naming it as its default post. The details
/// name the machine. Renaming the post to "shop-b", updating the machines, writes shop-b.js
/// with the new id and name and removes shop-a.js; the list shows shop-b and the machine now
/// names it. Renaming again without updating leaves the machine on the old id, which the
/// manager reports. A built-in post's id is refused. Returns the exit code.
int checkPostRename(MainWindow& window, const QString& directory);

} // namespace ocam::gui
