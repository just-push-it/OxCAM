// SPDX-FileCopyrightText: OxCAM contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#include "StrategyTestUtil.hpp"

#include <ocam/strategies/Avoidance.hpp>
#include <ocam/strategies/Strategies.hpp>
#include <ocam/strategies/Surface.hpp>

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_string.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <iterator>
#include <limits>
#include <memory>

using namespace ocam;
using namespace ocam::strategies;
using namespace ocam::strategies::testing;
using Catch::Approx;
using Catch::Matchers::ContainsSubstring;

namespace {

geom3d::Mesh boxMesh(const Vec3& lo, const Vec3& hi) {
    geom3d::Mesh m;
    for (int i = 0; i < 8; ++i) {
        m.vertices.emplace_back((i & 1) ? hi.x() : lo.x(), (i & 2) ? hi.y() : lo.y(),
                                (i & 4) ? hi.z() : lo.z());
    }
    m.triangles = {{0, 2, 1}, {1, 2, 3}, {4, 5, 6}, {5, 7, 6}, {0, 1, 4}, {1, 5, 4},
                   {2, 6, 3}, {3, 6, 7}, {0, 4, 2}, {2, 4, 6}, {1, 3, 5}, {3, 7, 5}};
    return m;
}

/// A closed vertical prism over the convex outline `pts` (counter-clockwise), z0 to z1.
geom3d::Mesh prismMesh(const std::vector<Vec2>& pts, double z0, double z1) {
    geom3d::Mesh m;
    for (const Vec2& p : pts) {
        m.vertices.emplace_back(p.x(), p.y(), z0);
        m.vertices.emplace_back(p.x(), p.y(), z1);
    }
    const auto n = static_cast<std::uint32_t>(pts.size());
    for (std::uint32_t k = 0; k < n; ++k) {
        const std::uint32_t b0 = 2 * k, t0 = b0 + 1, b1 = 2 * ((k + 1) % n), t1 = b1 + 1;
        m.triangles.push_back({b0, b1, t1});
        m.triangles.push_back({b0, t1, t0});
    }
    for (std::uint32_t k = 1; k + 1 < n; ++k) {
        m.triangles.push_back({0, 2 * (k + 1), 2 * k});
        m.triangles.push_back({1, 2 * k + 1, 2 * (k + 1) + 1});
    }
    return m;
}

/// A closed vertical cylinder (a bolt head), `n` sides round its axis at `c`.
geom3d::Mesh cylinderMesh(const Vec2& c, double r, double z0, double z1, int n = 128) {
    geom3d::Mesh m;
    for (int k = 0; k < n; ++k) {
        const double a = 2.0 * kPi * k / n;
        const Vec2 p = c + r * Vec2(std::cos(a), std::sin(a));
        m.vertices.emplace_back(p.x(), p.y(), z0);
        m.vertices.emplace_back(p.x(), p.y(), z1);
    }
    const auto bottomCentre = static_cast<std::uint32_t>(m.vertices.size());
    m.vertices.emplace_back(c.x(), c.y(), z0);
    m.vertices.emplace_back(c.x(), c.y(), z1);
    for (int k = 0; k < n; ++k) {
        const auto b0 = static_cast<std::uint32_t>(2 * k), t0 = b0 + 1;
        const auto b1 = static_cast<std::uint32_t>(2 * ((k + 1) % n)), t1 = b1 + 1;
        m.triangles.push_back({b0, b1, t1});
        m.triangles.push_back({b0, t1, t0});
        m.triangles.push_back({bottomCentre, b1, b0});
        m.triangles.push_back({bottomCentre + 1, t0, t1});
    }
    return m;
}

/// XY distance from p to the rectangle [lo, hi].
double distanceToRect(const Vec2& p, const Vec2& lo, const Vec2& hi) {
    const double dx = std::max({lo.x() - p.x(), 0.0, p.x() - hi.x()});
    const double dy = std::max({lo.y() - p.y(), 0.0, p.y() - hi.y()});
    return std::hypot(dx, dy);
}

tooling::Holder testHolder() {
    tooling::HolderDimensions d;
    d.noseDiameter = 30.0;
    d.noseLength = 40.0;
    d.bodyDiameter = 0.0;
    d.flangeDiameter = 60.0;
    d.flangeLength = 10.0;
    return tooling::makeHolder("test chuck", d);
}

std::vector<Vec3> allPoints(const toolpath::Toolpath& tp) {
    std::vector<Vec3> pts{tp.start};
    for (const auto& run : toolpath::sampleRuns(tp, 0.01)) {
        pts.insert(pts.end(), run.points.begin(), run.points.end());
    }
    return pts;
}

/// Points of every move, rapids included, densely resampled.
std::vector<Vec3> densePoints(const toolpath::Toolpath& tp) {
    const std::vector<Vec3> pts = allPoints(tp);
    std::vector<Vec3> out;
    for (std::size_t k = 0; k + 1 < pts.size(); ++k) {
        const int n = std::max(1, static_cast<int>((pts[k + 1] - pts[k]).norm() / 0.05));
        for (int i = 0; i < n; ++i) {
            out.push_back(pts[k] + (pts[k + 1] - pts[k]) * (static_cast<double>(i) / n));
        }
    }
    out.push_back(pts.back());
    return out;
}

} // namespace

TEST_CASE("obstacle field: safe heights of the cutter and the holder", "[strategies][avoid]") {
    const tooling::Tool tool = tooling::makeFlatEndMill(1, 10.0, 22.0, 72.0);
    const geom3d::Mesh clamp = boxMesh({45, 20, -20}, {55, 40, 10});
    const ObstacleField field(clamp, tool, nullptr, 1.0);
    CHECK(field.pieceCount() == 1);
    CHECK(field.safeHeight({50, 30}) == Approx(11.0));
    CHECK(field.safeHeight({50, 30 + 10 + 5.5}) > 10.0); // the rounded clearance corner
    CHECK(field.safeHeight({50, 30 + 10 + 6.5}) == -std::numeric_limits<double>::infinity());
    CHECK(field.ceiling() == Approx(11.0));
    CHECK(field.reach() == Approx(6.0));

    // With a holder 30 mm above the tip: a nose of radius 15, a flange of 30 at 70 to 80.
    tooling::Tool held = tool;
    held.stickout = 30.0;
    const tooling::Holder holder = testHolder();
    const ObstacleField withHolder(clamp, held, &holder, 1.0);
    CHECK(withHolder.pieceCount() == 3);
    CHECK(withHolder.reach() == Approx(31.0));
    // 12 mm beside the clamp the cutter is clear, the nose (from 30 mm up) is not.
    CHECK(withHolder.safeHeight({50, 40 + 12}) == Approx(10.0 - 30.0 + 1.0).margin(1e-6));
    // 25 mm beside it only the flange reaches: its bottom is 70 mm above the tip.
    CHECK(withHolder.safeHeight({50, 40 + 25}) == Approx(10.0 - 70.0 + 1.0).margin(1e-6));

    // The same holder modelled with a wider ring above its flange face, inside the spindle
    // (DL-0113): with the gauge line at the flange face the ring is not an obstacle.
    tooling::Holder ringed = holder;
    std::vector<geom2d::Vertex> v = ringed.profile.vertices();
    v.pop_back();                     // the axis at the top (50)
    v.push_back({{40.0, 50.0}, 0.0}); // the ring, 50 to 60
    v.push_back({{40.0, 60.0}, 0.0});
    v.push_back({{0.0, 60.0}, 0.0});
    ringed.profile = geom2d::Polyline(std::move(v), false);
    CHECK(ObstacleField(clamp, held, &ringed, 1.0).reach() == Approx(41.0));
    ringed.gaugeLine = 50.0;
    REQUIRE(ringed.validate().empty());
    const ObstacleField inSpindle(clamp, held, &ringed, 1.0);
    CHECK(inSpindle.reach() == Approx(31.0));
    CHECK(inSpindle.safeHeight({50, 40 + 35}) == -std::numeric_limits<double>::infinity());
}

TEST_CASE("avoidance: facing works around a clamp", "[strategies][avoid]") {
    Harness h(tooling::makeFlatEndMill(1, 10.0, 22.0, 72.0));
    FacingParams p;
    p.stepoverRatio = 0.6;
    toolpath::Toolpath tp = facing({rect(0, 0, 100, 60)}, 0.0, -1.0, p, h.context());
    const std::vector<std::string> warnings = tp.warnings;
    const Vec2 lo(45, 20), hi(55, 40);
    const double top = 10.0;
    const ObstacleField field(boxMesh({lo.x(), lo.y(), -20}, {hi.x(), hi.y(), top}), h.tool,
                              nullptr, 1.0);
    AvoidanceParams ap;
    ap.retract = h.heights.retract;
    ap.plungeFeed = h.feeds.plunge;
    const AvoidanceResult r = avoidObstacles(tp, field, ap, h.cancel);
    CHECK(r.trimmedSections > 0);
    CHECK(r.trimmedLength > 0.0);
    CHECK(r.changed());
    // Trimming is what Avoid / trim is for: no warning (#176).
    CHECK(tp.warnings == warnings);

    // No position of the tool, rapids included, comes within the clearance.
    for (const Vec3& q : densePoints(tp)) {
        const double d = distanceToRect(q.head<2>(), lo, hi);
        if (d < 5.0) {
            CHECK(q.z() >= top + 1.0 - 1e-3);
        } else if (d < 6.0 - 1e-3) {
            CHECK(q.z() > top);
        }
    }
    // The rest of the face is still cut.
    const auto cuts = feedPoints(tp);
    CHECK(std::any_of(cuts.begin(), cuts.end(),
                      [](const Vec3& q) { return q.x() > 70.0 && std::abs(q.z() + 1.0) < 1e-6; }));
    CHECK(std::any_of(cuts.begin(), cuts.end(),
                      [](const Vec3& q) { return q.x() < 30.0 && std::abs(q.z() + 1.0) < 1e-6; }));
    // Beyond the clamp's reach the passes run straight past it.
    bool pastClamp = false;
    Vec3 from = tp.start;
    for (const auto& m : tp.moves) {
        pastClamp =
            pastClamp || (m.kind == toolpath::MoveKind::Linear && from.y() > 47.0 &&
                          m.end.y() > 47.0 && std::min(from.x(), m.end.x()) < 40.0 &&
                          std::max(from.x(), m.end.x()) > 60.0 && std::abs(m.end.z() + 1.0) < 1e-6);
        from = m.end;
    }
    CHECK(pastClamp);
}

TEST_CASE("avoidance: the holder keeps clear of a tall wall", "[strategies][avoid]") {
    tooling::Tool tool = tooling::makeFlatEndMill(1, 10.0, 22.0, 72.0);
    tool.stickout = 30.0;
    const tooling::Holder holder = testHolder();
    Harness h(tool);
    FacingParams p;
    p.stepoverRatio = 0.5;
    p.angle = kPi / 2.0; // passes along Y, stepping over in X
    const toolpath::Toolpath original = facing({rect(0, 0, 70, 60)}, 0.0, -1.0, p, h.context());
    const geom3d::Mesh wall = boxMesh({75, -20, -20}, {80, 80, 40});
    AvoidanceParams ap;
    ap.retract = h.heights.retract;

    // Without the holder only the cutter matters: the passes next to the wall stay.
    toolpath::Toolpath bare = original;
    avoidObstacles(bare, ObstacleField(wall, tool, nullptr, 1.0), ap, h.cancel);
    auto cutsIn = [](const toolpath::Toolpath& tp, double x0, double x1) {
        const auto cuts = feedPoints(tp);
        return std::count_if(cuts.begin(), cuts.end(), [&](const Vec3& q) {
            return q.x() > x0 && q.x() < x1 && std::abs(q.z() + 1.0) < 1e-6;
        });
    };
    CHECK(cutsIn(bare, 61.0, 69.0) > 0);

    // With it the nose (radius 15 + 1, from 29 mm up while the tip is at -1) cannot come
    // closer than 16 mm to the wall, which stands to 40.
    toolpath::Toolpath held = original;
    const AvoidanceResult r =
        avoidObstacles(held, ObstacleField(wall, tool, &holder, 1.0), ap, h.cancel);
    CHECK(r.trimmedSections > 0);
    CHECK(cutsIn(held, 59.0 + 1e-3, 75.0) == 0);
    CHECK(cutsIn(held, 10.0, 55.0) > 0);
}

TEST_CASE("avoidance: rapids go over, holes under a clamp are left out", "[strategies][avoid]") {
    Harness h(tooling::makeDrill(1, 6.0, degToRad(118.0), 30.0, 70.0));
    std::vector<HoleTarget> holes{{{10, 30}, 0.0, 10.0, false, 6.0},
                                  {{50, 30}, 0.0, 10.0, false, 6.0},
                                  {{90, 30}, 0.0, 10.0, false, 6.0}};
    DrillParams dp;
    toolpath::Toolpath tp = drill(holes, dp, h.context());
    const std::vector<std::string> warnings = tp.warnings;
    const Vec2 lo(45, 20), hi(55, 40);
    const ObstacleField field(boxMesh({lo.x(), lo.y(), -20}, {hi.x(), hi.y(), 8.0}), h.tool,
                              nullptr, 1.0);
    AvoidanceParams ap;
    ap.retract = h.heights.retract;
    const AvoidanceResult r = avoidObstacles(tp, field, ap, h.cancel);
    CHECK(r.skippedHoles == 1);
    const auto cycles = std::count_if(tp.moves.begin(), tp.moves.end(), [](const auto& m) {
        return m.kind == toolpath::MoveKind::Cycle;
    });
    CHECK(cycles == 2);
    // From the first hole to the last the tool goes over the clamp.
    for (const Vec3& q : densePoints(tp)) {
        if (distanceToRect(q.head<2>(), lo, hi) < 3.0) {
            CHECK(q.z() >= 9.0 - 1e-3);
        }
    }
    CHECK(tp.warnings == warnings); // no warning (#176)
}

TEST_CASE("avoidance: nothing changes far from the obstacles", "[strategies][avoid]") {
    Harness h(tooling::makeBallEndMill(1, 6.0, 20.0, 60.0));
    PocketParams pp;
    toolpath::Toolpath tp = pocket({rect(0, 0, 40, 30)}, 0.0, -5.0, pp, h.context());
    const toolpath::Toolpath before = tp;
    const ObstacleField field(boxMesh({100, 100, -10}, {120, 120, 30}), h.tool, nullptr, 1.0);
    const AvoidanceResult r = avoidObstacles(tp, field, {}, h.cancel);
    CHECK_FALSE(r.changed());
    CHECK(tp == before);
}

TEST_CASE("obstacle field: only the shank and holder, against the part", "[strategies][avoid]") {
    // A 6 mm cutter with 8 mm flutes on a 12 mm shank, 20 mm out of the holder (DL-0114).
    tooling::Tool tool = tooling::makeFlatEndMill(1, 6.0, 8.0, 60.0);
    tool.mill.shankDiameter = 12.0;
    tool.stickout = 20.0;
    const tooling::Holder holder = testHolder();
    const geom3d::Mesh wall = boxMesh({45, 20, -20}, {55, 40, 10});
    const ObstacleField whole(wall, tool, &holder, 1.0);
    const ObstacleField above(wall, tool, &holder, 1.0, ToolReach::AboveCutter);
    // The cutter is left out: the shank (from the flutes' top) and the nose remain.
    CHECK(whole.pieceCount() == above.pieceCount() + 1);
    CHECK(whole.pieceName(0) == "tool");
    CHECK(above.pieceName(0) == "tool shank");
    CHECK(above.pieceName(above.pieceCount() - 1) == "tool holder");
    CHECK(above.cutterReach() == Approx(7.0)); // the shank's radius and the clearance
    // 2 mm beside the wall: the cutter (3 + 1) rests on it, the shank (6 + 1) from 8 mm up.
    std::size_t piece = 99;
    CHECK(whole.safeHeight({50, 42}, &piece) == Approx(11.0));
    CHECK(piece == 0);
    CHECK(above.safeHeight({50, 42}, &piece) == Approx(10.0 - 8.0 + 1.0).margin(1e-6));
    CHECK(above.pieceName(piece) == "tool shank");
    // Above the wall by the shank's bottom less the clearance, nothing comes near it.
    CHECK(above.ceiling() == Approx(10.0 - 7.0));

    // A shank no wider than the cutter follows where it cut: only the holder is left.
    tooling::Tool straight = tool;
    straight.mill.shankDiameter = 0.0;
    const ObstacleField holderOnly(wall, straight, &holder, 1.0, ToolReach::AboveCutter);
    CHECK(holderOnly.pieceCount() == 2); // the nose and the flange
    CHECK(holderOnly.pieceName(0) == "tool holder");
    // Without a holder, nothing is.
    CHECK(ObstacleField(wall, straight, nullptr, 1.0, ToolReach::AboveCutter).isEmpty());

    // Shank / neck: the straight shank too, from the flutes' top, kShankTouch clear of the wall
    // sideways (not the 1 mm clearance), not lowered by it. 3 mm from the wall it is just within
    // reach; 3.1 mm, not.
    const ObstacleField rub(wall, straight, nullptr, 1.0, ToolReach::AboveFlutes);
    REQUIRE(rub.pieceCount() == 1);
    CHECK(rub.pieceName(0) == "tool shank");
    CHECK(rub.safeHeight({50, 17.0}) == Approx(10.0 - 8.0).margin(1e-6));
    CHECK(rub.safeHeight({50, 16.9}) == -std::numeric_limits<double>::infinity());
    // A neck relieved to 5.6 mm up to 14 mm from the tip: 3 mm from the wall it is clear, and
    // the shank above it rests on the wall's top from 14 mm up.
    tooling::Tool necked = straight;
    necked.mill.neckDiameter = 5.6;
    necked.mill.neckLength = 14.0;
    const ObstacleField relieved(wall, necked, nullptr, 1.0, ToolReach::AboveFlutes);
    CHECK(relieved.pieceCount() == 2);
    CHECK(relieved.safeHeight({50, 17.0}) == Approx(10.0 - 14.0).margin(1e-6));
}

TEST_CASE("avoidance: the holder keeps out of a deep pocket in the part", "[strategies][avoid]") {
    // Levels down a 20 mm wide slot 20 deep (its walls: the part either side), with a 6 mm tool
    // 12 mm out of a holder of radius 15 (DL-0114).
    tooling::Tool tool = tooling::makeFlatEndMill(1, 6.0, 10.0, 60.0);
    tool.stickout = 12.0;
    const tooling::Holder holder = testHolder();
    Harness h(tool);
    PocketParams pp;
    pp.stepDown = 4.0;
    const toolpath::Toolpath original = pocket({rect(0, 0, 60, 20)}, 0.0, -20.0, pp, h.context());
    geom3d::Mesh part = boxMesh({-20, -30, -40}, {80, 0, 0});
    part.append(boxMesh({-20, 20, -40}, {80, 50, 0}));
    part.append(boxMesh({-20, -30, -40}, {80, 50, -20})); // the floor
    AvoidanceParams ap;
    ap.retract = h.heights.retract;

    toolpath::Toolpath tp = original;
    const AvoidanceResult r = avoidObstacles(
        tp, ObstacleField(part, tool, &holder, 1.0, ToolReach::AboveCutter), ap, h.cancel);
    CHECK(r.trimmedSections > 0);
    CHECK(r.trimmedLength > 0.0);
    CHECK(tp.warnings == original.warnings);
    REQUIRE(r.parts == std::vector<std::string>{"tool holder"});
    // The nose's bottom (12 mm up, less the clearance) stays above the part's top: the tip goes
    // no lower than -11, and the levels from -12 down are what is left out.
    CHECK(r.topLeftOut <= -11.0);
    CHECK(r.topLeftOut >= -12.0 - 1e-6);
    const auto cuts = feedPoints(tp);
    REQUIRE_FALSE(cuts.empty());
    for (const Vec3& q : cuts) {
        CHECK(q.z() >= -11.0 - 1e-3);
    }
    CHECK(std::any_of(cuts.begin(), cuts.end(),
                      [](const Vec3& q) { return std::abs(q.z() + 8.0) < 1e-6; }));

    // A tool long enough: the same toolpath.
    tool.stickout = 25.0;
    toolpath::Toolpath free = original;
    const AvoidanceResult none = avoidObstacles(
        free, ObstacleField(part, tool, &holder, 1.0, ToolReach::AboveCutter), ap, h.cancel);
    CHECK_FALSE(none.changed());
    CHECK(free == original);
}

// -- Planned around, and entered again by the entry (#174) ---------------------------------------

namespace {

/// The ways into material #174 forbids: a feed move coming down from the retract height and,
/// where every cut starts with a lead (`leads`), a plunge straight on to a cut.
void checkEntries(const toolpath::Toolpath& tp, double retract, bool leads = true) {
    Vec3 from = tp.start;
    for (std::size_t i = 0; i < tp.moves.size(); ++i) {
        const toolpath::Move& m = tp.moves[i];
        INFO("move " << i);
        if (m.kind == toolpath::MoveKind::Linear || m.isArc()) {
            CHECK_FALSE((from.z() >= retract - 1e-6 && m.end.z() < from.z() - 1e-6));
        }
        if (leads && m.kind == toolpath::MoveKind::Linear &&
            m.feedClass == toolpath::FeedClass::Plunge && i + 1 < tp.moves.size()) {
            const toolpath::Move& next = tp.moves[i + 1];
            CHECK_FALSE(((next.kind == toolpath::MoveKind::Linear || next.isArc()) &&
                         next.feedClass == toolpath::FeedClass::Cut));
        }
        from = m.end;
    }
}

/// Every position of the tool, rapids included, clear of the field.
void checkClear(const toolpath::Toolpath& tp, const ObstacleField& field) {
    for (const Vec3& q : densePoints(tp)) {
        if (q.z() < field.safeHeight(q.head<2>()) - 1e-3) {
            FAIL_CHECK("at " << q.transpose() << " the tool is within the clearance");
            return;
        }
    }
}

geom2d::Aabb2 box2(double x0, double y0, double x1, double y1) {
    geom2d::Aabb2 b;
    b.extend({x0, y0});
    b.extend({x1, y1});
    return b;
}

/// The keep-out of `field` as level-based strategies get it.
KeepOut keepOutOf(const ObstacleField& field, CancelToken& cancel) {
    auto map = std::make_shared<const KeepOutMap>(field, box2(-50, -50, 150, 110), 0.05, cancel);
    return {[map](double z) {
        return map->at(z);
    }};
}

/// No warning says that the toolpath was trimmed or planned around an obstacle: that is what
/// Avoid / trim is for (#176).
void checkNoTrimWarning(const toolpath::Toolpath& tp) {
    for (const std::string& w : tp.warnings) {
        INFO(w);
        CHECK(w.find("trimmed") == std::string::npos);
    }
}

/// Whether the move ending at `m.end` is the original toolpath's own (not one avoidance added).
bool isOriginal(const toolpath::Move& m, const toolpath::Toolpath& original) {
    return std::any_of(original.moves.begin(), original.moves.end(), [&](const auto& o) {
        return o.kind == m.kind && o.feedClass == m.feedClass && (o.end - m.end).norm() < 1e-9;
    });
}

AvoidanceParams reEntryParams(const Harness& h, EntryKind entry, double feedHeight,
                              double materialTop) {
    AvoidanceParams ap;
    ap.retract = h.heights.retract;
    ap.plungeFeed = h.feeds.plunge;
    ap.rampFeed = h.feeds.ramp;
    ReEntry re;
    re.entry = entry;
    re.rampAngle = degToRad(3.0);
    re.minRampLength = h.tool.mill.diameter / 2.0;
    re.feedHeight = feedHeight;
    re.materialTop = materialTop;
    ap.reEntry = re;
    return ap;
}

} // namespace

TEST_CASE("keep-out map: where the tool cannot be at each height", "[strategies][avoid]") {
    const tooling::Tool tool = tooling::makeFlatEndMill(1, 10.0, 22.0, 72.0);
    const ObstacleField field(boxMesh({45, 20, -20}, {55, 40, 10}), tool, nullptr, 1.0);
    CancelToken cancel;
    const KeepOutMap map(field, box2(0, 0, 100, 60), 0.05, cancel);
    // Below the clamp's top: the clamp grown by the radius and the clearance (6 mm), the 0.05 mm
    // asked and 4.73 times the tolerance the edges are located to (0.01 mm here).
    const geom2d::Regions at0 = map.at(0.0);
    REQUIRE(at0.size() == 1);
    for (const Vec2& in :
         {Vec2(50, 30), Vec2(45 - 5.95, 30), Vec2(50, 40 + 5.95), Vec2(55 + 4.2, 40 + 4.2)}) {
        CHECK(at0.front().contains(in, 1e-9));
    }
    for (const Vec2& out : {Vec2(45 - 6.2, 30), Vec2(50, 20 - 6.2), Vec2(55 + 4.5, 40 + 4.5)}) {
        CHECK_FALSE(at0.front().contains(out, 1e-9));
    }
    // Within the clearance above it the tool is kept off it; above that, nowhere.
    CHECK_FALSE(map.at(10.5).empty());
    CHECK(map.at(11.0 + 1e-3).empty());
    // Outside the area sampled: nothing.
    CHECK(KeepOutMap(field, box2(200, 200, 300, 300), 0.05, cancel).at(0.0).empty());
}

TEST_CASE("keep-outs follow a round obstacle, not the sampling grid (#317)",
          "[strategies][avoid][flat]") {
    // A bolt head of radius 6 standing on a flat, a 10 mm flat end mill kept 1 mm off it: tool
    // centres no nearer its axis than 12 mm. The grid samples 0.5 mm apart; the edges used to
    // snap to them, a staircase the passes followed.
    Harness h(tooling::makeFlatEndMill(1, 10.0, 22.0, 72.0));
    const Vec2 axis(50, 30);
    const ObstacleField bolt(cylinderMesh(axis, 6.0, 0.0, 6.0), h.tool, nullptr, 1.0);
    const auto spread = [&](const std::vector<Vec2>& pts) {
        double lo = std::numeric_limits<double>::infinity(), hi = 0.0;
        for (const Vec2& p : pts) {
            lo = std::min(lo, (p - axis).norm());
            hi = std::max(hi, (p - axis).norm());
        }
        return std::pair{lo, hi};
    };
    SECTION("the keep-out's edge is a circle") {
        CancelToken cancel;
        const geom2d::Regions at0 = KeepOutMap(bolt, box2(0, 0, 100, 60), 0.05, cancel).at(0.0);
        REQUIRE(at0.size() == 1);
        REQUIRE(at0.front().holes.empty());
        const auto [lo, hi] = spread(at0.front().outer.discretize(1e-3));
        CHECK(lo >= 12.05 - 1e-3);
        CHECK(hi - lo <= 0.04);
    }
    SECTION("the flat finishing pass beside it is round, and clear") {
        const geom3d::Mesh part = boxMesh({0, 0, -20}, {100, 60, 0});
        FlatFinishParams p;
        p.keepOut = {keepOutOf(bolt, h.cancel)};
        const toolpath::Toolpath tp = flatFinish(part, 10.0, -1.0, p, h.context());
        std::vector<Vec2> near;
        for (const auto& pass : cutPassesAt(tp, 0.0)) {
            for (const Vec2& q : pass) {
                if ((q - axis).norm() < 16.0) {
                    near.push_back(q);
                }
            }
        }
        REQUIRE(near.size() > 50);
        const double lo = spread(near).first;
        std::vector<Vec2> ring;
        std::copy_if(near.begin(), near.end(), std::back_inserter(ring),
                     [&](const Vec2& q) { return (q - axis).norm() < lo + 1.0; });
        const auto [ringLo, ringHi] = spread(ring);
        CHECK(ringLo >= 12.0);
        CHECK(ringHi - ringLo <= 0.05); // a staircase on the 0.5 mm grid was 0.3 deep
        // Round the whole bolt.
        std::array<bool, 8> sides{};
        for (const Vec2& q : ring) {
            const double a = std::atan2(q.y() - axis.y(), q.x() - axis.x()) + kPi;
            sides[std::min<std::size_t>(7, static_cast<std::size_t>(a / (kPi / 4.0)))] = true;
        }
        CHECK(std::all_of(sides.begin(), sides.end(), [](bool b) { return b; }));
        checkClear(tp, bolt);
        toolpath::Toolpath trimmed = tp;
        CHECK(avoidObstacles(trimmed, bolt, reEntryParams(h, EntryKind::Ramp, 1.0, 0.0), h.cancel)
                  .trimmedSections == 0);
    }
}

TEST_CASE("keep-outs hold corners off the middle of the grid's chords (#340)",
          "[strategies][avoid]") {
    // A ball end mill kept off two shapes, just under the height it may pass over their tops
    // at: it reaches them only a little beyond their outline, so the keep-out's corners are
    // all but sharp. Both shapes stand on a block whose edge runs between two rows of samples
    // and stay below the next row, and are moved across a cell in eighths:
    // - a square corner where the outline steps (a second block standing proud of the first);
    // - a 30-degree spike on the block's edge.
    // Where the corner is near a cell's side, the chord across the cell runs under it and its
    // midpoint is clear of it: a test there alone left the corner outside. At each grid spacing
    // the keep-outs use (0.1 to 0.5 mm: half the tool's reach and its clearance).
    struct Case {
        double diameter, flutes, clearance, spacing;
    };
    const double spikeSlope = std::tan(15.0 * kPi / 180.0); // half-width per unit of height
    for (const Case c :
         {Case{10.0, 22.0, 1.0, 0.5}, Case{0.6, 2.0, 0.2, 0.25}, Case{0.2, 1.0, 0.0, 0.1}}) {
        const tooling::Tool tool = tooling::makeBallEndMill(1, c.diameter, c.flutes, 40.0);
        constexpr double top = 10.0;
        const double h = c.spacing, ball = c.diameter / 2.0 + c.clearance;
        // The grid's rows: its first sample a cell beyond the blocks' reach (see KeepOutMap).
        const double reach =
            ObstacleField(boxMesh({40, 20, -20}, {60, 30, top}), tool, nullptr, c.clearance)
                .reach();
        const double first = 20.0 - reach - h;
        const double row = first + h * std::ceil((30.0 - first) / h);
        for (const bool spike : {false, true}) {
            // How far beyond the outline the tool reaches at z: a 30-degree spike's tip
            // reaches it by that over sin(15 degrees), and must stay below the next row.
            const double rounding = (spike ? 0.02 : 0.1) * h;
            const double z =
                top + c.clearance - (ball - std::sqrt(ball * ball - rounding * rounding));
            const double edge = row + 0.1 * h - rounding; // the block's
            for (int k = 0; k < 8; ++k) {
                const double at = 50.0 + k * h / 8.0;
                geom3d::Mesh shapes = boxMesh({40, 20, -20}, {60, edge, top});
                const geom3d::Mesh extra =
                    spike ? prismMesh({{at - 0.6 * h * spikeSlope, 20.0},
                                       {at + 0.6 * h * spikeSlope, 20.0},
                                       {at + 0.6 * h * spikeSlope, edge},
                                       {at, edge + 0.6 * h},
                                       {at - 0.6 * h * spikeSlope, edge}},
                                      -20.0, top)
                          : boxMesh({40, 20, -20}, {at, row + 0.7 * h - rounding, top});
                const auto base = static_cast<std::uint32_t>(shapes.vertices.size());
                shapes.vertices.insert(shapes.vertices.end(), extra.vertices.begin(),
                                       extra.vertices.end());
                for (auto t : extra.triangles) {
                    for (auto& v : t) {
                        v += base;
                    }
                    shapes.triangles.push_back(t);
                }
                const ObstacleField field(shapes, tool, nullptr, c.clearance);
                CancelToken cancel;
                const geom2d::Regions keepOut =
                    KeepOutMap(field, box2(0, 0, 100, 60), 0.0, cancel).at(z);
                INFO("spacing " << h << (spike ? ", spike" : ", step") << " at x = " << at);
                REQUIRE(keepOut.size() == 1);
                // Every place round the corner the tool would touch a shape at z is kept out.
                int touching = 0, missed = 0;
                for (int i = -40; i <= 120; ++i) {
                    for (int j = -20; j <= 100; ++j) {
                        const Vec2 p = Vec2(at, row) + Vec2(i, j) * (h / 100.0);
                        if (field.safeHeight(p) > z) {
                            ++touching;
                            missed += keepOut.front().contains(p, 1e-9) ? 0 : 1;
                        }
                    }
                }
                CHECK(touching > 0);
                CHECK(missed == 0);
            }
        }
    }
}

TEST_CASE("3D roughing plans its levels around a vise jaw (#174)", "[strategies][avoid][zlevel]") {
    // A boss in the middle of the stock, a jaw along the stock's -Y side standing to 8 mm under
    // its top: the levels below it cannot come within 6 mm of it (the radius and the clearance).
    Harness h(tooling::makeFlatEndMill(1, 10.0, 22.0, 72.0));
    const geom3d::Mesh part = boxMesh({20, 15, -40}, {80, 45, 0});
    const geom2d::Regions stock{rect(0, 0, 100, 60)};
    const ObstacleField jaw(boxMesh({-20, -15, -60}, {120, 0, -8}), h.tool, nullptr, 1.0);
    ZLevelRoughParams zp;
    zp.stepDown = 4.0;
    zp.stockToLeaveXY = 0.3;
    zp.stockToLeaveZ = 0.3;
    zp.leadRadius = 2.0;
    zp.maxStayDown = 20.0;

    const toolpath::Toolpath across = zLevelRough(part, stock, 0.0, -20.0, zp, h.context());
    const auto crosses = [&](const toolpath::Toolpath& tp) {
        const auto cuts = feedPoints(tp);
        return std::any_of(cuts.begin(), cuts.end(), [&](const Vec3& q) {
            return q.z() < -9.0 && q.z() < jaw.safeHeight(q.head<2>()) - 1e-3;
        });
    };
    REQUIRE(crosses(across)); // without the keep-out, passes run into the jaw

    const auto planned = [&](EntryKind entry) {
        zp.entry = entry;
        zp.keepOut = {keepOutOf(jaw, h.cancel)};
        return zLevelRough(part, stock, 0.0, -20.0, zp, h.context());
    };
    for (const EntryKind entry : {EntryKind::Helix, EntryKind::Plunge}) {
        INFO((entry == EntryKind::Helix ? "helix" : "plunge"));
        const toolpath::Toolpath tp = planned(entry);
        checkNoTrimWarning(tp);
        checkClear(tp, jaw);
        checkEntries(tp, h.heights.retract);
        // The passes go around the jaw's reach at depth: along the boss's -Y side, past 6 mm.
        const auto cuts = feedPoints(tp);
        CHECK(std::any_of(cuts.begin(), cuts.end(), [](const Vec3& q) {
            return q.z() < -15.0 && q.y() > 6.0 && q.y() < 15.0 && q.x() > 30.0 && q.x() < 70.0;
        }));
        // Above the jaw the levels still go to the stock's edge.
        CHECK(std::any_of(cuts.begin(), cuts.end(), [](const Vec3& q) {
            return q.z() > -8.0 && q.y() < 3.0 && q.x() > 30.0 && q.x() < 70.0;
        }));
        // Nothing is left for the trim.
        toolpath::Toolpath trimmed = tp;
        const AvoidanceResult r =
            avoidObstacles(trimmed, jaw, reEntryParams(h, entry, 1.0, 0.0), h.cancel);
        CHECK(r.trimmedSections == 0);
        if (entry == EntryKind::Plunge) {
            // Plunges come down from just above the material (the level above), as the strategy
            // enters: never from the retract height.
            Vec3 from = tp.start;
            bool plunged = false;
            for (const toolpath::Move& m : tp.moves) {
                if (m.feedClass == toolpath::FeedClass::Plunge) {
                    plunged = true;
                    CHECK(from.z() - m.end.z() <= zp.stepDown + h.heights.feedClearance + 1e-6);
                }
                from = m.end;
            }
            CHECK(plunged);
        }
    }
}

TEST_CASE("3D roughing keeps the holder out of a deep slot in the part (#174)",
          "[strategies][avoid][zlevel]") {
    // A 24 mm wide slot 20 deep with a 6 mm tool 12 mm out of a holder of radius 15: the nose
    // (12 mm up, less the 1 mm clearance) keeps above the walls' top, so the tip no lower than
    // -11, and the levels below that are left (DL-0114).
    tooling::Tool tool = tooling::makeFlatEndMill(1, 6.0, 10.0, 60.0);
    tool.stickout = 12.0;
    const tooling::Holder holder = testHolder();
    Harness h(tool);
    geom3d::Mesh part = boxMesh({-20, -30, -40}, {80, 0, 0});
    part.append(boxMesh({-20, 24, -40}, {80, 50, 0}));
    part.append(boxMesh({-20, -30, -40}, {80, 50, -20}));
    const ObstacleField reach(part, tool, &holder, 1.0, ToolReach::AboveCutter);
    ZLevelRoughParams zp;
    zp.stepDown = 4.0;
    zp.leadRadius = 1.0;
    zp.keepOut = {keepOutOf(reach, h.cancel)};
    const toolpath::Toolpath tp =
        zLevelRough(part, {rect(0, 0, 60, 24)}, 0.0, -20.0, zp, h.context());
    checkNoTrimWarning(tp);
    checkClear(tp, reach);
    checkEntries(tp, h.heights.retract);
    const auto cuts = feedPoints(tp);
    REQUIRE_FALSE(cuts.empty());
    CHECK(std::all_of(cuts.begin(), cuts.end(), [](const Vec3& q) { return q.z() >= -11.0; }));
    CHECK(std::any_of(cuts.begin(), cuts.end(), [](const Vec3& q) { return q.z() < -7.0; }));
    toolpath::Toolpath trimmed = tp;
    CHECK(avoidObstacles(trimmed, reach, reEntryParams(h, EntryKind::Helix, 1.0, 0.0), h.cancel)
              .trimmedSections == 0);
}

TEST_CASE("a pocket is cleared around a clamp over it (#174)", "[strategies][avoid][pocket]") {
    // A clamp reaching over the pocket's corner, its top 3 mm under the pocket's top.
    Harness h(tooling::makeFlatEndMill(1, 6.0, 20.0, 60.0));
    const ObstacleField clamp(boxMesh({-20, -20, -40}, {15, 12, -3}), h.tool, nullptr, 1.0);
    PocketParams pp;
    pp.stepDown = 2.0;
    pp.keepOut = {keepOutOf(clamp, h.cancel)};
    const toolpath::Toolpath tp = pocket({rect(0, 0, 60, 40)}, 0.0, -10.0, pp, h.context());
    checkNoTrimWarning(tp);
    checkClear(tp, clamp);
    checkEntries(tp, h.heights.retract, false); // clean-ups plunge on to a cut floor
    const auto cuts = feedPoints(tp);
    // The top level goes into the corner, the floor around the clamp's reach.
    CHECK(std::any_of(cuts.begin(), cuts.end(),
                      [](const Vec3& q) { return q.z() > -3.0 && q.x() < 10.0 && q.y() < 10.0; }));
    CHECK(std::any_of(cuts.begin(), cuts.end(), [](const Vec3& q) {
        return std::abs(q.z() + 10.0) < 1e-6 && q.x() < 10.0 && q.y() > 20.0;
    }));
    toolpath::Toolpath trimmed = tp;
    CHECK(avoidObstacles(trimmed, clamp, reEntryParams(h, EntryKind::Helix, 1.0, 0.0), h.cancel)
              .trimmedSections == 0);
}

TEST_CASE("a trimmed finishing pass is entered again by the entry, from the feed height (#174)",
          "[strategies][avoid]") {
    // Parallel finishing over a part 5 mm under the stock's top, a clamp across the middle of
    // its passes: past the clamp each pass is entered again from the feed height, 1 mm over the
    // stock.
    Harness h(tooling::makeBallEndMill(1, 6.0, 20.0, 60.0));
    const geom3d::Mesh part = boxMesh({0, 0, -30}, {100, 60, -5});
    ParallelParams pp;
    pp.stepover = 3.0;
    pp.boundary = {rect(5, 5, 95, 55)};
    const toolpath::Toolpath original = parallelFinish(part, -30.0, pp, h.context());
    const Vec2 lo(45, 20), hi(55, 40);
    const ObstacleField clamp(boxMesh({lo.x(), lo.y(), -40}, {hi.x(), hi.y(), 5}), h.tool, nullptr,
                              1.0);
    const double feedHeight = 1.0;
    const double materialTop = 0.0;

    SECTION("a ramp along the rest of the pass") {
        toolpath::Toolpath tp = original;
        const AvoidanceResult r = avoidObstacles(
            tp, clamp, reEntryParams(h, EntryKind::Ramp, feedHeight, materialTop), h.cancel);
        CHECK(r.trimmedSections > 0);
        checkClear(tp, clamp);
        // Every ramp is at the ramp feed and starts at the feed height after a rapid; no plunge
        // or feed down from the retract height goes into the material (the strategy's own entries
        // aside: generation feeds them from the feed height).
        Vec3 from = tp.start;
        toolpath::MoveKind last = toolpath::MoveKind::Rapid;
        int ramps = 0;
        for (const toolpath::Move& m : tp.moves) {
            if (isOriginal(m, original)) {
                last = m.kind;
                from = m.end;
                continue;
            }
            if (m.kind == toolpath::MoveKind::Linear) {
                CHECK(from.z() < h.heights.retract);
            }
            if (m.feedClass == toolpath::FeedClass::Ramp) {
                CHECK(m.feedRate == h.feeds.ramp);
                if (last == toolpath::MoveKind::Rapid) {
                    ++ramps;
                    CHECK(from.z() == Approx(feedHeight));
                }
            }
            if (m.feedClass == toolpath::FeedClass::Plunge) {
                CHECK(m.end.z() >= materialTop - 1e-6);
            }
            last = m.kind;
            from = m.end;
        }
        CHECK(ramps > 0);
        // The passes are still cut past the clamp, at their own height.
        const auto cuts = feedPoints(tp);
        CHECK(std::any_of(cuts.begin(), cuts.end(), [](const Vec3& q) {
            return q.x() > 70.0 && q.y() > 25.0 && q.y() < 35.0 && std::abs(q.z() + 5.0) < 1e-6;
        }));
    }
    SECTION("a plunge, the entry chosen") {
        toolpath::Toolpath tp = original;
        avoidObstacles(tp, clamp, reEntryParams(h, EntryKind::Plunge, feedHeight, materialTop),
                       h.cancel);
        checkClear(tp, clamp);
        Vec3 from = tp.start;
        int plunges = 0;
        for (const toolpath::Move& m : tp.moves) {
            CHECK(m.feedClass != toolpath::FeedClass::Ramp);
            if (m.feedClass == toolpath::FeedClass::Plunge && m.end.z() < materialTop &&
                !isOriginal(m, original)) {
                ++plunges;
                CHECK(m.feedRate == h.feeds.plunge);
                CHECK(from.z() == Approx(feedHeight)); // from the feed height, not the retract
            }
            from = m.end;
        }
        CHECK(plunges > 0);
    }
    SECTION("an entry that does not fit leaves the stretch uncut") {
        toolpath::Toolpath tp = original;
        AvoidanceParams ap = reEntryParams(h, EntryKind::Ramp, feedHeight, materialTop);
        ap.reEntry->minRampLength = 1000.0;
        const AvoidanceResult r = avoidObstacles(tp, clamp, ap, h.cancel);
        CHECK(r.trimmedSections > 0);
        checkClear(tp, clamp);
        for (const toolpath::Move& m : tp.moves) {
            CHECK(m.feedClass != toolpath::FeedClass::Ramp);
            CHECK_FALSE((m.feedClass == toolpath::FeedClass::Plunge && m.end.z() < materialTop &&
                         !isOriginal(m, original)));
        }
        toolpath::Toolpath ramped = original;
        avoidObstacles(ramped, clamp, reEntryParams(h, EntryKind::Ramp, feedHeight, materialTop),
                       h.cancel);
        CHECK(feedPoints(tp).size() < feedPoints(ramped).size());
    }
    SECTION("a helix is not tried") {
        toolpath::Toolpath tp = original;
        avoidObstacles(tp, clamp, reEntryParams(h, EntryKind::Helix, feedHeight, materialTop),
                       h.cancel);
        for (const toolpath::Move& m : tp.moves) {
            CHECK(m.feedClass != toolpath::FeedClass::Ramp);
            CHECK_FALSE((m.feedClass == toolpath::FeedClass::Plunge && m.end.z() < materialTop &&
                         !isOriginal(m, original)));
        }
    }
}
