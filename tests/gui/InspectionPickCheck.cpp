// SPDX-FileCopyrightText: OxCAM contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#include "InspectionPickCheck.hpp"

#include "MainWindow.hpp"
#include "OcctView.hpp"
#include "ProjectTree.hpp"
#include "PropertyPanel.hpp"
#include "probes/Probes.hpp"

#include <ocam/cad/SubShape.hpp>
#include <ocam/document/Inspection.hpp>

#include <QAbstractItemView>
#include <QAction>
#include <QComboBox>
#include <QCoreApplication>
#include <QEvent>
#include <QEventLoop>
#include <QKeySequence>
#include <QPushButton>
#include <QTableWidget>
#include <cmath>
#include <cstdio>
#include <functional>
#include <string>
#include <vector>

namespace ocam::gui {

namespace {

using test::MainWindowProbe;
using K = cad::SubShapeGeometry::Kind;

/// Pages drawn again are deleted later: gone before their fields are looked for.
void settle() {
    for (int i = 0; i < 10; ++i) {
        QCoreApplication::processEvents(QEventLoop::AllEvents, 5);
        QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
    }
}

/// The faces of the hole plate the checks pick, by 1-based index.
struct PlateFaces {
    int top = 0;
    int bottom = 0;
    int left = 0;
    int right = 0;
    int throughWall = 0; ///< The widest straight hole's wall: the through hole (Ø10).
    double thickness = 0.0;
    double throughDiameter = 0.0;
};

PlateFaces plateFaces(const cad::Model& model) {
    PlateFaces f;
    double reach[4] = {-1e9, -1e9, -1e9, -1e9};
    const Vec3 normals[4] = {Vec3::UnitZ(), -Vec3::UnitZ(), -Vec3::UnitX(), Vec3::UnitX()};
    int* found[4] = {&f.top, &f.bottom, &f.left, &f.right};
    double topZ = 0.0;
    double bottomZ = 0.0;
    for (int i = 1; i <= cad::subShapeCount(model, cad::SubShapeType::Face); ++i) {
        const cad::SubShapeGeometry g = cad::subShapeGeometry(model, cad::SubShapeType::Face, i);
        if (g.kind == K::Cylinder && 2 * g.radius > f.throughDiameter &&
            2 * g.radius < 12.0) { // not the counterbore's Ø16
            f.throughWall = i;
            f.throughDiameter = 2 * g.radius;
        }
        for (int k = 0; k < 4; ++k) {
            if (g.kind == K::Plane && (g.direction - normals[k]).norm() < 1e-9 &&
                g.point.dot(normals[k]) > reach[k]) {
                reach[k] = g.point.dot(normals[k]);
                *found[k] = i;
                if (k == 0) {
                    topZ = g.point.z();
                } else if (k == 1) {
                    bottomZ = g.point.z();
                }
            }
        }
    }
    f.thickness = topZ - bottomZ;
    return f;
}

/// Shows the inspection page with its row-th characteristic (by number, 0-based).
void showRow(MainWindowProbe& probe, int row) {
    probe.tree()->select(Selection(Selection::Kind::Inspection, Uuid()));
    settle();
    if (auto* table = probe.propertyPanel()->findChild<QTableWidget*>(
            QStringLiteral("inspectionPlanTable"))) {
        table->setCurrentCell(row, 0);
        settle();
    }
}

} // namespace

int checkInspectionPicks(MainWindow& window) {
    MainWindowProbe probe(window);
    int failed = 0;
    const auto expect = [&](bool ok, const std::string& what) {
        std::printf("%s: %s\n", what.c_str(), ok ? "ok" : "FAILED");
        std::fflush(stdout);
        failed += ok ? 0 : 1;
    };
    const document::Document& d = *probe.document();
    if (d.project().models.empty()) {
        std::fprintf(stderr, "needs a model (hole_plate.step)\n");
        return 2;
    }
    const Uuid modelId = d.project().models.front().id;
    const PlateFaces faces = plateFaces(*d.model(modelId));
    expect(faces.top > 0 && faces.bottom > 0 && faces.right > 0 && faces.throughWall > 0,
           "the plate has its top, bottom, a side and the through hole");
    const document::Inspection& inspection = d.project().inspection;
    PropertyPanel* panel = probe.propertyPanel();
    OcctView* view = probe.view();
    test::OcctViewProbe viewProbe(*view);
    const auto button = [&](const char* name) {
        return panel->findChild<QPushButton*>(QString::fromLatin1(name));
    };
    // A face clicked in the view (as a click selects it and tells the window), then nothing
    // selected again.
    const auto click = [&](int face) {
        view->selectShapes({{modelId, cad::SubShapeType::Face, face}});
        emit view->selectionChanged(QStringLiteral("Face"));
        settle();
        view->selectShapes({});
        settle();
    };
    const auto press = [&](const char* name) {
        if (QPushButton* b = button(name)) {
            b->click();
            settle();
            return true;
        }
        return false;
    };
    const auto addOfType = [&](document::MeasurementType type) {
        press("inspectionAdd");
        auto* combo = panel->findChild<QComboBox*>(QStringLiteral("inspectionType"));
        const int index = combo ? combo->findData(static_cast<int>(type)) : -1;
        if (index >= 0) {
            combo->setCurrentIndex(index);
            emit combo->activated(index);
            settle();
        }
        return !inspection.characteristics.empty() &&
               inspection.characteristics.back().type == type;
    };
    const auto last = [&]() -> const document::Characteristic& {
        return inspection.characteristics.back();
    };
    const auto shownDimensions = [&] {
        return viewProbe.dimensionsDisplayed();
    };
    const auto waitingFor = [&](const char* name) {
        const QPushButton* b = button(name);
        return panel->waitingForPick() && b && b->isChecked();
    };

    probe.tree()->select(Selection(Selection::Kind::Inspection, Uuid()));
    settle();
    view->selectShapes({});
    settle();

    // A distance: one Pick, two clicks.
    expect(addOfType(document::MeasurementType::Distance), "a distance is added");
    expect(press("inspectionFeature1"), "it has a Pick for its first feature");
    expect(waitingFor("inspectionFeature1"), "Pick waits for the first feature");
    click(faces.top);
    expect(last().features.size() == 1 && last().features[0].index == faces.top,
           "the first click is the first feature");
    expect(waitingFor("inspectionFeature2"), "then the same Pick waits for the second");
    expect(shownDimensions().empty(), "a distance of one feature draws no dimension");
    click(faces.bottom);
    expect(last().features.size() == 2 && last().features[1].index == faces.bottom,
           "the second click is the second feature");
    expect(std::abs(last().nominal - faces.thickness) < 1e-6,
           "the nominal is the plate's thickness");
    expect(!panel->waitingForPick(), "and the pick is over");
    const std::vector<view::Dimension> drawn = viewProbe.dimensions();
    expect(drawn.size() == 1 &&
               drawn.front().text ==
                   document::valueText(last().type, last().nominal, d.project().displayUnit),
           "the distance is drawn with its nominal");
    expect(shownDimensions() == std::vector<std::string>{"length"},
           "as a length dimension in the view");
    const std::vector<document::Characteristic> before = inspection.characteristics;
    click(faces.right);
    expect(inspection.characteristics == before, "a click afterwards changes nothing");

    // An angle: Pick, one click, Esc.
    expect(addOfType(document::MeasurementType::Angle), "an angle is added");
    press("inspectionFeature1");
    click(faces.top);
    expect(waitingFor("inspectionFeature2"), "after its first feature Pick waits for the second");
    QAction* escape = nullptr;
    for (QAction* a : window.actions()) {
        if (a->shortcut() == QKeySequence(Qt::Key_Escape)) {
            escape = a;
        }
    }
    expect(escape != nullptr, "the window has Esc");
    if (escape) {
        escape->trigger();
        settle();
    }
    expect(!panel->waitingForPick(), "Esc stops it");
    expect(last().features.size() == 1, "the feature picked before Esc is kept");
    expect(shownDimensions().empty(), "an angle of one feature draws no dimension");
    click(faces.right);
    expect(last().features.size() == 1, "a click after Esc takes nothing");
    expect(press("inspectionFeature2"), "its second feature has a Pick of its own");
    click(faces.right);
    expect(last().features.size() == 2 && std::abs(last().nominal - 90.0) < 1e-6,
           "the side picked gives 90 degrees");
    expect(!panel->waitingForPick(), "the last feature ends the pick");
    expect(shownDimensions() == std::vector<std::string>{"angle"}, "the angle is drawn");

    // A diameter: one feature, the pick stops after it.
    expect(addOfType(document::MeasurementType::Diameter), "a diameter is added");
    press("inspectionFeature1");
    click(faces.throughWall);
    expect(last().features.size() == 1 && std::abs(last().nominal - faces.throughDiameter) < 1e-6 &&
               !panel->waitingForPick(),
           "one click picks the hole and ends the pick");
    expect(shownDimensions() == std::vector<std::string>{"diameter"},
           "the diameter is drawn as a diameter dimension");

    // A hole's depth (#452): a distance on its wall alone, Esc after the one click.
    expect(addOfType(document::MeasurementType::Distance), "another distance is added");
    press("inspectionFeature1");
    click(faces.throughWall);
    if (escape) {
        escape->trigger();
        settle();
    }
    expect(last().features.size() == 1 && std::abs(last().nominal - faces.thickness) < 1e-6,
           "a distance on one hole's wall is the hole's depth");
    expect(shownDimensions() == std::vector<std::string>{"length"},
           "and is drawn as a length dimension along it");

    // Only while the inspection page shows it.
    probe.selectProject();
    settle();
    expect(shownDimensions().empty(), "another page draws no dimension");
    showRow(probe, 0);
    expect(shownDimensions() == std::vector<std::string>{"length"},
           "the inspection page draws the measurement shown again");
    return failed;
}

int screenshotInspectionDimensions(MainWindow& window, const QString& prefix) {
    MainWindowProbe probe(window);
    const document::Document& d = *probe.document();
    if (d.project().models.empty()) {
        std::fprintf(stderr, "needs a model (hole_plate.step)\n");
        return 2;
    }
    const Uuid modelId = d.project().models.front().id;
    const cad::Model& model = *d.model(modelId);
    const PlateFaces faces = plateFaces(model);
    const auto face = [&](int index) {
        return document::ShapeRef{modelId, cad::SubShapeType::Face, index,
                                  cad::signatureOf(model, cad::SubShapeType::Face, index)};
    };
    using T = document::MeasurementType;
    const std::vector<std::pair<T, std::vector<int>>> measured = {
        {T::Distance, {faces.left, faces.right}},
        {T::Diameter, {faces.throughWall}},
        {T::Angle, {faces.top, faces.right}},
        {T::Distance, {faces.throughWall}}, // the hole's depth (#452)
    };
    probe.modify("Inspection plan", [&](document::Project& p) {
        int number = 1;
        for (const auto& [type, indices] : measured) {
            document::Characteristic c;
            c.number = number++;
            c.type = type;
            for (int index : indices) {
                c.features.push_back(face(index));
            }
            c.nominal = document::modelNominal(d, type, c.features).value_or(0.0);
            p.inspection.characteristics.push_back(c);
        }
    });
    settle();
    int failed = 0;
    const char* names[] = {"_distance", "_diameter", "_angle", "_hole"};
    for (int row = 0; row < 4; ++row) {
        showRow(probe, row);
        probe.view()->selectShapes({});
        settle();
        const QString file = prefix + QString::fromLatin1(names[row]) + QStringLiteral(".png");
        const bool saved = test::grabWithView(window, *probe.view()).save(file);
        std::printf("saved %s: %s\n", file.toStdString().c_str(), saved ? "ok" : "FAILED");
        failed += saved ? 0 : 1;
    }
    // The type list, open.
    if (auto* type =
            probe.propertyPanel()->findChild<QComboBox*>(QStringLiteral("inspectionType"))) {
        type->showPopup();
        settle();
        const QString file = prefix + QStringLiteral("_types.png");
        const bool saved = type->view()->window()->grab().save(file);
        type->hidePopup();
        settle();
        std::printf("saved %s: %s\n", file.toStdString().c_str(), saved ? "ok" : "FAILED");
        failed += saved ? 0 : 1;
    } else {
        std::printf("the type list: FAILED\n");
        ++failed;
    }
    std::fflush(stdout);
    return failed;
}

} // namespace ocam::gui
