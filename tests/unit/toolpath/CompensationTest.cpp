// SPDX-FileCopyrightText: OxCAM contributors
// SPDX-License-Identifier: GPL-3.0-or-later
//
// The path the control makes of a program with G41/G42 (DL-0136).

#include <ocam/toolpath/Compensation.hpp>
#include <ocam/toolpath/Smoothing.hpp>

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <Eigen/Geometry>
#include <algorithm>
#include <cmath>
#include <initializer_list>
#include <numbers>
#include <string>
#include <vector>

using namespace ocam;
using namespace ocam::toolpath;
using Catch::Approx;

namespace {

constexpr double kR = 5.0;
constexpr double kZ = -3.0;

void add(Toolpath& t, MoveKind kind, const Vec3& end, const Vec2& centre = Vec2::Zero()) {
    Move m;
    m.kind = kind;
    m.feedClass = kind == MoveKind::Rapid ? FeedClass::Rapid : FeedClass::Cut;
    m.end = end;
    m.feedRate = kind == MoveKind::Rapid ? 0.0 : 2.0;
    if (m.isArc()) {
        m.center = Vec3(centre.x(), centre.y(), end.z());
    }
    t.moves.push_back(m);
}

/// A program that has gone down at (x, y).
Toolpath startAt(double x, double y, Compensation side) {
    Toolpath t;
    t.strategy = "contour2d";
    t.compensation = side;
    t.start = Vec3(x, y, 10.0);
    add(t, MoveKind::Linear, Vec3(x, y, kZ));
    return t;
}

void lines(Toolpath& t, std::initializer_list<Vec2> points) {
    for (const Vec2& p : points) {
        add(t, MoveKind::Linear, Vec3(p.x(), p.y(), kZ));
    }
}

void arc(Toolpath& t, const Vec2& end, const Vec2& centre, bool clockwise) {
    add(t, clockwise ? MoveKind::ArcCW : MoveKind::ArcCCW, Vec3(end.x(), end.y(), kZ), centre);
}

void up(Toolpath& t) {
    const Vec3 at = t.moves.back().end;
    add(t, MoveKind::Rapid, Vec3(at.x(), at.y(), 10.0));
}

/// Points along the feed moves in plan, from move `from` on.
std::vector<Vec2> along(const Toolpath& t, std::size_t from = 0) {
    std::vector<Vec2> points;
    Vec3 at = t.start;
    for (std::size_t i = 0; i < t.moves.size(); ++i) {
        const Move& m = t.moves[i];
        if (i >= from && m.kind != MoveKind::Rapid) {
            if (m.isArc()) {
                for (const Vec3& p : sampleArc(at, m, 1e-4)) {
                    points.push_back(p.head<2>());
                }
            } else {
                for (int k = 0; k <= 50; ++k) {
                    points.push_back((at + k / 50.0 * (m.end - at)).head<2>());
                }
            }
        }
        at = m.end;
    }
    return points;
}

/// Distance from `p` to the 40 mm square [0, 40] x [0, 40]: positive outside.
double fromSquare(const Vec2& p) {
    const Vec2 q = (p - Vec2(20, 20)).cwiseAbs() - Vec2(20, 20);
    return q.cwiseMax(0.0).norm() + std::min(std::max(q.x(), q.y()), 0.0);
}

bool near(const Vec3& p, double x, double y) {
    return (p.head<2>() - Vec2(x, y)).norm() < 1e-9;
}

} // namespace

TEST_CASE("control compensation: none is none", "[toolpath][compensation]") {
    Toolpath t = startAt(0, 0, Compensation::None);
    lines(t, {{10, 0}, {10, 10}});
    CHECK(compensatedByControl(t, kR) == t);
    // The nose of a turning tool is compensated otherwise.
    t.compensation = Compensation::Right;
    t.tipQuadrant = 3;
    CHECK(compensatedByControl(t, kR) == t);
    // Nothing on the offset page: the tool's centre runs the program.
    t.tipQuadrant = 0;
    const Toolpath still = compensatedByControl(t, 0.0);
    CHECK(still.moves == t.moves);
    CHECK(still.compensation == Compensation::None);
}

TEST_CASE("control compensation: outside a square, G41 and G42", "[toolpath][compensation]") {
    // Clockwise with the tool on the left, and the other way round with it on the right.
    for (const bool climb : {true, false}) {
        INFO((climb ? "G41" : "G42"));
        Toolpath t = startAt(20, -12, climb ? Compensation::Left : Compensation::Right);
        lines(t, {{20, -6}}); // on, square to the wall
        const double dir = climb ? -1.0 : 1.0;
        arc(t, {20 + 6 * dir, 0}, {20 + 6 * dir, -6}, !climb);
        if (climb) {
            lines(t, {{0, 0}, {0, 40}, {40, 40}, {40, 0}, {14, 0}});
        } else {
            lines(t, {{40, 0}, {40, 40}, {0, 40}, {0, 0}, {26, 0}});
        }
        lines(t, {{20 + 6 * dir, -12}}); // straight out
        up(t);
        const Toolpath c = compensatedByControl(t, kR);
        CHECK(c.compensation == Compensation::None);
        const std::vector<Vec2> points = along(c, 2);
        double least = 1e9;
        for (const Vec2& p : points) {
            least = std::min(least, fromSquare(p));
        }
        CHECK(least == Approx(kR).margin(1e-3));
        // Round the corners at the radius, and along every wall.
        for (const Vec2& wall : {Vec2(0, 20), Vec2(20, 40), Vec2(40, 20)}) {
            CHECK(std::ranges::any_of(points, [&](const Vec2& p) {
                return (p - wall).norm() < kR + 0.5 && fromSquare(p) < kR + 1e-6;
            }));
        }
        CHECK(std::ranges::count_if(c.moves, [](const Move& m) { return m.isArc(); }) == 5);
        // It ends where the program does once the offset comes off.
        CHECK(c.moves.back().kind == MoveKind::Rapid);
    }
}

TEST_CASE("control compensation: inside corners stop at both walls", "[toolpath][compensation]") {
    // Counter-clockwise inside the square, the tool on the left.
    Toolpath t = startAt(20, 14, Compensation::Left);
    lines(t, {{20, 0}, {40, 0}, {40, 40}, {0, 40}, {0, 0}, {20, 0}, {20, 14}});
    up(t);
    const Toolpath c = compensatedByControl(t, kR);
    CHECK(near(c.moves.at(1).end, 20, 5));
    CHECK(near(c.moves.at(2).end, 35, 5));
    CHECK(near(c.moves.at(3).end, 35, 35));
    CHECK(near(c.moves.at(4).end, 5, 35));
    CHECK(near(c.moves.at(5).end, 5, 5));
}

TEST_CASE("control compensation: walls with arcs", "[toolpath][compensation]") {
    SECTION("into a tangent fillet and out of it") {
        Toolpath t = startAt(20, 14, Compensation::Left);
        lines(t, {{20, 0}, {32, 0}});
        arc(t, {40, 8}, {32, 8}, false);
        lines(t, {{40, 30}});
        up(t);
        const Toolpath c = compensatedByControl(t, kR);
        const Move& arc = c.moves.at(3);
        REQUIRE(arc.kind == MoveKind::ArcCCW);
        CHECK(near(c.moves.at(2).end, 32, 5));
        CHECK(near(arc.end, 35, 8));
        CHECK(near(arc.center, 32, 8));
    }
    SECTION("an inside corner of a line and an arc") {
        // Along y = 0 into a bulge whose wall turns up at an angle, away from its tangent.
        Toolpath t = startAt(-20, 14, Compensation::Left);
        lines(t, {{-20, 0}, {0, 0}});
        arc(t, {30, 30}, {0, 30}, false);
        const Toolpath smooth = compensatedByControl(t, kR);
        CHECK(near(smooth.moves.at(2).end, 0, 5));
        Toolpath u = startAt(-20, 14, Compensation::Left);
        lines(u, {{-20, 0}, {18, 0}});
        arc(u, {30, 24}, {0, 24}, false);
        const Toolpath c = compensatedByControl(u, kR);
        const Vec2 corner = c.moves.at(2).end.head<2>();
        CHECK(corner.y() == Approx(5.0));
        CHECK((corner - Vec2(0, 24)).norm() == Approx(25.0));
        CHECK(corner.x() > 0.0);
    }
    SECTION("round a hole and back to its start") {
        Toolpath t = startAt(0, 0, Compensation::Left);
        lines(t, {{20, 0}});
        arc(t, {20, 0}, {0, 0}, false);
        lines(t, {{0, 0}});
        up(t);
        const Toolpath c = compensatedByControl(t, kR);
        CHECK(near(c.moves.at(1).end, 15, 0));
        double turned = 0.0;
        Vec3 at = c.moves.at(1).end;
        for (std::size_t i = 2; c.moves.at(i).isArc(); ++i) {
            turned += arcSweep(at, c.moves[i]);
            CHECK(c.moves[i].end.head<2>().norm() == Approx(15.0));
            at = c.moves[i].end;
        }
        // To the offset of the line out, short of a whole turn.
        CHECK(turned > 5.0);
        CHECK(turned < 6.3);
    }
    SECTION("an arc tighter than the tool cuts into its wall") {
        Toolpath t = startAt(20, 14, Compensation::Left);
        lines(t, {{20, 0}, {38, 0}});
        arc(t, {40, 2}, {38, 2}, false);
        lines(t, {{40, 30}});
        up(t);
        double least = 1e9;
        for (const Vec2& p : along(compensatedByControl(t, kR), 2)) {
            least = std::min(least, std::min(40.0 - p.x(), p.y()));
        }
        CHECK(least < 2.5);
    }
}

TEST_CASE("control compensation comes on and goes off where the program has it",
          "[toolpath][compensation]") {
    // No lead line: the lead-in arc runs as programmed, the centre on to the wall, and G41
    // comes on along the wall (#3 of the bug hunt).
    Toolpath t = startAt(14, 6, Compensation::Left);
    arc(t, {20, 0}, {20, 6}, false);
    lines(t, {{40, 0}, {40, 40}, {0, 40}});
    up(t);
    add(t, MoveKind::Rapid, Vec3(14, 6, 10.0));
    const Toolpath c = compensatedByControl(t, kR);
    CHECK(c.moves.at(1) == t.moves.at(1));
    // Square to the next wall by the end of the first line.
    CHECK(near(c.moves.at(2).end, 35, 0));
    CHECK(near(c.moves.at(3).end, 35, 35));
    // Straight up from the offset wall, then across to the programmed point.
    const Move& retract = c.moves.at(c.moves.size() - 2);
    CHECK(near(retract.end, 0, 35));
    CHECK(near(c.moves.back().end, 14, 6));
}

TEST_CASE("control compensation across a tilted tool", "[toolpath][compensation]") {
    Toolpath flat = startAt(20, 14, Compensation::Left);
    lines(flat, {{20, 0}, {40, 0}, {40, 40}, {0, 40}});
    up(flat);
    Transform3 tilt = Transform3::Identity();
    tilt.linear() = Eigen::AngleAxisd(0.7, Vec3(1, 0.2, 0).normalized()).toRotationMatrix();
    tilt.translation() = Vec3(3, 4, 5);
    const Toolpath c = compensatedByControl(transformed(flat, tilt), kR);
    const Toolpath expected = transformed(compensatedByControl(flat, kR), tilt);
    REQUIRE(c.moves.size() == expected.moves.size());
    for (std::size_t i = 0; i < c.moves.size(); ++i) {
        CHECK((c.moves[i].end - expected.moves[i].end).norm() < 1e-9);
    }
}

TEST_CASE("control compensation across a tilted tool does not start on a lead-in arc",
          "[toolpath][compensation]") {
    // No lead line: the program has the arc, but the tilted path has it in short lines.
    Toolpath flat = startAt(14, -6, Compensation::Left);
    arc(flat, {20, 0}, {20, -6}, true);
    lines(flat, {{40, 0}, {40, 40}});
    up(flat);
    Transform3 tilt = Transform3::Identity();
    tilt.linear() = Eigen::AngleAxisd(0.7, Vec3(1, 0.2, 0).normalized()).toRotationMatrix();
    const Toolpath c =
        transformed(compensatedByControl(transformed(flat, tilt), kR), Transform3(tilt.inverse()));
    // Every move up to the arc's end is as programmed, and compensation is on one line later.
    const auto atArcEnd =
        std::ranges::find_if(c.moves, [](const Move& m) { return near(m.end, 20, 0); });
    REQUIRE(atArcEnd != c.moves.end());
    for (auto m = c.moves.begin() + 1; m <= atArcEnd; ++m) {
        CHECK((m->end.head<2>() - Vec2(20, -6)).norm() == Approx(6.0).margin(1e-6));
    }
    CHECK(near((atArcEnd + 1)->end, 40 - kR, 0));
}

TEST_CASE("control compensation keeps fixture hits on their moves", "[toolpath][compensation]") {
    Toolpath t = startAt(-10, 20, Compensation::Left);
    lines(t, {{0, 20}, {0, 40}, {40, 40}, {40, 0}});
    up(t);
    FixtureHit hit;
    hit.firstMove = 4;
    hit.lastMove = 4;
    t.fixtureHits.push_back(hit);
    const Toolpath c = compensatedByControl(t, kR);
    REQUIRE(c.fixtureHits.size() == 1);
    CHECK(near(c.moves.at(c.fixtureHits.front().firstMove).end, 45, 0));
}

TEST_CASE("control compensation keeps an arc's radius where it is not quite tangent",
          "[toolpath][compensation]") {
    // An arc hardly larger than the tool, which leaves the centre an arc of 1 um.
    const double r = kR + 1e-3;
    for (const double angle : {0.009, -0.009}) {
        for (const bool arcFirst : {true, false}) {
            INFO(angle << (arcFirst ? " into a line" : " out of a line"));
            const Vec2 aslant(-std::cos(angle), -std::sin(angle));
            Toolpath t = startAt(r, -20, Compensation::Left);
            if (arcFirst) {
                lines(t, {{r, -10}, {r, 0}});
                arc(t, {0, r}, {0, 0}, false);
                lines(t, {Vec2(0, r) + 10.0 * aslant});
            } else {
                const Vec2 along(-aslant.y(), -aslant.x());
                const Vec2 start = Vec2(r, 0) - 10.0 * along;
                lines(t, {start - Vec2(0, 5), start, {r, 0}});
                arc(t, {0, r}, {0, 0}, false);
                lines(t, {{-10, r}});
            }
            up(t);
            const Toolpath c = compensatedByControl(t, kR);
            Vec3 at = c.start;
            int arcs = 0;
            for (const Move& m : c.moves) {
                if (m.isArc()) {
                    ++arcs;
                    CHECK((m.end - m.center).head<2>().norm() ==
                          Approx((at - m.center).head<2>().norm()).margin(1e-6));
                }
                at = m.end;
            }
            CHECK(arcs > 0);
        }
    }
}

TEST_CASE("a tilted program's lead-in arc is saved as one", "[toolpath][compensation]") {
    Toolpath t = startAt(0, 0, Compensation::Left);
    arc(t, {10, 10}, {0, 10}, false);
    lines(t, {{10, 30}});
    up(t);
    CHECK(dumpJson(toJson(t, 0.0)).find("of_arc") == std::string::npos);
    Transform3 tilt = Transform3::Identity();
    tilt.linear() = Eigen::AngleAxisd(0.5, Vec3::UnitX()).toRotationMatrix();
    const Toolpath tilted = transformed(t, tilt);
    REQUIRE(tilted.moves[1].ofArc);
    const Toolpath back = toolpathFromJson(parseJson(dumpJson(toJson(tilted, 0.0)), "tp"));
    CHECK(back == tilted);
    CHECK(compensatedByControl(back, kR) == compensatedByControl(tilted, kR));
}

TEST_CASE(
    "control compensation comes on after a vertical lead-in and goes off along the lead-out line",
    "[toolpath][compensation]") {
    // Down a vertical arc (as chords) on to the line, round a square's corner, out on a line and
    // up.
    Toolpath t;
    t.strategy = "contour2d";
    t.compensation = Compensation::Left;
    t.start = Vec3(-23, 0, kZ + 3);
    const auto lead = [&](const Vec3& end, FeedClass feedClass) {
        add(t, MoveKind::Linear, end);
        t.moves.back().feedClass = feedClass;
    };
    lead({-22, 0, kZ + 1}, FeedClass::LeadIn);
    lead({-20, 0, kZ}, FeedClass::LeadIn);
    lead({-10, 0, kZ}, FeedClass::LeadIn); // G41
    lines(t, {{40, 0}, {40, 40}});
    lead({40, 60, kZ}, FeedClass::LeadOut); // G40
    lead({40, 62, kZ + 1}, FeedClass::LeadOut);
    lead({40, 63, kZ + 3}, FeedClass::LeadOut);
    const Toolpath c = compensatedByControl(t, kR);
    REQUIRE(c.moves.size() >= 8);
    CHECK(c.moves[0].end == t.moves[0].end);
    CHECK(c.moves[1].end == t.moves[1].end);
    CHECK(near(c.moves[2].end, -10, kR));
    // Still off the wall at its end; the offset comes off along the line.
    const std::size_t n = c.moves.size();
    CHECK(near(c.moves[n - 4].end, 40 - kR, 40));
    CHECK(c.moves[n - 3].end == Vec3(40, 60, kZ));
    CHECK(c.moves[n - 2].end == t.moves[6].end);
    CHECK(c.moves[n - 1].end == t.moves[7].end);

    // The lead-out arc's chords, smoothing off, do not end it.
    Toolpath u = startAt(-20, 0, Compensation::Left);
    lines(u, {{0, 0}, {40, 0}});
    arc(u, {50, 10}, {40, 10}, false);
    u.moves.back().feedClass = FeedClass::LeadOut;
    add(u, MoveKind::Linear, {50, 30, kZ});
    u.moves.back().feedClass = FeedClass::LeadOut;
    linearizeArcs(u, 0.01);
    const Toolpath d = compensatedByControl(u, kR);
    CHECK((d.moves[d.moves.size() - 2].end.head<2>() - Vec2(50 - kR, 10)).norm() < 0.2);
    CHECK(d.moves.back().end == Vec3(50, 30, kZ));
}

TEST_CASE("smoothing keeps the lead lines of a compensated contour", "[toolpath][smoothing]") {
    Toolpath t;
    t.compensation = Compensation::Left;
    t.start = Vec3(-23, 0, kZ + 3);
    for (int k = 1; k <= 30; ++k) {
        const double a = 0.5 * std::numbers::pi * k / 30;
        add(t, MoveKind::Linear, Vec3(-20 - 3 * std::cos(a), 0, kZ + 3 - 3 * std::sin(a)));
        t.moves.back().feedClass = FeedClass::LeadIn;
    }
    t.moves.back().end = Vec3(-20, 0, kZ);
    add(t, MoveKind::Linear, Vec3(-10, 0, kZ));
    t.moves.back().feedClass = FeedClass::LeadIn;
    fitArcs(t, 0.05);
    REQUIRE(t.moves.size() >= 2);
    CHECK(t.moves[t.moves.size() - 2].end == Vec3(-20, 0, kZ));
    CHECK(t.moves.back().end == Vec3(-10, 0, kZ));
}
