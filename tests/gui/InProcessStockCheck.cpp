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
#include <set>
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
    // The in-process stock is computed in the background (#240): running, queued or waiting.
    const auto busy = [&] {
        return sim.computingStock();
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

    // No stock until `op`'s is ready; then its stock or none while its frame is drawn (#240: an
    // operation shows as soon as it is done, before the operations after it).
    const auto untilReady = [&](const Uuid& op) {
        return [&, op] {
            return sim.previewReady() == op ? shows(std::nullopt) || shows(op)
                                            : shows(std::nullopt);
        };
    };

    // Opening: nothing is computed, Profile selected shows no stock (and no box) until it is.
    select(profile);
    expect(!box(), "computing: no box at once");
    expect(busy(), "computing: the simulation runs");
    pump(
        600000, [&] { return shows(profile); }, untilReady(profile),
        "computing, Profile selected: no stock until it is ready");
    expect(shows(profile), "Profile ready: its in-process stock is shown");
    const bool opened = pump(600000, [&] { return !busy(); }, nullptr, "the simulation finishing");
    expect(opened, "the simulation is done");
    expect(shows(profile), "the simulation done: Profile's in-process stock is shown");

    // Pocket changed: Face top's stock still holds, Pocket's and Profile's are computed again.
    probe.modify("Pocket in one step", [&](document::Project& p) {
        for (document::Operation& o : p.setups.front().operations) {
            if (o.id == pocket) {
                o.parameters["multiple_step_downs"] = false;
            }
        }
    });
    // The preview follows the edit after a moment: Profile's stock goes as it starts again.
    pump(
        30000, [&] { return busy() && shows(std::nullopt); }, nullptr,
        "Pocket changed, waiting for the simulation");
    expect(busy(), "Pocket changed: the simulation runs again");
    expect(shows(std::nullopt), "Pocket changed, Profile selected: no stock while it is computed");
    select(face);
    pump(60000, [&] { return shows(face) || !busy(); }, nullptr, "computing, Face top selected");
    expect(busy(), "computing: still running when Face top shows (else make it slower)");
    expect(shows(face), "computing, Face top selected: its in-process stock is shown");
    select(profile);
    expect(shows(std::nullopt), "computing, Profile selected: no stock at once");
    pump(
        500, [&] { return !busy(); }, untilReady(profile),
        "computing, Profile selected: no stock, not Face top's");
    select(pocket);
    expect(untilReady(pocket)(), "computing, Pocket selected: no stock but its own at once");
    // Pocket may be done already (each operation shows as soon as it is, #240).
    std::printf("Pocket selected: %s\n",
                sim.previewReady() == pocket ? "already done" : "still being computed");
    pump(
        600000, [&] { return shows(pocket); }, untilReady(pocket),
        "computing, Pocket selected: no stock until it is ready");
    expect(shows(pocket), "Pocket ready: its in-process stock is shown");
    pump(600000, [&] { return !busy(); }, nullptr, "the simulation finishing");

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

int checkInProcessBackground(MainWindow& window) {
    MainWindowProbe probe(window);
    OcctView* view = probe.view();
    SimulationPanel* panel = probe.simulationPanel();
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
    if (!view || !panel || !show || !inProcess || d.project().setups.size() != 1 ||
        d.project().setups.front().operations.size() != 3) {
        std::fprintf(stderr, "needs the stock commands and the sample project's three "
                             "operations\n");
        return 2;
    }
    const Uuid setupId = d.project().setups.front().id;
    const auto& ops = d.project().setups.front().operations;
    const Uuid first = ops.front().id;
    const Uuid last = ops.back().id;
    SimulationPanelProbe sim(*panel);
    const auto shows = [&](const Uuid& op) {
        return OcctViewProbe(*view).simulationShown() && sim.previewShown() == op;
    };
    const auto pump = [&](int ms, const std::function<bool()>& done,
                          const std::function<void()>& each) {
        QElapsedTimer t;
        t.start();
        while (!done() && t.elapsed() < ms) {
            QCoreApplication::processEvents(QEventLoop::AllEvents, 5);
            if (each) {
                each();
            }
        }
        return done();
    };
    const auto select = [&](const Uuid& id) {
        probe.selectOperationById(id);
        QCoreApplication::processEvents(QEventLoop::AllEvents, 5);
    };

    show->setChecked(true);
    if (!inProcess->isChecked()) {
        inProcess->trigger();
    }
    probe.selectSetup(setupId); // no operation selected
    QCoreApplication::processEvents(QEventLoop::AllEvents, 5);
    // Fine enough for each operation to take a while: worked out again at it, without a click.
    sim.setResolutionMm(0.08);
    expect(sim.computingStock(), "nothing selected: the in-process stock is to be computed");
    expect(pump(
               120000, [&] { return sim.backgroundRunning(); }, nullptr),
           "nothing selected: a computation runs without a click");
    expect(sim.backgroundSetup() == setupId, "it computes the setup");

    // The operations ready only grow, to every one. Seeing one ready before the setup is done
    // depends on when the event loop takes the operations done so far (the worker keeps only the
    // latest), so it is reported, not required.
    std::size_t ready = sim.operationsReady(setupId);
    bool monotonic = true;
    std::set<std::size_t> seenWhileRunning;
    const auto watch = [&] {
        const std::size_t now = sim.operationsReady(setupId);
        monotonic = monotonic && now >= ready;
        ready = now;
        if (sim.backgroundRunning() && now > 0 && now < ops.size()) {
            seenWhileRunning.insert(now);
        }
    };
    pump(600000, [&] { return ready >= 1 || !sim.computingStock(); }, watch);
    const bool partWay = ready >= 1 && ready < ops.size() && sim.backgroundRunning();
    std::printf("first operation ready %s\n",
                partWay ? "while the others are computed" : "with the setup (not seen part way)");

    // Selecting an operation part way (when one was seen ready part way): no restart, no new
    // computation. The computation may end while the selection is handled (then there is
    // nothing left to restart).
    if (partWay) {
        const double before = sim.simulationProgress();
        select(first);
        expect(!sim.backgroundRunning() ||
                   (sim.backgroundSetup() == setupId && sim.simulationProgress() >= before),
               "selecting a ready operation part way: the computation goes on");
        expect(sim.previewReady() == first, "selecting a ready operation: its stock is ready");
        expect(sim.busyText().isEmpty(), "selecting a ready operation: no \"Updating…\"");
        if (sim.operationsReady(setupId) < ops.size()) {
            const double before2 = sim.simulationProgress();
            select(last);
            if (sim.previewReady() == last) {
                std::printf("the last operation was done while it was selected\n");
            } else {
                expect(sim.backgroundRunning() && sim.simulationProgress() >= before2,
                       "selecting an operation not done yet: the computation goes on");
                expect(sim.busyText().startsWith(QStringLiteral("Updating in-process stock")),
                       "selecting an operation not done yet: \"Updating…\" (" +
                           sim.busyText().toStdString() + ")");
            }
        }
    }
    probe.selectSetup(setupId);
    QCoreApplication::processEvents(QEventLoop::AllEvents, 5);

    expect(pump(
               600000, [&] { return !sim.computingStock(); }, watch),
           "the in-process stock is complete");
    watch();
    expect(monotonic, "the operations ready only ever grew");
    expect(ready == ops.size(), "every operation is ready");
    std::string seen;
    for (const std::size_t n : seenWhileRunning) {
        seen += (seen.empty() ? "" : ", ") + std::to_string(n);
    }
    std::printf("ready while computing: %s\n", seen.empty() ? "none seen" : seen.c_str());

    // Complete: the last operation's stock shows at once, with no "Updating…" and no computation.
    select(last);
    expect(sim.previewReady() == last, "complete, last operation selected: its stock is ready");
    expect(sim.busyText().isEmpty(), "complete, last operation selected: no \"Updating…\"");
    expect(!sim.computingStock(), "complete, last operation selected: nothing is computed");
    bool quiet = true;
    expect(pump(
               30000, [&] { return shows(last); },
               [&] { quiet = quiet && sim.busyText().isEmpty() && !sim.computingStock(); }),
           "complete, last operation selected: its stock is shown");
    expect(quiet, "complete, last operation selected: no \"Updating…\" or computation meanwhile");

    // Regenerate Toolpaths: the stock shown replayed the old toolpaths; it goes at once and is
    // not taken from the simulation forgotten, only from the one worked out again.
    probe.regenerateToolpaths(setupId);
    QCoreApplication::processEvents(QEventLoop::AllEvents, 5);
    expect(!sim.previewReady() && !shows(last),
           "regenerated: the last operation's old stock is gone at once");
    expect(sim.computingStock(), "regenerated: the stock is worked out again");
    // The simulation dock's Close while it is: the background computation goes on.
    expect(pump(
               120000, [&] { return sim.backgroundRunning(); }, nullptr),
           "regenerated: the computation runs");
    panel->closeSimulation();
    QCoreApplication::processEvents(QEventLoop::AllEvents, 5);
    expect(sim.computingStock(), "the simulation closed: the background computation goes on");
    expect(pump(
               600000, [&] { return !sim.computingStock(); }, nullptr),
           "the simulation closed: the in-process stock is complete again");
    expect(sim.operationsReady(setupId) == ops.size(),
           "the simulation closed: every operation is ready again");
    std::printf("%s\n", failed == 0 ? "in-process background test passed" : "FAILED");
    return failed == 0 ? 0 : 1;
}

} // namespace ocam::gui
