// SPDX-FileCopyrightText: OxCAM contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#include "TreeStockCheck.hpp"

#include "Commands.hpp"
#include "MainWindow.hpp"
#include "ProjectTree.hpp"
#include "SimulationPanel.hpp"
#include "probes/Probes.hpp"

#include <QAction>
#include <QCoreApplication>
#include <QDateTime>
#include <QDir>
#include <QElapsedTimer>
#include <QEventLoop>
#include <QFileInfo>
#include <array>
#include <cstdio>
#include <functional>
#include <string>

namespace ocam::gui {

using test::MainWindowProbe;
using test::ProjectTreeProbe;
using test::SimulationPanelProbe;

int checkTreeStock(MainWindow& window, const QString& screenshots) {
    using Stock = ProjectTree::StockState;
    MainWindowProbe probe(window);
    SimulationPanel* panel = probe.simulationPanel();
    ProjectTree* treeWidget = probe.tree();
    int failed = 0;
    const auto expect = [&](bool ok, const std::string& what) {
        std::printf("%s: %s\n", what.c_str(), ok ? "ok" : "FAILED");
        std::fflush(stdout);
        failed += ok ? 0 : 1;
    };
    const Command* inProcessCommand = window.commands().find(QStringLiteral("view.inProcessStock"));
    QAction* inProcess = inProcessCommand ? inProcessCommand->action : nullptr;
    const document::Document& d = *probe.document();
    if (!panel || !treeWidget || !inProcess || d.project().setups.size() != 1 ||
        d.project().setups.front().operations.size() != 3) {
        std::fprintf(stderr, "needs the tree, the simulation panel, In-Process and the sample "
                             "project's three operations\n");
        return 2;
    }
    const Uuid setupId = d.project().setups.front().id;
    const auto& operations = d.project().setups.front().operations;
    const std::array<Uuid, 3> ops{operations[0].id, operations[1].id, operations[2].id};
    const Uuid pocket = ops[1];
    SimulationPanelProbe sim(*panel);
    ProjectTreeProbe tree(*treeWidget);
    constexpr int kOperation = static_cast<int>(Selection::Kind::Operation);
    constexpr int kSetup = static_cast<int>(Selection::Kind::Setup);

    const auto stock = [&](std::size_t i) {
        return static_cast<Stock>(tree.stockState(ops[i]));
    };
    const auto states = [&] {
        return std::array<Stock, 3>{stock(0), stock(1), stock(2)};
    };
    const auto name = [](Stock s) {
        switch (s) {
        case Stock::Unknown:
            return "unknown";
        case Stock::NotComputed:
            return "not computed";
        case Stock::Waiting:
            return "waiting";
        case Stock::Computing:
            return "computing";
        case Stock::Ready:
            return "ready";
        case Stock::Failed:
            return "not simulated";
        }
        return "?";
    };
    const auto describe = [&](const std::array<Stock, 3>& s) {
        return std::string(name(s[0])) + ", " + name(s[1]) + ", " + name(s[2]);
    };
    const auto setupLine = [&] {
        return tree.itemText(kSetup, setupId);
    };
    const auto tip = [&](std::size_t i) {
        return tree.itemToolTip(kOperation, ops[i]);
    };
    // Saves the window and the tree at a state, when asked to (--screenshot-window).
    const auto save = [&](const QString& state) {
        if (screenshots.isEmpty()) {
            return;
        }
        const QFileInfo base(screenshots);
        const QString stem = base.dir().filePath(base.completeBaseName());
        const QString windowFile = stem + QStringLiteral("-") + state + QStringLiteral(".png");
        const QString treeFile = stem + QStringLiteral("-tree-") + state + QStringLiteral(".png");
        expect(window.grab().save(windowFile), "saved " + windowFile.toStdString());
        expect(treeWidget->grab().save(treeFile), "saved " + treeFile.toStdString());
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

    // In-Process off: the stock is computed in the background all the same, and the tree shows
    // it.
    if (inProcess->isChecked()) {
        inProcess->trigger();
    }
    probe.selectSetup(setupId);
    QCoreApplication::processEvents(QEventLoop::AllEvents, 5);
    // The toolpaths first: the icons show the stock under a ready toolpath's check.
    expect(pump(
               300000,
               [&] {
                   for (const Uuid& op : ops) {
                       if (probe.operationState(op) !=
                           static_cast<int>(ProjectTree::OperationState::Ready)) {
                           return false;
                       }
                   }
                   return true;
               },
               nullptr),
           "every toolpath is ready");
    // What the tree shows is looked at each time the panel says the stock moved on, after the
    // tree took it (the window's connection comes first), so no state it showed is missed.
    std::function<void()> observe;
    const QMetaObject::Connection observing =
        QObject::connect(panel, &SimulationPanel::stockProgressChanged, panel, [&] {
            if (observe) {
                observe();
            }
        });
    const std::array<Stock, 3> allReady{Stock::Ready, Stock::Ready, Stock::Ready};
    const std::array<Stock, 3> started{Stock::Computing, Stock::Waiting, Stock::Waiting};
    const std::array<Stock, 3> partWay{Stock::Ready, Stock::Computing, Stock::Waiting};

    // The run at the new spacing, with no click: it starts with Face top computing and the others
    // waiting (nothing has a stock at that spacing), and the operations ready only grow, to every
    // one. Whether Face top is seen ready while Pocket is computed depends on when the event loop
    // takes the operations done (the worker keeps only the latest), so it is reported, not
    // required (#249).
    bool sawStart = false;
    std::string startLine;
    bool sawPartWayFirst = false;
    bool stayedReady = true;
    std::array<bool, 3> wasReady{false, false, false};
    const auto watch = [&] {
        const auto now = states();
        for (std::size_t i = 0; i < 3; ++i) {
            if (wasReady[i] && now[i] != Stock::Ready) {
                stayedReady = false;
                std::printf("operation %zu was ready and is now %s\n", i + 1, name(now[i]));
            }
            wasReady[i] = wasReady[i] || now[i] == Stock::Ready;
        }
        if (!sawStart && now == started) {
            sawStart = true;
            startLine = setupLine().toStdString();
            save(QStringLiteral("start"));
        }
        sawPartWayFirst = sawPartWayFirst || now == partWay;
    };
    observe = watch;
    // Fine enough for each operation to take a while, and a spacing no simulation in the local
    // cache has (read back from it, the setup would be complete at once).
    const double jitter = static_cast<double>(QDateTime::currentMSecsSinceEpoch() % 1000) * 1e-5;
    sim.setResolutionMm(0.07 + jitter);
    expect(sim.computingStock(), "the in-process stock is computed again");
    watch();
    expect(pump(
               600000, [&] { return !sim.computingStock(); }, watch),
           "the in-process stock is complete");
    pump(5000, [&] { return states() == allReady; }, watch); // the last change reaches the tree
    expect(sawStart, "start: Face top computing and the others waiting, seen in the tree");
    if (sawStart) {
        expect(startLine.find("· stock 0/3") != std::string::npos,
               "start: the setup's line shows its progress (" + startLine + ")");
    }
    std::printf("Face top ready while Pocket is computed: %s\n",
                sawPartWayFirst ? "seen" : "not seen (the worker was ahead of the event loop)");
    expect(stayedReady, "an operation's stock, once ready, stayed ready");
    expect(states() == allReady,
           "complete: every operation's stock is ready (" + describe(states()) + ")");
    expect(!setupLine().contains(QStringLiteral("stock")),
           "complete: nothing extra on the setup's line (" + setupLine().toStdString() + ")");
    // The stock state is kept on each line beside the insert flag; it once overwrote it, and every
    // operation with a ready stock showed a G-code insert's icon.
    treeWidget->refreshStates();
    expect(!tree.readsAsInsert(ops[0]) && !tree.readsAsInsert(ops[1]) &&
               !tree.readsAsInsert(ops[2]),
           "complete: no operation is taken for a G-code insert");
    save(QStringLiteral("ready"));

    // Pocket changed: Face top's stock still holds; Pocket's and Profile's are computed again.
    // The computation goes on from Face top's stock, so as it starts the tree shows Face top
    // ready, Pocket computing and Profile waiting, whatever the worker's timing.
    bool faceKept = true;
    bool sawEdited = false;
    bool sawPartWay = false;
    std::string partWayLine;
    std::array<QString, 3> partWayTips;
    const auto watchEdit = [&] {
        const auto now = states();
        faceKept = faceKept && now[0] == Stock::Ready;
        if (!sawEdited && now[1] != Stock::Ready && now[2] != Stock::Ready) {
            sawEdited = true;
            save(QStringLiteral("edited"));
        }
        if (!sawPartWay && now == partWay) {
            sawPartWay = true;
            partWayLine = setupLine().toStdString();
            for (std::size_t i = 0; i < 3; ++i) {
                partWayTips[i] = tip(i);
            }
            save(QStringLiteral("computing"));
        }
    };
    observe = watchEdit;
    probe.modify("Pocket in one step", [&](document::Project& p) {
        for (document::Operation& o : p.setups.front().operations) {
            if (o.id == pocket) {
                o.parameters["multiple_step_downs"] = false;
            }
        }
    });
    watchEdit();
    expect(pump(
               600000, [&] { return sawEdited && !sim.computingStock() && states() == allReady; },
               watchEdit),
           "Pocket changed: every operation's stock is ready again");
    expect(sawEdited, "Pocket changed: Pocket's and Profile's stock were no longer ready");
    expect(faceKept, "Pocket changed: Face top's stock stayed ready all along");
    expect(sawPartWay, "Pocket changed: Face top ready, Pocket computing and Profile waiting, "
                       "seen in the tree");
    if (sawPartWay) {
        expect(partWayLine.find("· stock 1/3") != std::string::npos,
               "part way: the setup's line shows its progress (" + partWayLine + ")");
        expect(partWayTips[0].contains(QStringLiteral("In-process stock")) &&
                   partWayTips[0].contains(QStringLiteral("Ready")),
               "part way: Face top's tooltip says its stock is ready");
        expect(partWayTips[1].contains(QStringLiteral("Computing")),
               "part way: Pocket's tooltip says its stock is being computed");
        expect(partWayTips[2].contains(QStringLiteral("Waiting (operation 3 of 3)")),
               "part way: Profile's tooltip says it waits, operation 3 of 3");
    }

    // Profile without a tool: its simulation entry has an error (not simulated), so its stock
    // is never ready, though the computation is done (CodeRabbit on #252).
    const Uuid profile = ops[2];
    observe = nullptr;
    probe.modify("Profile without a tool", [&](document::Project& p) {
        for (document::Operation& o : p.setups.front().operations) {
            if (o.id == profile) {
                o.toolId.reset();
            }
        }
    });
    const auto failedOne = [&] {
        const auto now = states();
        return now[0] == Stock::Ready && now[1] == Stock::Ready && now[2] == Stock::Failed;
    };
    expect(pump(
               600000, [&] { return !sim.computingStock() && failedOne(); }, [] {}),
           "Profile without a tool: Face top and Pocket ready, Profile not simulated (" +
               describe(states()) + ")");
    expect(tip(2).contains(QStringLiteral("Not simulated")),
           "Profile without a tool: its tooltip says it was not simulated");
    expect(!setupLine().contains(QStringLiteral("stock")),
           "Profile without a tool: nothing extra on the setup's line once done (" +
               setupLine().toStdString() + ")");
    QObject::disconnect(observing);
    std::printf("%s\n", failed == 0 ? "tree stock test passed" : "FAILED");
    return failed == 0 ? 0 : 1;
}

} // namespace ocam::gui
