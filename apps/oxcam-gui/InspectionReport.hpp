// SPDX-FileCopyrightText: OxCAM contributors
// SPDX-License-Identifier: GPL-3.0-or-later
//
// The inspection plan's names as the GUI shows them, and its PDF and CSV exports (issue #307,
// DL-0124).

#pragma once

#include <ocam/document/Inspection.hpp>
#include <ocam/document/Project.hpp>

#include <QString>

class QWidget;

namespace ocam::gui {

/// "Diameter", "Distance", ... as the type list shows them.
QString measurementTypeText(document::MeasurementType type);
/// "±", "+/−", "Limits".
QString toleranceFormText(document::ToleranceForm form);
/// A picked feature: "Face 12", "Edge 4", "Vertex 3", after its model's name when the project
/// has more than one model.
QString featureText(const document::Project& project, const document::ShapeRef& ref);
/// "Pass", "Fail", or empty.
QString verdictText(document::Verdict verdict);

/// The report the PDF holds: the plan, then each recorded part with its values.
QString inspectionReportHtml(const document::Project& project);

/// Asks where to save, and writes the PDF or the CSV file (document::inspectionCsv). A file that
/// cannot be written is said in a message box.
void exportInspectionPdf(QWidget* parent, const document::Project& project);
void exportInspectionCsv(QWidget* parent, const document::Project& project);

/// Writes the PDF or the CSV file to `path` (what the exports above do once asked where).
bool writeInspectionPdf(const QString& path, const document::Project& project,
                        QString* error = nullptr);
bool writeInspectionCsv(const QString& path, const document::Project& project,
                        QString* error = nullptr);

} // namespace ocam::gui
