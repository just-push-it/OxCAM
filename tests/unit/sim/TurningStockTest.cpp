// SPDX-FileCopyrightText: OxCAM contributors
// SPDX-License-Identifier: GPL-3.0-or-later
//
// Turning against the stock that is there: exits clear of it (#385), what roughing cannot reach
// and finishing should not take (#393), and grooving from just off it (#394).

#include <ocam/geom2d/Clip.hpp>
#include <ocam/sim/Lathe.hpp>
#include <ocam/sim/Simulate.hpp>
#include <ocam/strategies/Turning.hpp>
#include <ocam/tooling/TurningHolder.hpp>

#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_string.hpp>

#include <algorithm>
#include <limits>

using namespace ocam;
using namespace ocam::sim;
using Catch::Matchers::ContainsSubstring;
using geom2d::Polyline;
using geom2d::Regions;

namespace {

Regions rect(double z0, double z1, double r0, double r1) {
    return {{Polyline::rectangle(Vec2(z0, r0), Vec2(z1, r1)), {}}};
}

tooling::Tool isoTool(const char* designation, double noseRadius) {
    tooling::Tool t = tooling::makeDefaultTool(tooling::ToolType::TurningInsert, 1);
    tooling::fitToHolder(t, tooling::makeTurningHolder(*tooling::parseDesignation(designation)));
    t.insert.noseRadius = noseRadius;
    return t;
}

tooling::Tool plainInsert(double noseRadius) {
    tooling::Tool t = tooling::makeDefaultTool(tooling::ToolType::TurningInsert, 1);
    t.insert.noseRadius = noseRadius;
    t.insert.shape = "C";
    t.insert.inscribedCircle = 12.7;
    return t;
}

tooling::Tool groovingInsert() {
    tooling::Tool t = tooling::makeDefaultTool(tooling::ToolType::GroovingInsert, 1);
    t.insert.width = 3.0;
    t.insert.noseRadius = 0.2;
    return t;
}

struct Bench {
    tooling::Tool tool;
    CancelToken cancel;
    NullProgress progress;
    strategies::Context context() {
        strategies::Feeds f;
        f.spindle = 1000.0 / 60.0;
        f.cut = 0.2 * f.spindle;
        f.plunge = 0.1 * f.spindle;
        f.lead = f.cut;
        f.partOffEnd = 0.1 * f.spindle;
        return strategies::Context{tool, f, {}, 0.002, cancel, progress};
    }
};

/// Cuts `tp` into `stock`, and the rapids that went through it on the way.
std::vector<Collision> cut(LatheStock& stock, const tooling::Tool& tool,
                           const toolpath::Toolpath& tp) {
    const auto side =
        tp.tipQuadrant == 2 ? tooling::TurningSide::Inside : tooling::TurningSide::Outside;
    std::vector<Collision> rapids;
    simulateTurning(stock, tooling::turningShape(tool, side).outline, tp, 0,
                    std::numeric_limits<std::size_t>::max(), nullptr, &rapids);
    return rapids;
}

bool warns(const toolpath::Toolpath& tp, const std::string& text) {
    return std::any_of(tp.warnings.begin(), tp.warnings.end(),
                       [&](const std::string& w) { return w.find(text) != std::string::npos; });
}

/// A shaft with a collar: Ø24 at the front, a Ø32 collar from Z-20 to Z-30, Ø22 behind it to the
/// part's back end at Z-36. The bar (Ø34) goes on to Z-60.
Regions collarShaft() {
    return geom2d::unite(geom2d::unite(rect(-20, 0, 0, 12), rect(-30, -20, 0, 16)),
                         rect(-36, -30, 0, 11));
}

/// A bush: Ø40, bored Ø22.4 to Z-14 and drilled Ø16 to Z-35.
Regions bush() {
    return geom2d::subtract(geom2d::subtract(rect(-50, 0, 0, 20), rect(-14, 1, 0, 11.2)),
                            rect(-35, 1, 0, 8));
}

} // namespace

TEST_CASE("outside turning leaves the bar behind the part up its face (#385)",
          "[sim][lathe][turning]") {
    using namespace strategies;
    const double clear = TurnCommon{}.clearance;
    SECTION("a stepped shaft, roughed and finished with an 80 degree insert") {
        const Regions part = geom2d::unite(rect(-30, 0, 0, 10), rect(-80, -30, 0, 15));
        const Regions bar = rect(-95, 1, 0, 17);
        Bench b{plainInsert(0.8)};
        LatheStock stock(bar);
        TurnRoughParams rough;
        rough.stockToLeave = 0.3;
        CHECK(cut(stock, b.tool, turnRough({part, bar}, rough, b.context())).empty());
        const auto finish = turnFinish({part, stock.profile()}, {}, b.context());
        CHECK(cut(stock, b.tool, finish).empty());
        // The lead-out goes up the bar's face to clear of it, and only then the rapid.
        const auto out =
            std::find_if(finish.moves.rbegin(), finish.moves.rend(), [](const toolpath::Move& m) {
                return m.feedClass == toolpath::FeedClass::LeadOut;
            });
        REQUIRE(out != finish.moves.rend());
        CHECK(out->end.x() >= 17.0 + clear - 1e-6);
        CHECK(out->end.z() < -80.0);
    }
    SECTION("behind a collar, finished with a 35 degree insert") {
        const Regions part = collarShaft();
        const Regions bar = rect(-60, 1, 0, 17);
        Bench rougher{isoTool("PCLNR 2525M 12", 0.8)};
        LatheStock stock(bar);
        TurnRoughParams rough;
        rough.stockToLeave = 0.3;
        CHECK(cut(stock, rougher.tool, turnRough({part, bar}, rough, rougher.context())).empty());
        Bench finisher{isoTool("SVJBR 2525M 16", 0.4)};
        CHECK(cut(stock, finisher.tool, turnFinish({part, stock.profile()}, {}, finisher.context()))
                  .empty());
    }
}

TEST_CASE("finish boring leaves along Z, inside the hole drilled past it (#385)",
          "[sim][lathe][turning]") {
    using namespace strategies;
    const Regions part = bush();
    const Regions drilled = geom2d::subtract(rect(-60, 1, 0, 21), rect(-35, 2, 0, 8));
    TurnFinishParams finish;
    finish.side = tooling::TurningSide::Inside;
    const auto check = [&](const toolpath::Toolpath& tp) {
        // Down the Ø16 hole no further than the bore's floor and the nose.
        for (const toolpath::Move& m : tp.moves) {
            CHECK(m.end.z() > -16.0);
        }
        // Out of it along Z, inside it.
        const toolpath::Move& last = tp.moves[tp.moves.size() - 2];
        CHECK(last.kind == toolpath::MoveKind::Rapid);
        CHECK(last.end.z() > 0.0);
        CHECK(last.end.x() < 8.0);
    };
    SECTION("from the drilled bar, an 80 degree insert") {
        Bench b{plainInsert(0.8)};
        LatheStock stock(drilled);
        const auto tp = turnFinish({part, drilled}, finish, b.context());
        check(tp);
        CHECK(cut(stock, b.tool, tp).empty());
    }
    SECTION("after rough boring, a finer nose") {
        Bench rougher{plainInsert(0.8)};
        LatheStock stock(drilled);
        TurnRoughParams rough;
        rough.side = tooling::TurningSide::Inside;
        rough.stockToLeave = 0.2;
        CHECK(
            cut(stock, rougher.tool, turnRough({part, drilled}, rough, rougher.context())).empty());
        Bench finisher{plainInsert(0.4)};
        const auto tp = turnFinish({part, stock.profile()}, finish, finisher.context());
        check(tp);
        CHECK(cut(stock, finisher.tool, tp).empty());
    }
}

TEST_CASE("a limited Z range runs to its back Z past where the stock left ends",
          "[sim][lathe][turning]") {
    using namespace strategies;
    // The bush's Ø16 hole is drilled already: over the whole profile a bore pass stops at the
    // bore's floor (Z-14); the user's range to Z-20 takes it down the hole to there. The bar is
    // faced, so no stock stands in front of the range.
    const Regions part = bush();
    const Regions drilled = geom2d::subtract(rect(-60, 0, 0, 21), rect(-35, 2, 0, 8));
    Bench b{plainInsert(0.4)};
    const auto deepest = [](const toolpath::Toolpath& tp) {
        double z = 0.0;
        for (const toolpath::Move& m : tp.moves) {
            if (m.kind != toolpath::MoveKind::Rapid) {
                z = std::min(z, m.end.z());
            }
        }
        return z;
    };
    const TurnZRange range{0.0, -20.0};
    SECTION("finishing") {
        TurnFinishParams finish;
        finish.side = tooling::TurningSide::Inside;
        CHECK(deepest(turnFinish({part, drilled}, finish, b.context())) > -16.0);
        finish.zRange = range;
        CHECK(deepest(turnFinish({part, drilled}, finish, b.context())) < -19.0);
    }
    SECTION("roughing's profile pass") {
        TurnRoughParams rough;
        rough.side = tooling::TurningSide::Inside;
        CHECK(deepest(turnRough({part, drilled}, rough, b.context())) > -16.0);
        rough.zRange = range;
        CHECK(deepest(turnRough({part, drilled}, rough, b.context())) < -19.0);
    }
}

TEST_CASE("roughing says what its tool cannot reach, finishing what is a roughing cut (#393)",
          "[sim][lathe][turning]") {
    using namespace strategies;
    SECTION("outside, behind a collar") {
        const Regions part = collarShaft();
        const Regions bar = rect(-60, 1, 0, 17);
        Bench rougher{isoTool("PCLNR 2525M 12", 0.8)};
        TurnRoughParams rough;
        rough.stockToLeave = 0.3;
        const auto roughed = turnRough({part, bar}, rough, rougher.context());
        REQUIRE(roughed.warnings.size() == 1);
        CHECK_THAT(roughed.warnings[0], ContainsSubstring("the tool cannot reach the stock from "
                                                          "Z-30."));
        CHECK_THAT(roughed.warnings[0], ContainsSubstring("to Z-36.000"));
        LatheStock stock(bar);
        cut(stock, rougher.tool, roughed);
        Bench finisher{isoTool("SVJBR 2525M 16", 0.4)};
        const auto finished = turnFinish({part, stock.profile()}, {}, finisher.context());
        REQUIRE(finished.warnings.size() == 1);
        CHECK_THAT(finished.warnings[0], ContainsSubstring("finishing cuts stock up to"));
        CHECK_THAT(finished.warnings[0], ContainsSubstring("to Z-36.000: rough it first"));
    }
    SECTION("inside, a recess behind a narrower bore") {
        // Ø16 bore with a Ø24 recess from Z-10 to Z-20, drilled Ø12 through.
        const Regions part = geom2d::subtract(
            geom2d::subtract(rect(-40, 0, 0, 20), rect(-41, 1, 0, 8)), rect(-20, -10, 0, 12));
        const Regions drilled = geom2d::subtract(rect(-40, 1, 0, 21), rect(-41, 2, 0, 6));
        Bench b{plainInsert(0.8)};
        TurnRoughParams rough;
        rough.side = tooling::TurningSide::Inside;
        rough.depthOfCut = 1.0;
        const auto roughed = turnRough({part, drilled}, rough, b.context());
        REQUIRE(roughed.warnings.size() == 1);
        CHECK_THAT(roughed.warnings[0], ContainsSubstring("the tool cannot reach the stock from "
                                                          "Z-10."));
    }
    SECTION("a shaft whose roughing reaches everything: no warnings") {
        const Regions part = geom2d::unite(rect(-30, 0, 0, 10), rect(-80, -30, 0, 15));
        const Regions bar = rect(-82, 1, 0, 17);
        Bench b{isoTool("PCLNR 2525M 12", 0.8)};
        TurnRoughParams rough;
        rough.stockToLeave = 0.3;
        const auto roughed = turnRough({part, bar}, rough, b.context());
        CHECK(roughed.warnings.empty());
        LatheStock stock(bar);
        cut(stock, b.tool, roughed);
        CHECK(turnFinish({part, stock.profile()}, {}, b.context()).warnings.empty());
        // From the bar itself, finishing is the roughing.
        CHECK(warns(turnFinish({part, bar}, {}, b.context()), "rough it first"));
    }
}

TEST_CASE("grooving plunges from just off the stock earlier operations left (#394)",
          "[sim][lathe][turning]") {
    using namespace strategies;
    const double clear = TurnCommon{}.clearance;
    Bench b{groovingInsert()};
    // Where each cut starts and how far from the axis.
    const auto cutStarts = [](const toolpath::Toolpath& tp) {
        std::vector<double> radii;
        Vec3 at = tp.start;
        for (const toolpath::Move& m : tp.moves) {
            if (m.feedClass == toolpath::FeedClass::Cut) {
                radii.push_back(at.x());
            }
            at = m.end;
        }
        return radii;
    };
    SECTION("outside, a Ø24.6 turned shaft from Ø40 bar") {
        // A 6 wide groove down to Ø18; the bar behind the part is still Ø40.
        const Regions part = geom2d::subtract(rect(-60, 0, 0, 12), rect(-25, -19, 9, 13));
        const Regions turned = geom2d::unite(rect(-60, 0, 0, 12.3), rect(-70, -60, 0, 20));
        const auto tp = turnGroove({part, turned}, {}, b.context());
        CHECK(tp.warnings.empty());
        const auto starts = cutStarts(tp);
        REQUIRE_FALSE(starts.empty());
        for (const double r : starts) {
            CHECK(r <= 12.3 + clear + 1e-6);
        }
        LatheStock stock(turned);
        CHECK(cut(stock, b.tool, tp).empty());
        CHECK(geom2d::totalArea(geom2d::subtract(part, stock.profile(), {1e-4})) < 1e-3);
    }
    SECTION("inside, pecking, in a bore wider than its mouth") {
        // Bored Ø20 to Z-10 and Ø28 behind (Ø19.4 and Ø27.4 so far), a groove to Ø32.
        const Regions part = geom2d::subtract(
            geom2d::subtract(geom2d::subtract(rect(-40, 0, 0, 20), rect(-10, 1, 0, 10)),
                             rect(-41, -10, 0, 14)),
            rect(-25, -19, 0, 16));
        const Regions bored = geom2d::subtract(
            geom2d::subtract(rect(-40, 0, 0, 20), rect(-10, 1, 0, 9.7)), rect(-41, -10, 0, 13.7));
        TurnGrooveParams groove;
        groove.side = tooling::TurningSide::Inside;
        groove.peck = 1.0;
        const auto tp = turnGroove({part, bored}, groove, b.context());
        const auto starts = cutStarts(tp);
        REQUIRE_FALSE(starts.empty());
        for (const double r : starts) {
            CHECK(r >= 13.7 - clear - 1e-6);
        }
        LatheStock stock(bored);
        CHECK(cut(stock, b.tool, tp).empty());
    }
}
