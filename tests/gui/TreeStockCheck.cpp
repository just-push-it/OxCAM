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
    const auto save = [&](const QString& state) {
        if (screenshots.isEmpty()) {
            return;
        }
        const QFileInfo base(screenshots);
        const QString stem = base.dir().filePath(base.completeBaseName());
        window.grab().save(stem + QStringLiteral("-") + state + QStringLiteral(".png"));
        treeWidget->grab().save(stem + QStringLiteral("-tree-") + state + QStringLiteral(".png"));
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
    // Fine enough for each operation to take a while, and a spacing no simulation in the local
    // cache has (read back from it, the setup would be complete at once).
    const double jitter = static_cast<double>(QDateTime::currentMSecsSinceEpoch() % 1000) * 1e-5;
    sim.setResolutionMm(0.07 + jitter);
    QCoreApplication::processEvents(QEventLoop::AllEvents, 5);
    expect(sim.computingStock(), "the in-process stock is computed again");

    // During the run: what the tree's lines say, without a click.
    bool sawStart = false;   // Face top computing, the others waiting
    bool sawPartWay = false; // Face top ready, Pocket computing, Profile waiting
    bool stayedReady = true;
    std::array<bool, 3> wasReady{false, false, false};
    std::string partWayLine;
    std::array<QString, 3> partWayTips;
    const auto watch = [&] {
        const auto now = states();
        for (std::size_t i = 0; i < 3; ++i) {
            if (wasReady[i] && now[i] != Stock::Ready) {
                stayedReady = false;
                std::printf("operation %zu was ready and is now %s\n", i + 1, name(now[i]));
            }
            wasReady[i] = wasReady[i] || now[i] == Stock::Ready;
        }
        if (!sawStart && now[0] == Stock::Computing && now[1] == Stock::Waiting &&
            now[2] == Stock::Waiting) {
            sawStart = true;
            save(QStringLiteral("start"));
        }
        if (!sawPartWay && now[0] == Stock::Ready && now[1] == Stock::Computing &&
            now[2] == Stock::Waiting) {
            sawPartWay = true;
            partWayLine = setupLine().toStdString();
            for (std::size_t i = 0; i < 3; ++i) {
                partWayTips[i] = tip(i);
            }
            save(QStringLiteral("computing"));
        }
    };
    watch();
    std::printf("at the start: %s, setup line \"%s\"\n", describe(states()).c_str(),
                setupLine().toStdString().c_str());
    expect(pump(
               600000, [&] { return !sim.computingStock(); }, watch),
           "the in-process stock is complete");
    // Let the last change reach the tree.
    pump(
        5000,
        [&] { return states() == std::array<Stock, 3>{Stock::Ready, Stock::Ready, Stock::Ready}; },
        watch);
    std::printf("start (Face top computing, the others waiting) %s\n",
                sawStart ? "seen" : "not seen");
    expect(sawPartWay, "Face top ready, Pocket computing and Profile waiting, seen in the tree");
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
    expect(stayedReady, "an operation's stock, once ready, stayed ready");
    expect(states() == std::array<Stock, 3>{Stock::Ready, Stock::Ready, Stock::Ready},
           "complete: every operation's stock is ready (" + describe(states()) + ")");
    expect(!setupLine().contains(QStringLiteral("stock")),
           "complete: nothing extra on the setup's line (" + setupLine().toStdString() + ")");
    save(QStringLiteral("ready"));

    // Pocket changed: Face top's stock still holds; Pocket's and Profile's are computed again.
    probe.modify("Pocket in one step", [&](document::Project& p) {
        for (document::Operation& o : p.setups.front().operations) {
            if (o.id == pocket) {
                o.parameters["multiple_step_downs"] = false;
            }
        }
    });
    bool faceKept = true;
    const auto watchEdit = [&] {
        faceKept = faceKept && stock(0) == Stock::Ready;
    };
    watchEdit();
    const bool reset = pump(
        30000, [&] { return stock(1) != Stock::Ready && stock(2) != Stock::Ready; }, watchEdit);
    expect(reset, "Pocket changed: Pocket's and Profile's stock are no longer ready (" +
                      describe(states()) + ")");
    save(QStringLiteral("edited"));
    expect(pump(
               600000,
               [&] {
                   return !sim.computingStock() &&
                          states() ==
                              std::array<Stock, 3>{Stock::Ready, Stock::Ready, Stock::Ready};
               },
               watchEdit),
           "Pocket changed: every operation's stock is ready again");
    expect(faceKept, "Pocket changed: Face top's stock stayed ready all along");
    std::printf("%s\n", failed == 0 ? "tree stock test passed" : "FAILED");
    return failed == 0 ? 0 : 1;
}

} // namespace ocam::gui
