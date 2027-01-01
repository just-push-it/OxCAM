// SPDX-FileCopyrightText: OxCAM contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#include "StrategyTestUtil.hpp"

#include <ocam/foundation/Error.hpp>
#include <ocam/geom2d/PathOps.hpp>
#include <ocam/toolpath/Compensation.hpp>
#include <ocam/toolpath/Smoothing.hpp>

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_floating_point.hpp>
#include <catch2/matchers/catch_matchers_string.hpp>
#include <fmt/format.h>

#include <algorithm>
#include <cmath>
#include <limits>
#include <map>
#include <optional>

using namespace ocam;
using namespace ocam::strategies;
using namespace ocam::strategies::testing;
using Catch::Approx;
using Catch::Matchers::WithinAbs;
using Catch::Matchers::WithinRel;
using toolpath::FeedClass;
using toolpath::MoveKind;

namespace {

double uncoveredArea(const geom2d::Regions& material, const std::vector<std::vector<Vec2>>& paths,
                     double radius) {
    const geom2d::ClipOptions clip{0.001};
    const auto left = geom2d::subtract(material, geom2d::sweep(paths, radius, clip), clip);
    // Ignore slivers from discretization noise.
    return geom2d::totalArea(geom2d::offset(geom2d::offset(left, -0.01, clip), 0.01, clip));
}

} // namespace

TEST_CASE("every strategy says what it is for, every parameter what it does",
          "[strategies][params]") {
    // The interface shows these as tooltips (and translates them).
    for (const StrategyInfo& info : ocam::strategies::strategies()) {
        INFO(info.id);
        CHECK_FALSE(info.label.empty());
        CHECK_FALSE(info.description.empty());
        for (const ParamDef& def : info.params) {
            INFO(def.key);
            CHECK_FALSE(def.label.empty());
            // The machining boundary's containment and contact point show their labels alone
            // (#373), and so do turning's Stock and heights (#449)
            // and a 2D pocket's order, stay down, fine step down and smallest helix (#660).
            const bool turning =
                info.id.starts_with("turn_") &&
                (def.key == "stock" || def.place == ocam::strategies::ParamPlace::Heights);
            const bool pocket = info.id == "pocket2d" &&
                                (def.key == "order" || def.key == "stay_down" ||
                                 def.key == "fine_step_down" || def.key == "min_helix_radius");
            if (!turning && !pocket && def.key != ocam::strategies::kBoundaryToolKey &&
                def.key != ocam::strategies::kBoundaryContactKey) {
                CHECK_FALSE(def.help.empty());
            }
            for (const auto& [value, label] : def.choices) {
                CHECK_FALSE(label.empty());
            }
        }
    }
}

TEST_CASE("parameter reader: defaults, ranges and conversions", "[strategies][params]") {
    const StrategyInfo* info = findStrategy("pocket2d");
    REQUIRE(info != nullptr);
    const Json values{{"stock_to_leave_xy", 0.5}, {"ramp_angle", 5.0}, {"entry", "ramp"}};
    const ParamReader r(*info, values);
    CHECK(r.number("stock_to_leave_xy") == 0.5);
    CHECK_THAT(r.number("ramp_angle"), WithinRel(degToRad(5.0), 1e-12));
    CHECK(r.number("stock_to_leave_z") == 0.3); // default
    CHECK(r.choice("entry") == "ramp");
    CHECK(r.choice("direction") == "climb");
    CHECK(r.isSet("entry"));
    CHECK_FALSE(r.isSet("stock_to_leave_z"));

    CHECK_THROWS_AS(
        ParamReader(*info, Json{{"stock_to_leave_xy", 500.0}}).number("stock_to_leave_xy"), Error);
    CHECK_THROWS_AS(ParamReader(*info, Json{{"entry", "teleport"}}).choice("entry"), Error);
    CHECK_THROWS_AS(
        ParamReader(*info, Json{{"stock_to_leave_z", "deep"}}).number("stock_to_leave_z"), Error);
    CHECK(findStrategy("nope") == nullptr);
    // With trace2d (DL-0088), pencil3d and steep_shallow3d (DL-0082), backbore and edgebreak3d
    // (DL-0083), rotary_contour (DL-0084), swarf5x (DL-0085), the five probing cycles (DL-0090),
    // bar_pull (DL-0091), spindle_transfer (DL-0092), backbore_interpolated (#185) and nc_insert
    // (DL-0122).
    CHECK(ocam::strategies::strategies().size() == 39);

    // The step down and stepover are the preset's axial and radial depth (a "step_down"
    // parameter is not one); the ramp angle is the preset's where unset. A 2D operation steps
    // down only with "multiple_step_downs" on, else it cuts its depth at once.
    tooling::Tool tool = tooling::makeFlatEndMill(1, 10, 22, 72);
    tooling::CuttingPreset preset;
    preset.axialDepth = 3.0;
    preset.radialDepth = 4.0;
    preset.rampAngle = degToRad(3.0);
    const Json levels{{"multiple_step_downs", true}};
    const PocketParams pp = pocketParams(levels, tool, &preset);
    CHECK(pp.stepDown == 3.0);
    CHECK(pocketParams(Json::object(), tool, &preset).stepDown == 0.0);
    CHECK_THAT(pp.stepoverRatio, WithinRel(0.4, 1e-12));
    CHECK_THAT(pp.rampAngle, WithinRel(degToRad(3.0), 1e-12));
    CHECK(pocketParams(Json{{"step_down", 1.0}, {"multiple_step_downs", true}}, tool, &preset)
              .stepDown == 3.0);
    CHECK(presetStepDown(&preset) == 3.0);
    CHECK(presetStepover(&preset) == 4.0);
    preset.radialDepth = 12.0; // wider than the tool: one diameter
    CHECK(presetStepoverRatio(&preset, tool) == 1.0);
    preset.axialDepth = 0.0;
    CHECK_THROWS_AS(pocketParams(levels, tool, &preset), Error);
    CHECK_NOTHROW(pocketParams(Json::object(), tool, &preset)); // one level needs no ap
    CHECK_THROWS_AS(presetStepDown(nullptr), Error);
}

TEST_CASE("feeds from a cutting preset", "[strategies]") {
    tooling::Tool tool = tooling::makeFlatEndMill(1, 10, 22, 72); // 3 flutes
    tooling::CuttingPreset preset;
    preset.surfaceSpeed = 200.0 * 1000.0 / 60.0;
    preset.feedPerTooth = 0.05;
    preset.plungeFeed = 3.0;
    preset.rampFeed = 4.0;
    preset.leadFeed = 5.0;
    const Feeds f = feedsFor(tool, &preset);
    const double n = preset.spindleSpeed(10.0);
    CHECK_THAT(f.spindle, WithinRel(n, 1e-12));
    CHECK_THAT(f.cut, WithinRel(0.05 * 3 * n, 1e-12));
    CHECK(f.plunge == 3.0);
    CHECK(f.ramp == 4.0); // its own value, not the feed rate
    CHECK(f.lead == 5.0); // its own value too
    // Nothing is assumed (ADR-0004): zero stays zero, and no preset gives no feeds.
    preset.plungeFeed = 0.0;
    preset.rampFeed = 0.0;
    preset.feedPerTooth = 0.0;
    const Feeds zero = feedsFor(tool, &preset);
    CHECK(zero.plunge == 0.0);
    CHECK(zero.cut == 0.0);
    CHECK(zero.ramp == 0.0);
    CHECK(zero.spindle == f.spindle);
    const Feeds none = feedsFor(tool, nullptr);
    CHECK((none.cut == 0.0 && none.plunge == 0.0 && none.spindle == 0.0));
}

TEST_CASE("depth levels", "[strategies]") {
    CHECK(depthLevels(0, -1, 0) == std::vector<double>{-1});
    const auto levels = depthLevels(0, -5, 2);
    REQUIRE(levels.size() == 3);
    CHECK_THAT(levels[0], WithinAbs(-5.0 / 3, 1e-12));
    CHECK(levels.back() == -5);
    CHECK(depthLevels(0, 0, 1).empty());
    CHECK(depthLevels(0, 1, 1).empty());
}

TEST_CASE("facing covers the stock at every level", "[strategies][facing]") {
    Harness h(tooling::makeFlatEndMill(1, 20, 30, 80));
    const geom2d::Regions stock{rect(0, 0, 100, 60)};
    FacingParams p;
    p.stepDown = 0.6;
    const auto tp = facing(stock, 0.0, -1.0, p, h.context());
    REQUIRE(tp.warnings.empty());
    for (double z : depthLevels(0.0, -1.0, 0.6)) {
        INFO("z = " << z);
        CHECK(uncoveredArea(stock, cutPathsAt(tp, z), 10.0) < 1e-6);
    }
    // Zig-zag links run in the air outside the stock.
    const geom2d::Regions touch = geom2d::offset(stock, 10.0 - 1e-3, {0.002});
    Vec3 pos = tp.start;
    for (const auto& m : tp.moves) {
        if (m.feedClass == FeedClass::Link || m.feedClass == FeedClass::Plunge) {
            for (int k = 0; k <= 8; ++k) {
                const Vec2 q = (pos + (m.end - pos) * (k / 8.0)).head<2>();
                CHECK_FALSE(touch[0].contains(q));
            }
        }
        pos = m.end;
    }
    CHECK(tp.moves.back().end.z() == h.heights.clearance);
    checkGolden("facing_rect_zigzag", tp);
}

TEST_CASE("facing at an angle and one-way", "[strategies][facing]") {
    Harness h(tooling::makeFlatEndMill(1, 12, 30, 80));
    const geom2d::Regions stock{{geom2d::Polyline::circle({0, 0}, 40), {}}};
    FacingParams p;
    p.angle = degToRad(30.0);
    p.pattern = FacingPattern::OneWay;
    const auto tp = facing(stock, 2.0, 0.0, p, h.context());
    CHECK(uncoveredArea(stock, cutPathsAt(tp, 0.0), 6.0) < 1e-6);
    // One-way: every pass is followed by a retract.
    const auto rapidsUp = std::count_if(tp.moves.begin(), tp.moves.end(), [](const auto& m) {
        return m.kind == MoveKind::Rapid && m.end.z() > 0.0;
    });
    CHECK(rapidsUp > 5);

    const auto none = facing(stock, 0.0, 0.0, p, h.context());
    CHECK(none.moves.empty());
    CHECK(none.warnings.size() == 1);
}

TEST_CASE("pocket: rectangular pocket with an island", "[strategies][pocket]") {
    Harness h(tooling::makeFlatEndMill(1, 6, 15, 50));
    geom2d::Polyline island = geom2d::Polyline::circle({20, 10}, 3);
    island.reverse();
    const geom2d::Regions area{{geom2d::Polyline::rectangle({0, 0}, {40, 20}), {island}}};
    PocketParams p;
    p.stepDown = 2.0;
    const auto tp = pocket(area, 0.0, -4.0, p, h.context());
    CHECK(tp.warnings.empty());

    const geom2d::ClipOptions clip{0.002};
    const auto allowed = geom2d::offset(area, -3.0, clip);
    const auto allowedGrown = geom2d::offset(allowed, 0.01, clip);
    const auto reachable = geom2d::offset(allowed, 3.0, clip);
    for (double z : {-2.0, -4.0}) {
        INFO("z = " << z);
        CHECK(uncoveredArea(reachable, cutPathsAt(tp, z), 3.0) < 1e-3);
    }
    for (const Vec3& q : feedPoints(tp)) {
        if (q.z() < -1e-9) {
            CHECK(std::any_of(allowedGrown.begin(), allowedGrown.end(),
                              [&](const auto& r) { return r.contains(q.head<2>()); }));
        }
    }
    // Climb: loops around the island run clockwise and keep true arcs.
    CHECK(std::any_of(tp.moves.begin(), tp.moves.end(),
                      [](const auto& m) { return m.kind == MoveKind::ArcCW; }));
    CHECK(std::any_of(tp.moves.begin(), tp.moves.end(),
                      [](const auto& m) { return m.feedClass == FeedClass::Ramp; }));
    checkGolden("pocket_rect_island", tp);
}

TEST_CASE("pocket entries: helix, ramp and plunge", "[strategies][pocket]") {
    Harness h(tooling::makeFlatEndMill(1, 6, 15, 50));
    const geom2d::Regions area{rect(0, 0, 30, 30)};
    for (EntryKind entry : {EntryKind::Helix, EntryKind::Ramp, EntryKind::Plunge}) {
        PocketParams p;
        p.entry = entry;
        p.rampAngle = degToRad(3.0);
        const auto tp = pocket(area, 0.0, -3.0, p, h.context());
        const auto ramps = std::count_if(tp.moves.begin(), tp.moves.end(), [](const auto& m) {
            return m.feedClass == FeedClass::Ramp;
        });
        const auto plunges = std::count_if(tp.moves.begin(), tp.moves.end(), [](const auto& m) {
            return m.feedClass == FeedClass::Plunge;
        });
        if (entry == EntryKind::Plunge) {
            CHECK(ramps == 0);
            CHECK(plunges >= 1);
        } else {
            CHECK(ramps > 0);
        }
        // Ramp slope never exceeds the ramp angle.
        Vec3 pos = tp.start;
        for (const auto& m : tp.moves) {
            if (m.feedClass == FeedClass::Ramp) {
                double run = (m.end - pos).head<2>().norm();
                if (m.isArc()) {
                    run = (pos.head<2>() - m.center.head<2>()).norm() *
                          std::abs(toolpath::arcSweep(pos, m));
                }
                CHECK(pos.z() - m.end.z() <= run * std::tan(degToRad(3.0)) + 1e-9);
            }
            pos = m.end;
        }
    }
}

TEST_CASE("pocket: only the chosen entry goes into material (#169)", "[strategies][pocket]") {
    Harness h(tooling::makeFlatEndMill(1, 6, 15, 50));
    const auto count = [](const toolpath::Toolpath& tp, FeedClass c) {
        return std::count_if(tp.moves.begin(), tp.moves.end(),
                             [&](const auto& m) { return m.feedClass == c; });
    };
    const auto deepest = [](const toolpath::Toolpath& tp) {
        double z = std::numeric_limits<double>::infinity();
        for (const Vec3& q : feedPoints(tp)) {
            z = std::min(z, q.z());
        }
        return z;
    };
    // 6.4 square: the tool centres have a 0.4 square, its loop 1.6 long (a ramp needs half the
    // diameter, a helix of 2.4 radius room for its circle).
    const geom2d::Regions small{rect(0, 0, 6.4, 6.4)};
    PocketParams p;
    p.stepDown = 3.0;

    SECTION("a ramp too short for the area: left uncut, no plunge, no warning") {
        p.entry = EntryKind::Ramp;
        const auto tp = pocket(small, 0.0, -3.0, p, h.context());
        CAPTURE(tp.warnings);
        CHECK(tp.warnings.empty());
        CHECK(count(tp, FeedClass::Plunge) == 0);
        CHECK(count(tp, FeedClass::Ramp) == 0);
        CHECK(deepest(tp) >= -1e-9);
    }
    SECTION("a helix with no room: left uncut, no ramp and no plunge") {
        p.entry = EntryKind::Helix;
        for (const geom2d::Regions& area :
             {small,
              // A 40 x 8 slot: the tool centres have a strip 2 wide, too narrow for the helix,
              // and 68 long, where a ramp would fit.
              geom2d::Regions{rect(0, 0, 40, 8)}}) {
            const auto tp = pocket(area, 0.0, -3.0, p, h.context());
            CAPTURE(tp.warnings);
            CHECK(tp.warnings.empty());
            CHECK(count(tp, FeedClass::Plunge) == 0);
            CHECK(count(tp, FeedClass::Ramp) == 0);
            CHECK(deepest(tp) >= -1e-9);
        }
    }
    SECTION("Entry: Plunge still plunges") {
        p.entry = EntryKind::Plunge;
        const auto tp = pocket(small, 0.0, -3.0, p, h.context());
        CAPTURE(tp.warnings);
        CHECK(tp.warnings.empty());
        CHECK(count(tp, FeedClass::Plunge) >= 1);
        CHECK(deepest(tp) == Approx(-3.0));
    }
    SECTION("a ramp too short for an inner area: the loops around it are cut") {
        // 12.4 square: the centres have a 6.4 square, its innermost loop (0.4 square after one
        // 3 mm stepover) too short to ramp; the outer loop ramps, and the clean-up over the cut
        // floor takes what it leaves in the middle.
        p.entry = EntryKind::Ramp;
        p.stepoverRatio = 0.5;
        const geom2d::Regions area{rect(0, 0, 12.4, 12.4)};
        const auto tp = pocket(area, 0.0, -3.0, p, h.context());
        CAPTURE(tp.warnings);
        CHECK(tp.warnings.empty());
        CHECK(count(tp, FeedClass::Ramp) > 0);
        const geom2d::ClipOptions clip{0.002};
        CHECK(uncoveredArea(geom2d::offset(geom2d::offset(area, -3.0, clip), 3.0, clip),
                            cutPathsAt(tp, -3.0), 3.0) < 1e-3);
    }
}

TEST_CASE("pocket: helix entries and links stay inside the tool centres (#169)",
          "[strategies][pocket]") {
    // Tool centres: a leg 12 wide, a corridor 6 wide and a ring 6 wide around an island. The
    // helix fits only in the leg; the loops elsewhere are reached by feeds at depth, none of
    // which may leave the centres.
    Harness h(tooling::makeFlatEndMill(1, 10, 25, 60));
    const geom2d::ClipOptions clip{0.002};
    geom2d::Polyline island = geom2d::Polyline::circle({60, 50}, 6.0);
    island.reverse();
    const geom2d::Regions centres =
        geom2d::unite(geom2d::Regions{rect(0, 0, 12, 60), rect(11, 40, 49, 46)},
                      geom2d::Regions{{geom2d::Polyline::circle({60, 50}, 12.0), {island}}}, clip);
    const geom2d::Regions area = geom2d::offset(centres, 5.0, clip);
    PocketParams p;
    p.entry = EntryKind::Helix;
    p.helixRadius = 4.0;
    p.stepoverRatio = 0.6;
    p.stepDown = 3.0;
    const auto tp = pocket(area, 0.0, -3.0, p, h.context());
    CAPTURE(tp.warnings);
    // The tool centres pocket() uses (the inside corners filleted), a little grown. Straight
    // moves at depth stay inside them over their whole length.
    const auto centresGrown = geom2d::offset(geom2d::offset(area, -5.0, clip), 0.01, clip);
    Vec3 from = tp.start;
    int atDepth = 0;
    for (const auto& m : tp.moves) {
        if (m.kind == MoveKind::Linear && from.z() < -1e-9 && m.end.z() < -1e-9) {
            ++atDepth;
            INFO("feed from " << from.transpose() << " to " << m.end.transpose());
            CHECK(geom2d::segmentInside(centresGrown, from.head<2>(), m.end.head<2>(), 0.002));
        }
        from = m.end;
    }
    CHECK(atDepth > 0);
}

TEST_CASE("pocket: tool too large and conventional direction", "[strategies][pocket]") {
    Harness big(tooling::makeFlatEndMill(1, 50, 60, 100));
    const auto tp =
        pocket(geom2d::Regions{rect(0, 0, 30, 30)}, 0, -2, PocketParams{}, big.context());
    CHECK(tp.moves.empty());
    CHECK(tp.warnings.size() == 1);

    Harness h(tooling::makeFlatEndMill(1, 6, 15, 50));
    PocketParams conventional;
    conventional.direction = CutDirection::Conventional;
    conventional.entry = EntryKind::Plunge;
    const auto conv = pocket(geom2d::Regions{rect(0, 0, 30, 30)}, 0, -2, conventional, h.context());
    // Outer loop is the last loop cut: clockwise when conventional.
    double signedArea = 0.0;
    const auto paths = cutPathsAt(conv, -2.0);
    const auto& last = paths.back();
    for (std::size_t i = 0; i + 1 < last.size(); ++i) {
        signedArea += last[i].x() * last[i + 1].y() - last[i + 1].x() * last[i].y();
    }
    CHECK(signedArea < 0.0);
}

TEST_CASE("pocket honours cancellation", "[strategies][pocket]") {
    Harness h(tooling::makeFlatEndMill(1, 6, 15, 50));
    h.cancel.requestCancel();
    CHECK_THROWS_AS(pocket(geom2d::Regions{rect(0, 0, 30, 30)}, 0, -2, PocketParams{}, h.context()),
                    OperationCancelled);
}

TEST_CASE("contour: outside profile with leads", "[strategies][contour]") {
    Harness h(tooling::makeFlatEndMill(1, 10, 25, 70));
    const geom2d::Regions part{rect(0, 0, 50, 30)};
    ContourParams p;
    p.stepDown = 5.0;
    p.bottomOffset = 0.5;
    // The horizontal leads only (the golden file's); the vertical ones: "contour: vertical leads".
    p.verticalLeadIn = 0.0;
    p.verticalLeadOut = 0.0;
    const auto tp = contour(part, 0.0, -10.0, p, h.context());
    CHECK(tp.warnings.empty());
    CHECK(tp.compensation == toolpath::Compensation::None);

    const geom2d::ClipOptions clip{0.002};
    const auto inner = geom2d::offset(part, 5.0 - 0.01, clip);
    const auto outer = geom2d::offset(part, 5.0 + 0.01, clip);
    Vec3 pos = tp.start;
    for (const auto& m : tp.moves) {
        if (m.kind != MoveKind::Rapid) {
            const auto pts =
                m.isArc() ? toolpath::sampleArc(pos, m, 0.002) : std::vector<Vec3>{pos, m.end};
            for (const Vec3& q : pts) {
                CHECK_FALSE(inner[0].contains(q.head<2>())); // never gouges
                if (m.feedClass == FeedClass::Cut) {
                    CHECK(outer[0].contains(q.head<2>())); // stays on the offset contour
                }
            }
        }
        pos = m.end;
    }
    const auto levels = depthLevels(0.0, -10.5, 5.0);
    CHECK(levels.size() == 3);
    CHECK(std::count_if(tp.moves.begin(), tp.moves.end(), [](const auto& m) {
              return m.feedClass == FeedClass::LeadIn && m.isArc();
          }) == 3);
    // Climb outside: clockwise.
    const auto paths = cutPathsAt(tp, -10.5);
    double signedArea = 0.0;
    for (const auto& path : paths) {
        for (std::size_t i = 0; i + 1 < path.size(); ++i) {
            signedArea += path[i].x() * path[i + 1].y() - path[i + 1].x() * path[i].y();
        }
    }
    CHECK(signedArea < 0.0);
    checkGolden("contour_rect_outside", tp);

    // A spring pass repeats the final loop at full depth only.
    p.springPass = true;
    const auto spring = contour(part, 0.0, -10.0, p, h.context());
    CHECK(std::count_if(spring.moves.begin(), spring.moves.end(), [](const auto& m) {
              return m.feedClass == FeedClass::LeadIn && m.isArc();
          }) == 4);
    CHECK(cutPathsAt(spring, -10.5).size() == 2 * paths.size());
    CHECK(cutPathsAt(spring, -5.0).size() == cutPathsAt(tp, -5.0).size());
}

TEST_CASE("contour: inside, multiple passes, control compensation", "[strategies][contour]") {
    Harness h(tooling::makeFlatEndMill(1, 6, 20, 60));
    const geom2d::Regions pocketShape{rect(0, 0, 40, 25)};
    ContourParams p;
    p.side = ContourSide::Inside;
    p.passes = 2;
    p.passSpacing = 0.5;
    const auto tp = contour(pocketShape, 0.0, -3.0, p, h.context());
    const auto paths = cutPathsAt(tp, -3.0);
    REQUIRE(paths.size() >= 2);
    double signedArea = 0.0;
    for (std::size_t i = 0; i + 1 < paths.front().size(); ++i) {
        signedArea += paths.front()[i].x() * paths.front()[i + 1].y() -
                      paths.front()[i + 1].x() * paths.front()[i].y();
    }
    CHECK(signedArea > 0.0); // climb inside: counter-clockwise

    p.passes = 1;
    p.compensation = CompensationMode::Control;
    const auto ctrl = contour(pocketShape, 0.0, -3.0, p, h.context());
    CHECK(ctrl.compensation == toolpath::Compensation::Left);
    // Nominal path: on the pocket wall itself.
    const auto ctrlPaths = cutPathsAt(ctrl, -3.0);
    double maxX = 0.0;
    for (const auto& path : ctrlPaths) {
        for (const Vec2& q : path) {
            maxX = std::max(maxX, q.x());
        }
    }
    CHECK_THAT(maxX, WithinAbs(40.0, 0.01));
}

namespace {

/// The feed moves' end points of a toolpath, by feed class.
std::vector<Vec3> endsOf(const toolpath::Toolpath& tp, FeedClass feedClass) {
    std::vector<Vec3> out;
    for (const auto& m : tp.moves) {
        if (m.kind != MoveKind::Rapid && m.feedClass == feedClass) {
            out.push_back(m.end);
        }
    }
    return out;
}

/// Where a pass of an open contour starts: the end of its lead-in.
Vec3 cutStart(const toolpath::Toolpath& tp) {
    for (std::size_t i = 0; i + 1 < tp.moves.size(); ++i) {
        if (tp.moves[i].feedClass == FeedClass::LeadIn &&
            tp.moves[i + 1].feedClass == FeedClass::Cut) {
            return tp.moves[i].end;
        }
    }
    FAIL("no lead-in on to a cut");
    return Vec3::Zero();
}

} // namespace

TEST_CASE("open contour: beside a line on its side, leads at its ends (DL-0109)",
          "[strategies][contour][open]") {
    Harness h(tooling::makeFlatEndMill(1, 10, 25, 70));
    const double r = 5.0;
    OpenContour line{geom2d::Polyline::fromPoints({{0, 0}, {40, 0}}, false), true, false};
    ContourParams p;
    p.verticalLeadIn = 0.0;
    p.verticalLeadOut = 0.0;
    const auto tp = openContour(line, 0.0, -4.0, p, h.context());
    CHECK(tp.warnings.empty());
    // The tool runs beside the line on its left, from one end to the other, never nearer it
    // than its radius (the leads turn off into the air).
    const auto cuts = cutPassesAt(tp, -4.0);
    REQUIRE(cuts.size() == 1);
    double minX = 1e9;
    double maxX = -1e9;
    for (const Vec2& q : cuts.front()) {
        CHECK_THAT(q.y(), WithinAbs(r, 1e-3));
        minX = std::min(minX, q.x());
        maxX = std::max(maxX, q.x());
    }
    CHECK_THAT(minX, WithinAbs(0.0, 1e-3));
    CHECK_THAT(maxX, WithinAbs(40.0, 1e-3));
    for (const Vec3& q : feedPoints(tp)) {
        const double nearest = geom2d::closestPoint(line.path, q.head<2>()).distance;
        CHECK(nearest >= r - 2e-3);
    }
    const auto leadsIn = endsOf(tp, FeedClass::LeadIn);
    const auto leadsOut = endsOf(tp, FeedClass::LeadOut);
    CHECK_FALSE(leadsIn.empty());
    CHECK_FALSE(leadsOut.empty());
    for (const auto* leads : {&leadsIn, &leadsOut}) {
        for (const Vec3& q : *leads) {
            CHECK(q.y() >= r - 1e-3); // on the air side
        }
    }
    // Climb with the tool on the line's left: along it (+X), the material on the right.
    CHECK_THAT(cutStart(tp).x(), WithinAbs(0.0, 1e-3));

    SECTION("on its right, the other way") {
        line.left = false;
        const auto right = openContour(line, 0.0, -4.0, p, h.context());
        const auto rightCuts = cutPassesAt(right, -4.0);
        REQUIRE_FALSE(rightCuts.empty());
        for (const Vec2& q : rightCuts.front()) {
            CHECK_THAT(q.y(), WithinAbs(-r, 1e-3));
        }
        CHECK_THAT(cutStart(right).x(), WithinAbs(40.0, 1e-3));
    }
    SECTION("reversed: from its other end, on the same side") {
        line.reverse = true;
        const auto back = openContour(line, 0.0, -4.0, p, h.context());
        const auto backCuts = cutPassesAt(back, -4.0);
        REQUIRE_FALSE(backCuts.empty());
        for (const Vec2& q : backCuts.front()) {
            CHECK_THAT(q.y(), WithinAbs(r, 1e-3));
        }
        CHECK_THAT(cutStart(back).x(), WithinAbs(40.0, 1e-3));
        for (const Vec3& q : endsOf(back, FeedClass::LeadIn)) {
            CHECK(q.y() >= r - 1e-3);
        }
    }
    SECTION("conventional runs it the other way too") {
        p.direction = CutDirection::Conventional;
        CHECK_THAT(cutStart(openContour(line, 0.0, -4.0, p, h.context())).x(),
                   WithinAbs(40.0, 1e-3));
    }
    SECTION("passes farthest first, levels, a spring pass") {
        p.passes = 2;
        p.passSpacing = 1.0;
        p.stepDown = 2.0;
        p.springPass = true;
        const auto passes = openContour(line, 0.0, -4.0, p, h.context());
        const auto upper = cutPassesAt(passes, -2.0);
        REQUIRE(upper.size() == 2);
        CHECK_THAT(upper[0].front().y(), WithinAbs(r + 1.0, 1e-3));
        CHECK_THAT(upper[1].front().y(), WithinAbs(r, 1e-3));
        CHECK(cutPassesAt(passes, -4.0).size() == 3); // the final pass twice
    }
    SECTION("compensation in control: on the line, G41 for climb on its left") {
        p.compensation = CompensationMode::Control;
        const auto ctrl = openContour(line, 0.0, -4.0, p, h.context());
        CHECK(ctrl.compensation == toolpath::Compensation::Left);
        const auto ctrlCuts = cutPassesAt(ctrl, -4.0);
        REQUIRE_FALSE(ctrlCuts.empty());
        for (const Vec2& q : ctrlCuts.front()) {
            CHECK_THAT(q.y(), WithinAbs(0.0, 1e-3));
        }
    }
    SECTION("tabs hold closed outlines only") {
        p.tabs.enabled = true;
        p.tabs.count = 2;
        p.tabs.width = 4.0;
        p.tabs.height = 1.0;
        const auto tabs = openContour(line, 0.0, -4.0, p, h.context());
        REQUIRE(tabs.warnings.size() == 1);
        CHECK(tabs.warnings.front().find("open contour") != std::string::npos);
    }
    SECTION("a closed path is refused") {
        const OpenContour closed{geom2d::Polyline::rectangle({0, 0}, {10, 10}), true, false};
        CHECK_THROWS(openContour(closed, 0.0, -4.0, p, h.context()));
    }
}

TEST_CASE("open contour: a run of edges, round its outside corner", "[strategies][contour][open]") {
    Harness h(tooling::makeFlatEndMill(1, 6, 20, 60));
    const double r = 3.0;
    // Along the bottom and up the right side of a block whose corner is at (30, 0), the tool
    // on the outside (the right of the run, looking along it).
    const OpenContour run{geom2d::Polyline::fromPoints({{0, 0}, {30, 0}, {30, 20}}, false), false,
                          false};
    ContourParams p;
    const auto tp = openContour(run, 0.0, -2.0, p, h.context());
    CHECK(tp.warnings.empty());
    for (const Vec3& q : feedPoints(tp)) {
        CHECK(geom2d::closestPoint(run.path, q.head<2>()).distance >= r - 2e-3);
    }
    // From one end to the other: from beside (30, 20) to beside (0, 0), climb on the right.
    const auto cuts = cutPassesAt(tp, -2.0);
    REQUIRE(cuts.size() == 1);
    CHECK((cuts.front().front() - Vec2(30.0 + r, 20.0)).norm() < 1e-3);
    CHECK((cuts.front().back() - Vec2(0.0, -r)).norm() < 1e-3);
    bool rounded = false; // past the corner, at the tool's radius from it
    for (const Vec2& q : cuts.front()) {
        rounded |= q.x() > 30.0 + 1e-3 && q.y() < -1e-3 &&
                   std::abs((q - Vec2(30.0, 0.0)).norm() - r) < 1e-3;
    }
    CHECK(rounded);
}

TEST_CASE("open contour: runs past its ends by its extensions (#117)",
          "[strategies][contour][open]") {
    Harness h(tooling::makeFlatEndMill(1, 10, 25, 70));
    const double r = 5.0;
    OpenContour line{geom2d::Polyline::fromPoints({{0, 0}, {40, 0}}, false), true, false};
    line.extendStart = 3.0;
    line.extendEnd = 7.0;
    ContourParams p;
    p.verticalLeadIn = 0.0;
    p.verticalLeadOut = 0.0;
    p.leadRadius = 0.0;
    const auto cutX = [&](const toolpath::Toolpath& tp) {
        const auto cuts = cutPassesAt(tp, -4.0);
        REQUIRE(cuts.size() == 1);
        return std::pair{cuts.front().front().x(), cuts.front().back().x()};
    };
    // Climb on its left: along +X, so it starts 3 mm before x = 0 and stops 7 mm past x = 40.
    const auto [from, to] = cutX(openContour(line, 0.0, -4.0, p, h.context()));
    CHECK_THAT(from, WithinAbs(-3.0, 1e-3));
    CHECK_THAT(to, WithinAbs(47.0, 1e-3));
    const auto linePasses = cutPassesAt(openContour(line, 0.0, -4.0, p, h.context()), -4.0);
    for (const Vec2& q : linePasses.front()) {
        CHECK_THAT(q.y(), WithinAbs(r, 1e-3)); // along the tangent: on the same line
    }
    SECTION("the start is where the tool starts, whichever end that is") {
        p.direction = CutDirection::Conventional; // from x = 40 back to x = 0
        const auto [back, off] = cutX(openContour(line, 0.0, -4.0, p, h.context()));
        CHECK_THAT(back, WithinAbs(43.0, 1e-3));
        CHECK_THAT(off, WithinAbs(-7.0, 1e-3));
    }
    SECTION("the preview runs the same way, as far") {
        const auto preview = openContourPreview(line, p, r, 1e-3);
        REQUIRE(preview.size() == 1);
        CHECK((preview.front().vertices().front().p - Vec2(-3.0, r)).norm() < 1e-3);
        CHECK((preview.front().vertices().back().p - Vec2(47.0, r)).norm() < 1e-3);
        line.left = false; // the other side: from the other end, on the right
        const auto right = openContourPreview(line, p, r, 1e-3);
        REQUIRE(right.size() == 1);
        CHECK((right.front().vertices().front().p - Vec2(43.0, -r)).norm() < 1e-3);
    }
    SECTION("an arc's end runs on along its tangent") {
        // A quarter circle from (10, 0) round to (0, 10) about the origin, counter-clockwise.
        OpenContour arc{
            geom2d::Polyline({{{10, 0}, geom2d::bulgeFromSweep(kPi / 2)}, {{0, 10}, 0}}, false),
            true, false};
        arc.extendEnd = 5.0;
        const geom2d::Polyline path = extendedPath(arc, CutDirection::Climb);
        CHECK((path.vertices().back().p - Vec2(-5.0, 10.0)).norm() < 1e-9);
        CHECK((path.vertices().front().p - Vec2(10.0, 0.0)).norm() < 1e-9);
    }
}

TEST_CASE("open contour: in line and reaching across the gap, cut as one (#151)",
          "[strategies][contour][open]") {
    Harness h(tooling::makeFlatEndMill(1, 10, 25, 70));
    const double r = 5.0;
    // Two edges on y = 0 either side of a 10 mm slot, the tool on their left (+Y): climb runs
    // them along +X.
    OpenContour a{geom2d::Polyline::fromPoints({{0, 0}, {20, 0}}, false), true, false};
    OpenContour b{geom2d::Polyline::fromPoints({{30, 0}, {50, 0}}, false), true, false};
    a.extendStart = 2.0;
    b.extendEnd = 4.0;
    ContourParams p;
    p.stepDown = 10.0;
    p.verticalLeadIn = 0.0;
    p.verticalLeadOut = 0.0;
    const auto leadIns = [](const toolpath::Toolpath& tp) {
        int n = 0;
        for (std::size_t i = 0; i + 1 < tp.moves.size(); ++i) {
            n += tp.moves[i].feedClass == FeedClass::LeadIn &&
                 tp.moves[i + 1].feedClass == FeedClass::Cut;
        }
        return n;
    };
    const auto cutsOf = [&](const std::vector<OpenContour>& open) {
        std::vector<toolpath::Toolpath> out;
        for (const auto& joined :
             joinInLine(open, std::vector<double>(open.size(), 0.0), p.direction, 1e-3)) {
            out.push_back(openContour(joined.contour, 0.0, -4.0, p, h.context()));
        }
        return out;
    };
    SECTION("bridged: one lead-in, one cut across the gap, one lead-out") {
        a.extendEnd = 10.0;
        const auto joined = joinInLine({a, b}, {0.0, 0.0}, p.direction, 1e-3);
        REQUIRE(joined.size() == 1);
        CHECK(joined.front().members == std::vector<std::size_t>{0, 1});
        const auto tp = openContour(joined.front().contour, 0.0, -4.0, p, h.context());
        CHECK(tp.warnings.empty());
        CHECK(leadIns(tp) == 1);
        const auto cuts = cutPassesAt(tp, -4.0);
        REQUIRE(cuts.size() == 1);
        // From before the first's start by its extension to past the second's end by its own.
        CHECK((cuts.front().front() - Vec2(-2.0, r)).norm() < 1e-3);
        CHECK((cuts.front().back() - Vec2(54.0, r)).norm() < 1e-3);
        for (const Vec2& q : cuts.front()) {
            CHECK_THAT(q.y(), WithinAbs(r, 1e-3));
        }
        SECTION("the extension may come from the second, or overlap it") {
            a.extendEnd = 0.0;
            b.extendStart = 12.0;
            CHECK(joinInLine({a, b}, {0.0, 0.0}, p.direction, 1e-3).size() == 1);
        }
        SECTION("given the other way round, or the second drawn backwards: the same") {
            OpenContour back{geom2d::Polyline::fromPoints({{50, 0}, {30, 0}}, false), false, false};
            back.extendStart = 4.0; // where the tool starts along it: x = 30 here, unused
            const auto two = joinInLine({back, a}, {0.0, 0.0}, p.direction, 1e-3);
            REQUIRE(two.size() == 1);
            CHECK(two.front().members == std::vector<std::size_t>{1, 0});
            const auto cut =
                cutPassesAt(openContour(two.front().contour, 0.0, -4.0, p, h.context()), -4.0);
            REQUIRE(cut.size() == 1);
            CHECK((cut.front().front() - Vec2(-2.0, r)).norm() < 1e-3);
            CHECK((cut.front().back() - Vec2(50.0, r)).norm() < 1e-3);
        }
        SECTION("conventional: the other way along, from the second") {
            p.direction = CutDirection::Conventional;
            // Each runs along -X: b stops at x = 30 and reaches across, a stops at x = 0.
            b.extendStart = 0.0;
            b.extendEnd = 10.0;
            a.extendStart = 0.0;
            a.extendEnd = 3.0;
            const auto con = joinInLine({a, b}, {0.0, 0.0}, p.direction, 1e-3);
            REQUIRE(con.size() == 1);
            CHECK(con.front().members == std::vector<std::size_t>{1, 0});
            const auto cut =
                cutPassesAt(openContour(con.front().contour, 0.0, -4.0, p, h.context()), -4.0);
            REQUIRE(cut.size() == 1);
            CHECK((cut.front().front() - Vec2(50.0, r)).norm() < 1e-3);
            CHECK((cut.front().back() - Vec2(-3.0, r)).norm() < 1e-3);
        }
        SECTION("the preview shows the joined run") {
            const auto preview = openContourPreview(joined.front().contour, p, r, 1e-3);
            REQUIRE(preview.size() == 1);
            CHECK((preview.front().vertices().front().p - Vec2(-2.0, r)).norm() < 1e-3);
            CHECK((preview.front().vertices().back().p - Vec2(54.0, r)).norm() < 1e-3);
        }
        SECTION("joins chain: A reaches B, B reaches C") {
            OpenContour c{geom2d::Polyline::fromPoints({{60, 0}, {70, 0}}, false), true, false};
            b.extendEnd = 10.0;
            const auto three = joinInLine({c, a, b}, {0.0, 0.0, 0.0}, p.direction, 1e-3);
            REQUIRE(three.size() == 1);
            CHECK(three.front().members == std::vector<std::size_t>{1, 2, 0});
            const auto tp3 = openContour(three.front().contour, 0.0, -4.0, p, h.context());
            CHECK(leadIns(tp3) == 1);
            REQUIRE(cutPassesAt(tp3, -4.0).size() == 1);
        }
    }
    SECTION("an extension shorter than the gap: two cuts, as before") {
        a.extendEnd = 6.0;
        const auto cuts = cutsOf({a, b});
        REQUIRE(cuts.size() == 2);
        for (const auto& tp : cuts) {
            CHECK(leadIns(tp) == 1);
        }
    }
    SECTION("parallel but off the line: not joined") {
        a.extendEnd = 10.0;
        b.path = geom2d::Polyline::fromPoints({{30, 3}, {50, 3}}, false);
        CHECK(joinInLine({a, b}, {0.0, 0.0}, p.direction, 1e-3).size() == 2);
        b.path = geom2d::Polyline::fromPoints({{30, 0}, {50, 0.5}}, false); // at an angle
        CHECK(joinInLine({a, b}, {0.0, 0.0}, p.direction, 1e-3).size() == 2);
    }
    SECTION("on opposite sides: not joined") {
        a.extendEnd = 10.0;
        b.left = false;
        CHECK(joinInLine({a, b}, {0.0, 0.0}, p.direction, 1e-3).size() == 2);
        b.left = true;
        b.path = geom2d::Polyline::fromPoints({{50, 0}, {30, 0}}, false); // running towards a
        CHECK(joinInLine({a, b}, {0.0, 0.0}, p.direction, 1e-3).size() == 2);
    }
    SECTION("at another height: not joined") {
        a.extendEnd = 10.0;
        CHECK(joinInLine({a, b}, {0.0, -1.0}, p.direction, 1e-3).size() == 2);
    }
}

TEST_CASE("contour: a top at or below the floor cuts one level at the floor (#117)",
          "[strategies][contour]") {
    Harness h(tooling::makeFlatEndMill(1, 10, 25, 70));
    const geom2d::Regions square{{geom2d::Polyline::rectangle({0, 0}, {40, 30}), {}}};
    ContourParams p;
    p.stepDown = 1.0;
    for (const double top : {-4.0, -6.0}) {
        CAPTURE(top);
        const auto closed = contour(square, top, -4.0, p, h.context());
        CHECK(closed.warnings.empty());
        CHECK(cutPassesAt(closed, -4.0).size() == 1);
        for (const Vec3& q : feedPoints(closed)) {
            CHECK(q.z() >= -4.0 - 1e-9); // never below the floor
        }
        const OpenContour line{geom2d::Polyline::fromPoints({{0, 0}, {40, 0}}, false), true, false};
        const auto open = openContour(line, top, -4.0, p, h.context());
        CHECK(open.warnings.empty());
        CHECK(cutPassesAt(open, -4.0).size() == 1);
    }
    SECTION("stock to leave and the bottom offset move that level") {
        p.stockToLeaveZ = 0.5;
        p.bottomOffset = 0.2;
        CHECK(cutPassesAt(contour(square, -4.0, -4.0, p, h.context()), -3.7).size() == 1);
    }
}

TEST_CASE("contour: the preview runs as the cut does", "[strategies][contour]") {
    const geom2d::Regions square{{geom2d::Polyline::rectangle({0, 0}, {40, 30}), {}}};
    ContourParams p;
    p.side = ContourSide::Outside;
    const auto outside = contourPreview(square, p, 5.0, 1e-3);
    REQUIRE(outside.size() == 1);
    // Climb outside: clockwise (the material on the right), 5 mm out.
    CHECK(outside.front().signedArea() < 0.0);
    CHECK(outside.front().bounds().max.x() > 44.99);
    p.side = ContourSide::Inside;
    const auto inside = contourPreview(square, p, 5.0, 1e-3);
    REQUIRE(inside.size() == 1);
    CHECK(inside.front().signedArea() > 0.0);
    CHECK(inside.front().bounds().max.x() < 35.01);
    p.direction = CutDirection::Conventional;
    CHECK(contourPreview(square, p, 5.0, 1e-3).front().signedArea() < 0.0);
}

TEST_CASE("contour tabs: evenly spaced, off corners and the start", "[strategies][contour][tabs]") {
    ContourTabs tabs;
    tabs.enabled = true;
    tabs.count = 4;
    // A circle has no corners: the tabs sit exactly a quarter of the way round from each other,
    // the first half a spacing from the start.
    const geom2d::Polyline circle = geom2d::Polyline::circle({0.0, 0.0}, 20.0);
    const double circumference = circle.length();
    const auto even = tabCentres(circle, tabs, 4.0, 5.0);
    REQUIRE(even.size() == 4);
    for (std::size_t k = 0; k < even.size(); ++k) {
        CHECK_THAT(even[k], WithinAbs((k + 0.5) * circumference / 4.0, 1e-9));
    }

    // A 100 x 40 rectangle starting at a corner: corners at 0, 100, 140, 240 and 280 along it.
    const geom2d::Polyline box = geom2d::Polyline::rectangle({0.0, 0.0}, {100.0, 40.0});
    const double halfSpan = 6.0;
    const auto centres = tabCentres(box, tabs, halfSpan, 2.0);
    REQUIRE(centres.size() == 4);
    const double pitch = box.length() / 4.0;
    for (std::size_t k = 0; k < centres.size(); ++k) {
        INFO("tab " << k << " at " << centres[k]);
        CHECK(std::abs(centres[k] - (k + 0.5) * pitch) <= 0.4 * pitch + 1e-9);
        for (const double corner : {0.0, 100.0, 140.0, 240.0, 280.0}) {
            CHECK(std::abs(centres[k] - corner) >= halfSpan);
        }
    }
    CHECK_THAT(centres[0], WithinAbs(35.0, 1e-9)); // already clear of the corners: not moved
    CHECK(centres[1] >= 106.0);                    // moved off the corner at 100
    CHECK(centres[1] < 107.0);                     // but no farther than it needs

    // By spacing: the length shared out evenly, about one tab per spacing, at least one.
    tabs.spacing = 60.0;
    CHECK(tabCentres(box, tabs, halfSpan, 2.0).size() == 5); // 280 / 60 = 4.7
    tabs.spacing = 1000.0;
    CHECK(tabCentres(box, tabs, halfSpan, 2.0).size() == 1);
    tabs.enabled = false;
    CHECK(tabCentres(box, tabs, halfSpan, 2.0).empty());
}

namespace {

struct TabRun {
    Vec2 centre = Vec2::Zero();
    Vec2 along = Vec2::UnitX(); ///< Unit direction of travel over the tab.
    double length = 0.0;
};

/// The stretches the tool travels at height `top` (over the tabs), in order.
std::vector<TabRun> runsAt(const toolpath::Toolpath& tp, double top) {
    std::vector<TabRun> runs;
    Vec3 pos = tp.start;
    bool inRun = false;
    Vec2 from = Vec2::Zero();
    for (const auto& m : tp.moves) {
        const bool level = m.kind != MoveKind::Rapid && std::abs(m.end.z() - top) < 1e-9 &&
                           std::abs(pos.z() - top) < 1e-9;
        if (level && !inRun) {
            inRun = true;
            from = pos.head<2>();
            runs.push_back({});
        }
        if (level) {
            runs.back().length += (m.end.head<2>() - pos.head<2>()).norm();
        } else if (inRun) {
            inRun = false;
            const Vec2 to = pos.head<2>();
            runs.back().centre = 0.5 * (from + to);
            runs.back().along = (to - from).normalized();
        }
        pos = m.end;
    }
    return runs;
}

/// Checks that no feed move below the tabs' top cuts into a tab: a tab is `width` long along the
/// path at its narrowest, stands `height` on `floorZ` (square or a triangle) and fills the slot.
void checkTabsUncut(const toolpath::Toolpath& tp, const std::vector<TabRun>& runs, double r,
                    double width, double floorZ, double height, bool triangle) {
    const double top = floorZ + height;
    const auto tabHeight = [&](double u) { // height of the tab's top at u along it
        if (std::abs(u) >= 0.5 * width) {
            return -1e300;
        }
        return triangle ? floorZ + height * (1.0 - std::abs(u) / (0.5 * width)) : top;
    };
    Vec3 pos = tp.start;
    for (const auto& m : tp.moves) {
        if (m.kind != MoveKind::Rapid) {
            auto pts = m.isArc() ? toolpath::sampleArc(pos, m, 0.002) : std::vector<Vec3>{pos};
            if (!m.isArc()) {
                const int n = std::max(1, static_cast<int>(std::ceil((m.end - pos).norm() / 0.5)));
                for (int k = 1; k <= n; ++k) {
                    pts.push_back(pos + (m.end - pos) * (static_cast<double>(k) / n));
                }
            }
            for (const Vec3& q : pts) {
                if (q.z() >= top - 1e-9) {
                    continue;
                }
                for (const TabRun& run : runs) {
                    const Vec2 rel = q.head<2>() - run.centre;
                    const double u = rel.dot(run.along);
                    const double lateral =
                        std::abs(rel.x() * run.along.y() - rel.y() * run.along.x());
                    if (lateral > r) {
                        continue; // the tool stays out of the tab's slot
                    }
                    // The highest the tab stands under the tool's flat bottom.
                    const double lo = u - r + 1e-6;
                    const double hi = u + r - 1e-6;
                    const double highest = lo <= 0.0 && hi >= 0.0
                                               ? tabHeight(0.0)
                                               : tabHeight(std::abs(lo) < std::abs(hi) ? lo : hi);
                    INFO("tool at " << q.transpose() << ", tab at " << run.centre.transpose());
                    CHECK(q.z() >= highest - 1e-6);
                }
            }
        }
        pos = m.end;
    }
}

} // namespace

TEST_CASE("contour tabs: wide ones do not leave out a wall cut in open runs",
          "[strategies][contour][tabs]") {
    // Another wall 6 mm off the right side: the tool does not fit there, so the outline is cut in
    // an open run, which has no tabs. These would cover the whole outline.
    Harness h(tooling::makeFlatEndMill(1, 10, 25, 70));
    const geom2d::Regions part{rect(0, 0, 50, 30)};
    ContourParams p;
    p.walls = {part.front().outer, geom2d::Polyline({{{56, -20}, 0.0}, {{56, 50}, 0.0}}, false)};
    const auto without = contour(part, 0.0, -10.0, p, h.context());
    p.tabs.enabled = true;
    p.tabs.count = 3;
    p.tabs.width = 150.0;
    p.tabs.height = 3.0;
    const auto with = contour(part, 0.0, -10.0, p, h.context());
    REQUIRE_FALSE(cutPassesAt(without, -10.0).empty());
    CHECK(with.moves == without.moves);
}

TEST_CASE("contour tabs: a pass cut in open runs off another wall leaves them too",
          "[strategies][contour][tabs]") {
    Harness h(tooling::makeFlatEndMill(1, 10, 25, 70));
    const double r = 5.0;
    const geom2d::Regions part{rect(0, 0, 50, 30)};
    ContourParams p;
    p.stepDown = 4.0;
    p.tabs.enabled = true;
    p.tabs.count = 4;
    p.tabs.width = 4.0;
    p.tabs.height = 3.0;
    for (const TabShape shape : {TabShape::Square, TabShape::Triangle}) {
        for (const CompensationMode mode : {CompensationMode::Computer, CompensationMode::Wear}) {
            p.tabs.shape = shape;
            p.compensation = mode;
            p.leadLength = mode == CompensationMode::Wear ? 2.0 : 0.0;
            p.walls.clear();
            p.passes = 1;
            p.springPass = false;
            const auto tabs = runsAt(contour(part, 0.0, -10.0, p, h.context()), -7.0);
            REQUIRE(tabs.size() == 4);
            // Another wall 12 mm off the right side: room for the last pass and not for the one
            // 4 mm farther out. Its length and place move the ends of the open run along the
            // outline, onto and beside the tabs.
            p.passes = 2;
            p.passSpacing = 4.0;
            p.springPass = true;
            for (double y = -12.0; y <= 42.0; y += 2.0) {
                INFO("wall at " << y << (shape == TabShape::Square ? ", square" : ", triangle"));
                p.walls = {part.front().outer,
                           geom2d::Polyline({{{62, y}, 0.0}, {{62, y + 1.0}, 0.0}}, false)};
                const auto tp = contour(part, 0.0, -10.0, p, h.context());
                checkTabsUncut(tp, tabs, r, 4.0, -10.0, 3.0, shape == TabShape::Triangle);
                CHECK(std::none_of(tp.warnings.begin(), tp.warnings.end(), [](const auto& w) {
                    return w.find("holding tabs") != std::string::npos;
                }));
                // The outer pass still goes to the floor between the tabs.
                CHECK(std::any_of(tp.moves.begin(), tp.moves.end(), [](const auto& m) {
                    return m.feedClass == FeedClass::Cut && m.end.x() < -8.9 && m.end.z() < -9.999;
                }));
                for (const auto& m : tp.moves) {
                    if (m.kind != MoveKind::Rapid && m.feedClass == FeedClass::Cut) {
                        CHECK(m.feedRate == h.feeds.cut);
                    }
                }
            }
        }
    }
}

TEST_CASE("contour tabs: the tool goes over them on the lowest levels",
          "[strategies][contour][tabs]") {
    Harness h(tooling::makeFlatEndMill(1, 10, 25, 70));
    const double r = 5.0;
    const geom2d::Regions part{rect(0, 0, 50, 30)};
    ContourParams p;
    p.stepDown = 4.0; // levels -3.33, -6.67 and -10
    // The moves over the tabs counted alone (with vertical leads: "contour: vertical leads").
    p.verticalLeadIn = 0.0;
    p.verticalLeadOut = 0.0;
    p.tabs.enabled = true;
    p.tabs.count = 3;
    p.tabs.width = 4.0;
    p.tabs.height = 3.0; // top at -7: only the last level goes over them

    SECTION("square") {
        const auto tp = contour(part, 0.0, -10.0, p, h.context());
        CHECK(tp.warnings.empty());
        const auto runs = runsAt(tp, -7.0);
        REQUIRE(runs.size() == 3);
        for (const TabRun& run : runs) {
            // Lifted over the width plus the tool diameter, on a straight side clear of corners.
            CHECK_THAT(run.length, WithinAbs(4.0 + 2.0 * r, 1e-6));
            CHECK((run.centre.x() < -r + 1e-6 || run.centre.x() > 50.0 + r - 1e-6 ||
                   run.centre.y() < -r + 1e-6 || run.centre.y() > 30.0 + r - 1e-6));
        }
        // Straight up and straight down, at the cut feed: a tab never changes a feed.
        int ups = 0;
        Vec3 pos = tp.start;
        for (const auto& m : tp.moves) {
            const bool vertical = (m.end.head<2>() - pos.head<2>()).norm() < 1e-9;
            if (m.kind == MoveKind::Linear && vertical && pos.z() < -9.999 &&
                std::abs(m.end.z() + 7.0) < 1e-9) {
                ++ups;
            }
            if (m.kind != MoveKind::Rapid && std::abs(m.end.z() + 7.0) < 1e-9) {
                CHECK(m.feedClass == FeedClass::Cut);
                CHECK(m.feedRate == h.feeds.cut);
            }
            pos = m.end;
        }
        CHECK(ups == 3);
        // The levels above the tabs' top are whole loops at their height.
        for (const auto& m : tp.moves) {
            CHECK_FALSE((m.kind != MoveKind::Rapid && m.end.z() > -7.0 + 1e-9 &&
                         m.end.z() < -20.0 / 3.0 - 1e-6));
        }
        checkTabsUncut(tp, runs, r, 4.0, -10.0, 3.0, false);
        // Without tabs the same contour has no lifts.
        p.tabs.enabled = false;
        CHECK(runsAt(contour(part, 0.0, -10.0, p, h.context()), -7.0).empty());
    }
    SECTION("triangular") {
        p.tabs.shape = TabShape::Triangle;
        const auto tp = contour(part, 0.0, -10.0, p, h.context());
        const auto runs = runsAt(tp, -7.0);
        REQUIRE(runs.size() == 3);
        int ramps = 0;
        Vec3 pos = tp.start;
        for (const auto& m : tp.moves) {
            const double run = (m.end.head<2>() - pos.head<2>()).norm();
            const double rise = std::abs(m.end.z() - pos.z());
            if (m.kind != MoveKind::Rapid && pos.z() < -6.999 && m.end.z() < -6.999 &&
                rise > 1e-9) {
                REQUIRE(run > 1e-9); // no straight steps
                CHECK_THAT(rise / run,
                           WithinAbs(3.0 / 2.0, 1e-6)); // the height over half the width
                CHECK(m.feedRate == h.feeds.cut);
                ++ramps;
            }
            pos = m.end;
        }
        CHECK(ramps == 6);
        for (const TabRun& run : runs) {
            CHECK_THAT(run.length, WithinAbs(2.0 * r, 1e-6)); // flat over the tool's width
        }
        checkTabsUncut(tp, runs, r, 4.0, -10.0, 3.0, true);
    }
    SECTION("every radial pass and the spring pass leave the same tabs") {
        p.passes = 2;
        p.passSpacing = 2.0;
        p.springPass = true;
        const auto tp = contour(part, 0.0, -10.0, p, h.context());
        const auto runs = runsAt(tp, -7.0);
        REQUIRE(runs.size() == 9); // 3 tabs on the outer pass, the final pass and its repeat
        for (std::size_t k = 0; k < 3; ++k) {
            const Vec2 offset = runs[k + 3].centre - runs[k].centre;
            CHECK_THAT(offset.norm(), WithinAbs(2.0, 1e-3));                // straight across
            CHECK(std::abs(offset.dot(runs[k].along)) < 1e-3);              // not along
            CHECK((runs[k + 6].centre - runs[k + 3].centre).norm() < 1e-9); // the spring pass
        }
        checkTabsUncut(tp, {runs.begin() + 3, runs.begin() + 6}, r, 4.0, -10.0, 3.0, false);
    }
    SECTION("inside, with compensation in control") {
        p.side = ContourSide::Inside;
        p.compensation = CompensationMode::Control;
        const geom2d::Regions pocketShape{rect(0, 0, 80, 60)};
        const auto tp = contour(pocketShape, 0.0, -10.0, p, h.context());
        const auto runs = runsAt(tp, -7.0);
        REQUIRE(runs.size() == 3);
        for (const TabRun& run : runs) {
            CHECK_THAT(run.length, WithinAbs(4.0 + 2.0 * r, 1e-6)); // along the programmed wall
        }
    }
}

TEST_CASE("contour tabs: parameters", "[strategies][contour][tabs][params]") {
    const StrategyInfo* info = findStrategy("contour2d");
    REQUIRE(info != nullptr);
    const auto applies = [&](const char* key, const Json& values) {
        const ParamDef* def = info->find(key);
        REQUIRE(def != nullptr);
        return info->applies(*def, values);
    };
    // The tab settings show only with tabs on; the count or the spacing, as placed.
    for (const char* key :
         {"tab_placement", "tab_count", "tab_spacing", "tab_width", "tab_height", "tab_shape"}) {
        INFO(key);
        CHECK_FALSE(applies(key, Json::object()));
        CHECK_FALSE(applies(key, Json{{"tabs", false}, {"tab_placement", "spacing"}}));
    }
    CHECK(applies("tabs", Json::object()));
    CHECK(applies("tab_count", Json{{"tabs", true}}));
    CHECK_FALSE(applies("tab_spacing", Json{{"tabs", true}}));
    CHECK(applies("tab_spacing", Json{{"tabs", true}, {"tab_placement", "spacing"}}));
    CHECK_FALSE(applies("tab_count", Json{{"tabs", true}, {"tab_placement", "spacing"}}));
    CHECK(applies("tab_shape", Json{{"tabs", true}}));

    const tooling::Tool tool = tooling::makeFlatEndMill(1, 10, 25, 70);
    tooling::CuttingPreset preset;
    preset.axialDepth = 3.0;
    CHECK_FALSE(contourParams(Json::object(), tool, &preset).tabs.enabled);
    const ContourParams on = contourParams(
        Json{{"tabs", true}, {"tab_width", 6.0}, {"tab_height", 1.5}, {"tab_shape", "triangle"}},
        tool, &preset);
    CHECK(on.tabs.enabled);
    CHECK(on.tabs.count == 4); // the ParamDef's default
    CHECK(on.tabs.spacing == 0.0);
    CHECK(on.tabs.width == 6.0);
    CHECK(on.tabs.height == 1.5);
    CHECK(on.tabs.shape == TabShape::Triangle);
    const ContourParams spaced =
        contourParams(Json{{"tabs", true}, {"tab_placement", "spacing"}}, tool, &preset);
    CHECK(spaced.tabs.spacing == 100.0);
    CHECK(spaced.tabs.count == 0);
}

TEST_CASE("drilling: ordering, cycles and depths", "[strategies][drill]") {
    Harness h(tooling::makeDrill(1, 8.0, degToRad(118.0), 60.0, 100.0));
    std::vector<HoleTarget> holes{{{50, 0}, 0.0, 10.0, false},
                                  {{10, 0}, 0.0, 10.0, true},
                                  {{30, 0}, 0.0, 40.0, false},
                                  {{30, 30}, 5.0, 6.0, false}};
    DrillParams through;
    through.depthMode = DepthMode::FullDiameter;
    through.breakthrough = 1.0;
    auto tp = drill(holes, through, h.context());
    // Every hole gets the cycle asked for, a drill unless told otherwise, also deeper than 3 D.
    CHECK(std::all_of(tp.cycles.begin(), tp.cycles.end(), [](const toolpath::DrillCycle& c) {
        return c.type == toolpath::CycleType::Drill;
    }));
    // The golden toolpath, which the posts' tests use, has a pecked hole among the drilled.
    DrillParams pecking = through;
    pecking.cycle = toolpath::CycleType::Peck;
    const auto pecked = drill(holes, pecking, h.context());
    REQUIRE(pecked.cycles.size() == tp.cycles.size());
    for (std::size_t k = 0; k < tp.cycles.size(); ++k) {
        CHECK(pecked.cycles[k].type == toolpath::CycleType::Peck);
        if (tp.cycles[k].bottomZ < -40.0) {
            tp.cycles[k] = pecked.cycles[k];
        }
    }
    const double tip = 4.0 / std::tan(degToRad(59.0));

    std::vector<Vec2> visited;
    for (const auto& m : tp.moves) {
        if (m.kind == MoveKind::Cycle) {
            visited.push_back(m.end.head<2>());
        }
    }
    REQUIRE(visited.size() == 4);
    CHECK(visited[0] == Vec2(10, 0)); // nearest to the WCS origin first

    auto cycleAt = [&](const Vec2& xy) {
        toolpath::DrillCycle found;
        for (const auto& m : tp.moves) {
            if (m.kind == MoveKind::Cycle && m.end.head<2>() == xy) {
                found = tp.cycles.at(static_cast<std::size_t>(m.cycle));
            }
        }
        return found;
    };
    CHECK_THAT(cycleAt({50, 0}).bottomZ, WithinAbs(-10.0 - tip, 1e-9));
    CHECK_THAT(cycleAt({10, 0}).bottomZ,
               WithinAbs(-10.0 - tip - 1.0, 1e-9)); // through: breakthrough
    CHECK(cycleAt({30, 0}).type == toolpath::CycleType::Peck);
    CHECK_THAT(cycleAt({30, 0}).peck, WithinAbs(8.0, 1e-12));
    CHECK(cycleAt({50, 0}).type == toolpath::CycleType::Drill);
    CHECK_THAT(cycleAt({30, 30}).retractZ, WithinAbs(7.0, 1e-12));
    // From hole to hole at the retract height.
    CHECK(std::any_of(tp.moves.begin(), tp.moves.end(), [&](const toolpath::Move& m) {
        return m.kind == MoveKind::Rapid && m.end.z() == h.heights.retract &&
               m.end.head<2>() != Vec2(30, 30);
    }));
    checkGolden("drill_mixed", tp);

    DrillParams tipMode; // the default depth: the tip at the hole's bottom
    tipMode.cycle = toolpath::CycleType::ChipBreak;
    const auto tp2 = drill({holes[0]}, tipMode, h.context());
    CHECK_THAT(tp2.cycles.at(0).bottomZ, WithinAbs(-10.0, 1e-9));
    CHECK(tp2.cycles.at(0).type == toolpath::CycleType::ChipBreak);

    Harness tap(tooling::makeDefaultTool(tooling::ToolType::Tap, 2, 10.0)); // pitch 1.5
    DrillParams tapping;
    tapping.cycle = toolpath::CycleType::Tap;
    const auto tapped = drill({holes[0]}, tapping, tap.context());
    CHECK(tapped.cycles.at(0).type == toolpath::CycleType::Tap);
    CHECK_THAT(tapped.cycles.at(0).feedRate, WithinRel(1.5 * tap.feeds.spindle, 1e-12));

    CHECK(drill({}, DrillParams{}, h.context()).warnings.size() == 1);
}

TEST_CASE("drilling: each cycle's options, read only where they apply", "[strategies][drill]") {
    const StrategyInfo& info = *findStrategy("drill");
    const auto applies = [&](const char* key, const Json& values) {
        const ParamDef* def = info.find(key);
        REQUIRE(def != nullptr);
        return info.applies(*def, values);
    };
    CHECK(applies("peck_reduction", Json{{"cycle", "peck"}}));
    CHECK_FALSE(applies("peck_reduction", Json{{"cycle", "drill"}}));
    CHECK_FALSE(applies("min_peck", Json{{"cycle", "peck"}}));
    CHECK(applies("min_peck", Json{{"cycle", "peck"}, {"peck_reduction", 1.0}}));
    CHECK_FALSE(applies("min_peck", Json{{"cycle", "drill"}, {"peck_reduction", 1.0}}));
    CHECK(applies("cumulative_depth", Json{{"cycle", "chip_break"}}));
    CHECK_FALSE(applies("cumulative_depth", Json{{"cycle", "peck"}}));
    CHECK(applies("chip_break_retract", Json{{"cycle", "chip_break"}}));
    CHECK_FALSE(applies("chip_break_retract", Json{{"cycle", "peck"}}));
    for (const char* cycle : {"dwell", "peck", "chip_break"}) {
        CHECK(applies("dwell", Json{{"cycle", cycle}}));
    }
    for (const char* cycle : {"drill", "tap", "bore"}) {
        CHECK_FALSE(applies("dwell", Json{{"cycle", cycle}}));
    }

    // The defaults keep the cycles as they were.
    const DrillParams plain = drillParams(Json{{"cycle", "chip_break"}});
    CHECK(plain.peckReduction == 0.0);
    CHECK(plain.cumulativeDepth == 0.0);
    CHECK(plain.chipBreakRetract == 0.5);
    // Hidden values do not change the path.
    const DrillParams hidden = drillParams(Json{
        {"cycle", "drill"}, {"dwell", 2.0}, {"peck_reduction", 1.0}, {"cumulative_depth", 4.0}});
    CHECK(hidden.dwell == 0.0);
    CHECK(hidden.peckReduction == 0.0);
    CHECK(hidden.cumulativeDepth == 0.0);

    Harness h(tooling::makeDrill(1, 8.0, degToRad(118.0), 60.0, 100.0));
    const std::vector<HoleTarget> hole{{{0, 0}, 0.0, 30.0, false}};
    const auto cycleOf = [&](const Json& values) {
        return drill(hole, drillParams(values), h.context()).cycles.at(0);
    };
    const toolpath::DrillCycle chip = cycleOf(Json{{"cycle", "chip_break"},
                                                   {"peck_depth", 5.0},
                                                   {"peck_reduction", 1.0},
                                                   {"cumulative_depth", 12.0},
                                                   {"chip_break_retract", 0.8},
                                                   {"dwell", 0.5}});
    CHECK(chip.type == toolpath::CycleType::ChipBreak);
    CHECK(chip.peck == 5.0);
    CHECK(chip.peckReduction == 1.0);
    CHECK(chip.minPeck == 2.0); // a quarter of the diameter while not set
    CHECK(chip.cumulativeDepth == 12.0);
    CHECK(chip.chipBreakRetract == 0.8);
    CHECK(chip.dwell == 0.5);
    // The minimum never above the first peck.
    CHECK(cycleOf(Json{{"cycle", "peck"},
                       {"peck_depth", 3.0},
                       {"peck_reduction", 1.0},
                       {"min_peck", 4.0}})
              .minPeck == 3.0);
    // A peck cycle has no chip break settings.
    const toolpath::DrillCycle peck = cycleOf(Json{{"cycle", "peck"}, {"chip_break_retract", 2.0}});
    CHECK(peck.cumulativeDepth == 0.0);
    CHECK(peck.chipBreakRetract == toolpath::kControlChipBreakRetract);
}

TEST_CASE("drilling: peck tap and the boring cycles", "[strategies][drill]") {
    const StrategyInfo& info = *findStrategy("drill");
    const auto applies = [&](const char* key, const Json& values) {
        return info.applies(*info.find(key), values);
    };
    CHECK(applies("peck_depth", Json{{"cycle", "tap_peck"}}));
    CHECK_FALSE(applies("peck_reduction", Json{{"cycle", "tap_peck"}}));
    CHECK(applies("dwell", Json{{"cycle", "bore_dwell"}}));
    CHECK(applies("dwell", Json{{"cycle", "fine_bore"}}));
    CHECK_FALSE(applies("dwell", Json{{"cycle", "bore_stop"}}));
    for (const char* key : {"shift", "shift_direction", "orient_angle"}) {
        CHECK(applies(key, Json{{"cycle", "fine_bore"}}));
        CHECK_FALSE(applies(key, Json{{"cycle", "bore"}}));
    }

    const std::vector<HoleTarget> hole{{{0, 0}, 0.0, 10.0, true}};
    Harness bar(tooling::makeDefaultTool(tooling::ToolType::BoringBar, 1, 12.0));
    const toolpath::DrillCycle fine = drill(hole,
                                            drillParams(Json{{"cycle", "fine_bore"},
                                                             {"shift", 0.15},
                                                             {"shift_direction", "y+"},
                                                             {"orient_angle", 90.0},
                                                             {"dwell", 0.2}}),
                                            bar.context())
                                          .cycles.at(0);
    CHECK(fine.type == toolpath::CycleType::FineBore);
    CHECK_THAT(fine.shift.x(), WithinAbs(0.0, 1e-12));
    CHECK_THAT(fine.shift.y(), WithinAbs(0.15, 1e-12));
    CHECK_THAT(fine.orient, WithinAbs(kPi / 2.0, 1e-12));
    CHECK(fine.dwell == 0.2);
    // A shift set on another cycle does nothing.
    const toolpath::DrillCycle plain =
        drill(hole, drillParams(Json{{"cycle", "bore_dwell"}, {"shift", 0.15}}), bar.context())
            .cycles.at(0);
    CHECK(plain.type == toolpath::CycleType::BoreDwell);
    CHECK(plain.shift == Vec2::Zero());

    // Peck tapping: a peck depth, left-hand for a left-hand tap.
    tooling::Tool tap = tooling::makeDefaultTool(tooling::ToolType::Tap, 2, 10.0);
    Harness right(tap);
    const toolpath::DrillCycle peck =
        drill(hole, drillParams(Json{{"cycle", "tap_peck"}, {"peck_depth", 3.0}}), right.context())
            .cycles.at(0);
    CHECK(peck.type == toolpath::CycleType::TapPeck);
    CHECK(peck.peck == 3.0);
    CHECK(peck.pitch > 0.0);
    tap.mill.leftHand = true;
    Harness left(tap);
    CHECK(drill(hole, drillParams(Json{{"cycle", "tap_peck"}}), left.context()).cycles.at(0).type ==
          toolpath::CycleType::TapLeftPeck);
}

TEST_CASE("parameters show only where they do something", "[strategies][params]") {
    const StrategyInfo* rough = findStrategy("zlevel_rough");
    REQUIRE(rough != nullptr);
    const auto applies = [&](const char* key, const Json& values) {
        const ParamDef* def = rough->find(key);
        REQUIRE(def != nullptr);
        return rough->applies(*def, values);
    };
    // The ramp angle matters to ramp and helix entries, the helix radius to helixes only.
    CHECK(applies("ramp_angle", Json::object())); // default entry: helix
    CHECK(applies("ramp_angle", Json{{"entry", "ramp"}}));
    CHECK_FALSE(applies("ramp_angle", Json{{"entry", "plunge"}}));
    CHECK_FALSE(applies("helix_radius", Json{{"entry", "ramp"}}));
    // Rest settings with rest machining only; smoothing tolerance with smoothing only.
    CHECK_FALSE(applies("rest_resolution", Json::object()));
    CHECK(applies("rest_resolution", Json{{"rest_machining", true}}));
    CHECK(applies("smoothing_tolerance", Json::object())); // smoothing on by default
    CHECK_FALSE(applies("smoothing_tolerance", Json{{"smoothing", false}}));
    CHECK(applies("entry", Json{{"entry", "plunge"}})); // unconditional

    // Smoothing on every strategy that does not arc by itself; geometry where it is used.
    for (const char* id : {"pocket2d", "contour2d", "chamfer2d", "zlevel_rough", "parallel3d",
                           "waterline3d", "contour3d", "flat3d", "pencil3d", "steep_shallow3d"}) {
        INFO(id);
        REQUIRE(findStrategy(id) != nullptr);
        CHECK(findStrategy(id)->find("smoothing") != nullptr);
    }
    for (const char* id : {"bore", "threadmill", "drill", "tap"}) {
        INFO(id);
        CHECK(findStrategy(id)->find("smoothing") == nullptr);
    }
    CHECK(findStrategy("facing")->geometry == GeometryUse::None);
    CHECK(findStrategy("zlevel_rough")->geometry == GeometryUse::Containment);
    CHECK(findStrategy("zlevel_rough")->find("boundary")->defaultChoice == "none");
    // 3D finishing starts with no boundary, as roughing does (#141).
    for (const char* id :
         {"parallel3d", "waterline3d", "contour3d", "flat3d", "pencil3d", "steep_shallow3d"}) {
        INFO(id);
        CHECK(findStrategy(id)->find("boundary")->defaultChoice == "none");
        CHECK_FALSE(selectsGeometry(*findStrategy(id), Json::object()));
        CHECK(selectsGeometry(*findStrategy(id), Json{{"boundary", "faces"}}));
    }
    CHECK(findStrategy("parallel3d")->find("boundary")->place == ParamPlace::Geometry);
    CHECK_FALSE(selectsGeometry(*findStrategy("zlevel_rough"), Json::object()));
    CHECK_FALSE(selectsGeometry(*findStrategy("parallel3d"), Json{{"boundary", "silhouette"}}));
    CHECK(selectsGeometry(*findStrategy("zlevel_rough"), Json{{"boundary", "contours"}}));
    CHECK(geometryUseOf(*findStrategy("zlevel_rough"), Json{{"boundary", "contours"}}) ==
          GeometryUse::Contours);
    CHECK(geometryUseOf(*findStrategy("parallel3d"), Json::object()) == GeometryUse::Containment);
    CHECK(geometryUseOf(*findStrategy("contour2d"), Json::object()) == GeometryUse::FacesOrEdges);
    CHECK(findStrategy("contour2d")->geometry == GeometryUse::FacesOrEdges);
    CHECK(findStrategy("chamfer2d")->geometry == GeometryUse::Edges);
    CHECK(findStrategy("rotary_contour")->geometry == GeometryUse::FacesOrEdges);
    CHECK(findStrategy("rotary_contour")->find("live_axes") == nullptr); // it wraps
    CHECK(findStrategy("contour3d")->geometry == GeometryUse::Containment);
    CHECK(findStrategy("contour3d")->find("rest_machining") != nullptr);
    for (const char* id : {"pencil3d", "steep_shallow3d"}) {
        INFO(id);
        CHECK(findStrategy(id)->geometry == GeometryUse::Containment);
        CHECK(findStrategy(id)->find("rest_machining") != nullptr);
    }
    // The pencil's reference tool is the operation's own until set.
    CHECK(findStrategy("pencil3d")->find("reference_diameter")->toolDefault);
    CHECK(findStrategy("drill")->geometry == GeometryUse::Holes);
    CHECK(findStrategy("chamfer2d")->find("side") == nullptr); // each outline's own
    CHECK(findStrategy("contour2d")->find("side") == nullptr);

    // Sizes are lengths, never multiples of the tool; unset, they follow the tool.
    const ParamDef* helix = findStrategy("pocket2d")->find("helix_radius");
    REQUIRE(helix != nullptr);
    CHECK(helix->kind == ParamKind::Length);
    REQUIRE(helix->toolDefault);
    CHECK_THAT(helix->toolDefault(tooling::makeFlatEndMill(1, 10.0, 20.0, 50.0)),
               WithinAbs(4.0, 1e-12));
    for (const StrategyInfo& info : ocam::strategies::strategies()) {
        for (const ParamDef& def : info.params) {
            INFO(info.id << " " << def.key);
            CHECK(def.key.find("_ratio") == std::string::npos);
        }
    }
}

// -- Vertical leads (DL-0094) ------------------------------------------------------------------

namespace {

/// One lead of a contour: its moves' start and end points, in order.
struct LeadRun {
    FeedClass feedClass = FeedClass::LeadIn;
    std::vector<std::pair<Vec3, const toolpath::Move*>> moves; ///< (start, move)
    Vec3 from() const { return moves.front().first; }
    Vec3 to() const { return moves.back().second->end; }
};

std::vector<LeadRun> leadRuns(const toolpath::Toolpath& tp) {
    std::vector<LeadRun> runs;
    Vec3 pos = tp.start;
    FeedClass last = FeedClass::Rapid;
    for (const auto& m : tp.moves) {
        const bool lead = m.feedClass == FeedClass::LeadIn || m.feedClass == FeedClass::LeadOut;
        if (lead) {
            if (runs.empty() || last != m.feedClass) {
                runs.push_back({m.feedClass, {}});
            }
            runs.back().moves.emplace_back(pos, &m);
        }
        last = m.feedClass;
        pos = m.end;
    }
    return runs;
}

} // namespace

TEST_CASE("contour: vertical leads", "[strategies][contour][leads]") {
    Harness h(tooling::makeFlatEndMill(1, 10, 25, 70));
    const double r = 5.0;
    const geom2d::Regions part{rect(0, 0, 50, 30)};
    ContourParams p;
    p.stepDown = 5.0; // levels -5 and -10

    SECTION("by default: down on to the lead-in arc from above, up off the lead-out arc") {
        const auto tp = contour(part, 0.0, -10.0, p, h.context());
        CHECK(tp.warnings.empty());
        const geom2d::ClipOptions clip{0.002};
        const auto inner = geom2d::offset(part, r - 0.01, clip);
        Vec3 pos = tp.start;
        int plunges = 0;
        for (const auto& m : tp.moves) {
            if (m.kind == MoveKind::Rapid) {
                // Never by rapid below the stock's top plus the feed height: the second level's
                // vertical lead starts where the first one's did, 5 lower.
                CHECK(m.end.z() >= 1.0 - 1e-9);
            } else {
                const auto pts =
                    m.isArc() ? toolpath::sampleArc(pos, m, 0.002) : std::vector<Vec3>{pos, m.end};
                for (const Vec3& q : pts) {
                    CHECK_FALSE(inner[0].contains(q.head<2>())); // never gouges
                }
            }
            if (m.feedClass == FeedClass::Plunge) {
                // Straight down, on to the top of the vertical lead-in: a lead radius above the
                // level, which the lead sweeps down to.
                CHECK((m.end.head<2>() - pos.head<2>()).norm() < 1e-9);
                CHECK((std::abs(m.end.z() - 0.0) < 1e-9 || std::abs(m.end.z() + 5.0) < 1e-9));
                ++plunges;
            }
            pos = m.end;
        }
        CHECK(plunges == 2);
        const auto runs = leadRuns(tp);
        REQUIRE(runs.size() == 4); // in and out on each level
        for (const LeadRun& run : runs) {
            const bool in = run.feedClass == FeedClass::LeadIn;
            for (const auto& [from, m] : run.moves) {
                CHECK(m->feedRate == h.feeds.lead);
                // The lead-in only comes down, the lead-out only goes up.
                CHECK((in ? m->end.z() <= from.z() + 1e-12 : m->end.z() >= from.z() - 1e-12));
            }
            // A vertical quarter arc of the lead radius (half the tool's diameter) and the
            // horizontal quarter arc, both at the lead feed.
            CHECK_THAT(std::abs(run.to().z() - run.from().z()), WithinAbs(5.0, 1e-9));
            const auto arcs = std::count_if(run.moves.begin(), run.moves.end(),
                                            [](const auto& mv) { return mv.second->isArc(); });
            CHECK(arcs == 1);
            // The vertical arc meets the horizontal one level (tangent): its last move into it
            // (lead-in) or first move off it (lead-out) runs nearly level, its other end
            // nearly straight up or down.
            const auto& [joinFrom, join] = in ? run.moves[run.moves.size() - 2] : run.moves[1];
            const auto& [endFrom, end] = in ? run.moves.front() : run.moves.back();
            const Vec3 jd = join->end - joinFrom;
            const Vec3 ed = end->end - endFrom;
            CHECK(std::abs(jd.z()) < 0.1 * jd.head<2>().norm());
            CHECK(ed.head<2>().norm() < 0.1 * std::abs(ed.z()));
        }
    }
    SECTION("0 turns each off") {
        p.verticalLeadIn = 0.0;
        const auto noIn = contour(part, 0.0, -10.0, p, h.context());
        for (const LeadRun& run : leadRuns(noIn)) {
            const double rise = run.to().z() - run.from().z();
            CHECK_THAT(rise, WithinAbs(run.feedClass == FeedClass::LeadIn ? 0.0 : 5.0, 1e-9));
        }
        p.verticalLeadOut = 0.0;
        // Named: the runs point into its moves (a temporary ended before the loop's body).
        const auto noLeads = contour(part, 0.0, -10.0, p, h.context());
        for (const LeadRun& run : leadRuns(noLeads)) {
            CHECK_THAT(run.to().z() - run.from().z(), WithinAbs(0.0, 1e-9));
        }
    }
    SECTION("none with compensation in control and no lead line to start it on") {
        p.compensation = CompensationMode::Control;
        const auto inControl = contour(part, 0.0, -10.0, p, h.context());
        for (const LeadRun& run : leadRuns(inControl)) {
            CHECK_THAT(run.to().z() - run.from().z(), WithinAbs(0.0, 1e-9));
        }
    }
    SECTION("straight on, with tabs: the leads run along the loop clear of the tabs") {
        p.leadRadius = 0.0;
        p.tabs.enabled = true;
        p.tabs.count = 3;
        p.tabs.width = 4.0;
        p.tabs.height = 3.0;
        const auto tp = contour(part, 0.0, -10.0, p, h.context());
        INFO("warnings: " << (tp.warnings.empty() ? "" : tp.warnings.front()));
        CHECK(tp.warnings.empty());
        const auto runs = runsAt(tp, -7.0);
        REQUIRE(runs.size() == 3);
        checkTabsUncut(tp, runs, r, 4.0, -10.0, 3.0, false);
        for (const LeadRun& run : leadRuns(tp)) {
            CHECK_THAT(std::abs(run.to().z() - run.from().z()), WithinAbs(5.0, 1e-9));
        }
    }
}

TEST_CASE("contour: a vertical lead within a micron of square is one arc (DL-0094)",
          "[strategies][contour][leads]") {
    Harness h(tooling::makeFlatEndMill(1, 6, 20, 60));
    ContourParams p;
    p.leadLength = 6.0;
    // The block turned by `angle`: its vertical leads of 3 mm end 3 mm * angle off square.
    const auto turned = [&](double angle) {
        const Vec2 x(std::cos(angle), std::sin(angle));
        const Vec2 y(-x.y(), x.x());
        std::vector<Vec2> corners;
        for (const Vec2& c : {Vec2(0, 0), Vec2(60, 0), Vec2(60, 45), Vec2(0, 45)}) {
            corners.push_back(c.x() * x + c.y() * y);
        }
        return contour({{geom2d::Polyline::fromPoints(corners, true), {}}}, 0.0, -4.0, p,
                       h.context());
    };
    const auto verticalArcs = [](toolpath::Toolpath tp) {
        toolpath::fitArcs(tp, 0.005);
        return std::count_if(tp.moves.begin(), tp.moves.end(), [](const auto& m) {
            return m.isArc() && m.plane != toolpath::ArcPlane::XY;
        });
    };
    for (const double angle : {0.0, 1e-5, -1e-4, 3e-4}) {
        INFO(angle);
        CHECK(verticalArcs(turned(angle)) == 2);
    }
    // Further off, the arc keeps the wall's direction.
    for (const double angle : {4e-4, -1e-3, 0.5}) {
        INFO(angle);
        const auto tp = turned(angle);
        CHECK(verticalArcs(tp) == 0);
        const Vec2 out(std::sin(angle), -std::cos(angle));
        const auto cut = std::find_if(tp.moves.begin(), tp.moves.end(), [](const auto& m) {
            return m.kind == MoveKind::Linear && m.feedClass == FeedClass::LeadIn;
        });
        REQUIRE(cut != tp.moves.end());
        const Vec2 way = std::prev(cut)->end.head<2>() - cut->end.head<2>();
        CHECK_THAT(way.normalized().dot(out), WithinAbs(1.0, 1e-9));
    }
}

TEST_CASE("contour: a vertical lead that does not fit is shrunk, else removed with a warning",
          "[strategies][contour][leads]") {
    // Inside a pocket 40 x 20 with a 10 mm tool: the centre runs on a rectangle from (5, 5) to
    // (35, 15), counter-clockwise (climb), so along the bottom side towards +X. Straight on (no
    // lead arc), the vertical lead-in comes back along that side, the lead-out goes on along it.
    Harness h(tooling::makeFlatEndMill(1, 10, 25, 70));
    const geom2d::Regions pocket{rect(0, 0, 40, 20)};
    ContourParams p;
    p.side = ContourSide::Inside;
    p.leadRadius = 0.0;
    p.verticalLeadIn = 8.0;
    p.verticalLeadOut = 8.0;
    const auto rise = [](const toolpath::Toolpath& tp, FeedClass fc) {
        double d = 0.0;
        for (const LeadRun& run : leadRuns(tp)) {
            if (run.feedClass == fc) {
                d = std::abs(run.to().z() - run.from().z());
            }
        }
        return d;
    };
    SECTION("2 from the corner: halved until it fits") {
        p.start = Vec2(7.0, 5.0);
        const auto tp = contour(pocket, 0.0, -5.0, p, h.context());
        CHECK(tp.warnings ==
              std::vector<std::string>{
                  "vertical lead-in/out made smaller where it would gouge the part"});
        const double in = rise(tp, FeedClass::LeadIn);
        CHECK(in > 0.0);
        CHECK(in <= 2.0 + 1e-9);
        CHECK_THAT(rise(tp, FeedClass::LeadOut), WithinAbs(8.0, 1e-9)); // room ahead
    }
    SECTION("0.2 from the corner: none fits, straight down there") {
        p.start = Vec2(5.2, 5.0);
        const auto tp = contour(pocket, 0.0, -5.0, p, h.context());
        REQUIRE(tp.warnings.size() == 1);
        CHECK(tp.warnings.front() == "vertical lead-in/out removed where it would gouge the part");
        CHECK(rise(tp, FeedClass::LeadIn) == 0.0);
        CHECK_THAT(rise(tp, FeedClass::LeadOut), WithinAbs(8.0, 1e-9));
        // The plunge goes straight down to the level at the start.
        bool plungedToLevel = false;
        for (const auto& m : tp.moves) {
            plungedToLevel |= m.feedClass == FeedClass::Plunge &&
                              std::abs(m.end.z() + 5.0) < 1e-9 &&
                              (m.end.head<2>() - Vec2(5.2, 5.0)).norm() < 1e-6;
        }
        CHECK(plungedToLevel);
    }
}

TEST_CASE("lead parameters: lengths from the tool, 0 turns a lead off",
          "[strategies][params][leads]") {
    const tooling::Tool tool = tooling::makeBallEndMill(1, 8.0, 20.0, 50.0);
    const auto fromTool = [&](const char* id, const char* key) {
        const ParamDef* def = findStrategy(id)->find(key);
        REQUIRE(def != nullptr);
        CHECK(def->kind == ParamKind::Length);
        REQUIRE(def->toolDefault);
        return def->toolDefault(tool);
    };
    for (const char* id : {"contour2d", "chamfer2d"}) {
        INFO(id);
        CHECK_THAT(fromTool(id, "vertical_lead_in"), WithinAbs(kVerticalLeadShare * 8.0, 1e-12));
        CHECK_THAT(fromTool(id, "vertical_lead_out"), WithinAbs(kVerticalLeadShare * 8.0, 1e-12));
        CHECK(findStrategy(id)->find("lead_out_radius") == nullptr);
    }
    for (const char* id :
         {"parallel3d", "waterline3d", "contour3d", "pencil3d", "steep_shallow3d"}) {
        INFO(id);
        CHECK_THAT(fromTool(id, "vertical_lead_in"), WithinAbs(kVerticalLeadShare * 8.0, 1e-12));
        CHECK_THAT(fromTool(id, "lead_out_radius"), WithinAbs(kContourLeadShare * 8.0, 1e-12));
        CHECK_THAT(fromTool(id, "vertical_lead_out"), WithinAbs(kVerticalLeadShare * 8.0, 1e-12));
        // A horizontal lead-in only on constant-Z loops, which have an air side.
        const bool loops =
            std::string_view(id) != "parallel3d" && std::string_view(id) != "pencil3d";
        CHECK((findStrategy(id)->find("lead_in_radius") != nullptr) == loops);
    }
    // Roughing, facing, flat areas and pockets have none (yet).
    for (const char* id : {"zlevel_rough", "facing", "flat3d", "pocket2d"}) {
        INFO(id);
        CHECK(findStrategy(id)->find("vertical_lead_in") == nullptr);
    }
    // They show with every Compensation choice (DL-0142).
    const StrategyInfo& contour2d = *findStrategy("contour2d");
    const ParamDef& vin = *contour2d.find("vertical_lead_in");
    CHECK(contour2d.applies(vin, Json::object()));
    CHECK(contour2d.applies(vin, Json{{"compensation", "control"}}));

    // Unset, they stay unset (the strategies size them from their tool); set, as set.
    tooling::CuttingPreset preset;
    preset.axialDepth = 2.0;
    const ContourParams unset = contourParams(Json::object(), tool, &preset);
    CHECK_FALSE(unset.verticalLeadIn);
    CHECK_FALSE(unset.verticalLeadOut);
    const ContourParams set =
        contourParams(Json{{"vertical_lead_in", 2.5}, {"vertical_lead_out", 0.0}}, tool, &preset);
    CHECK(set.verticalLeadIn == 2.5);
    CHECK(set.verticalLeadOut == 0.0);
    const ChamferParams chamfer = chamferParams(Json{{"vertical_lead_in", 1.5}});
    CHECK(chamfer.verticalLeadIn == 1.5);
    CHECK_FALSE(chamfer.verticalLeadOut);
    const FinishLeads leads =
        finishLeads(ParamReader(*findStrategy("waterline3d"), Json{{"lead_in_radius", 1.0},
                                                                   {"vertical_lead_in", 2.0},
                                                                   {"lead_out_radius", 0.0},
                                                                   {"vertical_lead_out", 3.0}}),
                    true);
    CHECK(leads.horizontalIn == 1.0);
    CHECK(leads.verticalIn == 2.0);
    CHECK(leads.horizontalOut == 0.0);
    CHECK(leads.verticalOut == 3.0);
    CHECK_FALSE(
        finishLeads(ParamReader(*findStrategy("parallel3d"), Json::object()), false).verticalIn);
}

TEST_CASE("pocket: a high-feed mill steps down by its flute length, its corner radius larger",
          "[strategies][pocket][high_feed]") {
    // DL-0112: a 20 mm high-feed mill, corner radius 3 and flutes 1.5 long.
    const tooling::Tool tool = tooling::makeBullNoseEndMill(1, 20.0, 3.0, 1.5, 80.0);
    REQUIRE(tool.validate().empty());
    Harness h(tool);
    const geom2d::Regions area{{geom2d::Polyline::rectangle({0, 0}, {80, 60}), {}}};
    PocketParams p;
    p.stepDown = tool.mill.fluteLength;
    const auto tp = pocket(area, 0.0, -3.0, p, h.context());
    CHECK(tp.warnings.empty());
    for (const double z : {-1.5, -3.0}) {
        INFO("z = " << z);
        CHECK_FALSE(cutPathsAt(tp, z).empty());
    }
    double lowest = 0.0;
    for (const Vec3& q : feedPoints(tp)) {
        lowest = std::min(lowest, q.z());
    }
    CHECK_THAT(lowest, WithinAbs(-3.0, 1e-9));
}

TEST_CASE("pocket and contour: each level's entry starts the entry clearance above it (#263)",
          "[strategies][pocket][contour][entry_clearance]") {
    Harness h(tooling::makeFlatEndMill(1, 6, 25, 60));
    // Each level's top: the top on the first level, the level above on the others.
    const auto check = [](const std::map<double, double>& starts, double topZ,
                          const std::vector<double>& levels, double clearance) {
        CAPTURE(clearance);
        REQUIRE(starts.size() == levels.size());
        double above = topZ;
        for (const double z : levels) {
            CAPTURE(z);
            REQUIRE(starts.count(z) == 1);
            CHECK_THAT(starts.at(z), WithinAbs(above + clearance, 1e-9));
            above = z;
        }
    };
    for (const std::optional<double> clearance :
         {std::optional<double>{}, std::optional(3.0), std::optional(0.0)}) {
        h.heights.entryClearance = clearance;
        // Not set: the fixed 1 mm (feedClearance), as before the parameter.
        const double expected = clearance.value_or(1.0);
        { // pocket
            for (EntryKind entry : {EntryKind::Helix, EntryKind::Ramp, EntryKind::Plunge}) {
                PocketParams p;
                p.entry = entry;
                p.stepDown = 3.0;
                const auto tp = pocket({rect(0, 0, 30, 30)}, 0.0, -9.0, p, h.context());
                CAPTURE(static_cast<int>(entry), tp.warnings);
                check(highestEntryStarts(tp), 0.0, {-3.0, -6.0, -9.0}, expected);
            }
        }
        { // contour
            ContourParams p;
            p.stepDown = 5.0;
            p.verticalLeadIn = 0.0; // straight down on to the level, from the clearance
            p.verticalLeadOut = 0.0;
            const auto tp = contour({rect(0, 0, 50, 30)}, 0.0, -10.0, p, h.context());
            CAPTURE(tp.warnings);
            check(highestEntryStarts(tp), 0.0, {-5.0, -10.0}, expected);
        }
    }
}

TEST_CASE("contour: wear compensation is the path in the computer with G41/G42 on it (DL-0137)",
          "[strategies][contour][compensation]") {
    using toolpath::Compensation;
    Harness h(tooling::makeFlatEndMill(1, 6, 20, 60));
    const geom2d::Regions shape{rect(0, 0, 60, 45)};
    const OpenContour onLeft{geom2d::Polyline::fromPoints({{0, 0}, {40, 0}, {40, 30}}, false), true,
                             false};
    OpenContour onRight = onLeft;
    onRight.left = false;
    ContourParams p;
    p.leadLength = 4.0;
    p.passes = 2;
    p.stepDown = 2.0;
    p.tabs.enabled = true;
    p.tabs.count = 2;
    p.tabs.width = 3.0;
    p.tabs.height = 1.0;
    const auto cut = [&](int which, CompensationMode mode) {
        ContourParams q = p;
        q.compensation = mode;
        q.side = which == 0 ? ContourSide::Outside : ContourSide::Inside;
        return which < 2 ? contour(shape, 0.0, -4.0, q, h.context())
                         : openContour(which == 2 ? onLeft : onRight, 0.0, -4.0, q, h.context());
    };
    for (const CutDirection direction : {CutDirection::Climb, CutDirection::Conventional}) {
        p.direction = direction;
        // Climb has the material on the right of travel, whatever is cut.
        const bool climb = direction == CutDirection::Climb;
        for (int which = 0; which < 4; ++which) {
            INFO((climb ? "climb " : "conventional ") << which);
            const auto computer = cut(which, CompensationMode::Computer);
            const auto wear = cut(which, CompensationMode::Wear);
            const auto inverse = cut(which, CompensationMode::InverseWear);
            REQUIRE_FALSE(computer.moves.empty());
            CHECK(wear.moves == computer.moves);
            CHECK(inverse.moves == computer.moves);
            CHECK(wear.warnings == computer.warnings);
            CHECK(computer.compensation == Compensation::None);
            CHECK_FALSE(computer.wearOnly);
            CHECK(wear.compensation == (climb ? Compensation::Left : Compensation::Right));
            CHECK(inverse.compensation == (climb ? Compensation::Right : Compensation::Left));
            CHECK(wear.wearOnly);
            CHECK(inverse.wearOnly);
            const auto control = cut(which, CompensationMode::Control);
            CHECK(control.compensation == wear.compensation);
            CHECK_FALSE(control.wearOnly);
            CHECK(toolpath::toolpathFromJson(toolpath::toJson(wear, 0.0)) == wear);
        }
    }
    const StrategyInfo& info = *findStrategy("contour2d");
    for (const char* mode : {"wear", "inverse_wear"}) {
        CHECK(info.applies(*info.find("vertical_lead_in"), Json{{"compensation", mode}}));
        CHECK(info.applies(*info.find("vertical_lead_out"), Json{{"compensation", mode}}));
    }
}

namespace {

/// The straight, level lead moves of a toolpath: where each starts and ends.
std::vector<std::pair<Vec3, Vec3>> leadLines(const toolpath::Toolpath& tp) {
    std::vector<std::pair<Vec3, Vec3>> lines;
    Vec3 at = tp.start;
    for (const auto& m : tp.moves) {
        if (m.kind == MoveKind::Linear &&
            (m.feedClass == FeedClass::LeadIn || m.feedClass == FeedClass::LeadOut) &&
            std::abs(m.end.z() - at.z()) < 1e-9) {
            lines.emplace_back(at, m.end);
        }
        at = m.end;
    }
    return lines;
}

/// How far a toolpath's lead moves of a class rise or fall in all.
double leadHeight(const toolpath::Toolpath& tp, FeedClass fc) {
    double height = 0.0;
    Vec3 at = tp.start;
    for (const auto& m : tp.moves) {
        height += m.feedClass == fc ? std::abs(m.end.z() - at.z()) : 0.0;
        at = m.end;
    }
    return height;
}

} // namespace

TEST_CASE("contour: vertical leads are beyond the lead line with G41/G42 (DL-0142)",
          "[strategies][contour][compensation][leads]") {
    Harness h(tooling::makeFlatEndMill(1, 6, 20, 60));
    const geom2d::Regions shape{rect(0, 0, 60, 45)};
    const OpenContour line{geom2d::Polyline::fromPoints({{0, 0}, {40, 0}}, false), true, false};
    ContourParams p;
    for (const CompensationMode mode :
         {CompensationMode::Wear, CompensationMode::InverseWear, CompensationMode::Control}) {
        p.compensation = mode;
        for (const bool open : {false, true}) {
            INFO(static_cast<int>(mode) << (open ? " open" : " closed"));
            const auto cut = [&] {
                return open ? openContour(line, 0.0, -4.0, p, h.context())
                            : contour(shape, 0.0, -4.0, p, h.context());
            };
            // By default half the tool's diameter, as in the computer.
            p.leadLength = 5.0;
            const auto tp = cut();
            CHECK(tp.warnings.empty());
            CHECK_THAT(leadHeight(tp, FeedClass::LeadIn), WithinAbs(3.0, 1e-9));
            CHECK_THAT(leadHeight(tp, FeedClass::LeadOut), WithinAbs(3.0, 1e-9));
            const auto lines = leadLines(tp);
            REQUIRE(lines.size() == 2);
            for (const auto& [from, to] : lines) {
                CHECK_THAT((to - from).norm(), WithinAbs(5.0, 1e-9));
                CHECK_THAT(from.z(), WithinAbs(-4.0, 1e-9));
            }
            // Without a line there is nowhere to turn it on and off between them and the cut.
            p.leadLength = 0.0;
            const auto none = cut();
            CHECK(leadHeight(none, FeedClass::LeadIn) == 0.0);
            CHECK(leadHeight(none, FeedClass::LeadOut) == 0.0);
            std::vector<std::string> expected;
            if (mode == CompensationMode::Control) { // the wall is cut as it comes on (DL-0151)
                expected = {"Lead line length is 0: In control cuts into the wall where the "
                            "compensation comes on"};
            }
            p.verticalLeadIn = 0.0;
            p.verticalLeadOut = 0.0;
            CHECK(cut().warnings == expected); // none asked for
            expected.push_back("vertical leads need a Lead line length");
            CHECK(none.warnings == expected);
            p.verticalLeadOut.reset();
            // 0 is none.
            p.leadLength = 5.0;
            p.verticalLeadIn = 0.0;
            CHECK(leadHeight(cut(), FeedClass::LeadIn) == 0.0);
            CHECK_THAT(leadHeight(cut(), FeedClass::LeadOut), WithinAbs(3.0, 1e-9));
            p.verticalLeadIn.reset();
        }
    }
}

TEST_CASE("contour: vertical leads in control keep the tool itself off the walls",
          "[strategies][contour][compensation][leads]") {
    // A slot 24 wide: the lead arc (3.3) and the line (8) reach 11.3 across it, and the tool's
    // centre has to stay 3 from the far wall: room for 9.7 beyond, not for 12.
    Harness h(tooling::makeFlatEndMill(1, 6, 20, 60));
    const geom2d::Regions slot{rect(0, 0, 80, 24)};
    ContourParams p;
    p.side = ContourSide::Inside;
    p.compensation = CompensationMode::Control;
    p.start = Vec2(40.0, 0.0);
    p.leadLength = 8.0;
    p.verticalLeadIn = 12.0;
    p.verticalLeadOut = 9.0;
    const auto tp = contour(slot, 0.0, -14.0, p, h.context());
    CHECK(tp.warnings == std::vector<std::string>{
                             "vertical lead-in/out made smaller where it would gouge the part"});
    CHECK_THAT(leadHeight(tp, FeedClass::LeadIn), WithinAbs(6.0, 1e-9)); // halved
    CHECK_THAT(leadHeight(tp, FeedClass::LeadOut), WithinAbs(9.0, 1e-9));
}

TEST_CASE("contour: G40 stays on the retract where the lead-out line would gouge (DL-0142)",
          "[strategies][contour][compensation][leads]") {
    // A pocket with a 2 mm rib beside the end of the lead-out line: a radius to the side the tool
    // passes it, and at the programmed end of the line it does not.
    Harness h(tooling::makeFlatEndMill(1, 6, 20, 60));
    ContourParams p;
    p.side = ContourSide::Inside;
    p.compensation = CompensationMode::Control;
    p.start = Vec2(40.0, 0.0);
    p.leadLength = 6.0;
    const std::string warning = "compensation goes off on the retract, with no vertical lead-out, "
                                "where the lead-out line would gouge the part";
    const auto leadOutLine = [](const toolpath::Toolpath& tp) {
        for (const auto& m : tp.moves) {
            if (m.kind == MoveKind::Linear && m.feedClass == FeedClass::LeadOut) {
                return m;
            }
        }
        FAIL("no lead-out line");
        return tp.moves.front();
    };
    for (const CutDirection direction : {CutDirection::Climb, CutDirection::Conventional}) {
        p.direction = direction;
        const double way = direction == CutDirection::Climb ? 1.0 : -1.0;
        const auto pocket = [&](double beside) {
            const double x = 40.0 + way * (3.3 + beside);
            return geom2d::Regions{{geom2d::Polyline::fromPoints({{0, 0},
                                                                  {80, 0},
                                                                  {80, 60},
                                                                  {x + 1.0, 60},
                                                                  {x + 1.0, 8.3},
                                                                  {x - 1.0, 8.3},
                                                                  {x - 1.0, 60},
                                                                  {0, 60}},
                                                                 true),
                                    {}}};
        };
        INFO(way);
        const auto near = contour(pocket(3.0), 0.0, -4.0, p, h.context());
        CHECK(near.warnings == std::vector<std::string>{warning});
        CHECK(leadOutLine(near).ofArc);
        CHECK(leadHeight(near, FeedClass::LeadOut) == 0.0);
        CHECK_THAT(leadHeight(near, FeedClass::LeadIn), WithinAbs(3.0, 1e-9));
        CHECK(toolpath::toolpathFromJson(toolpath::toJson(near, 0.0)) == near);
        // The simulated tool keeps its radius off the walls all the way out.
        const auto cut = toolpath::compensatedByControl(near, 3.0);
        const geom2d::Polyline wall = pocket(3.0).front().outer;
        Vec3 at = cut.start;
        for (const auto& m : cut.moves) {
            if (m.feedClass == FeedClass::LeadOut && m.kind == MoveKind::Linear) {
                for (double u = 0.0; u <= 1.0; u += 0.05) {
                    const Vec3 q = at + u * (m.end - at);
                    CHECK(geom2d::closestPoint(wall, q.head<2>()).distance > 3.0 - 5e-3);
                }
            }
            at = m.end;
        }
        // Clear of it, the compensation goes off along the line.
        const auto clear = contour(pocket(6.0), 0.0, -4.0, p, h.context());
        CHECK(clear.warnings.empty());
        CHECK_FALSE(leadOutLine(clear).ofArc);
        CHECK_THAT(leadHeight(clear, FeedClass::LeadOut), WithinAbs(3.0, 1e-9));
        // The wear choices run the tool's centre: nothing comes off.
        ContourParams wear = p;
        wear.compensation = CompensationMode::Wear;
        for (const auto& m : contour(pocket(3.0), 0.0, -4.0, wear, h.context()).moves) {
            CHECK_FALSE(m.ofArc);
        }
    }
    // The end of an open contour beside its own start.
    p.direction = CutDirection::Climb;
    const OpenContour u{
        geom2d::Polyline::fromPoints({{0, 11}, {60, 11}, {60, -20}, {-5.5, -20}, {-5.5, 4}}, false),
        false, false};
    const auto back = openContour(u, 0.0, -4.0, p, h.context());
    CHECK(std::count(back.warnings.begin(), back.warnings.end(), warning) == 1);
}

/// `wall` with a round pin standing in it: a region's hole runs clockwise.
geom2d::Regions withPinIn(const geom2d::Polyline& wall, const Vec2& at, double radius) {
    geom2d::Polyline pin = geom2d::Polyline::circle(at, radius);
    pin.reverse();
    return {{wall, {pin}}};
}

TEST_CASE("contour: G40 stays on the retract where only the way between would gouge (DL-0142)",
          "[strategies][contour][compensation][leads]") {
    // A thin pin the tool misses at both ends of the lead-out line, and hits on the way as the
    // offset comes off: whole loops, and loops cut in stretches around a keep-out.
    Harness h(tooling::makeFlatEndMill(1, 6, 20, 60));
    const geom2d::Polyline wall = rect(0, 0, 80, 60).outer;
    ContourParams p;
    p.side = ContourSide::Inside;
    p.compensation = CompensationMode::Control;
    p.start = Vec2(40.0, 0.0);
    p.leadRadius = 3.3;
    p.leadLength = 20.0;
    for (const bool stretches : {false, true}) {
        INFO(stretches);
        if (stretches) {
            p.keepOut = {{[](double) {
                return geom2d::Regions{rect(69, -1, 71, 1)};
            }}};
        }
        // The lead-out line that ends at `end`, or the first one.
        const auto lineOut = [&](const geom2d::Regions& shape, std::optional<Vec2> end) {
            const auto tp = contour(shape, 0.0, -4.0, p, h.context());
            for (const auto& m : tp.moves) {
                if (m.kind == MoveKind::Linear && m.feedClass == FeedClass::LeadOut &&
                    (!end || (m.end.head<2>() - *end).norm() < 0.01)) {
                    return m;
                }
            }
            FAIL("no lead-out line");
            return tp.moves.front();
        };
        const auto open = lineOut({{wall, {}}}, std::nullopt);
        CHECK_FALSE(open.ofArc);
        const Vec2 end = open.end.head<2>();
        CHECK_THAT(end.y(), WithinAbs(23.3, 1e-6));
        const auto withPin = [&](const Vec2& at) {
            return withPinIn(wall, at, 0.2);
        };
        CHECK(lineOut(withPin(end + Vec2(1.0, -10.0)), end).ofArc);
        CHECK_FALSE(lineOut(withPin(end + Vec2(5.0, -10.0)), end).ofArc);
    }
}

namespace {

/// The nearest the centre of an In control contour's tool of `radius` comes to `walls` below the
/// top, as the control runs it.
double nearestAsCut(const toolpath::Toolpath& tp, double radius,
                    const std::vector<geom2d::Polyline>& walls) {
    const auto cut = toolpath::compensatedByControl(tp, radius);
    double nearest = 1e9;
    Vec3 at = cut.start;
    for (const auto& m : cut.moves) {
        // (The arcs in the plane are the lead arcs and the wall's: between ends that are checked.)
        const int n = m.kind == MoveKind::Linear ? 200 : 1;
        for (int k = 1; k <= n; ++k) {
            const Vec3 q = at + (static_cast<double>(k) / n) * (m.end - at);
            for (const geom2d::Polyline& wall : walls) {
                if (q.z() < -1e-9) {
                    nearest = std::min(nearest, geom2d::closestPoint(wall, q.head<2>()).distance);
                }
            }
        }
        at = m.end;
    }
    return nearest;
}

/// The lengths of the lead lines, in then out, of a toolpath's first cut.
std::pair<double, double> leadLineLengths(const toolpath::Toolpath& tp) {
    double in = 0.0;
    double out = 0.0;
    Vec3 at = tp.start;
    for (const auto& m : tp.moves) {
        if (m.kind == MoveKind::Linear && std::abs(m.end.z() - at.z()) < 1e-9) {
            in = m.feedClass == FeedClass::LeadIn && in == 0.0 ? (m.end - at).norm() : in;
            out = m.feedClass == FeedClass::LeadOut && out == 0.0 ? (m.end - at).norm() : out;
        }
        at = m.end;
    }
    return {in, out};
}

} // namespace

TEST_CASE("contour: In control's lead lines are shortened where the tool would gouge (DL-0142)",
          "[strategies][contour][compensation][leads]") {
    // Slots, whole loops and loops cut in stretches around a keep-out. The tool goes down a lead
    // arc (3.3) and a line from one wall, and needs its radius to the other.
    Harness h(tooling::makeFlatEndMill(1, 6, 20, 60));
    ContourParams p;
    p.side = ContourSide::Inside;
    p.compensation = CompensationMode::Control;
    p.start = Vec2(40.0, 0.0);
    p.leadLength = 8.0;
    p.verticalLeadIn = 0.0;
    p.verticalLeadOut = 0.0;
    using Warnings = std::vector<std::string>;
    const std::string in4 = "lead-in line shortened to 4 mm where it would gouge the part";
    const std::string out4 = "lead-out line shortened to 4 mm where it would gouge the part";
    for (const CutDirection direction : {CutDirection::Climb, CutDirection::Conventional}) {
        p.direction = direction;
        for (const bool stretches : {false, true}) {
            INFO(static_cast<int>(direction) << " " << stretches);
            p.keepOut = {};
            if (stretches) {
                p.keepOut = {{[](double) {
                    return geom2d::Regions{rect(17, -1, 18, 1)};
                }}};
            }
            const auto run = [&](double width) {
                return contour({rect(0, 0, 80, width)}, 0.0, -4.0, p, h.context());
            };
            const auto wall = [&](double width) {
                return std::vector<geom2d::Polyline>{rect(0, 0, 80, width).outer};
            };
            // Room for the line as set.
            const auto wide = run(14.4);
            CHECK(wide.warnings.empty());
            CHECK_THAT(leadLineLengths(wide).first, WithinAbs(8.0, 1e-9));
            CHECK_THAT(leadLineLengths(wide).second, WithinAbs(8.0, 1e-9));
            // For half of it.
            const auto slot = run(12.0);
            CHECK(slot.warnings == Warnings{in4, out4});
            CHECK_THAT(leadLineLengths(slot).first, WithinAbs(4.0, 1e-9));
            CHECK_THAT(leadLineLengths(slot).second, WithinAbs(4.0, 1e-9));
            CHECK(std::none_of(slot.moves.begin(), slot.moves.end(),
                               [](const auto& m) { return m.ofArc; })); // G40 on the line
            if (!stretches) {
                // For no more than the shortest line, 1.1 times the tool's radius.
                const auto tight = run(9.7);
                CHECK_THAT(leadLineLengths(tight).first, WithinAbs(3.3, 1e-9));
                CHECK_THAT(leadLineLengths(tight).second, WithinAbs(3.3, 1e-9));
                CHECK(nearestAsCut(wide, 3.0, wall(14.4)) > 3.0 - 0.02);
                CHECK(nearestAsCut(slot, 3.0, wall(12.0)) > 3.0 - 0.02);
                CHECK(nearestAsCut(tight, 3.0, wall(9.7)) > 3.0 - 0.02);
            }
            // For none.
            CHECK_THROWS_WITH(run(9.5), "the lead-in line would gouge the part, even 3.3 mm long: "
                                        "choose another start point or a smaller tool");
        }
    }
    p.keepOut = {};
    p.direction = CutDirection::Climb;
    // A line set shorter than the tool's radius is not lengthened.
    p.leadLength = 2.0;
    CHECK_THAT(leadLineLengths(contour({rect(0, 0, 80, 9.5)}, 0.0, -4.0, p, h.context())).first,
               WithinAbs(2.0, 1e-9));
    p.leadLength = 8.0;
    // An island beside the way in shortens that line only.
    const geom2d::Polyline pocket = rect(0, 0, 80, 60).outer;
    const auto plain = contour({{pocket, {}}}, 0.0, -4.0, p, h.context());
    CHECK(plain.warnings.empty());
    int shortened = 0;
    for (const double way : {-1.0, 1.0}) {
        const Vec2 at(40.0 + way * 6.0, 13.0);
        const auto tp = contour(withPinIn(pocket, at, 1.0), 0.0, -4.0, p, h.context());
        const auto [in, out] = leadLineLengths(tp);
        shortened += in < 8.0 - 1e-9 && out > 8.0 - 1e-9 ? 1 : 0;
        CHECK(nearestAsCut(tp, 3.0, {pocket, geom2d::Polyline::circle(at, 1.0)}) > 3.0 - 0.02);
    }
    CHECK(shortened == 1);
    // Stock left on the far wall is not the part: it may be cut into, as before.
    p.stockToLeaveXY = 0.5;
    p.leadLength = 4.0;
    CHECK_THAT(leadLineLengths(contour({rect(0, 0, 80, 11)}, 0.0, -4.0, p, h.context())).first,
               WithinAbs(4.0, 1e-9));
    // An open contour that comes back beside its start: legs 12 apart.
    p.stockToLeaveXY = 0.0;
    p.leadLength = 8.0;
    const auto legs = [&](double apart) {
        const OpenContour u{
            geom2d::Polyline::fromPoints({{20, 0}, {60, 0}, {60, apart}, {-20, apart}}, false),
            true, false};
        return openContour(u, 0.0, -4.0, p, h.context());
    };
    CHECK(legs(20.0).warnings.empty());
    CHECK_THAT(leadLineLengths(legs(12.0)).first, WithinAbs(4.0, 1e-9));
    CHECK_THROWS_WITH(legs(9.0), "the lead-in line would gouge the part, even 3.3 mm long: change "
                                 "the contour's extension or choose a smaller tool");
}

TEST_CASE("contour: In control keeps the leads that programmed lines have no room for (DL-0142)",
          "[strategies][contour][compensation][leads]") {
    // The programmed line itself crosses the slot: the lead used to be left out, and the tool went
    // down on the wall.
    Harness h(tooling::makeFlatEndMill(1, 6, 20, 60));
    ContourParams p;
    p.side = ContourSide::Inside;
    p.compensation = CompensationMode::Control;
    p.start = Vec2(40.0, 0.0);
    p.leadLength = 20.0;
    const auto tp = contour({rect(0, 0, 80, 12)}, 0.0, -4.0, p, h.context());
    CHECK_THAT(leadLineLengths(tp).first, WithinAbs(5.0, 1e-9));
    CHECK_THAT(leadLineLengths(tp).second, WithinAbs(5.0, 1e-9));
    CHECK(nearestAsCut(tp, 3.0, {rect(0, 0, 80, 12).outer}) > 3.0 - 0.02);
}

TEST_CASE("contour: In control's leads change only where the tool gouged (#545)",
          "[strategies][contour][compensation][leads]") {
    // A pin at every place around the leads, against the leads without the check.
    Harness h(tooling::makeFlatEndMill(1, 6, 20, 60));
    const geom2d::Polyline pocket = rect(0, 0, 80, 60).outer;
    ContourParams p;
    p.side = ContourSide::Inside;
    p.compensation = CompensationMode::Control;
    p.start = Vec2(40.0, 0.0);
    p.leadLength = 9.0;
    int same = 0;
    int changed = 0;
    int refused = 0;
    for (double x = 26.0; x <= 54.0; x += 1.0) {
        for (double y = 6.0; y <= 26.0; y += 1.0) {
            INFO(x << ", " << y);
            const Vec2 at(x, y);
            const geom2d::Regions shape = withPinIn(pocket, at, 0.5);
            const std::vector<geom2d::Polyline> walls{pocket, geom2d::Polyline::circle(at, 0.5)};
            p.checkWholeLeads = false;
            const auto before = contour(shape, 0.0, -4.0, p, h.context());
            const double was = nearestAsCut(before, 3.0, walls);
            p.checkWholeLeads = true;
            std::optional<toolpath::Toolpath> after;
            try {
                after = contour(shape, 0.0, -4.0, p, h.context());
            } catch (const Error&) {
                ++refused;
                CHECK(was < 3.0 - 1e-3);
                continue;
            }
            CHECK(nearestAsCut(*after, 3.0, walls) > 3.0 - 0.02);
            if (after->moves == before.moves) {
                ++same;
            } else {
                ++changed;
                CHECK(was < 3.0 - 1e-3);
            }
        }
    }
    CHECK(same > 100);
    CHECK(changed > 50);
    INFO(same << " same, " << changed << " changed, " << refused << " refused");
    CHECK(refused > 0);
}

TEST_CASE("contour: In computer checks a large vertical lead all along (DL-0142)",
          "[strategies][contour][leads]") {
    Harness h(tooling::makeFlatEndMill(1, 6, 20, 60));
    const geom2d::Polyline wall = rect(0, 0, 300, 300).outer;
    ContourParams p;
    p.side = ContourSide::Inside;
    p.start = Vec2(150.0, 0.0);
    p.leadLength = 6.0;
    p.verticalLeadIn = 60.0;
    p.verticalLeadOut = 60.0;
    for (const bool stretches : {false, true}) {
        INFO(stretches);
        if (stretches) {
            p.keepOut = {{[](double) {
                return geom2d::Regions{rect(200, -1, 204, 1)};
            }}};
        }
        const auto run = [&](const geom2d::Regions& shape) {
            return contour(shape, 0.0, -70.0, p, h.context());
        };
        // The plan of the vertical leads, and how near they come to a pin.
        const auto nearest = [&](const Vec2& pin) {
            const auto tp = run(withPinIn(wall, pin, 0.2));
            double d = 1e9;
            Vec3 at = tp.start;
            for (const auto& m : tp.moves) {
                if ((m.feedClass == FeedClass::LeadIn || m.feedClass == FeedClass::LeadOut) &&
                    std::abs(m.end.z() - at.z()) > 1e-9) {
                    for (int k = 0; k <= 400; ++k) {
                        const Vec3 q = at + (k / 400.0) * (m.end - at);
                        d = std::min(d, (q.head<2>() - pin).norm());
                    }
                }
                at = m.end;
            }
            return d;
        };
        const auto open = run({{wall, {}}});
        CHECK(open.warnings.empty());
        CHECK_THAT(leadHeight(open, FeedClass::LeadIn), WithinAbs(60.0, 1e-6));
        // Changed only where the lead passed over the pin.
        int changed = 0;
        for (double y = 13.0; y < 60.0; y += 0.5) {
            for (const double x : {145.0, 148.5, 151.5, 155.0}) {
                INFO(x << ", " << y);
                const Vec2 pin(x, y);
                p.checkWholeLeads = false;
                const double was = nearest(pin);
                const auto before = run(withPinIn(wall, pin, 0.2)).moves;
                p.checkWholeLeads = true;
                CHECK(nearest(pin) > 3.2 - 0.02);
                if (run(withPinIn(wall, pin, 0.2)).moves != before) {
                    ++changed;
                    CHECK(was < 3.2 - 1e-3);
                }
            }
        }
        CHECK(changed > 0);
        const auto warned = run(withPinIn(wall, {147.0, 40.0}, 0.2)).warnings;
        CHECK(warned == std::vector<std::string>{
                            "vertical lead-in/out made smaller where it would gouge the part"});
    }
}

TEST_CASE("contour: a large vertical lead does not pass over a thin pin (DL-0142)",
          "[strategies][contour][compensation][leads]") {
    // Whole loops, and loops cut in stretches around a keep-out. Beyond the lead line the
    // programmed point is the tool's centre, whatever the compensation.
    Harness h(tooling::makeFlatEndMill(1, 6, 20, 60));
    const geom2d::Polyline wall = rect(0, 0, 300, 300).outer;
    ContourParams p;
    p.side = ContourSide::Inside;
    p.start = Vec2(150.0, 0.0);
    p.leadLength = 6.0;
    p.verticalLeadIn = 60.0;
    p.verticalLeadOut = 60.0;
    // The plan of each move of the vertical leads: seen from above, they are straight.
    const auto verticals = [&](const geom2d::Regions& shape) {
        std::vector<std::pair<Vec2, Vec2>> out;
        const auto tp = contour(shape, 0.0, -70.0, p, h.context());
        Vec3 at = tp.start;
        for (const auto& m : tp.moves) {
            if ((m.feedClass == FeedClass::LeadIn || m.feedClass == FeedClass::LeadOut) &&
                std::abs(m.end.z() - at.z()) > 1e-9) {
                out.emplace_back(at.head<2>(), m.end.head<2>());
            }
            at = m.end;
        }
        return out;
    };
    for (const auto mode :
         {CompensationMode::Control, CompensationMode::Wear, CompensationMode::InverseWear}) {
        p.compensation = mode;
        for (const bool stretches : {false, true}) {
            INFO(static_cast<int>(mode) << " " << stretches);
            p.keepOut = {};
            if (stretches) {
                p.keepOut = {{[](double) {
                    return geom2d::Regions{rect(200, -1, 204, 1)};
                }}};
            }
            const auto open = verticals({{wall, {}}});
            REQUIRE_FALSE(open.empty());
            // Where the lead-in's arc meets its lead line: its end nearest the wall.
            const Vec2 in =
                std::min_element(open.begin(), open.end(), [](const auto& a, const auto& b) {
                    return a.second.y() < b.second.y();
                })->second;
            double nearest = 1e9;
            for (double y = 8.0; y < 50.0; y += 0.5) {
                const Vec2 pin = in + Vec2(1.5, y);
                for (const auto& [a, b] : verticals(withPinIn(wall, pin, 0.2))) {
                    for (int k = 0; k <= 200; ++k) {
                        nearest = std::min(nearest, (a + (b - a) * (k / 200.0) - pin).norm());
                    }
                }
            }
            CHECK(nearest > 3.2 - 0.05);
        }
    }
}

TEST_CASE("contour: the vertical arc that is checked is the one that is cut (DL-0094, DL-0142)",
          "[strategies][contour][compensation][leads]") {
    // A pocket turned by 0.00005: a 60 mm arc is too large to lie in the G19 plane within a micron,
    // and the 15 mm one it is halved to, for a pin beyond it, is not.
    Harness h(tooling::makeFlatEndMill(1, 6, 20, 60));
    const double turn = 5e-5;
    const Eigen::Rotation2Dd rot(turn);
    std::vector<Vec2> corners;
    for (const Vec2& c : {Vec2(0, 0), Vec2(300, 0), Vec2(300, 300), Vec2(0, 300)}) {
        corners.push_back(rot * c);
    }
    const geom2d::Polyline wall = geom2d::Polyline::fromPoints(corners, true);
    ContourParams p;
    p.side = ContourSide::Inside;
    p.start = Vec2(150.0, 0.0);
    p.leadLength = 6.0;
    p.verticalLeadIn = 60.0;
    p.verticalLeadOut = 0.0;
    // The wall's lead-in: its vertical arc's highest and lowest points.
    const auto leadIn = [&](const geom2d::Regions& shape, std::vector<std::string>* warnings) {
        const auto tp = contour(shape, 0.0, -70.0, p, h.context());
        if (warnings) {
            *warnings = tp.warnings;
        }
        std::optional<std::pair<Vec3, Vec3>> arc;
        Vec3 at = tp.start;
        for (const auto& m : tp.moves) {
            if (m.feedClass == FeedClass::LeadIn && std::abs(m.end.z() - at.z()) > 1e-9 &&
                at.x() < 160.0 && at.x() > 140.0 && m.end.y() < at.y()) {
                arc = {arc ? arc->first : at, m.end};
            }
            at = m.end;
        }
        REQUIRE(arc);
        return *arc;
    };
    for (const auto mode :
         {CompensationMode::Control, CompensationMode::Wear, CompensationMode::InverseWear}) {
        CAPTURE(static_cast<int>(mode));
        p.compensation = mode;
        std::vector<std::string> warnings;
        const auto [top, bottom] = leadIn({{wall, {}}}, &warnings);
        CHECK(warnings.empty()); // as large as set
        CHECK_THAT(top.z() - bottom.z(), WithinAbs(60.0, 1e-6));
        CHECK_THAT(std::abs(top.x() - bottom.x()), WithinAbs(60.0 * turn, 1e-5)); // along the wall
        const Vec2 pin(bottom.x() + 1.5, bottom.y() + 26.0);
        const auto [top2, bottom2] = leadIn(withPinIn(wall, pin, 0.2), &warnings);
        CHECK(std::find(warnings.begin(), warnings.end(),
                        "vertical lead-in/out made smaller where it would gouge the part") !=
              warnings.end());
        CHECK_THAT(top2.z() - bottom2.z(), WithinAbs(15.0, 1e-6));
        CHECK_THAT(top2.x(), WithinAbs(bottom2.x(), 1e-9)); // in the plane
        CHECK((top2.head<2>() - pin).norm() > 3.2 - 0.05);
    }
}

TEST_CASE("contour: a lead made smaller where it would gouge the part warns, once (DL-0142)",
          "[strategies][contour][compensation][leads]") {
    // Whole loops, and loops cut in stretches around a keep-out, in a pocket 60 wide: a lead that
    // reaches past the far wall is halved. Three levels, so that each warning could come thrice.
    Harness h(tooling::makeFlatEndMill(1, 6, 20, 60));
    const geom2d::Regions pocket{rect(0, 0, 200, 60)};
    const std::string lead = "lead-in/out made smaller where it would gouge the part";
    const std::string vertical = "vertical lead-in/out made smaller where it would gouge the part";
    using Warnings = std::vector<std::string>;
    ContourParams p;
    p.side = ContourSide::Inside;
    p.start = Vec2(100.0, 0.0);
    p.leadLength = 6.0;
    p.stepDown = 4.0;
    for (const auto mode : {CompensationMode::Computer, CompensationMode::Control,
                            CompensationMode::Wear, CompensationMode::InverseWear}) {
        p.compensation = mode;
        for (const bool stretches : {false, true}) {
            INFO(static_cast<int>(mode) << " " << stretches);
            p.keepOut = {};
            if (stretches) {
                p.keepOut = {{[](double) {
                    return geom2d::Regions{rect(150, -1, 154, 1)};
                }}};
            }
            const auto warnings = [&](double radius, double rise) {
                ContourParams q = p;
                q.leadRadius = radius;
                q.verticalLeadIn = rise;
                q.verticalLeadOut = rise;
                return contour(pocket, 0.0, -12.0, q, h.context()).warnings;
            };
            CHECK(warnings(4.0, 3.0).empty());
            CHECK(warnings(4.0, 60.0) == Warnings{vertical});
            CHECK(warnings(60.0, 3.0) == Warnings{lead});
            CHECK(warnings(60.0, 60.0) == Warnings{lead, vertical});
        }
    }
    // A chamfer's leads are made smaller too, and it says nothing.
    p = {};
    p.side = ContourSide::Inside;
    p.start = Vec2(100.0, 0.0);
    p.leadRadius = 60.0;
    p.warnSmallerLeads = false;
    CHECK(contour(pocket, 0.0, -4.0, p, h.context()).warnings.empty());
    // An open contour's, whose large lead-in would cross its own other leg.
    const OpenContour u{
        geom2d::Polyline::fromPoints({{20, 0}, {40, 0}, {40, 30}, {-40, 30}}, false), true, false};
    p = {};
    p.leadRadius = 4.0;
    CHECK(openContour(u, 0.0, -4.0, p, h.context()).warnings.empty());
    p.leadRadius = 28.0;
    CHECK(openContour(u, 0.0, -4.0, p, h.context()).warnings == Warnings{lead});
}

TEST_CASE("contour: In control's Lead radius is the one that is used (DL-0142)",
          "[strategies][contour][compensation][leads][params]") {
    Harness h(tooling::makeFlatEndMill(1, 6, 20, 60));
    const geom2d::Regions shape{rect(0, 0, 60, 45)};
    const OpenContour line{geom2d::Polyline::fromPoints({{0, 0}, {40, 0}}, false), true, false};
    const auto radiusOf = [](const toolpath::Toolpath& tp) {
        Vec3 at = tp.start;
        for (const auto& m : tp.moves) {
            if (m.isArc() && m.feedClass == FeedClass::LeadIn) {
                return (at - m.center).head<2>().norm();
            }
            at = m.end;
        }
        return 0.0;
    };
    const ParamDef* def = findStrategy("contour2d")->find("lead_radius");
    CHECK_THAT(def->valueFromTool(h.tool, Json{{"compensation", "control"}}),
               WithinAbs(3.3, 1e-12));
    for (const char* mode : {"computer", "wear", "inverse_wear"}) {
        CHECK_THAT(def->valueFromTool(h.tool, Json{{"compensation", mode}}), WithinAbs(3.0, 1e-12));
    }
    CHECK_THAT(def->valueFromTool(h.tool, Json::object()), WithinAbs(3.0, 1e-12));
    ContourParams p;
    p.compensation = CompensationMode::Control;
    p.leadLength = 6.0;
    for (const bool open : {false, true}) {
        const auto cut = [&](std::optional<double> radius) {
            ContourParams q = p;
            q.leadRadius = radius;
            return open ? openContour(line, 0.0, -4.0, q, h.context())
                        : contour(shape, 0.0, -4.0, q, h.context());
        };
        CHECK_THAT(radiusOf(cut(std::nullopt)), WithinAbs(3.3, 1e-9));
        CHECK_THAT(radiusOf(cut(5.0)), WithinAbs(5.0, 1e-9));
        CHECK_THAT(radiusOf(cut(3.1)), WithinAbs(3.1, 1e-9));
        for (const double small : {0.0, 2.0, 3.0}) {
            CHECK_THROWS_WITH(cut(small),
                              fmt::format("the Lead radius is {:g} mm: with In control it must be "
                                          "larger than the tool's radius, 3 mm",
                                          small));
        }
        p.compensation = CompensationMode::Wear;
        CHECK_THAT(radiusOf(cut(2.0)), WithinAbs(2.0, 1e-9));
        p.compensation = CompensationMode::Control;
    }
}

TEST_CASE("contour: with Lead radius 0 the wear choices keep the lead line (DL-0142)",
          "[strategies][contour][compensation][leads]") {
    Harness h(tooling::makeFlatEndMill(1, 6, 20, 60));
    const geom2d::Regions shape{rect(0, 0, 60, 45)};
    const OpenContour onLeft{geom2d::Polyline::fromPoints({{0, 0}, {40, 0}, {40, 30}}, false), true,
                             false};
    OpenContour onRight = onLeft;
    onRight.left = false;
    ContourParams p;
    p.leadRadius = 0.0;
    p.leadLength = 4.0;
    p.verticalLeadIn = 0.0;
    p.verticalLeadOut = 0.0;
    const auto cut = [&](int which, CompensationMode mode) {
        ContourParams q = p;
        q.compensation = mode;
        q.side = which == 0 ? ContourSide::Outside : ContourSide::Inside;
        return which < 2 ? contour(shape, 0.0, -4.0, q, h.context())
                         : openContour(which == 2 ? onLeft : onRight, 0.0, -4.0, q, h.context());
    };
    for (const CutDirection direction : {CutDirection::Climb, CutDirection::Conventional}) {
        p.direction = direction;
        for (int which = 0; which < 4; ++which) {
            INFO(static_cast<int>(direction) << " " << which);
            const auto computer = cut(which, CompensationMode::Computer);
            const auto wear = cut(which, CompensationMode::Wear);
            CHECK(cut(which, CompensationMode::InverseWear).moves == wear.moves);
            CHECK(wear.warnings.empty());
            // In computer has no lead at all, and the cut is the same.
            CHECK(leadLines(computer).empty());
            CHECK(endsOf(wear, FeedClass::Cut) == endsOf(computer, FeedClass::Cut));
            const auto lines = leadLines(wear);
            REQUIRE(lines.size() == 2);
            const Vec3 start = lines[0].second;
            const Vec3 end = lines[1].first;
            const auto ends = endsOf(wear, FeedClass::Cut);
            CHECK((end - ends.back()).norm() < 1e-9);
            for (const auto& [from, to] : lines) {
                CHECK_THAT((to - from).norm(), WithinAbs(4.0, 1e-9));
            }
            // Square on to the wall.
            CHECK(std::abs((lines[0].second - lines[0].first).dot(ends.front() - start)) < 1e-6);
        }
    }
}

TEST_CASE("contour: a lead line without an arc is checked along all of it",
          "[strategies][contour][compensation][leads]") {
    // A pocket with a 1 mm pin in the way of a 40 mm line from its wall. The tool's centre keeps 3
    // mm from the pin, from y 24.5 to 31.5 at x 50: between the line's ends and quarters (3, 13,
    // 23, 33 and 43), which are all clear.
    Harness h(tooling::makeFlatEndMill(1, 6, 20, 60));
    geom2d::Regions pocket{rect(0, 0, 100, 100)};
    ContourParams p;
    p.side = ContourSide::Inside;
    p.compensation = CompensationMode::Wear;
    p.leadRadius = 0.0;
    p.leadLength = 40.0;
    p.start = Vec2(50.0, 3.0);
    const auto wallLines = [&](const toolpath::Toolpath& tp) {
        int n = 0;
        for (const auto& [from, to] : leadLines(tp)) {
            n += std::abs(from.x() - 50.0) < 1e-6 && std::abs(to.x() - 50.0) < 1e-6 ? 1 : 0;
        }
        return n;
    };
    const auto clear = contour(pocket, 0.0, -4.0, p, h.context());
    CHECK(clear.warnings.empty());
    CHECK(wallLines(clear) == 2);
    geom2d::Polyline pin = geom2d::Polyline::rectangle({49.5, 27.5}, {50.5, 28.5});
    pin.reverse();
    pocket.front().holes.push_back(pin);
    const auto blocked = contour(pocket, 0.0, -4.0, p, h.context());
    CHECK(wallLines(blocked) == 0);
    CHECK(blocked.warnings ==
          std::vector<std::string>{"lead-in/out removed where it would gouge the part",
                                   "vertical lead-in/out removed where it would gouge the part"});
}

TEST_CASE("a contour's leads keep off the rest of the part (#656)",
          "[strategies][contour][leads]") {
    Harness h(tooling::makeFlatEndMill(1, 10.0, 30.0, 70.0));
    const geom2d::Regions block{{geom2d::Polyline::rectangle({0, 0}, {100, 60}), {}}};
    // A wall standing 12 mm in front of the block's long front side: the tool goes between them,
    // its leads do not. (The tool's tip at a position of its centre.)
    const auto wall = [](double from, double to) {
        return [from, to](const Vec2& q) {
            const double dx = std::max({from - q.x(), q.x() - to, 0.0});
            const double dy = std::max({-30.0 - q.y(), q.y() + 12.0, 0.0});
            return std::hypot(dx, dy) < 4.99 ? 0.0 : -20.0;
        };
    };
    const auto leadsClear = [](const toolpath::Toolpath& tp,
                               const std::function<double(const Vec2&)>& tip) {
        Vec3 pos = tp.start;
        bool clear = true;
        for (const auto& m : tp.moves) {
            if (m.kind != MoveKind::Rapid) {
                const std::vector<Vec3> ends = m.isArc()
                                                   ? toolpath::sampleArc(pos, m, 1e-3)
                                                   : std::vector<Vec3>{0.5 * (pos + m.end), m.end};
                for (const Vec3& q : ends) {
                    clear = clear && tip(q.head<2>()) <= q.z() + 0.02;
                }
            }
            pos = m.end;
        }
        return clear;
    };
    const auto smaller = [](const toolpath::Toolpath& tp) {
        return std::any_of(tp.warnings.begin(), tp.warnings.end(), [](const std::string& w) {
            return w.find("made smaller") != std::string::npos ||
                   w.find("removed") != std::string::npos;
        });
    };
    ContourParams p;
    CHECK_FALSE(leadsClear(contour(block, 0.0, -10.0, p, h.context()), wall(-50, 150)));
    p.partTip = wall(-50.0, 150.0);
    SECTION("the start moves to where the leads fit as set") {
        const auto tp = contour(block, 0.0, -10.0, p, h.context());
        CHECK(leadsClear(tp, p.partTip));
        CHECK_FALSE(smaller(tp));
    }
    SECTION("a picked start stays and its leads are made smaller") {
        p.start = Vec2(50.0, 0.0);
        const auto tp = contour(block, 0.0, -10.0, p, h.context());
        CHECK(leadsClear(tp, p.partTip));
        CHECK(smaller(tp));
        // On the front side still.
        const auto cut = std::find_if(tp.moves.begin(), tp.moves.end(),
                                      [](const auto& m) { return m.feedClass == FeedClass::Cut; });
        REQUIRE(cut != tp.moves.end());
        CHECK_THAT(std::prev(cut)->end.y(), WithinAbs(-5.0, 1e-3));
    }
    SECTION("where they fit nowhere, they are made smaller") {
        p.partTip = [](const Vec2& q) {
            return q.x() < -7.0 || q.x() > 107.0 || q.y() < -7.0 || q.y() > 67.0 ? 0.0 : -20.0;
        };
        const auto tp = contour(block, 0.0, -10.0, p, h.context());
        CHECK(leadsClear(tp, p.partTip));
        CHECK(smaller(tp));
    }
    SECTION("the tabs are placed from the new start") {
        p.tabs.enabled = true;
        p.tabs.count = 4;
        p.tabs.width = 5.0;
        p.tabs.height = 2.0;
        const auto tp = contour(block, 0.0, -10.0, p, h.context());
        CHECK(leadsClear(tp, p.partTip));
        CHECK_FALSE(smaller(tp));
        CHECK(runsAt(tp, -8.0).size() == 4);
    }
    SECTION("an open contour has no other start") {
        OpenContour open;
        open.path = geom2d::Polyline::fromPoints({{0, 0}, {100, 0}}, false);
        open.left = false;
        const auto tp = openContour(open, 0.0, -10.0, p, h.context());
        CHECK(leadsClear(tp, p.partTip));
        CHECK(smaller(tp));
    }
}

TEST_CASE("straight down beside a square tab is at the plunge feed (#656)",
          "[strategies][contour][tabs]") {
    Harness h(tooling::makeFlatEndMill(1, 10.0, 30.0, 70.0));
    const geom2d::Regions block{{geom2d::Polyline::rectangle({0, 0}, {100, 60}), {}}};
    ContourParams p;
    p.verticalLeadIn = 0.0;
    p.verticalLeadOut = 0.0;
    p.tabs.enabled = true;
    p.tabs.count = 4;
    p.tabs.width = 5.0;
    p.tabs.height = 2.0;
    const Context ctx = h.context();
    REQUIRE(ctx.feeds.plunge != ctx.feeds.cut);
    const auto tp = contour(block, 0.0, -10.0, p, ctx);
    Vec3 pos = tp.start;
    int down = 0, up = 0;
    for (const auto& m : tp.moves) {
        if (m.kind == MoveKind::Linear && (m.end.head<2>() - pos.head<2>()).norm() < 1e-9) {
            if (std::abs(pos.z() + 8.0) < 1e-9 && std::abs(m.end.z() + 10.0) < 1e-9) {
                ++down;
                CHECK(m.feedClass == FeedClass::Plunge);
                CHECK(m.feedRate == ctx.feeds.plunge);
            } else if (std::abs(pos.z() + 10.0) < 1e-9 && std::abs(m.end.z() + 8.0) < 1e-9) {
                ++up;
                CHECK(m.feedRate == ctx.feeds.cut);
            }
        }
        pos = m.end;
    }
    CHECK(down == 4);
    CHECK(up == 4);
}

TEST_CASE("a contour cuts straight walls exactly straight (#656)", "[strategies][contour]") {
    Harness h(tooling::makeFlatEndMill(1, 10.0, 30.0, 70.0));
    const double b = std::tan(kPi / 8.0);
    // 100 x 60 with corners of 8.
    const geom2d::Regions block{{geom2d::Polyline({{{8, 0}, 0.0},
                                                   {{92, 0}, b},
                                                   {{100, 8}, 0.0},
                                                   {{100, 52}, b},
                                                   {{92, 60}, 0.0},
                                                   {{8, 60}, b},
                                                   {{0, 52}, 0.0},
                                                   {{0, 8}, b}},
                                                  true),
                                 {}}};
    for (const ContourSide side : {ContourSide::Outside, ContourSide::Inside}) {
        ContourParams p;
        p.side = side;
        const auto tp = contour(block, 0.0, -10.0, p, h.context());
        Vec3 pos = tp.start;
        int walls = 0;
        for (const auto& m : tp.moves) {
            const Vec2 d = (m.end - pos).head<2>();
            if (m.feedClass == FeedClass::Cut && m.kind == MoveKind::Linear && d.norm() > 10.0) {
                ++walls;
                CHECK(std::min(std::abs(d.x()), std::abs(d.y())) < 1e-5);
            }
            pos = m.end;
        }
        CHECK(walls == 5); // one of them in two, from the start
    }
}

TEST_CASE("In control's lead line starts long enough for its tool (#656)",
          "[strategies][contour][params]") {
    const tooling::Tool tool = tooling::makeFlatEndMill(1, 10.0, 30.0, 70.0);
    const auto line = [&](const Json& values) {
        return contourParams(values, tool, nullptr).leadLength;
    };
    CHECK(line(Json::object()) == 0.0);
    CHECK(line(Json{{"compensation", "wear"}}) == 0.0);
    CHECK(line(Json{{"compensation", "inverse_wear"}}) == 0.0);
    CHECK_THAT(line(Json{{"compensation", "control"}}), WithinAbs(5.5, 1e-12));
    CHECK(line(Json{{"compensation", "control"}, {"lead_length", 0.0}}) == 0.0);
    CHECK(line(Json{{"compensation", "control"}, {"lead_length", 7.0}}) == 7.0);
}
