// SPDX-FileCopyrightText: OxCAM contributors
// SPDX-License-Identifier: GPL-3.0-or-later
//
// What a level's clearing is traced with (DL-0093): the stock read as a depth, the load on it, and
// paths of arcs tangent to each other.

#include "DepthField.hpp"
#include "LevelStock.hpp"
#include "TangentPath.hpp"

#include <ocam/foundation/Units.hpp>
#include <ocam/geom2d/Clip.hpp>
#include <ocam/geom2d/PathOps.hpp>

#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <cmath>
#include <numbers>
#include <vector>

using namespace ocam;
using namespace ocam::strategies::detail;
using geom2d::Polyline;
using geom2d::Regions;

namespace {

constexpr double kCell = 0.1;
const geom2d::Aabb2 kBox{Vec2(-10.0, -10.0), Vec2(10.0, 10.0)};

Vec2 turned(const Vec2& p, double angle) {
    return {std::cos(angle) * p.x() - std::sin(angle) * p.y(),
            std::sin(angle) * p.x() + std::cos(angle) * p.y()};
}

Regions turnedBox(const Vec2& lo, const Vec2& hi, double angle) {
    std::vector<Vec2> corners{lo, {hi.x(), lo.y()}, hi, {lo.x(), hi.y()}};
    for (Vec2& p : corners) {
        p = turned(p, angle);
    }
    return {{Polyline::fromPoints(corners, true), {}}};
}

/// Calls f(point) for points over the box a little off the field's nodes.
template <typename F> void overTheBox(F f) {
    for (double x = -9.03; x < 9.0; x += 0.37) {
        for (double y = -9.01; y < 9.0; y += 0.41) {
            f(Vec2(x, y));
        }
    }
}

double headingOf(const Vec2& d) {
    return std::atan2(d.y(), d.x());
}

double turnBetween(double from, double to) {
    return std::abs(std::remainder(to - from, 2.0 * kPi));
}

/// The way a path faces into and out of each of its points, from its arcs.
struct Joint {
    double in = 0.0;
    double out = 0.0;
};
std::vector<Joint> jointsOf(const Polyline& path) {
    const auto& v = path.vertices();
    std::vector<Joint> out(v.size());
    for (std::size_t i = 0; i + 1 < v.size(); ++i) {
        const double chord = headingOf(v[i + 1].p - v[i].p);
        const double half = 2.0 * std::atan(v[i].bulge);
        out[i].out = chord - half;
        out[i + 1].in = chord + half;
    }
    return out;
}

double radiusOf(const geom2d::Vertex& a, const geom2d::Vertex& b) {
    const double half = 2.0 * std::atan(std::abs(a.bulge));
    return 0.5 * (b.p - a.p).norm() / std::sin(half);
}

} // namespace

TEST_CASE("depth field: an edge lies where it is, whatever way it runs", "[strategies][clearing]") {
    for (const double angle : {0.0, 17.0, 45.0, 71.0}) {
        const double a = degToRad(angle);
        DepthField field(kBox, kCell, 5.0);
        field.fill(turnedBox({-50.0, -50.0}, {1.2345, 50.0}, a), 1e-4);
        overTheBox([&](const Vec2& p) {
            const double depth = std::clamp(1.2345 - turned(p, -a).x(), -0.5, 0.5);
            if (std::abs(depth) < 0.3) { // (the cells at the band's end hold some of it)
                CHECK(std::abs(field.at(p) - depth) < 1e-5);
            } else {
                CHECK(field.at(p) * depth > 0.0);
            }
        });
    }
}

TEST_CASE("depth field: a round edge is read to cell squared over eight radii",
          "[strategies][clearing]") {
    const double radius = 4.0;
    DepthField field(kBox, kCell, 5.0);
    field.fill({{Polyline::circle({0.3, -0.2}, radius), {}}}, 1e-5);
    double worst = 0.0;
    for (double a = 0.0; a < 2.0 * kPi; a += 0.01) {
        worst = std::max(worst, std::abs(field.at(Vec2(0.3, -0.2) + radius * unit(a))));
    }
    CHECK(worst < 1.1 * kCell * kCell / (8.0 * radius) + 1e-5);
}

TEST_CASE("depth field: what a disk takes on its way, and taking it back",
          "[strategies][clearing]") {
    const double radius = 2.0;
    DepthField field(kBox, kCell, 5.0);
    field.fill(turnedBox({-50.0, -50.0}, {50.0, 50.0}, 0.0), 1e-4); // solid
    const DepthField::Counted all{0.01, nullptr};
    DepthField::Log log;
    const std::vector<Vec2> way{{-5.0, 1.0}, {-4.6, 1.1}, {-1.0, 3.0}, {-1.0, 2.5}, {3.0, -2.0}};
    CHECK(field.cutAt(way[0], radius, all, &log));
    const std::size_t first = log.size();
    for (std::size_t i = 1; i < way.size(); ++i) {
        CHECK(field.cutOn(way[i - 1], way[i], radius, all, &log));
    }
    CHECK_FALSE(field.cutOn(way[3], way[4], radius, all)); // nothing left to take there
    const auto distance = [&](const Vec2& p) {
        double least = (p - way[0]).norm();
        for (std::size_t i = 1; i < way.size(); ++i) {
            const Vec2 d = way[i] - way[i - 1];
            const double u = std::clamp((p - way[i - 1]).dot(d) / d.squaredNorm(), 0.0, 1.0);
            least = std::min(least, (p - way[i - 1] - u * d).norm());
        }
        return least;
    };
    // At the nodes, where nothing is interpolated.
    for (int j = 1; j < 200; j += 3) {
        for (int i = 1; i < 200; i += 3) {
            const Vec2 p = kBox.min + kCell * Vec2(i, j);
            CHECK(std::abs(field.at(p) - std::clamp(distance(p) - radius, -0.5, 0.5)) < 1e-5);
        }
    }
    CHECK_FALSE(field.anyWithin(way[2], radius, all));
    CHECK(field.anyWithin(way[2], radius + 1.5 * kCell, all));
    // Back to after the first cut, and to the whole.
    field.restore(log, first);
    log.resize(first);
    CHECK(field.at(way[0]) < 0.0);
    CHECK(field.at(way[2] + Vec2(0.0, 1.0)) > 0.0);
    field.restore(log);
    overTheBox([&](const Vec2& p) { CHECK(field.at(p) > 0.4); });
}

TEST_CASE("depth field: films and another level's stock do not count", "[strategies][clearing]") {
    DepthField stock(kBox, kCell, 5.0);
    stock.fill(turnedBox({-5.0, -5.0}, {5.0, 5.0}, 0.0), 1e-4);
    DepthField own(kBox, kCell, 2.5); // its left half is the level's own
    own.fill(turnedBox({-5.0, -5.0}, {0.0, 5.0}, 0.0), 1e-4);
    // Five microns off its side is a film, a twentieth of a millimetre is not.
    CHECK_FALSE(stock.cutAt({-6.995, 0.0}, 2.0, {0.01, nullptr}));
    CHECK(stock.cutAt({-6.95, 0.0}, 2.0, {0.0, nullptr}));
    CHECK(stock.cutAt({-6.5, 0.0}, 2.0, {0.01, &own}));
    CHECK_FALSE(stock.cutAt({3.5, 0.0}, 2.0, {0.01, &own}));
}

TEST_CASE("tangent arcs: two arcs from one pose to another", "[strategies][clearing]") {
    const Pose from{{1.0, 2.0}, 0.4};
    for (const double turn : {-2.0, -0.7, -0.01, 0.0, 0.3, 1.9}) {
        for (const double toward : {-0.9, 0.0, 0.5}) {
            const Pose to{from.p + 1.7 * unit(from.h + toward), from.h + turn};
            const auto arcs = arcPair(from, to);
            INFO("turning " << turn << ", lying " << toward);
            CHECK((arcs[0].at(0.0).p - from.p).norm() < 1e-9);
            CHECK(turnBetween(arcs[0].start.h, from.h) < 1e-9);
            CHECK((arcs[0].at(1.0).p - arcs[1].start.p).norm() < 1e-9);
            CHECK(turnBetween(arcs[0].at(1.0).h, arcs[1].start.h) < 1e-9);
            CHECK((arcs[1].at(1.0).p - to.p).norm() < 1e-9);
            CHECK(turnBetween(arcs[1].at(1.0).h, to.h) < 1e-9);
        }
    }
}

TEST_CASE("tangent arcs: a path of poses is written without corners", "[strategies][clearing]") {
    // A straight, a turn of 2 mm, one of 5 mm the other way and a straight, in steps of 0.3 mm.
    std::vector<Pose> way{{{0.0, 0.0}, 0.0}};
    const auto go = [&](double length, double curvature) {
        const int n = static_cast<int>(std::ceil(length / 0.3));
        for (int i = 0; i < n; ++i) {
            way.push_back(onArc(way.back(), curvature * length / n, length / n));
        }
    };
    go(6.0, 0.0);
    go(4.0, 1.0 / 2.0);
    go(9.0, -1.0 / 5.0);
    go(5.0, 0.0);
    const Polyline path = tangentArcs(way, 0.004, degToRad(0.3), 0.0);
    CHECK(path.vertices().size() < 14); // (80 steps)
    CHECK((path.vertices().front().p - way.front().p).norm() < 1e-12);
    CHECK((path.vertices().back().p - way.back().p).norm() < 1e-12);
    const std::vector<Joint> joints = jointsOf(path);
    for (std::size_t i = 1; i + 1 < joints.size(); ++i) {
        CHECK(radToDeg(turnBetween(joints[i].in, joints[i].out)) < 0.1);
    }
    for (const Pose& q : way) {
        CHECK(geom2d::closestPoint(path, q.p).distance < 0.004 + 1e-6);
    }
}

TEST_CASE("tangent arcs: none tighter than the smallest path radius", "[strategies][clearing]") {
    // From side to side by 0.03 mm every 0.3 mm, always facing ahead: two arcs from one pose to
    // the next would have a radius of 0.4 mm. One arc to it has 1.5 mm.
    std::vector<Pose> way;
    for (int i = 0; i <= 40; ++i) {
        way.push_back({{0.3 * i, i % 2 == 0 ? 0.0 : 0.03}, 0.0});
    }
    const double radius = 1.0;
    for (const bool held : {false, true}) {
        const Polyline path = tangentArcs(way, 0.004, degToRad(0.3), held ? radius : 0.0);
        double tightest = 1e9;
        for (std::size_t i = 0; i + 1 < path.vertices().size(); ++i) {
            if (path.vertices()[i].bulge != 0.0) {
                tightest = std::min(tightest, radiusOf(path.vertices()[i], path.vertices()[i + 1]));
            }
        }
        CHECK((tightest > 0.99 * radius) == held);
    }
}

TEST_CASE("wall loops: poses along the walls, on the side of the cut", "[strategies][clearing]") {
    const Regions line{{Polyline::rectangle({0.0, 0.0}, {20.0, 10.0}), {}}};
    for (const bool climb : {true, false}) {
        const std::vector<WallLoop> loops = wallLoops(line, 0.3, climb, 0.0, 0.002);
        REQUIRE(loops.size() == 1);
        const std::vector<Pose>& way = loops.front().way;
        CHECK((way.front().p - way.back().p).norm() < 1e-9);
        int corners = 0;
        for (std::size_t i = 1; i < way.size(); ++i) {
            const Vec2 d = way[i].p - way[i - 1].p;
            CHECK(d.norm() <= 0.3 + 1e-9);
            if (d.norm() < 1e-9) {
                ++corners; // it turns there, on the spot
                CHECK(std::abs(radToDeg(turnBetween(way[i - 1].h, way[i].h)) - 90.0) < 1e-6);
                continue;
            }
            CHECK(turnBetween(way[i].h, headingOf(d)) < 1e-6);
            // The wall on the right climbing, on the left conventionally.
            const Vec2 right(std::sin(way[i].h), -std::cos(way[i].h));
            const Vec2 beside = 0.5 * (way[i].p + way[i - 1].p) + (climb ? 0.01 : -0.01) * right;
            CHECK_FALSE(line.front().contains(beside, 1e-9));
        }
        CHECK(corners == 4);
    }
    // Opened by the smallest path radius, no turn is tighter; not opened, its corners are marked.
    const geom2d::ClipOptions clip{0.002};
    const Regions opened = geom2d::offset(geom2d::offset(line, -1.5, clip), 1.5, clip);
    CHECK(std::ranges::count(wallLoops(opened, 0.3, true, 1.5, 0.002).front().tight, 1) == 0);
    CHECK(std::ranges::count(wallLoops(line, 0.3, true, 1.5, 0.002).front().tight, 1) >= 8);
}

TEST_CASE("level stock: the load read on a straight cut is that of its width",
          "[strategies][clearing]") {
    // A cut `width` wide along a straight edge: the tool is in stock from its side to
    // arccos(1 - width / r), whatever way the edge runs.
    const LevelClearing none;
    for (const double radius : {1.5, 3.0, 6.35}) {
        for (const double share : {0.2, 0.8, 1.0}) {
            const double width = share * radius;
            for (const double angle : {0.0, 23.0, 45.0}) {
                const double a = degToRad(angle);
                LevelClearing in = none;
                in.area = turnedBox({-20.0, -20.0}, {20.0, 20.0}, 0.0).front();
                in.material = geom2d::intersect(Regions{in.area},
                                                turnedBox({0.0, -60.0}, {60.0, 60.0}, a), {0.002});
                in.toolRadius = radius;
                in.stepover = width;
                const LevelScale scale(in, 0.002);
                const LevelStock stock(in, scale);
                const double expected = std::acos(1.0 - width / radius);
                // Beside the edge, as deep in as it is wide; climbing it lies on the right.
                const Vec2 c = turned({width - radius, 1.3}, a);
                for (const bool climb : {true, false}) {
                    const Vec2 along = turned({0.0, climb ? 1.0 : -1.0}, a);
                    INFO("r " << radius << ", " << width << " wide, at " << angle << " degrees");
                    CHECK(std::abs(radToDeg(stock.farthest(c, along, climb) - expected)) < 0.6);
                    CHECK(std::abs(radToDeg(stock.contact(c, along, climb) - expected)) < 0.6);
                    // Facing the other way, it is on the far side: right round its front.
                    CHECK(stock.farthest(c, -along, climb) > degToRad(179.0));
                }
                CHECK(stock.meets(c));
                CHECK_FALSE(stock.meets(turned({-radius - 0.01, 1.3}, a)));
            }
        }
    }
}

TEST_CASE("level stock: another level's stock is load, not work", "[strategies][clearing]") {
    LevelClearing in;
    in.area = turnedBox({-20.0, -20.0}, {20.0, 20.0}, 0.0).front();
    in.material = turnedBox({0.0, -20.0}, {5.0, 0.0}, 0.0);
    in.others = turnedBox({0.0, 0.0}, {5.0, 20.0}, 0.0);
    in.toolRadius = 3.0;
    in.stepover = 1.5;
    const LevelScale scale(in, 0.002);
    LevelStock stock(in, scale);
    REQUIRE(stock.shared());
    const Vec2 beside(-1.5, 10.0); // 1.5 mm into what is not its own
    CHECK(stock.meets(beside));
    CHECK(std::abs(radToDeg(stock.farthest(beside, {0.0, 1.0}, true)) - 60.0) < 0.6);
    CHECK_FALSE(stock.ownWithin(beside));
    LevelStock::Log log;
    CHECK_FALSE(stock.cutAt(beside, &log));
    CHECK(stock.area(log) == 0.0);
    CHECK_FALSE(stock.meets(beside)); // gone all the same
    stock.undo(log);
    CHECK(stock.meets(beside));
    CHECK(stock.cutAt({-1.5, -10.0}, &log));
    CHECK(stock.area(log) > 1.0);
}
