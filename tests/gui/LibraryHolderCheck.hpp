// SPDX-FileCopyrightText: OxCAM contributors
// SPDX-License-Identifier: GPL-3.0-or-later
//
// A project tool takes a holder from a tool library (#257): the Holder box's "From library…".

#pragma once

class QString;

namespace ocam::gui {

class MainWindow;

/// --library-holder-test <dir> (#257), on the sample project. A tool library in `dir` has a
/// milling holder and a turning one. Libraries > Tool Libraries opens on the project's tools; the
/// first milling tool's Holder box ends with "From library…", whose chooser lists the milling
/// holder and not the turning one. Choosing it copies it into the project's tools and gives it to
/// the tool; closing the window applies that as one undo step, which Undo takes back whole. Opened
/// again, the box lists the holder itself and the chooser no longer offers it: it is copied once.
/// Saves the window to `dir`. Returns the exit code: 0 when every check passed; each is printed.
int checkLibraryHolder(MainWindow& window, const QString& directory);

} // namespace ocam::gui
