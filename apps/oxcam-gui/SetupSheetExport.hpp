// SPDX-FileCopyrightText: OxCAM contributors
// SPDX-License-Identifier: GPL-3.0-or-later
//
// File > Export Setup Sheet (ADR-0012): choose a generator and a file, then the sheet's data is
// made, the generator run and its pictures drawn on a worker thread, and the PDF or HTML written.

#pragma once

#include <ocam/document/Document.hpp>
#include <ocam/post/SheetGenerator.hpp>

#include <QString>
#include <QWidget>
#include <string>
#include <vector>

namespace ocam::gui {

/// Asks for the generator and the file and writes the sheet. Returns the file written, empty
/// when cancelled or failed (the failure shown in a message box).
QString exportSetupSheet(QWidget* parent, const document::Document& doc);

/// Writes the sheet `generator` makes of `doc` to `path`, as a PDF or a standalone HTML file,
/// behind a progress dialog. False when cancelled or failed (the failure shown in a message
/// box); the generator's and the pictures' warnings in `warnings`.
bool writeSetupSheet(QWidget* parent, const document::Document& doc,
                     const post::SheetGenerator& generator, const QString& path, bool html,
                     std::vector<std::string>& warnings);

} // namespace ocam::gui
