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
#include <cmath>
#include <limits>
#include <string>
#include <utility>
#include <vector>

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

namespace {

/// How far into the surface (behind the front face, height over the smallest radius) a finish In
/// control cuts once the control has offset its program by the nose; `asked` is what it is to cut.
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
    p.stockToLeave = leave;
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

/// `surface` moved in square to itself by -`leave`, inside and outside corners sharp.
std::vector<Vec2> underBy(const std::vector<Vec2>& surface, double leave) {
    std::vector<Vec2> out = surface;
    for (std::size_t n = 0; n < surface.size(); ++n) {
        const Vec2 in = n > 0 ? Vec2((surface[n] - surface[n - 1]).normalized()) : Vec2(1, 0);
        const Vec2 on =
            n + 1 < surface.size() ? Vec2((surface[n + 1] - surface[n]).normalized()) : Vec2(1, 0);
        const Vec2 a(-in.y(), in.x());
        const Vec2 b(-on.y(), on.x());
        out[n] += leave * (a + b) / (1.0 + a.dot(b));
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
        const double gone = -leave * (1.0 - std::tan(degToRad(45.0 - 0.5 * slope)));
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

TEST_CASE("steps outside what a pass cuts leave its points alone (#606)",
          "[sim][lathe][turning][noseComp]") {
    using namespace strategies;
    const bool inside = GENERATE(false, true);
    const double way = inside ? -1.0 : 1.0;
    // A step of 2 um at Z-5, which the pass follows, then a 5 mm shoulder at Z-12. Behind it steps
    // of 2 um that would become dips 0.3 mm under size, or none.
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
    p.stockToLeave = -0.3;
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
    CHECK_FALSE(small(points(true))); // smoothed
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
