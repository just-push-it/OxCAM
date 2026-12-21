// SPDX-FileCopyrightText: OxCAM contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#include <ocam/foundation/Error.hpp>
#include <ocam/foundation/Math.hpp>
#include <ocam/geom2d/Contour.hpp>

#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <cmath>
#include <limits>

using namespace ocam;
using namespace ocam::geom2d;

namespace {

/// How far p lies outside the regions (0 inside).
double distanceOutside(const Regions& regions, const Vec2& p) {
    double best = std::numeric_limits<double>::infinity();
    for (const Region& r : regions) {
        if (r.contains(p, 1e-9)) {
            return 0.0;
        }
        const std::vector<Vec2> pts = r.outer.discretize(1e-6);
        for (std::size_t k = 0; k < pts.size(); ++k) {
            const Vec2 a = pts[k], b = pts[(k + 1) % pts.size()];
            const Vec2 d = b - a;
            const double t =
                std::clamp((p - a).dot(d) / std::max(d.squaredNorm(), 1e-300), 0.0, 1.0);
            best = std::min(best, (p - (a + t * d)).norm());
        }
    }
    return best;
}

} // namespace

TEST_CASE("cover regions hold a corner of the set off a chord's midpoint (#340)",
          "[geom2d][contour]") {
    // A block whose top edge runs between two rows of samples 0.5 mm apart, with a corner
    // sticking up from it inside one cell, near the cell's left side: the chord between the
    // edge points on the cell's sides passes under the corner, and a test across the chord's
    // midpoint alone misses it (by up to 0.25 mm here). A corner of angle a comes within
    // tolerance (1 + 1 / tan(a / 2)): twice it at 90 degrees, 4.73 times at 30.
    constexpr double tol = 0.01;
    constexpr double top = 0.25;
    for (const double degrees : {90.0, 60.0, 30.0}) {
        // The corner's sides fall `slope` for each unit across.
        const double slope = 1.0 / std::tan(degrees / 2.0 * kPi / 180.0);
        const double bound = tol * (1.0 + slope);
        for (int ia = 1; ia < 25; ++ia) {
            for (int ih = 3; ih <= 20; ++ih) {
                const double ax = 1.0 + 0.02 * ia, height = 0.01 * ih;
                // The corner stays inside the cell, clear of its sides (where the grid finds it).
                const double halfWidth = height / slope;
                if (ax - halfWidth < 1.0 + 1e-9 || ax + halfWidth > 1.5 - 1e-9) {
                    continue;
                }
                const Vec2 apex(ax, top + height);
                const auto inside = [&](const Vec2& p) {
                    const bool block =
                        p.x() > -0.25 && p.x() < 2.75 && p.y() > -0.75 && p.y() < top;
                    const bool corner =
                        p.y() >= top && p.y() < apex.y() - slope * std::abs(p.x() - apex.x());
                    return block || corner;
                };
                ScalarGrid g;
                g.origin = Vec2(-1.0, -1.0);
                g.spacing = Vec2(0.5, 0.5);
                g.nx = 9;
                g.ny = 7;
                for (int j = 0; j < g.ny; ++j) {
                    for (int i = 0; i < g.nx; ++i) {
                        g.values.push_back(inside(g.point(i, j)) ? 1.0 : -1.0);
                    }
                }
                const Regions regions = isoRegions(g, 0.0, inside, tol, true);
                INFO(degrees << "-degree corner at " << apex.x() << ", " << apex.y());
                REQUIRE(regions.size() == 1);
                // The corner and its sides.
                double worst = 0.0;
                for (int k = 0; k <= 40; ++k) {
                    const Vec2 down(halfWidth * k / 40.0, height * k / 40.0);
                    worst = std::max({worst, distanceOutside(regions, apex - down),
                                      distanceOutside(regions, apex + Vec2(down.x(), -down.y()))});
                }
                CHECK(worst <= bound + 1e-9);
            }
        }
    }
}

TEST_CASE("cover regions need a positive tolerance", "[geom2d][contour]") {
    ScalarGrid g;
    g.nx = 2;
    g.ny = 2;
    g.values = {1.0, 1.0, 1.0, 1.0};
    const auto inside = [](const Vec2& p) {
        return p.norm() < 1.5;
    };
    CHECK_THROWS_AS(isoRegions(g, 0.0, inside, 0.0, true), Error);
    CHECK_THROWS_AS(isoRegions(g, 0.0, inside, -0.01, true), Error);
    CHECK_FALSE(isoRegions(g, 0.0, inside, 0.01, true).empty());
}

TEST_CASE("exact regions keep a straight edge to a point or two a cell (#411)",
          "[geom2d][contour]") {
    // A strip along the grid, square to it and slanted a little, its edges between samples:
    // the boundary points sit up to the tolerance outside, so a chord's midpoint is outside
    // too. That is no corner to refine: refining it to the depth limit made 64 points a cell.
    constexpr double tol = 5e-4;
    for (const double slant : {0.0, 0.02}) {
        const auto inside = [&](const Vec2& p) {
            const double x = p.x() - slant * p.y();
            return x > 2.13 && x < 7.87;
        };
        ScalarGrid g;
        g.origin = Vec2(0.0, 0.0);
        g.spacing = Vec2(0.75, 0.75);
        g.nx = 17;
        g.ny = 200;
        for (int j = 0; j < g.ny; ++j) {
            for (int i = 0; i < g.nx; ++i) {
                g.values.push_back(inside(g.point(i, j)) ? 1.0 : -1.0);
            }
        }
        const Regions regions = isoRegions(g, 0.0, inside, tol);
        INFO("slant " << slant);
        REQUIRE(regions.size() == 1);
        // Two edges of 200 cells each, and the ends: a point or two a cell, not 64.
        CHECK(regions.front().outer.vertices().size() < 4 * static_cast<std::size_t>(g.ny));
        // Still on the edges: every point within twice the tolerance outside them.
        for (const Vertex& v : regions.front().outer.vertices()) {
            const double x = v.p.x() - slant * v.p.y();
            const double off =
                std::min(std::abs(x - 2.13), std::abs(x - 7.87)) / std::sqrt(1.0 + slant * slant);
            const bool end = v.p.y() < 1.0 || v.p.y() > g.origin.y() + (g.ny - 2) * 0.75;
            if (!end) {
                CHECK(off <= 2.0 * tol + 1e-9);
            }
        }
    }
}
