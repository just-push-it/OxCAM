// SPDX-FileCopyrightText: OxCAM contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#include <ocam/foundation/Error.hpp>
#include <ocam/sketch/Solver.hpp>

#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_floating_point.hpp>

#include <cmath>
#include <numbers>

using namespace ocam;
using namespace ocam::sketch;
using Catch::Matchers::WithinAbs;

namespace {

constexpr double kTol = 1e-7;
using K = ConstraintKind;

/// A rectangle of four points and four lines, drawn a little crooked: p0 bottom left, then
/// counter-clockwise.
struct Rect {
    System s;
    Id p[4]{};
    Id l[4]{};
    explicit Rect(double w = 10.0, double h = 5.0) {
        p[0] = s.addPoint({0.0, 0.0});
        p[1] = s.addPoint({w + 0.3, 0.2});
        p[2] = s.addPoint({w - 0.1, h + 0.4});
        p[3] = s.addPoint({0.2, h - 0.3});
        for (int k = 0; k < 4; ++k) {
            l[k] = s.addLine(p[k], p[(k + 1) % 4]);
        }
    }
    /// Horizontal and vertical sides: four degrees of freedom left (where, how wide, how tall).
    void square() {
        s.addConstraint(K::Horizontal, l[0]);
        s.addConstraint(K::Vertical, l[1]);
        s.addConstraint(K::Horizontal, l[2]);
        s.addConstraint(K::Vertical, l[3]);
    }
    Vec2 at(int k) const { return s.point(p[k]); }
};

double angleOf(const System& s, Id line) {
    const auto ends = s.points(line);
    const Vec2 d = s.point(ends[1]) - s.point(ends[0]);
    return std::atan2(d.y(), d.x());
}

double lengthOf(const System& s, Id line) {
    const auto ends = s.points(line);
    return (s.point(ends[1]) - s.point(ends[0])).norm();
}

} // namespace

TEST_CASE("a free sketch: every unknown is a degree of freedom", "[sketch][solver]") {
    System s;
    const Id a = s.addPoint({1.0, 2.0});
    const Id b = s.addPoint({4.0, 6.0});
    s.addLine(a, b);
    const Id c = s.addPoint({0.0, 0.0});
    s.addCircle(c, 3.0);
    const SolveResult r = s.solve();
    CHECK(r.solved);
    CHECK(r.dof == 7);
    CHECK(r.freedom == Freedom::Under);
    for (const bool free : s.entityFree()) {
        CHECK(free);
    }
    CHECK(s.point(a) == Vec2(1.0, 2.0)); // nothing to do: nothing moves
}

TEST_CASE("each relation holds once solved", "[sketch][solver]") {
    SECTION("coincident") {
        System s;
        const Id a = s.addPoint({0.0, 0.0});
        const Id b = s.addPoint({1.0, 2.0});
        const Id c = s.addConstraint(K::Coincident, a, b);
        const SolveResult r = s.solve();
        REQUIRE(r.solved);
        CHECK((s.point(a) - s.point(b)).norm() < kTol);
        CHECK(s.residual(c) < kTol);
        CHECK(r.dof == 2);
        // Least norm: both move halfway.
        CHECK_THAT(s.point(a).x(), WithinAbs(0.5, 1e-6));
        CHECK_THAT(s.point(a).y(), WithinAbs(1.0, 1e-6));
    }
    SECTION("midpoint") {
        System s;
        const Id m = s.addPoint({3.0, 1.0});
        const Id line = s.addLine(s.addPoint({0.0, 0.0}), s.addPoint({10.0, 0.0}));
        s.addConstraint(K::Midpoint, m, line);
        REQUIRE(s.solve().solved);
        const auto ends = s.points(line);
        CHECK((s.point(m) - 0.5 * (s.point(ends[0]) + s.point(ends[1]))).norm() < kTol);
    }
    SECTION("point on line") {
        System s;
        const Id p = s.addPoint({3.0, 2.0});
        const Id a = s.addPoint({0.0, 0.0});
        const Id b = s.addPoint({10.0, 1.0});
        const Id line = s.addLine(a, b);
        s.addConstraint(K::PointOnLine, p, line);
        REQUIRE(s.solve().solved);
        const Vec2 u = s.point(b) - s.point(a);
        const Vec2 w = s.point(p) - s.point(a);
        CHECK(std::abs(u.x() * w.y() - u.y() * w.x()) / u.norm() < kTol);
    }
    SECTION("point on circle and on arc") {
        System s;
        const Id c = s.addPoint({0.0, 0.0});
        const Id circle = s.addCircle(c, 5.0);
        const Id p = s.addPoint({2.0, 1.0});
        s.addConstraint(K::PointOnCircle, p, circle);
        const Id ac = s.addPoint({20.0, 0.0});
        const Id arc = s.addArc(ac, s.addPoint({24.0, 0.0}), s.addPoint({20.0, 4.0}));
        const Id q = s.addPoint({21.0, 1.0});
        s.addConstraint(K::PointOnCircle, q, arc);
        REQUIRE(s.solve().solved);
        CHECK_THAT((s.point(p) - s.point(c)).norm(), WithinAbs(s.radius(circle), kTol));
        CHECK_THAT((s.point(q) - s.point(ac)).norm(), WithinAbs(s.radius(arc), kTol));
    }
    SECTION("horizontal and vertical, of a line and of two points") {
        System s;
        const Id line = s.addLine(s.addPoint({0.0, 0.0}), s.addPoint({5.0, 1.0}));
        const Id v = s.addLine(s.addPoint({0.0, 3.0}), s.addPoint({0.5, 8.0}));
        const Id a = s.addPoint({10.0, 0.0});
        const Id b = s.addPoint({12.0, 0.7});
        const Id c = s.addPoint({20.0, 0.0});
        const Id d = s.addPoint({20.4, 3.0});
        s.addConstraint(K::Horizontal, line);
        s.addConstraint(K::Vertical, v);
        s.addConstraint(K::Horizontal, a, b);
        s.addConstraint(K::Vertical, c, d);
        REQUIRE(s.solve().solved);
        CHECK(std::abs(std::sin(angleOf(s, line))) < kTol);
        CHECK(std::abs(std::cos(angleOf(s, v))) < kTol);
        CHECK_THAT(s.point(a).y(), WithinAbs(s.point(b).y(), kTol));
        CHECK_THAT(s.point(c).x(), WithinAbs(s.point(d).x(), kTol));
    }
    SECTION("parallel and perpendicular") {
        System s;
        const Id a = s.addLine(s.addPoint({0.0, 0.0}), s.addPoint({10.0, 1.0}));
        const Id b = s.addLine(s.addPoint({0.0, 5.0}), s.addPoint({10.0, 4.0}));
        const Id c = s.addLine(s.addPoint({20.0, 0.0}), s.addPoint({21.0, 8.0}));
        s.addConstraint(K::Parallel, a, b);
        s.addConstraint(K::Perpendicular, a, c);
        REQUIRE(s.solve().solved);
        CHECK(std::abs(std::sin(angleOf(s, a) - angleOf(s, b))) < kTol);
        CHECK(std::abs(std::cos(angleOf(s, a) - angleOf(s, c))) < kTol);
    }
    SECTION("equal lengths and equal radii") {
        System s;
        const Id a = s.addLine(s.addPoint({0.0, 0.0}), s.addPoint({10.0, 0.0}));
        const Id b = s.addLine(s.addPoint({0.0, 5.0}), s.addPoint({6.0, 5.0}));
        const Id c1 = s.addCircle(s.addPoint({20.0, 0.0}), 3.0);
        const Id c2 =
            s.addArc(s.addPoint({30.0, 0.0}), s.addPoint({35.0, 0.0}), s.addPoint({30.0, 5.0}));
        s.addConstraint(K::Equal, a, b);
        s.addConstraint(K::Equal, c1, c2);
        REQUIRE(s.solve().solved);
        CHECK_THAT(lengthOf(s, a), WithinAbs(lengthOf(s, b), kTol));
        CHECK_THAT(s.radius(c1), WithinAbs(s.radius(c2), kTol));
        // Least norm: they meet in between.
        CHECK(lengthOf(s, a) > 6.0);
        CHECK(lengthOf(s, a) < 10.0);
    }
    SECTION("concentric") {
        System s;
        const Id a = s.addCircle(s.addPoint({0.0, 0.0}), 3.0);
        const Id b = s.addCircle(s.addPoint({1.0, -1.0}), 5.0);
        s.addConstraint(K::Concentric, a, b);
        REQUIRE(s.solve().solved);
        CHECK((s.point(s.points(a)[0]) - s.point(s.points(b)[0])).norm() < kTol);
    }
    SECTION("symmetric about a line") {
        System s;
        const Id axis = s.addLine(s.addPoint({0.0, 0.0}), s.addPoint({0.0, 10.0}));
        const Id p = s.addPoint({-3.0, 2.0});
        const Id q = s.addPoint({4.0, 2.5});
        s.addConstraint(K::Vertical, axis);
        s.addConstraint(K::Symmetric, p, q, axis);
        REQUIRE(s.solve().solved);
        const double x = s.point(s.points(axis)[0]).x();
        CHECK_THAT(s.point(p).x() + s.point(q).x(), WithinAbs(2.0 * x, kTol));
        CHECK_THAT(s.point(p).y(), WithinAbs(s.point(q).y(), kTol));
    }
    SECTION("fix keeps a point where it is") {
        System s;
        const Id a = s.addPoint({1.0, 1.0});
        const Id b = s.addPoint({4.0, 5.0});
        s.addConstraint(K::Fix, a);
        s.addConstraint(K::Coincident, a, b);
        const SolveResult r = s.solve();
        REQUIRE(r.solved);
        CHECK((s.point(a) - Vec2(1.0, 1.0)).norm() < kTol);
        CHECK((s.point(b) - Vec2(1.0, 1.0)).norm() < kTol);
        CHECK(r.dof == 0);
        CHECK(r.freedom == Freedom::Fully);
    }
}

TEST_CASE("tangency keeps the side it was drawn on", "[sketch][solver]") {
    SECTION("a line and a circle") {
        System s;
        const Id line = s.addLine(s.addPoint({-10.0, 0.0}), s.addPoint({10.0, 0.0}));
        const Id centre = s.addPoint({1.0, 3.0}); // above the line
        const Id circle = s.addCircle(centre, 2.0);
        s.addConstraint(K::Horizontal, line);
        s.addConstraint(K::Tangent, line, circle);
        REQUIRE(s.solve().solved);
        const double y = s.point(s.points(line)[0]).y();
        CHECK_THAT(s.point(centre).y() - y, WithinAbs(s.radius(circle), kTol));
    }
    SECTION("a circle below a line") {
        System s;
        const Id line = s.addLine(s.addPoint({-10.0, 0.0}), s.addPoint({10.0, 0.0}));
        const Id centre = s.addPoint({1.0, -1.0});
        const Id circle = s.addCircle(centre, 2.0);
        s.addConstraint(K::Horizontal, line);
        s.addConstraint(K::Tangent, line, circle);
        REQUIRE(s.solve().solved);
        const double y = s.point(s.points(line)[0]).y();
        CHECK_THAT(y - s.point(centre).y(), WithinAbs(s.radius(circle), kTol));
    }
    SECTION("two circles outside and inside each other") {
        System s;
        const Id a = s.addCircle(s.addPoint({0.0, 0.0}), 3.0);
        const Id b = s.addCircle(s.addPoint({7.0, 0.0}), 2.0); // apart: outside
        const Id c = s.addCircle(s.addPoint({0.5, 0.0}), 1.0); // within a: inside
        s.addConstraint(K::Tangent, a, b);
        s.addConstraint(K::Tangent, a, c);
        REQUIRE(s.solve().solved);
        const auto centre = [&](Id k) {
            return s.point(s.points(k)[0]);
        };
        CHECK_THAT((centre(b) - centre(a)).norm(), WithinAbs(s.radius(a) + s.radius(b), kTol));
        CHECK_THAT((centre(c) - centre(a)).norm(), WithinAbs(s.radius(a) - s.radius(c), kTol));
    }
}

TEST_CASE("each dimension holds once solved", "[sketch][solver]") {
    SECTION("distance between points") {
        System s;
        const Id a = s.addPoint({0.0, 0.0});
        const Id b = s.addPoint({3.0, 4.0});
        s.addConstraint(K::Fix, a);
        s.addConstraint(K::Distance, a, b, -1, 10.0);
        REQUIRE(s.solve().solved);
        CHECK_THAT((s.point(b) - s.point(a)).norm(), WithinAbs(10.0, kTol));
        // Least norm: b moved straight out, along the line from a.
        CHECK_THAT(s.point(b).x(), WithinAbs(6.0, 1e-6));
        CHECK_THAT(s.point(b).y(), WithinAbs(8.0, 1e-6));
    }
    SECTION("distance from a point to a line, on its side") {
        System s;
        const Id line = s.addLine(s.addPoint({0.0, 0.0}), s.addPoint({10.0, 0.0}));
        const Id p = s.addPoint({4.0, -1.0});
        s.addConstraint(K::Horizontal, line);
        s.addConstraint(K::Distance, p, line, -1, 6.0);
        REQUIRE(s.solve().solved);
        CHECK_THAT(s.point(s.points(line)[0]).y() - s.point(p).y(), WithinAbs(6.0, kTol));
    }
    SECTION("distance between parallel lines") {
        System s;
        const Id a = s.addLine(s.addPoint({0.0, 0.0}), s.addPoint({10.0, 0.0}));
        const Id b = s.addLine(s.addPoint({0.0, 2.0}), s.addPoint({10.0, 2.5}));
        s.addConstraint(K::Parallel, a, b);
        s.addConstraint(K::Distance, a, b, -1, 8.0);
        REQUIRE(s.solve().solved);
        const Vec2 a0 = s.point(s.points(a)[0]);
        const Vec2 u = (s.point(s.points(a)[1]) - a0).normalized();
        for (const Id p : s.points(b)) {
            const Vec2 w = s.point(p) - a0;
            CHECK_THAT(u.x() * w.y() - u.y() * w.x(), WithinAbs(8.0, 1e-6));
        }
    }
    SECTION("horizontal and vertical distances keep their direction") {
        System s;
        const Id a = s.addPoint({0.0, 0.0});
        const Id b = s.addPoint({-3.0, 2.0});
        s.addConstraint(K::HorizontalDistance, a, b, -1, 7.0);
        s.addConstraint(K::VerticalDistance, a, b, -1, 4.0);
        REQUIRE(s.solve().solved);
        CHECK_THAT(s.point(b).x() - s.point(a).x(), WithinAbs(-7.0, kTol)); // still to the left
        CHECK_THAT(s.point(b).y() - s.point(a).y(), WithinAbs(4.0, kTol));
    }
    SECTION("length") {
        System s;
        const Id line = s.addLine(s.addPoint({0.0, 0.0}), s.addPoint({3.0, 4.0}));
        s.addConstraint(K::Length, line, -1, -1, 12.5);
        REQUIRE(s.solve().solved);
        CHECK_THAT(lengthOf(s, line), WithinAbs(12.5, kTol));
        CHECK_THAT(std::atan2(4.0, 3.0), WithinAbs(angleOf(s, line), 1e-9)); // not turned
    }
    SECTION("radius and diameter, of a circle and an arc") {
        System s;
        const Id circle = s.addCircle(s.addPoint({0.0, 0.0}), 3.0);
        const Id arc =
            s.addArc(s.addPoint({10.0, 0.0}), s.addPoint({12.0, 0.0}), s.addPoint({10.0, 2.5}));
        s.addConstraint(K::Diameter, circle, -1, -1, 10.0);
        s.addConstraint(K::Radius, arc, -1, -1, 4.0);
        REQUIRE(s.solve().solved);
        CHECK_THAT(s.radius(circle), WithinAbs(5.0, kTol));
        CHECK_THAT(s.radius(arc), WithinAbs(4.0, kTol));
        const auto ends = s.points(arc);
        CHECK_THAT((s.point(ends[2]) - s.point(ends[0])).norm(), WithinAbs(4.0, kTol));
    }
    SECTION("angle, in the sense drawn") {
        System s;
        const Id a = s.addLine(s.addPoint({0.0, 0.0}), s.addPoint({10.0, 0.0}));
        const Id b = s.addLine(s.addPoint({0.0, 0.0}), s.addPoint({5.0, -5.0})); // clockwise
        s.addConstraint(K::Fix, s.points(a)[0]);
        s.addConstraint(K::Horizontal, a);
        s.addConstraint(K::Angle, a, b, -1, std::numbers::pi / 6.0);
        REQUIRE(s.solve().solved);
        CHECK_THAT(angleOf(s, b) - angleOf(s, a), WithinAbs(-std::numbers::pi / 6.0, 1e-9));
    }
}

TEST_CASE("degrees of freedom of a rectangle", "[sketch][solver][freedom]") {
    Rect r;
    r.square();
    SolveResult res = r.s.solve();
    REQUIRE(res.solved);
    CHECK(res.dof == 4); // where it is (2), its width and its height
    CHECK(res.freedom == Freedom::Under);
    r.s.addConstraint(K::Fix, r.p[0]);
    res = r.s.solve();
    CHECK(res.dof == 2);
    r.s.addConstraint(K::Length, r.l[0], -1, -1, 20.0);
    const Id height = r.s.addConstraint(K::Length, r.l[1], -1, -1, 8.0);
    res = r.s.solve();
    REQUIRE(res.solved);
    CHECK(res.dof == 0);
    CHECK(res.freedom == Freedom::Fully);
    for (const bool free : r.s.entityFree()) {
        CHECK_FALSE(free);
    }
    CHECK((r.at(2) - r.at(0) - Vec2(20.0, 8.0)).norm() < kTol);

    SECTION("a redundant constraint is flagged and changes nothing") {
        const Id extra = r.s.addConstraint(K::Parallel, r.l[0], r.l[2]);
        res = r.s.solve();
        CHECK(res.solved);
        CHECK(res.freedom == Freedom::Over);
        CHECK(res.redundant == std::vector<Id>{extra});
        CHECK(res.conflicting.empty());
        CHECK((r.at(2) - r.at(0) - Vec2(20.0, 8.0)).norm() < kTol);
    }
    SECTION("a conflicting dimension is named") {
        const Id clash = r.s.addConstraint(K::Distance, r.p[0], r.p[1], -1, 25.0);
        res = r.s.solve();
        CHECK_FALSE(res.solved);
        CHECK(res.freedom == Freedom::Over);
        CHECK(res.conflicting == std::vector<Id>{clash});
        // The others still hold.
        CHECK((r.at(2) - r.at(0) - Vec2(20.0, 8.0)).norm() < 1e-6);
    }
    SECTION("a dimension edit moves only what it must (least norm)") {
        const Vec2 p0 = r.at(0);
        const Vec2 p1 = r.at(1);
        const Vec2 p3 = r.at(3);
        r.s.setValue(height, 12.0);
        res = r.s.solve();
        REQUIRE(res.solved);
        CHECK((r.at(0) - p0).norm() < kTol);
        CHECK((r.at(1) - p1).norm() < kTol); // the bottom stays
        CHECK_THAT(r.at(3).x(), WithinAbs(p3.x(), kTol));
        CHECK_THAT(r.at(3).y() - p0.y(), WithinAbs(12.0, kTol));
        CHECK_THAT(r.at(2).y() - p0.y(), WithinAbs(12.0, kTol));
    }
}

TEST_CASE("an under-constrained sketch moves least", "[sketch][solver][freedom]") {
    // Only the width fixed: the rectangle grows about its middle, not from one side.
    Rect r;
    r.square();
    REQUIRE(r.s.solve().solved);
    const double left = r.at(0).x();
    const double right = r.at(1).x();
    r.s.addConstraint(K::Length, r.l[0], -1, -1, (right - left) + 4.0);
    REQUIRE(r.s.solve().solved);
    CHECK_THAT(r.at(0).x(), WithinAbs(left - 2.0, 1e-6));
    CHECK_THAT(r.at(1).x(), WithinAbs(right + 2.0, 1e-6));
    // Which entities can still move: all, nothing is pinned.
    for (const bool free : r.s.entityFree()) {
        CHECK(free);
    }
}

TEST_CASE("held points move least: dragging", "[sketch][solver]") {
    // A fixed-length line: drag its end, and the other end follows rather than the dragged one
    // giving way.
    System s;
    const Id a = s.addPoint({0.0, 0.0});
    const Id b = s.addPoint({10.0, 0.0});
    const Id line = s.addLine(a, b);
    s.addConstraint(K::Length, line, -1, -1, 10.0);
    s.setPoint(b, {14.0, 0.0}); // the cursor
    SolveOptions o;
    o.hold = {b};
    REQUIRE(s.solve(o).solved);
    CHECK_THAT(s.point(b).x(), WithinAbs(14.0, 1e-2));
    CHECK_THAT(s.point(a).x(), WithinAbs(4.0, 1e-2));
}

TEST_CASE("independent dimensions that cannot all hold conflict", "[sketch][solver]") {
    // A triangle with sides 1, 1 and 5.
    System s;
    const Id a = s.addPoint({0.0, 0.0});
    const Id b = s.addPoint({1.0, 0.0});
    const Id c = s.addPoint({0.5, 0.8});
    const Id d0 = s.addConstraint(K::Distance, a, b, -1, 1.0);
    const Id d1 = s.addConstraint(K::Distance, b, c, -1, 1.0);
    const Id d2 = s.addConstraint(K::Distance, c, a, -1, 5.0);
    const SolveResult r = s.solve();
    CHECK_FALSE(r.solved);
    CHECK(r.freedom == Freedom::Over);
    CHECK(r.conflicting == std::vector<Id>{d0, d1, d2});
}

TEST_CASE("an arc keeps its ends at one radius", "[sketch][solver]") {
    System s;
    const Id centre = s.addPoint({0.0, 0.0});
    const Id start = s.addPoint({5.0, 0.0});
    const Id end = s.addPoint({0.0, 4.0}); // drawn short
    const Id arc = s.addArc(centre, start, end);
    SolveResult r = s.solve();
    REQUIRE(r.solved);
    CHECK_THAT((s.point(end) - s.point(centre)).norm(),
               WithinAbs((s.point(start) - s.point(centre)).norm(), kTol));
    CHECK(r.dof == 5); // centre 2, start 2, end 2, less the one equation
    // A user constraint added after the arc keeps the id it is given.
    const Id rad = s.addConstraint(K::Radius, arc, -1, -1, 3.0);
    CHECK(s.constraintKind(rad) == K::Radius);
    r = s.solve();
    REQUIRE(r.solved);
    CHECK_THAT(s.radius(arc), WithinAbs(3.0, kTol));
    CHECK(r.dof == 4);
}

TEST_CASE("constraints on entities of the wrong kind are refused", "[sketch][solver]") {
    System s;
    const Id p = s.addPoint({0.0, 0.0});
    const Id q = s.addPoint({1.0, 0.0});
    const Id line = s.addLine(p, q);
    CHECK_THROWS_AS(s.addConstraint(K::Parallel, p, q), Error);
    CHECK_THROWS_AS(s.addConstraint(K::Radius, line, -1, -1, 2.0), Error);
    CHECK_THROWS_AS(s.addConstraint(K::Coincident, p, 99), Error);
    CHECK_THROWS_AS(s.addConstraint(K::Length, line, -1, -1, -1.0), Error);
    CHECK_THROWS_AS(s.addLine(line, p), Error);
}
