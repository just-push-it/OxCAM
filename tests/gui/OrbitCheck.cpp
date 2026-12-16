// SPDX-FileCopyrightText: OxCAM contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#include "OrbitCheck.hpp"

#include "Commands.hpp"
#include "MainWindow.hpp"
#include "OcctView.hpp"
#include "SimulationPanel.hpp"
#include "probes/Probes.hpp"

#include <ocam/foundation/Math.hpp>

#include <QAction>
#include <QCoreApplication>
#include <QElapsedTimer>
#include <QEvent>
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <numbers>
#include <optional>

namespace ocam::gui {
namespace {

void waitMs(int ms) {
    QElapsedTimer timer;
    timer.start();
    while (timer.elapsed() < ms) {
        QCoreApplication::processEvents(QEventLoop::AllEvents, 20);
    }
    QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
    QCoreApplication::processEvents();
}

QString vec(const Vec3& v) {
    return QStringLiteral("(%1, %2, %3)")
        .arg(v.x(), 0, 'f', 3)
        .arg(v.y(), 0, 'f', 3)
        .arg(v.z(), 0, 'f', 3);
}

} // namespace

int checkOrbit(MainWindow& window, const QString& screenshot) {
    namespace doc = document;
    test::MainWindowProbe probe(window);
    int failed = 0;
    const auto expect = [&](bool ok, const QString& what) {
        std::printf("%s: %s\n", what.toUtf8().constData(), ok ? "ok" : "FAILED");
        std::fflush(stdout);
        failed += ok ? 0 : 1;
    };
    OcctView* view = probe.view();
    const Command* isometric = window.commands().find(QStringLiteral("view.isometric"));
    const doc::Project& project = probe.document()->project();
    if (!view || !isometric || project.setups.size() != 1 ||
        project.setups.front().operations.empty()) {
        std::fprintf(stderr, "the rotary project has one setup with an operation\n");
        return 2;
    }
    const Uuid rotaryId = project.setups.front().id;
    const Uuid opId = project.setups.front().operations.front().id;
    const Uuid millId = Uuid::generate();
    const Uuid turnedId = Uuid::generate();
    const Uuid latheId = Uuid::generate();
    probe.modify("More setups", [&](doc::Project& p) {
        const auto add = [&](const Uuid& id, const char* name, const char* machine,
                             const doc::Frame& wcs) {
            doc::Setup s = *p.findSetup(rotaryId);
            s.id = id;
            s.name = name;
            s.machine = machine;
            s.wcs = wcs;
            s.operations.clear();
            p.setups.push_back(s);
        };
        add(millId, "3-axis", "", doc::Frame{});
        // Seen from the front: Z towards the operator (-Y), X along X.
        add(turnedId, "Turned WCS", "", doc::Frame{Vec3::Zero(), Vec3::UnitX(), -Vec3::UnitY()});
        add(latheId, "Lathe", "generic-2axis-lathe", doc::Frame{});
    });
    waitMs(1000);

    test::OcctViewProbe v(*view);
    bool saved = false;
    // Drags in the view as it shows now: `name` says where. `wantUp`: the up the orbit must keep
    // there, besides the view cube's top.
    // `pickable`: a model shows near the middle (not in the simulation, whose stock cannot be
    // picked).
    int fromInside = 0;
    int fromOutside = 0;
    const auto orbit = [&](const QString& name, std::optional<Vec3> wantUp, bool pickable) {
        const Vec3 up = v.cubeAxesInView().col(2).normalized();
        expect((v.orbitUp() - up).norm() < 1e-6,
               name + QStringLiteral(": the orbit keeps %1 up, the view cube's top %2")
                          .arg(vec(v.orbitUp()), vec(up)));
        if (wantUp) {
            expect((up - *wantUp).norm() < 1e-6,
                   name + QStringLiteral(": up is %1 (%2)").arg(vec(*wantUp), vec(up)));
        }
        // How far the camera's up leaves the plane of the kept up and the line of sight (roll),
        // and whether it is upside down.
        double worstRoll = 0.0;
        double lowestUp = 1.0;
        const auto look = [&] {
            const Vec3 d = v.viewDirection();
            const Vec3 u = v.viewUp();
            const Vec3 across = up.cross(d);
            if (across.norm() > 1e-3) {
                worstRoll = std::max(worstRoll, std::abs(u.dot(across.normalized())));
            }
            lowestUp = std::min(lowestUp, u.dot(up));
        };
        const QSize size = view->size();
        const QPoint middle(size.width() / 2, size.height() / 2);
        // A pixel on a model or a machine part near the middle of the view.
        std::optional<QPoint> on;
        std::optional<Vec3> surface;
        for (int r = 0; r < std::min(size.width(), size.height()) / 2 && !on; r += 6) {
            for (int a = 0; a < 360 && !on; a += r == 0 ? 360 : 15) {
                const double t = a * std::numbers::pi / 180.0;
                const QPoint at(middle.x() + static_cast<int>(r * std::cos(t)),
                                middle.y() + static_cast<int>(r * std::sin(t)));
                if (const auto p = v.surfacePoint(at)) {
                    on = at;
                    surface = p;
                }
            }
        }
        if (pickable) {
            expect(on.has_value(), name + QStringLiteral(": a model shows near the middle"));
        } else if (on) {
            std::printf("%s: a model or machine part shows near the middle\n",
                        name.toUtf8().constData());
        } else {
            // The simulated stock and the toolpaths cannot be picked: the centre is on the line
            // of sight, still under the cursor.
            std::printf("%s: nothing to pick near the middle, the centre is on the line of sight\n",
                        name.toUtf8().constData());
        }
        const QPoint start = on.value_or(middle);
        const Vec3 startDirection = v.viewDirection();
        const Vec3 startUp = v.viewUp();

        // Three times round a circle through the start, then back at it.
        const int radius = std::min(size.width(), size.height()) / 8;
        const QPoint circleCentre = start - QPoint(radius, 0);
        double centreDrift = 0.0;
        bool markerShown = true;
        bool markerAtCentre = true;
        v.pressLeft(start);
        for (int i = 1; i <= 3 * 72; ++i) {
            const double t = i * 2.0 * std::numbers::pi / 72.0;
            const QPoint at(circleCentre.x() + static_cast<int>(std::lround(radius * std::cos(t))),
                            circleCentre.y() + static_cast<int>(std::lround(radius * std::sin(t))));
            v.moveLeft(at);
            look();
            centreDrift = std::max(
                centreDrift,
                static_cast<double>((v.widgetPoint(v.orbitCentre()) - start).manhattanLength()));
            const auto marker = v.orbitMarker();
            markerShown = markerShown && marker.has_value();
            markerAtCentre = markerAtCentre && marker && (*marker - v.orbitCentre()).norm() < 1e-6;
            if (i == 3 * 72 - 18 && !saved && !screenshot.isEmpty()) {
                saved = test::grabWithView(window, *view).save(screenshot);
                expect(saved, QStringLiteral("the window is saved to ") + screenshot);
            }
        }
        const Vec3 centre = v.orbitCentre();
        v.releaseLeft(start);
        expect(worstRoll < 1e-6 && lowestUp > 0.0,
               name + QStringLiteral(": circles never roll the view (worst %1, lowest up %2)")
                          .arg(worstRoll, 0, 'g', 3)
                          .arg(lowestUp, 0, 'f', 3));
        expect((v.viewDirection() - startDirection).norm() < 1e-6 &&
                   (v.viewUp() - startUp).norm() < 1e-6,
               name + QStringLiteral(": back at the start, the camera is as it was: looks along "
                                     "%1 up %2 (was %3 up %4)")
                          .arg(vec(v.viewDirection()), vec(v.viewUp()), vec(startDirection),
                               vec(startUp)));
        if (surface) {
            expect((centre - *surface).norm() < 0.01,
                   name + QStringLiteral(": the orbit turns about the point picked under the "
                                         "cursor %1 (centre %2)")
                              .arg(vec(*surface), vec(centre)));
        }
        expect(centreDrift <= 2.0,
               name + QStringLiteral(": the centre stays under the cursor (%1 px off at most)")
                          .arg(centreDrift));
        expect(markerShown && markerAtCentre,
               name + QStringLiteral(": its marker shows at the centre while dragging"));
        expect(!v.orbitMarker(), name + QStringLiteral(": and is gone when let go"));

        // A drag straight across turns about the up, half a turn per view's shorter side, and
        // keeps the tilt.
        const int side = std::min(size.width(), size.height());
        {
            const Vec3 from = v.viewDirection();
            worstRoll = 0.0;
            lowestUp = 1.0;
            v.pressLeft(start);
            QPoint across = start;
            for (int i = 1; i <= 20; ++i) {
                across = start + QPoint(side / 2 * i / 20, 0);
                v.moveLeft(across);
                look();
            }
            v.releaseLeft(across);
            // The camera turns by -angle about the up (to the right: the view's right comes
            // towards the eye).
            const double angle = (side / 2) * std::numbers::pi / side;
            const Vec3 k = up;
            const Vec3 want = from * std::cos(-angle) + k.cross(from) * std::sin(-angle) +
                              k * k.dot(from) * (1.0 - std::cos(-angle));
            expect((v.viewDirection() - want).norm() < 0.02 && worstRoll < 1e-6,
                   name + QStringLiteral(": a drag across turns %1° about the up only: looks "
                                         "along %2 (want %3, roll %4)")
                              .arg(angle * 180.0 / std::numbers::pi, 0, 'f', 1)
                              .arg(vec(v.viewDirection()), vec(want))
                              .arg(worstRoll, 0, 'g', 3));
        }

        // A long drag down stops at straight down, and turns back as soon as the mouse does.
        worstRoll = 0.0;
        lowestUp = 1.0;
        v.pressLeft(start);
        QPoint at = start;
        for (int i = 0; i < 2 * size.height() / 10; ++i) {
            at += QPoint(0, 10);
            v.moveLeft(at);
            look();
        }
        expect(v.viewDirection().dot(up) < -1.0 + 1e-9,
               name + QStringLiteral(": a long drag down stops looking straight down (%1)")
                          .arg(vec(v.viewDirection())));
        at -= QPoint(0, side / 4);
        v.moveLeft(at);
        look();
        expect(std::abs(-v.viewDirection().dot(up) - std::sin(std::numbers::pi / 4.0)) < 0.02,
               name + QStringLiteral(": back up a quarter of the view, it looks 45° down (%1)")
                          .arg(vec(v.viewDirection())));
        for (int i = 0; i < 3 * size.height() / 10; ++i) {
            at -= QPoint(0, 10);
            v.moveLeft(at);
            look();
        }
        expect(v.viewDirection().dot(up) > 1.0 - 1e-9,
               name + QStringLiteral(": a long drag up stops looking straight up (%1)")
                          .arg(vec(v.viewDirection())));
        v.releaseLeft(at);
        expect(worstRoll < 1e-6 && lowestUp > -1e-9,
               name + QStringLiteral(": tilting never rolls or turns the view over (worst %1, "
                                     "lowest up %2)")
                          .arg(worstRoll, 0, 'g', 3)
                          .arg(lowestUp, 0, 'f', 3));

        // Off the models: where the cursor's line of sight crosses what is shown, the middle of
        // that stretch (under the cursor); where it misses everything, the middle of the view.
        isometric->action->trigger();
        waitMs(800);
        const auto box = v.shownBox();
        expect(box.has_value(), name + QStringLiteral(": the view shows something"));
        if (!box) {
            return;
        }
        // The middle of the stretch of the line of sight through `cursor` inside the box, if any.
        const auto crossing = [&](const QPoint& cursor) -> std::optional<Vec3> {
            const auto [from, along] = v.sightLine(cursor);
            double tMin = -1e300;
            double tMax = 1e300;
            for (int a = 0; a < 3; ++a) {
                if (std::abs(along[a]) < 1e-12) {
                    if (from[a] < box->first[a] || from[a] > box->second[a]) {
                        return std::nullopt;
                    }
                    continue;
                }
                const double t0 = (box->first[a] - from[a]) / along[a];
                const double t1 = (box->second[a] - from[a]) / along[a];
                tMin = std::max(tMin, std::min(t0, t1));
                tMax = std::min(tMax, std::max(t0, t1));
            }
            if (tMin > tMax) {
                return std::nullopt;
            }
            return from + along * (0.5 * (tMin + tMax));
        };
        std::optional<QPoint> inside;
        std::optional<Vec3> insideCentre;
        std::optional<QPoint> outside;
        for (int y = 16; y < size.height() - 16 && !(inside && outside); y += 12) {
            for (int x = 16; x < size.width() - 16 && !(inside && outside); x += 12) {
                const QPoint pixel(x, y);
                const auto c = crossing(pixel);
                if (!c && !outside) {
                    outside = pixel;
                } else if (c && !inside && !v.surfacePoint(pixel)) {
                    inside = pixel;
                    insideCentre = c;
                }
            }
        }
        const auto dragFrom = [&](const QPoint& cursor) {
            v.pressLeft(cursor);
            v.moveLeft(cursor + QPoint(20, 10));
            const Vec3 about = v.orbitCentre();
            v.releaseLeft(cursor + QPoint(20, 10));
            return about;
        };
        if (inside) {
            ++fromInside;
            const Vec3 insideTurn = dragFrom(*inside);
            const double size3 = (box->second - box->first).norm();
            expect((insideTurn - *insideCentre).norm() < 1e-6 * size3 &&
                       (v.widgetPoint(insideTurn) - *inside).manhattanLength() <= 3,
                   name + QStringLiteral(": off the models, it turns about the middle of what "
                                         "the line of sight crosses %1, under the cursor "
                                         "(centre %2)")
                              .arg(vec(*insideCentre), vec(insideTurn)));
        }
        if (outside) {
            ++fromOutside;
            const Vec3 sight = v.viewDirection(); // as the drag starts
            const Vec3 outsideTurn = dragFrom(*outside);
            const QPoint shown = v.widgetPoint(outsideTurn);
            // At the depth of the middle of what is shown.
            const Vec3 boxMiddle = 0.5 * (box->first + box->second);
            const double depth = (outsideTurn - boxMiddle).dot(sight);
            expect((shown - middle).manhattanLength() <= 3 &&
                       std::abs(depth) < 1e-6 * (box->second - box->first).norm(),
                   name + QStringLiteral(": off everything shown, it turns about the middle of "
                                         "the view at the depth of what is shown (shows at %1, "
                                         "%2, %3 from that depth)")
                              .arg(shown.x())
                              .arg(shown.y())
                              .arg(depth, 0, 'g', 3));
        }
    };

    struct Place {
        Uuid id;
        QString name;
        std::optional<Vec3> up;
    };
    for (const Place& place : {Place{rotaryId, QStringLiteral("4th axis"), std::nullopt},
                               Place{millId, QStringLiteral("3-axis"), Vec3::UnitZ()},
                               Place{turnedId, QStringLiteral("turned WCS"), Vec3(-Vec3::UnitY())},
                               Place{latheId, QStringLiteral("lathe"), std::nullopt}}) {
        probe.selectSetup(place.id);
        waitMs(800);
        isometric->action->trigger(); // Alt+7
        waitMs(1000);
        orbit(place.name, place.up, true);
    }

    // The simulation with the machine fixed: about the machine's up.
    probe.selectSetup(rotaryId);
    waitMs(500);
    QElapsedTimer timer;
    timer.start();
    while ((probe.toolpathsBusy() || !probe.toolpath(opId)) && timer.elapsed() < 240000) {
        waitMs(50);
    }
    auto* sim = probe.simulationPanel();
    expect(probe.toolpath(opId) != nullptr && sim, QStringLiteral("the wrapped pocket generated"));
    if (!probe.toolpath(opId) || !sim) {
        return 3;
    }
    test::SimulationPanelProbe(*sim).setMachineShown(true);
    test::SimulationPanelProbe(*sim).setMachineFixed(true);
    test::SimulationPanelProbe(*sim).setResolutionMm(1.0);
    window.simulateCurrentSetup();
    timer.restart();
    waitMs(200);
    while ((probe.simulationBusy() || !test::SimulationPanelProbe(*sim).hasSimulation()) &&
           timer.elapsed() < 300000) {
        waitMs(50);
    }
    expect(test::SimulationPanelProbe(*sim).hasSimulation(), QStringLiteral("simulated"));
    isometric->action->trigger();
    waitMs(1000);
    orbit(QStringLiteral("simulation, machine fixed"), std::nullopt, false);
    sim->closeSimulation();
    waitMs(500);

    expect(fromInside > 0 && fromOutside > 0,
           QStringLiteral("drags started off the models (%1) and off everything shown (%2)")
               .arg(fromInside)
               .arg(fromOutside));

    std::printf("orbit test: %s\n", failed == 0 ? "all ok" : "FAILED");
    return failed == 0 ? 0 : 1;
}

} // namespace ocam::gui
