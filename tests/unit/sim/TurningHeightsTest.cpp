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
#include <catch2/generators/catch_generators.hpp>
#include <catch2/matchers/catch_matchers_string.hpp>

#include <algorithm>
#include <limits>
#include <map>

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

/// Where `tp` first feeds from.
Vec3 feedStart(const toolpath::Toolpath& tp) {
    Vec3 pos = tp.start;
    for (const toolpath::Move& m : tp.moves) {
        if (m.kind != toolpath::MoveKind::Rapid) {
            return pos;
        }
        pos = m.end;
    }
    return Vec3::Constant(-1.0);
}
/// The radius the first plunge of `tp` feeds from.
double plungeStart(const toolpath::Toolpath& tp) {
    return feedStart(tp).x();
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
        // Inside the stock that stands there: used as set, said.
        p.common.feed = 11.0;
        tp = turnGroove(geometry(part, bar, left, false), p, b.context());
        CHECK(plungeStart(tp) == Approx(11.0));
        REQUIRE(tp.warnings.size() == 1);
        CHECK_THAT(tp.warnings[0], ContainsSubstring("the Feed at Ø22.000 is inside the stock"));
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

TEST_CASE("roughing across goes back in front of the part before the profile (#449)",
          "[sim][lathe][turning][heights]") {
    // Faced already: the last pass is behind the shoulder, the profile starts below it.
    Bench b{insert(tooling::ToolType::TurningInsert)};
    const Regions part = geom2d::unite(rect(-20, 0, 0, 8), rect(-60, -20, 0, 18));
    const Regions bar = rect(-60, 0, 0, 20);
    TurnRoughParams p;
    p.across = true;
    p.backLimit = 1.0;
    const auto tp = turnRough({part, bar}, p, b.context());
    CHECK(reach(tp).cuts > 0);
    LatheStock stock(bar);
    CHECK(cut(stock, b.tool, tp).empty());
}

TEST_CASE("rough turning between diameters (#449)", "[sim][lathe][turning][heights]") {
    Bench b{insert(tooling::ToolType::TurningInsert)};
    TurnRoughParams p;
    p.depthOfCut = 2.0;
    p.stockToLeaveX = 0.0;
    p.stockToLeaveZ = 0.0;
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
                          ContainsSubstring("stock is left outside the Outer limit"));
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
                          ContainsSubstring("stock is left inside the Inner limit"));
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
                          ContainsSubstring("stock is left outside the Outer limit"));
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

TEST_CASE("a clearance inside the stock is used as set (#449)", "[sim][lathe][turning][heights]") {
    // Turned to Ø20.6 up to Z-29.7, the Ø40 bar behind it.
    TurnGeometry g{steppedShaft(), kBar};
    g.whole = kBar;
    g.left = geom2d::unite(rect(-29.7, 0.3, 0, 10.3), rect(-80, -29.7, 0, 20));
    TurnCommon c;
    c.clearanceFrom = TurnFrom::Part;
    c.clearance = 0.5;
    const auto check = [&](const toolpath::Toolpath& tp) {
        // Ø31, where the Ø40 bar stands.
        CHECK(std::any_of(tp.moves.begin(), tp.moves.end(), [](const toolpath::Move& m) {
            return m.kind == toolpath::MoveKind::Rapid && std::abs(m.end.x() - 15.5) < 1e-9;
        }));
        CHECK(std::any_of(tp.warnings.begin(), tp.warnings.end(), [](const std::string& w) {
            return w.find("the Clearance at") != std::string::npos;
        }));
    };
    Bench turning{insert(tooling::ToolType::TurningInsert)};
    TurnRoughParams rough;
    rough.common = c;
    rough.depthOfCut = 2.0;
    check(turnRough(g, rough, turning.context()));
    TurnFinishParams finish;
    finish.common = c;
    check(turnFinish(g, finish, turning.context()));
    Bench parting{insert(tooling::ToolType::PartingInsert)};
    TurnPartOffParams off;
    off.common = c;
    off.common.feedFrom = TurnFrom::Part;
    check(turnPartOff(g, off, parting.context()));
    // An inside thread's, 1 mm into the wall of its Ø20 bore.
    Bench threading{insert(tooling::ToolType::ThreadingInsert)};
    TurnGeometry tube{rect(-60, 0, 10, 30), rect(-60, 0, 10, 30)};
    tube.whole = tube.left = tube.stock;
    TurnThreadParams thread;
    thread.side = TurningSide::Inside;
    thread.pitch = 1.5;
    thread.length = 15.0;
    thread.common.clearance = -1.0;
    const auto tp = turnThread(tube, thread, threading.context());
    CHECK(tp.moves.front().end.x() == Approx(11.0));
    CHECK_THAT(tp.warnings.at(0), ContainsSubstring("the Clearance at Ø22.000 is inside"));
}

TEST_CASE("a default height that goes through the stock is said too (#449)",
          "[sim][lathe][turning][heights]") {
    Bench b{insert(tooling::ToolType::TurningInsert)};
    const auto geometry = [](const Regions& part, const Regions& stock) {
        TurnGeometry g{part, stock};
        g.whole = g.left = stock;
        g.startsFromLeft = true;
        return g;
    };
    const auto says = [](const toolpath::Toolpath& tp, const std::string& what) {
        return std::any_of(tp.warnings.begin(), tp.warnings.end(),
                           [&](const std::string& w) { return w.find(what) != std::string::npos; });
    };
    const Regions tube = rect(-60, 0, 10, 30);
    TurnFinishParams p;
    SECTION("outside, 3 mm of the bar in front of the part") {
        CHECK(says(turnFinish(geometry(steppedShaft(), rect(-80, 3, 0, 20)), p, b.context()),
                   "the Feed at Z1.000 is inside the stock, which sticks out to Z3.000"));
        CHECK(turnFinish(geometry(steppedShaft(), rect(-80, 0.5, 0, 20)), p, b.context())
                  .warnings.empty());
    }
    SECTION("inside") {
        p.side = TurningSide::Inside;
        // A bore 3 mm a side narrower: fed through from in front of it.
        CHECK(turnFinish(geometry(tube, rect(-60, 0, 7, 30)), p, b.context()).warnings.empty());
        CHECK(says(turnFinish(geometry(tube, rect(-60, 3, 7, 30)), p, b.context()),
                   "the Feed at Z1.000 is inside"));
        // Along that bore to a Z front.
        p.zRange = TurnZRange{-30.0, -40.0};
        const Regions stepped = geom2d::unite(rect(-60, -10, 10, 30), rect(-10, 0, 7, 30));
        CHECK(says(turnFinish(geometry(tube, stepped), p, b.context()),
                   "the Clearance at Ø18.000 is inside the stock, which sticks out to Ø14.000"));
    }
}

TEST_CASE(
    "a bar that sticks out in front of the part is said where the rapids go through it (#449)",
    "[sim][lathe][turning][heights]") {
    const auto geometry = [](const Regions& part, const Regions& stock) {
        TurnGeometry g{part, stock};
        g.whole = g.left = stock;
        return g;
    };
    // What a toolpath says of rapids through the stock, and whether they do go through it.
    const auto check = [](Bench& b, const toolpath::Toolpath& tp, const Regions& bar,
                          const std::string& said) {
        LatheStock stock(bar);
        CHECK(cut(stock, b.tool, tp).empty() == said.empty());
        std::vector<std::string> about;
        for (const std::string& w : tp.warnings) {
            if (w.find("which sticks out to") != std::string::npos) {
                about.push_back(w);
            }
        }
        CHECK(about == (said.empty() ? std::vector<std::string>{} : std::vector{said}));
    };
    const Regions tube = geom2d::subtract(rect(-40, 0, 10, 20), rect(-25, -19, 9, 13));
    SECTION("Rough's profile pass") {
        Bench b{insert(tooling::ToolType::TurningInsert)};
        TurnRoughParams p;
        p.across = GENERATE(false, true);
        CAPTURE(p.across);
        p.stockToLeaveX = 0.6;
        p.stockToLeaveZ = 0.3;
        p.backLimit = 1.0;
        // The passes leave a core in front of the part, wider than the profile starts at.
        const Regions part =
            geom2d::unite({{Polyline::fromPoints({{-1, 0}, {0, 0}, {0, 9}, {-1, 13}}, true), {}}},
                          geom2d::unite(rect(-30, -1, 0, 13), rect(-60, -30, 0, 15)));
        const Regions proud = rect(-80, 4, 0, 20);
        const Regions flush = rect(-80, 0, 0, 20);
        check(b, turnRough(geometry(part, proud), p, b.context()), proud,
              "the Feed at Z1.300 is inside the stock, which sticks out to Z4.000");
        check(b, turnRough(geometry(part, flush), p, b.context()), flush, "");
    }
    SECTION("a thread's run-up") {
        Bench b{insert(tooling::ToolType::ThreadingInsert)};
        TurnThreadParams p;
        p.pitch = 1.5;
        p.length = 15.0;
        const Regions rod = rect(-60, 0, 0, 10);
        const Regions proud = rect(-60, 6, 0, 10);
        check(b, turnThread(geometry(rod, proud), p, b.context()), proud,
              "the run-up at Z4.500 goes through the stock, which sticks out to Z6.000");
        check(b, turnThread(geometry(rod, rod), p, b.context()), rod, "");
    }
    SECTION("an inside groove's way in") {
        Bench b{insert(tooling::ToolType::GroovingInsert)};
        TurnGrooveParams p;
        p.side = TurningSide::Inside;
        const Regions proud = rect(-40, 3, 10, 20);
        const Regions flush = rect(-40, 0, 10, 20);
        check(b, turnGroove(geometry(tube, proud), p, b.context()), proud,
              "the Clearance at Z1.000 is inside the stock, which sticks out to Z3.000");
        check(b, turnGroove(geometry(tube, flush), p, b.context()), flush, "");
    }
}

TEST_CASE("roughing behind a Z front comes as close as its Clearance is set (#449)",
          "[sim][lathe][turning][heights]") {
    // The first step turned to size, the second not yet.
    TurnGeometry g{steppedShaft(), kBar};
    g.whole = kBar;
    g.left = geom2d::unite(rect(-30, 0, 0, 10), rect(-80, -30, 0, 18));
    Bench b{insert(tooling::ToolType::TurningInsert)};
    TurnRoughParams p;
    p.depthOfCut = 2.0;
    p.zRange = TurnZRange{-30.0, -50.0};
    p.across = GENERATE(false, true);
    for (const double gap : {2.0, 1.0, 0.3, 0.0, -1.0}) {
        INFO("across " << p.across << ", clearance " << gap);
        p.common.clearance = gap;
        const auto tp = turnRough(g, p, b.context());
        // In front of the bar, then where the passes come down.
        REQUIRE(tp.moves.size() > 2);
        CHECK(tp.moves[1].kind == toolpath::MoveKind::Rapid);
        CHECK(tp.moves[1].end.z() == Approx(-30.0 + gap));
        CHECK(std::any_of(tp.warnings.begin(), tp.warnings.end(), [](const std::string& w) {
                  return w == "the Clearance at Z-31.000 is inside the stock, which sticks out to "
                              "Z-30.000";
              }) == (gap < 0.0));
        LatheStock stock(g.left);
        const bool clear = cut(stock, b.tool, tp).empty();
        CHECK((clear || gap < 0.0));
        CHECK((!clear || gap >= 0.0 || p.across)); // across Z it comes down where it cuts
    }
}

TEST_CASE("a finish starts feeding as close as its Clearance is set (#449)",
          "[sim][lathe][turning][heights]") {
    // 2 mm of the bar still in front of the part.
    TurnGeometry g{steppedShaft(), rect(-80, 2, 0, 20)};
    g.whole = g.left = g.stock;
    Bench b{insert(tooling::ToolType::TurningInsert)};
    TurnFinishParams p;
    p.common.clearance = 0.5;
    p.common.feed = 0.5;
    CHECK(feedStart(turnFinish(g, p, b.context())).z() == Approx(0.5));
}

TEST_CASE("a blind bore's bottom is no stock in the way of the clearance (#449)",
          "[sim][lathe][turning][heights]") {
    Bench b{insert(tooling::ToolType::TurningInsert)};
    TurnGeometry g;
    g.part = geom2d::subtract(rect(-60, 0, 0, 30), rect(-30, 1, -1, 12));
    g.stock = geom2d::subtract(rect(-60, 1, 0, 30), rect(-29.5, 2, -1, 8));
    g.whole = g.stock;
    g.left = g.stock;
    const auto inside = [](const toolpath::Toolpath& tp) {
        return std::any_of(tp.warnings.begin(), tp.warnings.end(), [](const std::string& w) {
            return w.find("is inside the stock") != std::string::npos;
        });
    };
    TurnRoughParams rough;
    rough.side = TurningSide::Inside;
    rough.depthOfCut = 2.0;
    const auto usual = turnRough(g, rough, b.context());
    rough.common.clearanceFrom = TurnFrom::Remaining;
    const auto left = turnRough(g, rough, b.context());
    CHECK_FALSE(inside(left));
    CHECK(same(usual, left));
    // 5 mm a side off the Ø24 bore of the part, clear of the Ø16 it starts from.
    rough.common.clearanceFrom = TurnFrom::Part;
    rough.common.clearance = 5.0;
    const auto part = turnRough(g, rough, b.context());
    CHECK_FALSE(inside(part));
    CHECK(part.moves.front().end.x() == Approx(7.0));
    TurnFinishParams finish;
    finish.side = TurningSide::Inside;
    finish.common.clearanceFrom = TurnFrom::Remaining;
    CHECK_FALSE(inside(turnFinish(g, finish, b.context())));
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
        bare.stockToLeaveX = p.stockToLeaveX;
        bare.stockToLeaveZ = p.stockToLeaveZ;
        bare.retract = p.retract;
        bare.profilePass = p.profilePass;
        bare.common.surfaceSpeed = p.common.surfaceSpeed;
        CHECK(same(turnRough(g, p, b.context()), turnRough(g, bare, b.context())));
    }
}

namespace {

/// What an operation with these values does, as generating it: its moves and what it says, or why
/// it refuses.
struct Outcome {
    std::string refused;
    toolpath::Toolpath tp;
};

struct RowBench {
    const char* type;
    Json base;
    TurnGeometry g;
    tooling::ToolType tool;
    std::map<std::string, std::vector<double>> limits; ///< Each limit at places in the metal.
    double top = 0.0; ///< Where a plunge meets the stock left (a bore's radius negative).
};

Outcome outcome(const RowBench& row, Json values) {
    if (findStrategy(row.type)->find("css")) {
        values["css"] = false;
    }
    tooling::CuttingPreset preset;
    preset.axialDepth = 2.0;
    Bench b{insert(row.tool)};
    const std::string_view type = row.type;
    Outcome out;
    try {
        TurnGeometry g = row.g;
        g.startsFromLeft = turnWorksOnStockLeft(type, values);
        g.stock = g.startsFromLeft ? g.left : g.whole;
        const TurnPlacedLimits limits = turnLimits(type, values, g);
        const auto ranged = [&](auto params) {
            params.zRange = limits.zRange;
            params.limits = limits.radii;
            return params;
        };
        if (type == "turn_face") {
            TurnFaceParams p = turnFaceParams(values, &preset);
            if (limits.zRange) {
                p.front = limits.zRange->front;
                p.back = limits.zRange->back;
            }
            out.tp = turnFace(g, p, b.context());
        } else if (type == "turn_rough") {
            out.tp = turnRough(g, ranged(turnRoughParams(values, &preset)), b.context());
        } else if (type == "turn_finish") {
            out.tp = turnFinish(g, ranged(turnFinishParams(values, &preset)), b.context());
        } else if (type == "turn_groove") {
            out.tp = turnGroove(g, ranged(turnGrooveParams(values, &preset)), b.context());
        } else if (type == "turn_thread") {
            out.tp = turnThread(g, turnThreadParams(values, &preset), b.context());
        } else if (type == "turn_partoff") {
            out.tp = turnPartOff(g, turnPartOffParams(values, &preset), b.context());
        } else {
            TurnRoughParams p = turnSoftJawsParams(values, &preset, true);
            p.zRange = TurnZRange{0.0, -10.0};
            out.tp = turnRough({g.part, g.whole}, p, b.context());
        }
    } catch (const Error& e) {
        out.refused = e.what();
    }
    return out;
}

} // namespace

namespace {

/// The most a plunge of `tp` cuts at once, into stock standing to `top`: along Z, or across it.
double deepestPeck(const toolpath::Toolpath& tp, double top, bool along) {
    double most = 0.0, bottom = top;
    Vec3 pos = tp.start;
    for (const toolpath::Move& m : tp.moves) {
        const auto depth = [&](const Vec3& q) {
            return along ? q.z() : top < 0.0 ? -q.x() : q.x();
        };
        if (std::abs(along ? m.end.x() - pos.x() : m.end.z() - pos.z()) > 1e-9) {
            bottom = top; // the next plunge
        }
        if (m.feedClass == toolpath::FeedClass::Cut && m.kind != toolpath::MoveKind::Rapid) {
            most = std::max(most, bottom - depth(m.end));
            bottom = std::min(bottom, depth(m.end));
        }
        pos = m.end;
    }
    return most;
}

} // namespace

TEST_CASE("no row of the Heights tab is ignored (#449)", "[sim][lathe][turning][heights]") {
    const auto stocked = [](const Regions& part, const Regions& whole, const Regions& left) {
        TurnGeometry g{part, whole};
        g.whole = whole;
        g.left = left;
        return g;
    };
    using tooling::ToolType;
    const TurnGeometry shaft =
        stocked(steppedShaft(), rect(-80, 2, 0, 20),
                geom2d::unite(rect(-29.4, 0.5, 0, 10.6), rect(-80, -29.4, 0, 15.6)));
    const TurnGeometry proud = stocked(steppedShaft(), rect(-80, 8, 0, 20), rect(-80, 2, 0, 20));
    const TurnGeometry bore =
        stocked(steppedBore(), rect(-60, 2, 10, 30),
                geom2d::unite(rect(-29.4, 0.5, 19.4, 30), rect(-60, -29.4, 14.4, 30)));
    const TurnGeometry grooved =
        stocked(geom2d::subtract(rect(-60, 0, 0, 12), rect(-25, -15, 7, 13)), rect(-80, 2, 0, 20),
                rect(-80, 0.5, 0, 12.6));
    const TurnGeometry groovedBore =
        stocked(geom2d::subtract(rect(-60, 0, 12, 30), rect(-25, -15, 11, 17)), rect(-60, 2, 8, 30),
                rect(-60, 0.5, 11.4, 30));
    const TurnGeometry groovedFace =
        stocked(geom2d::subtract(rect(-30, 0, 0, 20), rect(-6, 1, 8, 16)), rect(-40, 2, 0, 22),
                rect(-40, 0.5, 0, 20.5));
    // The first step turned to size, the second not yet: a Z range over it.
    const TurnGeometry second = stocked(steppedShaft(), rect(-80, 2, 0, 20),
                                        geom2d::unite(rect(-30, 0, 0, 10), rect(-80, -30, 0, 18)));
    const TurnGeometry jaws = stocked(rect(-20, 0, 20, 40), rect(-20, 0, 15, 40), {});
    const Json ranged{{"z_front_from", "value"},
                      {"z_front_offset", -30.0},
                      {"z_back_from", "value"},
                      {"z_back_offset", -50.0}};
    const auto with = [](Json a, const Json& b) {
        a.update(b);
        return a;
    };
    const Json in{{"side", "inside"}};
    const std::map<std::string, std::vector<double>> onShaft{{"outer", {28.0, 33.0, 37.0}},
                                                             {"inner", {22.0, 27.0, 33.0}},
                                                             {"z_front", {-1.0, -10.0, -20.0}},
                                                             {"z_back", {-10.0, -35.0, -40.0}}};
    const std::map<std::string, std::vector<double>> onProfile{{"outer", {22.0, 25.0, 28.0}},
                                                               {"inner", {22.0, 25.0, 28.0}},
                                                               {"z_front", {-1.0, -10.0, -20.0}},
                                                               {"z_back", {-10.0, -35.0, -40.0}}};
    const std::map<std::string, std::vector<double>> onRange{{"outer", {31.0, 33.0, 35.0}},
                                                             {"inner", {31.0, 33.0, 35.0}},
                                                             {"z_front", {-30.0, -25.0, -20.0}},
                                                             {"z_back", {-35.0, -40.0, -45.0}}};
    const std::map<std::string, std::vector<double>> inBore{{"outer", {24.0, 32.0, 36.0}},
                                                            {"inner", {24.0, 28.0, 32.0}},
                                                            {"z_front", {-1.0, -10.0, -20.0}},
                                                            {"z_back", {-10.0, -35.0, -40.0}}};
    const std::map<std::string, std::vector<double>> onWall{{"outer", {32.0, 35.0, 38.0}},
                                                            {"inner", {32.0, 35.0, 38.0}},
                                                            {"z_front", {-1.0, -10.0, -20.0}},
                                                            {"z_back", {-10.0, -35.0, -40.0}}};
    const auto across = [](std::vector<double> outer, std::vector<double> inner) {
        return std::map<std::string, std::vector<double>>{{"outer", std::move(outer)},
                                                          {"inner", std::move(inner)},
                                                          {"z_front", {-16.0, -18.0, -20.0}},
                                                          {"z_back", {-18.0, -20.0, -22.0}}};
    };
    const std::vector<RowBench> benches{
        {"turn_face",
         Json::object(),
         proud,
         ToolType::TurningInsert,
         {{"z_front", {7.0, 5.0, 3.0}}, {"z_back", {1.0, 0.5, -1.0}}}},
        {"turn_rough", Json::object(), shaft, ToolType::TurningInsert, onShaft},
        {"turn_rough", {{"stock", "remaining"}}, shaft, ToolType::TurningInsert, onProfile},
        {"turn_rough", {{"pattern", "across"}}, shaft, ToolType::TurningInsert, onShaft},
        {"turn_rough", ranged, second, ToolType::TurningInsert, onRange},
        {"turn_rough",
         {{"inner_from", "value"}, {"inner_offset", 24.0}},
         shaft,
         ToolType::TurningInsert,
         onShaft},
        {"turn_rough", in, bore, ToolType::TurningInsert, inBore},
        {"turn_rough", with(in, {{"pattern", "across"}}), bore, ToolType::TurningInsert, inBore},
        {"turn_finish", Json::object(), shaft, ToolType::TurningInsert, onProfile},
        {"turn_finish", {{"compensation", "control"}}, shaft, ToolType::TurningInsert, onProfile},
        {"turn_finish", ranged, second, ToolType::TurningInsert, {}},
        {"turn_finish",
         {{"inner_from", "value"}, {"inner_offset", 24.0}},
         shaft,
         ToolType::TurningInsert,
         onProfile},
        {"turn_finish", in, bore, ToolType::TurningInsert, onWall},
        {"turn_finish", with(in, {{"outer_from", "value"}, {"outer_offset", 36.0}}), bore,
         ToolType::TurningInsert, onWall},
        {"turn_groove", Json::object(), grooved, ToolType::GroovingInsert,
         across({15.0, 18.0, 22.0}, {15.0, 18.0, 22.0}), 12.6},
        {"turn_groove",
         {{"stock", "remaining"}},
         grooved,
         ToolType::GroovingInsert,
         across({15.0, 18.0, 22.0}, {15.0, 18.0, 22.0}),
         12.6},
        {"turn_groove", in, groovedBore, ToolType::GroovingInsert, across({26.0, 29.0, 32.0}, {}),
         -11.4},
        {"turn_groove",
         {{"side", "face"}},
         groovedFace,
         ToolType::GroovingInsert,
         {{"outer", {25.0, 27.0, 29.0}},
          {"inner", {18.0, 20.0, 22.0}},
          {"z_back", {-2.0, -3.0, -4.0}}},
         0.5},
        {"turn_thread", {{"pitch", 1.5}}, shaft, ToolType::ThreadingInsert, {}},
        {"turn_thread", with(in, {{"pitch", 1.5}}), bore, ToolType::ThreadingInsert, {}},
        {"turn_partoff", Json::object(), shaft, ToolType::PartingInsert, {}, 15.6},
        {"turn_soft_jaws", Json::object(), jaws, ToolType::TurningInsert, {}},
    };
    // Said of the row: that it is in the stock, or that feeding starts at the Clearance.
    const auto told = [](const Outcome& o, const std::string& name, const char* what) {
        return std::any_of(o.tp.warnings.begin(), o.tp.warnings.end(), [&](const std::string& w) {
            return w.find("the " + name) != std::string::npos && w.find(what) != std::string::npos;
        });
    };
    int checked = 0;
    for (const RowBench& bench : benches) {
        const std::string named = std::string(bench.type) + " " + bench.base.dump();
        const StrategyInfo& info = *findStrategy(bench.type);
        for (const ParamDef& def : info.params) {
            const std::string key = def.key;
            if (def.place != ParamPlace::Heights || !key.ends_with("_from")) {
                continue;
            }
            const std::string row = key.substr(0, key.size() - 5);
            const bool height = row == "clearance" || row == "feed";
            const bool along = bench.type == std::string("turn_face") ||
                               bench.base.value("side", std::string()) == "face";
            const auto places = bench.limits.find(row);
            for (const auto& [from, label] : def.choices) {
                // A limit off the part or the stock is a place like any other.
                if (!height && (from != "value" || places == bench.limits.end())) {
                    continue;
                }
                const std::vector<double> offsets =
                    !height           ? places->second
                    : from != "value" ? std::vector<double>{0.0, 1.0, 2.0, 5.0, -1.0, -3.0}
                    : along           ? std::vector<double>{3.0, 5.0, 9.0}
                                      : std::vector<double>{22.0, 27.0, 33.0, 42.0, 46.0};
                std::vector<std::pair<double, Outcome>> seen;
                std::string refused;
                int cuts = 0;
                for (const double offset : offsets) {
                    Json values = bench.base;
                    values[key] = from;
                    values[row + "_offset"] = offset;
                    Outcome now = outcome(bench, values);
                    if (!now.refused.empty()) {
                        refused += "\n    " + std::to_string(offset) + ": " + now.refused;
                        continue;
                    }
                    ++cuts;
                    const std::string name = row == "feed" ? "Feed" : "Clearance";
                    const bool inStock = height && told(now, name, "is inside the stock");
                    if (height && !inStock && info.find("peck")) {
                        values["peck"] = 0.7;
                        if (info.find("slow_distance")) {
                            values["slow_distance"] = 0.0;
                        }
                        const Outcome pecked = outcome(bench, values);
                        INFO(named << ": " << row << " " << from << " " << offset);
                        CHECK(pecked.refused.empty());
                        CHECK(deepestPeck(pecked.tp, bench.top, along) <= 0.7 + 1e-6);
                    }
                    // An inside thread's Clearance off a surface is used as set, however close.
                    const bool asSet = bench.type == std::string("turn_thread") &&
                                       bench.base.contains("side") && from != "value" &&
                                       offset >= 0.0;
                    if (height && !asSet && !inStock) {
                        const tooling::Tool tool = insert(bench.tool);
                        LatheStock stock(bench.g.left.empty() ? bench.g.whole : bench.g.left);
                        for (const Collision& c : cut(stock, tool, now.tp)) {
                            FAIL_CHECK(named << ": " << row << " " << from << " " << offset
                                             << ": rapid " << c.depth << " deep");
                        }
                    }
                    for (const auto& [other, was] : seen) {
                        ++checked;
                        if (same(was.tp, now.tp) &&
                            !(height && (told(now, name, "outside the Clearance") ||
                                         told(was, name, "outside the Clearance")))) {
                            FAIL_CHECK(named << ": " << row << " " << from << " " << offset
                                             << " cuts as " << other);
                        }
                    }
                    seen.emplace_back(offset, std::move(now));
                }
                // Refusing them all would compare nothing.
                INFO(named << ": " << row << " " << from << refused);
                CHECK((cuts >= 2 || !height));
            }
        }
    }
    CHECK(checked > 500);
}

TEST_CASE("the Feed of a finish between limits or without a Z front is where it is set (#449)",
          "[sim][lathe][turning][heights]") {
    Bench b{insert(tooling::ToolType::TurningInsert)};
    TurnGeometry g{steppedShaft(),
                   geom2d::unite(rect(-29.4, 0, 0, 10.6), rect(-80, -29.4, 0, 15.6))};
    g.whole = kBar;
    g.left = g.stock;
    g.startsFromLeft = true;
    TurnFinishParams p;
    p.common.clearance = 8.0;
    p.common.feed = 1.0;
    SECTION("off the whole stock, between limits") {
        p.common.feedFrom = TurnFrom::Stock;
        p.limits.outer = 13.0;
        CHECK(plungeStart(turnFinish(g, p, b.context())) == Approx(21.0));
    }
    SECTION("a diameter, without a Z front") {
        p.common.feedFrom = TurnFrom::Value;
        p.common.feed = 17.0;
        CHECK(plungeStart(turnFinish(g, p, b.context())) == Approx(17.0));
    }
    SECTION("on the part") {
        p.common.feedFrom = TurnFrom::Part;
        p.common.feed = 0.0;
        const auto tp = turnFinish(g, p, b.context());
        CHECK(tp.warnings.empty());
        CHECK(feedStart(tp).z() == Approx(0.0).margin(1e-6));
        // The control's compensation has nowhere to come on.
        p.inControl = true;
        CHECK_THROWS_WITH(turnFinish(g, p, b.context()), ContainsSubstring("set the Feed off"));
    }
    SECTION("inside the part") {
        p.common.feedFrom = TurnFrom::Part;
        p.common.feed = -0.5;
        const auto tp = turnFinish(g, p, b.context());
        REQUIRE(tp.warnings.size() == 1);
        CHECK_THAT(tp.warnings.front(), ContainsSubstring("the Feed at Z-0.500 is inside"));
    }
}

TEST_CASE("an inside groove is checked for a bore only as far as its Z back (#449)",
          "[sim][lathe][turning][heights]") {
    Bench b{insert(tooling::ToolType::GroovingInsert)};
    const Regions part = geom2d::subtract(rect(-60, 0, 12, 30), rect(-50, -19, 11, 17));
    // Drilled to Z-30 only.
    TurnGeometry g{part, geom2d::unite(rect(-30, 0, 10, 30), rect(-60, -30, 0, 30))};
    TurnGrooveParams p;
    p.side = TurningSide::Inside;
    p.common.clearance = 1.0;
    p.common.feed = 1.0;
    CHECK_THROWS_WITH(turnGroove(g, p, b.context()), ContainsSubstring("needs a bore"));
    p.zRange = TurnZRange{std::nullopt, -28.0};
    const auto tp = turnGroove(g, p, b.context());
    CHECK(reach(tp).outer == Approx(17.0));
    CHECK(reach(tp).back >= -28.0 - 1e-6);
    LatheStock stock(g.stock);
    CHECK(cut(stock, b.tool, tp).empty());
}
