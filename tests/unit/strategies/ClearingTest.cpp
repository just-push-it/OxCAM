// SPDX-FileCopyrightText: OxCAM contributors
// SPDX-License-Identifier: GPL-3.0-or-later
//
// Engagement-limited clearing (libs/strategies/src/Clearing.hpp): the material grid's
// engagement angle, and Z-level roughing keeping it within the limit everywhere.

#include "Clearing.hpp"

#include "CutterReplay.hpp"
#include "StrategyTestUtil.hpp"

#include <ocam/foundation/Units.hpp>
#include <ocam/geom3d/Mesh.hpp>
#include <ocam/strategies/Surface.hpp>

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <cmath>
#include <functional>
#include <memory>
#include <numbers>
#include <optional>
#include <set>
#include <sstream>

using namespace ocam;
using namespace ocam::strategies;
using namespace ocam::strategies::detail;
using namespace ocam::strategies::testing;
using Catch::Approx;
using toolpath::FeedClass;
using toolpath::MoveKind;

namespace {

geom2d::Regions box(double x0, double y0, double x1, double y1) {
    return {{geom2d::Polyline::rectangle({x0, y0}, {x1, y1}), {}}};
}

/// Closed mesh of the solid under z = f(x, y) over a rectangle, down to zBottom.
geom3d::Mesh heightMesh(const std::function<double(double, double)>& f, double x0, double x1,
                        double y0, double y1, int n, double zBottom) {
    geom3d::Mesh m;
    auto idx = [&](int i, int j) {
        return static_cast<std::uint32_t>(j * (n + 1) + i);
    };
    for (int j = 0; j <= n; ++j) {
        for (int i = 0; i <= n; ++i) {
            const double x = x0 + (x1 - x0) * i / n, y = y0 + (y1 - y0) * j / n;
            m.vertices.emplace_back(x, y, f(x, y));
        }
    }
    for (int j = 0; j < n; ++j) {
        for (int i = 0; i < n; ++i) {
            m.triangles.push_back({idx(i, j), idx(i + 1, j), idx(i + 1, j + 1)});
            m.triangles.push_back({idx(i, j), idx(i + 1, j + 1), idx(i, j + 1)});
        }
    }
    std::vector<std::uint32_t> top, bottom;
    for (int i = 0; i < n; ++i) {
        top.push_back(idx(i, 0));
    }
    for (int j = 0; j < n; ++j) {
        top.push_back(idx(n, j));
    }
    for (int i = n; i > 0; --i) {
        top.push_back(idx(i, n));
    }
    for (int j = n; j > 0; --j) {
        top.push_back(idx(0, j));
    }
    for (const auto t : top) {
        const Vec3 v = m.vertices[t];
        bottom.push_back(static_cast<std::uint32_t>(m.vertices.size()));
        m.vertices.emplace_back(v.x(), v.y(), zBottom);
    }
    const auto c = static_cast<std::uint32_t>(m.vertices.size());
    m.vertices.emplace_back(0.5 * (x0 + x1), 0.5 * (y0 + y1), zBottom);
    const std::size_t k = top.size();
    for (std::size_t s = 0; s < k; ++s) {
        const auto a = top[s], b = top[(s + 1) % k], ab = bottom[s], bb = bottom[(s + 1) % k];
        m.triangles.push_back({a, ab, bb});
        m.triangles.push_back({a, bb, b});
        m.triangles.push_back({c, bb, ab});
    }
    return m;
}

struct Replay {
    double largest = 0.0;   ///< Largest engagement angle of the cutting moves [rad].
    Vec2 at = Vec2::Zero(); ///< Where.
    std::size_t move = 0;   ///< The move it is on.
    double leftover = 0.0;  ///< Material still on the grid afterwards [mm²].
    double idle = 0.0;      ///< Cutting moves at the level on which the tool meets nothing [mm].
};

/// Replays the cutting moves at height z on a grid of `material` (0.1 mm cells) and reports
/// the largest engagement angle away from entries (plunges, ramps and the lead that follows
/// them), plus what is left of the material within `reach` of the moves.
Replay replay(const toolpath::Toolpath& tp, double z, double thickness,
              const geom2d::Regions& material, const geom2d::Aabb2& extent, double radius) {
    const double h = 0.1;
    geom2d::Aabb2 grown = extent;
    grown.min -= Vec2::Constant(3.0 * radius + 5.0);
    grown.max += Vec2::Constant(3.0 * radius + 5.0);
    CellGrid grid(grown, h);
    grid.fill(material, true, 0.001);
    Replay out;
    Vec3 from = tp.start;
    double sinceEntry = std::numeric_limits<double>::infinity();
    for (std::size_t index = 0; index < tp.moves.size(); ++index) {
        const auto& m = tp.moves[index];
        if (m.feedClass == FeedClass::Plunge || m.feedClass == FeedClass::Ramp ||
            m.feedClass == FeedClass::LeadIn) {
            sinceEntry = 0.0;
        }
        // Moves within the level's slab clear its material (helixes and ramps descend through
        // it); the engagement is measured on those that run at the level.
        const bool atZ = std::abs(from.z() - z) < 1e-6 && std::abs(m.end.z() - z) < 1e-6;
        const bool inSlab = m.end.z() > z - 1e-6 && m.end.z() <= z + thickness + 1e-6;
        if (inSlab && m.kind != MoveKind::Rapid) {
            std::vector<Vec2> pts;
            if (m.isArc()) {
                const Vec2 c = m.center.head<2>();
                const double rr = (from.head<2>() - c).norm();
                const double a0 = std::atan2(from.y() - c.y(), from.x() - c.x());
                double a1 = std::atan2(m.end.y() - c.y(), m.end.x() - c.x());
                if (m.kind == MoveKind::ArcCCW) {
                    while (a1 <= a0 + 1e-12) {
                        a1 += 2.0 * std::numbers::pi;
                    }
                } else {
                    while (a1 >= a0 - 1e-12) {
                        a1 -= 2.0 * std::numbers::pi;
                    }
                }
                const int n = std::max(2, static_cast<int>(std::abs(a1 - a0) * rr / 0.05));
                for (int s = 1; s <= n; ++s) {
                    const double a = a0 + (a1 - a0) * s / n;
                    pts.push_back(c + rr * Vec2(std::cos(a), std::sin(a)));
                }
            } else {
                const double len = (m.end - from).head<2>().norm();
                const int n = std::max(1, static_cast<int>(len / 0.05));
                for (int s = 1; s <= n; ++s) {
                    pts.push_back(from.head<2>() + (m.end - from).head<2>() * (double(s) / n));
                }
            }
            Vec2 prev = from.head<2>();
            for (const Vec2& q : pts) {
                const double step = (q - prev).norm();
                sinceEntry += step;
                if (atZ && step > 1e-9 && m.feedClass == FeedClass::Cut &&
                    sinceEntry > 2.0 * radius) {
                    const double angle = grid.contactAngle(q, radius, (q - prev).normalized());
                    if (angle > out.largest) {
                        out.largest = angle;
                        out.at = q;
                        out.move = index;
                    }
                }
                if (atZ && m.feedClass == FeedClass::Cut && !grid.anyWithin(q, radius)) {
                    out.idle += step;
                }
                grid.clearDisk(q, radius);
                prev = q;
            }
        }
        from = m.end;
    }
    // What is left: cells still set within the extent.
    for (double x = extent.min.x(); x <= extent.max.x(); x += h) {
        for (double y = extent.min.y(); y <= extent.max.y(); y += h) {
            if (grid.at(Vec2(x, y))) {
                out.leftover += h * h;
            }
        }
    }
    return out;
}

} // namespace

TEST_CASE("engagement angle of a straight cut", "[strategies][clearing]") {
    CHECK(engagementAngle(0.0, 3.0) == Approx(0.0));
    CHECK(engagementAngle(3.0, 3.0) == Approx(std::numbers::pi / 2));
    CHECK(engagementAngle(6.0, 3.0) == Approx(std::numbers::pi));
    // Measured on the grid: a tool moving along a material edge, cutting 1.2 mm of it.
    CellGrid material({Vec2(-10, -10), Vec2(40, 10)}, 0.05);
    material.fill(box(-5, 1.8, 40, 10), true, 0.001);
    for (double x = -6.0; x <= 10.0; x += 0.05) {
        material.clearDisk(Vec2(x, 0.0), 3.0);
    }
    CHECK(material.contactAngle(Vec2(10.05, 0.0), 3.0, Vec2(1, 0)) ==
          Approx(engagementAngle(1.2, 3.0)).margin(0.06));
    CHECK(material.touches(Vec2(10.0, 0.0), 3.0));
    CHECK_FALSE(material.touches(Vec2(10.0, -2.0), 3.0));
}

TEST_CASE("rapids keep clear of a film standing between the grid's rows",
          "[strategies][clearing][links]") {
    Harness h(tooling::makeFlatEndMill(1, 6.0, 25.0, 60.0));
    const Context ctx = h.context();
    const double r = 3.0;
    const double cell = clearingCell(r);
    const geom2d::Aabb2 grid{Vec2(-34, -24), Vec2(34, 24)};
    LevelClearing in;
    in.area = box(-30, -20, 30, 20).front();
    in.toolRadius = r;
    in.z = 0.0;
    in.approachZ = 10.0;
    in.retract = 20.0;
    // A film thinner than a cell across the way from (-7, 0) to (7, 0), between two columns of
    // cell centres: filled as it is, it sets no cell.
    const double centre = grid.min.x() + (std::floor((0.0 - grid.min.x()) / cell) + 0.5) * cell;
    const geom2d::Regions film = box(centre + 0.3 * cell, -20, centre + 0.6 * cell, 20);
    CellGrid raw(grid, cell);
    raw.fill(film, true, 0.001);
    CHECK_FALSE(raw.anyWithin(Vec2(centre + 0.45 * cell, 0.0), cell));
    // Grown by three quarters of a cell, as clearLevel stands its films, it sets the cells it
    // lies in. Too far for a link at depth (5 mm at most), the tool goes by a rapid at the feed
    // clearance without the film, over the film's column with it.
    CellGrid films(grid, cell);
    films.fill(geom2d::offset(film, 0.75 * cell, {0.001}), true, 0.001);
    const CellGrid material(grid, cell); // nothing else
    const auto highest = [&](double maxLink, const CellGrid* standing) {
        toolpath::Toolpath tp;
        tp.start = Vec3(-7.0, 0.0, 0.0);
        toolpath::PathBuilder b(tp);
        const LevelLinks links(in, material, grid, cell, -0.5 * cell, maxLink, ctx, standing);
        links.moveTo(b, Vec2(7.0, 0.0));
        double z = tp.start.z();
        for (const toolpath::Move& m : tp.moves) {
            z = std::max(z, m.end.z());
        }
        return z;
    };
    CHECK(highest(5.0, nullptr) < in.approachZ - 1e-9);
    CHECK(highest(5.0, &films) >= in.approachZ - 1e-9);
    // At depth the link crosses it (at the cutting feed it cuts a film).
    CHECK(highest(30.0, &films) == Approx(0.0));
}

TEST_CASE("links between passes stay as low as is safe", "[strategies][clearing][links]") {
    Harness h(tooling::makeFlatEndMill(1, 6.0, 25.0, 60.0));
    const Context ctx = h.context();
    const double r = 3.0;
    const double cell = clearingCell(r);
    // One level at z = 0 of an area 60 x 40; the tool at depth at `from`, going to `to`.
    struct Level {
        LevelClearing in;
        geom2d::Aabb2 grid{Vec2(-34, -24), Vec2(34, 24)};
        CellGrid material{grid, clearingCell(3.0)};
    };
    const auto level = [&](const geom2d::Regions& forbidden, const geom2d::Regions& material) {
        auto l = std::make_unique<Level>();
        const geom2d::Regions area = geom2d::subtract(box(-30, -20, 30, 20), forbidden, {0.001});
        REQUIRE(area.size() == 1);
        l->in.area = area.front();
        l->in.forbidden = forbidden;
        l->in.toolRadius = r;
        l->in.z = 0.0;
        l->in.approachZ = 10.0;
        l->in.retract = 20.0;
        l->material.fill(material, true, 0.001);
        return l;
    };
    const auto move = [&](const Level& l, double maxLink, const Vec2& from, const Vec2& to) {
        toolpath::Toolpath tp;
        tp.start = Vec3(from.x(), from.y(), 0.0);
        toolpath::PathBuilder b(tp);
        const LevelLinks links(l.in, l.material, l.grid, cell, -0.5 * cell, maxLink, ctx);
        const std::vector<Vec2> way = links.moveTo(b, to);
        CHECK((b.position() - Vec3(to.x(), to.y(), 0.0)).norm() < 1e-9);
        return std::make_pair(tp, way);
    };
    const auto highest = [](const toolpath::Toolpath& tp) {
        double z = tp.start.z();
        for (const toolpath::Move& m : tp.moves) {
            z = std::max(z, m.end.z());
        }
        return z;
    };
    const auto onlyLinks = [&](const toolpath::Toolpath& tp) {
        return !tp.moves.empty() &&
               std::all_of(tp.moves.begin(), tp.moves.end(), [&](const toolpath::Move& m) {
                   return m.feedClass == FeedClass::Link && m.feedRate == h.feeds.link &&
                          std::abs(m.end.z()) < 1e-12;
               });
    };
    // The tool cuts nothing along a way: no material within its radius less a cell.
    const auto cutsNothing = [&](const Level& l, const std::vector<Vec2>& way) {
        for (std::size_t k = 1; k < way.size(); ++k) {
            for (int s = 0; s <= 200; ++s) {
                const Vec2 q = way[k - 1] + (way[k] - way[k - 1]) * (s / 200.0);
                if (l.material.anyWithin(q, r - cell) || !l.in.area.contains(q)) {
                    return false;
                }
            }
        }
        return true;
    };
    // Ends with a feed down from the feed clearance at the plunge feed.
    const auto plungesLastMillimetre = [&](const toolpath::Toolpath& tp) {
        REQUIRE(tp.moves.size() >= 2);
        const toolpath::Move& last = tp.moves.back();
        const toolpath::Move& before = tp.moves[tp.moves.size() - 2];
        return last.feedClass == FeedClass::Plunge && last.feedRate == h.feeds.plunge &&
               before.kind == MoveKind::Rapid && std::abs(before.end.z() - 1.0) < 1e-9;
    };

    SECTION("away from the material the tool stands next to: at depth") {
        // A pass has just run along the edge of what is left (x >= 10): the tool touches it.
        const auto l = level({}, box(10, -20, 30, 20));
        const auto [tp, way] = move(*l, 12.0, Vec2(7.0, 0.0), Vec2(7.0, -10.0));
        CHECK(l->material.touches(Vec2(7.0, 0.0), r));
        CHECK(onlyLinks(tp));
        CHECK(tp.moves.size() == 1);
        CHECK(cutsNothing(*l, way));
    }
    SECTION("around material standing in the way: at depth, when not too long") {
        const auto l = level({}, box(-1, 2, 1, 20));
        const auto [tp, way] = move(*l, 25.0, Vec2(-5.0, 6.0), Vec2(5.0, 6.0));
        CHECK(onlyLinks(tp));
        CHECK(way.size() > 2);
        CHECK(cutsNothing(*l, way));
        double length = 0.0;
        for (std::size_t k = 1; k < way.size(); ++k) {
            length += (way[k] - way[k - 1]).norm();
        }
        CHECK(length <= 25.0);
        CHECK(std::any_of(way.begin(), way.end(), [](const Vec2& q) { return q.y() < 0.0; }));
    }
    SECTION("material in the way, the way around too long: just over the material") {
        const auto l = level({}, box(-1, 2, 1, 20));
        const auto [tp, way] = move(*l, 8.0, Vec2(-5.0, 6.0), Vec2(5.0, 6.0));
        CHECK(way.empty());
        CHECK(highest(tp) == Approx(10.0));
        CHECK(plungesLastMillimetre(tp));
    }
    SECTION("to an entry just off the material: fed down from the approach height") {
        // The level's material stands from the top of its column (here the approach height
        // less the feed clearance) down to the level: a rapid straight down next to it grazed
        // its edge (the dome's fine-level stair, a rapid collision in the simulation).
        const auto l = level({}, box(10, -20, 30, 20));
        const Vec2 entry(10.0 - r - 0.5, 0.0); // clear of the grid, within the feed clearance
        CHECK_FALSE(l->material.touches(entry, r));
        const auto [tp, way] = move(*l, 12.0, Vec2(-25.0, 15.0), entry);
        CHECK(way.empty());
        const toolpath::Move& last = tp.moves.back();
        CHECK(last.feedClass == FeedClass::Plunge);
        CHECK(last.feedRate == h.feeds.plunge);
        CHECK(tp.moves.size() >= 2);
        CHECK(tp.moves[tp.moves.size() - 2].end.z() == Approx(10.0));
        CHECK(std::none_of(tp.moves.begin(), tp.moves.end(), [](const toolpath::Move& m) {
            return m.kind == MoveKind::Rapid && m.end.z() < 10.0 - 1e-9;
        }));
        // A feed clearance further off, the column is clear: rapid down to just off the floor.
        const auto [clear, clearWay] = move(*l, 12.0, Vec2(-25.0, 15.0), Vec2(10.0 - r - 1.5, 0.0));
        CHECK(clearWay.empty());
        CHECK(plungesLastMillimetre(clear));
    }
    SECTION("nothing in the way but too far to feed: just off the floor") {
        const auto l = level({}, box(-1, -20, 1, 10));
        const auto [tp, way] = move(*l, 12.0, Vec2(-25.0, 15.0), Vec2(25.0, 15.0));
        CHECK(way.empty());
        CHECK(highest(tp) == Approx(1.0));
        CHECK(plungesLastMillimetre(tp));
        CHECK(std::none_of(tp.moves.begin(), tp.moves.end(),
                           [](const toolpath::Move& m) { return m.feedClass == FeedClass::Link; }));
    }
    SECTION("the part in the way: over the retract height") {
        const auto l = level(box(-5, -5, 5, 5), {});
        const auto [tp, way] = move(*l, 12.0, Vec2(-10.0, 0.0), Vec2(10.0, 0.0));
        CHECK(way.empty());
        CHECK(highest(tp) == Approx(20.0));
        CHECK(plungesLastMillimetre(tp));
        // The same, with room to go round it at depth.
        const auto [round, roundWay] = move(*l, 30.0, Vec2(-10.0, 0.0), Vec2(10.0, 0.0));
        CHECK(onlyLinks(round));
        CHECK(roundWay.size() > 2);
        CHECK(cutsNothing(*l, roundWay));
    }
    SECTION("a full retract: every lift over the retract height, ways at depth as before") {
        // Just off the floor and at the approach height with the minimum retract (above)...
        auto l = level({}, box(-1, 2, 1, 20));
        l->in.fullRetract = true;
        const auto [over, overWay] = move(*l, 8.0, Vec2(-5.0, 6.0), Vec2(5.0, 6.0));
        CHECK(overWay.empty());
        CHECK(highest(over) == Approx(20.0));
        CHECK(plungesLastMillimetre(over));
        auto open = level({}, box(-1, -20, 1, 10));
        open->in.fullRetract = true;
        const auto [far, farWay] = move(*open, 12.0, Vec2(-25.0, 15.0), Vec2(25.0, 15.0));
        CHECK(farWay.empty());
        CHECK(highest(far) == Approx(20.0));
        CHECK(plungesLastMillimetre(far));
        // ... and within the stay-down distance it still stays down.
        const auto [round, roundWay] = move(*l, 25.0, Vec2(-5.0, 6.0), Vec2(5.0, 6.0));
        CHECK(onlyLinks(round));
        CHECK(cutsNothing(*l, roundWay));
    }
    SECTION("the stay-down distance holds for a way tangent to the cuts") {
        // Turn, straight, turn: longer than the straight way by the turns, it is taken only
        // when that length is within the limit.
        const auto l = level({}, {});
        const auto tangent = [&](double maxLink) {
            toolpath::Toolpath tp;
            tp.start = Vec3(-5.0, 0.0, 0.0);
            toolpath::PathBuilder b(tp);
            const LevelLinks links(l->in, l->material, l->grid, cell, -0.5 * cell, maxLink, ctx);
            // Heading across the way the link goes, arriving along it: a turn at the start.
            const std::vector<Vec2> way =
                links.moveTo(b, Vec2(5.0, 0.0), Vec2(0.0, 1.0), Vec2(1.0, 0.0));
            double length = 0.0;
            for (std::size_t k = 1; k < way.size(); ++k) {
                length += (way[k] - way[k - 1]).norm();
            }
            return std::make_pair(tp, length);
        };
        const auto [loose, looseLength] = tangent(30.0);
        CHECK(onlyLinks(loose));
        CHECK(looseLength > 10.0 + 1e-3); // turned
        const auto [tight, tightLength] = tangent(10.0 + 1e-3);
        CHECK(onlyLinks(tight));
        CHECK(tightLength <= 10.0 + 1e-3); // straight
        const auto [none, noneLength] = tangent(9.0);
        CHECK(noneLength == 0.0);
        CHECK(highest(none) > 0.5);
    }
    SECTION("round the part where it reaches out of the area, through `travel`") {
        // The part (with the tool's radius) crosses the area's lower edge; below the area is
        // air the tool may pass through.
        const geom2d::Regions forbidden = box(-3, -25, 3, 5);
        auto l = level(forbidden, {});
        const auto [inside, insideWay] = move(*l, 32.0, Vec2(-8.0, -15.0), Vec2(8.0, -15.0));
        CHECK(insideWay.empty()); // round the top it is too long
        CHECK(highest(inside) == Approx(20.0));
        l->in.travel = geom2d::subtract(box(-40, -35, 40, -20), forbidden, {0.001});
        const auto [tp, way] = move(*l, 32.0, Vec2(-8.0, -15.0), Vec2(8.0, -15.0));
        CHECK(onlyLinks(tp));
        CHECK(std::any_of(way.begin(), way.end(), [](const Vec2& q) { return q.y() < -25.0; }));
    }
}

TEST_CASE("Z-level roughing of a large open area stays down between passes",
          "[strategies][clearing][links]") {
    // A round boss in a wide stock: the outside is one open area, cleared from the air in.
    Harness h(tooling::makeFlatEndMill(1, 6.0, 25.0, 60.0));
    ZLevelRoughParams p;
    p.stepDown = 10.0;
    p.stockToLeaveXY = 0.5;
    p.stockToLeaveZ = 0.0;
    p.flatAreaLevels = false;
    p.maxStayDown = 20.0; // the parameter's default
    const auto boss =
        heightMesh([](double x, double y) { return x * x + y * y <= 100.0 ? 10.0 : 0.0; }, -40, 40,
                   -40, 40, 320, -1);
    const geom2d::Regions stock = box(-35, -35, 35, 35);
    const auto tp = zLevelRough(boss, stock, 10.0, 0.0, p, h.context());
    INFO("warnings: " << (tp.warnings.empty() ? "" : tp.warnings.front()));
    REQUIRE(tp.warnings.empty());
    const double ae = p.stepoverRatio * 6.0;
    // Lifts at the level: from a move at depth, rapids up and back down to it.
    int lifts = 0;
    int shortHigh = 0; // above the feed clearance, to a point within a link's length
    int links = 0;
    Vec3 from = tp.start;
    std::optional<Vec3> liftedAt;
    double top = 0.0;
    for (const toolpath::Move& m : tp.moves) {
        if (m.kind == MoveKind::Rapid) {
            if (!liftedAt && std::abs(from.z()) < 1e-9) {
                liftedAt = from;
                top = from.z();
            }
            top = std::max(top, m.end.z());
        } else {
            if (liftedAt && std::abs(m.end.z()) < 1e-9) {
                ++lifts;
                if (top > h.heights.feedClearance + 1e-9 &&
                    (m.end - *liftedAt).head<2>().norm() <= 4.0 * ae) {
                    ++shortHigh;
                }
            }
            liftedAt.reset();
            if (m.feedClass == FeedClass::Link) {
                ++links;
                // At the link feed; a short feed-over that cuts at the cutting feed (#331).
                CHECK((m.feedRate == h.feeds.link || m.feedRate == h.feeds.cut));
            }
        }
        from = m.end;
    }
    INFO(lifts << " lifts, " << links << " links at depth");
    CHECK(shortHigh == 0);
    CHECK(links > 0);
    // Every position at the level keeps the allowance off the boss.
    for (const Vec3& q : feedPoints(tp)) {
        if (q.z() < 10.0 - 1e-6) {
            CHECK(q.head<2>().norm() >= 10.0 + 3.0 + 0.5 - 0.01);
        }
    }
}

TEST_CASE("Z-level roughing at a link feed of 0 stops at its first link at depth (#412)",
          "[strategies][clearing][links]") {
    // An open area as in the test above, smaller, in four levels: each links at depth.
    Harness h(tooling::makeFlatEndMill(1, 6.0, 25.0, 60.0));
    ZLevelRoughParams p;
    p.stepDown = 2.5;
    p.stockToLeaveXY = 0.5;
    p.stockToLeaveZ = 0.0;
    p.flatAreaLevels = false;
    p.maxStayDown = 20.0;
    const auto boss =
        heightMesh([](double x, double y) { return x * x + y * y <= 36.0 ? 10.0 : 0.0; }, -25, 25,
                   -25, 25, 200, -1);
    const geom2d::Regions stock = box(-20, -20, 20, 20);
    struct Levels final : ProgressSink {
        int done = 0; // levels (areas of a level) cut
        void report(double, std::string_view) override { ++done; }
    };
    Levels levels;
    const auto rough = [&] {
        levels.done = 0;
        return zLevelRough(boss, stock, 10.0, 0.0, p,
                           Context{h.tool, h.feeds, h.heights, 0.002, h.cancel, levels});
    };
    const auto tp = rough();
    const int all = levels.done;
    REQUIRE(all >= 4);
    REQUIRE(std::any_of(tp.moves.begin(), tp.moves.end(), [](const toolpath::Move& m) {
        return m.feedClass == FeedClass::Link && m.feedRate > 0.0;
    }));
    // At 0 it is refused as ZeroLinkFeed, which generating names the preset for, as soon as a
    // level has linked: the levels after it are not computed.
    h.feeds.link = 0.0;
    CHECK_THROWS_AS(rough(), ZeroLinkFeed);
    CHECK(levels.done < all - 1);
    // Another feed at 0 comes first (a link joins cuts): that one is for generating to name, and
    // the roughing is not stopped.
    h.feeds.cut = h.feeds.plunge = h.feeds.ramp = h.feeds.lead = 0.0;
    CHECK_NOTHROW(rough());
    CHECK(levels.done == all);
}

TEST_CASE("Z-level roughing takes the stock over a face at one fine level, from the air",
          "[strategies][clearing]") {
    // A low round boss (top at 4) in a wide stock, one step-down level at the bottom and fine
    // levels a millimetre apart: the 6 mm over the boss's top is in the step-down level's part
    // zone. The fine level just above the face takes it all, from the top, as an open area
    // entered from the air the step-down level cleared around it (no helix); the levels above
    // it cut nothing there. In rest roughing too, where the in-process stock is the one before
    // the operation and does not know what its step-down level cleared.
    Harness h(tooling::makeFlatEndMill(1, 6.0, 25.0, 60.0));
    ZLevelRoughParams p;
    p.stepDown = 10.0;
    p.fineStepDown = 1.0;
    p.stockToLeaveXY = 0.0;
    p.stockToLeaveZ = 0.3;
    p.flatAreaLevels = false;
    const auto boss =
        heightMesh([](double x, double y) { return x * x + y * y <= 225.0 ? 4.0 : 0.0; }, -30, 30,
                   -30, 30, 300, -1);
    const geom2d::Regions stock = box(-28, -28, 28, 28);
    const auto check = [&](const toolpath::Toolpath& tp) {
        INFO("warnings: " << (tp.warnings.empty() ? "" : tp.warnings.front()));
        CHECK(tp.warnings.empty());
        std::set<long> overFace; // levels [µm] cutting over the face's middle
        for (const toolpath::Move& m : tp.moves) {
            if (m.kind != MoveKind::Rapid && m.end.head<2>().norm() < 10.0 && m.end.z() < 10.0) {
                overFace.insert(std::lround(m.end.z() * 1000.0));
            }
        }
        REQUIRE(overFace.size() == 1);
        CHECK(*overFace.begin() == 5000); // the fine level just above the face and allowance
        CHECK(std::none_of(tp.moves.begin(), tp.moves.end(),
                           [](const toolpath::Move& m) { return m.feedClass == FeedClass::Ramp; }));
    };
    SECTION("from the stock") {
        check(zLevelRough(boss, stock, 10.0, 0.0, p, h.context()));
    }
    SECTION("rest roughing") {
        ZLevelRoughParams pr = p;
        pr.material = [&](double, double) {
            return stock;
        };
        check(zLevelRough(boss, stock, 10.0, 0.0, pr, h.context()));
    }
}

TEST_CASE("Z-level roughing: no room for a helix, the order of areas", "[strategies][clearing]") {
    Harness h(tooling::makeFlatEndMill(1, 6.0, 25.0, 60.0));
    ZLevelRoughParams p;
    p.stepDown = 5.0;
    p.stockToLeaveXY = 0.0;
    p.stockToLeaveZ = 0.0;
    p.flatAreaLevels = false;

    SECTION("a hole too small for a helix is left, not plunged into") {
        const auto plate =
            heightMesh([](double x, double y) { return x * x + y * y <= 16.0 ? -2.0 : 10.0; }, -15,
                       15, -15, 15, 150, -1);
        Harness hs(tooling::makeFlatEndMill(1, 6.35, 25.0, 60.0));
        const geom2d::Regions stock = box(-15, -15, 15, 15);
        for (const EntryKind entry : {EntryKind::Helix, EntryKind::Plunge}) {
            p.entry = entry;
            const auto tp = zLevelRough(plate, stock, 10.0, 0.0, p, hs.context());
            INFO("warnings: " << (tp.warnings.empty() ? "" : tp.warnings.front()));
            CHECK(tp.warnings.empty()); // left without a word: the tool was the user's choice
            CHECK(tp.moves.empty());
        }
    }
    SECTION("two pockets: level by level, or area by area") {
        const auto plate = heightMesh(
            [](double x, double y) {
                return std::abs(y) <= 8.0 && std::abs(std::abs(x) - 15.0) <= 8.0 ? -2.0 : 10.0;
            },
            -30, 30, -15, 15, 300, -1);
        const geom2d::Regions stock = box(-30, -15, 30, 15);
        // The pocket (by the sign of x) and level of each cut, in order.
        const auto sequence = [&](const toolpath::Toolpath& tp) {
            std::vector<std::pair<int, double>> seq;
            for (const toolpath::Move& m : tp.moves) {
                if (m.feedClass == FeedClass::Cut && m.end.z() < 10.0) {
                    const std::pair<int, double> at{m.end.x() < 0.0 ? 0 : 1, m.end.z()};
                    if (seq.empty() || seq.back() != at) {
                        seq.push_back(at);
                    }
                }
            }
            return seq;
        };
        const auto byLevel = sequence(zLevelRough(plate, stock, 10.0, 0.0, p, h.context()));
        REQUIRE(byLevel.size() == 4); // both pockets at 5, then both at 0
        CHECK(byLevel[0].second == 5.0);
        CHECK(byLevel[1].second == 5.0);
        CHECK(byLevel[0].first != byLevel[1].first);
        CHECK(byLevel[2].second == 0.0);
        CHECK(byLevel[3].second == 0.0);
        ZLevelRoughParams pa = p;
        pa.byArea = true;
        const auto byArea = sequence(zLevelRough(plate, stock, 10.0, 0.0, pa, h.context()));
        REQUIRE(byArea.size() == 4); // one pocket at 5 and 0, then the other
        CHECK(byArea[0].first == byArea[1].first);
        CHECK(byArea[0].second == 5.0);
        CHECK(byArea[1].second == 0.0);
        CHECK(byArea[2].first != byArea[0].first);
        CHECK(byArea[2].second == 5.0);
        CHECK(byArea[3].second == 0.0);
    }
}

TEST_CASE("Z-level roughing: into a closed pocket by its entry, or by a hole drilled there (#653)",
          "[strategies][clearing]") {
    // A pocket 20 mm square, 5 mm deep, for a 6 mm mill.
    const auto plate = heightMesh(
        [](double x, double y) { return std::max(std::abs(x), std::abs(y)) <= 10.0 ? -2.0 : 5.0; },
        -15, 15, -15, 15, 150, -3);
    const geom2d::Regions block = box(-15, -15, 15, 15);
    const auto hole = [](double diameter, const Vec2& at) -> geom2d::Regions {
        return {{geom2d::Polyline::circle(at, 0.5 * diameter), {}}};
    };
    Harness h(tooling::makeFlatEndMill(1, 6.0, 25.0, 60.0));
    struct Result {
        toolpath::Toolpath tp;
        int standing = 0;     ///< Places 1 mm apart in the pocket, off its corners, still uncut.
        int standingOver = 0; ///< Those uncut at the first step down when the next one starts.
        double largest = 0.0; ///< Engagement after the entry, were what was cut before stock [rad].
    };
    const auto rough = [&](EntryKind entry, double stepoverRatio, const geom2d::Regions& before,
                           double stepDown = 5.0) {
        ZLevelRoughParams p;
        p.stepDown = stepDown;
        p.stepoverRatio = stepoverRatio;
        p.stockToLeaveXY = 0.0;
        p.stockToLeaveZ = 0.0;
        p.flatAreaLevels = false;
        p.entry = entry;
        const geom2d::Regions stock = geom2d::subtract(block, before);
        p.material = [&](double z, double) {
            return z < 5.0 - 1e-9 ? stock : geom2d::Regions{};
        };
        Result out{zLevelRough(plate, block, 5.0, 0.0, p, h.context())};
        const auto replayed = [](const toolpath::Toolpath& tp) {
            return toolpath::replayCutter(tp, {Vec2(-15, -15), Vec2(15, 15)}, 5.0, 3.0);
        };
        const auto standing = [&](const toolpath::CutStock& left, double z) {
            int count = 0;
            for (int i = -9; i <= 9; ++i) {
                for (int j = -9; j <= 9; ++j) {
                    const Vec2 q(i, j);
                    const bool counts =
                        std::min(std::abs(i), std::abs(j)) <= 7 && // (not a corner)
                        std::ranges::none_of(before, [&](const auto& r) { return r.contains(q); });
                    count += counts && left.stands(q, z + 0.1) ? 1 : 0;
                }
            }
            return count;
        };
        const toolpath::CutterReplay run = replayed(out.tp);
        out.standing = standing(run.stock, 0.0);
        for (const toolpath::CutterStep& step : run.steps) {
            out.largest = std::max(out.largest, step.contact);
        }
        toolpath::Toolpath first = out.tp;
        first.moves.erase(std::ranges::find_if(first.moves,
                                               [&](const toolpath::Move& m) {
                                                   return m.end.z() < 5.0 - stepDown - 1e-6;
                                               }),
                          first.moves.end());
        out.standingOver = standing(replayed(first).stock, 5.0 - stepDown);
        return out;
    };
    const auto moves = [](const Result& r, FeedClass kind) {
        return std::ranges::count_if(r.tp.moves,
                                     [&](const toolpath::Move& m) { return m.feedClass == kind; });
    };

    SECTION("a plunge, which no cut could follow, is not made") {
        for (const double stepoverRatio : {0.1, 0.4}) {
            const Result r = rough(EntryKind::Plunge, stepoverRatio, {});
            CHECK(r.tp.moves.empty());
            CHECK(r.tp.warnings.empty());
        }
    }
    SECTION("the tool comes down in a hole wide enough to cut from, whatever the entry") {
        for (const EntryKind entry : {EntryKind::Helix, EntryKind::Plunge}) {
            const Result r = rough(entry, 0.4, hole(9.0, Vec2(1.0, 0.5)));
            CHECK(moves(r, FeedClass::Ramp) == 0);
            CHECK(moves(r, FeedClass::Cut) > 0);
            CHECK(r.standing == 0);
        }
    }
    SECTION("from a hole or a slot it only just fits in, the entry takes it into the stock") {
        // At a light load no cut can start there, and the pocket was left whole.
        const geom2d::Regions centredHole = hole(6.9, Vec2::Zero());
        const Result centred = rough(EntryKind::Helix, 0.1, centredHole);
        const Result offCentre = rough(EntryKind::Helix, 0.1, hole(6.9, Vec2(3.0, 2.0)));
        const Result slot = rough(EntryKind::Helix, 0.05, box(-9.0, -5.8, 9.0, 0.8));
        for (const Result* r : {&centred, &offCentre, &slot}) {
            CHECK(moves(*r, FeedClass::Ramp) > 0);
            CHECK(r->standing == 0);
        }
        // (The helix takes all the stock round the centred hole.)
        CHECK(centred.largest <= std::acos(1.0 - 2.0 * 0.1) + degToRad(3.0));
        const Result plunge = rough(EntryKind::Plunge, 0.1, centredHole);
        CHECK(plunge.tp.moves.empty());
        CHECK(plunge.tp.warnings.empty());
    }
    SECTION("no step down is cut under stock the one above it left") {
        // From a narrower hole the upper one was left whole, and the lower one cut all the depth.
        const Result r = rough(EntryKind::Helix, 0.1, hole(6.5, Vec2::Zero()), 2.5);
        CHECK(r.standingOver == 0);
        CHECK(r.standing == 0);
    }
}

TEST_CASE("Z-level roughing keeps the engagement within the limit",
          "[strategies][clearing][medial]") {
    Harness h(tooling::makeFlatEndMill(1, 6.0, 25.0, 60.0));
    const double r = 3.0;
    ZLevelRoughParams p;
    p.stepDown = 5.0;
    p.stockToLeaveXY = 0.0;
    p.stockToLeaveZ = 0.0;
    p.flatAreaLevels = false;
    const double ae = p.stepoverRatio * 2.0 * r;
    // The limit the strategy works to, plus the replay's own grid noise (a finer grid, and
    // material drawn by hand: at a corner a sample can read a few degrees more).
    const double limit = engagementAngle(ae + 0.3, r) + 0.15;
    const auto cutArcs = [](const toolpath::Toolpath& tp) {
        return std::count_if(tp.moves.begin(), tp.moves.end(), [](const toolpath::Move& m) {
            return m.feedClass == FeedClass::Cut && m.isArc();
        });
    };

    SECTION("a square pocket, entered by a helix") {
        const auto plate = heightMesh(
            [](double x, double y) {
                return std::abs(x) <= 12.0 && std::abs(y) <= 12.0 ? -2.0 : 10.0;
            },
            -20, 20, -20, 20, 200, -1);
        const geom2d::Regions stock = box(-20, -20, 20, 20);
        const auto tp = zLevelRough(plate, stock, 10.0, 0.0, p, h.context());
        INFO("warnings: " << (tp.warnings.empty() ? "" : tp.warnings.front()));
        CHECK(tp.warnings.empty());
        CHECK(std::any_of(tp.moves.begin(), tp.moves.end(), [](const toolpath::Move& m) {
            return m.feedClass == FeedClass::Ramp && m.isArc();
        }));
        CHECK(cutArcs(tp) > 8);
        const geom2d::Regions material = box(-11.65, -11.65, 11.65, 11.65);
        const Replay rp = replay(tp, 5.0, 5.0, material, {Vec2(-12, -12), Vec2(12, 12)}, r);
        INFO("largest at " << rp.at.transpose() << " on move " << rp.move);
        CHECK(rp.largest <= limit);
        CHECK(rp.leftover < 16.0);
    }
    SECTION("a narrow closed slot at 0.8 D") {
        const auto plate = heightMesh(
            [](double x, double y) {
                return std::abs(x) <= 20.0 && std::abs(y) <= 6.35 ? -2.0 : 10.0;
            },
            -26, 26, -14, 14, 260, -1);
        Harness hs(tooling::makeFlatEndMill(1, 6.35, 25.0, 60.0));
        ZLevelRoughParams ps = p;
        ps.stepoverRatio = 0.8;
        const geom2d::Regions stock = box(-26, -14, 26, 14);
        const auto tp = zLevelRough(plate, stock, 10.0, 0.0, ps, hs.context());
        INFO("warnings: " << (tp.warnings.empty() ? "" : tp.warnings.front()));
        CHECK(tp.warnings.empty());
        CHECK(cutArcs(tp) > 20);
        const geom2d::Regions material = box(-19.65, -6.0, 19.65, 6.0);
        const Replay rp = replay(tp, 5.0, 5.0, material, {Vec2(-20, -6.35), Vec2(20, 6.35)}, 3.175);
        INFO("largest at " << rp.at.transpose() << " on move " << rp.move << ", left "
                           << rp.leftover << " mm2, idle " << rp.idle << " mm");
        // Little cutting in air along the slot already cut.
        CHECK(rp.idle < 130.0);
        CHECK(rp.largest <= engagementAngle(0.8 * 6.35 + 0.3, 3.175) + 0.15);
        CHECK(rp.leftover < 14.0);
    }
    SECTION("rest roughing: a level under one this operation cut") {
        // The in-process stock is the whole block at every height: what stands over the lower
        // level is what the upper level of this operation did not cut, not the stock before it.
        // (Taken from the stock alone, the slot was all under material, no link at depth was
        // clear, and the lower level's circles went round through the air.)
        const auto plate = heightMesh(
            [](double x, double y) {
                return std::abs(x) <= 20.0 && std::abs(y) <= 6.35 ? -2.0 : 10.0;
            },
            -26, 26, -14, 14, 260, -1);
        Harness hs(tooling::makeFlatEndMill(1, 6.35, 25.0, 60.0));
        ZLevelRoughParams ps = p;
        ps.stepoverRatio = 0.8;
        const geom2d::Regions stock = box(-26, -14, 26, 14);
        // The lower level (z = 0) replayed, as rest roughing and as plain roughing (no in-process
        // stock, so nothing overhead): the same circles, their backs crossed alike.
        const geom2d::Regions material = box(-19.65, -6.0, 19.65, 6.0);
        const auto lower = [&](const toolpath::Toolpath& tp) {
            return replay(tp, 0.0, 5.0, material, {Vec2(-20, -6.35), Vec2(20, 6.35)}, 3.175);
        };
        const Replay plain = lower(zLevelRough(plate, stock, 10.0, 0.0, ps, hs.context()));
        ps.material = [&](double, double) {
            return stock;
        };
        const auto tp = zLevelRough(plate, stock, 10.0, 0.0, ps, hs.context());
        INFO("warnings: " << (tp.warnings.empty() ? "" : tp.warnings.front()));
        const Replay rp = lower(tp);
        INFO("largest at " << rp.at.transpose() << " on move " << rp.move << ", left "
                           << rp.leftover << " mm2, idle " << rp.idle << " mm (plain " << plain.idle
                           << " mm)");
        // 319 mm in air with the stock alone overhead, 231 mm after.
        CHECK(rp.idle < plain.idle + 10.0);
        CHECK(rp.largest <= engagementAngle(0.8 * 6.35 + 0.3, 3.175) + 0.15);
    }
    SECTION("an L-shaped boss in square stock: from the air, no entry ramp") {
        const auto boss = heightMesh(
            [](double x, double y) {
                const bool inL = (x >= -10 && x <= 10 && y >= -10 && y <= 0) ||
                                 (x >= -10 && x <= 0 && y >= -10 && y <= 10);
                return inL ? 10.0 : 0.0;
            },
            -20, 20, -20, 20, 200, -1);
        const geom2d::Regions stock = box(-18, -18, 18, 18);
        geom2d::Regions material =
            geom2d::subtract(stock,
                             {{geom2d::Polyline::fromPoints({{-10.35, -10.35},
                                                             {10.35, -10.35},
                                                             {10.35, 0.35},
                                                             {0.35, 0.35},
                                                             {0.35, 10.35},
                                                             {-10.35, 10.35}},
                                                            true),
                               {}}},
                             {0.001});
        {
            const auto tp = zLevelRough(boss, stock, 10.0, 0.0, p, h.context());
            INFO("warnings: " << (tp.warnings.empty() ? "" : tp.warnings.front()));
            CHECK(tp.warnings.empty());
            CHECK(std::none_of(tp.moves.begin(), tp.moves.end(), [](const toolpath::Move& m) {
                return m.feedClass == FeedClass::Ramp;
            }));
            const Replay rp = replay(tp, 5.0, 5.0, material, {Vec2(-18, -18), Vec2(18, 18)}, r);
            INFO("largest at " << rp.at.transpose() << " on move " << rp.move);
            CHECK(rp.largest <= limit);
            CHECK(rp.leftover < 6.0);
        }
    }
    SECTION("a round boss next to the stock's side: the passes along the side flow round it") {
        // The boss comes within half a millimetre of the stock's top side, so the passes along
        // that side are cut off where its outline bulges into their way and start again past
        // it. The tool flows on round the boss, in the material, rather than leaving it for an
        // entry beside the pass and leading back in where it just was (the maintainer's flange,
        // its lobes next to the stock's sides).
        const auto boss = heightMesh(
            [](double x, double y) {
                return x * x + (y - 12.0) * (y - 12.0) <= 56.25 ? 10.0 : 0.0;
            },
            -36, 36, -26, 26, 360, -1);
        const geom2d::Regions stock = box(-30, -20, 30, 20);
        const geom2d::Regions material =
            geom2d::subtract(stock, {{geom2d::Polyline::circle({0.0, 12.0}, 7.85), {}}}, {0.001});
        const auto tp = zLevelRough(boss, stock, 10.0, 0.0, p, h.context());
        INFO("warnings: " << (tp.warnings.empty() ? "" : tp.warnings.front()));
        CHECK(tp.warnings.empty());
        // Entries (lead-ins) at the level near the boss.
        int leads = 0;
        FeedClass previous = FeedClass::Rapid;
        for (const toolpath::Move& m : tp.moves) {
            if (m.feedClass == FeedClass::LeadIn && previous != FeedClass::LeadIn &&
                std::abs(m.end.z() - 5.0) < 1e-6 &&
                (m.end.head<2>() - Vec2(0.0, 12.0)).norm() < 15.0) {
                ++leads;
            }
            previous = m.feedClass;
        }
        const Replay rp = replay(tp, 5.0, 5.0, material, {Vec2(-30, -20), Vec2(30, 20)}, r);
        INFO(leads << " entries near the boss; largest at " << rp.at.transpose() << " on move "
                   << rp.move << ", left " << rp.leftover << " mm2");
        // The moves around the largest engagement, to see what cut there where a platform's
        // rounding takes the passes another way.
        std::ostringstream around;
        for (std::size_t k = rp.move > 6 ? rp.move - 6 : 0;
             k < std::min(tp.moves.size(), rp.move + 3); ++k) {
            const toolpath::Move& m = tp.moves[k];
            around << k << ' ' << toString(m.feedClass) << (m.isArc() ? " arc " : " line ")
                   << m.end.transpose() << '\n';
        }
        INFO(around.str());
        // 23 entries before, 13 after (the rest where the fronts end at the boss's flanks).
        CHECK(leads < 18);
        CHECK(rp.largest <= limit);
        CHECK(rp.leftover < 25.0);
    }
}

TEST_CASE("Z-level roughing keeps to its machining boundary", "[strategies][clearing][boundary]") {
    // A round boss in a wide stock, roughed on its left only: tool centres, entries, leads and
    // links at depth stay in the boundary, and the material out of the tool's reach from it is
    // left standing.
    Harness h(tooling::makeFlatEndMill(1, 6.0, 25.0, 60.0));
    ZLevelRoughParams p;
    p.stepDown = 5.0;
    p.stockToLeaveXY = 0.5;
    p.stockToLeaveZ = 0.0;
    p.flatAreaLevels = false;
    p.fineStepDown = 0.0;
    p.maxStayDown = 20.0;
    const auto boss =
        heightMesh([](double x, double y) { return x * x + y * y <= 100.0 ? 10.0 : 0.0; }, -40, 40,
                   -40, 40, 320, -1);
    const geom2d::Regions stock = box(-35, -35, 35, 35);
    p.boundary = box(-30, -25, -2, 25);
    const auto tp = zLevelRough(boss, stock, 10.0, 0.0, p, h.context());
    INFO("warnings: " << (tp.warnings.empty() ? "" : tp.warnings.front()));
    double leftmost = 0.0;
    std::size_t below = 0;
    for (const auto& run : toolpath::sampleRuns(tp, 0.001)) {
        for (const Vec3& q : run.points) {
            if (q.z() > 10.0 - 1e-6) {
                continue; // above the stock: rapids over it may go anywhere
            }
            ++below;
            INFO("at " << q.x() << ", " << q.y() << ", " << q.z());
            CHECK(q.x() >= -30.0 - 1e-3);
            CHECK(q.x() <= -2.0 + 1e-3);
            CHECK(std::abs(q.y()) <= 25.0 + 1e-3);
            leftmost = std::min(leftmost, q.x());
        }
    }
    CHECK(below > 100);
    CHECK(leftmost < -25.0); // it cut out to the boundary
}

TEST_CASE("Z-level roughing: each level's entry starts the entry clearance above it (#263)",
          "[strategies][clearing][zlevel][entry_clearance]") {
    // A closed pocket (20 square, floor at 0) in a block (top at 9) the stock's size, roughed in
    // levels 3 apart: every level is entered through material (an open area is entered from the
    // air beside it, which is no entry into material).
    Harness h(tooling::makeFlatEndMill(1, 6.0, 25.0, 60.0));
    const auto block = heightMesh(
        [](double x, double y) { return std::max(std::abs(x), std::abs(y)) <= 10.0 ? 0.0 : 9.0; },
        -25, 25, -25, 25, 250, -1);
    const geom2d::Regions stock = box(-25, -25, 25, 25);
    // (A plunge leaves the pocket to a tool that cannot plunge into material: the 2D pocket's
    // test has plunge entries.)
    for (const EntryKind entry : {EntryKind::Helix, EntryKind::Ramp}) {
        for (const std::optional<double> clearance :
             {std::optional<double>{}, std::optional(3.0), std::optional(0.0)}) {
            h.heights.entryClearance = clearance;
            ZLevelRoughParams p;
            p.entry = entry;
            p.stepDown = 3.0;
            p.stockToLeaveXY = 0.5;
            p.stockToLeaveZ = 0.0;
            p.flatAreaLevels = false;
            const auto tp = zLevelRough(block, stock, 9.0, 0.0, p, h.context());
            CAPTURE(static_cast<int>(entry), clearance.value_or(-1.0), tp.warnings);
            // Each level's material stands from the level above (the top on the first): its
            // entries start the clearance above that (not set: the fixed 1 mm).
            const auto starts = highestEntryStarts(tp);
            REQUIRE(starts.size() == 3);
            double above = 9.0;
            for (auto it = starts.rbegin(); it != starts.rend(); ++it) {
                CAPTURE(it->first);
                CHECK(it->first == Approx(above - 3.0).margin(1e-9));
                CHECK(it->second == Approx(above + clearance.value_or(1.0)).margin(1e-9));
                above = it->first;
            }
        }
    }
}
