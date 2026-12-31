// SPDX-FileCopyrightText: OxCAM contributors
// SPDX-License-Identifier: GPL-3.0-or-later
//
// Turning against the stock that is there: exits clear of it (#385), what roughing cannot reach
// (#393), grooving from just off it (#394), and passes that run past the part's back end (#531).

#include <ocam/geom2d/Clip.hpp>
#include <ocam/sim/Lathe.hpp>
#include <ocam/sim/Simulate.hpp>
#include <ocam/strategies/Turning.hpp>
#include <ocam/tooling/Profile.hpp>
#include <ocam/tooling/TurningHolder.hpp>
#include <ocam/toolpath/Compensation.hpp>

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>
#include <catch2/matchers/catch_matchers_string.hpp>

#include <algorithm>
#include <cmath>
#include <limits>
#include <optional>
#include <string>
#include <utility>
#include <vector>

using namespace ocam;
using namespace ocam::sim;
using Catch::Approx;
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
    // As document::latheCutter places it.
    auto insert = tooling::turningShape(tool, tooling::turningSideOf(tp.tipQuadrant)).outline;
    if (tooling::turningAwayFromChuck(tp.tipQuadrant)) {
        insert = tooling::mirroredInZ(insert);
    }
    std::vector<Collision> rapids;
    simulateTurning(stock, insert, tp, 0, std::numeric_limits<std::size_t>::max(), nullptr,
                    &rapids);
    return rapids;
}

/// The path the tool's tip runs: `tp`, or what the control makes of it in control.
toolpath::Toolpath tipPath(const toolpath::Toolpath& tp, const tooling::Tool& tool) {
    return toolpath::noseByControl(tp, tooling::turningShape(tool).noseRadius);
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

/// The last cut of a pass, as (Z, radius).
std::vector<Vec2> lastCut(const toolpath::Toolpath& tp) {
    std::vector<Vec2> pass;
    Vec3 from = tp.start;
    bool cutting = false;
    for (const toolpath::Move& m : tp.moves) {
        const bool cuts = m.feedClass == toolpath::FeedClass::Cut;
        if (cuts && !cutting) {
            pass = {Vec2(from.z(), from.x())};
        }
        if (cuts) {
            pass.emplace_back(m.end.z(), m.end.x());
        }
        cutting = cuts;
        from = m.end;
    }
    return pass;
}

/// Where a bore's `pass` puts the centre of the nose, point for point: in control, as G41 does.
std::vector<Vec2> noseCentres(const std::vector<Vec2>& pass, double nose, bool inControl) {
    std::vector<Vec2> centre;
    if (!inControl) {
        for (const Vec2& q : pass) {
            centre.emplace_back(q.x() + nose, q.y() - nose);
        }
        return centre;
    }
    const auto square = [&](std::size_t k) {
        const Vec2 along = (pass[k + 1] - pass[k]).normalized();
        return Vec2(-along.y(), along.x());
    };
    centre.push_back(pass[0] + nose * square(0));
    for (std::size_t k = 1; k + 1 < pass.size(); ++k) {
        const Vec2 u = square(k - 1), v = square(k);
        centre.push_back(pass[k] + nose * (u + v) / (1.0 + u.dot(v)));
    }
    centre.push_back(pass.back() + nose * square(pass.size() - 2));
    return centre;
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
        rough.stockToLeaveX = 0.6;
        rough.stockToLeaveZ = 0.3;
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
        rough.stockToLeaveX = 0.6;
        rough.stockToLeaveZ = 0.3;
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
        rough.stockToLeaveX = 0.4;
        rough.stockToLeaveZ = 0.2;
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
        rough.stockToLeaveX = 0.6;
        rough.stockToLeaveZ = 0.3;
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
        rough.stockToLeaveX = 0.6;
        rough.stockToLeaveZ = 0.3;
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
                    rough.stockToLeaveX = 2.0 * leave;
                    rough.stockToLeaveZ = leave;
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

TEST_CASE("turning In control finishes a back chamfer the stock ends with (#621)",
          "[sim][lathe][turning][noseComp]") {
    using namespace strategies;
    using tooling::TurningSide;
    const bool inside = GENERATE(false, true);
    const bool away = GENERATE(false, true);
    const double nose = GENERATE(0.4, 0.8, 1.6);
    const double lead = GENERATE(0.5, 1.0, 2.0); // the lead-out, shorter or longer than the nose
    const double behind = GENERATE(0.0, 0.3);    // the part, of the bar
    INFO((inside ? "bore" : "outside") << (away ? ", away" : "") << ", nose " << nose
                                       << ", lead-out " << lead << ", bar " << behind);
    // Ø40, 30 long, 1 mm of chamfer at the back end and 0.4 mm of stock all along.
    const double way = inside ? -1.0 : 1.0;
    const double far = inside ? 40.0 : 0.0;
    const auto solid = [&](double stock, double back) {
        std::vector<Vec2> points{{back, far},
                                 {0, far},
                                 {0, 20 + way * stock},
                                 {-29, 20 + way * stock},
                                 {-30, 20 + way * (stock - 1)}};
        if (back < -30) {
            points.emplace_back(back, points.back().y());
        }
        Polyline outer = Polyline::fromPoints(points, true);
        if (!outer.isCounterClockwise()) {
            outer.reverse();
        }
        return Regions{{away ? tooling::mirroredInZ(outer) : outer, {}}};
    };
    const Regions part = solid(0.0, -30.0);
    const Regions bar = solid(0.4, -30.0 - behind);
    Bench b{plainInsert(nose)};
    b.tool.insert.shape = "V";
    TurnFinishParams p;
    p.side = inside ? TurningSide::Inside : TurningSide::Outside;
    p.awayFromChuck = away;
    p.inControl = true;
    p.backLimit = 4.0;
    p.common.feed = lead;
    p.common.clearance = lead + 1.0;
    LatheStock stock(bar);
    cut(stock, b.tool, tipPath(turnFinish({part, bar}, p, b.context()), b.tool));
    const Regions rear = away ? rect(28, 30, 0, 60) : rect(-30, -28, 0, 60);
    const Regions left = geom2d::subtract(geom2d::intersect(stock.profile(), rear, {1e-4}),
                                          geom2d::offset(part, 0.005, {1e-4}), {1e-4});
    CHECK(geom2d::totalArea(left) < 1e-4);
    CHECK(geom2d::totalArea(geom2d::subtract(part, stock.profile(), {1e-4})) < 1e-2);
}

TEST_CASE("finishing past the back end goes straight on behind the part (#621)",
          "[sim][lathe][turning]") {
    using namespace strategies;
    using tooling::TurningSide;
    constexpr double kBack = -30.0;
    constexpr double kPast = 5.0;
    const bool inside = GENERATE(false, true);
    const double chamfer = GENERATE(0.0, 1.5); // at the back end
    const bool range = GENERATE(false, true);  // a Z back behind the part instead of Past back end
    const bool away = GENERATE(false, true);
    const char* insert = GENERATE("C", "V");
    // Ø40 outside or an Ø100 bore, 60 mm of bar with 1 mm on the radius to take off.
    const double way = inside ? -1.0 : 1.0;
    const double far = inside ? 70.0 : 0.0;
    const double radius = inside ? 50.0 : 20.0;
    const double atBack = radius - way * chamfer;
    std::vector<Vec2> outline{Vec2(kBack, far), Vec2(0, far), Vec2(0, radius)};
    if (chamfer > 0.0) {
        outline.emplace_back(kBack + chamfer, radius);
    }
    outline.emplace_back(kBack, atBack);
    TurnGeometry g;
    g.part = {{Polyline::fromPoints(outline, true), {}}};
    if (!g.part[0].outer.isCounterClockwise()) {
        std::reverse(outline.begin(), outline.end());
        g.part = {{Polyline::fromPoints(outline, true), {}}};
    }
    g.stock = inside ? rect(-60, 0, 49, 70) : rect(-60, 0, 0, 21);
    if (away) {
        for (Regions* r : {&g.part, &g.stock}) {
            (*r)[0].outer = tooling::mirroredInZ((*r)[0].outer);
        }
    }
    const double sign = away ? -1.0 : 1.0;
    INFO((inside ? "bore" : "outside")
         << ", chamfer " << chamfer << (range ? ", Z back" : ", Past back end")
         << (away ? ", away" : "") << ", insert " << insert);
    Bench b{plainInsert(0.4)};
    b.tool.insert.shape = insert;

    // Behind the part the tip stays on the back end's own radius, all the way to the new end. The V
    // follows the chamfer: it goes on down it until the nose is clear of the rear edge.
    const bool follows = chamfer > 0.0 && std::string(insert) == "V";
    const double down = follows ? 0.4 * (1.0 - std::cos(degToRad(45.0))) : 0.0;
    const auto check = [&](const toolpath::Toolpath& tp, bool finished, bool inControl) {
        double end = 0.0, deepest = 1e9;
        for (const toolpath::Move& m : tipPath(tp, b.tool).moves) {
            const double z = sign * m.end.z();
            if (m.feedClass != toolpath::FeedClass::Cut) {
                continue;
            }
            end = std::min(end, z);
            if (z < kBack) {
                deepest = std::min(deepest, way * (m.end.x() - atBack));
            }
        }
        // In control the insert stops there, otherwise its nose's center does (radius 0.4).
        CHECK(end < kBack - kPast + 1e-3);
        CHECK(end > kBack - kPast - (inControl ? 0.0 : 0.4) - 1e-3);
        CHECK(deepest > -down - 2e-3);
        CHECK((!finished || !follows || deepest < -down + 2e-3));
        LatheStock stock(g.stock);
        const std::vector<Collision> rapids = cut(stock, b.tool, tipPath(tp, b.tool));
        CHECK(rapids.empty());
        CHECK(geom2d::totalArea(geom2d::subtract(g.part, stock.profile(), {1e-4})) < 1e-2);
        if (finished && (follows || chamfer == 0.0)) { // nor is anything left on, up to the edge
            const Regions rear = away ? rect(28, 30, 0, 70) : rect(-30, -28, 0, 70);
            const Regions left = geom2d::subtract(geom2d::intersect(stock.profile(), rear, {1e-4}),
                                                  geom2d::offset(g.part, 0.005, {1e-4}), {1e-4});
            CHECK(geom2d::totalArea(left) < 1e-4);
        }
    };
    const auto past = [&](auto& p) {
        p.side = inside ? TurningSide::Inside : TurningSide::Outside;
        p.awayFromChuck = away;
        if (range) {
            p.zRange.emplace();
            (away ? p.zRange->front : p.zRange->back) = sign * (kBack - kPast);
        } else {
            p.backLimit = kPast;
        }
    };
    for (const bool inControl : {false, true}) {
        INFO("in control " << inControl);
        TurnFinishParams finish;
        finish.inControl = inControl;
        past(finish);
        check(turnFinish(g, finish, b.context()), true, inControl);
    }
    TurnRoughParams rough;
    rough.profilePass = true;
    past(rough);
    check(turnRough(g, rough, b.context()), false, false);
}

TEST_CASE("a finish In control ends where it should on a part with a pointed end (#636)",
          "[sim][lathe][turning][noseComp]") {
    using namespace strategies;
    // A taper down to a point on the center, 0.25 mm per side left on it and bar behind it. Whether
    // the roundings hit depends on the numbers, so many of them.
    const double nose = GENERATE(0.4, 0.8, 1.2, 1.6);
    const bool away = GENERATE(false, true);
    double past = 0.0, gone = 0.0;
    for (const double degrees : {1.0, 2.0, 3.0, 5.0, 8.0, 10.0, 15.0, 20.0, 30.0, 45.0}) {
        for (const double length : {5.0, 10.0, 20.0, 30.0}) {
            for (const double backLimit : {0.5, 1.5, 2.0}) {
                const double front = length * std::tan(degToRad(degrees));
                const double sign = away ? -1.0 : 1.0;
                const auto region = [&](std::vector<Vec2> points) {
                    for (Vec2& q : points) {
                        q.x() *= sign;
                    }
                    if (away) {
                        std::reverse(points.begin(), points.end());
                    }
                    return Regions{{Polyline::fromPoints(points, true), {}}};
                };
                const Regions part =
                    region({{-30, 0}, {0, 0}, {0, front}, {-30 + length - 1e-3, front}});
                const Regions bar =
                    region({{-31, 0}, {0, 0}, {0, front + 0.25}, {-31, front + 0.25}});
                Bench b{plainInsert(nose)};
                b.tool.insert.shape = "V";
                TurnFinishParams finish;
                finish.inControl = true;
                finish.awayFromChuck = away;
                finish.backLimit = backLimit;
                finish.common.feed = 0.5;
                const toolpath::Toolpath tip =
                    tipPath(turnFinish({part, bar}, finish, b.context()), b.tool);
                for (const auto& m : tip.moves) {
                    if (m.feedClass == toolpath::FeedClass::Cut) {
                        past = std::max(past, -30.0 - backLimit - sign * m.end.z());
                    }
                }
                LatheStock stock(bar);
                cut(stock, b.tool, tip);
                // Clear of the front, where a short lead-in rounds the edge.
                const Regions back = away ? rect(25, 31, 0, 40) : rect(-31, -25, 0, 40);
                gone = std::max(
                    gone, geom2d::totalArea(geom2d::intersect(
                              geom2d::subtract(part, stock.profile(), {1e-4}), back, {1e-4})));
            }
        }
    }
    CHECK(past < 1e-3);
    CHECK(gone < 2e-3);
}

TEST_CASE("a finish feeds along a blind bore's bottom to the center (#633)",
          "[sim][lathe][turning]") {
    using namespace strategies;
    // Ø40, 30 mm deep, with 0.25 mm per side left on the wall and `left` on the bottom.
    const double left = GENERATE(0.0, 0.02, 0.05, 0.1);
    const double nose = GENERATE(0.4, 1.2);
    const double corner = GENERATE(0.0, 3.0);
    const bool away = GENERATE(false, true);
    const bool inControl = GENERATE(false, true);
    INFO("left " << left << ", nose " << nose << ", corner " << corner << (away ? ", away" : "")
                 << ", in control " << inControl);
    const auto region = [&](std::vector<Vec2> points) {
        if (away) {
            for (Vec2& q : points) {
                q.x() = -q.x();
            }
        }
        Polyline line = Polyline::fromPoints(points, true);
        if (!line.isCounterClockwise()) {
            std::reverse(points.begin(), points.end());
            line = Polyline::fromPoints(points, true);
        }
        return Regions{{line, {}}};
    };
    // The bore from the axis out, its bottom `bottom` off the part's and its wall `wall`.
    const auto bored = [&](double bottom, double wall) {
        std::vector<Vec2> points{{-50, 0}, {-30 + bottom, 0}};
        for (int k = 0; k <= 12; ++k) {
            const double t = k * std::numbers::pi / 24.0;
            points.emplace_back(-30 + bottom + corner * (1.0 - std::cos(t)),
                                20 - wall - corner * (1.0 - std::sin(t)));
            if (corner == 0.0) {
                break;
            }
        }
        points.insert(points.end(), {{0, 20 - wall}, {0, 30}, {-50, 30}});
        return region(points);
    };
    const Regions part = bored(0.0, 0.0);
    const Regions bar = bored(left, 0.25);
    Bench b{isoTool("A20S-SDUCR11", nose)};
    if (away) {
        b.tool.insert.hand = "L";
    }
    b.tool.insert.noseRadius = nose;
    TurnFinishParams finish;
    finish.side = tooling::TurningSide::Inside;
    finish.awayFromChuck = away;
    finish.inControl = inControl;
    const toolpath::Toolpath tp = turnFinish({part, bar}, finish, b.context());
    CHECK(tp.warnings.empty());
    const Vec2 end = lastCut(tp).back();
    CHECK(end.x() == Approx(away ? 30.0 : -30.0).margin(1e-3));
    CHECK(end.y() == Approx(inControl ? 0.0 : nose).margin(1e-3));
    LatheStock stock(bar);
    CHECK(cut(stock, b.tool, tipPath(tp, b.tool)).empty());
    CHECK(geom2d::totalArea(geom2d::subtract(part, stock.profile(), {1e-4})) < 1e-2);
    // Clear of the center, where In control the nose leaves a point.
    const Regions band = away ? rect(20, 30, 2.0, 16.0) : rect(-30, -20, 2.0, 16.0);
    CHECK(geom2d::totalArea(geom2d::intersect(stock.profile(), band, {1e-4})) < 1e-2);

    // An inner limit still ends it.
    finish.limits.inner = 8.0;
    CHECK(lastCut(turnFinish({part, bar}, finish, b.context())).back().y() > 8.0 - 1e-3);
}

TEST_CASE("a finish feeds down a steep corner to size and along the bottom (#633)",
          "[sim][lathe][turning]") {
    using namespace strategies;
    // Ø40, 30 mm deep, `rise` narrower at the bottom over the last 5 mm, which are to size: 0.25 mm
    // is left on the wall above and 0.05 on the bottom. Without a rise that is a wall to size.
    const double rise = GENERATE(0.0, 1.0);
    const double nose = GENERATE(0.4, 0.8);
    const bool inControl = GENERATE(false, true);
    const bool away = GENERATE(false, true);
    INFO("rise " << rise << ", nose " << nose << ", in control " << inControl << ", away " << away);
    const auto region = [&](std::vector<Vec2> points) {
        if (away) {
            for (Vec2& q : points) {
                q.x() = -q.x();
            }
            std::reverse(points.begin(), points.end());
        }
        Regions out{{Polyline::fromPoints(points, true), {}}};
        REQUIRE(out[0].outer.isCounterClockwise());
        return out;
    };
    const auto wall = [&](double z) {
        return 20.0 - rise * (-25.0 - z) / 5.0;
    };
    const Regions part =
        region({{-50, 30}, {-50, 0}, {-30, 0}, {-30, wall(-30)}, {-25, 20}, {0, 20}, {0, 30}});
    const Regions bar = region({{-50, 30},
                                {-50, 0},
                                {-29.95, 0},
                                {-29.95, wall(-29.95)},
                                {-25, 20},
                                {-25, 19.75},
                                {0, 19.75},
                                {0, 30}});
    Bench b{isoTool("A20S-SDUCR11", nose)};
    if (away) {
        b.tool.insert.hand = "L";
    }
    b.tool.insert.noseRadius = nose;
    TurnFinishParams finish;
    finish.side = tooling::TurningSide::Inside;
    finish.awayFromChuck = away;
    finish.inControl = inControl;
    const toolpath::Toolpath tp = turnFinish({part, bar}, finish, b.context());
    const Vec2 end = lastCut(tp).back();
    LatheStock stock(bar);
    CHECK(cut(stock, b.tool, tipPath(tp, b.tool)).empty());
    if (rise == 0.0) {
        CHECK(std::abs(end.x()) < 29.0); // it ends on the wall, as at any hole to size
        return;
    }
    CHECK(end.x() == Approx(away ? 30.0 : -30.0).margin(1e-3));
    CHECK(end.y() == Approx(inControl ? 0.0 : nose).margin(1e-3));
    CHECK(geom2d::totalArea(geom2d::subtract(part, stock.profile(), {1e-4})) < 1e-2);
    const Regions band = away ? rect(20, 30, 2.0, 16.0) : rect(-30, -20, 2.0, 16.0);
    CHECK(geom2d::totalArea(geom2d::intersect(stock.profile(), band, {1e-4})) < 1e-2);
}

TEST_CASE("a finish does not go on into a step below a blind bore's shoulder (#633)",
          "[sim][lathe][turning]") {
    using namespace strategies;
    // The step is to size: only the wide bore has something left.
    const double deep = GENERATE(1.0, 10.0);
    const bool cone = GENERATE(false, true);
    const bool inControl = GENERATE(false, true);
    INFO((cone ? "a drill point " : "a flat step ") << deep << " deep, in control " << inControl);
    const std::vector<Vec2> hole{
        {-50, 0}, {-30 - deep, 0}, {cone ? -30.0 : -30.0 - deep, 10}, {-30, 10}};
    std::vector<Vec2> points = hole;
    points.insert(points.end(), {{-30, 20}, {0, 20}, {0, 30}, {-50, 30}});
    const Regions part{{Polyline::fromPoints(points, true), {}}};
    points = hole;
    points.insert(points.end(), {{-29.95, 10}, {-29.95, 19.75}, {0, 19.75}, {0, 30}, {-50, 30}});
    const Regions bar{{Polyline::fromPoints(points, true), {}}};
    REQUIRE(part[0].outer.isCounterClockwise());
    REQUIRE(bar[0].outer.isCounterClockwise());
    Bench b{isoTool("A20S-SDUCR11", 0.4)};
    b.tool.insert.noseRadius = 0.4;
    TurnFinishParams finish;
    finish.side = tooling::TurningSide::Inside;
    finish.inControl = inControl;
    const toolpath::Toolpath tp = turnFinish({part, bar}, finish, b.context());
    CHECK(lastCut(tp).back().x() > -30.0 - 1e-3);
}

TEST_CASE("a bore's tool feeds in across the bar behind the part (#629)", "[sim][lathe][turning]") {
    using namespace strategies;
    // A Ø60 bush bored Ø40, 1 mm of chamfer at its back end, with bar left behind it.
    const double hole = GENERATE(12.0, 18.0, 19.9); // drilled 20 mm past the part, by radius
    const double pastBack = GENERATE(0.0, 2.0);
    const bool away = GENERATE(false, true);
    const char* holder = GENERATE("A20S-SCLCR09", "A20S-SDUCR11");
    const auto turned = [&](Regions r) {
        if (away) {
            for (geom2d::Region& region : r) {
                region.outer = tooling::mirroredInZ(region.outer);
            }
        }
        return r;
    };
    const Regions part =
        turned({{Polyline::fromPoints(
                     {Vec2(-30, 21), Vec2(-29, 20), Vec2(0, 20), Vec2(0, 30), Vec2(-30, 30)}, true),
                 {}}});
    const Regions left = geom2d::unite(rect(-30, 0, 19.75, 30), rect(-50, -30, hole, 30));
    const Regions cutOff = rect(-30, 0, 19.75, 30); // no bar behind it
    INFO("hole " << hole << ", past back end " << pastBack << (away ? ", away" : "") << ", "
                 << holder);
    Bench b{isoTool(holder, 0.4)};
    if (away) {
        b.tool.insert.hand = "L";
    }
    b.tool.insert.noseRadius = 0.4;
    const auto check = [&](const auto& make) {
        const Regions bar = turned(left);
        const toolpath::Toolpath tp = make(TurnGeometry{part, bar});
        LatheStock stock(bar);
        CHECK(cut(stock, b.tool, tipPath(tp, b.tool)).empty());
        CHECK(geom2d::totalArea(geom2d::subtract(part, stock.profile(), {1e-4})) < 1e-2);
        // The pass itself is the one without the bar, and so is all of it where the hole is wide.
        const toolpath::Toolpath without = make(TurnGeometry{part, turned(cutOff)});
        const std::vector<Vec2> pass = lastCut(tp);
        const auto out =
            std::find_if(tp.moves.rbegin(), tp.moves.rend(), [](const toolpath::Move& m) {
                return m.feedClass == toolpath::FeedClass::LeadOut;
            });
        REQUIRE(out != tp.moves.rend());
        CHECK(out->feedRate == b.context().feeds.lead);
        if (hole > 19.5) {
            CHECK(out->end.x() > hole - 1.0);
        } else if (pass.back().x() * (away ? -1.0 : 1.0) < -30.0 - 1e-3) { // past the back end
            CHECK(out->end.z() == Approx(pass.back().x()).margin(1e-6));
            CHECK(out->end.x() < hole);
        }
        if (pastBack == 0.0) {
            const std::vector<Vec2> alone = lastCut(without);
            REQUIRE(alone.size() == pass.size());
            for (std::size_t k = 0; k < pass.size(); ++k) {
                CHECK((alone[k] - pass[k]).norm() < 1e-6);
            }
        }
    };
    for (const bool inControl : {false, true}) {
        INFO("in control " << inControl);
        TurnFinishParams finish;
        finish.side = tooling::TurningSide::Inside;
        finish.awayFromChuck = away;
        finish.inControl = inControl;
        finish.backLimit = pastBack;
        check([&](const TurnGeometry& g) { return turnFinish(g, finish, b.context()); });
        finish.limits.outer = 25.0;
        check([&](const TurnGeometry& g) { return turnFinish(g, finish, b.context()); });
    }
    TurnRoughParams rough;
    rough.side = tooling::TurningSide::Inside;
    rough.awayFromChuck = away;
    rough.profilePass = true;
    rough.backLimit = pastBack;
    check([&](const TurnGeometry& g) { return turnRough(g, rough, b.context()); });
}

TEST_CASE("roughing leaves a narrow bore bottom along Z (#642)", "[sim][lathe][turning]") {
    using namespace strategies;
    // Ø32, 30 mm deep, over a Ø16 drill point or a Ø12 step, in stock drilled Ø16 to `drilled`.
    const bool step = GENERATE(false, true);
    const double drilled = GENERATE(-32.5, -31.5);
    INFO((step ? "step" : "drill point") << ", drilled to Z" << drilled);
    const auto bored = [](std::vector<Vec2> points) {
        points.insert(points.begin(), Vec2(-60, 0));
        points.insert(points.end(), {{0, 25}, {-60, 25}});
        Regions out{{Polyline::fromPoints(points, true), {}}};
        REQUIRE(out[0].outer.isCounterClockwise());
        return out;
    };
    const Regions part =
        step ? bored({{-34, 0}, {-34, 6}, {-30, 6}, {-30, 16}, {0, 16}})
             : bored({{-30 - 8 / std::tan(degToRad(70.0)), 0}, {-30, 8}, {-30, 16}, {0, 16}});
    const Regions bar = bored({{drilled, 0}, {drilled + 8 / std::tan(degToRad(59.0)), 8}, {0, 8}});
    Bench b{isoTool("A16R-SCLCR06", 0.4)};
    b.tool.insert.noseRadius = 0.4;
    TurnRoughParams p;
    p.side = tooling::TurningSide::Inside;
    p.depthOfCut = 1.0;
    const toolpath::Toolpath tp = turnRough({part, bar}, p, b.context());
    LatheStock stock(bar);
    cut(stock, b.tool, tp); // the insert's back meets the other side of the hole at the center
    CHECK(geom2d::totalArea(geom2d::subtract(part, stock.profile(), {1e-4})) < 1e-2);
    const auto out = std::find_if(tp.moves.rbegin(), tp.moves.rend(), [](const toolpath::Move& m) {
        return m.kind != toolpath::MoveKind::Rapid;
    });
    REQUIRE(out != tp.moves.rend());
    REQUIRE(out != tp.moves.rbegin());
    const toolpath::Move& first = *std::prev(out);
    CHECK(out->end.x() < 7.0); // closer to the axis than the Clearance
    CHECK(first.end.x() == Approx(out->end.x()));
    CHECK(first.end.z() > 0.0);
}

TEST_CASE("roughing's last pass runs its full length at any diameter (#622)",
          "[sim][lathe][turning]") {
    using namespace strategies;
    const bool inside = GENERATE(false, true);
    const bool across = GENERATE(false, true);
    const double nose = GENERATE(0.4, 0.8);
    const double leave = GENERATE(0.0, 0.4); // on the diameter
    const double way = inside ? -1.0 : 1.0;
    Bench b{plainInsert(nose)};
    // A diameter of 20 to 30 to a shoulder at Z-20, 5 mm high, in stock as big as the shoulder.
    std::string shortOnes;
    for (double r = 10.0; r < 15.0; r += 0.0137) {
        const double shoulder = r + way * 5.0;
        const Regions part = inside
                                 ? geom2d::unite(rect(-20, 0, r, 30), rect(-40, -20, shoulder, 30))
                                 : geom2d::unite(rect(-20, 0, 0, r), rect(-40, -20, 0, shoulder));
        const Regions stock = inside ? rect(-40, 0, shoulder, 30) : rect(-40, 0, 0, shoulder);
        TurnRoughParams p;
        p.side = inside ? tooling::TurningSide::Inside : tooling::TurningSide::Outside;
        p.stockToLeaveX = leave;
        p.stockToLeaveZ = 0.5 * leave;
        p.depthOfCut = 1.5;
        p.across = across;
        p.profilePass = false;
        // Every pass ends at the shoulder; across Z, on the diameter. The last lies on the other.
        const double onDiameter = r + way * 0.5 * leave;
        const double atShoulder = -20.0 + 0.5 * leave;
        const double end = across ? onDiameter : atShoulder;
        const double last = across ? atShoulder : onDiameter;
        int passes = 0;
        bool lastPass = false;
        for (const toolpath::Move& m : turnRough({part, stock}, p, b.context()).moves) {
            if (m.feedClass != toolpath::FeedClass::Cut) {
                continue;
            }
            ++passes;
            const double at = across ? m.end.x() : m.end.z();
            lastPass = lastPass || std::abs((across ? m.end.z() : m.end.x()) - last) < 1e-3;
            if (std::abs(at - end) > 0.02) {
                shortOnes += " r" + std::to_string(r) + ":" + std::to_string(at);
            }
        }
        CHECK(passes >= 3);
        CHECK(lastPass);
    }
    INFO((inside ? "bore" : "outside")
         << (across ? ", across" : ", along") << ", nose " << nose << ", leave " << leave);
    CHECK(shortOnes == "");
}

TEST_CASE("stock to leave moves the whole profile by its diameter and Z values (#605)",
          "[sim][lathe][turning]") {
    using namespace strategies;
    using Points = std::vector<Vec2>; // (behind the front face, height over the smallest radius)
    struct Case {
        const char* what;
        Points surface;
        bool reached = true; ///< The insert gets everywhere on it.
    };
    const auto arc = [](Vec2 centre, double from, double to) {
        Points out;
        for (int k = 0; k <= 90; ++k) {
            const double a = degToRad(from + k / 90.0 * (to - from));
            out.push_back(centre + 4.0 * Vec2(std::cos(a), std::sin(a)));
        }
        return out;
    };
    const auto between = [](const Vec2& a, Points middle, const Vec2& b) {
        middle.insert(middle.begin(), a);
        middle.push_back(b);
        return middle;
    };
    Points waves{{0, 0}};
    for (int k = 0; k <= 200; ++k) { // as a section through a modelled radius has them
        waves.emplace_back(10.0 + 0.05 * k, 0.02 * k + (k % 2 == 0 ? 0.0 : 0.002));
    }
    waves.emplace_back(30, 4);
    const auto [what, surface, reached] = GENERATE_REF(values<Case>({
        {"a 45 degree taper", {{0, 0}, {10, 0}, {14, 4}, {30, 4}}},
        {"a 20 degree taper down", {{0, 4}, {10, 4}, {21, 0}, {30, 0}}},
        {"a round corner", between({0, 0}, arc({14, 0}, 180, 90), {30, 4})},
        {"a fillet", between({0, 0}, arc({10, 4}, -90, 0), {30, 4})},
        {"steps of 2 um on a taper", waves},
        {"a crest", {{0, 0}, {10, 0}, {14, 4}, {25, 0}, {30, 0}}},
        {"a narrow groove", {{0, 4}, {10, 4}, {10, 0}, {10.6, 0}, {10.6, 4}, {30, 4}}, false},
        {"a wide groove", {{0, 4}, {10, 4}, {10, 0}, {20, 0}, {20, 4}, {30, 4}}, false},
    }));
    const auto [x, z] = GENERATE(values<std::pair<double, double>>({{0.0, 0.0},
                                                                    {1.0, 0.1},
                                                                    {1.0, 0.0},
                                                                    {0.0, 0.4},
                                                                    {0.8, 0.4},
                                                                    {-1.0, -0.1},
                                                                    {-1.0, 0.0},
                                                                    {0.0, -0.4},
                                                                    {-1.9, -0.95},
                                                                    {1.0, -0.2},
                                                                    {-1.0, 0.2}}));
    const bool inside = GENERATE(false, true);
    INFO(what << (inside ? ", in a bore" : "") << ", X " << x << ", Z " << z);
    const auto radius = [&](double height) {
        return inside ? 20.0 - height : 15.0 + height;
    };
    Points outline;
    for (const Vec2& q : surface) {
        outline.emplace_back(-q.x(), radius(q.y()));
    }
    outline.emplace_back(-30, inside ? 30 : 0);
    outline.emplace_back(0, inside ? 30 : 0);
    if (inside) {
        std::reverse(outline.begin(), outline.end());
    }
    const Regions part{{Polyline::fromPoints(outline, true), {}}};
    const Regions bar = inside ? rect(-32, 2, 12, 30) : rect(-32, 2, 0, 22);
    // The surface at `at` behind the face, each stretch moved by Z along the axis and X across it.
    const auto expected = [&](double at) {
        double best = z >= 0.0 ? -1e9 : 1e9;
        for (std::size_t n = 0; n + 1 < surface.size(); ++n) {
            const Vec2 a = surface[n], b = surface[n + 1];
            const double low = std::max(a.x(), at - std::abs(z));
            const double high = std::min(b.x(), at + std::abs(z));
            if (low > high) {
                continue;
            }
            for (const double q : {low, high}) {
                const double t = b.x() - a.x() > 1e-9 ? (q - a.x()) / (b.x() - a.x()) : 0.0;
                const double height = a.y() + t * (b.y() - a.y());
                best = z >= 0.0 ? std::max(best, height) : std::min(best, height);
            }
            if (b.x() - a.x() <= 1e-9) {
                best = z >= 0.0 ? std::max(best, b.y()) : std::min(best, b.y());
            }
        }
        return best + 0.5 * x;
    };
    Bench b{plainInsert(0.1)};
    b.tool.insert.shape = "V";
    TurnFinishParams p;
    p.side = inside ? tooling::TurningSide::Inside : tooling::TurningSide::Outside;
    p.stockToLeaveX = x;
    p.stockToLeaveZ = z;
    LatheStock stock(bar);
    cut(stock, b.tool, turnFinish({part, bar}, p, b.context()));
    const auto left = [&](double at) { // its height there
        double r = inside ? 1e9 : 0.0;
        for (const geom2d::Region& region : stock.profile()) {
            const std::vector<Vec2> points = region.outer.discretize(1e-4);
            for (std::size_t i = 0; i < points.size(); ++i) {
                const Vec2& c = points[i];
                const Vec2& d = points[(i + 1) % points.size()];
                if ((c.x() <= -at) != (d.x() <= -at)) {
                    const double y = c.y() + (-at - c.x()) / (d.x() - c.x()) * (d.y() - c.y());
                    r = inside ? std::min(r, y) : std::max(r, y);
                }
            }
        }
        return inside ? 20.0 - r : r - 15.0;
    };
    double deepest = 0.0, most = 0.0;
    for (double at = 1.0037; at < 28.5; at += 0.0531) {
        const auto around = [&](double by) {
            return std::minmax({expected(at - by), expected(at), expected(at + by)});
        };
        const double is = left(at);
        deepest = std::max(deepest, around(0.004).first - is);
        if (reached || at < 9.0) {
            most = std::max(most, is - around(0.004).second);
        }
    }
    CHECK(deepest < 5e-3);
    // In the corner at the foot of a slope its nose leaves a little, less than its radius.
    CHECK(most < (std::string(what) == "a fillet" ? 5e-3 : 0.1));
    if (std::string(what) == "a 45 degree taper") {
        CHECK(left(12.0) - 2.0 == Approx(0.5 * x + z).margin(2e-3));
    }
    if (std::string(what) == "a 20 degree taper down") {
        CHECK(left(15.0) - 24.0 / 11.0 == Approx(0.5 * x + z * 4.0 / 11.0).margin(2e-3));
    }
    if (std::string(what) == "a narrow groove" && z >= 0.4) { // closed
        CHECK(left(10.3) == Approx(4.0 + 0.5 * x).margin(2e-3));
    }
}

TEST_CASE("a groove's floor and walls are left their own values (#605)", "[sim][lathe][turning]") {
    using namespace strategies;
    Bench b{groovingInsert()};
    TurnGrooveParams p;
    p.stockToLeaveX = 1.0;
    p.stockToLeaveZ = 0.2;
    const auto material = [](const LatheStock& stock, const Vec2& at) {
        return geom2d::totalArea(
                   geom2d::intersect(stock.profile(), rect(at.x() - 0.01, at.x() + 0.01,
                                                           at.y() - 0.01, at.y() + 0.01))) > 2e-4;
    };
    SECTION("outside: the floor on the diameter, the walls along Z") {
        const Regions part = geom2d::subtract(rect(-40, 0, 0, 20), rect(-20, -10, 15, 21));
        const Regions bar = rect(-40, 0, 0, 20);
        LatheStock stock(bar);
        CHECK(cut(stock, b.tool, turnGroove({part, bar}, p, b.context())).empty());
        CHECK(material(stock, {-15, 15.48}));
        CHECK_FALSE(material(stock, {-15, 15.52}));
        for (const double way : {-1.0, 1.0}) {
            CHECK(material(stock, {-15 + way * 4.82, 18}));
            CHECK_FALSE(material(stock, {-15 + way * 4.78, 18}));
        }
    }
    SECTION("in the face: the walls on the diameter, the floor along Z") {
        p.side = tooling::TurningSide::Face;
        const Regions part = geom2d::subtract(rect(-40, 0, 0, 30), rect(-5, 1, 12, 22));
        const Regions bar = rect(-40, 0, 0, 30);
        const auto tp = turnGroove({part, bar}, p, b.context());
        CHECK(tp.warnings.empty());
        double least = 1e9, most = 0.0, deepest = 0.0;
        for (const toolpath::Move& m : tp.moves) {
            if (m.end.z() < -1.0) { // the insert's inner corner
                least = std::min(least, m.end.x());
                most = std::max(most, m.end.x());
                deepest = std::min(deepest, m.end.z());
            }
        }
        CHECK(least == Approx(12.5));
        CHECK(most == Approx(21.5 - 3.0));
        CHECK(deepest == Approx(-4.8));
    }
}

TEST_CASE("a finish under size done twice cuts its whole length both times (#605)",
          "[sim][lathe][turning]") {
    using namespace strategies;
    const auto [x, z] = GENERATE(values<std::pair<double, double>>(
        {{-0.4, -0.2}, {-1.0, -0.5}, {-2.0, -1.0}, {-1.0, -0.1}, {-1.0, 0.0}}));
    const std::string where = GENERATE("outside", "in a bore", "in a blind bore");
    const bool inControl = GENERATE(false, true);
    INFO("X " << x << ", Z " << z << ", " << where << (inControl ? ", in control" : ""));
    const bool outside = where == "outside", blind = where == "in a blind bore";
    // The nose leaves a little in the shoulder's corner.
    Regions part, bar;
    if (outside) {
        part = geom2d::unite(rect(-60, 0, 0, 15), rect(-60, -20, 0, 20), {1e-3});
        bar = rect(-60, 0, 0, 21);
    } else {
        part = geom2d::unite(rect(-60, 0, 25, 30), rect(-60, -20, 20, 30), {1e-3});
        bar = rect(-60, 0, 19, 30);
    }
    if (blind) {
        part = geom2d::unite(part, rect(-60, -40, 0, 30), {1e-3});
        bar = geom2d::unite(bar, rect(-60, -39, 0, 30), {1e-3});
    }
    Bench b{plainInsert(0.8)};
    TurnFinishParams p;
    p.side = outside ? tooling::TurningSide::Outside : tooling::TurningSide::Inside;
    p.inControl = inControl;
    p.stockToLeaveX = x;
    p.stockToLeaveZ = z;
    LatheStock stock(bar);
    for (const char* time : {"first", "second"}) {
        INFO(time);
        const auto tp = turnFinish({part, stock.profile()}, p, b.context());
        Vec3 last = tp.start;
        for (const toolpath::Move& m : tp.moves) {
            if (m.feedClass == toolpath::FeedClass::Cut) {
                last = m.end;
            }
        }
        cut(stock, b.tool, tp);
        if (blind) {
            CHECK(last.x() < 1.0);
        } else {
            CHECK(last.z() < -59.0);
        }
    }
}

TEST_CASE("a groove the stock to leave closes is named (#605)", "[sim][lathe][turning]") {
    using namespace strategies;
    const bool outside = GENERATE(true, false);
    const bool away = GENERATE(false, true);
    INFO((outside ? "outside" : "in a bore") << (away ? ", away" : ""));
    // A groove 0.9 mm wide in the floor of one 10 mm wide.
    const auto grooved = [&](double r, double way) {
        const auto cutOut = [&](double z0, double z1, double depth) {
            const double a = r + way, b = r - way * depth;
            return rect(z0, z1, std::min(a, b), std::max(a, b));
        };
        const Regions body = way > 0.0 ? rect(-40, 0, 0, r) : rect(-40, 0, r, r + 10);
        return geom2d::subtract(geom2d::subtract(body, cutOut(-20, -10, 2)), cutOut(-15.9, -15, 4));
    };
    const Regions part = outside ? grooved(20, 1.0) : grooved(20, -1.0);
    const Regions bar = outside ? rect(-40, 0, 0, 21) : rect(-40, 0, 19, 30);
    const tooling::TurningSide side =
        outside ? tooling::TurningSide::Outside : tooling::TurningSide::Inside;
    Bench b{plainInsert(0.4)};
    const auto named = [](const toolpath::Toolpath& tp) {
        return std::ranges::count_if(tp.warnings, [](const std::string& w) {
            return w.find("not cut: it is 0.900 mm wide") != std::string::npos;
        });
    };
    for (const double z : {0.0, 0.44, 0.45, 1.0}) {
        INFO("Z " << z);
        const int expected = z >= 0.45 ? 1 : 0;
        TurnRoughParams rough;
        rough.side = side;
        rough.awayFromChuck = away;
        rough.stockToLeaveX = 0.0;
        rough.stockToLeaveZ = z;
        CHECK(named(turnRough({part, bar}, rough, b.context())) == expected);
        TurnFinishParams finish;
        finish.side = side;
        finish.awayFromChuck = away;
        finish.stockToLeaveZ = z;
        CHECK(named(turnFinish({part, bar}, finish, b.context())) == expected);
        finish.zRange.emplace();
        finish.zRange->back = away ? -30.0 : -8.0; // short of it, or past it
        if (!away) {
            CHECK(named(turnFinish({part, bar}, finish, b.context())) == 0);
        }
    }
    // Its mouth chamfered; and a dip with sloped walls, which is not one.
    const auto dipped = [&](double top, double bottom, double depth) {
        const double way = outside ? 1.0 : -1.0;
        const Regions body = outside ? rect(-40, 0, 0, 20) : rect(-40, 0, 20, 30);
        std::vector<Vec2> cut{{-15 - top, 20 + way},
                              {-15 - top, 20},
                              {-15 - bottom, 20 - way * 0.2},
                              {-15 - bottom, 20 - way * depth},
                              {-15 + bottom, 20 - way * depth},
                              {-15 + bottom, 20 - way * 0.2},
                              {-15 + top, 20},
                              {-15 + top, 20 + way}};
        auto outline = Polyline::fromPoints(cut, true);
        if (!outline.isCounterClockwise()) {
            std::reverse(cut.begin(), cut.end());
            outline = Polyline::fromPoints(cut, true);
        }
        return geom2d::subtract(body, Regions{{outline, {}}});
    };
    TurnFinishParams finish;
    finish.side = side;
    finish.awayFromChuck = away;
    finish.stockToLeaveZ = 0.5;
    CHECK(named(turnFinish({dipped(0.65, 0.45, 2.0), bar}, finish, b.context())) == 1);
    CHECK(turnFinish({dipped(3.0, 0.45, 0.21), bar}, finish, b.context()).warnings.empty());
    // A 3 mm insert in a 3.5 mm groove.
    Bench g{groovingInsert()};
    TurnGrooveParams groove;
    groove.side = side;
    groove.stockToLeaveZ = 0.3;
    const Regions one = outside ? geom2d::subtract(rect(-40, 0, 0, 20), rect(-13.5, -10, 15, 21))
                                : geom2d::subtract(rect(-40, 0, 20, 30), rect(-13.5, -10, 19, 25));
    const auto tp = turnGroove({one, bar}, groove, g.context());
    REQUIRE(tp.warnings.size() == 1);
    CHECK_THAT(tp.warnings[0], ContainsSubstring("less Stock to leave (Z) is narrower"));
}

TEST_CASE("a face groove leaves a crest in its floor what it leaves on the rest (#605)",
          "[sim][lathe][turning]") {
    using namespace strategies;
    const Regions part{{Polyline::fromPoints({{-20, 0},
                                              {0, 0},
                                              {0, 5},
                                              {-5, 5},
                                              {-2, 6},
                                              {-5, 7},
                                              {-5, 15},
                                              {0, 15},
                                              {0, 20},
                                              {-20, 20}},
                                             true),
                        {}}};
    Bench b{groovingInsert()};
    b.tool.insert.width = 2.0;
    TurnGrooveParams p;
    p.side = tooling::TurningSide::Face;
    p.stockToLeaveX = 2.0;
    p.stockToLeaveZ = 1.0;
    const auto tp = turnGroove({part, rect(-20, 0, 0, 20)}, p, b.context());
    int beside = 0;
    for (const toolpath::Move& m : tp.moves) {
        // With 1 mm on each side of the insert.
        if (m.feedClass == toolpath::FeedClass::Cut && m.end.x() < 7.0 - 1e-6) {
            ++beside;
            CHECK(m.end.z() > -1.0 - 1e-3);
        }
    }
    CHECK(beside > 0);
}

namespace {

/// How far into the surface (behind the front face, height over the smallest radius) a finish
/// In control cuts once the control has offset its program by the nose; `asked` is what it is
/// to cut.
double tooDeepInControl(const std::vector<Vec2>& surface, const std::vector<Vec2>& asked,
                        double leave, double nose, bool inside, bool away) {
    using namespace strategies;
    const double back = surface.back().x();
    const auto placed = [&](const Vec2& q) {
        return Vec2(away ? q.x() - back : -q.x(), 20.0 + (inside ? -q.y() : q.y()));
    };
    std::vector<Vec2> outline;
    for (const Vec2& q : surface) {
        outline.push_back(placed(q));
    }
    const double other = inside ? 35.0 : 0.0;
    outline.emplace_back(outline.back().x(), other);
    outline.emplace_back(outline.front().x(), other);
    if (inside != away) {
        std::reverse(outline.begin(), outline.end());
    }
    const Regions part{{Polyline::fromPoints(outline, true), {}}};
    const Regions bar = inside ? rect(-back - 2.0, 2, 10, 35) : rect(-back - 2.0, 2, 0, 30);
    Bench b{plainInsert(nose)};
    b.tool.insert.shape = "V";
    b.tool.insert.hand = away ? "L" : "R";
    TurnFinishParams p;
    p.side = inside ? tooling::TurningSide::Inside : tooling::TurningSide::Outside;
    p.awayFromChuck = away;
    p.inControl = true;
    p.stockToLeaveX = 2.0 * leave;
    p.stockToLeaveZ = leave;
    const auto tp = turnFinish({part, bar}, p, b.context());
    std::vector<Vec2> program;
    Vec3 from = tp.start;
    for (const toolpath::Move& m : tp.moves) {
        if (m.feedClass == toolpath::FeedClass::Cut) {
            for (const Vec3& at : {from, m.end}) {
                const Vec2 q(away ? at.z() + back : -at.z(),
                             inside ? 20.0 - at.x() : at.x() - 20.0);
                if (program.empty() || (q - program.back()).norm() > 1e-6) {
                    program.push_back(q);
                }
            }
        }
        from = m.end;
    }
    if (program.size() < 2) {
        return 1e9;
    }
    const auto square = [&](std::size_t k) {
        const Vec2 along = (program[k + 1] - program[k]).normalized();
        return Vec2(-along.y(), along.x());
    };
    std::vector<Vec2> centre{program[0] + nose * square(0)};
    for (std::size_t k = 1; k + 1 < program.size(); ++k) {
        const Vec2 u = square(k - 1);
        const Vec2 v = square(k);
        if (u.x() * v.y() - u.y() * v.x() > 0.0) { // an inside corner
            centre.push_back(program[k] + nose * (u + v) / (1.0 + u.dot(v)));
        } else {
            const double turn = std::acos(std::clamp(u.dot(v), -1.0, 1.0));
            const int chords = 1 + static_cast<int>(turn / 0.05);
            for (int n = 0; n <= chords; ++n) {
                centre.push_back(program[k] + nose * (Eigen::Rotation2Dd(-turn * n / chords) * u));
            }
        }
    }
    centre.push_back(program.back() + nose * square(program.size() - 2));
    double nearest = nose;
    const auto off = [](const Vec2& q, const Vec2& a, const Vec2& c) {
        const double t = std::clamp((q - a).dot(c - a) / (c - a).squaredNorm(), 0.0, 1.0);
        return (q - a - t * (c - a)).norm();
    };
    for (std::size_t n = 0; n + 1 < asked.size(); ++n) {
        for (std::size_t k = 0; k + 1 < centre.size(); ++k) {
            if ((centre[k + 1] - centre[k]).norm() < 1e-9) {
                continue;
            }
            const auto side = [](const Vec2& a, const Vec2& c, const Vec2& q) {
                return (c.x() - a.x()) * (q.y() - a.y()) - (c.y() - a.y()) * (q.x() - a.x());
            };
            const Vec2 &a0 = asked[n], &a1 = asked[n + 1], &c0 = centre[k], &c1 = centre[k + 1];
            if (side(a0, a1, c0) * side(a0, a1, c1) < 0.0 &&
                side(c0, c1, a0) * side(c0, c1, a1) < 0.0) {
                return nose; // they cross
            }
            // Else two stretches are closest at an end of one.
            nearest = std::min({nearest, off(centre[k], asked[n], asked[n + 1]),
                                off(centre[k + 1], asked[n], asked[n + 1]),
                                off(asked[n], centre[k], centre[k + 1]),
                                off(asked[n + 1], centre[k], centre[k + 1])});
        }
    }
    return nose - nearest;
}

/// `surface` moved in by -`leave` in radius and along Z: each stretch by both, into the material.
std::vector<Vec2> underBy(const std::vector<Vec2>& surface, double leave) {
    const auto moved = [&](const Vec2& square) {
        return leave * (std::abs(square.x()) + std::abs(square.y()));
    };
    std::vector<Vec2> out;
    for (std::size_t n = 0; n < surface.size(); ++n) {
        const Vec2 in = n > 0 ? Vec2((surface[n] - surface[n - 1]).normalized()) : Vec2(1, 0);
        const Vec2 on =
            n + 1 < surface.size() ? Vec2((surface[n + 1] - surface[n]).normalized()) : Vec2(1, 0);
        const Vec2 a(-in.y(), in.x());
        const Vec2 b(-on.y(), on.x());
        const double turn = a.x() * b.y() - a.y() * b.x();
        if (a.x() > 1e-9 && b.x() < -1e-9) { // the foot between two that move apart
            out.push_back(surface[n] + Vec2(leave, leave));
            out.push_back(surface[n] + Vec2(-leave, leave));
        } else if (std::abs(turn) < 1e-9) {
            out.push_back(surface[n] + moved(a) * a);
        } else {
            out.push_back(surface[n] + Vec2(moved(a) * b.y() - moved(b) * a.y(),
                                            moved(b) * a.x() - moved(a) * b.x()) /
                                           turn);
        }
    }
    out.front().x() -= leave;
    return out;
}

} // namespace

TEST_CASE("in control the nose goes round a corner at any wall height (#606)",
          "[sim][lathe][turning][noseComp]") {
    const double nose = GENERATE(0.4, 0.8);
    const double leave = GENERATE(0.0, -0.3);
    const bool inside = GENERATE(false, true);
    const bool away = GENERATE(false, true);
    double worst = 0.0;
    std::string where;
    for (const double slope : {-40.0, -20.0, -5.0, 0.0, 15.0, 30.0}) {
        const double rise = 4.0 * std::tan(degToRad(slope));
        // How much of the wall is gone under size.
        const double gone = std::max(0.0, -leave * std::tan(degToRad(slope)));
        // The heights that went wrong lie within 0.005 mm of each other.
        for (double wall = std::max(0.05, 0.05 * nose + gone); wall < 2.3 * nose; wall += 0.0043) {
            const std::vector<Vec2> surface{
                {0, 5}, {4, 5}, {8, 5 + rise}, {8, 5 + rise + wall}, {14, 5 + rise + wall}};
            const double deep =
                tooDeepInControl(surface, underBy(surface, leave), leave, nose, inside, away);
            if (deep > worst) {
                worst = deep;
                where = "slope " + std::to_string(slope) + ", wall " + std::to_string(wall);
            }
        }
    }
    INFO("nose " << nose << ", leave " << leave << (inside ? ", in a bore" : "")
                 << (away ? ", away" : "") << ", " << where);
    CHECK(worst < 0.01);
}

TEST_CASE("under size the nose goes round a low wall below a slope (#606)",
          "[sim][lathe][turning][noseComp]") {
    struct Wall {
        double nose = 0.0;
        double leave = 0.0;
        double slope = 0.0;
        double from = 0.0;
        double to = 0.0;
    };
    // Heights that went wrong lie within 0.005 mm of each other.
    const auto wall = GENERATE(Wall{0.4, -0.3, -45, 0.31, 0.345}, Wall{0.8, -0.3, -40, 0.044, 0.05},
                               Wall{0.8, -0.3, -35, 0.06, 0.064}, Wall{0.8, -0.3, -30, 0.93, 0.95},
                               Wall{0.8, -0.02, -45, 1.78, 1.83}, Wall{0.8, -0.05, -45, 1.73, 1.77},
                               Wall{0.8, -0.05, -20, 0.98, 1.01}, Wall{0.8, -0.05, 5, 0.6, 0.62},
                               Wall{0.8, -0.1, -45, 1.63, 1.66});
    const bool inside = GENERATE(false, true);
    const bool away = GENERATE(false, true);
    const double rise = 4.0 * std::tan(degToRad(wall.slope));
    double worst = 0.0;
    double at = 0.0;
    for (int k = 0; wall.from + 0.001 * k < wall.to; ++k) {
        const double height = wall.from + 0.001 * k;
        const std::vector<Vec2> surface{
            {0, 5}, {4, 5}, {8, 5 + rise}, {8, 5 + rise + height}, {14, 5 + rise + height}};
        const double deep = tooDeepInControl(surface, underBy(surface, wall.leave), wall.leave,
                                             wall.nose, inside, away);
        if (deep > worst) {
            worst = deep;
            at = height;
        }
    }
    INFO("nose " << wall.nose << ", leave " << wall.leave << ", slope " << wall.slope << ", wall "
                 << at << (inside ? ", in a bore" : "") << (away ? ", away" : ""));
    CHECK(worst < 0.01);
}

TEST_CASE("steps outside what a pass cuts leave its points alone (#606)",
          "[sim][lathe][turning][noseComp]") {
    using namespace strategies;
    const bool inside = GENERATE(false, true);
    const double way = inside ? -1.0 : 1.0;
    // A step of 2 um at Z-5, which the pass follows, then a 5 mm shoulder at Z-12. Behind it
    // steps of 2 um that would become dips 0.3 mm under size, or none.
    const auto part = [&](bool steps) {
        std::vector<Vec2> line{{0, 20}, {-5, 20}, {-5, 20 + way * 0.002}, {-12, 20 + way * 0.002}};
        const double r = 20 + way * 5.0;
        line.emplace_back(-12, r);
        for (int k = 0; steps && k < 3; ++k) {
            line.emplace_back(-20 - 0.03 * k, r);
            line.emplace_back(-20 - 0.03 * k, r + way * 0.002);
        }
        line.emplace_back(-20.09, r);
        line.emplace_back(-30, r);
        line.emplace_back(-30, inside ? 40.0 : 0.0);
        line.emplace_back(0, inside ? 40.0 : 0.0);
        auto outline = Polyline::fromPoints(line, true);
        if (!outline.isCounterClockwise()) {
            std::reverse(line.begin(), line.end());
            outline = Polyline::fromPoints(line, true);
        }
        return Regions{{outline, {}}};
    };
    // Roughed: 0.5 mm is left on.
    const Regions bar = geom2d::intersect(inside ? rect(-32, 0, 14, 40) : rect(-32, 0, 0, 26),
                                          geom2d::offset(part(false), 0.5, {1e-3}));
    Bench b{plainInsert(0.4)};
    TurnFinishParams p;
    p.side = inside ? tooling::TurningSide::Inside : tooling::TurningSide::Outside;
    p.inControl = true;
    p.stockToLeaveX = -0.6;
    p.stockToLeaveZ = -0.3;
    const auto points = [&](bool steps) {
        std::vector<Vec3> out;
        for (const toolpath::Move& m : turnFinish({part(steps), bar}, p, b.context()).moves) {
            if (m.feedClass == toolpath::FeedClass::Cut) {
                out.push_back(m.end);
            }
        }
        return out;
    };
    const auto small = [&](const std::vector<Vec3>& path) { // follows the step at Z-5
        const double r = 20 - way * 0.3;
        return std::ranges::any_of(path, [&](const Vec3& q) {
            return q.z() > -11.0 && std::abs(q.x() - (r + way * 0.002)) < 5e-4;
        });
    };
    CHECK(small(points(false)));
    CHECK(small(points(true))); // moved by X and Z, the steps make no dips
    SECTION("behind the Z range") {
        p.zRange.emplace();
        p.zRange->back = -10.0;
    }
    SECTION("past a limit") {
        (inside ? p.limits.inner : p.limits.outer) = 20 + way * 2.0;
    }
    if (p.zRange || p.limits.any()) {
        CHECK(small(points(true)));
        CHECK(points(true) == points(false));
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
    const std::size_t pass = tipPath(once, b.tool).moves.size() - 1;
    const auto tip = tipPath(twice, b.tool);
    for (const Collision& met : cut(stock, b.tool, tip)) {
        CHECK((met.lastMove < pass || met.firstMove == tip.moves.size() - 1));
    }
}

TEST_CASE("a spring pass goes by the start point where stock is in the way (#607)",
          "[sim][lathe][turning]") {
    using namespace strategies;
    const bool inControl = GENERATE(false, true);
    // It ends on the larger diameter and leaves over the disc that is still in front of the
    // part. The Clearance is lower: straight back to it goes through the disc.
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
    CHECK(cut(stock, b.tool, tipPath(once, b.tool)).empty());
    REQUIRE(twice.moves.size() == 2 * once.moves.size());
    const std::size_t home = once.moves.size() - 1;
    CHECK(twice.moves[home].kind == toolpath::MoveKind::Rapid);
    CHECK(twice.moves[home].end == twice.start);
    LatheStock again(bar);
    CHECK(cut(again, b.tool, tipPath(twice, b.tool)).empty());
    auto direct = twice;
    direct.moves.erase(direct.moves.begin() + static_cast<std::ptrdiff_t>(home));
    LatheStock through(bar);
    CHECK_FALSE(cut(through, b.tool, tipPath(direct, b.tool)).empty());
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
    // The first way in goes through that stock, as with one pass. From there to the end the
    // rapids meet nothing that a single finish does not: each contact is one of its own, in
    // either pass.
    const auto tipOnce = tipPath(once, b.tool);
    const std::size_t pass = tipOnce.moves.size() - 1;
    const auto one = cut(stock, b.tool, tipOnce);
    LatheStock again(bar);
    const auto two = cut(again, b.tool, tipPath(twice, b.tool));
    REQUIRE_FALSE(one.empty());
    CHECK(one[0].firstMove == 0);
    for (const Collision& met : two) {
        CHECK(std::any_of(one.begin(), one.end(), [&](const Collision& own) {
            return met.firstMove == own.firstMove ||
                   (own.firstMove > 1 && met.firstMove == own.firstMove + pass);
        }));
    }
}

TEST_CASE("a cut down to a drill point ends with the nose against both its sides (#611)",
          "[sim][lathe][turning][noseComp]") {
    using namespace strategies;
    const std::string way = GENERATE("in computer", "in control", "rough");
    const double nose = GENERATE(0.4, 0.8);
    const double leave = GENERATE(0.0, -0.3, 0.1);
    const double slope = GENERATE(20.0, 31.0, 45.0); // 31: a 118 degree point
    // Of the flat the nose needs at the bottom.
    const double ofNeeded = GENERATE(0.0, 0.6, 1.5);
    if (way == "rough" && leave < 0.0) {
        return;
    }
    INFO(way << ", nose " << nose << ", leave " << leave << ", slope " << slope << ", flat "
             << ofNeeded);
    const double tilt = degToRad(slope);
    const double needs = nose * std::tan(tilt / 2.0);
    const double flat = ofNeeded * needs;
    const double bottom = 20.0 + (10.0 - flat) * std::tan(tilt);
    const Regions part{{Polyline::fromPoints({{-bottom - 5.0, 0},
                                              {-bottom, 0},
                                              {-bottom, flat + 1e-9},
                                              {-20, 10},
                                              {0, 10},
                                              {0, 30},
                                              {-bottom - 5.0, 30}},
                                             true),
                        {}}};
    const Regions bar =
        geom2d::subtract(rect(-bottom - 5.0, 0, 0, 30), rect(-20, 1, -1, 8.5), {1e-3});
    Bench b{plainInsert(nose)};
    toolpath::Toolpath tp;
    if (way == "rough") {
        TurnRoughParams p;
        p.side = tooling::TurningSide::Inside;
        p.stockToLeaveX = 2.0 * leave;
        p.stockToLeaveZ = leave;
        tp = turnRough({part, bar}, p, b.context());
    } else {
        TurnFinishParams p;
        p.side = tooling::TurningSide::Inside;
        p.inControl = way == "in control";
        p.stockToLeaveX = 2.0 * leave;
        p.stockToLeaveZ = leave;
        tp = turnFinish({part, bar}, p, b.context());
    }
    const std::vector<Vec2> pass = lastCut(tp);
    REQUIRE(pass.size() > 2);
    const std::vector<Vec2> centre = noseCentres(pass, nose, way == "in control");
    const double moved = leave * (std::cos(tilt) + std::sin(tilt)); // the cone, by X and Z
    // How far the nose stays off the cone's near side and its far side, counted from the axis.
    const Vec2 along(std::cos(tilt), std::sin(tilt)); // the cone's: across, and back
    const auto offCone = [&](const Vec2& q, double side) {
        const Vec2 from10(10.0 - side * q.y(), -20.0 - q.x());
        return from10.x() * along.y() - from10.y() * along.x();
    };
    double near = 1e9, far = 1e9, floor = 1e9;
    for (const Vec2& q : centre) {
        if (q.x() < -20.0) {
            near = std::min(near, offCone(q, 1.0));
            far = std::min(far, offCone(q, -1.0));
        }
        floor = std::min(floor, q.x() + bottom);
    }
    CHECK(near > nose + moved - 5e-3);
    CHECK(far > nose + moved - 5e-3);
    CHECK(centre.back().y() == Approx(0.0).margin(1e-3));
    if (flat - leave > nose * std::tan(tilt / 2.0)) { // room for the nose on the flat
        CHECK(floor == Approx(nose + leave).margin(2e-3));
    } else {
        CHECK(floor > nose + leave - 5e-3);
        CHECK(far < 1.05 * nose + moved + 5e-3); // no more is left than the nose must
    }
}

TEST_CASE("a cut down to a curved bore bottom stays out of it (#611)",
          "[sim][lathe][turning][noseComp]") {
    using namespace strategies;
    const bool inControl = GENERATE(true, false);
    const double nose = GENERATE(0.4, 0.8);
    const double slope = GENERATE(10.0, 31.0, 68.0);
    // A round at the centre, tangent to the cone, or a cone that flattens to half its slope.
    const bool round = GENERATE(true, false);
    const double size = nose * GENERATE(0.55, 0.7, 1.1, 1.5);
    const int chords = GENERATE(6, 40);
    INFO((inControl ? "in control" : "in computer")
         << ", nose " << nose << ", slope " << slope << (round ? ", round " : ", flattens over ")
         << size << ", chords " << chords);
    const double tilt = degToRad(slope);
    std::vector<Vec2> wall{{-20.0, 10.0}}; // (Z, radius), in to the axis
    if (round) {
        const double middle =
            -20.0 - (10.0 - size * std::sin(tilt)) * std::tan(tilt) + size * std::cos(tilt);
        for (int k = chords; k >= 0; --k) {
            const double a = tilt * k / chords;
            wall.emplace_back(middle - size * std::cos(a), size * std::sin(a));
        }
    } else {
        double z = -20.0 - (10.0 - size) * std::tan(tilt);
        wall.emplace_back(z, size);
        for (int k = 1; k <= chords; ++k) {
            z -= size / chords * std::tan(tilt * (1.0 - 0.5 * (k - 0.5) / chords));
            wall.emplace_back(z, size * (chords - k) / chords);
        }
    }
    const double back = wall.back().x() - 5.0;
    std::vector<Vec2> outline(wall.rbegin(), wall.rend());
    outline.insert(outline.begin(), Vec2(back, 0));
    outline.insert(outline.end(), {Vec2(0, 10), Vec2(0, 30), Vec2(back, 30)});
    const Regions part{{Polyline::fromPoints(outline, true), {}}};
    const Regions bar = geom2d::subtract(rect(back, 0, 0, 30), rect(-20, 1, -1, 8.5), {1e-3});
    Bench b{plainInsert(nose)};
    TurnFinishParams p;
    p.side = tooling::TurningSide::Inside;
    p.inControl = inControl;
    const std::vector<Vec2> pass = lastCut(turnFinish({part, bar}, p, b.context()));
    REQUIRE(pass.size() > 2);
    const std::vector<Vec2> centre = noseCentres(pass, nose, inControl);

    const auto off = [&](const Vec2& q) { // the wall on either side of the axis
        double least = 1e9;
        for (std::size_t k = 0; k + 1 < wall.size(); ++k) {
            for (const Vec2& at : {q, Vec2(q.x(), -q.y())}) {
                const Vec2 leg = wall[k + 1] - wall[k];
                const double t = std::clamp((at - wall[k]).dot(leg) / leg.squaredNorm(), 0.0, 1.0);
                least = std::min(least, (at - wall[k] - t * leg).norm());
            }
        }
        return least;
    };
    const auto wallAt = [&](double r) {
        std::size_t k = 0;
        while (k + 2 < wall.size() && wall[k + 1].y() > r) {
            ++k;
        }
        const double t = (wall[k].y() - r) / (wall[k].y() - wall[k + 1].y());
        return wall[k].x() + t * (wall[k + 1].x() - wall[k].x());
    };
    double closest = 1e9, backwards = 0.0, inPart = 0.0;
    for (std::size_t k = 0; k + 1 < pass.size(); ++k) {
        const Vec2 goes = centre[k + 1] - centre[k];
        if (goes.dot(pass[k + 1] - pass[k]) < 0.0) {
            backwards = std::max(backwards, goes.norm());
        }
        for (int i = 0; i <= 200; ++i) {
            const Vec2 q = centre[k] + goes * i / 200.0;
            if (q.x() < -20.0) {
                closest = std::min(closest, off(q));
            }
            const Vec2 at = pass[k] + (pass[k + 1] - pass[k]) * i / 200.0;
            if (inControl && at.x() < -20.0 && at.x() < wallAt(at.y())) {
                inPart = std::max(inPart, off(at));
            }
        }
    }
    CHECK(closest > nose - 5e-3);
    CHECK(inPart < 5e-3);
    CHECK(backwards < 5e-3);
    CHECK(centre.back().y() == Approx(0.0).margin(0.02));
}

TEST_CASE("a face groove keeps the top of a ring in its floor (#623)", "[sim][lathe][turning]") {
    using namespace strategies;
    std::vector<Vec2> round;
    for (int k = 0; k <= 24; ++k) {
        const double a = kPi * k / 24.0;
        round.emplace_back(-1.5 * std::cos(a), -5.0 + 3.0 * std::sin(a));
    }
    // (Radius from the ring's middle, Z).
    const auto [shape, ring] = GENERATE_REF(table<std::string, std::vector<Vec2>>(
        {{"pointed", {{-1.5, -5}, {0, -2}, {1.5, -5}}},
         {"pointed, one side steeper", {{-2.5, -5}, {0, -2}, {0.5, -5}}},
         {"rounded", round},
         {"flat topped", {{-1.5, -5}, {-0.5, -2}, {0.5, -2}, {1.5, -5}}}}));
    const double middle = GENERATE(13.0, 14.2, 15.0);
    const double width = GENERATE(2.0, 3.0, 4.0);
    // In radius and along Z.
    const auto [across, along] = GENERATE(values<std::pair<double, double>>(
        {{0.0, 0.0}, {0.2, 0.2}, {0.5, 0.1}, {0.1, 0.6}, {-0.2, -0.2}, {-0.3, 0.2}, {0.2, -0.3}}));
    INFO(shape << ", middle " << middle << ", insert " << width << ", leave " << across << ", "
               << along);
    std::vector<Vec2> surface{{0, 0}, {10, 0}, {10, -5}}; // (radius, Z), from the axis out
    for (const Vec2& q : ring) {
        surface.emplace_back(middle + q.x(), q.y());
    }
    for (const Vec2& q : {Vec2(20, -5), Vec2(20, 0), Vec2(25, 0)}) {
        surface.push_back(q);
    }
    std::vector<Vec2> outline{{-20, 0}};
    for (const Vec2& q : surface) {
        outline.emplace_back(q.y(), q.x());
    }
    outline.emplace_back(-20, 25);
    const Regions part{{Polyline::fromPoints(outline, true), {}}};
    Bench b{groovingInsert()};
    b.tool.insert.width = width;
    TurnGrooveParams p;
    p.side = tooling::TurningSide::Face;
    p.stockToLeaveX = 2.0 * across;
    p.stockToLeaveZ = along;
    LatheStock stock(rect(-20, 0, 0, 25));
    const auto tp = turnGroove({part, stock.profile()}, p, b.context());
    CHECK(tp.warnings.empty());
    CHECK(cut(stock, b.tool, tp).empty());

    // The front of the part, and of the stock, at a radius.
    const auto highest = [](const std::vector<Vec2>& line, double r) {
        double z = -20.0;
        for (std::size_t i = 0; i + 1 < line.size(); ++i) {
            const Vec2& a = line[i];
            const Vec2& c = line[i + 1];
            if (std::min(a.x(), c.x()) <= r && r <= std::max(a.x(), c.x()) && a.x() != c.x()) {
                z = std::max(z, a.y() + (r - a.x()) / (c.x() - a.x()) * (c.y() - a.y()));
            }
        }
        return z;
    };
    std::vector<Vec2> left;
    for (const geom2d::Region& r : stock.profile()) {
        for (const Vec2& q : r.outer.discretize(1e-3)) {
            left.emplace_back(q.y(), q.x());
        }
        left.push_back(left.front());
    }
    double deepest = 0.0;
    for (double r = 10.0 + across + 0.0137; r < 20.0 - across; r += 0.0137) {
        double asked = highest(surface, r);
        for (int k = -20; k <= 20; ++k) {
            const double beside = highest(surface, r + k / 20.0 * across);
            asked = across > 0.0 ? std::max(asked, beside) : std::min(asked, beside);
        }
        deepest = std::max(deepest, asked + along - highest(left, r));
    }
    CHECK(deepest < 5e-3);
    if (across >= 0.0) {
        CHECK(highest(left, middle + 1e-4) == Approx(-2.0 + along).margin(5e-3));
    }
}

TEST_CASE("a finish under size along Z starts at the same diameter by any amount (#625)",
          "[sim][lathe][turning]") {
    using namespace strategies;
    // A front face, a straight bit and a steep taper: moved along Z as one, whatever the amount.
    const bool outside = GENERATE(true, false);
    const double nose = GENERATE(0.2, 0.8);
    const double way = outside ? 1.0 : -1.0;
    const double off = outside ? 0.0 : 40.0;
    Bench b{plainInsert(nose)};
    b.tool.insert.shape = "V";
    std::string others;
    for (const double slope : {55.0, 65.0, 75.0, 80.0, 85.0, 87.0}) {
        for (const double bit : {0.0, 0.02, 0.05, 0.1, 0.15}) {
            const double back = -bit - 2.0 / std::tan(degToRad(slope));
            std::vector<Vec2> points{Vec2(-30, off), Vec2(0, off), Vec2(0, 20.0)};
            if (bit > 0.0) {
                points.emplace_back(-bit, 20.0);
            }
            points.emplace_back(back, 20.0 + way * 2.0);
            points.emplace_back(-30, 20.0 + way * 2.0);
            if (!outside) {
                std::reverse(points.begin(), points.end());
            }
            const Regions part{{Polyline::fromPoints(points, true), {}}};
            const Regions stock = outside ? rect(-60, 0, 0, 26) : rect(-60, 0, 14, 40);
            std::optional<double> start;
            for (const double along : {-0.02, -0.025, -0.03, -0.035, -0.04, -0.05, -0.1, -0.3}) {
                TurnFinishParams p;
                p.side = outside ? tooling::TurningSide::Outside : tooling::TurningSide::Inside;
                p.stockToLeaveZ = along;
                const toolpath::Toolpath tp = turnFinish({part, stock}, p, b.context());
                const auto first = std::ranges::find_if(tp.moves, [](const toolpath::Move& m) {
                    return m.feedClass == toolpath::FeedClass::Cut;
                });
                REQUIRE(first != tp.moves.end());
                start = start.value_or(first->end.x());
                if (std::abs(first->end.x() - *start) > 0.005) {
                    others += " " + std::to_string(slope) + "/" + std::to_string(bit) + "/" +
                              std::to_string(along) + ":" + std::to_string(first->end.x());
                }
            }
        }
    }
    INFO((outside ? "outside" : "bore") << ", nose " << nose);
    CHECK(others == "");
}

TEST_CASE("in control a tiny straight bit in front of a taper is not cut into (#625)",
          "[sim][lathe][turning][noseComp]") {
    using namespace strategies;
    // The straight bit at the front, or none, and the taper or chamfer behind it (0: a 1 mm round).
    // Up to about the nose the corner is out of its reach, beyond that it isn't.
    const double bit = GENERATE(0.0, 0.005, 0.01, 0.015, 0.02, 0.05, 0.2, 0.4, 1.3);
    const double slope = GENERATE(0.0, 10.0, 20.0, 45.0, 75.0);
    const double nose = GENERATE(0.4, 1.2);
    const bool outside = GENERATE(true, false);
    const bool away = GENERATE(false, true);
    const double way = outside ? 1.0 : -1.0;
    const double length = 20.0;
    const bool round = slope == 0.0;
    const double run = round ? 1.0 : std::min(4.0, 2.0 / std::tan(degToRad(slope)));
    const double height = round ? 1.0 : run * std::tan(degToRad(slope));
    const auto at = [&](double z, double smaller) { // z from the end the pass starts at
        return Vec2(away ? -length - z : z, 20.0 - way * smaller);
    };
    const double off = outside ? 0.0 : 40.0;
    std::vector<Vec2> points{{at(-length, 0).x(), off}, {at(0, 0).x(), off}, at(0, height)};
    if (bit > 0.0) {
        points.push_back(at(-bit, height));
    }
    for (int k = 1; round && k < 60; ++k) {
        const double a = degToRad(90.0 * k / 60.0);
        points.push_back(at(-bit - 1.0 + std::cos(a), 1.0 - std::sin(a)));
    }
    points.push_back(at(-bit - run, 0));
    points.push_back(at(-length, 0));
    if (outside == away) {
        std::reverse(points.begin(), points.end());
    }
    const Regions part{{Polyline::fromPoints(points, true), {}}};
    // Roughed and faced: 0.5 mm is left on.
    const Regions bar =
        geom2d::intersect(geom2d::offset(part, 0.5, {1e-3}), rect(-length, 0, 0, 40), {1e-3});
    Bench b{isoTool(outside ? "SVJBR2525M16" : "A20S-SVUBR11", nose)};
    if (away) {
        b.tool.insert.hand = "L";
    }
    // How far out of the material the surface is, from the front back.
    const auto surface = [&](const Regions& regions) {
        std::vector<std::vector<Vec2>> lines;
        for (const auto& region : regions) {
            lines.push_back(region.outer.discretize(5e-4));
        }
        std::vector<double> out;
        for (double z = -0.0047; z > -run - 1.5; z -= 0.0107) {
            const double x = at(z, 0).x();
            double outermost = -1e9;
            for (const std::vector<Vec2>& line : lines) {
                for (std::size_t k = 0; k < line.size(); ++k) {
                    const Vec2& p = line[k];
                    const Vec2& q = line[(k + 1) % line.size()];
                    if (p.x() != q.x() && (p.x() - x) * (q.x() - x) <= 0.0) {
                        const double t = (x - p.x()) / (q.x() - p.x());
                        outermost = std::max(outermost, way * (p.y() + t * (q.y() - p.y())));
                    }
                }
            }
            out.push_back(outermost);
        }
        return out;
    };
    const auto finished = [&](bool inControl, double along) {
        TurnFinishParams p;
        p.side = outside ? tooling::TurningSide::Outside : tooling::TurningSide::Inside;
        p.inControl = inControl;
        p.awayFromChuck = away;
        p.stockToLeaveZ = along;
        LatheStock stock(bar);
        cut(stock, b.tool, tipPath(turnFinish({part, stock.profile()}, p, b.context()), b.tool));
        return surface(stock.profile());
    };
    const auto most = [](const std::vector<double>& a, const std::vector<double>& c) {
        double by = 0.0;
        for (std::size_t k = 0; k < a.size(); ++k) {
            by = std::max(by, a[k] - c[k]);
        }
        return by;
    };
    INFO((round ? "round" : std::to_string(slope) + " degrees")
         << " behind " << bit << " mm, nose " << nose << (outside ? "" : ", in a bore")
         << (away ? ", away" : ""));
    CHECK(most(surface(part), finished(true, 0.0)) < 2e-3);
    // Stock to leave (Z) makes and moves such a bit too: never deeper than in the computer.
    for (const double along : {0.0, -0.001, -0.002, -0.003, -0.004, -0.005, -0.0075, -0.01, -0.0125,
                               -0.015, -0.02, -0.025, -0.03, -0.035, -0.04, -0.045, -0.05}) {
        const std::vector<double> inComputer = finished(false, along);
        const std::vector<double> inControl = finished(true, along);
        INFO("Stock to leave (Z) " << along);
        CHECK(most(inComputer, inControl) < 0.01);
        if (along == 0.0) { // nor is more left on, but for the wider rounds
            CHECK(most(inControl, inComputer) < 0.03);
        }
        if (bit > 0.02) {
            break; // far longer than what (Z) moves it by
        }
    }
}

TEST_CASE("a finish under size along Z starts from the part's front (#619)",
          "[sim][lathe][turning]") {
    using namespace strategies;
    const bool outside = GENERATE(true, false);
    const bool inControl = GENERATE(false, true);
    const bool away = GENERATE(false, true);
    const double nose = GENERATE(0.4, 0.8);
    const double along = GENERATE(-0.3, -1.0);
    // The front as Z and how much smaller than 20 mm (or bigger, a bore) the radius is there.
    const auto [shape, front] =
        GENERATE(table<std::string, std::vector<Vec2>>({{"a square edge", {{0, 0}}},
                                                        {"a chamfer", {{0, 2}, {-2, 0}}},
                                                        {"a step", {{0, 3}, {-5, 3}, {-5, 0}}},
                                                        {"a taper", {{0, 4}, {-15, 0}}}}));
    INFO(shape << (outside ? ", outside" : ", in a bore") << (inControl ? ", in control" : "")
               << (away ? ", away" : "") << ", nose " << nose << ", Z " << along);
    const double length = 40.0;
    const auto at = [&](double z, double smaller) { // z from the end the pass starts at
        return Vec2(away ? -length - z : z, 20.0 + (outside ? -smaller : smaller));
    };
    const double off = outside ? 0.0 : 40.0;
    std::vector<Vec2> points{{at(-length, 0).x(), off}, {at(0, 0).x(), off}};
    for (const Vec2& q : front) {
        points.push_back(at(q.x(), q.y()));
    }
    points.push_back(at(-length, 0));
    if (outside == away) {
        std::reverse(points.begin(), points.end());
    }
    const Regions part{{Polyline::fromPoints(points, true), {}}};
    // Roughed and faced: 0.5 mm is left on.
    const Regions bar =
        geom2d::intersect(geom2d::offset(part, 0.5, {1e-3}), rect(-length, 0, 0, 40), {1e-3});
    Bench b{isoTool(outside ? "SVJBR2525M16" : "A20S-SVUBR11", nose)};
    if (away) {
        b.tool.insert.hand = "L";
    }
    TurnFinishParams p;
    p.side = outside ? tooling::TurningSide::Outside : tooling::TurningSide::Inside;
    p.inControl = inControl;
    p.awayFromChuck = away;
    p.stockToLeaveX = -0.6;
    p.stockToLeaveZ = along;
    LatheStock stock(bar);
    const TurnGeometry g{part, stock.profile()};
    const auto tp = turnFinish(g, p, b.context());
    REQUIRE(tp.moves.size() > 4);

    // The rapids stop at the Feed, 1 mm off the part.
    for (const toolpath::Move& m : tp.moves) {
        if (m.kind != toolpath::MoveKind::Rapid) {
            break;
        }
        CHECK((away ? -length - m.end.z() : m.end.z()) >= p.common.feed - 1e-6);
    }
    cut(stock, b.tool, tipPath(tp, b.tool));
    // From the front to where its first stretch is moved to, the first diameter less Stock to
    // leave.
    const double first = front.front().y() + 0.3;
    for (double z = -0.01; z > along; z -= 0.01) {
        const Vec2 q = at(z, first);
        const auto in = [&](double by) { // `by` further out of the material
            return std::any_of(stock.profile().begin(), stock.profile().end(), [&](const auto& r) {
                return r.contains(Vec2(q.x(), q.y() + (outside ? by : -by)));
            });
        };
        CHECK(in(-0.005));
        // The nose leaves its radius in the corner to a slope.
        CHECK_FALSE(in(0.1));
        if (shape == "a square edge") {
            CHECK_FALSE(in(0.005));
        }
    }
}

TEST_CASE("a finish under size along Z starts at a Z front that is set (#619)",
          "[sim][lathe][turning]") {
    using namespace strategies;
    const bool inControl = GENERATE(false, true);
    const Regions part = rect(-40, 0, 0, 20);
    Bench b{isoTool("SVJBR2525M16", 0.4)};
    TurnFinishParams p;
    p.inControl = inControl;
    p.stockToLeaveX = -0.6;
    p.stockToLeaveZ = -1.0;
    p.zRange.emplace();
    // At the part's front, in front of where Stock to leave has it, and behind that.
    const double front = GENERATE(0.0, -0.4, -1.0, -5.0);
    CAPTURE(inControl, front);
    p.zRange->front = front;
    // Nothing is left in front of it.
    const Regions bar =
        geom2d::unite(rect(-40, front, 0, 20.5), rect(front - 1, 0, 0, 18.5), {1e-3});
    const auto tp = turnFinish({part, bar}, p, b.context());
    // In both modes the nose's centre starts a nose radius in front of it: the tip right there.
    const toolpath::Toolpath tip = tipPath(tp, b.tool);
    const auto first = std::find_if(tip.moves.begin(), tip.moves.end(), [](const auto& m) {
        return m.feedClass == toolpath::FeedClass::Cut;
    });
    REQUIRE(first != tip.moves.end());
    REQUIRE(first != tip.moves.begin());
    CHECK(std::prev(first)->end.z() == Catch::Approx(front).margin(1e-6));
    LatheStock stock(bar);
    cut(stock, b.tool, tip);
    const auto in = [&](double z, double r) {
        return std::any_of(stock.profile().begin(), stock.profile().end(),
                           [&](const auto& region) { return region.contains(Vec2(z, r)); });
    };
    for (const double z : {front - 0.05, front - 0.5, front - 2.0}) {
        CHECK(in(z, 19.695));
        CHECK_FALSE(in(z, 19.705));
    }
}
