// SPDX-FileCopyrightText: OxCAM contributors
// SPDX-License-Identifier: GPL-3.0-or-later
//
// What the simulation of a lathe setup reports: its rapid collisions (#389) and its comparison
// with the part (#391), on the projects of the 0.5 release testing.

#include "DocumentProbe.hpp"
#include "TestProject.hpp"

#include <ocam/document/Document.hpp>
#include <ocam/document/Simulate.hpp>
#include <ocam/sim/Compare.hpp>

#include <catch2/catch_test_macros.hpp>
#include <fmt/format.h>

#include <algorithm>
#include <filesystem>
#include <iterator>
#include <set>
#include <string>

using namespace ocam;
using namespace ocam::document;

namespace {

/// A project with the operations named turned off.
Document project(const std::filesystem::path& file, const std::set<std::string>& off = {}) {
    Document doc = Document::open(file);
    if (!off.empty()) {
        ::ocam::test::edit(doc).modify("off", [&](Project& p) {
            for (auto& op : p.setups.front().operations) {
                if (off.count(op.name) > 0) {
                    op.enabled = false;
                }
            }
        });
    }
    return doc;
}

/// A project of the 0.5 release testing (tests/fixtures/lathe-0.5).
std::filesystem::path testShot(const char* name) {
    return std::filesystem::path(OCAM_SOURCE_DIR) / "tests/fixtures/lathe-0.5" / name;
}

SetupSimulation simulate(const Document& doc, double resolution = 0.2) {
    CancelToken cancel;
    NullProgress progress;
    SimulationOptions options;
    options.resolution = resolution;
    return simulateSetup(doc, doc.project().setups.front().id, options, cancel, progress);
}

const OperationSimulation& named(const SetupSimulation& sim, const std::string& name) {
    const auto it = std::find_if(sim.operations.begin(), sim.operations.end(),
                                 [&](const OperationSimulation& os) { return os.name == name; });
    REQUIRE(it != sim.operations.end());
    REQUIRE(it->error.empty());
    return *it;
}

std::vector<sim::Collision> rapids(const OperationSimulation& os) {
    std::vector<sim::Collision> out;
    std::copy_if(os.collisions.begin(), os.collisions.end(), std::back_inserter(out),
                 [](const sim::Collision& c) { return c.kind == sim::CollisionKind::Rapid; });
    return out;
}

std::string describe(const SetupSimulation& sim) {
    std::string out;
    for (const auto& os : sim.operations) {
        out += fmt::format("{}:", os.name);
        for (const auto& c : os.collisions) {
            out += fmt::format(" [{} {}..{} {:.3f}]", static_cast<int>(c.kind), c.firstMove,
                               c.lastMove, c.depth);
        }
        out += "\n";
    }
    if (sim.comparison) {
        const sim::Comparison& c = *sim.comparison;
        out += fmt::format("excess {:.1f} (max {:.3f}), gouge {:.1f} (max {:.3f})\n",
                           c.excessVolume, c.maxExcess, c.gougeVolume, c.maxGouge);
    }
    return out;
}

} // namespace

TEST_CASE("a threading pass's retract out of its groove is no rapid collision (#389)",
          "[document][lathe][simulation]") {
    SECTION("the adapter: an M36x2 thread outside, an M24x1.5 inside") {
        const SetupSimulation sim = simulate(project(
            testShot("adapter_full.ocam"), {"Face holes", "Cross hole", "Hex", "Part off"}));
        INFO(describe(sim));
        CHECK(named(sim, "Thread M36x2").collisions.empty());
        // The ID thread ends at z -13, 1 mm short of the step face from the bore to the drilled
        // hole (z -14), and its 60 degree insert's flank reaches past that face below r 9.8.
        // Every rapid back along Z (moves 4, 8, ... 28) starts with that flank 0.16 mm into the
        // face, near the hole: real, the passes only cut a helical ramp into it.
        const auto threadId = rapids(named(sim, "Thread M24x1.5 ID"));
        CHECK(threadId.size() == 7);
        for (const auto& c : threadId) {
            CHECK(named(sim, "Thread M24x1.5 ID").toolpath.moves[c.firstMove - 1].pitch == 0.0);
        }
        for (const auto& c : threadId) {
            CHECK(c.depth > 0.1);
            CHECK(c.depth < 0.3);
        }
        // Generating it says so (#493); the outside thread has room.
        const auto warns = [&](const std::string& name) {
            const auto& w = named(sim, name).toolpath.warnings;
            return std::ranges::any_of(w, [](const std::string& s) {
                return s.find("the insert's side runs") != std::string::npos &&
                       s.find("Z-14.0") != std::string::npos;
            });
        };
        CHECK(warns("Thread M24x1.5 ID"));
        CHECK_FALSE(warns("Thread M36x2"));
        // The finishing passes leave by what they have cut (#385): no rapid collision.
        CHECK(rapids(named(sim, "Finish ID")).empty());
        CHECK(rapids(named(sim, "Finish OD")).empty());
    }
    SECTION("a bushing: inside, left-hand, two starts and tapered") {
        const SetupSimulation sim =
            simulate(project(std::filesystem::path(OCAM_FIXTURE_DIR) / "threads_project.ocam"));
        INFO(describe(sim));
        CHECK(named(sim, "Inside").collisions.empty());
        CHECK(named(sim, "Two starts").collisions.empty());
        CHECK(named(sim, "Tapered").collisions.empty());
        // The left-hand thread runs up behind it in the bar, with no relief groove: its rapids in
        // to each pass go through material, and stay collisions. Its retracts do not.
        for (const char* name : {"Inside", "Two starts", "Tapered", "Left hand"}) {
            for (const std::string& w : named(sim, name).toolpath.warnings) {
                CHECK(w.find("the insert's side runs") == std::string::npos);
            }
        }
        const OperationSimulation left = named(sim, "Left hand");
        REQUIRE_FALSE(left.collisions.empty());
        for (const sim::Collision& c : left.collisions) {
            CHECK(c.kind == sim::CollisionKind::Rapid);
            REQUIRE(c.lastMove + 1 < left.toolpath.moves.size());
            CHECK(left.toolpath.moves[c.lastMove + 1].pitch > 0.0);
            CHECK(c.depth > 0.0);
        }
    }
}

TEST_CASE("a lathe's bar behind the part is not stock left on it (#391)",
          "[document][lathe][simulation]") {
    SECTION("the adapter, turned, bar left in the chuck") {
        const SetupSimulation sim = simulate(project(
            testShot("adapter_full.ocam"), {"Face holes", "Cross hole", "Hex", "Part off"}));
        INFO(describe(sim));
        REQUIRE(sim.comparison);
        // The bar behind the part's back end was 45.6 mm of it.
        CHECK(sim.comparison->maxExcess < 5.0);
    }
    SECTION("the adapter, parted off") {
        const SetupSimulation sim =
            simulate(project(testShot("adapter_full.ocam"), {"Face holes", "Cross hole", "Hex"}));
        INFO(describe(sim));
        REQUIRE(sim.comparison);
        CHECK(sim.comparison->maxExcess < 5.0);
    }
    SECTION("a lug: the bar behind the part, and the stock left on it") {
        const SetupSimulation sim = simulate(project(testShot("lug.ocam")));
        INFO(describe(sim));
        REQUIRE(sim.comparison);
        // 39.7 mm and 155,000 mm3 with the bar. What is left is on the part, most of it round the
        // lug, which turning cannot take.
        CHECK(sim.comparison->maxExcess < 2.0);
        CHECK(sim.comparison->excessVolume < 50000.0);
        CHECK(sim.comparison->excessVolume > 1000.0);
        // Without the finish, what the roughing leaves on the part shows as well.
        const SetupSimulation rough = simulate(project(testShot("lug.ocam"), {"Finish"}));
        INFO(describe(rough));
        REQUIRE(rough.comparison);
        CHECK(rough.comparison->excessVolume > sim.comparison->excessVolume + 100.0);
        CHECK(rough.comparison->maxExcess < 2.0);
    }
}

TEST_CASE("milling on a lathe: no ray of the stock lost along a thread's groove (#391)",
          "[document][lathe][simulation][live]") {
    // The polar hex mills: the comparison goes on the dexels, the thread cut into them by its
    // mesh. Rays along the groove's floor beside the M36 thread came out empty: a gouge the
    // length of the part (73.9 mm).
    const SetupSimulation sim =
        simulate(project(testShot("adapter_full.ocam"), {"Cross hole", "Part off"}));
    INFO(describe(sim));
    REQUIRE(sim.milledFrom);
    REQUIRE(sim.comparison);
    REQUIRE(sim.partReference);
    const sim::DexelGrid& g = sim.finalStock().grid(2);
    std::size_t emptied = 0;
    for (int j = 0; j < g.nv(); ++j) {
        for (int i = 0; i < g.nu(); ++i) {
            const std::size_t idx = static_cast<std::size_t>(j) * static_cast<std::size_t>(g.nu()) +
                                    static_cast<std::size_t>(i);
            if (g.ray(i, j).empty() && sim::totalLength(sim.partReference->eroded[idx]) > 50.0) {
                ++emptied;
            }
        }
    }
    CHECK(emptied == 0);
    CHECK(sim.comparison->maxGouge < 20.0);
    // The bar behind the part: 66 mm of stock left along a ray. Without it, the cross hole not
    // drilled yet: 21 mm along the rays across it, 4 mm from its wall (#431).
    CHECK(sim.comparison->maxExcess < 5.0);
}
