// SPDX-FileCopyrightText: OxCAM contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#include "ModelEyeCheck.hpp"

#include "Commands.hpp"
#include "MainWindow.hpp"
#include "OcctView.hpp"
#include "ProjectTree.hpp"
#include "PropertyPanel.hpp"
#include "probes/Probes.hpp"

#include <ocam/document/Generate.hpp>
#include <ocam/document/Workholding.hpp>

#include <QAction>
#include <QCoreApplication>
#include <QElapsedTimer>
#include <QEventLoop>
#include <QPainter>
#include <QPixmap>
#include <QThread>
#include <cmath>
#include <cstdio>
#include <string>
#include <vector>

namespace ocam::gui {

using test::MainWindowProbe;
using test::OcctViewProbe;
using test::ProjectTreeProbe;
using test::PropertyPanelProbe;

namespace {

void settle(int ms = 300) {
    QElapsedTimer t;
    t.start();
    while (t.elapsed() < ms) {
        QCoreApplication::processEvents(QEventLoop::AllEvents, 20);
        QThread::msleep(1);
    }
}

/// The part of a setup held in a vise from the workholding library: its eye hides the part, and the
/// vise and the stock stay where they are.
int checkInVise(MainWindow& window) {
    MainWindowProbe probe(window);
    OcctViewProbe shown(*probe.view());
    ProjectTreeProbe tree(*probe.tree());
    int failed = 0;
    const auto expect = [&](bool ok, const std::string& what) {
        std::printf("%s: %s\n", what.c_str(), ok ? "ok" : "FAILED");
        std::fflush(stdout);
        failed += ok ? 0 : 1;
    };
    const document::Setup& setup = probe.document()->project().setups.front();
    const Uuid part = *setup.modelId;
    probe.selectFirstSetup();
    settle();
    const auto viseDrawn = [&] {
        const auto pose = document::shownWorkholdingPose(*probe.document(), setup);
        int parts = 0;
        for (const document::PosedPart& body : pose->parts) {
            if (body.shown && !shown.drawsModel(body.id)) {
                return false;
            }
            parts += body.shown ? 1 : 0;
        }
        return parts > 0;
    };
    const document::Project before = probe.document()->project();
    expect(shown.drawsModel(part) && viseDrawn() && shown.drawsStockOverlay(),
           "the part, its vise and the stock are drawn");
    const auto box = shown.shownBox();
    for (const bool hidden : {true, false}) {
        const std::string when = hidden ? "hidden" : "shown again";
        const auto eye = tree.eyePoint(part);
        expect(eye.has_value(), when + ": the tree has the part's line");
        if (eye) {
            tree.click(*eye);
        }
        settle();
        expect(shown.drawsModel(part) != hidden, when + ": the part");
        expect(viseDrawn(), when + ": the vise is drawn");
        expect(shown.drawsStockOverlay(), when + ": the stock is drawn");
        const auto now = shown.shownBox();
        expect(box && now && now->first.isApprox(box->first, 1e-9) &&
                   now->second.isApprox(box->second, 1e-9),
               when + ": the vise and the stock have not moved");
        expect(probe.document()->project() == before, when + ": the project is unchanged");
    }
    std::printf("model eye test, in a vise: %s\n", failed == 0 ? "all ok" : "FAILED");
    std::fflush(stdout);
    return failed == 0 ? 0 : 6;
}

} // namespace

int checkModelEye(MainWindow& window, const QString& step, const QString& screenshot) {
    MainWindowProbe probe(window);
    OcctView* view = probe.view();
    OcctViewProbe shown(*view);
    ProjectTreeProbe tree(*probe.tree());
    int failed = 0;
    const auto expect = [&](bool ok, const std::string& what) {
        std::printf("%s: %s\n", what.c_str(), ok ? "ok" : "FAILED");
        std::fflush(stdout);
        failed += ok ? 0 : 1;
    };
    if (const auto& setups = probe.document()->project().setups;
        !setups.empty() && setups.front().modelId && setups.front().workholding) {
        return checkInVise(window);
    }
    const Command* command = window.commands().find(QStringLiteral("view.showModel"));
    const document::Project& opened = probe.document()->project();
    if (!command || opened.setups.empty() || !opened.setups.front().modelId ||
        opened.setups.front().fixtures.empty() || opened.setups.front().operations.size() < 2) {
        std::fprintf(stderr, "needs the view.showModel command and the fixture project\n");
        return 2;
    }
    const Uuid part = *opened.setups.front().modelId;
    const Uuid fixture = opened.setups.front().fixtures.front();
    const auto clickEye = [&](const Uuid& model) {
        const auto point = tree.eyePoint(model);
        expect(point.has_value(), "the tree has the model's line");
        if (point) {
            tree.click(*point);
        }
        settle();
    };
    const auto keys = [&] {
        std::vector<std::string> all;
        const document::Document& d = *probe.document();
        for (const document::Setup& s : d.project().setups) {
            for (const document::Operation& op : s.operations) {
                all.push_back(document::toolpathInputKey(d, s, op));
            }
        }
        return all;
    };

    if (!screenshot.isEmpty()) {
        probe.selectOperation(1);
        clickEye(fixture);
        settle(1500);
        QPixmap picture = window.grab();
        // The 3D view is not in the grab.
        QPainter(&picture).drawImage(QRect(view->mapTo(&window, QPoint(0, 0)), view->size()),
                                     view->picture());
        picture.save(screenshot);
        clickEye(fixture);
    }
    probe.modify("Geometry on the part", [&](document::Project& p) {
        const cad::Model* model = probe.document()->model(part);
        p.setups.front().operations.at(1).geometry = {
            {part, cad::SubShapeType::Face, 1,
             cad::signatureOf(*model, cad::SubShapeType::Face, 1)}};
    });
    probe.selectOperation(1);
    settle();
    const Selection selected = probe.tree()->selection();
    const std::vector<std::string> keysBefore = keys();
    const document::Project before = probe.document()->project();
    const bool modified = probe.document()->isModified();
    const double scale = shown.viewScale();
    const Vec3 centre = shown.viewCentre();
    const std::size_t marks = shown.markedShapes();
    const auto sameView = [&] {
        return std::abs(shown.viewScale() - scale) < 1e-9 * scale &&
               (shown.viewCentre() - centre).norm() < 1e-6;
    };
    expect(shown.drawsModel(part) && shown.drawsModel(fixture), "both models are drawn");
    expect(marks > 0, "the operation's geometry is marked on the part");

    // The part, with a face of it selected.
    const std::vector<OcctView::PickedShape> face{{part, cad::SubShapeType::Face, 1}};
    view->selectShapes(face);
    expect(view->selectedShapes().size() == 1, "a face of the part is selected");
    clickEye(part);
    expect(!shown.drawsModel(part), "the part's eye: the part is not drawn");
    expect(shown.drawsModel(fixture), "the part's eye: the fixture still is");
    expect(view->selectedShapes().empty(), "hidden: its face is no longer selected");
    expect(shown.markedShapes() == 0, "hidden: nor marked");
    view->selectShapes(face);
    expect(view->selectedShapes().empty(), "hidden: its faces cannot be selected");
    // Over the middle of the view: a pick in its corner would turn the view cube.
    int picks = 0;
    for (int x = 5; x < 16; ++x) {
        for (int y = 5; y < 16; ++y) {
            shown.pickAt(QPoint(view->width() * x / 20, view->height() * y / 20));
            for (const OcctView::PickedShape& p : view->selectedShapes()) {
                picks += p.model == part ? 1 : 0;
            }
        }
    }
    view->selectShapes({});
    expect(picks == 0, "hidden: no click in the view picks it");
    expect(probe.tree()->selection() == selected, "the eye leaves the selection alone");
    expect(probe.document()->project() == before && probe.document()->isModified() == modified,
           "the project is unchanged");
    expect(keys() == keysBefore, "the toolpaths' input keys are unchanged");
    clickEye(fixture);
    expect(!shown.drawsModel(fixture), "the fixture's eye: the fixture is not drawn");
    expect(sameView(), "the camera has not moved");
    clickEye(part);
    clickEye(fixture);
    expect(shown.drawsModel(part) && shown.drawsModel(fixture), "clicked again: both are back");
    expect(shown.markedShapes() == marks, "shown again: the part's marks are back");
    expect(sameView(), "shown again: the camera has not moved");
    view->selectShapes(face);
    expect(view->selectedShapes().size() == 1, "shown again: its faces can be selected");
    clickEye(fixture);
    expect(view->selectedShapes().size() == 1, "the fixture's eye: the part's face stays selected");
    clickEye(fixture);
    view->selectShapes({});

    // While geometry is being picked, a click elsewhere in the tree ends the picking; the eye
    // does not.
    PropertyPanel* panel = probe.propertyPanel();
    PropertyPanelProbe(*panel).startGeometryPick(selected.id);
    settle();
    expect(panel->picking(), "geometry is being picked");
    clickEye(fixture);
    expect(panel->picking() && !shown.drawsModel(fixture),
           "picking: the eye hides the fixture and the picking goes on");
    clickEye(fixture);
    expect(panel->picking() && shown.drawsModel(fixture),
           "picking: shown again, the picking goes on");
    panel->stopGeometryPick();
    settle();

    if (const auto eye = tree.eyePoint(part)) {
        tree.doubleClick(*eye);
        settle();
        expect(shown.drawsModel(part), "two quick clicks: hidden and shown again");
        expect(probe.tree()->selection() == selected, "two quick clicks: nothing selected");
    }

    // Selected in the tree while hidden, and through an edit.
    clickEye(fixture);
    if (const auto name = tree.itemPoint(static_cast<int>(Selection::Kind::Model), fixture)) {
        tree.click(*name);
        settle();
    }
    expect(probe.tree()->selection() == Selection(Selection::Kind::Model, fixture),
           "a hidden model can be selected in the tree");
    expect(!shown.drawsModel(fixture), "selected: still hidden");
    command->action->trigger();
    settle();
    expect(shown.drawsModel(fixture), "the command shows the selected model");
    command->action->trigger();
    settle();
    expect(!shown.drawsModel(fixture), "the command hides it");
    probe.renameFirstOperation("Renamed");
    settle();
    expect(!shown.drawsModel(fixture), "after an edit: still hidden");

    // The setup's stock: Show Stock draws it, whatever its eye says; hidden it takes no picks.
    if (!probe.importInBackground(step)) {
        std::fprintf(stderr, "the import of %s failed\n", step.toUtf8().constData());
        return 2;
    }
    const Uuid stock = probe.document()->project().models.back().id;
    probe.modify("Stock from a model", [&](document::Project& p) {
        p.setups.front().stock.kind = document::StockKind::Model;
        p.setups.front().stock.model = stock;
    });
    probe.selectFirstSetup();
    settle();
    const std::vector<OcctView::PickedShape> stockFace{{stock, cad::SubShapeType::Face, 1}};
    view->selectShapes(stockFace);
    expect(shown.showsAsStock(stock) && view->selectedShapes().size() == 1,
           "the stock model is drawn and takes picks");
    clickEye(stock);
    expect(shown.drawsModel(stock), "its eye: the stock is still drawn");
    view->selectShapes(stockFace);
    expect(view->selectedShapes().empty(), "its eye: it takes no picks");

    probe.newDocument();
    settle();
    if (!probe.importInBackground(step)) {
        std::fprintf(stderr, "the import of %s failed\n", step.toUtf8().constData());
        return 2;
    }
    settle();
    const Uuid only = probe.document()->project().models.front().id;
    expect(shown.drawsModel(only), "another document: its model is drawn");
    const double alone = shown.viewScale();
    shown.setViewCentreAndScale(shown.viewCentre(), alone * 2.0);
    const double zoomed = shown.viewScale();
    clickEye(only);
    expect(!shown.drawsModel(only), "the only model: hidden");
    clickEye(only);
    expect(shown.drawsModel(only) && std::abs(shown.viewScale() - zoomed) < 1e-9 * zoomed,
           "the only model: shown again, the zoom kept");
    std::printf("model eye test: %s\n", failed == 0 ? "all ok" : "FAILED");
    std::fflush(stdout);
    return failed == 0 ? 0 : 6;
}

} // namespace ocam::gui
