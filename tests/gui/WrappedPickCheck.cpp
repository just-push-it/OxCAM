// SPDX-FileCopyrightText: OxCAM contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#include "WrappedPickCheck.hpp"

#include "MainWindow.hpp"
#include "OcctView.hpp"
#include "PropertyPanel.hpp"
#include "probes/Probes.hpp"

#include <ocam/cad/Chain.hpp>
#include <ocam/cad/SubShape.hpp>
#include <ocam/document/Document.hpp>

#include <QApplication>
#include <QCoreApplication>
#include <QElapsedTimer>
#include <QEventLoop>
#include <QLabel>
#include <QListWidget>
#include <QPushButton>
#include <QTabWidget>
#include <QThread>
#include <QToolButton>
#include <V3d.hxx>
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <set>
#include <vector>

namespace ocam::gui {
namespace {

using test::MainWindowProbe;
using test::OcctViewProbe;

class Check {
public:
    void expect(bool ok, const QString& what) {
        std::printf("%s: %s\n", what.toUtf8().constData(), ok ? "ok" : "FAILED");
        std::fflush(stdout);
        failed_ += ok ? 0 : 1;
    }
    int failed() const { return failed_; }

private:
    int failed_ = 0;
};

void wait(int ms) {
    QElapsedTimer clock;
    clock.start();
    while (clock.elapsed() < ms) {
        QApplication::processEvents(QEventLoop::AllEvents, 10);
        QThread::msleep(5);
    }
}

/// A widget of the page shown now named `name`, waiting up to 5 s for it (a change rebuilds the
/// page on a later turn of the event loop).
template <typename T> T* shown(MainWindow& window, const QString& name) {
    QElapsedTimer clock;
    clock.start();
    do {
        for (T* w : window.findChildren<T*>(name)) {
            if (w->isVisible()) {
                return w;
            }
        }
        QApplication::processEvents(QEventLoop::AllEvents, 10);
        QThread::msleep(5);
    } while (clock.elapsed() < 5000);
    return nullptr;
}

/// An edge on the shaft's surface: its points `radius` from the X axis, away from the ends.
struct RimEdge {
    int index = 0;
    std::vector<Vec3> points; ///< Project frame.
    double length = 0.0;
};

std::vector<RimEdge> rimEdges(const cad::Model& model, const Transform3& toProject, double radius,
                              double length) {
    std::vector<RimEdge> out;
    for (int e = 1; e <= cad::subShapeCount(model, cad::SubShapeType::Edge); ++e) {
        RimEdge rim{e, {}, 0.0};
        bool onRim = true;
        for (const cad::Chain3& c : cad::edgeChains3d(model, {e}, toProject, 0.01)) {
            for (std::size_t i = 0; i < c.points.size(); ++i) {
                const Vec3& p = c.points[i];
                onRim = onRim && std::abs(std::hypot(p.y(), p.z()) - radius) < 0.05 &&
                        p.x() > 1.0 && p.x() < length - 1.0;
                if (i > 0) {
                    rim.length += (p - c.points[i - 1]).norm();
                }
            }
            rim.points.insert(rim.points.end(), c.points.begin(), c.points.end());
        }
        // Not a seam of the shaft (a line along X).
        if (onRim && !rim.points.empty() &&
            std::abs(rim.points.front().x() - rim.points.back().x()) < rim.length - 1e-3) {
            out.push_back(std::move(rim));
        }
    }
    return out;
}

} // namespace

int checkWrappedPick(MainWindow& window) {
    Check check;
    MainWindowProbe probe(window);
    const document::Document* doc = probe.document();
    const auto& setup = doc->project().setups.front();
    if (setup.operations.empty() || setup.operations.front().type != "rotary_contour" ||
        doc->project().models.empty()) {
        std::printf("the project has no wrapped contour or no model: FAILED\n");
        return 1;
    }
    const Uuid opId = setup.operations.front().id;
    const document::ModelEntry& entry = doc->project().models.front();
    const cad::Model* model = doc->model(entry.id);
    if (!model) {
        std::printf("the model is not loaded: FAILED\n");
        return 1;
    }
    // The barrel cam's shaft: radius 30, 100 long along X (tests/fixtures/gen).
    const std::vector<RimEdge> rims = rimEdges(*model, entry.placement.toParent(), 30.0, 100.0);
    std::printf("rim edges:");
    for (const RimEdge& r : rims) {
        std::printf(" %d (%.2f mm)", r.index, r.length);
    }
    std::printf("\n");
    check.expect(rims.size() == 6, QStringLiteral("the groove has two rims of three edges"));
    // The rim point nearest the top of the shaft, the top view sees it, away from the edge's
    // ends (the shaft's seam is at the top).
    const RimEdge* target = nullptr;
    Vec3 top = Vec3::Zero();
    for (const RimEdge& r : rims) {
        for (const Vec3& p : r.points) {
            const bool inside =
                (p - r.points.front()).norm() > 3.0 && (p - r.points.back()).norm() > 3.0;
            if (inside && (!target || p.z() > top.z())) {
                target = &r;
                top = p;
            }
        }
    }
    if (!target) {
        std::printf("wrapped pick check: no rim to click: FAILED\n");
        return 1;
    }
    std::printf("clicking edge %d at (%.2f, %.2f, %.2f)\n", target->index, top.x(), top.y(),
                top.z());

    probe.selectOperationById(opId);
    wait(500);
    auto* tabs = window.findChild<QTabWidget*>(QStringLiteral("operationTabs"));
    QWidget* geometryTab =
        tabs ? tabs->findChild<QWidget*>(QStringLiteral("tab_geometry")) : nullptr;
    check.expect(geometryTab != nullptr, QStringLiteral("the operation has a Geometry tab"));
    if (geometryTab) {
        tabs->setCurrentWidget(geometryTab);
    }
    wait(300);
    OcctView* view = probe.view();
    view->snapView(V3d_Zpos, false);
    wait(300);
    const QString selectText = QCoreApplication::translate("ocam::gui::PropertyPanel", "Select");
    bool pressed = false;
    for (QPushButton* b : window.findChildren<QPushButton*>()) {
        if (b->text() == selectText && b->isVisible()) {
            b->click();
            pressed = true;
            break;
        }
    }
    check.expect(pressed, QStringLiteral("the geometry's Select is there"));
    QToolButton* closed = shown<QToolButton>(window, QStringLiteral("geometryPickContour"));
    check.expect(closed != nullptr, QStringLiteral("the pick bar offers Closed"));
    if (!closed) {
        return 1;
    }
    closed->click();
    wait(300);

    OcctViewProbe viewProbe(*view);
    const QString picked = viewProbe.pickAt(viewProbe.widgetPoint(top));
    std::printf("picked: %s\n", qPrintable(picked));
    viewProbe.setLastClick(false, false);
    emit view->selectionChanged(picked); // as a click in the view does
    wait(800);

    const document::Operation* op = doc->project().findOperation(opId);
    const std::vector<document::ShapeRef> geometry =
        op ? op->geometry : std::vector<document::ShapeRef>{};
    std::set<int> taken;
    std::printf("geometry:");
    for (const document::ShapeRef& r : geometry) {
        std::printf(" %s%d (contour %d)", r.type == cad::SubShapeType::Edge ? "e" : "f", r.index,
                    r.contour);
        if (r.type == cad::SubShapeType::Edge && r.contour == 0) {
            taken.insert(r.index);
        }
    }
    std::printf("\n");
    check.expect(taken.size() == geometry.size() && geometry.size() == 3,
                 QStringLiteral("one click took three edges, none of them an open contour"));
    check.expect(taken.contains(target->index), QStringLiteral("the edge clicked is among them"));
    const auto isRim = [&](int index) {
        return std::any_of(rims.begin(), rims.end(),
                           [&](const RimEdge& r) { return r.index == index; });
    };
    check.expect(std::all_of(taken.begin(), taken.end(), isRim),
                 QStringLiteral("all of them on the rim"));
    // One rim's whole outline: once round the shaft, its short closing edge included.
    double length = 0.0;
    double shortest = 1e9;
    for (const RimEdge& r : rims) {
        if (taken.contains(r.index)) {
            length += r.length;
            shortest = std::min(shortest, r.length);
        }
    }
    std::printf("the outline is %.2f mm, its shortest edge %.2f mm\n", length, shortest);
    check.expect(length > 2.0 * 3.14159265 * 30.0, QStringLiteral("they go once round the shaft"));
    check.expect(shortest < 20.0, QStringLiteral("the short edge that closes it is included"));

    auto* rows = shown<QListWidget>(window, QStringLiteral("operationGeometryList"));
    QString row;
    if (rows && rows->count() == 1) {
        row = rows->item(0)->text();
        if (const QWidget* w = rows->itemWidget(rows->item(0)); w && row.isEmpty()) {
            if (const auto* label = w->findChild<QLabel*>()) {
                row = label->text();
            }
        }
    }
    std::printf("list: %d row(s), \"%s\"\n", rows ? rows->count() : -1, qPrintable(row));
    check.expect(row.startsWith(
                     QCoreApplication::translate("ocam::gui::PropertyPanel", "Contour %1").arg(1)),
                 QStringLiteral("listed as one contour"));

    const std::vector<view::ContourRunMark> runs = viewProbe.contourRunMarks();
    std::printf("runs drawn: %zu%s\n", runs.size(),
                runs.size() == 1 && runs.front().closed ? " (closed)" : "");
    check.expect(runs.size() == 1 && runs.front().closed,
                 QStringLiteral("drawn as one closed run"));

    std::printf("wrapped pick check: %s\n", check.failed() == 0 ? "all ok" : "FAILED");
    return check.failed() == 0 ? 0 : 1;
}

} // namespace ocam::gui
