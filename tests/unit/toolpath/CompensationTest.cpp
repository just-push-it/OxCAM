// SPDX-FileCopyrightText: OxCAM contributors
// SPDX-License-Identifier: GPL-3.0-or-later
//
// The path the control makes of a program with G41/G42 (DL-0134).

#include <ocam/toolpath/Compensation.hpp>
#include <ocam/toolpath/PathBuilder.hpp>

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <Eigen/Geometry>
#include <algorithm>
#include <cmath>
#include <initializer_list>
#include <vector>

using namespace ocam;
using namespace ocam::toolpath;
using Catch::Approx;

namespace {

constexpr double kR = 5.0;
constexpr double kZ = -3.0;

Toolpath startAt(double x, double y, Compensation side) {
    Toolpath t;
    t.strategy = "contour2d";
    t.compensation = side;
    t.start = Vec3(x, y, 10.0);
    PathBuilder b(t);
    b.feed(Vec3(x, y, kZ), FeedClass::Plunge, 1.0);
    return t;
}

void lines(Toolpath& t, std::initializer_list<Vec2> points) {
    PathBuilder b(t);
    for (const Vec2& p : points) {
        b.feed(Vec3(p.x(), p.y(), kZ), FeedClass::Cut, 2.0);
    }
}

void up(Toolpath& t) {
    PathBuilder b(t);
    b.retractTo(10.0);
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
        PathBuilder b(t);
        const double dir = climb ? -1.0 : 1.0;
        b.arc(Vec3(20 + 6 * dir, 0, kZ), Vec2(20 + 6 * dir, -6), !climb, FeedClass::LeadIn, 1.0);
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
        PathBuilder b(t);
        b.arc(Vec3(40, 8, kZ), Vec2(32, 8), false, FeedClass::Cut, 2.0);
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
        PathBuilder b(t);
        b.arc(Vec3(30, 30, kZ), Vec2(0, 30), false, FeedClass::Cut, 2.0);
        const Toolpath smooth = compensatedByControl(t, kR);
        CHECK(near(smooth.moves.at(2).end, 0, 5));
        Toolpath u = startAt(-20, 14, Compensation::Left);
        lines(u, {{-20, 0}, {18, 0}});
        PathBuilder(u).arc(Vec3(30, 24, kZ), Vec2(0, 24), false, FeedClass::Cut, 2.0);
        const Toolpath c = compensatedByControl(u, kR);
        const Vec2 corner = c.moves.at(2).end.head<2>();
        CHECK(corner.y() == Approx(5.0));
        CHECK((corner - Vec2(0, 24)).norm() == Approx(25.0));
        CHECK(corner.x() > 0.0);
    }
    SECTION("round a hole and back to its start") {
        Toolpath t = startAt(0, 0, Compensation::Left);
        lines(t, {{20, 0}});
        PathBuilder(t).arc(Vec3(20, 0, kZ), Vec2(0, 0), false, FeedClass::Cut, 2.0);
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
        PathBuilder(t).arc(Vec3(40, 2, kZ), Vec2(38, 2), false, FeedClass::Cut, 2.0);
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
    PathBuilder(t).arc(Vec3(20, 0, kZ), Vec2(20, 6), false, FeedClass::LeadIn, 1.0);
    lines(t, {{40, 0}, {40, 40}, {0, 40}});
    up(t);
    PathBuilder(t).rapid(Vec3(14, 6, 10.0));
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
