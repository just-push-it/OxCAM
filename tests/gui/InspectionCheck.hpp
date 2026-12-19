// SPDX-FileCopyrightText: OxCAM contributors
// SPDX-License-Identifier: GPL-3.0-or-later
//
// Manual inspections (issue #307, DL-0124): the Inspection item, a characteristic on a picked
// hole, a part recorded with pass and fail as values are typed, undo, and the PDF and CSV files.

#pragma once

#include <QString>

namespace ocam::gui {

class MainWindow;

/// --inspection-test, on hole_plate.step:
/// - the project tree has the Inspection item, and selecting it shows its page;
/// - Add adds characteristic 1; the through hole's wall picked for its feature gives its
///   diameter as the nominal; a tolerance and a method typed are kept;
/// - a second characteristic made a note shows no nominal or tolerance;
/// - Record Part: the values typed are judged as they are typed (pass, fail), and OK records the
///   part, which passes; undo takes it away and redo brings it back;
/// - the PDF and the CSV are written (a PDF file; the CSV as document::inspectionCsv gives it).
/// With `screenshots` (a file name), saves the window at the plan, the dialog and the parts,
/// "_plan", "_record" and "_parts" put before its extension.
/// Returns the exit code: 0 when every check passed; each check is printed.
int checkInspections(MainWindow& window, const QString& screenshots);

} // namespace ocam::gui
