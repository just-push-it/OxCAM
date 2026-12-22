// SPDX-FileCopyrightText: OxCAM contributors
// SPDX-License-Identifier: GPL-3.0-or-later
//
// Turning's Heights tab and Stock (#449, DL-0133): where the tool rapids and starts to feed, and
// how far in and along each operation cuts.

#include <ocam/foundation/Error.hpp>
#include <ocam/geom2d/Clip.hpp>
#include <ocam/sim/Lathe.hpp>
#include <ocam/sim/Simulate.hpp>
#include <ocam/strategies/Turning.hpp>
#include <ocam/tooling/TurningHolder.hpp>

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_string.hpp>

#include <algorithm>
#include <limits>

using namespace ocam;
using namespace ocam::sim;
using namespace ocam::strategies;
using Catch::Approx;
using Catch::Matchers::ContainsSubstring;
using geom2d::Polyline;
using geom2d::Regions;
using tooling::TurningSide;

namespace {

Regions rect(double z0, double z1, double r0, double r1) {
    return {{Polyline::rectangle(Vec2(z0, r0), Vec2(z1, r1)), {}}};
}

tooling::Tool insert(tooling::ToolType type) {
    tooling::Tool t = tooling::makeDefaultTool(type, 1);
    if (type == tooling::ToolType::TurningInsert) {
        t.insert.noseRadius = 0.4;
        t.insert.shape = "C";
        t.insert.inscribedCircle = 12.7;
    } else {
        t.insert.width = 3.0;
        t.insert.noseRadius = 0.2;
    }
    return t;
}

struct Bench {
    tooling::Tool tool;
    CancelToken cancel;
    NullProgress progress;
    Context context() {
        Feeds f;
        f.spindle = 1000.0 / 60.0;
        f.cut = 0.2 * f.spindle;
        f.plunge = 0.1 * f.spindle;
        f.lead = f.cut;
        f.partOffEnd = 0.1 * f.spindle;
        return Context{tool, f, {}, 0.002, cancel, progress};
    }
};

/// The rapids of `tp` that go through `stock`, which it cuts.
std::vector<Collision> cut(LatheStock& stock, const tooling::Tool& tool,
                           const toolpath::Toolpath& tp) {
    const auto side = tp.tipQuadrant == 2 ? TurningSide::Inside : TurningSide::Outside;
    std::vector<Collision> rapids;
    simulateTurning(stock, tooling::turningShape(tool, side).outline, tp, 0,
                    std::numeric_limits<std::size_t>::max(), nullptr, &rapids);
    return rapids;
}

/// The smallest and largest radius, and the furthest back Z, that `tp` cuts at.
struct Reach {
    double inner = std::numeric_limits<double>::infinity();
    double outer = 0.0;
    double back = std::numeric_limits<double>::infinity();
    int cuts = 0;
};
Reach reach(const toolpath::Toolpath& tp) {
    Reach r;
    for (const toolpath::Move& m : tp.moves) {
        if (m.feedClass == toolpath::FeedClass::Cut && m.kind != toolpath::MoveKind::Rapid) {
            r.inner = std::min(r.inner, m.end.x());
            r.outer = std::max(r.outer, m.end.x());
            r.back = std::min(r.back, m.end.z());
            ++r.cuts;
        }
    }
    return r;
}

/// The radius the first plunge of `tp` feeds from.
double plungeStart(const toolpath::Toolpath& tp) {
    Vec3 pos = tp.start;
    for (const toolpath::Move& m : tp.moves) {
        if (m.kind != toolpath::MoveKind::Rapid) {
            return pos.x();
        }
        pos = m.end;
    }
    return -1.0;
}

/// Whether two toolpaths move alike.
bool same(const toolpath::Toolpath& a, const toolpath::Toolpath& b) {
    return a.moves.size() == b.moves.size() &&
           std::equal(a.moves.begin(), a.moves.end(), b.moves.begin(),
                      [](const toolpath::Move& x, const toolpath::Move& y) {
                          return x.kind == y.kind && x.feedClass == y.feedClass &&
                                 (x.end - y.end).norm() < 1e-9;
                      });
}

/// Ø40 bar, a part stepped Ø20 to Z-30 and Ø30 behind it to Z-60.
Regions steppedShaft() {
    return geom2d::unite(rect(-30, 0, 0, 10), rect(-60, -30, 0, 15));
}
const Regions kBar = rect(-80, 1, 0, 20);

/// A tube Ø60, bored Ø40 to Z-30 and Ø30 behind it, from a Ø20 bore.
Regions steppedBore() {
    return geom2d::unite(rect(-30, 0, 20, 30), rect(-60, -30, 15, 30));
}
const Regions kTube = rect(-60, 1, 10, 30);

} // namespace

TEST_CASE("grooving starts from the whole or the remaining stock (#449)",
          "[sim][lathe][turning][heights]") {
    Bench b{insert(tooling::ToolType::GroovingInsert)};
    const auto geometry = [](const Regions& part, const Regions& whole, const Regions& left,
                             bool remaining) {
        TurnGeometry g{part, remaining ? left : whole};
        g.whole = whole;
        g.left = left;
        g.startsFromLeft = remaining;
        return g;
    };
    SECTION("outside: a turned Ø24.6 from Ø40 bar") {
        const Regions part = geom2d::subtract(rect(-60, 0, 0, 12), rect(-25, -19, 9, 13));
        const Regions left = rect(-60, 0, 0, 12.3);
        const Regions bar = rect(-60, 0, 0, 20);
        CHECK(plungeStart(turnGroove(geometry(part, bar, left, false), {}, b.context())) ==
              Approx(21.0));
        CHECK(plungeStart(turnGroove(geometry(part, bar, left, true), {}, b.context())) ==
              Approx(13.3));
        // Whole stock, but the feed from the remaining stock or at a diameter of the user's.
        TurnGrooveParams p;
        p.common.feedFrom = TurnFrom::Remaining;
        p.common.feed = 0.5;
        auto tp = turnGroove(geometry(part, bar, left, false), p, b.context());
        CHECK(plungeStart(tp) == Approx(12.8));
        LatheStock stock(left);
        CHECK(cut(stock, b.tool, tp).empty());
        p.common.feedFrom = TurnFrom::Value;
        p.common.feed = 14.0;
        CHECK(plungeStart(turnGroove(geometry(part, bar, left, false), p, b.context())) ==
              Approx(14.0));
        // Inside the stock that stands there: out of it, said.
        p.common.feed = 11.0;
        tp = turnGroove(geometry(part, bar, left, false), p, b.context());
        CHECK(plungeStart(tp) > 12.3);
        REQUIRE_FALSE(tp.warnings.empty());
        CHECK_THAT(tp.warnings[0], ContainsSubstring("the Feed at Ø22.000 is inside the stock"));
        LatheStock again(left);
        CHECK(cut(again, b.tool, tp).empty());
        // Further out than the clearance: feeding starts there.
        p.common.feed = 30.0;
        tp = turnGroove(geometry(part, bar, left, false), p, b.context());
        CHECK(plungeStart(tp) == Approx(21.0));
        REQUIRE(tp.warnings.size() == 1);
        CHECK_THAT(tp.warnings[0], ContainsSubstring("outside the Clearance"));
    }
    SECTION("inside: a bore Ø19.4 opened from Ø10") {
        const Regions part = geom2d::subtract(rect(-40, 0, 10, 20), rect(-25, -19, 9, 13));
        const Regions left = rect(-40, 0, 9.7, 20);
        const Regions tube = rect(-40, 0, 5, 20);
        TurnGrooveParams p;
        p.side = TurningSide::Inside;
        CHECK(plungeStart(turnGroove(geometry(part, tube, left, false), p, b.context())) ==
              Approx(4.0));
        const auto tp = turnGroove(geometry(part, tube, left, true), p, b.context());
        CHECK(plungeStart(tp) == Approx(8.7));
        LatheStock stock(left);
        CHECK(cut(stock, b.tool, tp).empty());
    }
    SECTION("only the grooves within the limits, no deeper than them") {
        const Regions part = geom2d::subtract(
            geom2d::subtract(rect(-60, 0, 0, 12), rect(-25, -19, 9, 13)), rect(-45, -39, 9, 13));
        const TurnGeometry g = geometry(part, rect(-60, 0, 0, 12), rect(-60, 0, 0, 12), false);
        TurnGrooveParams p;
        p.zRange = TurnZRange{std::nullopt, -30.0};
        p.limits.inner = 10.0;
        const Reach r = reach(turnGroove(g, p, b.context()));
        CHECK(r.back == Approx(-25.0));
        CHECK(r.inner == Approx(10.0));
        p.zRange = TurnZRange{-30.0, -35.0};
        const auto none = turnGroove(g, p, b.context());
        CHECK(none.moves.empty());
        REQUIRE(none.warnings.size() == 1);
        CHECK_THAT(none.warnings[0], ContainsSubstring("no grooves between the limits"));
    }
    SECTION("inside, a groove outside the limits does not ask for a bore as far in as it is") {
        // Drilled Ø20 to Z-30; the back groove is behind the hole.
        const Regions part = geom2d::subtract(
            geom2d::subtract(rect(-60, 0, 10, 20), rect(-25, -19, 9, 13)), rect(-50, -44, 9, 13));
        const Regions drilled = geom2d::subtract(rect(-60, 0, 0, 20), rect(-30, 1, -1, 10));
        const TurnGeometry g = geometry(part, drilled, drilled, false);
        TurnGrooveParams p;
        p.side = TurningSide::Inside;
        CHECK_THROWS_WITH(turnGroove(g, p, b.context()), ContainsSubstring("needs a bore"));
        p.zRange = TurnZRange{std::nullopt, -28.0};
        const auto tp = turnGroove(g, p, b.context());
        CHECK(reach(tp).back == Approx(-25.0));
        LatheStock stock(drilled);
        CHECK(cut(stock, b.tool, tp).empty());
        // None left between the limits: said, not the bore.
        p.zRange = TurnZRange{-30.0, -35.0};
        const auto none = turnGroove(g, p, b.context());
        CHECK(none.moves.empty());
        REQUIRE(none.warnings.size() == 1);
        CHECK_THAT(none.warnings[0], ContainsSubstring("no grooves between the limits"));
    }
}

TEST_CASE("a bar standing in front of the part is not rapided through (#449)",
          "[sim][lathe][turning][heights]") {
    // Not faced: the stock's front at Z6, the part's at Z0.
    const auto clean = [](Bench& b, const Regions& left, const toolpath::Toolpath& tp) {
        LatheStock stock(left);
        CHECK(reach(tp).cuts > 0);
        for (const Collision& hit : cut(stock, b.tool, tp)) {
            FAIL_CHECK("move " << hit.firstMove << " at " << hit.position.transpose());
        }
    };
    Bench turning{insert(tooling::ToolType::TurningInsert)};
    SECTION("finishing outside") {
        const Regions left = geom2d::unite(rect(-29.7, 6, 0, 10.3), rect(-80, -29.7, 0, 15.3));
        const auto tp = turnFinish({steppedShaft(), left}, {}, turning.context());
        clean(turning, left, tp);
        REQUIRE(tp.warnings.size() == 1);
        CHECK_THAT(tp.warnings[0], ContainsSubstring("the Feed at Z1.000 is inside the stock"));
    }
    SECTION("finishing a bore, narrower in front of the part or as wide") {
        for (const double r : {19.7, 20.0}) {
            INFO(r);
            const Regions left = geom2d::unite(rect(-30, 6, r, 30), rect(-60, -30, 14.7, 30));
            TurnFinishParams p;
            p.side = TurningSide::Inside;
            clean(turning, left, turnFinish({steppedBore(), left}, p, turning.context()));
        }
    }
    SECTION("roughing a chamfered end, outside and in a bore") {
        const Regions shaft{
            {Polyline::fromPoints({Vec2(-60, 0), Vec2(0, 0), Vec2(0, 8), Vec2(-2, 10),
                                   Vec2(-30, 10), Vec2(-30, 15), Vec2(-60, 15)},
                                  true),
             {}}};
        const Regions bore{
            {Polyline::fromPoints(
                 {Vec2(-60, 20), Vec2(-2, 20), Vec2(0, 22), Vec2(0, 30), Vec2(-60, 30)}, true),
             {}}};
        const Regions bar = rect(-80, 6, 0, 20);
        const Regions tube = rect(-60, 6, 10, 30);
        for (const double depth : {1.0, 2.0, 3.0}) {
            INFO(depth);
            TurnRoughParams p;
            p.depthOfCut = depth;
            p.backLimit = 1.0;
            clean(turning, bar, turnRough({shaft, bar}, p, turning.context()));
            p.side = TurningSide::Inside;
            clean(turning, tube, turnRough({bore, tube}, p, turning.context()));
        }
    }
    SECTION("roughing across, from its last pass to the one along the profile") {
        // Faced already: the last pass is behind the shoulder, the profile starts below it.
        const Regions part = geom2d::unite(rect(-20, 0, 0, 8), rect(-60, -20, 0, 18));
        const Regions bar = rect(-60, 0, 0, 20);
        TurnRoughParams p;
        p.across = true;
        p.backLimit = 1.0;
        clean(turning, bar, turnRough({part, bar}, p, turning.context()));
    }
    SECTION("grooving a bore") {
        Bench b{insert(tooling::ToolType::GroovingInsert)};
        const Regions part = geom2d::subtract(rect(-40, 0, 10, 20), rect(-25, -19, 9, 13));
        const Regions left = rect(-40, 6, 9.7, 20);
        TurnGrooveParams p;
        p.side = TurningSide::Inside;
        clean(b, left, turnGroove({part, left}, p, b.context()));
        // Both fronts at Z0: in front of them as before.
        const Regions faced = rect(-40, 0, 9.7, 20);
        const auto tp = turnGroove({part, faced}, p, b.context());
        REQUIRE_FALSE(tp.moves.empty());
        CHECK(tp.moves.front().end.z() == Approx(1.0));
    }
    SECTION("threading") {
        Bench b{insert(tooling::ToolType::ThreadingInsert)};
        TurnThreadParams p;
        p.pitch = 1.5;
        p.length = 15.0;
        p.side = TurningSide::Inside;
        // Its run-up starts inside the bore in front of the part.
        const auto threads = [](const toolpath::Toolpath& tp) {
            return std::any_of(tp.moves.begin(), tp.moves.end(), [](const toolpath::Move& m) {
                return m.kind != toolpath::MoveKind::Rapid;
            });
        };
        const auto diagonals = [](const toolpath::Toolpath& tp, double front) {
            int through = 0;
            Vec3 pos = tp.start;
            for (const toolpath::Move& m : tp.moves) {
                const bool slanted =
                    std::abs(m.end.x() - pos.x()) > 1e-6 && std::abs(m.end.z() - pos.z()) > 1e-6;
                through += slanted && std::min(m.end.z(), pos.z()) < front ? 1 : 0;
                pos = m.end;
            }
            return through;
        };
        const Regions part = geom2d::subtract(rect(-60, 0, 9.2, 20), rect(-40, -20, 9, 13));
        const Regions left = geom2d::unite(part, rect(0, 6, 9.2, 20));
        const auto front = turnThread({part, left}, p, b.context());
        CHECK(threads(front));
        CHECK(diagonals(front, 6.0) == 0);
        CHECK(std::any_of(front.warnings.begin(), front.warnings.end(), [](const std::string& w) {
            return w.find("where the thread run-up starts") != std::string::npos;
        }));
        // Left hand, from the relief groove behind it, also on a faced part.
        p.leftHand = true;
        p.length = 19.0;
        const auto back = turnThread({part, part}, p, b.context());
        CHECK(threads(back));
        CHECK(diagonals(back, 0.0) == 0);
        // Faced, right hand: straight to the run-up as before, and nothing to say.
        p.leftHand = false;
        const auto faced = turnThread({part, part}, p, b.context());
        CHECK(faced.moves.front().end.z() == Approx(4.5));
        CHECK(faced.warnings.empty());
    }
}

TEST_CASE("rough turning between diameters (#449)", "[sim][lathe][turning][heights]") {
    Bench b{insert(tooling::ToolType::TurningInsert)};
    TurnRoughParams p;
    p.depthOfCut = 2.0;
    p.stockToLeave = 0.0;
    SECTION("down to the bar less 0.25, exactly") {
        p.limits.inner = 20.0 - 0.125;
        for (const bool across : {false, true}) {
            p.across = across;
            const auto tp = turnRough({steppedShaft(), kBar}, p, b.context());
            const Reach r = reach(tp);
            REQUIRE(r.cuts > 0);
            CHECK(r.inner == Approx(19.875).margin(0.41)); // across: with the nose's radius
            CHECK(r.inner >= 19.875 - 1e-6);
            LatheStock stock(kBar);
            CHECK(cut(stock, b.tool, tp).empty());
            if (!across) {
                CHECK(r.inner == Approx(19.875));
            }
        }
    }
    SECTION("the first pass starts from the outer limit, with nothing left outside it") {
        TurnGeometry g{steppedShaft(), kBar};
        g.whole = kBar;
        g.left = geom2d::unite(rect(-29, 1, 0, 14), rect(-80, -29, 0, 20));
        p.zRange = TurnZRange{std::nullopt, -28.0};
        p.limits.outer = 14.0;
        const auto tp = turnRough(g, p, b.context());
        CHECK(reach(tp).outer <= 14.0 + 1e-6);
        LatheStock stock(g.left);
        CHECK(cut(stock, b.tool, tp).empty());
        // The collar behind it still in the bar's skin, the front turned: that is no reason to
        // refuse.
        p.zRange.reset();
        const auto whole = turnRough(g, p, b.context());
        CHECK(reach(whole).outer <= 14.0 + 1e-6);
        LatheStock again(g.left);
        CHECK(cut(again, b.tool, whole).empty());
        g.left = kBar;
        CHECK_THROWS_WITH(turnRough(g, p, b.context()),
                          ContainsSubstring("stands outside the Outer limit"));
    }
    SECTION("a bore, outwards") {
        p.side = TurningSide::Inside;
        p.limits.outer = 17.0;
        const auto tp = turnRough({steppedBore(), kTube}, p, b.context());
        const Reach r = reach(tp);
        REQUIRE(r.cuts > 0);
        CHECK(r.outer == Approx(17.0));
        LatheStock stock(kTube);
        CHECK(cut(stock, b.tool, tp).empty());
        p.limits = {.outer = std::nullopt, .inner = 12.0};
        CHECK_THROWS_WITH(turnRough({steppedBore(), kTube}, p, b.context()),
                          ContainsSubstring("stands inside the Inner limit"));
    }
    SECTION("only a Z back, behind the part's end, is cut as set") {
        p.zRange = TurnZRange{std::nullopt, -70.0};
        const auto tp = turnRough({steppedShaft(), kBar}, p, b.context());
        CHECK(reach(tp).back == Approx(-70.0).margin(0.5));
        LatheStock stock(kBar);
        CHECK(cut(stock, b.tool, tp).empty());
    }
}

TEST_CASE("finish turning between diameters (#449)", "[sim][lathe][turning][heights]") {
    Bench b{insert(tooling::ToolType::TurningInsert)};
    TurnFinishParams p;
    SECTION("outside") {
        const Regions left = geom2d::unite(rect(-29.7, 0.3, 0, 10.3), rect(-80, -29.7, 0, 15.3));
        const TurnGeometry g{steppedShaft(), left};
        p.limits.inner = 12.0;
        const auto big = turnFinish(g, p, b.context());
        CHECK(reach(big).inner >= 12.0 - 1e-6);
        CHECK(reach(big).outer == Approx(15.0));
        LatheStock a(left);
        CHECK(cut(a, b.tool, big).empty());
        p.limits = {.outer = 12.0, .inner = std::nullopt};
        const auto small = turnFinish(g, p, b.context());
        CHECK(reach(small).outer <= 12.0 + 1e-6);
        CHECK(reach(small).cuts > 0);
        LatheStock c(left);
        CHECK(cut(c, b.tool, small).empty());
        // Under the bar, with the Ø20 still in it: refused.
        CHECK_THROWS_WITH(turnFinish({steppedShaft(), kBar}, p, b.context()),
                          ContainsSubstring("stands outside the Outer limit"));
    }
    SECTION("inside") {
        p.side = TurningSide::Inside;
        const Regions left = geom2d::unite(rect(-29.7, 0.3, 19.7, 30), rect(-60, -29.7, 14.7, 30));
        const TurnGeometry g{steppedBore(), left};
        p.limits.outer = 18.0;
        const auto narrow = turnFinish(g, p, b.context());
        CHECK(reach(narrow).outer <= 18.0 + 1e-6);
        CHECK(reach(narrow).cuts > 0);
        LatheStock a(left);
        CHECK(cut(a, b.tool, narrow).empty());
    }
}

TEST_CASE("facing's heights read along Z (#449)", "[sim][lathe][turning][heights]") {
    Bench b{insert(tooling::ToolType::TurningInsert)};
    const Regions bar = rect(-80, 6, 0, 20);
    TurnFaceParams p;
    p.depthOfCut = 1.0;
    p.back = 2.0;
    auto tp = turnFace({steppedShaft(), bar}, p, b.context());
    CHECK(reach(tp).back == Approx(2.0));
    LatheStock stock(bar);
    CHECK(cut(stock, b.tool, tp).empty());
    p.front = 4.0;
    CHECK_THROWS_WITH(turnFace({steppedShaft(), bar}, p, b.context()),
                      ContainsSubstring("in front of the Z front"));
}

TEST_CASE("clearances of the user's never rapid through stock (#449)",
          "[sim][lathe][turning][heights]") {
    // Turned to Ø20.6 up to Z-29.7, the Ø40 bar behind it.
    TurnGeometry g{steppedShaft(), kBar};
    g.whole = kBar;
    g.left = geom2d::unite(rect(-29.7, 0.3, 0, 10.3), rect(-80, -29.7, 0, 20));
    TurnCommon c;
    c.clearanceFrom = TurnFrom::Part;
    c.clearance = 0.5;
    const auto check = [&](Bench& b, const toolpath::Toolpath& tp) {
        LatheStock stock(g.left);
        CHECK(cut(stock, b.tool, tp).empty());
        CHECK(std::any_of(tp.warnings.begin(), tp.warnings.end(), [](const std::string& w) {
            return w.find("the Clearance at") != std::string::npos;
        }));
    };
    Bench turning{insert(tooling::ToolType::TurningInsert)};
    TurnRoughParams rough;
    rough.common = c;
    rough.depthOfCut = 2.0;
    check(turning, turnRough(g, rough, turning.context()));
    TurnFinishParams finish;
    finish.common = c;
    check(turning, turnFinish(g, finish, turning.context()));
    Bench parting{insert(tooling::ToolType::PartingInsert)};
    TurnPartOffParams off;
    off.common = c;
    off.common.feedFrom = TurnFrom::Part;
    check(parting, turnPartOff(g, off, parting.context()));
}

TEST_CASE("a blind bore's bottom is no stock in the way of the clearance (#449)",
          "[sim][lathe][turning][heights]") {
    Bench b{insert(tooling::ToolType::TurningInsert)};
    TurnGeometry g;
    g.part = geom2d::subtract(rect(-60, 0, 0, 30), rect(-30, 1, -1, 12));
    g.stock = geom2d::subtract(rect(-60, 1, 0, 30), rect(-29.5, 2, -1, 8));
    g.whole = g.stock;
    g.left = g.stock;
    const auto movedOut = [](const toolpath::Toolpath& tp) {
        return std::any_of(tp.warnings.begin(), tp.warnings.end(), [](const std::string& w) {
            return w.find("moved out") != std::string::npos;
        });
    };
    TurnRoughParams rough;
    rough.side = TurningSide::Inside;
    rough.depthOfCut = 2.0;
    const auto usual = turnRough(g, rough, b.context());
    rough.common.clearanceFrom = TurnFrom::Remaining;
    const auto left = turnRough(g, rough, b.context());
    CHECK_FALSE(movedOut(left));
    CHECK(same(usual, left));
    // 5 mm a side off the Ø24 bore of the part, clear of the Ø16 it starts from.
    rough.common.clearanceFrom = TurnFrom::Part;
    rough.common.clearance = 5.0;
    const auto part = turnRough(g, rough, b.context());
    CHECK_FALSE(movedOut(part));
    CHECK(part.moves.front().end.x() == Approx(7.0));
    TurnFinishParams finish;
    finish.side = TurningSide::Inside;
    finish.common.clearanceFrom = TurnFrom::Remaining;
    CHECK_FALSE(movedOut(turnFinish(g, finish, b.context())));
}

TEST_CASE("the turning parameters' heights (#449)", "[sim][lathe][turning][heights]") {
    TurnGeometry g{steppedShaft(), kBar};
    SECTION("nothing is limited by default, and the Stock is as before but grooving's") {
        for (const char* type : {"turn_face", "turn_rough", "turn_finish", "turn_groove",
                                 "turn_thread", "turn_partoff", "turn_soft_jaws"}) {
            INFO(type);
            const TurnPlacedLimits l = turnLimits(type, Json::object(), g);
            CHECK_FALSE(l.zRange);
            CHECK_FALSE(l.radii.any());
            const std::string_view id = type;
            CHECK(turnWorksOnStockLeft(type, Json::object()) == (id == "turn_finish"));
            // Those that come in close to the part look at what stands in front of it.
            CHECK(turnReadsStockLeft(type, Json::object()) ==
                  (id == "turn_finish" || id == "turn_rough" || id == "turn_thread"));
        }
        CHECK(turnReadsStockLeft("turn_groove", Json{{"side", "inside"}}));
        CHECK(turnWorksOnStockLeft("turn_groove", Json{{"stock", "remaining"}}));
        CHECK(turnWorksOnStockLeft("turn_rough", Json{{"z_back_from", "value"}}));
        CHECK_FALSE(
            turnWorksOnStockLeft("turn_rough", Json{{"z_back_from", "value"}, {"stock", "whole"}}));
        CHECK(turnReadsStockLeft("turn_partoff", Json{{"feed_from", "remaining"}}));
        CHECK(turnReadsStockLeft("turn_rough", Json{{"inner_from", "stock"}}));
    }
    SECTION("diameters, off the surface the operation cuts") {
        const auto at = [&](const char* type, const Json& values) {
            return turnLimits(type, values, g).radii;
        };
        CHECK(*at("turn_rough", {{"inner_from", "stock"}, {"inner_offset", -0.25}}).inner ==
              Approx(19.875));
        CHECK(*at("turn_rough", {{"inner_offset", 2.0}}).inner == Approx(11.0));
        CHECK(*at("turn_rough", {{"outer_from", "part"}}).outer == Approx(15.0));
        CHECK(*at("turn_finish", {{"outer_from", "value"}, {"outer_offset", 25.0}}).outer ==
              Approx(12.5));
        CHECK_THROWS_WITH(at("turn_rough", {{"outer_from", "value"}, {"outer_offset", 0.0}}),
                          ContainsSubstring("larger than the Inner limit"));
        g = {steppedBore(), kTube};
        const auto bore = [&](Json values) {
            values["side"] = "inside";
            return at("turn_rough", values);
        };
        CHECK(*bore({{"outer_from", "stock"}, {"outer_offset", 0.25}}).outer == Approx(10.125));
        CHECK(*bore({{"inner_from", "part"}}).inner == Approx(15.0));
        CHECK(*bore({{"outer_offset", -1.0}}).outer == Approx(19.5));
    }
    SECTION("Z from either end of the part") {
        const auto range =
            turnLimits("turn_rough", {{"z_front_offset", -5.0}, {"z_back_offset", 10.0}}, g).zRange;
        REQUIRE(range);
        CHECK(*range->front == Approx(-5.0));
        CHECK(*range->back == Approx(-50.0));
        CHECK_THROWS_WITH(turnLimits("turn_rough", {{"z_back_offset", 100.0}}, g),
                          ContainsSubstring("must be in front of its back"));
    }
    const Json rpm{{"css", false}};
    tooling::CuttingPreset preset;
    preset.axialDepth = 2.0;
    SECTION("the clearance is on the diameter, along Z for facing and face grooves") {
        CHECK(turnRoughParams(rpm, &preset).common.clearance == Approx(1.0));
        CHECK(turnFaceParams(rpm, &preset).common.clearance == Approx(1.0));
        const Json face{{"css", false}, {"side", "face"}};
        CHECK(turnGrooveParams(face, nullptr).common.feed == Approx(1.0));
        CHECK(turnGrooveParams(rpm, nullptr).common.feed == Approx(1.0));
        const Json bore{{"css", false}, {"side", "inside"}};
        CHECK(turnFinishParams(bore, nullptr).common.clearanceFrom == TurnFrom::Part);
        CHECK(turnFinishParams(rpm, nullptr).common.clearanceFrom == TurnFrom::Remaining);
    }
    SECTION("a saved Clearance and Z range") {
        Json v{{"css", false},
               {"clearance", 1.5},
               {"z_range", "limited"},
               {"z_front", -5.0},
               {"z_back", -30.0}};
        CHECK(adoptTurningHeights("turn_rough", v));
        CHECK(v == Json{{"css", false},
                        {"clearance_offset", 3.0},
                        {"feed_offset", 3.0},
                        {"z_front_from", "value"},
                        {"z_front_offset", -5.0},
                        {"z_back_from", "value"},
                        {"z_back_offset", -30.0}});
        CHECK_FALSE(adoptTurningHeights("turn_rough", v));
        Json whole{{"z_range", "whole"}, {"z_front", -5.0}};
        CHECK(adoptTurningHeights("turn_finish", whole));
        CHECK(whole == Json::object());
        Json face{{"clearance", 2.0}};
        CHECK(adoptTurningHeights("turn_face", face));
        CHECK(face == Json{{"clearance_offset", 2.0}});
        Json mill{{"clearance", 2.0}};
        CHECK_FALSE(adoptTurningHeights("swarf5x", mill));
    }
    SECTION("the defaults written out cut the same") {
        Bench b{insert(tooling::ToolType::TurningInsert)};
        TurnRoughParams p = turnRoughParams(rpm, &preset);
        TurnRoughParams bare;
        bare.depthOfCut = 2.0;
        bare.stockToLeave = p.stockToLeave;
        bare.retract = p.retract;
        bare.profilePass = p.profilePass;
        bare.common.surfaceSpeed = p.common.surfaceSpeed;
        CHECK(same(turnRough(g, p, b.context()), turnRough(g, bare, b.context())));
    }
}
