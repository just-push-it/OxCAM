// SPDX-FileCopyrightText: OxCAM contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#include "ToolpathCompare.hpp"

#include <ocam/toolpath/PathBuilder.hpp>
#include <ocam/toolpath/Smoothing.hpp>
#include <ocam/toolpath/Toolpath.hpp>

#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_floating_point.hpp>

#include <cmath>

using namespace ocam;
using namespace ocam::toolpath;
using Catch::Matchers::WithinAbs;
using Catch::Matchers::WithinRel;

TEST_CASE("arc sweep direction and full circles", "[toolpath]") {
    Move ccw;
    ccw.kind = MoveKind::ArcCCW;
    ccw.center = Vec3::Zero();
    ccw.end = Vec3(0, 1, 0);
    CHECK_THAT(arcSweep(Vec3(1, 0, 0), ccw), WithinAbs(kPi / 2, 1e-12));

    Move cw = ccw;
    cw.kind = MoveKind::ArcCW;
    CHECK_THAT(arcSweep(Vec3(1, 0, 0), cw), WithinAbs(-3 * kPi / 2, 1e-12));

    Move full = ccw;
    full.end = Vec3(1, 0, -2);
    CHECK_THAT(arcSweep(Vec3(1, 0, 0), full), WithinAbs(2 * kPi, 1e-12));
    const auto pts = sampleArc(Vec3(1, 0, 0), full, 1e-3);
    CHECK(pts.size() > 20);
    CHECK_THAT(pts[pts.size() / 2].z(), WithinAbs(-1.0, 0.1));
}

TEST_CASE("builder drops zero-length moves and tracks position", "[toolpath]") {
    Toolpath tp;
    tp.start = Vec3(0, 0, 10);
    PathBuilder b(tp);
    b.rapid(Vec3(0, 0, 10)); // no-op
    b.rapidAbove(Vec2(5, 5), 10, 2);
    CHECK(b.position() == Vec3(5, 5, 2));
    b.feed(Vec3(5, 5, -1), FeedClass::Plunge, 5.0);
    b.retractTo(10);
    b.retractTo(5); // already above: no-op
    REQUIRE(tp.moves.size() == 4);
    CHECK(tp.moves[0].kind == MoveKind::Rapid);
    CHECK(tp.moves[2].feedClass == FeedClass::Plunge);
    CHECK(tp.moves[3].end == Vec3(5, 5, 10));
}

TEST_CASE("following polylines and stats", "[toolpath]") {
    Toolpath tp;
    tp.start = Vec3(0, 0, 5);
    PathBuilder b(tp);
    b.rapid(Vec3(0, 0, 0));
    b.follow(geom2d::Polyline::rectangle({0, 0}, {10, 10}), 0.0, FeedClass::Cut, 10.0);
    b.follow(geom2d::Polyline::circle({30, 0}, 5), 0.0, FeedClass::Cut, 10.0); // feeds 35 mm across
    const Stats s = computeStats(tp, MachineLimits{100.0});
    CHECK_THAT(s.cutLength, WithinRel(40.0 + 35.0 + 2 * kPi * 5, 1e-9));
    CHECK_THAT(s.rapidLength, WithinRel(5.0, 1e-12));
    CHECK_THAT(s.feedTime, WithinRel(s.cutLength / 10.0, 1e-9));
    CHECK_THAT(s.rapidTime, WithinRel(0.05, 1e-9));
    CHECK_THAT(s.bounds.max.x(), WithinAbs(35.0, 0.02)); // bounds use sampled arcs
    CHECK_THAT(s.bounds.min.y(), WithinAbs(-5.0, 0.02));
    // The circle is two half arcs.
    CHECK(std::count_if(tp.moves.begin(), tp.moves.end(),
                        [](const Move& m) { return m.isArc(); }) == 2);
}

TEST_CASE("helix descends at most one pitch per turn", "[toolpath]") {
    Toolpath tp;
    tp.start = Vec3(4, 0, 0);
    PathBuilder b(tp);
    b.helix(Vec2(0, 0), 4.0, -5.0, 2.0, false, 10.0);
    // ceil(5 / 2) = 3 turns of two half arcs, plus a flat circle.
    REQUIRE(tp.moves.size() == 8);
    CHECK_THAT(tp.moves[5].end.z(), WithinAbs(-5.0, 1e-12));
    CHECK(tp.moves.back().end == Vec3(4, 0, -5));
    CHECK(tp.moves.back().feedClass == FeedClass::Cut);
    const double turn = std::hypot(2 * kPi * 4, 5.0 / 3.0);
    CHECK_THAT(computeStats(tp).cutLength, WithinRel(3 * turn + 2 * kPi * 4, 1e-9));
}

TEST_CASE("ramp along a loop ends at the first vertex at depth", "[toolpath]") {
    Toolpath tp;
    tp.start = Vec3(0, 0, 0);
    PathBuilder b(tp);
    const auto loop = geom2d::Polyline::rectangle({0, 0}, {20, 10}); // 60 mm per lap
    b.rampAlong(loop, -3.0, degToRad(2.0), 10.0);
    CHECK(b.position() == Vec3(0, 0, -3.0));
    double lastZ = 0.0;
    for (const Move& m : tp.moves) {
        CHECK(m.end.z() <= lastZ + 1e-12);
        lastZ = m.end.z();
    }
    // Horizontal ramp run = 3 / tan(2 deg) ~ 85.9 mm: more than one lap.
    double rampRun = 0.0;
    Vec3 pos = tp.start;
    for (const Move& m : tp.moves) {
        if (m.feedClass == FeedClass::Ramp) {
            rampRun += (m.end - pos).head<2>().norm();
        }
        pos = m.end;
    }
    CHECK_THAT(rampRun, WithinRel(3.0 / std::tan(degToRad(2.0)), 1e-9));
}

TEST_CASE("a long ramp around a short loop is ramped all the way down", "[toolpath]") {
    // 61 mm down at 0.1 degrees around a 2 mm loop: about 17500 laps (more than the 10000 the
    // ramp once stopped at).
    Toolpath tp;
    tp.start = Vec3(0, 0, 61);
    PathBuilder b(tp);
    const auto loop = geom2d::Polyline::rectangle({0, 0}, {0.5, 0.5});
    b.rampAlong(loop, 0.0, degToRad(0.1), 10.0);
    CHECK(b.position() == Vec3(0, 0, 0));
    Vec3 pos = tp.start;
    for (const Move& m : tp.moves) {
        // Never steeper than the ramp, so nothing is left to plunge.
        const double run = (m.end - pos).head<2>().norm();
        CHECK(pos.z() - m.end.z() <= run * std::tan(degToRad(0.1)) + 1e-9);
        pos = m.end;
    }
}

TEST_CASE("canned cycles expand into explicit moves", "[toolpath]") {
    Toolpath tp;
    tp.start = Vec3(0, 0, 20);
    PathBuilder b(tp);
    DrillCycle peck;
    peck.type = CycleType::Peck;
    peck.topZ = 0;
    peck.bottomZ = -10;
    peck.retractZ = 2;
    peck.peck = 3;
    peck.feedRate = 2.0;
    b.cycle({10, 0}, peck);
    b.cycle({20, 0}, peck);
    CHECK(tp.cycles.size() == 1); // identical cycles are shared
    CHECK(tp.moves.size() == 2);

    const Toolpath flat = expandCycles(tp);
    const auto plunges = std::count_if(flat.moves.begin(), flat.moves.end(), [](const Move& m) {
        return m.feedClass == FeedClass::Plunge;
    });
    CHECK(plunges == 8); // 3+3+3+1 per hole
    double deepest = 0;
    for (const Move& m : flat.moves) {
        deepest = std::min(deepest, m.end.z());
    }
    CHECK_THAT(deepest, WithinAbs(-10.0, 1e-12));
    CHECK(flat.moves.back().end == Vec3(20, 0, 2));
    // Feed length per hole: from the R plane (2 mm above the top) to -10, plus 3 re-entry gaps.
    CHECK_THAT(computeStats(tp).cutLength, WithinRel(2 * (12.0 + 1.5), 1e-9));

    DrillCycle dwell = peck;
    dwell.type = CycleType::Dwell;
    dwell.dwell = 1.5;
    Toolpath tp2;
    tp2.start = Vec3(0, 0, 20);
    PathBuilder b2(tp2);
    b2.cycle({0, 0}, dwell);
    const Stats s = computeStats(tp2, MachineLimits{1e9});
    CHECK_THAT(s.feedTime, WithinRel(12.0 / 2.0 + 1.5, 1e-9));
}

namespace {

/// The cycle's moves at one hole: kind and Z of each, after the approach to the R plane.
std::vector<std::pair<MoveKind, double>> holeMoves(const DrillCycle& c) {
    Toolpath tp;
    tp.start = Vec3(0, 0, c.retractZ);
    PathBuilder b(tp);
    b.cycle({0, 0}, c);
    std::vector<std::pair<MoveKind, double>> out;
    for (const Move& m : expandCycles(tp).moves) {
        out.emplace_back(m.kind, m.end.z());
    }
    return out;
}

DrillCycle peckCycle(CycleType type) {
    DrillCycle c;
    c.type = type;
    c.topZ = 0;
    c.bottomZ = -10;
    c.retractZ = 2;
    c.peck = 4;
    c.feedRate = 2.0;
    return c;
}

} // namespace

TEST_CASE("peck reduction, cumulative depth, chip break retract and dwell", "[toolpath][cycles]") {
    using K = MoveKind;
    SECTION("pecks get shallower down to the minimum") {
        DrillCycle c = peckCycle(CycleType::Peck);
        c.peckReduction = 1.5;
        c.minPeck = 1.5;
        // From R = 2: pecks of 4, 2.5, 1.5, 1.5, 1.5, 1 (to the bottom).
        const std::vector<std::pair<K, double>> want{
            {K::Linear, -2},  {K::Rapid, 2},     {K::Rapid, -1.5}, {K::Linear, -4.5},
            {K::Rapid, 2},    {K::Rapid, -4},    {K::Linear, -6},  {K::Rapid, 2},
            {K::Rapid, -5.5}, {K::Linear, -7.5}, {K::Rapid, 2},    {K::Rapid, -7},
            {K::Linear, -9},  {K::Rapid, 2},     {K::Rapid, -8.5}, {K::Linear, -10},
            {K::Rapid, 2}};
        const auto got = holeMoves(c);
        REQUIRE(got.size() == want.size());
        for (std::size_t k = 0; k < want.size(); ++k) {
            CHECK(got[k].first == want[k].first);
            CHECK_THAT(got[k].second, WithinAbs(want[k].second, 1e-9));
        }
    }
    SECTION("chip break: its retract, and back to R once the pecks add up") {
        DrillCycle c = peckCycle(CycleType::ChipBreak);
        c.peck = 3;
        c.chipBreakRetract = 1.0;
        c.cumulativeDepth = 6;
        // Pecks to -1, -4 (6 mm: back to R), -7, -10.
        const std::vector<std::pair<K, double>> want{
            {K::Linear, -1}, {K::Rapid, 0},  {K::Linear, -4},  {K::Rapid, 2}, {K::Rapid, -3.5},
            {K::Linear, -7}, {K::Rapid, -6}, {K::Linear, -10}, {K::Rapid, 2}};
        const auto got = holeMoves(c);
        REQUIRE(got.size() == want.size());
        for (std::size_t k = 0; k < want.size(); ++k) {
            CHECK(got[k].first == want[k].first);
            CHECK_THAT(got[k].second, WithinAbs(want[k].second, 1e-9));
        }
    }
    SECTION("a peck cycle dwells at the bottom") {
        DrillCycle c = peckCycle(CycleType::Peck);
        c.dwell = 0.8;
        const auto got = holeMoves(c);
        REQUIRE(got.size() >= 2);
        CHECK(got[got.size() - 2].first == K::Dwell);
        CHECK_THAT(got[got.size() - 2].second, WithinAbs(-10, 1e-9));
    }
    SECTION("the features a cycle asks of a post") {
        DrillCycle c = peckCycle(CycleType::ChipBreak);
        CHECK(featuresOf(c).empty());
        c.peckReduction = 1;
        c.minPeck = 1;
        c.cumulativeDepth = 5;
        c.dwell = 1;
        c.chipBreakRetract = 0.2;
        CHECK(featuresOf(c) ==
              std::vector<CycleFeature>{CycleFeature::PeckReduction, CycleFeature::CumulativePeck,
                                        CycleFeature::CumulativeReducingPeck,
                                        CycleFeature::PeckDwell, CycleFeature::ChipBreakRetract});
        c.type = CycleType::Peck; // cumulative depth and retract are the chip break's
        CHECK(featuresOf(c) ==
              std::vector<CycleFeature>{CycleFeature::PeckReduction, CycleFeature::PeckDwell});
        c.type = CycleType::Drill;
        CHECK(featuresOf(c).empty());
        for (const CycleFeature f : {CycleFeature::PeckReduction, CycleFeature::CumulativePeck,
                                     CycleFeature::CumulativeReducingPeck, CycleFeature::PeckDwell,
                                     CycleFeature::ChipBreakRetract}) {
            CHECK(parseCycleFeature(toString(f)) == f);
        }
    }
    SECTION("expanded only where the post does not take it") {
        Toolpath tp;
        tp.start = Vec3(0, 0, 20);
        PathBuilder b(tp);
        DrillCycle plain = peckCycle(CycleType::Peck);
        DrillCycle reducing = plain;
        reducing.peckReduction = 1;
        reducing.minPeck = 2;
        b.cycle({0, 0}, plain);
        b.cycle({10, 0}, reducing);
        const Toolpath out =
            expandOtherCycles(tp, [](const DrillCycle& c) { return featuresOf(c).empty(); });
        REQUIRE(out.cycles.size() == 1);
        CHECK(out.cycles[0] == plain);
        CHECK(std::ranges::count_if(out.moves,
                                    [](const Move& m) { return m.kind == MoveKind::Cycle; }) == 1);
    }
    SECTION("the new values survive the toolpath's JSON, and are left out when unused") {
        Toolpath tp;
        PathBuilder b(tp);
        DrillCycle c = peckCycle(CycleType::ChipBreak);
        b.cycle({0, 0}, c);
        CHECK_FALSE(toJson(tp).at("cycles").at(0).contains("peck_reduction"));
        CHECK_FALSE(toJson(tp).at("cycles").at(0).contains("cumulative_depth"));
        tp.cycles[0].peckReduction = 0.5;
        tp.cycles[0].minPeck = 1.25;
        tp.cycles[0].cumulativeDepth = 7;
        tp.cycles[0].chipBreakRetract = 0.3;
        const Toolpath back = toolpathFromJson(parseJson(dumpJson(toJson(tp)), "tp"));
        CHECK(back.cycles == tp.cycles);
    }
}

TEST_CASE("boring cycles: dwell and feed out, stop and rapid out, fine boring",
          "[toolpath][cycles]") {
    using K = MoveKind;
    DrillCycle c = peckCycle(CycleType::BoreDwell);
    c.peck = 0;
    c.dwell = 0.4;
    std::vector<std::pair<K, double>> got = holeMoves(c);
    REQUIRE(got.size() == 3);
    CHECK(got[0] == std::pair{K::Linear, -10.0});
    CHECK(got[1] == std::pair{K::Dwell, -10.0});
    CHECK(got[2] == std::pair{K::Linear, 2.0}); // fed out

    c.type = CycleType::BoreStop;
    Toolpath tp;
    tp.start = Vec3(0, 0, 2);
    PathBuilder b(tp);
    b.cycle({0, 0}, c);
    Toolpath flat = expandCycles(tp);
    REQUIRE(flat.moves.size() == 2); // no dwell: the control does not dwell in it
    CHECK(flat.moves[0].kind == K::Linear);
    CHECK_FALSE(flat.moves[0].spindleStop);
    CHECK(flat.moves[1].kind == K::Rapid);
    CHECK(flat.moves[1].spindleStop);
    CHECK(flat.moves[1].end.z() == 2.0);
    // The stopped spindle survives the JSON.
    CHECK(toolpathFromJson(parseJson(dumpJson(toJson(flat)), "tp")).moves[1].spindleStop);

    c.type = CycleType::FineBore;
    c.shift = Vec2(-0.2, 0);
    c.orient = 0.5;
    Toolpath fine;
    fine.start = Vec3(5, 5, 2);
    PathBuilder fb(fine);
    fb.cycle({5, 5}, c);
    flat = expandCycles(fine);
    REQUIRE(flat.moves.size() == 5);
    CHECK(flat.moves[0].end == Vec3(5, 5, -10));
    CHECK_FALSE(flat.moves[0].orient);
    CHECK(flat.moves[1].kind == K::Dwell);
    // Oriented: off the wall, out, back onto the axis.
    CHECK((flat.moves[2].end - Vec3(4.8, 5, -10)).norm() < 1e-12);
    CHECK((flat.moves[3].end - Vec3(4.8, 5, 2)).norm() < 1e-12);
    CHECK((flat.moves[4].end - Vec3(5, 5, 2)).norm() < 1e-12);
    for (std::size_t k = 2; k < 5; ++k) {
        CHECK(flat.moves[k].kind == K::Rapid);
        CHECK(flat.moves[k].orient == 0.5);
    }
    // The shift and angle survive the toolpath's JSON; names round-trip.
    const Toolpath back = toolpathFromJson(parseJson(dumpJson(toJson(fine)), "tp"));
    CHECK(back.cycles == fine.cycles);
    for (const CycleType t : {CycleType::BoreDwell, CycleType::BoreStop, CycleType::FineBore}) {
        CHECK(parseCycleType(toString(t)) == t);
    }
}

TEST_CASE("toolpath JSON round-trip and comparison", "[toolpath]") {
    Toolpath tp;
    tp.strategy = "test";
    tp.toolNumber = 3;
    tp.toolDiameter = 6;
    tp.spindleSpeed = 100;
    tp.start = Vec3(0, 0, 10);
    PathBuilder b(tp);
    b.rapid(Vec3(1, 2, 3));
    b.feed(Vec3(1, 2, 0), FeedClass::Plunge, 1.0);
    b.arc(Vec3(3, 2, 0), Vec2(2, 2), true, FeedClass::Cut, 2.0);
    b.dwell(0.5);
    DrillCycle c;
    c.retractZ = 2;
    c.bottomZ = -5;
    c.feedRate = 1.5;
    b.cycle({5, 5}, c);
    tp.warnings.push_back("note");

    const Toolpath back = toolpathFromJson(parseJson(dumpJson(toJson(tp)), "tp"));
    CHECK(compareToolpaths(tp, back).value_or("") == "");
    CHECK(back.toolNumber == 3);
    CHECK(back.warnings == tp.warnings);

    Toolpath changed = back;
    changed.moves[2].end.x() += 0.01;
    const auto diff = compareToolpaths(tp, changed);
    REQUIRE(diff.has_value());
    CHECK(diff->find("move 2") != std::string::npos);
}

TEST_CASE("move durations and partial moves for playback", "[toolpath]") {
    Toolpath tp;
    tp.start = Vec3(4, 0, 5);
    PathBuilder b(tp);
    b.rapid(Vec3(4, 0, 0));
    b.helix(Vec2(0, 0), 4.0, -2.0, 2.0, false, 10.0);
    const auto durations = moveDurations(tp, MachineLimits{100.0});
    REQUIRE(durations.size() == tp.moves.size());
    double total = 0.0;
    for (const double d : durations) {
        total += d;
    }
    CHECK_THAT(total, WithinRel(computeStats(tp, MachineLimits{100.0}).totalTime, 1e-9));
    CHECK_THAT(durations[0], WithinRel(5.0 / 100.0, 1e-12));

    // Half a line, half a helix arc, the whole move at t = 1.
    const auto line = partialMove(tp.start, Vec3::UnitZ(), tp.moves[0], 0.5);
    REQUIRE(line);
    CHECK_THAT((line->end - Vec3(4, 0, 2.5)).norm(), WithinAbs(0.0, 1e-12));
    const Move& arc = tp.moves[1];
    REQUIRE(arc.isArc());
    const auto half = partialMove(tp.moves[0].end, Vec3::UnitZ(), arc, 0.5);
    REQUIRE(half);
    CHECK(half->kind == arc.kind);
    CHECK_THAT((half->end.head<2>() - arc.center.head<2>()).norm(), WithinAbs(4.0, 1e-9));
    CHECK_THAT(half->end.z(), WithinAbs(0.5 * arc.end.z(), 1e-12));
    CHECK_THAT(std::abs(arcSweep(tp.moves[0].end, *half)),
               WithinRel(0.5 * std::abs(arcSweep(tp.moves[0].end, arc)), 1e-9));
    CHECK(*partialMove(tp.start, Vec3::UnitZ(), tp.moves[0], 1.0) == tp.moves[0]);
    CHECK_FALSE(partialMove(tp.start, Vec3::UnitZ(), tp.moves[0], 0.0));
}

TEST_CASE("arcs in the ZX and YZ planes", "[toolpath][arcs]") {
    Move m;
    m.kind = MoveKind::ArcCCW;
    m.plane = ArcPlane::ZX;
    m.end = Vec3(10, 3, 0);
    m.center = Vec3(0, 3, 0);
    const Vec3 start(-10, 3, 0);
    // Seen from +Y (Z to the right, X up, as G18 defines it), counter-clockwise from x -10 to
    // x 10 goes over the top (z > 0).
    CHECK_THAT(arcSweep(start, m), WithinAbs(kPi, 1e-12));
    for (const Vec3& q : sampleArc(start, m, 1e-3)) {
        CHECK_THAT(q.y(), WithinAbs(3.0, 1e-12));
        CHECK(q.z() >= -1e-12);
        CHECK_THAT((q - m.center).norm(), WithinAbs(10.0, 1e-9));
    }
    // JSON keeps the plane.
    Toolpath tp;
    tp.start = start;
    tp.moves.push_back(m);
    const Toolpath back = toolpathFromJson(toJson(tp));
    CHECK(back.moves.front().plane == ArcPlane::ZX);
    CHECK(compareToolpaths(tp, back, 1e-9).value_or("") == "");
    // Length: half a circle of radius 10.
    CHECK_THAT(computeStats(tp).cutLength, WithinAbs(kPi * 10.0, 1e-9));
}

TEST_CASE("smoothing fits arcs to runs of short lines in the XY, ZX and YZ planes",
          "[toolpath][smoothing]") {
    const auto lines = [](const std::vector<Vec3>& pts) {
        Toolpath tp;
        tp.start = pts.front();
        for (std::size_t k = 1; k < pts.size(); ++k) {
            Move m;
            m.kind = MoveKind::Linear;
            m.end = pts[k];
            m.feedRate = 10.0;
            tp.moves.push_back(m);
        }
        return tp;
    };
    // A quarter circle of radius 20 in each plane, every 0.5 degrees, and a straight line.
    for (const ArcPlane plane : {ArcPlane::XY, ArcPlane::ZX, ArcPlane::YZ}) {
        std::vector<Vec3> pts;
        for (int k = 0; k <= 180; ++k) {
            const double a = kPi / 2.0 * k / 180.0;
            pts.push_back(
                fromPlaneCoords(Vec2(20.0 * std::cos(a), 20.0 * std::sin(a)), 4.0, plane));
        }
        pts.push_back(pts.back() + fromPlaneCoords(Vec2(-15.0, 0.0), 0.0, plane));
        Toolpath tp = lines(pts);
        const SmoothingResult r = fitArcs(tp, 0.005);
        INFO("plane " << static_cast<int>(plane));
        CHECK(r.movesBefore == 181);
        CHECK(r.arcs == 1);
        REQUIRE(tp.moves.size() == 2);
        CHECK(tp.moves[0].isArc());
        CHECK(tp.moves[0].plane == plane);
        CHECK(tp.moves[0].kind == MoveKind::ArcCCW);
        CHECK((tp.moves[0].center - fromPlaneCoords(Vec2(0, 0), 4.0, plane)).norm() < 1e-6);
        CHECK(tp.moves[1].kind == MoveKind::Linear);
        CHECK((tp.moves[1].end - pts.back()).norm() < 1e-12);
    }
    // A run in no axis plane (an oblique raster) stays as it is; so do rapids and feed changes.
    std::vector<Vec3> oblique;
    for (int k = 0; k <= 90; ++k) {
        const double a = kPi * k / 180.0;
        oblique.emplace_back(std::cos(a) + 0.01 * k, 0.01 * k, std::sin(a));
    }
    Toolpath tp = lines(oblique);
    const std::size_t before = tp.moves.size();
    CHECK(fitArcs(tp, 0.005).arcs == 0);
    CHECK(tp.moves.size() == before);
}

TEST_CASE("arcs become short lines when smoothing is off", "[toolpath][smoothing]") {
    Toolpath tp;
    tp.start = Vec3(10, 0, 0);
    Move arc;
    arc.kind = MoveKind::ArcCCW;
    arc.end = Vec3(-10, 0, 0);
    arc.center = Vec3(0, 0, 0);
    arc.feedRate = 10.0;
    tp.moves.push_back(arc);
    Move line;
    line.kind = MoveKind::Linear;
    line.end = Vec3(-10, -5, 0);
    line.feedRate = 10.0;
    tp.moves.push_back(line);
    CHECK(linearizeArcs(tp, 0.001) == 1);
    REQUIRE(tp.moves.size() > 20);
    for (std::size_t k = 0; k + 1 < tp.moves.size(); ++k) {
        CHECK(tp.moves[k].kind == MoveKind::Linear);
        CHECK_THAT(tp.moves[k].end.norm(), WithinAbs(10.0, 1e-9)); // on the half circle
        CHECK(tp.moves[k].end.y() >= -1e-12);                      // counter-clockwise: over +Y
    }
    CHECK((tp.moves[tp.moves.size() - 2].end - Vec3(-10, 0, 0)).norm() < 1e-9);
    CHECK((tp.moves.back().end - Vec3(-10, -5, 0)).norm() < 1e-12);
    CHECK(linearizeArcs(tp, 0.001) == 0);
}

TEST_CASE("toolpaths in another frame keep what that frame can hold", "[toolpath][frame]") {
    Toolpath tp;
    tp.start = Vec3(0, 0, 10);
    PathBuilder b(tp);
    b.rapid({10, 0, 2});
    b.feed({10, 0, -1}, FeedClass::Plunge, 1.0);
    b.arc({-10, 0, -1}, {0, 0}, false, FeedClass::Cut, 5.0);
    DrillCycle drill;
    drill.topZ = 0;
    drill.bottomZ = -8;
    drill.retractZ = 2;
    drill.feedRate = 2.0;
    b.cycle({5, 5}, drill);
    const double length = computeStats(tp).cutLength;

    SECTION("a turn about Z and a shift keep arcs and cycles") {
        Transform3 t = Transform3::Identity();
        t.linear() = Eigen::AngleAxisd(kPi / 2, Vec3::UnitZ()).toRotationMatrix();
        t.translation() = Vec3(1, 2, 3);
        const Toolpath moved = transformed(tp, t);
        REQUIRE(moved.moves.size() == tp.moves.size());
        CHECK(moved.moves[2].kind == MoveKind::ArcCCW);
        CHECK((moved.moves[2].center - Vec3(1, 2, 2)).norm() < 1e-12);
        CHECK((moved.moves[2].end - Vec3(1, -8, 2)).norm() < 1e-12);
        CHECK(moved.moves[3].kind == MoveKind::Cycle);
        CHECK_THAT(moved.cycles[0].bottomZ, WithinAbs(-5.0, 1e-12));
        CHECK_THAT(computeStats(moved).cutLength, WithinRel(length, 1e-9));
        CHECK((moved.start - Vec3(1, 2, 13)).norm() < 1e-12);
    }
    SECTION("a tilt makes lines of the arc, expands the cycle and turns the tool axis") {
        // The frame's Z along -Y.
        Transform3 t = Transform3::Identity();
        t.linear().col(0) = Vec3::UnitX();
        t.linear().col(1) = Vec3::UnitZ();
        t.linear().col(2) = -Vec3::UnitY();
        const Toolpath moved = transformed(tp, t, 1e-3);
        CHECK(moved.cycles.empty());
        for (const Move& m : moved.moves) {
            CHECK_FALSE(m.isArc());
            CHECK(m.kind != MoveKind::Cycle);
            CHECK((m.axis - Vec3(0, -1, 0)).norm() < 1e-12);
        }
        CHECK(isMultiAxis(moved));
        CHECK_THAT(computeStats(moved).cutLength, WithinRel(length, 1e-4));
        // The plunge goes along -Z of the frame: +Y here.
        CHECK((moved.moves[1].end - Vec3(10, 1, 0)).norm() < 1e-12);
        // The way back is the same path.
        const Toolpath back = transformed(moved, t.inverse());
        CHECK((back.moves.back().end - Vec3(5, 5, 2)).norm() < 1e-9);
    }
}

TEST_CASE("a machine function rides on a dwell, in JSON and comparisons", "[toolpath][barpull]") {
    Toolpath tp;
    tp.start = Vec3(0, 0, 5);
    PathBuilder b(tp);
    b.feed(Vec3(0, 0, -10), FeedClass::Plunge, 5.0);
    Move open;
    open.kind = MoveKind::Dwell;
    open.end = b.position();
    open.dwell = 0.5;
    open.function = MachineFunction::ChuckOpen;
    tp.moves.push_back(open);
    const Json j = toJson(tp);
    CHECK(j["moves"][1]["fn"] == "chuck_open");
    CHECK_FALSE(j["moves"][0].contains("fn"));
    const Toolpath back = toolpathFromJson(j);
    CHECK(back.moves[1].function == MachineFunction::ChuckOpen);
    CHECK(compareToolpaths(tp, back).value_or("") == "");
    Toolpath changed = back;
    changed.moves[1].function = MachineFunction::ChuckClose;
    CHECK(compareToolpaths(tp, changed).value_or("").find("machine function") != std::string::npos);
    for (const MachineFunction f :
         {MachineFunction::None, MachineFunction::ChuckOpen, MachineFunction::ChuckClose,
          MachineFunction::BarFeederOn, MachineFunction::BarFeederOff}) {
        CHECK(parseMachineFunction(toString(f)) == f);
    }
    Json bad = j;
    bad["moves"][1]["fn"] = "launch";
    CHECK_THROWS(toolpathFromJson(bad));
}

TEST_CASE("fixture hits follow their moves through cycles, frames and JSON",
          "[toolpath][fixture_hits]") {
    Toolpath tp;
    tp.start = Vec3(0, 0, 10);
    PathBuilder b(tp);
    b.rapid({10, 0, 2});
    b.feed({10, 0, -1}, FeedClass::Plunge, 1.0);
    b.arc({-10, 0, -1}, {0, 0}, false, FeedClass::Cut, 5.0);
    DrillCycle drill;
    drill.topZ = 0;
    drill.bottomZ = -8;
    drill.retractZ = 2;
    drill.feedRate = 2.0;
    b.cycle({5, 5}, drill);
    b.rapid({5, 5, 20});
    REQUIRE(tp.moves.size() == 5);
    FixtureHit arc;
    arc.firstMove = 2;
    arc.lastMove = 2;
    arc.toolPart = "tool holder";
    arc.body = "Jaw 1";
    arc.distance = 0.4;
    arc.clearance = 1.0;
    arc.position = Vec3(-10, 1, 3);
    arc.tip = Vec3(-10, 0, -1);
    arc.rotary = "A";
    arc.angle = 112.0;
    FixtureHit hole = arc;
    hole.firstMove = 3;
    hole.lastMove = 4;
    hole.contact = true;
    hole.distance = 0.0;
    tp.fixtureHits = {arc, hole};
    CHECK(tp.hasFixtureContact());

    // The drill cycle (move 3) becomes 4 moves: the hole's hit covers them and the rapid after.
    std::vector<std::size_t> firstOf;
    const Toolpath flat = expandCycles(tp, {}, &firstOf);
    REQUIRE(firstOf.size() == tp.moves.size() + 1);
    CHECK(firstOf.back() == flat.moves.size());
    REQUIRE(flat.fixtureHits.size() == 2);
    CHECK(flat.fixtureHits[0].firstMove == 2);
    CHECK(flat.fixtureHits[0].lastMove == 2);
    CHECK(flat.fixtureHits[1].firstMove == 3);
    CHECK(flat.fixtureHits[1].lastMove == flat.moves.size() - 1);
    for (std::size_t e = 0; e < flat.moves.size(); ++e) {
        const std::size_t k = moveBeforeExpansion(firstOf, e);
        CHECK(firstOf[k] <= e);
        CHECK(e < firstOf[k + 1]);
    }

    // A tilt makes lines of the arc: the arc's hit covers them all, and its points move.
    Transform3 t = Transform3::Identity();
    t.linear().col(0) = Vec3::UnitX();
    t.linear().col(1) = Vec3::UnitZ();
    t.linear().col(2) = -Vec3::UnitY();
    const Toolpath moved = transformed(tp, t, 1e-3);
    REQUIRE(moved.fixtureHits.size() == 2);
    const FixtureHit& m = moved.fixtureHits[0];
    CHECK(m.firstMove == 2);
    CHECK(m.lastMove > m.firstMove);
    CHECK(moved.moves[m.lastMove].end.isApprox(t * Vec3(-10, 0, -1), 1e-9));
    CHECK(moved.moves[m.lastMove + 1].feedClass != FeedClass::Cut);
    CHECK(m.tip.isApprox(t * arc.tip, 1e-12));
    CHECK(m.position.isApprox(t * arc.position, 1e-12));
    CHECK(m.angle == 112.0); // as the setup reads it
    CHECK(moved.fixtureHits[1].lastMove == moved.moves.size() - 1);

    // Saved and read back as they were; a toolpath saved without them has none.
    const Toolpath back = toolpathFromJson(parseJson(dumpJson(toJson(tp)), "tp"));
    CHECK(back.fixtureHits == tp.fixtureHits);
    Json old = toJson(tp);
    old.erase("fixture_hits");
    CHECK(toolpathFromJson(old).fixtureHits.empty());
}
