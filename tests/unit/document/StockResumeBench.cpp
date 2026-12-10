// SPDX-FileCopyrightText: OxCAM contributors
// SPDX-License-Identifier: GPL-3.0-or-later
//
// Measurements for #198 (the in-process stock resumes from the last unchanged operation): on a
// project with several operations, one of them rest machining, a late operation is changed and
// the stock is worked out again the ways the programs do it (a preview, Simulate, rest
// machining's generation). Hidden (timing); run with
//   OXCAM_RESUME_BENCH=<project.ocam> test_document "[stockresumebench]"
// It uses the project's last setup with a rest operation and changes the operation just before
// the last rest operation (when there is one), then the last operation of the setup.

#include "DocumentProbe.hpp"

#include <ocam/document/Document.hpp>
#include <ocam/document/Generate.hpp>
#include <ocam/document/Simulate.hpp>
#include <ocam/document/ToolpathCache.hpp>
#include <ocam/foundation/Error.hpp>
#include <ocam/sim/Compare.hpp>
#include <ocam/strategies/Common.hpp>

#include <catch2/catch_test_macros.hpp>

#include <chrono>
#include <cstdlib>
#include <iostream>
#include <memory>
#include <optional>
#include <string>
#include <vector>

using namespace ocam;
using namespace ocam::document;

namespace {

using Clock = std::chrono::steady_clock;

double msSince(Clock::time_point t0) {
    return std::chrono::duration<double, std::milli>(Clock::now() - t0).count();
}

bool restOn(const Operation& op) {
    return op.parameters.is_object() && op.parameters.contains("rest_machining") &&
           op.parameters["rest_machining"].is_boolean() &&
           op.parameters["rest_machining"].get<bool>();
}

/// Changes an operation so that its toolpath changes: its dwell, its step-downs, its tolerance
/// when its strategy has one, else its step-down (a new value each time).
void touch(Document& doc, const Uuid& opId) {
    ::ocam::test::edit(doc).modify("bench edit", [&](Project& p) {
        Operation* op = p.findOperation(opId);
        const strategies::StrategyInfo* info = strategies::findStrategy(op->type);
        REQUIRE(info);
        if (op->type == "drill") {
            op->parameters["dwell"] = op->parameters.value("dwell", 0.0) + 0.1;
        } else if (op->type == "contour2d") {
            op->parameters["multiple_step_downs"] =
                !op->parameters.value("multiple_step_downs", false);
        } else if (info->find("tolerance")) {
            const strategies::ParamReader reader(*info, op->parameters);
            op->parameters["tolerance"] = reader.number("tolerance") * 0.9;
        } else {
            op->presetOverrides.axialDepth = op->presetOverrides.axialDepth.value_or(2.0) + 0.25;
        }
    });
}

void generateAll(const Document& doc, const Setup& setup, const char* what) {
    CancelToken cancel;
    NullProgress progress;
    const auto t0 = Clock::now();
    for (const Operation& op : setup.operations) {
        if (!op.enabled) {
            continue;
        }
        const auto t1 = Clock::now();
        try {
            (void)cachedToolpath(doc, setup, op, cancel, progress);
        } catch (const Error& e) {
            std::cout << "    " << op.name << " failed: " << e.what() << '\n';
        }
        const double ms = msSince(t1);
        if (ms > 5.0) {
            std::cout << "    " << what << ' ' << op.name << (restOn(op) ? " (rest)" : "") << ": "
                      << ms << " ms\n";
        }
    }
    std::cout << "  " << what << " total: " << msSince(t0) << " ms\n";
}

/// Rest machining's stock before each rest operation, as its generation asks for it.
void restStocks(const Document& doc, const Setup& setup) {
    CancelToken cancel;
    NullProgress progress;
    std::size_t index = 0;
    for (const Operation& op : setup.operations) {
        if (!op.enabled) {
            continue;
        }
        ++index;
        if (!restOn(op)) {
            continue;
        }
        const strategies::ParamReader reader(*strategies::findStrategy(op.type), op.parameters);
        const auto t0 = Clock::now();
        const StockBefore before =
            stockBeforeOperation(doc, setup, op.id, reader.number("rest_resolution"), cancel,
                                 progress, operationFrame(op));
        std::cout << "    rest stock before '" << op.name << "' (operation " << index
                  << "): " << msSince(t0) << " ms, resumed after operation " << before.resumed
                  << " of " << index - 1 << '\n';
    }
}

std::shared_ptr<const SetupSimulation> simulate(const Document& doc, const Uuid& setupId,
                                                SimulationOptions options, const char* what) {
    CancelToken cancel;
    NullProgress progress;
    const auto t0 = Clock::now();
    auto sim = std::make_shared<const SetupSimulation>(
        simulateSetup(doc, setupId, options, cancel, progress));
    std::cout << "  " << what << ": " << msSince(t0) << " ms, " << sim->resumedOperations << " of "
              << sim->operations.size() << " operations resumed\n";
    return sim;
}

} // namespace

TEST_CASE("stock resume timings", "[.][stockresumebench]") {
    const char* file = std::getenv("OXCAM_RESUME_BENCH");
    REQUIRE(file);
    Document doc = Document::open(file);
    const Setup* setup = nullptr;
    for (const Setup& s : doc.project().setups) {
        for (const Operation& op : s.operations) {
            if (op.enabled && restOn(op)) {
                setup = &s;
            }
        }
    }
    REQUIRE(setup);
    const Uuid setupId = setup->id;
    std::optional<Uuid> lastRest, beforeLastRest, last, firstRest;
    for (const Operation& op : setup->operations) {
        if (!op.enabled) {
            continue;
        }
        if (restOn(op)) {
            lastRest = op.id;
            if (!firstRest) {
                firstRest = op.id;
            }
        }
        last = op.id;
    }
    // The operation just before the last rest operation.
    for (const Operation& op : setup->operations) {
        if (op.id == *lastRest) {
            break;
        }
        if (op.enabled) {
            beforeLastRest = op.id;
        }
    }
    std::cout << "setup '" << setup->name << "', " << setup->operations.size() << " operations\n";

    std::cout << "first generation (every toolpath, then the rest stocks):\n";
    generateAll(doc, *doc.project().findSetup(setupId), "generate");
    restStocks(doc, *doc.project().findSetup(setupId));

    SimulationOptions base;
    std::cout << "simulations before the edit:\n";
    SimulationOptions preview = base;
    preview.lastOperation = firstRest;
    auto previewSim = simulate(doc, setupId, preview, "preview up to the first rest operation");
    auto whole = simulate(doc, setupId, base, "whole setup");

    std::vector<Uuid> changes;
    if (beforeLastRest) { // none when the last rest operation is the first one
        changes.push_back(*beforeLastRest);
    }
    changes.push_back(*last);
    for (const Uuid& changed : changes) {
        const Operation* op = doc.project().findOperation(changed);
        std::cout << "after changing '" << op->name << "':\n";
        touch(doc, changed);
        const Setup& s = *doc.project().findSetup(setupId);
        // Generation first, rest stocks included (as the programs do it); then the rest stocks
        // alone, which find them kept.
        generateAll(doc, s, "regenerate");
        std::cout << "  rest stocks after the generation:\n";
        restStocks(doc, s);
        SimulationOptions fromPreview = base;
        fromPreview.resumeFrom = previewSim;
        (void)simulate(doc, setupId, fromPreview, "Simulate resuming from the preview");
        SimulationOptions best = base;
        best.resumeFrom = bestResumeFrom(doc, s, base, {previewSim, whole});
        whole = simulate(doc, setupId, best, "Simulate resuming from the best recent one");
        (void)simulate(doc, setupId, base, "Simulate from the start");
        // The display of the final stock, from nothing (as after every simulation).
        const auto t0 = Clock::now();
        sim::StockDisplay display;
        display.update(whole->finalStock(), nullptr, -1, true);
        std::cout << "  stock display from nothing: " << msSince(t0) << " ms\n";
    }
}
