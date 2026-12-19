// SPDX-FileCopyrightText: OxCAM contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#include "InspectionReport.hpp"

#include "PdfReport.hpp"

#include <ocam/foundation/Error.hpp>
#include <ocam/foundation/Json.hpp>

#include <QCoreApplication>
#include <QDate>
#include <QFileDialog>
#include <QMessageBox>
#include <QStringList>
#include <filesystem>
#include <string>

namespace ocam::gui {

namespace {

using document::Characteristic;
using document::InspectedPart;
using document::MeasurementType;
using document::Project;
using document::ToleranceForm;
using document::Verdict;

/// The context of the report's texts for translation.
class InspectionReport {
    Q_DECLARE_TR_FUNCTIONS(InspectionReport)
};

QString qs(const std::string& s) {
    return QString::fromStdString(s);
}

QString value(const Characteristic& c, double v, LengthUnit unit) {
    return qs(document::valueText(c.type, v, unit));
}

QString unitText(const Characteristic& c, LengthUnit unit) {
    return document::isAngle(c.type) ? QStringLiteral("°")
                                     : qs(std::string(document::unitName(c.type, unit)));
}

QString cell(const QString& text, const char* align = "left") {
    return QStringLiteral("<td align=\"%1\">%2</td>").arg(QLatin1String(align), htmlEscaped(text));
}

QString header(const QStringList& names) {
    QString row = QStringLiteral("<tr>");
    for (const QString& n : names) {
        row += QStringLiteral("<th align=\"left\" bgcolor=\"#e8e8e8\">%1</th>").arg(htmlEscaped(n));
    }
    return row + QStringLiteral("</tr>");
}

QString tableStart() {
    return QStringLiteral("<table width=\"100%\" border=\"1\" cellspacing=\"0\" cellpadding=\"6\" "
                          "style=\"border-collapse: collapse; border-color: #999999\">");
}

QString verdictCell(Verdict v) {
    const QString colour = v == Verdict::Pass   ? QStringLiteral("#1b7f2a")
                           : v == Verdict::Fail ? QStringLiteral("#c0262d")
                                                : QStringLiteral("#000000");
    return QStringLiteral("<td><font color=\"%1\"><b>%2</b></font></td>")
        .arg(colour, htmlEscaped(verdictText(v)));
}

QString fileFilterPath(QWidget* parent, const Project& project, const QString& title,
                       const QString& extension, const QString& filter) {
    const QString name = qs(project.name).isEmpty() ? InspectionReport::tr("Inspection")
                                                    : qs(project.name) + QLatin1Char(' ') +
                                                          InspectionReport::tr("inspection");
    return QFileDialog::getSaveFileName(parent, title, name + QLatin1Char('.') + extension, filter);
}

} // namespace

QString measurementTypeText(MeasurementType type) {
    switch (type) {
    case MeasurementType::Diameter:
        return InspectionReport::tr("Diameter");
    case MeasurementType::Radius:
        return InspectionReport::tr("Radius");
    case MeasurementType::Distance:
        return InspectionReport::tr("Distance");
    case MeasurementType::Depth:
        return InspectionReport::tr("Depth");
    case MeasurementType::Angle:
        return InspectionReport::tr("Angle");
    case MeasurementType::Position:
        return InspectionReport::tr("Position");
    case MeasurementType::Flatness:
        return InspectionReport::tr("Flatness");
    case MeasurementType::Note:
        return InspectionReport::tr("Note");
    }
    return {};
}

QString toleranceFormText(ToleranceForm form) {
    switch (form) {
    case ToleranceForm::Symmetric:
        return QStringLiteral("±");
    case ToleranceForm::Deviations:
        return QStringLiteral("+/−");
    case ToleranceForm::Limits:
        return InspectionReport::tr("Limits");
    }
    return {};
}

QString featureText(const Project& project, const document::ShapeRef& ref) {
    const QString what = ref.type == cad::SubShapeType::Face   ? InspectionReport::tr("Face %1")
                         : ref.type == cad::SubShapeType::Edge ? InspectionReport::tr("Edge %1")
                                                               : InspectionReport::tr("Vertex %1");
    QString text = what.arg(ref.index);
    if (project.models.size() > 1) {
        if (const document::ModelEntry* m = project.findModel(ref.modelId)) {
            text = qs(m->name) + QLatin1Char(' ') + text;
        }
    }
    return text;
}

QString verdictText(Verdict verdict) {
    switch (verdict) {
    case Verdict::Pass:
        return InspectionReport::tr("Pass");
    case Verdict::Fail:
        return InspectionReport::tr("Fail");
    case Verdict::None:
        break;
    }
    return {};
}

QString inspectionReportHtml(const Project& project) {
    const LengthUnit unit = project.displayUnit;
    const document::Inspection& inspection = project.inspection;
    const auto plan = document::characteristicsByNumber(inspection);
    QString html = QStringLiteral("<html><body>");
    html += QStringLiteral("<h2>%1</h2>").arg(htmlEscaped(InspectionReport::tr("Inspection")));
    html += QStringLiteral("<p>%1<br>%2</p>")
                .arg(htmlEscaped(qs(project.name)),
                     htmlEscaped(QDate::currentDate().toString(Qt::ISODate)));

    // The plan.
    html += QStringLiteral("<h3>%1</h3>").arg(htmlEscaped(InspectionReport::tr("Plan")));
    html += tableStart();
    html += header({InspectionReport::tr("No."), InspectionReport::tr("Type"),
                    InspectionReport::tr("Feature"), InspectionReport::tr("Nominal"),
                    InspectionReport::tr("Tolerance"), InspectionReport::tr("Lower"),
                    InspectionReport::tr("Upper"), InspectionReport::tr("Unit"),
                    InspectionReport::tr("Method")});
    for (const Characteristic* c : plan) {
        QStringList features;
        for (const document::ShapeRef& f : c->features) {
            features << featureText(project, f);
        }
        const bool note = document::isNote(c->type);
        const document::ToleranceLimits limits = document::toleranceLimits(*c);
        html += QStringLiteral("<tr>") + cell(QString::number(c->number), "right") +
                cell(measurementTypeText(c->type)) + cell(features.join(QStringLiteral(", "))) +
                cell(note ? QString() : value(*c, c->nominal, unit), "right") +
                cell(note ? QString() : qs(document::toleranceText(*c, unit)), "right") +
                cell(note ? QString() : value(*c, limits.lower, unit), "right") +
                cell(note ? QString() : value(*c, limits.upper, unit), "right") +
                cell(note ? QString() : unitText(*c, unit)) + cell(qs(c->method)) +
                QStringLiteral("</tr>");
    }
    html += QStringLiteral("</table>");

    // Each part.
    for (const InspectedPart& part : inspection.parts) {
        html += QStringLiteral("<h3>%1</h3>")
                    .arg(htmlEscaped(InspectionReport::tr("Part %1").arg(qs(part.serial))));
        html +=
            QStringLiteral("<p>%1: %2<br>%3: %4<br>%5: <b>%6</b></p>")
                .arg(htmlEscaped(InspectionReport::tr("Date")), htmlEscaped(qs(part.date)),
                     htmlEscaped(InspectionReport::tr("Inspector")),
                     htmlEscaped(qs(part.inspector)), htmlEscaped(InspectionReport::tr("Result")),
                     htmlEscaped(verdictText(document::judgePart(inspection, part))));
        html += tableStart();
        html += header({InspectionReport::tr("No."), InspectionReport::tr("Type"),
                        InspectionReport::tr("Nominal"), InspectionReport::tr("Lower"),
                        InspectionReport::tr("Upper"), InspectionReport::tr("Unit"),
                        InspectionReport::tr("Measured"), InspectionReport::tr("Result")});
        for (const Characteristic* c : plan) {
            const document::MeasuredValue* v = document::findValue(part, c->id);
            const bool note = document::isNote(c->type);
            const document::ToleranceLimits limits = document::toleranceLimits(*c);
            html += QStringLiteral("<tr>") + cell(QString::number(c->number), "right") +
                    cell(measurementTypeText(c->type)) +
                    cell(note ? QString() : value(*c, c->nominal, unit), "right") +
                    cell(note ? QString() : value(*c, limits.lower, unit), "right") +
                    cell(note ? QString() : value(*c, limits.upper, unit), "right") +
                    cell(note ? QString() : unitText(*c, unit)) +
                    cell(v && v->value ? value(*c, *v->value, unit) : QString(), "right") +
                    verdictCell(document::judge(*c, v)) + QStringLiteral("</tr>");
        }
        html += QStringLiteral("</table>");
    }
    html += QStringLiteral("</body></html>");
    return html;
}

bool writeInspectionPdf(const QString& path, const Project& project, QString* error) {
    PdfReportOptions options;
    options.title = InspectionReport::tr("Inspection") + QStringLiteral(" - ") + qs(project.name);
    options.footer = qs(project.name);
    return writePdfReport(path, inspectionReportHtml(project), options, error);
}

bool writeInspectionCsv(const QString& path, const Project& project, QString* error) {
    try {
        writeFileAtomic(std::filesystem::path(path.toStdU16String()),
                        document::inspectionCsv(project));
        return true;
    } catch (const Error& e) {
        if (error) {
            *error = QString::fromUtf8(e.what());
        }
        return false;
    }
}

void exportInspectionPdf(QWidget* parent, const Project& project) {
    const QString path = fileFilterPath(parent, project, InspectionReport::tr("Export PDF"),
                                        QStringLiteral("pdf"), InspectionReport::tr("PDF (*.pdf)"));
    if (path.isEmpty()) {
        return;
    }
    QString error;
    if (!writeInspectionPdf(path, project, &error)) {
        QMessageBox::warning(parent, InspectionReport::tr("Export PDF"), error);
    }
}

void exportInspectionCsv(QWidget* parent, const Project& project) {
    const QString path = fileFilterPath(parent, project, InspectionReport::tr("Export CSV"),
                                        QStringLiteral("csv"), InspectionReport::tr("CSV (*.csv)"));
    if (path.isEmpty()) {
        return;
    }
    QString error;
    if (!writeInspectionCsv(path, project, &error)) {
        QMessageBox::warning(parent, InspectionReport::tr("Export CSV"), error);
    }
}

} // namespace ocam::gui
