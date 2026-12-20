// SPDX-FileCopyrightText: OxCAM contributors
// SPDX-License-Identifier: GPL-3.0-or-later
//
// Use contact point (DL-0129, #373): the drop cutter reports where the tool touches the part,
// and each 3D finishing strategy keeps only the positions whose contact lies in the region.
// On a 45 degree slope a ball or a bull nose touches uphill of its axis, so the contact, not
// the axis, decides where the passes stop.

#include "StrategyTestUtil.hpp"

#include <ocam/strategies/Surface.hpp>
#include <ocam/toolpath/Toolpath.hpp>

#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_floating_point.hpp>

#include <algorithm>
#include <cmath>
#include <functional>
#include <limits>
#include <vector>

using namespace ocam;
using namespace ocam::strategies;
using namespace ocam::strategies::testing;
using Catch::Matchers::WithinAbs;
using toolpath::FeedClass;

namespace {

/// The surface z = f(x, y) over a rectangle, an n by n grid of squares, each two triangles (the
/// drop cutter needs no sides or bottom).
geom3d::Mesh surface(const std::function<double(double, double)>& f, double x0, double x1,
                     double y0, double y1, int n) {
    geom3d::Mesh m;
    const auto idx = [&](int i, int j) {
        return static_cast<std::uint32_t>(j * (n + 1) + i);
    };
    for (int j = 0; j <= n; ++j) {
        for (int i = 0; i <= n; ++i) {
            const double x = x0 + (x1 - x0) * i / n;
            const double y = y0 + (y1 - y0) * j / n;
            m.vertices.emplace_back(x, y, f(x, y));
        }
    }
    for (int j = 0; j < n; ++j) {
        for (int i = 0; i < n; ++i) {
            m.triangles.push_back({idx(i, j), idx(i + 1, j), idx(i + 1, j + 1)});
            m.triangles.push_back({idx(i, j), idx(i + 1, j + 1), idx(i, j + 1)});
        }
    }
    return m;
}

/// A floor at 0, a 45 degree slope rising along +X from x = 0 to 20, a top at 20; the grid has
/// a line at each bend.
geom3d::Mesh ramp() {
    return surface([](double x, double) { return std::clamp(x, 0.0, 20.0); }, -20, 40, -20, 40, 60);
}

/// How far uphill of its axis a tool touches a 45 degree slope: the flat bottom's radius, and
/// the corner's contact at 45 degrees round it.
double uphill(double r, double corner) {
    return (r - corner) + corner * std::sqrt(0.5);
}

/// The contact region on the slope: contact x within [5, 15], y within [0, 20].
const geom2d::Regions kOnSlope{rect(5.0, 0.0, 15.0, 20.0)};

constexpr double kTol = 0.02;

/// Where the axis went on the cutting moves (and the links along the surface).
struct Span {
    double xMin = std::numeric_limits<double>::infinity();
    double xMax = -std::numeric_limits<double>::infinity();
    double yMin = std::numeric_limits<double>::infinity();
    double yMax = -std::numeric_limits<double>::infinity();
    int count = 0;
};

/// Checks every position of the cutting moves and links, every 0.05 mm, against the region:
/// its contact is `k` along +X from the axis (on the slope; 0 at the corner).
Span checkContacts(const toolpath::Toolpath& tp, double k, const geom2d::Region& region) {
    const geom2d::Aabb2 box = region.outer.bounds();
    Span s;
    bool reported = false;
    for (const auto& run : toolpath::sampleRuns(tp, 0.001)) {
        if (run.feedClass != FeedClass::Cut && run.feedClass != FeedClass::Link) {
            continue;
        }
        for (std::size_t i = 0; i < run.points.size(); ++i) {
            // Along straight moves as well (sampleRuns gives their ends only).
            const Vec3& b = run.points[i];
            const Vec3& a = i > 0 ? run.points[i - 1] : b;
            const int n = std::max(1, static_cast<int>(std::ceil((b - a).norm() / 0.05)));
            for (int t = i > 0 ? 1 : 0; t <= n; ++t) {
                const Vec3 q = a + (b - a) * (static_cast<double>(t) / n);
                const Vec2 contact(q.x() + k, q.y());
                const bool inside =
                    contact.x() >= box.min.x() - kTol && contact.x() <= box.max.x() + kTol &&
                    contact.y() >= box.min.y() - kTol && contact.y() <= box.max.y() + kTol;
                if (!inside && !reported) {
                    reported = true;
                    INFO("axis at " << q.x() << ", " << q.y() << ", " << q.z() << ": contact at "
                                    << contact.x() << ", " << contact.y() << ", class "
                                    << static_cast<int>(run.feedClass));
                    CHECK(inside);
                }
                s.xMin = std::min(s.xMin, q.x());
                s.xMax = std::max(s.xMax, q.x());
                s.yMin = std::min(s.yMin, q.y());
                s.yMax = std::max(s.yMax, q.y());
                ++s.count;
            }
        }
    }
    CHECK_FALSE(reported);
    return s;
}

/// The passes reach the region's edges by their contact: the axis comes to k short of them
/// along X, so it stands outside the region (x < 5) where its contact is just inside. `spacing`:
/// how far apart the passes are along X (constant-Z levels on the slope).
void checkReachesByContact(const Span& s, double k, double spacing = 0.3) {
    REQUIRE(s.count > 0);
    INFO("axis x from " << s.xMin << " to " << s.xMax << ", uphill " << k);
    CHECK(s.xMin < 5.0 - 0.5 * k);
    CHECK(s.xMin >= 5.0 - k - kTol);
    CHECK(s.xMin <= 5.0 - k + spacing);
    CHECK(s.xMax <= 15.0 - k + kTol);
    CHECK(s.xMax >= 15.0 - k - spacing);
}

struct ToolCase {
    const char* name;
    tooling::Tool tool;
    double k;
};

std::vector<ToolCase> tools() {
    return {{"ball", tooling::makeBallEndMill(1, 6.0, 20.0, 50.0), uphill(3.0, 3.0)},
            {"bull nose", tooling::makeBullNoseEndMill(1, 6.0, 1.0, 20.0, 50.0), uphill(3.0, 1.0)}};
}

} // namespace

TEST_CASE("the drop cutter reports where the tool touches", "[strategies][surface][contact]") {
    const auto part = ramp();
    for (const auto& t : tools()) {
        DYNAMIC_SECTION(t.name << " on the 45 degree slope: uphill of its axis") {
            const DropCutter dc(part, Cutter(t.tool));
            for (const double x : {4.0, 8.5, 12.0}) {
                const ToolContact c = dc.contact(Vec2(x, 7.3), -100.0);
                CHECK(c.touches);
                CHECK_THAT(c.tip, WithinAbs(dc.drop(Vec2(x, 7.3), -100.0), 1e-12));
                CHECK_THAT(c.point.x(), WithinAbs(x + t.k, 1e-6));
                CHECK_THAT(c.point.y(), WithinAbs(7.3, 1e-6));
                CHECK_THAT(c.point.z(), WithinAbs(x + t.k, 1e-6)); // on the slope
            }
        }
    }
    SECTION("a flat bottom on a flat: under the axis") {
        const DropCutter dc(part, Cutter(tooling::makeFlatEndMill(1, 6.0, 20.0, 50.0)));
        const ToolContact c = dc.contact(Vec2(-10.3, 4.6), -100.0);
        CHECK(c.touches);
        CHECK_THAT(c.point.x(), WithinAbs(-10.3, 1e-9));
        CHECK_THAT(c.point.y(), WithinAbs(4.6, 1e-9));
        CHECK_THAT(c.point.z(), WithinAbs(0.0, 1e-9));
    }
    SECTION("a flat bottom over the top's edge: the edge, the nearest of all it touches") {
        // At x = 18.5 the bottom reaches past x = 20, where the top holds it up all along.
        const DropCutter dc(part, Cutter(tooling::makeFlatEndMill(1, 6.0, 20.0, 50.0)));
        const ToolContact c = dc.contact(Vec2(18.5, 4.6), -100.0);
        CHECK(c.touches);
        CHECK_THAT(c.tip, WithinAbs(20.0, 1e-9));
        CHECK_THAT(c.point.x(), WithinAbs(20.0, 1e-6));
        CHECK_THAT(c.point.y(), WithinAbs(4.6, 1e-6));
    }
    SECTION("off the part: no contact, the axis") {
        const DropCutter dc(part, Cutter(tooling::makeBallEndMill(1, 6.0, 20.0, 50.0)));
        const ToolContact c = dc.contact(Vec2(100.0, 3.0), -100.0);
        CHECK_FALSE(c.touches);
        CHECK(c.tip == -100.0);
        CHECK(c.point.head<2>() == Vec2(100.0, 3.0));
    }
}

TEST_CASE("use contact point: parallel finishing", "[strategies][surface][contact]") {
    const auto part = ramp();
    for (const auto& t : tools()) {
        DYNAMIC_SECTION(t.name) {
            Harness h(t.tool);
            ParallelParams p;
            p.stepover = 1.0;
            p.angle = 0.0; // along X, across the region's edges on the slope
            p.boundary = {rect(-10.0, -10.0, 30.0, 30.0)};
            p.machiningBoundary = p.boundary;
            p.contactBoundary = kOnSlope;
            const auto tp = parallelFinish(part, -5.0, p, h.context());
            const Span s = checkContacts(tp, t.k, kOnSlope.front());
            checkReachesByContact(s, t.k);
            CHECK(s.yMin <= 1.0);
            CHECK(s.yMax >= 19.0);
        }
    }
    SECTION("off: the axis goes where the boundary lets it") {
        Harness h(tooling::makeBallEndMill(1, 6.0, 20.0, 50.0));
        ParallelParams p;
        p.stepover = 1.0;
        p.boundary = kOnSlope;
        const auto tp = parallelFinish(part, -5.0, p, h.context());
        double xMax = -1e9;
        for (const Vec3& q : feedPoints(tp)) {
            xMax = std::max(xMax, q.x());
        }
        CHECK_THAT(xMax, WithinAbs(15.0, 1e-6));
    }
}

TEST_CASE("use contact point: waterline finishing", "[strategies][surface][contact]") {
    const auto part = ramp();
    for (const auto& t : tools()) {
        DYNAMIC_SECTION(t.name) {
            Harness h(t.tool);
            WaterlineParams p;
            p.stepDown = 0.25;
            p.topZ = 19.0;
            p.bottomZ = 1.0;
            p.resolution = 0.25;
            p.contactBoundary = kOnSlope;
            const auto tp = waterline(part, p, h.context());
            checkReachesByContact(checkContacts(tp, t.k, kOnSlope.front()), t.k);
        }
    }
}

TEST_CASE("use contact point: contour finishing", "[strategies][surface][contact]") {
    const auto part = ramp();
    for (const auto& t : tools()) {
        DYNAMIC_SECTION(t.name) {
            Harness h(t.tool);
            ContourFinishParams p;
            p.scallopHeight = 0.01;
            p.maxStepDown = 0.25;
            p.topZ = 19.0;
            p.bottomZ = 1.0;
            p.resolution = 0.25;
            p.contactBoundary = kOnSlope;
            const auto tp = contourFinish(part, p, h.context());
            checkReachesByContact(checkContacts(tp, t.k, kOnSlope.front()), t.k);
        }
    }
}

TEST_CASE("use contact point: steep and shallow finishing", "[strategies][surface][contact]") {
    const auto part = ramp();
    for (const auto& t : tools()) {
        for (const bool scallop : {false, true}) {
            DYNAMIC_SECTION(t.name << (scallop ? ", steep by cusp" : ", steep by step down")) {
                Harness h(t.tool);
                SteepShallowParams p;
                p.thresholdAngle = 40.0 * kPi / 180.0;
                p.stepDown = 0.25;
                p.steepScallop = scallop ? 0.01 : 0.0;
                p.stepover = 1.0;
                p.topZ = 19.0;
                p.bottomZ = 1.0;
                p.resolution = 0.25;
                p.contactBoundary = kOnSlope;
                const auto tp = steepShallowFinish(part, p, h.context());
                // By cusp the levels on the slope are up to 2 sqrt(2 rc h) sin 45 apart.
                const double rc = t.tool.mill.cornerRadius > 0.0 ? t.tool.mill.cornerRadius : 3.0;
                const double spacing =
                    scallop ? 2.0 * std::sqrt(2.0 * rc * 0.01) * std::sqrt(0.5) + 0.05 : 0.3;
                checkReachesByContact(checkContacts(tp, t.k, kOnSlope.front()), t.k, spacing);
            }
        }
    }
}

TEST_CASE("use contact point: pencil finishing", "[strategies][surface][pencil][contact]") {
    // The corner where the slope meets the floor, along Y: the tool touches both faces there, at
    // its axis's Y; only the stretch whose contact is in the region is cut.
    const auto part = ramp();
    const geom2d::Regions region{rect(-10.0, 0.0, 10.0, 20.0)};
    for (const auto& t : tools()) {
        DYNAMIC_SECTION(t.name) {
            Harness h(t.tool);
            PencilParams p;
            p.referenceRadius = 6.0;
            p.resolution = 0.25;
            p.contactBoundary = region;
            const auto tp = pencilFinish(part, p, h.context());
            const Span s = checkContacts(tp, 0.0, region.front());
            REQUIRE(s.count > 0);
            CHECK(s.yMin <= 0.3);
            CHECK(s.yMax >= 19.7);
        }
    }
}
