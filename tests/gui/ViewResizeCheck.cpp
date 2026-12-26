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
#include <cmath>
#include <cstdio>
#include <functional>
#include <vector>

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

/// When the view was painted, in ms since its last resize.
class PaintTimes : public QObject {
public:
    explicit PaintTimes(QObject& view) { view.installEventFilter(this); }

    std::vector<qint64> times;

    bool eventFilter(QObject* watched, QEvent* event) override {
        if (event->type() == QEvent::Resize) {
            times.clear();
            sinceResize_.start();
        } else if (event->type() == QEvent::Paint && sinceResize_.isValid()) {
            times.push_back(sinceResize_.elapsed());
        }
        return QObject::eventFilter(watched, event);
    }

private:
    QElapsedTimer sinceResize_;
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

    // Not turning: painted at the resize, once more a moment later, then left alone.
    waitMs(500);
    PaintTimes paints(*view);
    window.resize(narrow);
    const bool late =
        waitUntil(3000, [&] { return !paints.times.empty() && paints.times.back() >= 140; });
    expect(late, QStringLiteral("redrawn again a moment after the resize"));
    waitMs(300);
    const std::size_t painted = paints.times.size();
    waitMs(700);
    expect(paints.times.size() == painted, QStringLiteral("then not redrawn any more"));
    window.resize(wide);
    waitMs(300);

    std::printf("view resize test: %s\n", failed == 0 ? "all ok" : "FAILED");
    std::fflush(stdout);
    return failed == 0 ? 0 : 7;
}

} // namespace ocam::gui
