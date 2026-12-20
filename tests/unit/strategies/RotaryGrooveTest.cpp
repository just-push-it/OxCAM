// SPDX-FileCopyrightText: OxCAM contributors
// SPDX-License-Identifier: GPL-3.0-or-later
//
// A wrapped pocket in a groove that goes all the way round the part (#411): an O-ring or
// circlip groove. It is cut all round, in a bounded time, and can be cancelled.

#include "StrategyTestUtil.hpp"

#include <ocam/foundation/Error.hpp>
#include <ocam/foundation/Progress.hpp>
#include <ocam/strategies/MultiAxis.hpp>

#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <future>
#include <string_view>
#include <vector>

using namespace ocam;
using namespace ocam::strategies;
using namespace ocam::strategies::testing;
using toolpath::MoveKind;

namespace {

/// Closed mesh of a shaft about X (x in [x0, x1], radius R) with a groove all round it of depth
/// `depth` for x in [gx0, gx1] (square walls).
geom3d::Mesh groovedShaft(double x0, double x1, double R, double gx0, double gx1, double depth,
                          int nt = 180) {
    const std::vector<std::pair<double, double>> rings{{x0, R},          {gx0, R}, {gx0, R - depth},
                                                       {gx1, R - depth}, {gx1, R}, {x1, R}};
    geom3d::Mesh m;
    for (const auto& [x, r] : rings) {
        for (int j = 0; j < nt; ++j) {
            const double t = 2.0 * kPi * j / nt;
            m.vertices.emplace_back(x, r * std::sin(t), r * std::cos(t));
        }
    }
    const auto idx = [&](std::size_t i, int j) {
        return static_cast<std::uint32_t>(i * static_cast<std::size_t>(nt) +
                                          static_cast<std::size_t>(j % nt));
    };
    for (std::size_t i = 0; i + 1 < rings.size(); ++i) {
        for (int j = 0; j < nt; ++j) {
            m.triangles.push_back({idx(i, j), idx(i + 1, j), idx(i + 1, j + 1)});
            m.triangles.push_back({idx(i, j), idx(i + 1, j + 1), idx(i, j + 1)});
        }
    }
    for (const std::size_t i : {std::size_t{0}, rings.size() - 1}) {
        const auto c = static_cast<std::uint32_t>(m.vertices.size());
        m.vertices.emplace_back(rings[i].first, 0.0, 0.0);
        for (int j = 0; j < nt; ++j) {
            if (i == 0) {
                m.triangles.push_back({c, idx(i, j + 1), idx(i, j)});
            } else {
                m.triangles.push_back({c, idx(i, j), idx(i, j + 1)});
            }
        }
    }
    if (m.signedVolume() < 0.0) {
        for (auto& t : m.triangles) {
            std::swap(t[1], t[2]);
        }
    }
    return m;
}

struct Groove {
    double length, R, gx0, gx1, depth, stockRadius, toolDiameter;
    double stepoverRatio;
    double xMin, xMax; ///< The machined length; a stop at one of them:
    bool stopAtXMin, stopAtXMax;
};

/// Generates the groove's wrapped pocket, cancelling it after `limit`: a run that does not stop
/// fails the test rather than hanging it, and its cancellation is checked on the way.
toolpath::Toolpath pocketGroove(const Groove& g, std::chrono::seconds limit) {
    const geom3d::Mesh part = groovedShaft(0.0, g.length, g.R, g.gx0, g.gx1, g.depth);
    REQUIRE(part.signedVolume() > 0.0);
    Harness h(tooling::makeFlatEndMill(1, g.toolDiameter, 15.0, 50.0));
    h.heights = {g.stockRadius + 10.0, g.stockRadius + 5.0, 1.0};
    RotaryPocketParams p;
    p.stepDown = g.depth + 1.0;
    p.stepoverRatio = g.stepoverRatio;
    p.stopAtXMin = g.stopAtXMin;
    p.stopAtXMax = g.stopAtXMax;
    const auto t0 = std::chrono::steady_clock::now();
    auto run = std::async(std::launch::async, [&] {
        return rotaryPocket(part, g.stockRadius, g.xMin, g.xMax, p, h.context());
    });
    if (run.wait_for(limit) == std::future_status::timeout) {
        h.cancel.requestCancel();
        if (run.wait_for(std::chrono::seconds(30)) != std::future_status::ready) {
            // The clearing does not check its cancel token: the future's destructor would wait
            // for it without end. End the program instead, so the test fails.
            std::fprintf(stderr,
                         "the wrapped pocket did not finish in %lld s, nor stop within "
                         "30 s of its cancel\n",
                         static_cast<long long>(limit.count()));
            std::fflush(stderr);
            std::_Exit(EXIT_FAILURE);
        }
        FAIL("the wrapped pocket did not finish in " << limit.count() << " s");
    }
    UNSCOPED_INFO("generated in "
                  << std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count()
                  << " s");
    return run.get();
}

/// Checks the groove is cut to its floor all the way round, the tool inside its walls. (Beyond
/// the part's end, within the machined length, there is only air to cut.)
void checkCutAllRound(const toolpath::Toolpath& tp, const Groove& g) {
    const double floor = g.R - g.depth, r = g.toolDiameter / 2.0;
    std::vector<bool> around(36, false);
    for (const toolpath::Move& m : tp.moves) {
        const double rho = std::hypot(m.end.y(), m.end.z());
        if (m.kind == MoveKind::Rapid || rho > g.R - 1e-3 || m.end.x() < r ||
            m.end.x() > g.length - r) {
            continue;
        }
        // Below the shaft's surface: in the groove, the tool clear of its walls.
        CHECK(m.end.x() >= g.gx0 + r - 0.02);
        CHECK(m.end.x() <= g.gx1 - r + 0.02);
        CHECK(rho >= floor - 1e-3);
        if (rho < floor + 1e-3) {
            const double t = std::atan2(m.end.y(), m.end.z()) + kPi;
            around[static_cast<std::size_t>(std::min(35.0, std::floor(t / (2.0 * kPi) * 36.0)))] =
                true;
        }
    }
    CHECK(std::all_of(around.begin(), around.end(), [](bool b) { return b; }));
}

} // namespace

TEST_CASE("a wrapped pocket in a groove all round the part is cut all round (#411)",
          "[strategies][multiaxis][rotary][rotary_groove]") {
    SECTION("an O-ring groove 8 mm wide on a 50 mm shaft, a 6 mm end mill at 0.3 mm stepover, "
            "the stock 1 mm over the part and 20 mm past its back, stopped there") {
        // As #411's project: a straight stop across the skin of stock over the part.
        const Groove g{100.0, 25.0, 60.0, 68.0, 3.0, 26.0, 6.0, 0.05, -20.0, 100.0, true, false};
        const toolpath::Toolpath tp = pocketGroove(g, std::chrono::seconds(60));
        REQUIRE_FALSE(tp.moves.empty());
        checkCutAllRound(tp, g);
    }
    SECTION("a circlip groove 5 mm wide on a 30 mm shaft, a 4 mm end mill, stopped at the part's "
            "front") {
        const Groove g{60.0, 15.0, 20.0, 25.0, 2.0, 16.0, 4.0, 0.45, 0.0, 60.0, false, true};
        const toolpath::Toolpath tp = pocketGroove(g, std::chrono::seconds(60));
        REQUIRE_FALSE(tp.moves.empty());
        checkCutAllRound(tp, g);
    }
}

TEST_CASE("a wrapped pocket in a groove all round the part can be cancelled (#411)",
          "[strategies][multiaxis][rotary][rotary_groove]") {
    // Cancelled from its own progress report, after the first level: while it is generating.
    struct CancelOnReport final : ProgressSink {
        CancelToken* cancel = nullptr;
        int reports = 0;
        void report(double, std::string_view) override {
            ++reports;
            cancel->requestCancel();
        }
    };
    const geom3d::Mesh part = groovedShaft(0.0, 100.0, 25.0, 60.0, 68.0, 3.0);
    Harness h(tooling::makeFlatEndMill(1, 6.0, 15.0, 50.0));
    h.heights = {36.0, 31.0, 1.0};
    RotaryPocketParams p;
    p.stepDown = 4.0;
    p.stepoverRatio = 0.05;
    p.stopAtXMin = true;
    CancelOnReport progress;
    progress.cancel = &h.cancel;
    const Context ctx{h.tool, h.feeds, h.heights, 0.002, h.cancel, progress};
    try {
        (void)rotaryPocket(part, 26.0, -20.0, 100.0, p, ctx);
        FAIL("the wrapped pocket finished after its cancel (" << progress.reports
                                                              << " progress reports)");
    } catch (const Error& e) {
        CHECK(e.code() == ErrorCode::Cancelled);
    }
    CHECK(progress.reports >= 1);
    // Not cancelled, the same pocket completes (as the test above also checks).
    Harness fresh(h.tool);
    fresh.heights = h.heights;
    CHECK_FALSE(rotaryPocket(part, 26.0, -20.0, 100.0, p, fresh.context()).moves.empty());
}
