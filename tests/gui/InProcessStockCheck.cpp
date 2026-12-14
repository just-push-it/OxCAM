// SPDX-FileCopyrightText: OxCAM contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#include "InProcessStockCheck.hpp"

#include "Commands.hpp"
#include "MainWindow.hpp"
#include "OcctView.hpp"
#include "SimulationPanel.hpp"
#include "probes/Probes.hpp"

#include <QAction>
#include <QCoreApplication>
#include <QDockWidget>
#include <QElapsedTimer>
#include <QEventLoop>
#include <cstdio>
#include <functional>
#include <optional>
#include <string>

namespace ocam::gui {

using test::MainWindowProbe;
using test::OcctViewProbe;
using test::SimulationPanelProbe;

int checkInProcessNoBox(MainWindow& window) {
    MainWindowProbe probe(window);
    OcctView* view = probe.view();
    SimulationPanel* panel = probe.simulationPanel();
    auto* dock = window.findChild<QDockWidget*>(QStringLiteral("simulationDock"));
    int failed = 0;
    const auto expect = [&](bool ok, const std::string& what) {
        std::printf("%s: %s\n", what.c_str(), ok ? "ok" : "FAILED");
        std::fflush(stdout);
        failed += ok ? 0 : 1;
    };
    const auto action = [&](const char* id) -> QAction* {
        const Command* c = window.commands().find(QString::fromLatin1(id));
        return c ? c->action : nullptr;
    };
    QAction* show = action("view.showStock");
    QAction* inProcess = action("view.inProcessStock");
    const document::Document& d = *probe.document();
    if (!view || !panel || !dock || !show || !inProcess || d.project().setups.empty() ||
        d.project().setups.front().operations.size() != 3 ||
        d.project().setups.front().stock.kind != document::StockKind::Box) {
        std::fprintf(stderr, "needs the stock commands, the simulation dock and the sample "
                             "project's three operations\n");
        return 2;
    }
    const auto& ops = d.project().setups.front().operations;
    const Uuid face = ops[0].id;
    const Uuid pocket = ops[1].id;
    const Uuid profile = ops[2].id;
    SimulationPanelProbe sim(*panel);
    const auto box = [&] {
        return OcctViewProbe(*view).drawsStockOverlay();
    };
    const auto simShown = [&] {
        return OcctViewProbe(*view).simulationShown();
    };
    const auto busy = [&] {
        return sim.simulating();
    };
    // The stock shown: the operation's in-process stock, or none (nothing in the view at all).
    const auto shows = [&](const std::optional<Uuid>& op) {
        return op ? simShown() && sim.previewShown() == op
                  : !simShown() && !sim.previewShown() && !sim.playbackShown();
    };
    // Runs the event loop for up to `ms` until `done`; the box must never be drawn, and `check`
    // must hold all along (its first failure is reported once).
    const auto pump = [&](int ms, const std::function<bool()>& done,
                          const std::function<bool()>& check, const std::string& what) {
        QElapsedTimer t;
        t.start();
        bool boxSeen = false;
        bool checkFailed = false;
        while (!done() && t.elapsed() < ms) {
            QCoreApplication::processEvents(QEventLoop::AllEvents, 5);
            boxSeen = boxSeen || box();
            checkFailed = checkFailed || (check && !check());
        }
        expect(!boxSeen, what + ": no stock box");
        if (check) {
            expect(!checkFailed, what);
        }
        return done();
    };
    const auto select = [&](const Uuid& id) {
        probe.selectOperationById(id);
        QCoreApplication::processEvents(QEventLoop::AllEvents, 5);
    };

    show->setChecked(true);
    expect(!simShown() && box(), "In-Process off: the box is drawn");
    // Fine enough for each operation to take a while.
    sim.setResolutionMm(0.08);
    inProcess->trigger();
    expect(inProcess->isChecked(), "In-Process on");

    // Opening: nothing is computed, Profile selected shows no stock (and no box) until it is.
    select(profile);
    expect(!box(), "computing: no box at once");
    expect(busy(), "computing: the simulation runs");
    const bool opened = pump(
        600000, [&] { return !busy(); }, [&] { return shows(std::nullopt); },
        "computing, Profile selected: no stock until it is ready");
    expect(opened, "the simulation is done");
    pump(30000, [&] { return shows(profile); }, nullptr, "Profile ready");
    expect(shows(profile), "Profile ready: its in-process stock is shown");

    // Pocket changed: Face top's stock still holds, Pocket's and Profile's are computed again.
    probe.modify("Pocket in one step", [&](document::Project& p) {
        for (document::Operation& o : p.setups.front().operations) {
            if (o.id == pocket) {
                o.parameters["multiple_step_downs"] = false;
            }
        }
    });
    // The preview follows the edit after a moment: Profile's stock goes as it starts again.
    pump(30000, [&] { return busy(); }, nullptr, "Pocket changed, waiting for the simulation");
    expect(busy(), "Pocket changed: the simulation runs again");
    expect(shows(std::nullopt), "Pocket changed, Profile selected: no stock while it is computed");
    select(face);
    pump(60000, [&] { return shows(face) || !busy(); }, nullptr, "computing, Face top selected");
    expect(busy(), "computing: still running when Face top shows (else make it slower)");
    expect(shows(face), "computing, Face top selected: its in-process stock is shown");
    select(profile);
    expect(shows(std::nullopt), "computing, Profile selected: no stock at once");
    pump(
        500, [&] { return !busy(); }, [&] { return shows(std::nullopt); },
        "computing, Profile selected: no stock, not Face top's");
    select(pocket);
    expect(shows(std::nullopt), "computing, Pocket selected: no stock at once");
    expect(busy(), "computing: still running when Pocket is selected (else make it slower)");
    pump(
        600000, [&] { return !busy(); }, [&] { return busy() ? shows(std::nullopt) : true; },
        "computing, Pocket selected: no stock until it is ready");
    pump(30000, [&] { return shows(pocket); }, nullptr, "Pocket ready");
    expect(shows(pocket), "Pocket ready: its in-process stock is shown");

    // Leaving a simulation paused part way through Face top: no playback frame stays in the view.
    window.simulateCurrentSetup();
    pump(
        600000,
        [&] { return !probe.simulationBusy() && sim.hasSimulation() && sim.playbackShown(); },
        nullptr, "simulating");
    panel->showPosition(0, 1);
    pump(30000, [&] { return !probe.simulationBusy(); }, nullptr, "simulation part way");
    expect(sim.playbackShown(), "simulation: a playback frame is shown");
    dock->hide();
    QCoreApplication::processEvents(QEventLoop::AllEvents, 5);
    expect(!sim.playbackShown(), "left the simulation: the playback frame is gone at once");
    pump(
        30000, [&] { return shows(pocket); },
        [&] { return !sim.playbackShown() && (shows(std::nullopt) || shows(pocket)); },
        "left the simulation: no playback frame, nothing but Pocket's stock");
    expect(shows(pocket), "left the simulation: Pocket's in-process stock is back");

    // In-Process off: the box again.
    inProcess->trigger();
    QElapsedTimer settle;
    settle.start();
    while (settle.elapsed() < 500) {
        QCoreApplication::processEvents(QEventLoop::AllEvents, 20);
    }
    expect(!inProcess->isChecked() && !simShown() && box(), "In-Process off: the box is drawn");
    std::printf("%s\n", failed == 0 ? "in-process no box test passed" : "FAILED");
    return failed == 0 ? 0 : 1;
}

} // namespace ocam::gui
