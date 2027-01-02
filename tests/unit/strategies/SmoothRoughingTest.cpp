// SPDX-FileCopyrightText: OxCAM contributors
// SPDX-License-Identifier: GPL-3.0-or-later
//
// How smooth the passes of 3D roughing are (#653, DL-0093), on the kind of part that showed they
// were not: a plate with two round bosses, one of them tapered, in a block a millimetre larger all
// round. The passes along its straight sides were waves of a tenth of a millimetre, and those the
// fine steps take round the tapered boss short straights with corners between them.

#include "CutterReplay.hpp"
#include "StrategyTestUtil.hpp"

#include <ocam/foundation/Units.hpp>
#include <ocam/geom3d/Mesh.hpp>
#include <ocam/strategies/Surface.hpp>

#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <limits>
#include <utility>
#include <vector>

using namespace ocam;
using namespace ocam::strategies;
using namespace ocam::strategies::testing;
using toolpath::CutterStep;
using toolpath::FeedClass;

namespace {

/// Adds the surface between two outlines of as many points (counter-clockwise): `a` at height za,
/// `b` at zb. It faces up where `b` is the inner one, outward where it is the higher. Returns its
/// first vertex: point k of `a` is the 2k-th from it, that of `b` the next one.
std::uint32_t addWall(geom3d::Mesh& mesh, const std::vector<Vec2>& a, double za,
                      const std::vector<Vec2>& b, double zb) {
    const auto first = static_cast<std::uint32_t>(mesh.vertices.size());
    const auto n = static_cast<std::uint32_t>(a.size());
    for (std::uint32_t k = 0; k < n; ++k) {
        mesh.vertices.emplace_back(a[k].x(), a[k].y(), za);
        mesh.vertices.emplace_back(b[k].x(), b[k].y(), zb);
    }
    for (std::uint32_t k = 0; k < n; ++k) {
        const std::uint32_t here = first + 2 * k;
        const std::uint32_t next = first + 2 * ((k + 1) % n);
        mesh.triangles.push_back({here, next, next + 1});
        mesh.triangles.push_back({here, next + 1, here + 1});
    }
    return first;
}

/// The same between two convex outlines, closed at both ends.
void addSolid(geom3d::Mesh& mesh, const std::vector<Vec2>& lower, double z0,
              const std::vector<Vec2>& upper, double z1) {
    const std::uint32_t low = addWall(mesh, lower, z0, upper, z1);
    const std::uint32_t up = low + 1;
    for (std::uint32_t k = 1; k + 1 < static_cast<std::uint32_t>(lower.size()); ++k) {
        mesh.triangles.push_back({low, low + 2 * (k + 1), low + 2 * k});
        mesh.triangles.push_back({up, up + 2 * k, up + 2 * (k + 1)});
    }
}

std::vector<Vec2> circle(const Vec2& c, double radius) {
    constexpr int n = 360; // (flat to half a micron at these sizes)
    std::vector<Vec2> out;
    for (int k = 0; k < n; ++k) {
        const double a = 2.0 * kPi * k / n;
        out.emplace_back(c + radius * Vec2(std::cos(a), std::sin(a)));
    }
    return out;
}

/// A square with round corners, of as many points.
std::vector<Vec2> roundedSquare(const Vec2& c, double halfWidth, double cornerRadius) {
    std::vector<Vec2> out;
    for (const Vec2& p : circle(Vec2::Zero(), cornerRadius)) {
        out.emplace_back(c + p +
                         (halfWidth - cornerRadius) *
                             Vec2(p.x() < 0.0 ? -1.0 : 1.0, p.y() < 0.0 ? -1.0 : 1.0));
    }
    return out;
}

const Vec2 kTapered(26.0, 31.0); ///< The axis of the tapered boss.
const Vec2 kRound(61.0, 31.0);   ///< That of the other.
constexpr double kPlateTop = -7.0;

geom3d::Mesh plateWithBosses() {
    const std::vector<Vec2> plate{{1.0, 1.0}, {81.0, 1.0}, {81.0, 61.0}, {1.0, 61.0}};
    geom3d::Mesh mesh;
    addSolid(mesh, plate, -15.0, plate, kPlateTop);
    addSolid(mesh, circle(kTapered, 14.4), kPlateTop, circle(kTapered, 12.0), -1.0);
    addSolid(mesh, circle(kRound, 10.0), kPlateTop, circle(kRound, 10.0), -1.0);
    return mesh;
}

/// A part in a block of stock, whose top is at 0, and the steps it is roughed in.
struct Job {
    geom3d::Mesh part;
    geom2d::Aabb2 block;
    double floor = 0.0; ///< The lowest the tool goes: the part's floor and the allowance.
    double stepDown = 0.0;
    double fineStep = 0.0;
    double smallestPiece = 0.3; ///< [mm²]
};

Job plateJob(double toolDiameter) {
    return {plateWithBosses(),
            {Vec2(0.0, 0.0), Vec2(82.0, 62.0)},
            kPlateTop + 0.3,
            0.5 * toolDiameter,
            1.25};
}

const Vec2 kDome(-15.0, 0.0); ///< The axis of the dome.
constexpr double kDomeRadius = 15.0;
constexpr double kDomeFoot = -10.0;

/// The height of the dome at `p`; under its foot beside it.
double domeAt(const Vec2& p) {
    const double d = (p - kDome).norm();
    return d < kDomeRadius ? std::sqrt(kDomeRadius * kDomeRadius - d * d) - kDomeRadius
                           : -kDomeRadius;
}

/// A dome 10 mm high on a floor, by itself or 4.9 mm beside a square post with round corners.
Job domeJob(bool besidePost, double fineStep) {
    const geom2d::Aabb2 block{Vec2(-33.0, -18.0), Vec2(besidePost ? 30.0 : 3.0, 18.0)};
    const std::vector<Vec2> floor{
        block.min, {block.max.x(), block.min.y()}, block.max, {block.min.x(), block.max.y()}};
    geom3d::Mesh mesh;
    addSolid(mesh, floor, kDomeFoot - 2.0, floor, kDomeFoot);
    constexpr int rings = 24;
    const auto ring = [&](int k) {
        const double up = kDomeRadius + kDomeFoot * (1.0 - static_cast<double>(k) / rings);
        return circle(kDome, std::sqrt(std::max(kDomeRadius * kDomeRadius - up * up, 1e-4)));
    };
    for (int k = 0; k < rings; ++k) {
        addWall(mesh, ring(k), kDomeFoot * (1.0 - static_cast<double>(k) / rings), ring(k + 1),
                kDomeFoot * (1.0 - static_cast<double>(k + 1) / rings));
    }
    if (besidePost) {
        const std::vector<Vec2> post = roundedSquare(Vec2(15.0, 0.0), 11.0, 6.0);
        addSolid(mesh, post, kDomeFoot, post, -0.2);
    }
    return {std::move(mesh), block, kDomeFoot + 0.3, 12.0, fineStep};
}

/// A pocket 34 mm square and 10 mm deep, with a radius of 4 mm between its walls and its floor.
Job pocketJob(double smallestPiece) {
    constexpr double depth = 10.0;
    constexpr double fillet = 4.0;
    constexpr int steps = 18;
    const auto outline = [&](int k) { // at a step down the fillet
        const double in = fillet * (1.0 - std::cos(0.5 * kPi * k / steps));
        return roundedSquare(Vec2::Zero(), 17.0 - in, 9.0 - in);
    };
    const auto height = [&](int k) {
        return fillet * (1.0 - std::sin(0.5 * kPi * k / steps)) - depth;
    };
    geom3d::Mesh mesh;
    addWall(mesh, roundedSquare(Vec2::Zero(), 26.0, 1.0), 0.0, outline(0), 0.0);
    addWall(mesh, outline(0), 0.0, outline(0), height(0));
    for (int k = 0; k < steps; ++k) {
        addWall(mesh, outline(k), height(k), outline(k + 1), height(k + 1));
    }
    addWall(mesh, outline(steps), -depth, circle(Vec2::Zero(), 0.01), -depth);
    return {std::move(mesh), {Vec2(-20.0, -20.0), Vec2(20.0, 20.0)}, 0.3 - depth, 5.0, 1.0,
            smallestPiece};
}

struct Roughing {
    toolpath::Toolpath tp;
    toolpath::CutterReplay replay;
    double radius = 0.0;
    double limit = 0.0; ///< The engagement of a straight cut at the load limit [rad].
};

Roughing rough(const Job& job, double toolDiameter, double stepoverRatio) {
    Harness h(tooling::makeFlatEndMill(1, toolDiameter, 25.0, 60.0));
    ZLevelRoughParams p;
    p.stepDown = job.stepDown;
    p.stepoverRatio = stepoverRatio;
    // The operation's defaults.
    p.stockToLeaveXY = 0.3;
    p.stockToLeaveZ = 0.3;
    p.fineStepDown = job.fineStep;
    p.minPieceArea = job.smallestPiece;
    p.leadRadius = 1.27;
    p.maxStayDown = 20.0;
    const double radius = 0.5 * toolDiameter;
    const geom2d::Aabb2& block = job.block;
    toolpath::Toolpath tp =
        zLevelRough(job.part, {rect(block.min.x(), block.min.y(), block.max.x(), block.max.y())},
                    0.0, job.floor, p, h.context());
    // Two films of up to a cell of the planner's grid, 0.15 mm each here, may lie where the tool
    // comes down: the one a level leaves on its walls, which the next levels are not told of, and
    // the edge of the stock that they are told of.
    toolpath::CutterReplay replay = toolpath::replayCutter(
        tp, block, 0.0, radius, 0.1, std::numeric_limits<double>::quiet_NaN(), 0.35);
    return {std::move(tp), std::move(replay), radius, std::acos(1.0 - 2.0 * stepoverRatio)};
}

/// Cutting moves at one height, one after the other.
struct Pass {
    double z = 0.0;
    std::vector<Vec2> points;  ///< A tenth of a millimetre apart.
    std::vector<Vec2> corners; ///< Where it turns by more than 2° from one move to the next.
};

std::vector<Pass> passesOf(const Roughing& r) {
    std::vector<Pass> out;
    const auto startOf = [&](std::size_t move) {
        return move > 0 ? r.tp.moves[move - 1].end : r.tp.start;
    };
    std::size_t last = std::numeric_limits<std::size_t>::max(); // the last cutting move
    for (const CutterStep& step : r.replay.steps) {
        const toolpath::Move& move = r.tp.moves[step.move];
        if (move.feedClass != FeedClass::Cut) {
            continue;
        }
        if (step.move != last) {
            if (out.empty() || step.move != last + 1 ||
                std::abs(out.back().z - step.at.z()) > 1e-6) {
                out.push_back({step.at.z(), {startOf(step.move).head<2>()}, {}});
            } else {
                const double in = toolpath::headingOn(startOf(last), r.tp.moves[last], 1.0);
                const double on = toolpath::headingOn(startOf(step.move), move, 0.0);
                if (std::abs(std::remainder(on - in, 2.0 * kPi)) > degToRad(2.0)) {
                    out.back().corners.emplace_back(startOf(step.move).head<2>());
                }
            }
            last = step.move;
        }
        out.back().points.push_back(step.at.head<2>());
    }
    return out;
}

/// How deep the hollows are under a straightedge laid along `points` (they run along X) on the
/// side they bow to [mm]: none under a pass that bends one way only, as they do toward a boss.
double waves(std::vector<Vec2> points) {
    std::ranges::sort(points, {}, [](const Vec2& p) { return p.x(); });
    const auto hollows = [&](double side) {
        std::vector<Vec2> edge; // the straightedge's: the hull on that side
        for (const Vec2& q : points) {
            const Vec2 p(q.x(), side * q.y());
            while (edge.size() > 1) {
                const Vec2 a = edge[edge.size() - 1] - edge[edge.size() - 2];
                const Vec2 b = p - edge[edge.size() - 2];
                if (a.x() * b.y() - a.y() * b.x() < 0.0) {
                    break;
                }
                edge.pop_back();
            }
            edge.push_back(p);
        }
        double deepest = 0.0;
        std::size_t k = 0;
        for (const Vec2& q : points) {
            while (k + 2 < edge.size() && q.x() > edge[k + 1].x()) {
                ++k;
            }
            const Vec2 d = edge[k + 1] - edge[k];
            const double u = d.x() > 0.0 ? (q.x() - edge[k].x()) / d.x() : 0.0;
            deepest = std::max(deepest, edge[k].y() + u * d.y() - side * q.y());
        }
        return deepest;
    };
    return std::min(hollows(1.0), hollows(-1.0));
}

/// The parts of the passes that run along the block's long sides, past both bosses.
std::vector<std::vector<Vec2>> alongTheSides(const std::vector<Pass>& passes) {
    constexpr double from = 20.0;
    constexpr double to = 65.0;
    std::vector<std::vector<Vec2>> out;
    for (const Pass& pass : passes) {
        std::vector<Vec2> part;
        const auto take = [&] {
            const auto [x0, x1] =
                std::ranges::minmax(part, {}, [](const Vec2& p) { return p.x(); });
            const auto [y0, y1] =
                std::ranges::minmax(part, {}, [](const Vec2& p) { return p.y(); });
            if (x1.x() - x0.x() > to - from - 1.0 && y1.y() - y0.y() < 1.5) {
                out.push_back(part);
            }
            part.clear();
        };
        for (const Vec2& p : pass.points) {
            if (p.x() > from && p.x() < to) {
                part.push_back(p);
            } else if (!part.empty()) {
                take();
            }
        }
        if (!part.empty()) {
            take();
        }
    }
    return out;
}

/// How far from round the passes are that go round the tapered boss at the heights of the fine
/// steps [mm]: the largest less the smallest distance from its axis, but for the first and last
/// five millimetres, where the tool comes in and goes off.
std::vector<double> roundTheTaperedBoss(const std::vector<Pass>& passes, double stepDown) {
    std::vector<double> out;
    const int levels = static_cast<int>(std::ceil(-(kPlateTop + 0.3) / stepDown));
    for (const Pass& pass : passes) {
        const double level = pass.z / (kPlateTop + 0.3) * levels;
        if (std::abs(level - std::round(level)) < 1e-3 || pass.points.size() < 300) {
            continue; // a step-down level, or a short piece
        }
        double least = std::numeric_limits<double>::infinity();
        double most = 0.0;
        for (std::size_t i = 50; i + 50 < pass.points.size(); ++i) {
            const double d = (pass.points[i] - kTapered).norm();
            least = std::min(least, d);
            most = std::max(most, d);
        }
        if (most < 22.0 && most - least < 1.5) {
            out.push_back(most - least);
        }
    }
    return out;
}

/// How far the cuts go over the limit by more than 1° [mm], and the largest.
struct Load {
    double over = 0.0;
    CutterStep worst;
};

Load loadOf(const Roughing& r) {
    Load out;
    for (const CutterStep& step : r.replay.steps) {
        out.over += step.contact > r.limit + degToRad(1.0) ? step.length : 0.0;
        out.worst = step.contact > out.worst.contact ? step : out.worst;
    }
    return out;
}

/// The most stock that stands over the dome, from `from` up it [mm].
double tallestOnDome(const Roughing& r, double from) {
    double tallest = 0.0;
    for (double x = -kDomeRadius; x < kDomeRadius; x += 0.25) {
        for (double y = -kDomeRadius; y < kDomeRadius; y += 0.25) {
            const Vec2 p = kDome + Vec2(x, y);
            if (domeAt(p) >= kDomeFoot + from) {
                while (domeAt(p) + tallest < 0.0 && r.replay.stock.stands(p, domeAt(p) + tallest)) {
                    tallest += 0.05;
                }
            }
        }
    }
    return tallest;
}

} // namespace

TEST_CASE("3D roughing: passes are smooth along straight sides and round bosses (#653)",
          "[strategies][clearing][smooth]") {
    for (const double toolDiameter : {6.0, 10.0}) {
        DYNAMIC_SECTION(toolDiameter << " mm") {
            const Roughing r = rough(plateJob(toolDiameter), toolDiameter, 0.4);
            const std::vector<Pass> passes = passesOf(r);

            const std::vector<std::vector<Vec2>> sides = alongTheSides(passes);
            double deepest = 0.0;
            for (const std::vector<Vec2>& part : sides) {
                deepest = std::max(deepest, waves(part));
            }
            const std::vector<double> rings = roundTheTaperedBoss(passes, 0.5 * toolDiameter);
            const double spread = rings.empty() ? 0.0 : std::ranges::max(rings);
            // (Between the bosses the 10 mm mill has next to no room, and turns on the spot there.)
            std::size_t corners = 0;
            for (const Pass& pass : passes) {
                corners += std::ranges::count_if(pass.corners, [&](const Vec2& p) {
                    return toolDiameter < 10.0 || std::abs(p.x() - 45.7) > 6.0 ||
                           std::abs(p.y() - 31.0) > 12.0;
                });
            }
            std::printf("%4.1f mm: %zu long passes, waves %.4f mm; %zu rings, round to %.4f mm; "
                        "%zu corners in %zu passes\n",
                        toolDiameter, sides.size(), deepest, rings.size(), spread, corners,
                        passes.size());

            REQUIRE(sides.size() >= 4);
            CHECK(deepest < 0.01);
            REQUIRE(!rings.empty());
            CHECK(spread < 0.015);
            CHECK(corners == 0);
        }
    }
}

TEST_CASE("3D roughing: the load and the stock left in a gap (#653)",
          "[strategies][clearing][smooth]") {
    // The bosses stand 10.6 mm apart at the plate and 13 mm at their tops: a 10 mm mill gets
    // between them on the upper levels only, and under a light load limit leaves stock there. What
    // it leaves stands to the top of the block: no rapid may go through it, nothing may be fed
    // down into it, and the cuts beside it count it as load. (The film a level leaves on its walls
    // they do not count: the lap round the top of the tapered boss takes it as well.)
    const std::vector<std::pair<double, double>> cuts{{6.0, 0.4}, {10.0, 0.4}, {10.0, 0.1}};
    for (const auto& [toolDiameter, stepoverRatio] : cuts) {
        DYNAMIC_SECTION(toolDiameter << " mm, " << stepoverRatio << " D wide") {
            const Job job = plateJob(toolDiameter);
            const Roughing r = rough(job, toolDiameter, stepoverRatio);
            const auto& [over, worst] = loadOf(r);
            std::printf("%4.1f mm, %.1f D: largest %.1f deg of %.1f, %.2f mm over by more than 1; "
                        "%zu rapids and %zu plunges in stock\n",
                        toolDiameter, stepoverRatio, radToDeg(worst.contact), radToDeg(r.limit),
                        over, r.replay.rapidsInStock.size(), r.replay.plungesInStock.size());
            INFO("largest at " << worst.at.transpose());
            CHECK(worst.contact <= r.limit + degToRad(3.0));
            CHECK(over < 1.0);
            CHECK(r.replay.rapidsInStock.empty());
            CHECK(r.replay.plungesInStock.empty());
            // (Past the films, as in rough().)
            CHECK(toolpath::cutsDeeperThan(job.stepDown, r.tp, job.block, 0.0, r.radius, 0.35)
                      .empty());
        }
    }
}

TEST_CASE("3D roughing: what a step leaves standing the next one up cuts (#653)",
          "[strategies][clearing][smooth]") {
    // Each fine step has a ring of its own round the dome, near the foot too thin a one to chase.
    // What they left stood in front of the rings above, so the tool found no place clear of it to
    // start from, and no fine step was cut at all. Beside the post the 6 mm mill gets to the floor
    // on neither side of the narrowest place: the plug there stood to the top of the block, with
    // fins on the dome beside it where the rings above ended against it.
    for (const bool besidePost : {false, true}) {
        DYNAMIC_SECTION((besidePost ? "a dome beside a post" : "a dome")) {
            const double fineStep = besidePost ? 1.0 : 0.5;
            const Roughing r = rough(domeJob(besidePost, fineStep), 6.0, 0.4);
            const auto& [over, worst] = loadOf(r);
            const double tallest = tallestOnDome(r, 4.0);
            std::printf("dome%s: stock %.2f mm tall on it at most; largest %.1f deg of %.1f, %.2f "
                        "mm over by more than 1; %zu rapids and %zu plunges in stock\n",
                        besidePost ? " beside a post" : "", tallest, radToDeg(worst.contact),
                        radToDeg(r.limit), over, r.replay.rapidsInStock.size(),
                        r.replay.plungesInStock.size());
            CHECK(tallest < 2.0 * fineStep + 0.6);
            INFO("largest at " << worst.at.transpose());
            CHECK(worst.contact <= r.limit + degToRad(3.0));
            CHECK(over < 0.5);
            CHECK(r.replay.rapidsInStock.empty());
            CHECK(r.replay.plungesInStock.empty());
        }
    }
}

TEST_CASE("3D roughing: a small piece a step leaves stays on record (#653)",
          "[strategies][clearing][smooth]") {
    // With Smallest piece at 5 mm² the fine steps up the pocket's rounded floor leave a wedge of
    // 4 mm² in each corner. One was lost from the record, and the next step cut into it at 56°.
    const Roughing r = rough(pocketJob(5.0), 10.0, 0.1);
    const auto& [over, worst] = loadOf(r);
    std::printf("pocket: largest %.1f deg of %.1f, %.2f mm over by more than 1; %zu rapids and %zu "
                "plunges in stock\n",
                radToDeg(worst.contact), radToDeg(r.limit), over, r.replay.rapidsInStock.size(),
                r.replay.plungesInStock.size());
    INFO("largest at " << worst.at.transpose());
    CHECK(worst.contact <= r.limit + degToRad(6.0));
    CHECK(over < 1.0);
    CHECK(r.replay.rapidsInStock.empty());
    CHECK(r.replay.plungesInStock.empty());
}
