// SPDX-FileCopyrightText: OxCAM contributors
// SPDX-License-Identifier: GPL-3.0-or-later
//
// A turned thread and a drilled bore ahead of a live tool's milling, at a fine resolution (#281):
// each operation's stock is kept as dexels, threads included, and that must fit in the tests'
// memory cap, report its progress and stop when cancelled. Run alone, not discovered
// (tests/unit/document/CMakeLists.txt).

#include "DocumentProbe.hpp"
#include "FixtureSpecs.hpp"
#include "TestProject.hpp"

#include <ocam/document/Simulate.hpp>
#include <ocam/foundation/Error.hpp>
#include <ocam/sim/Dexel.hpp>
#include <ocam/sim/Lathe.hpp>
#include <ocam/tooling/Tool.hpp>

#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <chrono>
#include <filesystem>
#include <optional>
#include <string>
#include <vector>

using namespace ocam;
using namespace ocam::document;

namespace {

using Clock = std::chrono::steady_clock;

// Wall-clock bounds say nothing under a sanitizer (several times slower, on shared runners): there
// the checks of work done stand alone. Elsewhere the bounds are generous; the memory cap
// (tests/support/MemoryCap.cpp) is what catches the blow-up of #281.
#if defined(__SANITIZE_ADDRESS__) || defined(__SANITIZE_THREAD__)
constexpr bool kTimed = false;
#elif defined(__has_feature)
#if __has_feature(address_sanitizer) || __has_feature(thread_sanitizer)
constexpr bool kTimed = false;
#else
constexpr bool kTimed = true;
#endif
#else
constexpr bool kTimed = true;
#endif

double secondsSince(Clock::time_point t0) {
    return std::chrono::duration<double>(Clock::now() - t0).count();
}

/// The mill-turn fixture with a thread turned on its diameter and a bore drilled on its axis
/// (both on the profile) before the live tool mills: the promo lathe part's order.
struct ThreadThenMill {
    ThreadThenMill() {
        using namespace fixtures::millturn;
        tooling::Tool thread = tooling::makeDefaultTool(tooling::ToolType::ThreadingInsert, 8);
        thread.insert.threadPitch = 1.5;
        thread = testing::withPreset(thread);
        tooling::Tool drill = tooling::makeDefaultTool(tooling::ToolType::Drill, 9, 12.0);
        drill.mill.fluteLength = 40.0;
        drill.mill.overallLength = 90.0;
        drill = testing::withPreset(drill);
        ::ocam::test::edit(doc).modify("thread and bore", [&](Project& p) {
            p.tools.tools.push_back(thread);
            p.tools.tools.push_back(drill);
            Setup& s = p.setups.front();
            // A bar the promo part's size, Ø60 and over 200 mm out of the chuck: what the
            // dexels kept for the milling cost grows with it.
            s.stock.offsetSide = 10.0;
            s.stock.offsetBottom = 150.0;
            auto op = [&](const char* name, const char* type, const tooling::Tool& tool,
                          Json params) {
                Operation o;
                o.name = name;
                o.type = type;
                o.toolId = tool.id;
                o.presetId = tool.presets.front().id;
                o.parameters = std::move(params);
                o.heights = defaultHeights(o);
                return o;
            };
            Operation bore = op("Bore", "drill", drill, Json{{"cycle", "peck"}});
            bore.heights.bottom = testing::belowHoleTop(20.0);
            // After the roughing, before the pocket: the stock is still turned.
            s.operations.insert(s.operations.begin() + 2, {op("Thread", "turn_thread", thread,
                                                              Json{{"side", "outside"},
                                                                   {"spindle_rpm", 800},
                                                                   {"major_diameter", kDiameter},
                                                                   {"length", 20.0},
                                                                   {"pitch", 1.5},
                                                                   {"depth", 0.92}}),
                                                           bore});
        });
    }
    const Setup& setup() const { return doc.project().setups.front(); }
    Document doc =
        Document::open(std::filesystem::path(OCAM_FIXTURE_DIR) / "millturn_project.ocam");
    CancelToken cancel;
};

/// Records the stages reported, and cancels once `cancelAt` is reported.
class Recorder final : public ProgressSink {
public:
    explicit Recorder(CancelToken* cancel = nullptr, std::string cancelAt = {})
        : cancel_(cancel), cancelAt_(std::move(cancelAt)) {}
    void report(double fraction, std::string_view stage) override {
        if (fraction + 1e-12 < last) {
            backwards = true;
        }
        last = fraction;
        if (stages.empty() || stages.back() != stage) {
            stages.emplace_back(stage);
        }
        if (cancelled && stage != cancelAt_) {
            afterCancel.emplace_back(stage);
        }
        if (cancel_ && !cancelled && stage == cancelAt_) {
            cancel_->requestCancel();
            cancelled = Clock::now();
        }
    }
    double last = 0.0;
    bool backwards = false;
    std::vector<std::string> stages;
    std::optional<Clock::time_point> cancelled;
    std::vector<std::string> afterCancel; ///< Stages reported after the cancelled one.

private:
    CancelToken* cancel_;
    std::string cancelAt_;
};

bool reported(const Recorder& r, const std::string& stage) {
    return std::find(r.stages.begin(), r.stages.end(), stage) != r.stages.end();
}

} // namespace

TEST_CASE("a turned thread and a bore before a live tool mills simulate quickly (#281)",
          "[.][document][lathe][live][thread][simtime]") {
    ThreadThenMill f;
    SimulationOptions options;
    options.resolution = 0.05; // what Auto gives the promo part's bar, the finest it gives
    Recorder progress;
    const auto t0 = Clock::now();
    const SetupSimulation sim = simulateSetup(f.doc, f.setup().id, options, f.cancel, progress);
    const double seconds = secondsSince(t0);
    INFO("simulated in " << seconds << " s");
    // Before #281 the stock after the bore, threads stamped on through a surface mesh of the
    // whole stock, did not fit in the tests' 8 GB. It now takes about 30 s on a 2026 desktop
    // (RelWithDebInfo); 125 s under ASan on a CI runner.
    if (kTimed) {
        CHECK(seconds < 240.0);
    }
    REQUIRE(sim.operations.size() == 12);
    for (const auto& op : sim.operations) {
        INFO(op.name << ": " << op.error);
        CHECK(op.error.empty());
    }
    { // The thread is in the dexels kept for the milling: less there than on the profile alone.
        const OperationSimulation& thread = sim.operations[2];
        REQUIRE(thread.latheAfter);
        REQUIRE_FALSE(thread.latheAfter->threads().empty());
        const sim::Stock plain = sim::Stock::fromRevolvedProfile(thread.latheAfter->profile(),
                                                                 sim.resolution, options.triDexel);
        CHECK(thread.stockAfter.volume() < plain.volume() - 50.0);
    }
    { // Each operation says it is being simulated, and the progress never goes back.
        CHECK_FALSE(progress.backwards);
        CHECK(progress.last == 1.0);
        for (const auto& op : f.setup().operations) {
            INFO(op.name);
            CHECK(reported(progress, "Simulating '" + op.name + "'"));
        }
    }
}

TEST_CASE("a lathe simulation stops soon after it is cancelled (#281)",
          "[.][document][lathe][live][thread][simtime]") {
    ThreadThenMill f;
    SimulationOptions options;
    options.resolution = 0.05;
    // Cancelled as the operation after the thread starts: its stock as dexels, threads included,
    // is what took the time.
    Recorder progress(&f.cancel, "Simulating 'Bore'");
    std::size_t doneAfterCancel = 0;
    options.operationDone = [&](const SetupSimulation&) {
        if (progress.cancelled) {
            ++doneAfterCancel;
        }
    };
    CHECK_THROWS_AS(simulateSetup(f.doc, f.setup().id, options, f.cancel, progress),
                    OperationCancelled);
    REQUIRE(progress.cancelled);
    // It stops within the operation: that one is not finished, and nothing after it starts.
    CHECK(doneAfterCancel == 0);
    CHECK(progress.afterCancel.empty());
    if (kTimed) {
        CHECK(secondsSince(*progress.cancelled) < 10.0);
    }
}
