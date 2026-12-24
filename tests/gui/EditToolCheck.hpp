// SPDX-FileCopyrightText: OxCAM contributors
// SPDX-License-Identifier: GPL-3.0-or-later
//
// The button beside an operation's Tool list (#552): it opens the tool library window on the
// project's tools, at the operation's tool and cutting preset.

#pragma once

class QString;

namespace ocam::gui {

class MainWindow;

/// --edit-tool-test <dir> (#552), on the sample project. The button is disabled without a tool and
/// while simulating, and is not there for an operation that has no tool. Clicked, the window shows
/// the project's tools with the operation's tool selected and in sight (at the end of a long list,
/// with a filter that would hide it) and the operation's preset, not the first, highlighted. A
/// cutting speed changed there reaches the project's tool and the operation's page, which still
/// shows the same operation and tab, as one undo step. A probing operation's button opens on its
/// probe. Saves the Properties panel and the window to `dir`. Returns the exit code: 0 when every
/// check passed; each is printed.
int checkEditTool(MainWindow& window, const QString& directory);

} // namespace ocam::gui
