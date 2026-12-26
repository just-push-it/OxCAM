// SPDX-FileCopyrightText: OxCAM contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#include "ViewResizeCheck.hpp"

#include "MainWindow.hpp"
#include "OcctView.hpp"
#include "probes/Probes.hpp"

#include <QCoreApplication>
#include <QElapsedTimer>
#include <QEvent>
#include <QObject>
#include <QSize>
#include <QString>
#include <QTimer>
#include <cmath>
#include <cstdio>
#include <functional>

namespace ocam::gui {
namespace {

/// Runs the event loop until `done` or `ms` have passed; whether it was done.
bool waitUntil(int ms, const std::function<bool()>& done) {
    QElapsedTimer timer;
    timer.start();
    while (!done()) {
        if (timer.elapsed() >= ms) {
            return false;
        }
        QCoreApplication::processEvents(QEventLoop::AllEvents, 10);
    }
    return true;
}

void waitMs(int ms) {
    waitUntil(ms, [] { return false; });
}

/// Counts the view's paints.
class PaintCount : public QObject {
public:
    explicit PaintCount(QObject& view) { view.installEventFilter(this); }

    int count = 0;

    bool eventFilter(QObject* watched, QEvent* event) override {
        count += event->type() == QEvent::Paint ? 1 : 0;
        return QObject::eventFilter(watched, event);
    }
};

} // namespace

int checkViewResize(MainWindow& window) {
    OcctView* view = test::MainWindowProbe(window).view();
    test::OcctViewProbe probe(*view);
    int failed = 0;
    const auto expect = [&](bool ok, const QString& what) {
        std::printf("%s: %s\n", what.toUtf8().constData(), ok ? "ok" : "FAILED");
        std::fflush(stdout);
        failed += ok ? 0 : 1;
    };
    const auto expectShape = [&](const QString& when) {
        const double shape = static_cast<double>(view->width()) / view->height();
        const double aspect = probe.cameraAspect();
        // Within the rounding of the size to device pixels.
        expect(std::abs(aspect - shape) < 0.01,
               QStringLiteral("%1: the camera's aspect %2, the view's %3")
                   .arg(when)
                   .arg(aspect, 0, 'f', 3)
                   .arg(shape, 0, 'f', 3));
    };
    waitMs(500);
    expectShape(QStringLiteral("before"));

    const QSize wide = window.size();
    const QSize narrow(wide.width() * 3 / 4, wide.height());
    const auto turnAndResize = [&](V3d_TypeOfOrientation to, const QSize& size,
                                   const QString& name) {
        view->snapView(to, false);
        const Vec3 wanted = probe.viewDirection();
        view->snapIsometric(Mat3::Identity(), false);
        waitMs(100);
        const QSize before = view->size();
        view->snapView(to, true);
        window.resize(size);
        waitUntil(2000, [&] { return view->size() != before; });
        expect(view->size() != before && probe.turning(),
               QStringLiteral("%1: the view is resized while it turns").arg(name));
        expect(waitUntil(10000, [&] { return !probe.turning(); }),
               QStringLiteral("%1: the turn ends").arg(name));
        waitMs(100);
        expectShape(name);
        expect((probe.viewDirection() - wanted).norm() < 1e-6,
               QStringLiteral("%1: the view looks where it was turning to").arg(name));
    };
    turnAndResize(V3d_Zpos, narrow, QStringLiteral("narrower during a turn"));
    turnAndResize(V3d_Yneg, wide, QStringLiteral("wider during a turn"));

    // Not turning: resized three times in a row, the view is redrawn once more after the last (its
    // own timer says when, so a slow first paint does not pass for it), then left alone.
    waitMs(500);
    PaintCount paints(*view);
    int late = 0;
    int paintsBefore = 0;
    QObject::connect(&probe.redrawAfterResize(), &QTimer::timeout, &paints, [&] {
        ++late;
        paintsBefore = paints.count;
    });
    window.resize(narrow);
    window.resize(wide);
    window.resize(narrow);
    expect(late == 0 && probe.redrawAfterResize().isActive(),
           QStringLiteral("a late redraw waits after the resizes"));
    waitUntil(3000, [&] { return late > 0 && paints.count > paintsBefore; });
    expect(late > 0 && paints.count > paintsBefore,
           QStringLiteral("the late redraw paints the view"));
    waitMs(300);
    const int painted = paints.count;
    waitMs(700);
    expect(late == 1, QStringLiteral("late redraws after three resizes: %1, wanted 1").arg(late));
    expect(paints.count == painted, QStringLiteral("then not redrawn any more"));
    window.resize(wide);
    waitMs(300);

    std::printf("view resize test: %s\n", failed == 0 ? "all ok" : "FAILED");
    std::fflush(stdout);
    return failed == 0 ? 0 : 7;
}

} // namespace ocam::gui
