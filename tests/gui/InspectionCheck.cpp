// SPDX-FileCopyrightText: OxCAM contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#include "InspectionCheck.hpp"

#include "InspectionPartDialog.hpp"
#include "InspectionReport.hpp"
#include "MainWindow.hpp"
#include "OcctView.hpp"
#include "ProjectTree.hpp"
#include "PropertyPanel.hpp"
#include "Units.hpp"
#include "probes/Probes.hpp"

#include <ocam/cad/SubShape.hpp>
#include <ocam/document/Inspection.hpp>

#include <QApplication>
#include <QComboBox>
#include <QCoreApplication>
#include <QEvent>
#include <QEventLoop>
#include <QFile>
#include <QLineEdit>
#include <QPushButton>
#include <QTabWidget>
#include <QTableWidget>
#include <QTemporaryDir>
#include <QTimer>
#include <cmath>
#include <cstdio>
#include <functional>
#include <memory>
#include <string>

namespace ocam::gui {

using test::MainWindowProbe;

int checkInspections(MainWindow& window, const QString& screenshots) {
    MainWindowProbe probe(window);
    int failed = 0;
    const auto expect = [&](bool ok, const std::string& what) {
        std::printf("%s: %s\n", what.c_str(), ok ? "ok" : "FAILED");
        std::fflush(stdout);
        failed += ok ? 0 : 1;
    };
    // Pages drawn again are deleted later: gone before their fields are looked for.
    const auto settle = [] {
        for (int i = 0; i < 10; ++i) {
            QCoreApplication::processEvents(QEventLoop::AllEvents, 5);
            QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
        }
    };
    const auto shot = [&](QWidget& widget, const QString& suffix) {
        if (screenshots.isEmpty()) {
            return;
        }
        QString file = screenshots;
        file.insert(file.lastIndexOf(QLatin1Char('.')), suffix);
        expect(test::grabWithView(widget, *probe.view()).save(file), "saved " + file.toStdString());
    };
    const document::Document& d = *probe.document();
    if (d.project().models.empty()) {
        std::fprintf(stderr, "needs a model (hole_plate.step)\n");
        return 2;
    }
    const document::Inspection& inspection = d.project().inspection;
    PropertyPanel* panel = probe.propertyPanel();

    // The Inspection item and its page.
    probe.tree()->select(Selection(Selection::Kind::Inspection, Uuid()));
    settle();
    expect(probe.tree()->selection().kind == Selection::Kind::Inspection,
           "the project tree has the Inspection item");
    auto* add = panel->findChild<QPushButton*>(QStringLiteral("inspectionAdd"));
    expect(add != nullptr, "its page has Add");
    if (!add) {
        return failed;
    }
    // The page's buttons are laid out to be seen (a row of them once had no width).
    expect(add->isVisibleTo(panel) &&
               add->width() > add->fontMetrics().horizontalAdvance(add->text()),
           "Add is as wide as its text");
    add->click();
    settle();
    expect(inspection.characteristics.size() == 1 && inspection.characteristics.front().number == 1,
           "Add adds characteristic 1");

    // The through hole's wall, selected in the view, picked as its feature: its diameter.
    const document::ModelEntry& model = d.project().models.front();
    const cad::Model* shape = d.model(model.id);
    int wall = 0;
    double radius = 0.0;
    for (int i = 1; shape && i <= cad::subShapeCount(*shape, cad::SubShapeType::Face); ++i) {
        const cad::SubShapeGeometry g = cad::subShapeGeometry(*shape, cad::SubShapeType::Face, i);
        if (g.kind == cad::SubShapeGeometry::Kind::Cylinder && g.radius > radius) {
            wall = i;
            radius = g.radius;
        }
    }
    expect(wall > 0, "the model has a hole");
    probe.view()->selectShapes({{model.id, cad::SubShapeType::Face, wall}});
    auto* pick = panel->findChild<QPushButton*>(QStringLiteral("inspectionFeature1"));
    expect(pick != nullptr, "the characteristic has a feature to pick");
    if (pick) {
        pick->click();
        settle();
    }
    probe.view()->selectShapes({});
    settle();
    expect(!inspection.characteristics.empty() &&
               inspection.characteristics.front().features.size() == 1 &&
               std::abs(inspection.characteristics.front().nominal - 2 * radius) < 1e-9,
           "the hole picked gives its diameter as the nominal");
    if (auto* plus = panel->findChild<UnitSpinBox*>(QStringLiteral("inspectionPlus"))) {
        plus->setValue(0.02);
        settle();
    }
    if (auto* method = panel->findChild<QLineEdit*>(QStringLiteral("inspectionMethod"))) {
        method->setText(QStringLiteral("pin gauge"));
        emit method->editingFinished();
        settle();
    }
    expect(!inspection.characteristics.empty() &&
               std::abs(inspection.characteristics.front().tolerance.plus - 0.02) < 1e-9 &&
               inspection.characteristics.front().method == "pin gauge",
           "the tolerance and the method typed are kept");

    // A second one, a note.
    add = panel->findChild<QPushButton*>(QStringLiteral("inspectionAdd"));
    if (add) {
        add->click();
        settle();
    }
    auto* type = panel->findChild<QComboBox*>(QStringLiteral("inspectionType"));
    const int noteIndex =
        type ? type->findData(static_cast<int>(document::MeasurementType::Note)) : -1;
    if (type && noteIndex >= 0) {
        type->setCurrentIndex(noteIndex);
        emit type->activated(noteIndex);
        settle();
    }
    if (auto* method = panel->findChild<QLineEdit*>(QStringLiteral("inspectionMethod"))) {
        method->setText(QStringLiteral("no burrs"));
        emit method->editingFinished();
        settle();
    }
    expect(inspection.characteristics.size() == 2 &&
               inspection.characteristics.back().type == document::MeasurementType::Note &&
               inspection.characteristics.back().number == 2,
           "a second characteristic is made a note");
    expect(panel->findChild<UnitSpinBox*>(QStringLiteral("inspectionNominal")) == nullptr,
           "a note has no nominal");
    // The first one selected again, for the picture.
    if (auto* table = panel->findChild<QTableWidget*>(QStringLiteral("inspectionPlanTable"))) {
        table->setCurrentCell(0, 0);
        settle();
    }
    shot(window, QStringLiteral("_plan"));

    // A part recorded: judged as typed.
    if (auto* tabs = panel->findChild<QTabWidget*>(QStringLiteral("inspectionTabs"))) {
        if (auto* parts = tabs->findChild<QWidget*>(QStringLiteral("tab_inspectionParts"))) {
            tabs->setCurrentWidget(parts);
            settle();
        }
    }
    auto* record = panel->findChild<QPushButton*>(QStringLiteral("inspectionRecord"));
    expect(record && record->isEnabled(), "Record Part is there");
    if (!record) {
        return failed;
    }
    expect(record->width() > record->fontMetrics().horizontalAdvance(record->text()),
           "Record Part is as wide as its text");
    bool judged = false;
    bool filled = false;
    auto fill = std::make_shared<std::function<void()>>();
    *fill = [&, fill] {
        auto* dialog = qobject_cast<InspectionPartDialog*>(QApplication::activeModalWidget());
        if (!dialog) {
            QTimer::singleShot(50, *fill);
            return;
        }
        auto* serial = dialog->findChild<QLineEdit*>(QStringLiteral("inspectionSerial"));
        auto* inspector = dialog->findChild<QLineEdit*>(QStringLiteral("inspectionInspector"));
        auto* measured = dialog->findChild<QLineEdit*>(QStringLiteral("inspectionMeasured_1"));
        auto* accepted = dialog->findChild<QComboBox*>(QStringLiteral("inspectionAccepted_2"));
        auto* values = dialog->findChild<QTableWidget*>(QStringLiteral("inspectionValues"));
        if (serial && inspector && measured && accepted && values) {
            filled = true;
            serial->setText(QStringLiteral("SN-001"));
            inspector->setText(QStringLiteral("QA"));
            const auto result = [&] {
                return values->item(0, 7)->text();
            };
            measured->setText(QString::number(2 * radius + 0.05, 'f', 3));
            const bool fails = result() == verdictText(document::Verdict::Fail);
            measured->setText(QString::number(2 * radius + 0.01, 'f', 3));
            judged = fails && result() == verdictText(document::Verdict::Pass);
            accepted->setCurrentIndex(1);
            settle();
            shot(*dialog, QStringLiteral("_record"));
        }
        dialog->accept();
    };
    QTimer::singleShot(0, *fill);
    record->click(); // returns once the dialog is closed
    settle();
    expect(filled, "the dialog has the part's fields and a value for each characteristic");
    expect(judged, "a value is judged as it is typed: fail past the limit, pass within it");
    expect(inspection.parts.size() == 1 && inspection.parts.front().serial == "SN-001" &&
               inspection.parts.front().values.size() == 2 &&
               document::judgePart(inspection, inspection.parts.front()) == document::Verdict::Pass,
           "OK records the part, which passes");
    probe.undo();
    settle();
    expect(inspection.parts.empty(), "undo takes the part away");
    probe.redo();
    settle();
    expect(inspection.parts.size() == 1, "redo brings it back");
    shot(window, QStringLiteral("_parts"));

    // The exports.
    QTemporaryDir dir;
    const QString pdf = dir.filePath(QStringLiteral("inspection.pdf"));
    const QString csv = dir.filePath(QStringLiteral("inspection.csv"));
    QString error;
    expect(writeInspectionPdf(pdf, d.project(), &error), "the PDF is written");
    QFile pdfFile(pdf);
    expect(pdfFile.open(QIODevice::ReadOnly) && pdfFile.read(5) == "%PDF-" && pdfFile.size() > 1000,
           "it is a PDF");
    expect(writeInspectionCsv(csv, d.project(), &error), "the CSV is written");
    QFile csvFile(csv);
    expect(csvFile.open(QIODevice::ReadOnly) &&
               csvFile.readAll().toStdString() == document::inspectionCsv(d.project()),
           "it holds the CSV of the plan and the part");
    return failed;
}

} // namespace ocam::gui
