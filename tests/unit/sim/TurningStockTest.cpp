// SPDX-FileCopyrightText: OxCAM contributors
// SPDX-License-Identifier: GPL-3.0-or-later
//
// Turning against the stock that is there: exits clear of it (#385), what roughing cannot reach
// (#393), grooving from just off it (#394), and passes that run past the part's back end (#531).

#include <ocam/geom2d/Clip.hpp>
#include <ocam/sim/Lathe.hpp>
#include <ocam/sim/Simulate.hpp>
#include <ocam/strategies/Turning.hpp>
#include <ocam/tooling/TurningHolder.hpp>

#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>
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

TEST_CASE("roughing says what its tool cannot reach (#393)", "[sim][lathe][turning]") {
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
    }
}

TEST_CASE("grooving plunges from just off the stock earlier operations left (#394)",
          "[sim][lathe][turning]") {
    using namespace strategies;
    const double clear = TurnCommon{}.clearance;
    Bench b{groovingInsert()};
    // Its Stock set to Remaining stock (#449).
    const auto from = [](const Regions& part, const Regions& left) {
        TurnGeometry g{part, left};
        g.left = left;
        g.startsFromLeft = true;
        return g;
    };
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
        const auto tp = turnGroove(from(part, turned), {}, b.context());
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
        const auto tp = turnGroove(from(part, bored), groove, b.context());
        const auto starts = cutStarts(tp);
        REQUIRE_FALSE(starts.empty());
        for (const double r : starts) {
            CHECK(r >= 13.7 - clear - 1e-6);
        }
        LatheStock stock(bored);
        CHECK(cut(stock, b.tool, tp).empty());
    }
}

TEST_CASE("roughing past the back end makes the same passes longer (#531)",
          "[sim][lathe][turning]") {
    using namespace strategies;
    using tooling::TurningSide;
    constexpr double kPast = 4.0;
    constexpr double kBack = -40.0;
    // Bushes from Ø65 bar that goes on to Z-60: Ø60 with a Ø32 bore, plain or chamfered 1.5 at its
    // back end, or stepped down to Ø50 at the front; and a cup bored to Z-30.
    const Regions plain = rect(kBack, 0, 16, 30);
    const Regions chamfered{
        {Polyline::fromPoints({Vec2(kBack, 17.5), Vec2(kBack + 1.5, 16), Vec2(0, 16), Vec2(0, 30),
                               Vec2(kBack + 1.5, 30), Vec2(kBack, 28.5)},
                              true),
         {}}};
    const Regions stepped = geom2d::unite(rect(-15, 0, 16, 25), rect(kBack, -15, 16, 30));
    const Regions cup = geom2d::subtract(rect(kBack, 0, 0, 30), rect(-30, 1, 0, 16));
    const Regions bar = rect(-60, 0, 0, 32.5);
    const Regions drilled = geom2d::subtract(bar, rect(-50, 1, 0, 13));
    const Regions drilledCup = geom2d::subtract(bar, rect(-30, 1, 0, 13));

    struct Case {
        const char* name;
        const Regions& part;
        const Regions& stock;
        TurningSide side;
    };
    const std::vector<Case> cases{
        {"plain, outside, before drilling", plain, bar, TurningSide::Outside},
        {"plain, outside, drilled", plain, drilled, TurningSide::Outside},
        {"plain, inside", plain, drilled, TurningSide::Inside},
        {"chamfered, outside", chamfered, bar, TurningSide::Outside},
        {"chamfered, inside", chamfered, drilled, TurningSide::Inside},
        {"stepped, outside", stepped, bar, TurningSide::Outside},
        {"cup, outside", cup, bar, TurningSide::Outside},
        {"cup, inside", cup, drilledCup, TurningSide::Inside},
    };
    Bench b{plainInsert(0.8)};
    for (const Case& c : cases) {
        for (const double leave : {0.0, 0.3}) {
            for (const bool profilePass : {false, true}) {
                for (const bool across : {false, true}) {
                    if (across && profilePass) {
                        continue; // its rapid to the profile pass is not what this test is about
                    }
                    INFO(c.name << ", stock to leave " << leave << ", profile pass " << profilePass
                                << ", across " << across);
                    TurnRoughParams rough;
                    rough.side = c.side;
                    rough.stockToLeave = leave;
                    rough.profilePass = profilePass;
                    rough.across = across;
                    const auto atEnd = turnRough({c.part, c.stock}, rough, b.context());
                    rough.backLimit = kPast;
                    const auto past = turnRough({c.part, c.stock}, rough, b.context());

                    LatheStock stock(c.stock);
                    CHECK(cut(stock, b.tool, past).empty());
                    CHECK(geom2d::totalArea(geom2d::subtract(c.part, stock.profile(), {1e-4})) <
                          1e-2);
                    CHECK(past.warnings == atEnd.warnings);
                    // A cup's bore ends at its floor; every other cut goes the 4 mm further.
                    const bool blind = &c.part == &cup && c.side == TurningSide::Inside;
                    if (blind) {
                        CHECK(past.moves.size() == atEnd.moves.size());
                    }
                    double deepest = 0.0;
                    for (const toolpath::Move& m : past.moves) {
                        deepest = std::min(deepest, m.end.z());
                    }
                    CHECK((blind ? deepest > -30.0 - 1e-6 : deepest < kBack - kPast + 1e-6));
                    if (across || profilePass) {
                        continue;
                    }
                    // Along Z: the same moves; those that ended at the back end, 4 mm further on.
                    REQUIRE(past.moves.size() == atEnd.moves.size());
                    for (std::size_t i = 0; i < past.moves.size(); ++i) {
                        const Vec3 was = atEnd.moves[i].end;
                        const bool longer = !blind && was.z() < kBack + rough.retract + 1e-6;
                        CHECK(
                            (past.moves[i].end - (was - Vec3(0, 0, longer ? kPast : 0.0))).norm() <
                            1e-6);
                    }
                }
            }
        }
    }
}

TEST_CASE("a finish's spring pass repeats its moves (#607)", "[sim][lathe][turning]") {
    using namespace strategies;
    const std::string where = GENERATE("outside", "in a bore", "in a blind bore");
    const bool inControl = GENERATE(false, true);
    const bool away = GENERATE(false, true);
    const bool limited = GENERATE(false, true);
    if (away && where == "in a blind bore") {
        return;
    }
    INFO(where << (inControl ? ", in control" : ", in computer") << (away ? ", away" : "")
               << (limited ? ", between limits" : ""));
    const bool outside = where == "outside";
    // A shoulder each, and a dip that a limit makes two passes of.
    Regions part, bar;
    if (outside) {
        part = {{Polyline::fromPoints({{-60, 0},
                                       {0, 0},
                                       {0, 15},
                                       {-10, 15},
                                       {-20, 12},
                                       {-30, 15},
                                       {-40, 15},
                                       {-40, 20},
                                       {-60, 20}},
                                      true),
                 {}}};
        bar = rect(-60, 0, 0, 21);
    } else {
        part = {{Polyline::fromPoints({{-60, 30},
                                       {-60, 20},
                                       {-40, 20},
                                       {-40, 25},
                                       {-30, 25},
                                       {-20, 28},
                                       {-10, 25},
                                       {0, 25},
                                       {0, 30}},
                                      true),
                 {}}};
        bar = rect(-60, 0, 19, 30);
        if (where == "in a blind bore") {
            part = geom2d::unite(part, rect(-60, -50, 0, 30), {1e-3});
            bar = geom2d::unite(bar, rect(-60, -49, 0, 30), {1e-3});
        }
    }
    Bench b{isoTool("SVJBR2525M16", 0.4)};
    if (!outside) {
        b.tool = isoTool("A20S-SVUBR11", 0.4);
    }
    if (away) {
        b.tool.insert.hand = "L";
    }
    // Roughed: 0.5 mm is left on.
    bar = geom2d::intersect(bar, geom2d::offset(part, 0.5, {1e-3}));
    TurnFinishParams p;
    p.side = outside ? tooling::TurningSide::Outside : tooling::TurningSide::Inside;
    p.inControl = inControl;
    p.awayFromChuck = away;
    if (limited) {
        (outside ? p.limits.inner : p.limits.outer) = outside ? 14.0 : 26.0;
    }
    LatheStock stock(bar);
    const TurnGeometry g{part, stock.profile()};
    const auto once = turnFinish(g, p, b.context());
    p.springPass = true;
    const auto twice = turnFinish(g, p, b.context());
    REQUIRE(once.moves.size() > 5);

    const auto feeds = [](const toolpath::Toolpath& tp) {
        std::vector<std::pair<Vec3, const toolpath::Move*>> out; // from where, and the move
        Vec3 at = tp.start;
        for (const toolpath::Move& m : tp.moves) {
            if (m.kind != toolpath::MoveKind::Rapid) {
                out.emplace_back(at, &m);
            }
            at = m.end;
        }
        return out;
    };
    const auto first = feeds(once), both = feeds(twice);
    REQUIRE(both.size() == 2 * first.size());
    for (std::size_t i = 0; i < both.size(); ++i) {
        const auto& [from, move] = both[i];
        const auto& [from1, move1] = first[i % first.size()];
        CHECK(from == from1);
        CHECK(move->end == move1->end);
        CHECK(move->feedClass == move1->feedClass);
        CHECK(move->feedRate == move1->feedRate);
        CHECK(move->endsCompensation == move1->endsCompensation);
    }
    CHECK(twice.compensation == once.compensation);
    CHECK(twice.warnings == once.warnings);
    CHECK(twice.moves.back().end == once.moves.back().end);
    // The spring pass's own rapids meet nothing: all but the way in and the way home.
    for (const Collision& met : cut(stock, b.tool, twice)) {
        CHECK((met.lastMove < once.moves.size() - 1 || met.firstMove == twice.moves.size() - 1));
    }
}

TEST_CASE("a spring pass goes by the start point where stock is in the way (#607)",
          "[sim][lathe][turning]") {
    using namespace strategies;
    const bool inControl = GENERATE(false, true);
    // It ends on the larger diameter and leaves over the disc that is still in front of the part.
    // The Clearance is lower: straight back to it goes through the disc.
    const Regions part = geom2d::unite(rect(-60, 0, 0, 15), rect(-60, -20, 0, 17.2), {1e-3});
    const Regions rough = geom2d::unite(rect(-60, 0, 0, 15.3), rect(-60, -20, 0, 17.5), {1e-3});
    const Regions disc = geom2d::unite(rect(-1, 6, 0, 8), rect(5, 6, 0, 18.1), {1e-3});
    const Regions bar =
        geom2d::unite(geom2d::unite(rough, disc, {1e-3}), rect(-60, -50, 0, 30), {1e-3});
    Bench b{isoTool("SVJBR2525M16", 0.4)};
    TurnFinishParams p;
    p.inControl = inControl;
    p.zRange.emplace();
    p.zRange->back = -25.0;
    p.common.clearanceFrom = TurnFrom::Value;
    p.common.clearance = 16.5;
    LatheStock stock(bar);
    const TurnGeometry g{part, stock.profile()};
    const auto once = turnFinish(g, p, b.context());
    p.springPass = true;
    const auto twice = turnFinish(g, p, b.context());
    CHECK(cut(stock, b.tool, once).empty());
    REQUIRE(twice.moves.size() == 2 * once.moves.size());
    const std::size_t home = once.moves.size() - 1;
    CHECK(twice.moves[home].kind == toolpath::MoveKind::Rapid);
    CHECK(twice.moves[home].end == twice.start);
    LatheStock again(bar);
    CHECK(cut(again, b.tool, twice).empty());
    auto direct = twice;
    direct.moves.erase(direct.moves.begin() + static_cast<std::ptrdiff_t>(home));
    LatheStock through(bar);
    CHECK_FALSE(cut(through, b.tool, direct).empty());
}

TEST_CASE("a spring pass in a bore whose front is not faced goes straight back in (#607)",
          "[sim][lathe][turning]") {
    using namespace strategies;
    const bool inControl = GENERATE(false, true);
    // 3 mm of bar in front of the part, and the Feed 1 mm: the finish starts inside it.
    const Regions part = rect(-40, 0, 20, 30);
    const Regions bar = rect(-40, 3, 18, 30);
    Bench b{isoTool("A20S-SVUBR11", 0.4)};
    TurnFinishParams p;
    p.side = tooling::TurningSide::Inside;
    p.inControl = inControl;
    LatheStock stock(bar);
    const TurnGeometry g{part, stock.profile()};
    const auto once = turnFinish(g, p, b.context());
    p.springPass = true;
    const auto twice = turnFinish(g, p, b.context());
    // Less the first pass's way to the start point: that front is cut by then.
    const std::size_t back = once.moves.size() - 1;
    REQUIRE(twice.moves.size() == back + once.moves.size());
    CHECK(twice.moves[back].end == twice.moves.front().end);
    // The first way in goes through that stock, as with one pass. From there to the end the rapids
    // meet nothing that a single finish does not: each contact is one of its own, in either pass.
    const auto one = cut(stock, b.tool, once);
    LatheStock again(bar);
    const auto two = cut(again, b.tool, twice);
    REQUIRE_FALSE(one.empty());
    CHECK(one[0].firstMove == 0);
    for (const Collision& met : two) {
        CHECK(std::any_of(one.begin(), one.end(), [&](const Collision& own) {
            return met.firstMove == own.firstMove ||
                   (own.firstMove > 1 && met.firstMove == own.firstMove + back);
        }));
    }
}
