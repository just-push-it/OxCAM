// SPDX-FileCopyrightText: OxCAM contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#include <ocam/machine/Kinematics.hpp>

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>
#include <catch2/matchers/catch_matchers_floating_point.hpp>
#include <catch2/matchers/catch_matchers_string.hpp>

#include <algorithm>
#include <cmath>
#include <limits>
#include <random>
#include <utility>
#include <vector>

using namespace ocam;
using namespace ocam::machine;
using Catch::Matchers::ContainsSubstring;
using Catch::Matchers::WithinAbs;

namespace {

Machine testMachine(Kinematics k) {
    Machine m;
    m.id = std::string(toString(k));
    m.name = m.id;
    m.kinematics = k;
    m.axes = {{"X", -500, 500, 0}, {"Y", -500, 500, 0}, {"Z", -500, 500, 0}};
    switch (k) {
    case Kinematics::Mill4A:
        m.axes.push_back({"A", 0, 0, 0, true});
        break;
    case Kinematics::Mill5TableAC:
        m.axes.push_back({"A", -120, 120, 0});
        m.axes.push_back({"C", 0, 0, 0, true});
        break;
    case Kinematics::Mill5TableBC:
    case Kinematics::Mill5HeadTableBC:
    case Kinematics::Mill5HeadBC:
        m.axes.push_back({"B", -120, 120, 0});
        m.axes.push_back({"C", 0, 0, 0, true});
        break;
    default:
        break;
    }
    m.maxSpindle = 200;
    m.maxFeed = 100;
    m.rapidRate = 500;
    m.pivotLength = k == Kinematics::Mill5HeadTableBC || k == Kinematics::Mill5HeadBC ? 150 : 0;
    return m;
}

Vec3 randomAxis(std::mt19937& rng, bool fourAxis) {
    std::uniform_real_distribution<double> u(-1.0, 1.0);
    for (;;) {
        Vec3 v(fourAxis ? 0.0 : u(rng), u(rng), u(rng));
        if (v.norm() > 0.2 && v.norm() <= 1.0 && v.normalized().z() > -0.3) {
            return v.normalized();
        }
    }
}

} // namespace

TEST_CASE("inverse kinematics round trips for every kinematic class", "[machine][kinematics]") {
    const Kinematics k =
        GENERATE(Kinematics::Mill4A, Kinematics::Mill5TableAC, Kinematics::Mill5TableBC,
                 Kinematics::Mill5HeadTableBC, Kinematics::Mill5HeadBC);
    const Machine m = testMachine(k);
    REQUIRE(m.validate().empty());
    std::mt19937 rng(42 + static_cast<int>(k));
    std::uniform_real_distribution<double> angle(-3.0, 3.0);
    std::uniform_real_distribution<double> coord(-100.0, 100.0);
    for (int trial = 0; trial < 300; ++trial) {
        const Vec3 u = randomAxis(rng, k == Kinematics::Mill4A);
        const auto sols = axisSolutions(m, u);
        INFO("kinematics " << toString(k) << " axis " << u.transpose());
        REQUIRE_FALSE(sols.empty());
        for (const IndexAngles& s : sols) {
            CHECK((toolAxis(m, s) - u).norm() < 1e-9);
        }
        // Forward then inverse from random rotary positions (within limits).
        IndexAngles q;
        q.a = k == Kinematics::Mill4A ? angle(rng)
                                      : (k == Kinematics::Mill5TableAC ? 0.6 * angle(rng) : 0.0);
        q.b = k == Kinematics::Mill4A || k == Kinematics::Mill5TableAC ? 0.0 : 0.6 * angle(rng);
        q.c = k == Kinematics::Mill4A ? 0.0 : angle(rng);
        const Vec3 v = toolAxis(m, q);
        const auto back = axisSolutions(m, v, &q);
        REQUIRE_FALSE(back.empty());
        const bool found = std::any_of(back.begin(), back.end(), [&](const IndexAngles& s) {
            return std::abs(s.a - q.a) + std::abs(s.b - q.b) + std::abs(s.c - q.c) < 1e-7;
        });
        CHECK(found);
        // Machine positions without TCP invert exactly.
        const Vec3 tip(coord(rng), coord(rng), coord(rng));
        const Vec3 x = machinePosition(m, q, tip, 80.0);
        CHECK((tipFromMachine(m, q, x, 80.0) - tip).norm() < 1e-9);
    }
}

TEST_CASE("kinematic conventions of the rotary axes", "[machine][kinematics]") {
    // 4th axis: A turns the part about X; a radial tool axis at angle t from +Z towards +Y is
    // brought up by A = t.
    const Machine m4 = testMachine(Kinematics::Mill4A);
    const double t = 0.7;
    const auto s4 = axisSolutions(m4, Vec3(0, std::sin(t), std::cos(t)));
    REQUIRE(s4.size() == 1);
    CHECK_THAT(s4[0].a, WithinAbs(t, 1e-12));
    CHECK(axisSolutions(m4, Vec3(0.1, 0, 1).normalized()).empty());
    // The point on the cylinder at that angle is moved to the top by the table.
    const Vec3 p(5, 20 * std::sin(t), 20 * std::cos(t));
    CHECK((machinePosition(m4, s4[0], p, 0) - Vec3(5, 0, 20)).norm() < 1e-12);

    // Head-table: B tilts the head towards +X for positive angles; the head machine moves the
    // tip by (pivot + length)(d - Z).
    const Machine hb = testMachine(Kinematics::Mill5HeadTableBC);
    IndexAngles q;
    q.b = kPi / 2;
    CHECK((toolAxis(hb, q) - Vec3::UnitX()).norm() < 1e-12);
    CHECK((machinePosition(hb, q, Vec3::Zero(), 50) - Vec3(200, 0, -200)).norm() < 1e-9);

    // Straight up keeps the rotating axis where it was (singular position).
    const Machine ac = testMachine(Kinematics::Mill5TableAC);
    IndexAngles near;
    near.c = 1.234;
    const auto up = axisSolutions(ac, Vec3::UnitZ(), &near);
    REQUIRE_FALSE(up.empty());
    CHECK_THAT(up[0].c, WithinAbs(1.234, 1e-12));
    CHECK_THAT(up[0].a, WithinAbs(0.0, 1e-12));

    // Unreachable: beyond the tilt limit of +-120 degrees.
    CHECK(axisSolutions(ac, Vec3(0, 0, -1)).empty());
}

TEST_CASE("rotary planning keeps the axes continuous", "[machine][kinematics]") {
    const Machine ac = testMachine(Kinematics::Mill5TableAC);
    // The tool axis circles the vertical at 30 degrees for two turns: C must keep turning
    // instead of jumping back at +-180 degrees.
    std::vector<Vec3> axes;
    const double tilt = degToRad(30.0);
    for (int k = 0; k <= 720; k += 5) {
        const double az = degToRad(k);
        axes.emplace_back(std::sin(tilt) * std::cos(az), std::sin(tilt) * std::sin(az),
                          std::cos(tilt));
    }
    const RotaryPlan plan = planRotary(ac, axes);
    REQUIRE(plan.errors.empty());
    double maxStep = 0.0;
    IndexAngles prev = plan.start;
    for (const IndexAngles& q : plan.angles) {
        maxStep = std::max({maxStep, std::abs(q.a - prev.a), std::abs(q.c - prev.c)});
        prev = q;
    }
    CHECK(maxStep < degToRad(5.01));
    CHECK_THAT(std::abs(plan.angles.back().c - plan.start.c), WithinAbs(4.0 * kPi, 1e-9));

    // With C limited to +-200 degrees two turns do not fit: refused (#328), where it used to
    // flip to the other solution in the middle of the motion.
    Machine limited = ac;
    limited.axes.back() = {"C", -200, 200, 0};
    const RotaryPlan refused = planRotary(limited, axes);
    REQUIRE(refused.errors.size() == 1);
    CHECK_THAT(refused.errors.front(), ContainsSubstring("C reaches") && ContainsSubstring("200°"));
}

TEST_CASE("a limited rotary axis refuses a wrapped toolpath it cannot follow (#328)",
          "[machine][kinematics][rotary]") {
    // A wrapped toolpath round a cylinder of radius 20 about X, the tool radial, from A 0
    // through `degrees`.
    const auto wrapped = [](int degrees) {
        toolpath::Toolpath tp;
        tp.spindleSpeed = 100;
        tp.start = Vec3(0, 0, 40);
        for (int k = 0; k <= degrees; k += 5) {
            const double a = degToRad(k);
            const Vec3 axis(0.0, std::sin(a), std::cos(a));
            toolpath::Move m;
            m.kind = k == 0 ? toolpath::MoveKind::Rapid : toolpath::MoveKind::Linear;
            m.feedClass = k == 0 ? toolpath::FeedClass::Rapid : toolpath::FeedClass::Cut;
            m.end = Vec3(0.1 * k, 0, 0) + 20.0 * axis;
            m.axis = axis;
            m.feedRate = k == 0 ? 0.0 : 10.0;
            tp.moves.push_back(m);
        }
        return tp;
    };
    const Machine endless = testMachine(Kinematics::Mill4A);
    Machine limited = endless;
    limited.axes.back() = {"A", -180, 180, 0};
    REQUIRE(limited.validate().empty());

    // A turn and a half: on a continuous A, as it is; on A +-180, refused, naming the angle and
    // the limit. The simulation's track says the same.
    const toolpath::Toolpath turnAndHalf = wrapped(540);
    const SolveResult free = solve(endless, turnAndHalf, Transform3::Identity(), SolveOptions{});
    REQUIRE(free.ok());
    CHECK_THAT(free.rotary->angles.back().a, WithinAbs(3.0 * kPi, 1e-9));
    const SolveResult refused = solve(limited, turnAndHalf, Transform3::Identity(), SolveOptions{});
    REQUIRE(refused.errors.size() == 1);
    CHECK_THAT(refused.errors.front(),
               ContainsSubstring("A reaches 540°, above the machine's A max 180°") &&
                   ContainsSubstring("machine library"));
    const RotaryTrack track = rotaryTrack(limited, turnAndHalf, Transform3::Identity());
    CHECK(track.errors == refused.errors);

    // Within the limits it is as on a continuous A.
    const SolveResult half = solve(limited, wrapped(180), Transform3::Identity(), SolveOptions{});
    REQUIRE(half.ok());
    CHECK_THAT(half.rotary->angles.back().a, WithinAbs(kPi, 1e-9));

    // A turn earlier fits: A -400 to -50 takes 0 to 270 as -360 to -90.
    limited.axes.back() = {"A", -400, -50, 0};
    const SolveResult earlier =
        solve(limited, wrapped(270), Transform3::Identity(), SolveOptions{});
    REQUIRE(earlier.ok());
    CHECK_THAT(earlier.rotary->start.a, WithinAbs(-2.0 * kPi, 1e-9));
    CHECK_THAT(earlier.rotary->angles.back().a, WithinAbs(-0.5 * kPi, 1e-9));
    for (const IndexAngles& q : earlier.rotary->angles) {
        CHECK(limited.axis("A")->within(q.a * 180.0 / kPi));
    }

    // Out clear of the part at 270 degrees and on to 300: the table may turn whole turns on the
    // way. Unwound towards 0 there, the two stretches together span 360 degrees, more than A
    // -400 to -50 takes; each turned on its own, they fit: -360 to -90, then -90 to -60.
    toolpath::Toolpath twice = wrapped(270);
    twice.start = Vec3(0, 0, -100); // every rapid above it is clear
    const auto move = [&](toolpath::MoveKind kind, int degrees, double radius) {
        const double a = degToRad(degrees);
        const Vec3 axis(0.0, std::sin(a), std::cos(a));
        toolpath::Move m;
        m.kind = kind;
        m.feedClass = kind == toolpath::MoveKind::Rapid ? toolpath::FeedClass::Rapid
                                                        : toolpath::FeedClass::Cut;
        m.end = Vec3(27.0, 0, 0) + radius * axis;
        m.axis = axis;
        m.feedRate = kind == toolpath::MoveKind::Rapid ? 0.0 : 10.0;
        twice.moves.push_back(m);
    };
    move(toolpath::MoveKind::Rapid, 270, 60.0);
    move(toolpath::MoveKind::Rapid, 270, 20.0);
    for (int k = 275; k <= 300; k += 5) {
        move(toolpath::MoveKind::Linear, k, 20.0);
    }
    const SolveResult stretches = solve(limited, twice, Transform3::Identity(), SolveOptions{});
    REQUIRE(stretches.ok());
    CHECK_THAT(stretches.rotary->start.a, WithinAbs(-2.0 * kPi, 1e-9));
    CHECK_THAT(stretches.rotary->angles.back().a, WithinAbs(degToRad(-60.0), 1e-9));
    for (const IndexAngles& q : stretches.rotary->angles) {
        CHECK(limited.axis("A")->within(q.a * 180.0 / kPi, 1e-6));
    }
}

TEST_CASE("a lathe's live tool keeps a limited C within its limits (#328)",
          "[machine][kinematics][rotary]") {
    // Polar interpolation on the face, below the spindle's centre: C -90 degrees.
    toolpath::Toolpath tp;
    tp.live = true;
    tp.liveAxes = toolpath::LiveAxes::Polar;
    tp.start = Vec3(0, -10, 5);
    toolpath::Move m;
    m.kind = toolpath::MoveKind::Linear;
    m.end = Vec3(0, -5, 5);
    m.feedRate = 10.0;
    tp.moves.push_back(m);
    Machine lathe = genericLatheLive();
    lathe.axes.push_back({"C", -180, 180, 0});
    const SolveResult within = solve(lathe, tp, Transform3::Identity(), SolveOptions{});
    REQUIRE(within.rotary);
    CHECK(within.errors.empty());
    CHECK_THAT(within.rotary->angles.back().c, WithinAbs(-0.5 * kPi, 1e-9));
    lathe.axes.back() = {"C", 0, 90, 0};
    const SolveResult refused = solve(lathe, tp, Transform3::Identity(), SolveOptions{});
    REQUIRE(refused.errors.size() == 1);
    CHECK_THAT(refused.errors.front(), ContainsSubstring("C reaches -90°"));
    CHECK_THAT(refused.errors.front(), ContainsSubstring("below the machine's C min 0°"));
}

TEST_CASE("polar interpolation checks the C the control turns, feeds and arcs too (#328)",
          "[machine][kinematics][rotary]") {
    // On the face, 10 mm out at `degrees` around the spindle.
    const auto at = [](double degrees) {
        const double a = degToRad(degrees);
        return Vec3(10.0 * std::cos(a), 10.0 * std::sin(a), 5.0);
    };
    const auto polar = [&](double from, toolpath::MoveKind kind, double to) {
        toolpath::Toolpath tp;
        tp.live = true;
        tp.liveAxes = toolpath::LiveAxes::Polar;
        tp.start = at(from);
        toolpath::Move m;
        m.kind = kind;
        m.end = at(to);
        m.center = Vec3(0, 0, 5);
        m.feedRate = kind == toolpath::MoveKind::Rapid ? 0.0 : 10.0;
        tp.moves.push_back(m);
        return tp;
    };
    const auto cOn = [](double min, double max) {
        Machine lathe = genericLatheLive();
        lathe.axes.push_back({"C", min, max, 0});
        return lathe;
    };
    const auto solved = [](const Machine& m, const toolpath::Toolpath& tp) {
        return solve(m, tp, Transform3::Identity(), SolveOptions{});
    };

    // Across +X, a rapid from 351.5 to 8.5 degrees turns C 17 degrees: -8.5 to 8.5.
    const SolveResult seam = solved(cOn(-180, 180), polar(351.5, toolpath::MoveKind::Rapid, 8.5));
    CHECK(seam.errors.empty());
    REQUIRE(seam.rotary);
    CHECK_THAT(seam.rotary->start.c, WithinAbs(degToRad(-8.5), 1e-9));
    CHECK_THAT(seam.rotary->angles.back().c, WithinAbs(degToRad(8.5), 1e-9));
    // From -30 to 30 degrees on C +-90.
    const SolveResult across = solved(cOn(-90, 90), polar(-30, toolpath::MoveKind::Rapid, 30));
    CHECK(across.errors.empty());
    REQUIRE(across.rotary);
    CHECK_THAT(across.rotary->start.c, WithinAbs(degToRad(-30.0), 1e-9));

    // A feed or an arc from 0 to 90 degrees: the control turns C to 90, beyond C +-45. The
    // program's feed itself stays in X and Y.
    for (const toolpath::MoveKind kind : {toolpath::MoveKind::Linear, toolpath::MoveKind::ArcCCW}) {
        const SolveResult over = solved(cOn(-45, 45), polar(0, kind, 90));
        REQUIRE(over.errors.size() == 1);
        CHECK_THAT(over.errors.front(), ContainsSubstring("move 1: C reaches 90°"));
        CHECK_THAT(over.errors.front(), ContainsSubstring("above the machine's C max 45°"));
        CHECK(over.path.moves.back().kind == kind);
        CHECK(solved(cOn(-180, 180), polar(0, kind, 90)).errors.empty());
    }
    // 0 to 90 degrees on C 300 to 400: a turn earlier, 360 to 450, does not fit either; on C
    // 300 to 460 it does.
    CHECK_FALSE(solved(cOn(300, 400), polar(0, toolpath::MoveKind::Linear, 90)).errors.empty());
    const SolveResult later = solved(cOn(300, 460), polar(0, toolpath::MoveKind::Linear, 90));
    CHECK(later.errors.empty());
    REQUIRE(later.rotary);
    CHECK_THAT(later.rotary->start.c, WithinAbs(2.0 * kPi, 1e-9));

    // The whole turns fit within what the check allows: at 0 degrees exactly C max 0 needs no
    // turn; 1e-7 degrees past it, a turn back. Limits of any size turn nothing.
    const auto held = [&](double degrees) {
        return polar(degrees, toolpath::MoveKind::Linear, degrees);
    };
    const SolveResult atMax = solved(cOn(-400, 0), held(0.0));
    CHECK(atMax.errors.empty());
    REQUIRE(atMax.rotary);
    CHECK(atMax.rotary->start.c == 0.0);
    const SolveResult past = solved(cOn(-400, 0), held(1e-7));
    CHECK(past.errors.empty());
    REQUIRE(past.rotary);
    CHECK_THAT(past.rotary->start.c, WithinAbs(degToRad(1e-7) - 2.0 * kPi, 1e-12));
    const SolveResult wide = solved(cOn(-1e12, 1e12), held(30.0));
    CHECK(wide.errors.empty());
    REQUIRE(wide.rotary);
    CHECK_THAT(wide.rotary->start.c, WithinAbs(degToRad(30.0), 1e-12));

    // A circle that passes close to the spindle's axis, leaving it out: C turns back at about
    // +-89.92 degrees, where the line from the axis touches it, between the arc's samples.
    toolpath::Toolpath near;
    near.live = true;
    near.liveAxes = toolpath::LiveAxes::Polar;
    near.start = Vec3(0.02000001, 0, 5);
    toolpath::Move circle;
    circle.kind = toolpath::MoveKind::ArcCCW;
    circle.end = near.start;
    circle.center = Vec3(0.01000001, 0, 5);
    circle.feedRate = 10.0;
    near.moves.push_back(circle);
    const SolveResult tight = solved(cOn(-89, 89), near);
    REQUIRE(tight.errors.size() == 1);
    CHECK_THAT(tight.errors.front(),
               ContainsSubstring("move 1: C reaches") && ContainsSubstring("89.919°"));
    CHECK(solved(cOn(-90, 90), near).errors.empty());

    // A circle round the spindle's axis, which lies 0.0001 mm inside it, nearer than the chord
    // tolerance: C makes a whole turn the arc's way, though between the arc's few samples the
    // other way is shorter.
    const auto around = [](toolpath::MoveKind kind) {
        toolpath::Toolpath tp;
        tp.live = true;
        tp.liveAxes = toolpath::LiveAxes::Polar;
        tp.start = Vec3(0.0199, 0, 5);
        toolpath::Move arc;
        arc.kind = kind;
        arc.end = tp.start;
        arc.center = Vec3(0.0099, 0, 5);
        arc.feedRate = 10.0;
        tp.moves.push_back(arc);
        return tp;
    };
    const toolpath::Toolpath ccw = around(toolpath::MoveKind::ArcCCW);
    for (const double limit : {90.0, 180.0}) {
        const SolveResult refused = solved(cOn(-limit, limit), ccw);
        REQUIRE(refused.errors.size() == 1);
        CHECK_THAT(refused.errors.front(), ContainsSubstring("move 1: C reaches"));
    }
    const SolveResult turn = solved(cOn(-10, 370), ccw);
    CHECK(turn.errors.empty());
    REQUIRE(turn.rotary);
    CHECK_THAT(turn.rotary->start.c, WithinAbs(0.0, 1e-12));
    const SolveResult back = solved(cOn(-370, 10), around(toolpath::MoveKind::ArcCW));
    CHECK(back.errors.empty());
    // An arc in ZX or YZ moves the tool along a line in XY: C is furthest round where the arc is
    // furthest along X or Y, between the ends of an arc of one segment. Here C reaches 45
    // degrees halfway along and 44.9986 at the ends.
    SolveOptions fine;
    fine.tolerance = 0.0002;
    const auto offPlane = [](toolpath::ArcPlane plane) {
        toolpath::Toolpath tp;
        tp.live = true;
        tp.liveAxes = toolpath::LiveAxes::Polar;
        toolpath::Move arc;
        arc.kind = toolpath::MoveKind::ArcCCW;
        arc.plane = plane;
        arc.feedRate = 10.0;
        // In the arc's plane, from 0.1 rad before to 0.1 rad after where it is furthest.
        const double mid = plane == toolpath::ArcPlane::ZX ? -0.5 * kPi : 0.0;
        const Vec3 centre =
            plane == toolpath::ArcPlane::ZX ? Vec3(1.01, 1.0, 5.0) : Vec3(1.0, 0.99, 5.0);
        const auto on = [&](double a) {
            const Vec2 uv =
                toolpath::planeCoords(centre, plane) + 0.01 * Vec2(std::cos(a), std::sin(a));
            return toolpath::fromPlaneCoords(uv, toolpath::planeNormal(centre, plane), plane);
        };
        tp.start = on(mid - 0.1);
        arc.center = centre;
        arc.end = on(mid + 0.1);
        tp.moves.push_back(arc);
        return tp;
    };
    for (const toolpath::ArcPlane plane : {toolpath::ArcPlane::ZX, toolpath::ArcPlane::YZ}) {
        const toolpath::Toolpath tp = offPlane(plane);
        const SolveResult over = solve(cOn(-10, 44.999), tp, Transform3::Identity(), fine);
        REQUIRE(over.errors.size() == 1);
        CHECK_THAT(over.errors.front(), ContainsSubstring("move 1: C reaches") &&
                                            ContainsSubstring("above the machine's C max 44.999°"));
        CHECK(solve(cOn(-10, 45.001), tp, Transform3::Identity(), fine).errors.empty());
    }

    // Less than a whole turn of C, either way round.
    CHECK_FALSE(solved(cOn(-10, 340), ccw).errors.empty());
    CHECK_FALSE(solved(cOn(-10, 340), around(toolpath::MoveKind::ArcCW)).errors.empty());
}

TEST_CASE("at a clear rapid the table takes the branch the next stretch fits (#328)",
          "[machine][kinematics][rotary]") {
    // A 30, C 100 and A -30, C -80 point the tool the same way. On C -10 to 120 only the first
    // fits the cut after the rapid, though the second is the nearer from A 30, C 0.
    Machine ac = testMachine(Kinematics::Mill5TableAC);
    for (Axis& axis : ac.axes) {
        if (axis.name == "A") {
            axis = {"A", -120, 120, 0};
        } else if (axis.name == "C") {
            axis = {"C", -10, 120, 0};
        }
    }
    REQUIRE(ac.validate().empty());
    const auto at = [&](double a, double c) {
        IndexAngles q;
        q.a = degToRad(a);
        q.c = degToRad(c);
        return toolAxis(ac, q);
    };
    const Vec3 first = at(30, 0);
    const Vec3 second = at(30, 100);
    REQUIRE((at(-30, -80) - second).norm() < 1e-12);
    toolpath::Toolpath tp;
    tp.spindleSpeed = 100;
    tp.start = Vec3(0, 0, 50);
    const auto add = [&](toolpath::MoveKind kind, const Vec3& end, const Vec3& axis) {
        toolpath::Move m;
        m.kind = kind;
        m.feedClass = kind == toolpath::MoveKind::Rapid ? toolpath::FeedClass::Rapid
                                                        : toolpath::FeedClass::Cut;
        m.end = end;
        m.axis = axis;
        m.feedRate = kind == toolpath::MoveKind::Rapid ? 0.0 : 10.0;
        tp.moves.push_back(m);
    };
    add(toolpath::MoveKind::Rapid, Vec3(0, 0, 50), first);
    add(toolpath::MoveKind::Rapid, Vec3(0, 0, 10), first);
    add(toolpath::MoveKind::Linear, Vec3(5, 0, 0), first);
    add(toolpath::MoveKind::Rapid, Vec3(5, 0, 50), first);
    add(toolpath::MoveKind::Rapid, Vec3(5, 0, 50), second); // clear of the part
    add(toolpath::MoveKind::Rapid, Vec3(5, 0, 10), second);
    add(toolpath::MoveKind::Linear, Vec3(10, 0, 0), second);
    const SolveResult r = solve(ac, tp, Transform3::Identity(), SolveOptions{});
    CHECK(r.errors.empty());
    REQUIRE(r.rotary);
    CHECK_THAT(r.rotary->angles.back().a, WithinAbs(degToRad(30.0), 1e-9));
    CHECK_THAT(r.rotary->angles.back().c, WithinAbs(degToRad(100.0), 1e-9));
}

TEST_CASE("a rotary axis within the limit check's tolerance of a limit is within it (#328)",
          "[machine][kinematics][rotary]") {
    // A held at 0.75e-9 degrees past A max 120, within the 1e-9 the check allows.
    const double a = degToRad(120.0 + 0.75e-9);
    const Vec3 axis(0.0, std::sin(a), std::cos(a));
    toolpath::Toolpath tp;
    tp.spindleSpeed = 100;
    tp.start = Vec3(0, 0, 40);
    for (const toolpath::MoveKind kind : {toolpath::MoveKind::Rapid, toolpath::MoveKind::Linear}) {
        toolpath::Move m;
        m.kind = kind;
        m.feedClass = kind == toolpath::MoveKind::Rapid ? toolpath::FeedClass::Rapid
                                                        : toolpath::FeedClass::Cut;
        m.end = 20.0 * axis + Vec3(kind == toolpath::MoveKind::Rapid ? 0.0 : 5.0, 0, 0);
        m.axis = axis;
        m.feedRate = kind == toolpath::MoveKind::Rapid ? 0.0 : 10.0;
        tp.moves.push_back(m);
    }
    Machine m = testMachine(Kinematics::Mill4A);
    m.axes.back() = {"A", -120, 120, 0};
    const SolveResult r = solve(m, tp, Transform3::Identity(), SolveOptions{});
    CHECK(r.errors.empty());
    REQUIRE(r.rotary);
    CHECK_THAT(r.rotary->angles.back().a, WithinAbs(a, 1e-12));
}

TEST_CASE("the rotary table unwinds on rapids clear above the part", "[machine][kinematics]") {
    // Two loops round a boss (swarf, DL-0085): the tool leans 14 degrees towards the boss's axis
    // all the way round, each loop a whole turn of C. C is limited to +-360 degrees.
    Machine ac = testMachine(Kinematics::Mill5TableAC);
    ac.axes.back() = {"C", -360, 360, 0};
    const double tilt = degToRad(14.0);
    const auto axisAt = [&](double az) {
        return Vec3(-std::sin(tilt) * std::cos(az), -std::sin(tilt) * std::sin(az), std::cos(tilt));
    };
    const auto build = [&](double betweenZ) {
        toolpath::Toolpath tp;
        tp.spindleSpeed = 100;
        tp.start = Vec3(20, 0, 50);
        const auto add = [&](toolpath::MoveKind kind, const Vec3& end, const Vec3& axis) {
            toolpath::Move m;
            m.kind = kind;
            m.feedClass = kind == toolpath::MoveKind::Rapid ? toolpath::FeedClass::Rapid
                                                            : toolpath::FeedClass::Cut;
            m.end = end;
            m.axis = axis;
            m.feedRate = kind == toolpath::MoveKind::Rapid ? 0.0 : 10.0;
            tp.moves.push_back(m);
        };
        for (int loop = 0; loop < 2; ++loop) {
            add(toolpath::MoveKind::Rapid, Vec3(20, 0, loop == 0 ? 50 : betweenZ), axisAt(0));
            add(toolpath::MoveKind::Rapid, Vec3(20, 0, 10), axisAt(0));
            for (int k = 5; k <= 360; k += 5) {
                const double az = degToRad(k);
                add(toolpath::MoveKind::Linear, Vec3(20 * std::cos(az), 20 * std::sin(az), 10),
                    axisAt(az));
            }
            add(toolpath::MoveKind::Rapid, Vec3(20, 0, betweenZ), axisAt(0));
        }
        return tp;
    };
    const auto swings = [&](const SolveResult& r) {
        return std::count_if(r.warnings.begin(), r.warnings.end(), [](const std::string& w) {
            return w.find("swing") != std::string::npos;
        });
    };
    // Back up at the start height between the loops: C goes back a turn there, at the rapid.
    const SolveResult clear = solve(ac, build(50.0), Transform3::Identity(), SolveOptions{});
    REQUIRE(clear.ok());
    CHECK(swings(clear) == 0);
    double rapidTurn = 0.0;
    for (std::size_t k = 1; k < clear.path.moves.size(); ++k) {
        const double step = std::abs(clear.rotary->angles[k].c - clear.rotary->angles[k - 1].c);
        if (clear.path.moves[k].kind == toolpath::MoveKind::Rapid) {
            rapidTurn = std::max(rapidTurn, step);
        } else {
            CHECK(step < degToRad(5.01));
        }
    }
    CHECK_THAT(rapidTurn, WithinAbs(2.0 * kPi, 1e-9));
    // The machine simulation's track has the same positions.
    const RotaryTrack track = rotaryTrack(ac, build(50.0), Transform3::Identity());
    REQUIRE(track.angles.size() == clear.rotary->angles.size());
    for (std::size_t k = 0; k < track.angles.size(); ++k) {
        CHECK_THAT(track.angles[k].c, WithinAbs(clear.rotary->angles[k].c, 1e-12));
    }
    // Between the loops only part of the way up (still near the part): no unwinding, so the
    // second loop runs out of C. The solve refuses it (#328), where it used to jump a turn back
    // in the cut; on a continuous C it goes on.
    const SolveResult low = solve(ac, build(30.0), Transform3::Identity(), SolveOptions{});
    REQUIRE(low.errors.size() == 1);
    CHECK_THAT(low.errors.front(), ContainsSubstring("C reaches") && ContainsSubstring("360°"));
    const SolveResult endless = solve(testMachine(Kinematics::Mill5TableAC), build(30.0),
                                      Transform3::Identity(), SolveOptions{});
    REQUIRE(endless.ok());
    CHECK(swings(endless) == 0);
}

TEST_CASE("multi-axis solve with and without tool centre point control", "[machine][kinematics]") {
    // A radial plunge and a quarter turn around a cylinder of radius 20 about WCS X.
    toolpath::Toolpath tp;
    tp.spindleSpeed = 100;
    auto radial = [](double x, double ang, double r) {
        return std::pair{Vec3(x, r * std::sin(ang), r * std::cos(ang)),
                         Vec3(0, std::sin(ang), std::cos(ang))};
    };
    tp.start = radial(0, 0, 40).first;
    auto add = [&](toolpath::MoveKind kind, double x, double ang, double r) {
        toolpath::Move m;
        m.kind = kind;
        m.feedClass = kind == toolpath::MoveKind::Rapid ? toolpath::FeedClass::Rapid
                                                        : toolpath::FeedClass::Cut;
        std::tie(m.end, m.axis) = radial(x, ang, r);
        m.feedRate = kind == toolpath::MoveKind::Rapid ? 0.0 : 10.0;
        tp.moves.push_back(m);
    };
    add(toolpath::MoveKind::Rapid, 0, 0, 25);
    add(toolpath::MoveKind::Linear, 0, 0, 20);
    for (int k = 1; k <= 18; ++k) {
        add(toolpath::MoveKind::Linear, k * 0.5, degToRad(5.0 * k), 20);
    }
    REQUIRE(toolpath::isMultiAxis(tp));

    const Machine& m4 = genericMill4A();
    REQUIRE(m4.validate().empty());
    // The WCS sits on the A axis at the table centre.
    const Transform3 wcs = Transform3::Identity();

    SECTION("machine positions") {
        SolveOptions opt;
        opt.tcp = false;
        const SolveResult r = solve(m4, tp, wcs, opt);
        REQUIRE(r.ok());
        REQUIRE(r.rotary);
        CHECK(r.rotary->axes == "A");
        CHECK_FALSE(r.rotary->tcp);
        REQUIRE(r.rotary->angles.size() == r.path.moves.size());
        // Every move ends on top of the cylinder: X along, Y = 0, Z = radius (split points lie
        // on the chords of the CL path, just inside the radius).
        for (std::size_t k = 0; k < r.path.moves.size(); ++k) {
            const Vec3& e = r.path.moves[k].end;
            CHECK_THAT(e.y(), WithinAbs(0.0, 1e-9));
            CHECK(e.z() > 19.97);
            CHECK(e.z() < 25.0 + 1e-9);
        }
        CHECK_THAT(r.rotary->angles.back().a, WithinAbs(degToRad(90.0), 1e-9));
        // Linear X + A interpolation follows the cylinder: the chords of the CL path are what
        // splitting compares against, so moves of 5 degrees at radius 20 (sagitta 0.019 mm)
        // are split once at a tolerance of 0.01 mm.
        CHECK(r.path.moves.size() > tp.moves.size());
        // Inverse-time data: durations sum to the CL feed length / feed.
        double t = 0.0;
        for (double d : r.rotary->times) {
            t += d;
        }
        double len = 0.0;
        Vec3 p = tp.moves[0].end;
        for (std::size_t k = 1; k < tp.moves.size(); ++k) {
            len += (tp.moves[k].end - p).norm();
            p = tp.moves[k].end;
        }
        CHECK_THAT(t, WithinAbs(len / 10.0, 1e-9));
    }

    SECTION("tool centre point control") {
        const SolveResult r = solve(m4, tp, wcs, SolveOptions{});
        REQUIRE(r.ok());
        REQUIRE(r.rotary);
        CHECK(r.rotary->tcp);
        REQUIRE(r.path.moves.size() == tp.moves.size());
        for (std::size_t k = 0; k < tp.moves.size(); ++k) {
            CHECK((r.path.moves[k].end - tp.moves[k].end).norm() < 1e-12);
            CHECK((r.path.moves[k].axis - tp.moves[k].axis).norm() < 1e-12);
        }
    }

    SECTION("machines without the needed rotary axes") {
        CHECK_FALSE(solve(genericMill3(), tp, wcs, SolveOptions{}).ok());
        // A tool tilted about Y cannot be reached with A only.
        toolpath::Toolpath bad = tp;
        bad.moves.back().axis = Vec3(0.3, 0, 1).normalized();
        CHECK_FALSE(solve(m4, bad, wcs, SolveOptions{}).ok());
        // ...but the head-table machine reaches it.
        CHECK(solve(genericMill5HeadTableBC(), bad, wcs, SolveOptions{}).ok());
    }
}

TEST_CASE("built-in multi-axis machines and components", "[machine][kinematics]") {
    for (const Machine* m : builtinMachines()) {
        INFO(m->id);
        CHECK(m->validate().empty());
        CHECK(machineFromJson(toJson(*m), m->id) == *m);
        CHECK(builtinMachine(m->id) == m);
    }
    CHECK(genericMill4A().rotaryAxes() == "A");
    CHECK(genericMill5TableAC().rotaryAxes() == "AC");
    CHECK(genericMill5HeadTableBC().rotaryAxes() == "BC");
    CHECK(genericMill5HeadTableBC().pivotLength == 150.0);
    CHECK_FALSE(genericMill5TableAC().components.empty());
    const Component& nose = genericMill5TableAC().components.front();
    CHECK(nose.attach == Component::Attach::Head);
    CHECK(nose.shape == Component::Shape::Cylinder);
    CHECK_THAT(nose.convex().bounds().max.z(), WithinAbs(120.0, 1e-12));
}

TEST_CASE("index positions for a tool orientation on every kinematic class",
          "[machine][kinematics][orientation]") {
    // Table-table machines choose as for 3+2 setups.
    const Machine ac = testMachine(Kinematics::Mill5TableAC);
    const auto front = indexSolution(ac, -Vec3::UnitY());
    REQUIRE(front);
    CHECK(*front == *indexAngles(ac, -Vec3::UnitY()));
    CHECK_THAT(front->a, WithinAbs(-kPi / 2, 1e-12));
    CHECK_FALSE(indexSolution(ac, -Vec3::UnitZ())); // beyond A +-120
    for (const Kinematics k : {Kinematics::Mill4A, Kinematics::Mill5HeadTableBC,
                               Kinematics::Mill5HeadBC, Kinematics::Mill5TableBC}) {
        const Machine m = testMachine(k);
        const Vec3 axis = Vec3(0, 1, 1).normalized();
        const auto s = indexSolution(m, axis);
        INFO(toString(k));
        REQUIRE(s);
        CHECK((toolAxis(m, *s) - axis).norm() < 1e-9);
    }
    // 4th axis: only axes across X; head-table B/C: the smaller tilt.
    CHECK_FALSE(indexSolution(testMachine(Kinematics::Mill4A), Vec3::UnitX()));
    const auto side = indexSolution(testMachine(Kinematics::Mill5HeadTableBC), Vec3::UnitX());
    REQUIRE(side);
    CHECK_THAT(side->b, WithinAbs(kPi / 2, 1e-12));
    CHECK_THAT(side->c, WithinAbs(0.0, 1e-12));
    // Without rotary axes only up.
    const Machine three = testMachine(Kinematics::Mill3);
    CHECK(indexSolution(three, Vec3::UnitZ()));
    CHECK_FALSE(indexSolution(three, Vec3::UnitX()));
}

TEST_CASE("positional solve in an operation's own frame", "[machine][kinematics][orientation]") {
    // A toolpath along its frame's Z: a line, an arc and a drilling cycle.
    toolpath::Toolpath tp;
    tp.spindleSpeed = 100;
    tp.start = Vec3(0, 0, 10);
    {
        toolpath::Move m;
        m.kind = toolpath::MoveKind::Linear;
        m.end = Vec3(10, 0, -1);
        m.feedRate = 5;
        tp.moves.push_back(m);
        m.kind = toolpath::MoveKind::ArcCCW;
        m.end = Vec3(-10, 0, -1);
        m.center = Vec3(0, 0, -1);
        tp.moves.push_back(m);
        toolpath::DrillCycle c;
        c.topZ = 0;
        c.bottomZ = -5;
        c.retractZ = 2;
        c.feedRate = 2;
        tp.cycles.push_back(c);
        m = {};
        m.kind = toolpath::MoveKind::Cycle;
        m.end = Vec3(5, 5, 2);
        m.cycle = 0;
        tp.moves.push_back(m);
    }
    // The frame: Z along -Y (the front face), origin at (0, -20, 30) in the table frame.
    Transform3 frame = Transform3::Identity();
    frame.linear().col(0) = Vec3::UnitX();
    frame.linear().col(1) = Vec3::UnitZ();
    frame.linear().col(2) = -Vec3::UnitY();
    frame.translation() = Vec3(0, -20, 30);

    SECTION("trunnion: arcs and cycles stay, positions follow the work offset") {
        const Machine ac = testMachine(Kinematics::Mill5TableAC);
        const IndexAngles index = *indexSolution(ac, frame.linear().col(2));
        // The setup's offset: its origin (0, 0, 50) measured with the table at 0.
        const WorkOrigin setupOrigin{Vec3(0, 0, 50), {}};
        const SolveResult r = solveIndexed(ac, tp, frame, index, setupOrigin, {});
        REQUIRE(r.ok());
        REQUIRE(r.index);
        CHECK(*r.index == index);
        CHECK(r.path.moves[1].isArc());
        CHECK(r.path.moves[2].kind == toolpath::MoveKind::Cycle);
        // Machine position of a tip less the origin's: T p - o.
        const Mat3 T = tableRotation(ac, index);
        const Vec3 tip = frame * Vec3(10, 0, -1);
        CHECK((r.path.moves[0].end - (T * tip - Vec3(0, 0, 50))).norm() < 1e-9);
        // The tool is along machine Z: depths along the frame's Z are the program's.
        CHECK_THAT(r.path.moves[0].end.z() - r.path.start.z(), WithinAbs(-11.0, 1e-9));
        CHECK_THAT(r.path.cycles[0].bottomZ - r.path.cycles[0].retractZ, WithinAbs(-7.0, 1e-9));
        // Each move carries the tool axis in the table frame (for the back-plot).
        CHECK((r.path.moves[0].axis - Vec3(0, -1, 0)).norm() < 1e-9);

        // A work offset of its own at the frame origin: the origin is the program zero.
        const SolveResult own =
            solveIndexed(ac, tp, frame, index, {frame.translation(), index}, {});
        REQUIRE(own.ok());
        CHECK_THAT(own.path.moves[0].end.z(), WithinAbs(-1.0, 1e-9));
        CHECK_THAT(own.path.moves[0].end.head<2>().norm(), WithinAbs(10.0, 1e-9));
    }
    SECTION("tilted head: lines, expanded cycles, and the head offset") {
        const Machine bc = testMachine(Kinematics::Mill5HeadTableBC);
        const IndexAngles index = *indexSolution(bc, frame.linear().col(2));
        SolveOptions options;
        options.toolLength = 60;
        const SolveResult r = solveIndexed(bc, tp, frame, index, {}, options);
        REQUIRE(r.ok());
        for (const auto& m : r.path.moves) {
            CHECK_FALSE(m.isArc());
            CHECK(m.kind != toolpath::MoveKind::Cycle);
        }
        const Vec3 tip = frame * Vec3(10, 0, -1);
        CHECK((r.path.moves[0].end - machinePosition(bc, index, tip, 60)).norm() < 1e-9);
        // Tapping cannot follow a tilted head.
        toolpath::Toolpath tap = tp;
        tap.cycles[0].type = toolpath::CycleType::Tap;
        CHECK_FALSE(solveIndexed(bc, tap, frame, index, {}, options).ok());
    }
    SECTION("rotary positions that do not give the frame's axis are refused") {
        const Machine ac = testMachine(Kinematics::Mill5TableAC);
        CHECK_FALSE(solveIndexed(ac, tp, frame, IndexAngles{}, {}, {}).ok());
    }
}

TEST_CASE("a rapid that turns C and changes radius keeps within tolerance of its spiral (#388)",
          "[machine][kinematics][live]") {
    // From radius 1 at C 0 to radius 100 at C 10 degrees, along Z: the machine turns C and moves
    // X together, a spiral in the part. Sized from the radius alone, the first piece was 0.088
    // mm off it.
    const double tolerance = 0.01;
    const double z = 5.0;
    const Vec3 from(1.0, 0.0, z);
    const Vec3 to(100.0 * std::cos(degToRad(10.0)), 100.0 * std::sin(degToRad(10.0)), z);
    const auto spiral = [&](double t) {
        const double r = 1.0 + 99.0 * t;
        const double c = degToRad(10.0) * t;
        return Vec3(r * std::cos(c), r * std::sin(c), z);
    };
    // The furthest a point of the spiral is from the path's pieces, from `from` to `to`.
    const auto furthest = [&](const toolpath::Toolpath& out) {
        std::vector<Vec3> points{from};
        for (const toolpath::Move& m : out.moves) {
            if (m.kind == toolpath::MoveKind::Rapid) {
                points.push_back(m.end);
            }
        }
        REQUIRE(points.back().isApprox(to, 1e-9));
        double most = 0.0;
        for (int i = 0; i <= 2000; ++i) {
            const Vec3 p = spiral(i / 2000.0);
            double nearest = std::numeric_limits<double>::infinity();
            for (std::size_t k = 1; k < points.size(); ++k) {
                const Vec3 d = points[k] - points[k - 1];
                const double t = std::clamp((p - points[k - 1]).dot(d) / d.squaredNorm(), 0.0, 1.0);
                nearest = std::min(nearest, (p - (points[k - 1] + t * d)).norm());
            }
            most = std::max(most, nearest);
        }
        return most;
    };
    toolpath::Toolpath tp;
    tp.live = true;
    tp.start = from;
    toolpath::Move m;
    m.kind = toolpath::MoveKind::Rapid;
    m.feedClass = toolpath::FeedClass::Rapid;
    m.axis = Vec3::UnitZ();
    SECTION("a rapid") {
        m.end = to;
        tp.moves.push_back(m);
        CHECK(furthest(followC(tp, tolerance)) <= tolerance + 1e-9);
    }
    SECTION("a canned cycle's way to its hole") {
        toolpath::DrillCycle cycle;
        cycle.topZ = 0.0;
        cycle.bottomZ = -10.0;
        cycle.retractZ = z;
        tp.cycles.push_back(cycle);
        m.kind = toolpath::MoveKind::Cycle;
        m.feedClass = toolpath::FeedClass::Cut;
        m.cycle = 0;
        m.end = Vec3(to.x(), to.y(), cycle.bottomZ);
        tp.moves.push_back(m);
        CHECK(furthest(followC(tp, tolerance)) <= tolerance + 1e-9);
    }
}

TEST_CASE("a link across C 0 turns the part the short way, as the control does (#432)",
          "[machine][kinematics][live]") {
    // Two face holes at radius 20, one at C 350 and one at C 10 degrees. The program has C350
    // and C10, which the control turns 20 degrees through 0, not 340 back through 180.
    const double z = 5.0;
    const auto at = [&](double degrees) {
        return Vec3(20.0 * std::cos(degToRad(degrees)), 20.0 * std::sin(degToRad(degrees)), z);
    };
    const std::pair<double, double> ends = GENERATE(std::pair{350.0, 10.0}, std::pair{10.0, 350.0});
    const double fromC = ends.first;
    const double toC = ends.second;
    CAPTURE(fromC, toC);
    toolpath::Toolpath tp;
    tp.live = true;
    tp.start = at(fromC);
    toolpath::Move m;
    m.kind = toolpath::MoveKind::Rapid;
    m.feedClass = toolpath::FeedClass::Rapid;
    m.axis = Vec3::UnitZ();
    m.end = at(toC);
    tp.moves.push_back(m);
    const toolpath::Toolpath followed = followC(tp, 0.01);
    REQUIRE(followed.moves.size() > 1);
    REQUIRE(followed.moves.back().end.isApprox(at(toC), 1e-9));
    // Every point of the link lies on the 20 degrees between the holes, through C 0.
    for (const toolpath::Move& piece : followed.moves) {
        const double c = radToDeg(std::atan2(piece.end.y(), piece.end.x()));
        CHECK(std::abs(c) <= 10.0 + 1e-9);
        CHECK_THAT(piece.end.head<2>().norm(), WithinAbs(20.0, 0.01));
    }
    // The machine makes the link one rapid to the second hole's C.
    const SolveResult solved =
        solve(genericLatheLive(), followed, Transform3::Identity(), SolveOptions{});
    CHECK(solved.errors.empty());
    REQUIRE(solved.rotary);
    REQUIRE(solved.path.moves.size() == 1);
    CHECK_THAT(radToDeg(solved.rotary->start.c), WithinAbs(fromC, 1e-9));
    CHECK_THAT(radToDeg(solved.rotary->angles.back().c), WithinAbs(toC, 1e-9));
    // Read back from the project's cache, its points rounded to 1e-6 mm, it is still one rapid
    // (a reopened project posted it as one block per piece).
    toolpath::Toolpath cached = followed;
    const auto round6 = [](Vec3 p) {
        for (int k = 0; k < 3; ++k) {
            p[k] = std::round(p[k] * 1e6) / 1e6;
        }
        return p;
    };
    cached.start = round6(cached.start);
    for (toolpath::Move& piece : cached.moves) {
        piece.end = round6(piece.end);
    }
    CHECK(solve(genericLatheLive(), cached, Transform3::Identity(), SolveOptions{})
              .path.moves.size() == 1);
}

TEST_CASE("a cached link from near the axis is one rapid; one past half a turn is not merged",
          "[machine][kinematics][live]") {
    const auto round6 = [](Vec3 p) {
        for (int k = 0; k < 3; ++k) {
            p[k] = std::round(p[k] * 1e6) / 1e6;
        }
        return p;
    };
    const auto at = [](double radius, double degrees) {
        return Vec3(radius * std::cos(degToRad(degrees)), radius * std::sin(degToRad(degrees)),
                    5.0);
    };
    toolpath::Move rapid;
    rapid.kind = toolpath::MoveKind::Rapid;
    rapid.feedClass = toolpath::FeedClass::Rapid;
    rapid.axis = Vec3::UnitZ();
    SECTION("from 0.01 mm off the axis: rounding the start moves its C by 2e-5 rad") {
        toolpath::Toolpath tp;
        tp.live = true;
        tp.start = at(0.01, 20.0);
        rapid.end = at(20.0, 60.0);
        tp.moves.push_back(rapid);
        toolpath::Toolpath cached = followC(tp, 0.01);
        REQUIRE(cached.moves.size() > 1);
        cached.start = round6(cached.start);
        for (toolpath::Move& piece : cached.moves) {
            piece.end = round6(piece.end);
        }
        CHECK(solve(genericLatheLive(), cached, Transform3::Identity(), SolveOptions{})
                  .path.moves.size() == 1);
    }
    SECTION("rapids turning C on past 180 degrees are not one move, which would turn back") {
        toolpath::Toolpath tp;
        tp.live = true;
        tp.start = at(20.0, 0.0);
        for (int k = 1; k <= 32; ++k) {
            rapid.end = round6(at(20.0, radToDeg(0.1 * k)));
            tp.moves.push_back(rapid);
        }
        const SolveResult solved =
            solve(genericLatheLive(), tp, Transform3::Identity(), SolveOptions{});
        REQUIRE(solved.rotary);
        REQUIRE(solved.path.moves.size() > 1);
        double c = solved.rotary->start.c;
        for (const IndexAngles& q : solved.rotary->angles) {
            CHECK(std::remainder(q.c - c, 2.0 * kPi) > 0.0); // every move turns C forwards
            c = q.c;
        }
    }
}
