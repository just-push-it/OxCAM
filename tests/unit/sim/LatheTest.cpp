// SPDX-FileCopyrightText: OxCAM contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#include <ocam/geom2d/Clip.hpp>
#include <ocam/sim/Lathe.hpp>
#include <ocam/sim/Simulate.hpp>
#include <ocam/sim/Surface.hpp>
#include <ocam/strategies/Turning.hpp>
#include <ocam/tooling/TurningHolder.hpp>

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_floating_point.hpp>
#include <catch2/matchers/catch_matchers_string.hpp>

#include <algorithm>
#include <cmath>

using namespace ocam;
using namespace ocam::sim;
using Catch::Approx;
using Catch::Matchers::WithinAbs;
using geom2d::Polyline;
using geom2d::Regions;

namespace {

Regions rect(double z0, double z1, double r0, double r1) {
    return {{Polyline::rectangle(Vec2(z0, r0), Vec2(z1, r1)), {}}};
}

double meshCoord(float value) {
    return static_cast<double>(value);
}

double meshVolume(const DisplayMesh& mesh) {
    double sum = 0.0;
    for (std::size_t t = 0; t + 2 < mesh.indices.size(); t += 3) {
        const auto& a = mesh.positions[mesh.indices[t]];
        const auto& b = mesh.positions[mesh.indices[t + 1]];
        const auto& c = mesh.positions[mesh.indices[t + 2]];
        const double ax = meshCoord(a[0]);
        const double ay = meshCoord(a[1]);
        const double az = meshCoord(a[2]);
        const double bx = meshCoord(b[0]);
        const double by = meshCoord(b[1]);
        const double bz = meshCoord(b[2]);
        const double cx = meshCoord(c[0]);
        const double cy = meshCoord(c[1]);
        const double cz = meshCoord(c[2]);
        sum +=
            (ax * (by * cz - bz * cy) + ay * (bz * cx - bx * cz) + az * (bx * cy - by * cx)) / 6.0;
    }
    return sum;
}

/// Stepped shaft: radius 10 for z in [-30, 0], radius 15 for z in [-80, -30].
Regions steppedShaft() {
    return geom2d::unite(rect(-30, 0, 0, 10), rect(-80, -30, 0, 15));
}

struct Bench {
    tooling::Tool tool;
    CancelToken cancel;
    NullProgress progress;
    strategies::Context context() {
        strategies::Feeds f;
        f.spindle = 1000.0 / 60.0;
        f.cut = 0.2 * f.spindle;
        f.plunge = 0.1 * f.spindle;
        f.lead = f.cut;
        f.partOffEnd = 0.1 * f.spindle;
        return strategies::Context{tool, f, {}, 0.002, cancel, progress};
    }
};

tooling::Tool insert(tooling::ToolType type, int number = 1) {
    tooling::Tool t = tooling::makeDefaultTool(type, number);
    t.insert.noseRadius = 0.8;
    t.insert.shape = "C";
    t.insert.inscribedCircle = 12.7;
    if (type == tooling::ToolType::GroovingInsert || type == tooling::ToolType::PartingInsert) {
        t.insert.width = 3.0;
        t.insert.noseRadius = 0.2;
    }
    if (type == tooling::ToolType::ThreadingInsert) {
        t.insert.threadPitch = 1.5;
    }
    return t;
}

double area(const Regions& r) {
    return geom2d::totalArea(r);
}

/// Part material the stock no longer covers (gouges) and stock outside the part (left over).
std::pair<double, double> deviation(const LatheStock& stock, const Regions& part) {
    const double gouge = area(geom2d::subtract(part, stock.profile(), {1e-4}));
    const double excess = area(geom2d::subtract(stock.profile(), part, {1e-4}));
    return {gouge, excess};
}

void run(LatheStock& stock, const tooling::Tool& tool, const toolpath::Toolpath& tp) {
    const auto side =
        tp.tipQuadrant == 2 ? tooling::TurningSide::Inside : tooling::TurningSide::Outside;
    simulateTurning(stock, tooling::turningShape(tool, side).outline, tp);
}

} // namespace

TEST_CASE("an ISO holder's angles reach the toolpath", "[sim][lathe][turning]") {
    using namespace strategies;
    // A shaft with a shoulder behind a Ø20 neck, front at z = 0.
    const Regions part{{geom2d::Polyline::fromPoints({Vec2(-60, 0), Vec2(-60, 15), Vec2(-30, 15),
                                                      Vec2(-30, 10), Vec2(0, 10), Vec2(0, 0)},
                                                     true),
                        {}}};
    const LatheStock bar = LatheStock::cylinder(-60, 1, 16);
    auto toolIn = [](const char* code) {
        tooling::Tool t = tooling::makeDefaultTool(tooling::ToolType::TurningInsert, 1);
        t.insert.noseRadius = 0.4;
        tooling::fitToHolder(t, tooling::makeTurningHolder(*tooling::parseDesignation(code)));
        t.insert.noseRadius = 0.4;
        return t;
    };
    auto generated = [&](const tooling::Tool& t, auto strategy, auto params) {
        CancelToken cancel;
        NullProgress progress;
        const Context ctx{t, {10.0, 5.0, 10.0, 10.0, 1000.0 / 60.0}, {}, 0.01, cancel, progress};
        return strategy(TurnGeometry{part, bar.profile()}, params, ctx);
    };
    SECTION("95 degrees reaches the shoulder") {
        const tooling::Tool t = toolIn("PCLNR 2525M 12");
        TurnFinishParams finish;
        LatheStock stock = bar;
        run(stock, t, generated(t, turnFinish, finish));
        CHECK(deviation(stock, part).first < 0.01);
    }
    SECTION("45 degrees stays off the shoulder and leaves its corner") {
        const tooling::Tool t = toolIn("PSSNR 2525M 12");
        TurnRoughParams rough;
        rough.depthOfCut = 1.0;
        rough.stockToLeaveX = 0.0;
        rough.stockToLeaveZ = 0.0;
        LatheStock roughed = bar;
        run(roughed, t, generated(t, turnRough, rough));
        CHECK(deviation(roughed, part).first < 0.01);
        TurnFinishParams finish;
        LatheStock finished = bar;
        run(finished, t, generated(t, turnFinish, finish));
        CHECK(deviation(finished, part).first < 0.01);
        // The 45 degree corner the leading edge cannot reach: about 5 x 5 / 2.
        CHECK(deviation(finished, part).second > 10.0);
        // It cannot face: the side edge would cut into the face.
        CHECK_THROWS_WITH(generated(t, turnFace, TurnFaceParams{}),
                          Catch::Matchers::ContainsSubstring("45.0°"));
    }
    SECTION("a holder for facing does not turn along Z") {
        const tooling::Tool t = toolIn("PSKNR 2525M 12");
        CHECK_NOTHROW(generated(t, turnFace, TurnFaceParams{}));
        CHECK_THROWS_WITH(generated(t, turnFinish, TurnFinishParams{}),
                          Catch::Matchers::ContainsSubstring("end edge"));
    }
}

TEST_CASE("axisymmetric stock volumes and dexel conversion", "[sim][lathe]") {
    LatheStock bar = LatheStock::cylinder(-80, 0, 15);
    CHECK(bar.volume() == Approx(kPi * 225.0 * 80.0).epsilon(1e-9));
    LatheStock tube = LatheStock::cylinder(-50, 0, 20, 8);
    CHECK(tube.volume() == Approx(kPi * (400.0 - 64.0) * 50.0).epsilon(1e-9));
    const Regions shaft = steppedShaft();
    const double expected = kPi * (100.0 * 30.0 + 225.0 * 50.0);
    CHECK(revolvedVolume(shaft) == Approx(expected).epsilon(1e-9));
    const Stock dexel = Stock::fromRevolvedProfile(shaft, 0.1);
    CHECK(dexel.volume() == Approx(expected).epsilon(0.005));
    CHECK(dexel.grid(0).volume() == Approx(expected).epsilon(0.005));
    CHECK(dexel.grid(1).volume() == Approx(expected).epsilon(0.005));
}

TEST_CASE("the deepest gouge and the thickest stock left lie anywhere in them (#652)",
          "[sim][lathe][depth]") {
    constexpr double tol = 0.02;
    // A shoulder facing +z at z = 0, from a 10 mm radius out to 20.
    const Regions shoulder = geom2d::unite(rect(-30, 0, 0, 20), rect(-30, 30, 0, 10));
    SECTION("nothing cut") {
        const Comparison c = compareProfile(shoulder, shoulder, tol);
        CHECK_FALSE(c.hasGouges());
        CHECK(c.maxGouge == 0.0);
        CHECK(c.maxExcess == 0.0);
    }
    SECTION("an even undercut") {
        const Regions stock = geom2d::subtract(shoulder, rect(5, 20, 9.7, 11));
        CHECK_THAT(compareProfile(stock, shoulder, tol).maxGouge, WithinAbs(0.3, 1e-3));
    }
    SECTION("a corner cut off") {
        // Legs of 1.713 along the face and 0.33 along the diameter. The deepest place on the cut
        // is as far from the one as from the other: 1.713 x 0.33 / (1.713 + 0.33).
        const Regions cut{{Polyline::fromPoints(
                               {Vec2(0.0, 20.0), Vec2(-0.33, 20.0), Vec2(0.0, 20.0 - 1.713)}, true),
                           {}}};
        const Comparison c = compareProfile(geom2d::subtract(shoulder, cut), shoulder, tol);
        CHECK_THAT(c.maxGouge, WithinAbs(0.2767, 1e-3));
        CHECK(c.gougeRays == 1);
    }
    SECTION("a flat cut across a ball") {
        // A ball of radius 10 turned down to 9.5 over its middle: 0.5 at the top, none at the ends.
        Regions ball{{Polyline::circle(Vec2(0, 0), 10.0), {}}};
        ball = geom2d::intersect(ball, rect(-20, 20, 0, 20), {1e-4});
        const Regions stock = geom2d::subtract(ball, rect(-20, 20, 9.5, 20));
        CHECK_THAT(compareProfile(stock, ball, tol).maxGouge, WithinAbs(0.5, 1e-3));
    }
    SECTION("cut short through the center") {
        // 5 mm of a 10 mm radius gone: the axis is no surface to measure from.
        const Regions bar = rect(-30, 0, 0, 10);
        CHECK_THAT(compareProfile(rect(-30, -5, 0, 10), bar, tol).maxGouge, WithinAbs(5.0, 1e-3));
    }
    SECTION("a groove still full") {
        // 3 mm wide and 10 deep: its middle is 1.5 from either wall.
        const Regions part = geom2d::subtract(rect(-30, 0, 0, 20), rect(-16.7, -13.7, 10, 21));
        const Comparison c = compareProfile(rect(-30, 0, 0, 20), part, tol);
        CHECK_THAT(c.maxExcess, WithinAbs(1.5, 1e-3));
        CHECK(c.maxGouge == 0.0);
    }
    SECTION("a rim gone whole, thicker than what carries it") {
        // Deepest inside it, not on its outline: a 6 x 6 rim on a 2 mm web.
        const Regions rim = rect(-3, 3, 20, 26);
        const Regions part = geom2d::unite(rect(-1, 1, 5, 21), rim);
        const Comparison c = compareProfile(geom2d::subtract(part, rim), part, tol);
        // At the rim's middle, 3 from both sides and from the outside.
        CHECK_THAT(c.maxGouge, WithinAbs(3.0, 1e-3));
    }
}

TEST_CASE("a turning move cut in parts removes what the whole move does", "[sim][lathe]") {
    // Playback shows a move part by part: each part is the rest of the move from where the
    // previous one got to, cut short.
    const auto outline = tooling::turningShape(insert(tooling::ToolType::TurningInsert)).outline;
    toolpath::Toolpath path;
    path.tipQuadrant = 3;
    path.start = Vec3(14, 0, 2);
    toolpath::Move line;
    line.end = Vec3(14, 0, -30);
    line.feedRate = 1.0;
    toolpath::Move arc = line;
    arc.kind = toolpath::MoveKind::ArcCW;
    arc.plane = toolpath::ArcPlane::ZX;
    arc.center = Vec3(17, 0, -30);
    arc.end = Vec3(17, 0, -33);
    path.moves = {line, arc};
    LatheStock whole = LatheStock::cylinder(-80, 0, 15);
    LatheStock parts = whole;
    simulateTurning(whole, outline, path);
    for (std::size_t k = 0; k < path.moves.size(); ++k) {
        const toolpath::Move& m = path.moves[k];
        double t0 = 0.0;
        for (const double t1 : {0.3, 0.7, 1.0}) {
            toolpath::Toolpath piece;
            piece.start = toolPositionAt(path, k);
            Vec3 axis = toolpath::axisBefore(path, k);
            if (t0 > 0.0) {
                const auto head = toolpath::partialMove(piece.start, axis, m, t0);
                REQUIRE(head);
                piece.start = head->end;
                axis = head->axis;
            }
            const auto rest = toolpath::partialMove(piece.start, axis, m, (t1 - t0) / (1.0 - t0));
            REQUIRE(rest);
            piece.moves.push_back(*rest);
            simulateTurning(parts, outline, piece);
            t0 = t1;
        }
    }
    CHECK(whole.volume() < LatheStock::cylinder(-80, 0, 15).volume() - 1000.0);
    // Up to slivers where the arc is sampled at other points (a few hundredths of a micron).
    CHECK(area(geom2d::subtract(whole.profile(), parts.profile(), {1e-4})) < 1e-2);
    CHECK(area(geom2d::subtract(parts.profile(), whole.profile(), {1e-4})) < 1e-2);
}

TEST_CASE("face, rough and finish turning bring a bar to the part", "[sim][lathe]") {
    const Regions part = steppedShaft();
    const Regions stockProfile = rect(-82, 2, 0, 17);
    Bench b{insert(tooling::ToolType::TurningInsert)};
    const strategies::TurnGeometry g{part, stockProfile};
    LatheStock stock(stockProfile);

    strategies::TurnFaceParams face;
    face.depthOfCut = 1.0;
    const auto faced = strategies::turnFace(g, face, b.context());
    CHECK(faced.warnings.empty());
    run(stock, b.tool, faced);
    // The front is at z = 0 now.
    geom2d::Aabb2 sb;
    for (const auto& r : stock.profile()) {
        sb.extend(r.bounds());
    }
    CHECK_THAT(sb.max.x(), WithinAbs(0.0, 1e-3));

    strategies::TurnRoughParams rough;
    rough.depthOfCut = 2.0;
    rough.stockToLeaveX = 0.6;
    rough.stockToLeaveZ = 0.3;
    strategies::TurnGeometry afterFacing = g;
    afterFacing.left = stock.profile();
    const auto roughed = strategies::turnRough(afterFacing, rough, b.context());
    CHECK(roughed.warnings.empty());
    run(stock, b.tool, roughed);
    auto [gouge, excess] = deviation(stock, part);
    INFO("after roughing: gouge " << gouge << ", excess " << excess);
    CHECK(gouge < 1e-3);
    // The allowance along the profile, plus the 2 mm of bar behind the part (not parted off).
    CHECK(excess < 0.3 * (80.0 + 5.0) + 2.0 * 17.0 + 5.0);

    strategies::TurnFinishParams finish;
    // Finishing works on what roughing left.
    const auto finished = strategies::turnFinish({part, stock.profile()}, finish, b.context());
    CHECK(finished.warnings.empty());
    run(stock, b.tool, finished);
    std::tie(gouge, excess) = deviation(stock, part);
    INFO("after finishing: gouge " << gouge << ", excess " << excess);
    CHECK(gouge < 1e-3);
    // Only the nose-radius fillet in the inside corner of the shoulder stays: r^2 (1 - pi/4),
    // plus the stock behind the part (not parted off) beyond z = -80.
    const double fillet = 0.8 * 0.8 * (1.0 - kPi / 4.0);
    const double behind = 2.0 * 17.0;
    CHECK(excess < fillet + behind + 0.2);
    CHECK(excess > behind - 2.0); // the nose reaches 0.8 mm behind the part's end
}

TEST_CASE("nose-radius compensation on a taper and a radius", "[sim][lathe]") {
    // A 20 degree taper from r = 6 at the front to r = 12 (6 / tan 20 = 16.48 long), then a
    // cylinder.
    const Regions part = geom2d::unite(
        Regions{{Polyline::fromPoints({Vec2(-16.48, 0), Vec2(0, 0), Vec2(0, 6), Vec2(-16.48, 12)},
                                      true),
                 {}}},
        rect(-60, -16.48, 0, 12));
    const Regions stockProfile = rect(-62, 0, 0, 14);
    Bench b{insert(tooling::ToolType::TurningInsert)};
    b.tool.insert.shape = "D"; // 55 degree: clears the taper's flank
    const strategies::TurnGeometry g{part, stockProfile};
    LatheStock stock(stockProfile);
    strategies::TurnRoughParams rough;
    rough.depthOfCut = 1.5;
    rough.stockToLeaveX = 0.4;
    rough.stockToLeaveZ = 0.2;
    run(stock, b.tool, strategies::turnRough(g, rough, b.context()));
    run(stock, b.tool, strategies::turnFinish(g, {}, b.context()));
    const auto [gouge, excess] = deviation(stock, part);
    INFO("gouge " << gouge << ", excess " << excess);
    CHECK(gouge < 1e-3);
    // Behind the part: 2 x 14; on the taper nothing should remain (compensated path).
    CHECK(excess < 2.0 * 14.0 + 0.1);
}

TEST_CASE("in the control, the finish program lies on the taper itself", "[sim][lathe]") {
    // A cone from radius 10 at the front to 15 at Z-10, then a cylinder.
    const Regions part{
        {geom2d::Polyline::fromPoints(
             {Vec2(-40, 0), Vec2(0, 0), Vec2(0, 10), Vec2(-10, 15), Vec2(-40, 15)}, true),
         {}}};
    const Regions stockProfile = rect(-40, 0, 1, 16);
    Bench b{insert(tooling::ToolType::TurningInsert)};
    strategies::TurnFinishParams inControl;
    inControl.inControl = true;
    const auto tp = strategies::turnFinish({part, stockProfile}, inControl, b.context());
    CHECK(tp.compensation == toolpath::Compensation::Right);
    // The sharp profile's corner is on the program; in the computer the nose is offset off it.
    const auto hasCorner = [](const toolpath::Toolpath& path) {
        return std::any_of(path.moves.begin(), path.moves.end(), [](const toolpath::Move& m) {
            return std::abs(m.end.z() + 10.0) < 1e-3 && std::abs(m.end.x() - 15.0) < 1e-3;
        });
    };
    CHECK(hasCorner(tp));
    const auto computed = strategies::turnFinish({part, stockProfile}, {}, b.context());
    CHECK(computed.compensation == toolpath::Compensation::None);
    CHECK_FALSE(hasCorner(computed));
    // Outside mirrored: the side swaps with the direction.
    strategies::TurnFinishParams away = inControl;
    away.awayFromChuck = true;
    away.zRange = strategies::TurnZRange{-5.0, -40.0};
    const auto back = strategies::turnFinish({part, rect(-40, 0, 1, 16)}, away, b.context());
    CHECK(back.compensation == toolpath::Compensation::Left);
    strategies::TurnFinishParams bore = inControl;
    bore.side = tooling::TurningSide::Inside;
    const Regions tube{{geom2d::Polyline::rectangle(Vec2(-40, 5), Vec2(0, 15)), {}}};
    CHECK(strategies::turnFinish({tube, rect(-40, 4, 1, 16)}, bore, b.context()).compensation ==
          toolpath::Compensation::Left);
}

TEST_CASE("grooving clears a recess", "[sim][lathe]") {
    const Regions part = geom2d::subtract(rect(-60, 0, 0, 15), rect(-25, -15, 10, 16));
    const Regions stockProfile = rect(-60, 0, 0, 15);
    Bench b{insert(tooling::ToolType::GroovingInsert)};
    const auto tp = strategies::turnGroove({part, stockProfile}, {}, b.context());
    CHECK(tp.warnings.empty());
    LatheStock stock(stockProfile);
    run(stock, b.tool, tp);
    const auto [gouge, excess] = deviation(stock, part);
    INFO("gouge " << gouge << ", excess " << excess);
    CHECK(gouge < 1e-3);
    CHECK(excess < 0.2); // the insert's small corner radii in the groove corners
    CHECK(stock.volume() == Approx(revolvedVolume(part)).epsilon(1e-3));
}

TEST_CASE("a thread cut beside the profile", "[sim][lathe]") {
    const double lead = 1.5;
    const double depth = 0.92;
    const double radius = 10.0;
    const LatheStock bar = LatheStock::cylinder(-40, 0, radius);
    const tooling::Tool tool = insert(tooling::ToolType::ThreadingInsert);
    const geom2d::Polyline shape = tooling::turningShape(tool).outline;
    const double tip = radius - depth;
    const auto pass = [&](LatheStock& s, double from, double to, double t0 = 0.0, double t1 = 1.0) {
        s.cutThread(shape, Vec2(from, tip), Vec2(to, tip), lead, t0, t1);
    };
    const auto mesh = [](const LatheStock& s) {
        return latheStockMesh(s, 0.005, {}, {});
    };
    LatheStock cut = bar;
    pass(cut, -5.0, -30.0);
    SECTION("the profile stays, the volume goes") {
        CHECK(cut.profile().size() == bar.profile().size());
        CHECK(revolvedVolume(cut.profile()) == Approx(bar.volume()));
        CHECK(cut.volume() < bar.volume());
        // A form's area around the helix, by Pappus: the outline below the surface.
        geom2d::Aabb2 box = shape.bounds();
        (void)box;
        const double removed = bar.volume() - cut.volume();
        const double width = 2.0 * depth * std::tan(degToRad(30.0));
        const double area = 0.5 * width * depth;
        const double pappus = area * 2.0 * kPi * (radius - depth / 3.0) * (25.0 / lead);
        CHECK(removed == Approx(pappus).epsilon(0.2));
    }
    SECTION("drawn, it holds the volume, and is as deep as the pass") {
        const DisplayMesh m = mesh(cut);
        REQUIRE(m.triangleCount() > 1000);
        CHECK(meshVolume(m) == Approx(cut.volume()).epsilon(0.003));
        double lowest = 1e9, highest = 0.0;
        for (const auto& v : m.positions) {
            if (v[2] < -1.0f && v[2] > -39.0f) {
                const double r = std::hypot(meshCoord(v[0]), meshCoord(v[1]));
                lowest = std::min(lowest, r);
                highest = std::max(highest, r);
            }
        }
        CHECK(lowest == Approx(tip).margin(tool.insert.noseRadius + 0.01));
        CHECK(lowest >= tip - 1e-3);
        CHECK(highest == Approx(radius).margin(1e-3));
    }
    SECTION("the groove follows the helix") {
        // Going towards the chuck with the spindle forward cuts a right-hand thread: along the
        // groove's bottom, z - lead * angle / (2 pi) stays the same, a lead apart.
        const DisplayMesh m = mesh(cut);
        int checked = 0;
        for (const auto& v : m.positions) {
            const double r = std::hypot(meshCoord(v[0]), meshCoord(v[1]));
            if (r < tip + 1e-3 && v[2] < -8.0f && v[2] > -27.0f) {
                const double angle = std::atan2(meshCoord(v[1]), meshCoord(v[0]));
                const double s = (meshCoord(v[2]) - lead * angle / (2.0 * kPi) + 5.0) / lead;
                CHECK(std::abs(s - std::round(s)) * lead < 0.3);
                ++checked;
            }
        }
        CHECK(checked > 50);
        CHECK(cut.threads().front().turn > 0.0);
        // The other way round, a left-hand one.
        LatheStock left = bar;
        pass(left, -30.0, -5.0);
        CHECK(left.threads().front().turn < 0.0);
        CHECK(left.volume() == Approx(cut.volume()).epsilon(0.02));
    }
    SECTION("the deepest pass decides, and a shallower one adds nothing") {
        LatheStock two = cut;
        two.cutThread(shape, Vec2(-5.0, tip + 0.4), Vec2(-30.0, tip + 0.4), lead);
        CHECK(two.threads().size() == 2);
        CHECK(two.volume() == Approx(cut.volume()).epsilon(1e-6));
    }
    SECTION("a pass cut part by part is the pass") {
        LatheStock parts = bar;
        pass(parts, -5.0, -30.0, 0.0, 0.25);
        const double quarter = parts.volume();
        CHECK(quarter < bar.volume());
        CHECK(quarter > cut.volume());
        pass(parts, -5.0, -30.0, 0.25, 0.75);
        pass(parts, -5.0, -30.0, 0.75, 1.0);
        CHECK(parts.threads().size() == 1);
        CHECK(parts.volume() == Approx(cut.volume()).epsilon(1e-9));
    }
    SECTION("turning afterwards takes the thread with it") {
        LatheStock turned = cut;
        turned.subtract(rect(-45, 5, 8.0, 20.0));
        CHECK(turned.volume() == Approx(kPi * 64.0 * 40.0).epsilon(1e-3));
    }
    SECTION("a fine pitch is as exact as a coarse one") {
        const double fine = 0.5;
        const double fineDepth = 0.31;
        LatheStock f = bar;
        f.cutThread(shape, Vec2(-5.0, radius - fineDepth), Vec2(-30.0, radius - fineDepth), fine);
        const DisplayMesh m = mesh(f);
        double lowest = 1e9;
        for (const auto& v : m.positions) {
            if (v[2] < -6.0f && v[2] > -29.0f) {
                lowest = std::min(lowest, std::hypot(meshCoord(v[0]), meshCoord(v[1])));
            }
        }
        CHECK(lowest >= radius - fineDepth - 1e-3);
        CHECK(meshVolume(m) == Approx(f.volume()).epsilon(0.003));
    }
    SECTION("inside a bore") {
        LatheStock tube = LatheStock::cylinder(-40, 0, 20.0, 8.0);
        const tooling::TurningShape inside =
            tooling::turningShape(tool, tooling::TurningSide::Inside);
        tube.cutThread(inside.outline, Vec2(-5.0, 8.8), Vec2(-30.0, 8.8), lead);
        CHECK(tube.volume() < LatheStock::cylinder(-40, 0, 20.0, 8.0).volume());
        const DisplayMesh m = mesh(tube);
        CHECK(meshVolume(m) == Approx(tube.volume()).epsilon(0.003));
        double widest = 0.0;
        for (const auto& v : m.positions) {
            const double r = std::hypot(meshCoord(v[0]), meshCoord(v[1]));
            if (r < 12.0) {
                widest = std::max(widest, r);
            }
        }
        CHECK(widest == Approx(8.8).margin(1e-3));
    }
    SECTION("two threads over one surface are one surface") {
        LatheStock crossed = cut;
        pass(crossed, -30.0, -5.0); // a left-hand one over the right-hand one
        const DisplayMesh m = mesh(crossed);
        CHECK(crossed.volume() < cut.volume());
        CHECK(meshVolume(m) == Approx(crossed.volume()).epsilon(0.03));
    }
    SECTION("flipped with its setup it keeps its hand") {
        LatheStock turnedOver(bar.profile());
        Transform3 flip = Transform3::Identity();
        flip.linear() = Eigen::AngleAxisd(kPi, Vec3::UnitX()).toRotationMatrix();
        flip.translation() = Vec3(0, 0, -40);
        turnedOver.takeCuts(cut, flip);
        REQUIRE(turnedOver.threads().size() == 1);
        CHECK(turnedOver.threads().front().turn == cut.threads().front().turn);
        CHECK(turnedOver.threads().front().from.x() == Approx(-35.0));
        CHECK(turnedOver.volume() == Approx(cut.volume()).epsilon(0.01));
    }
}

TEST_CASE("a thread takes material off the dexels only where its insert went (#391)",
          "[sim][lathe][simulation]") {
    // The adapter of #391 as turned: a groove's floor at radius 16 behind an M36x2 thread, in a
    // bar of radius 32.5 left for the chuck. Some Z rays run along the groove's floor, between
    // the circle and the chords its mesh draws, and read the thread's mesh wrong.
    const auto band = [](double z0, double z1, double r) {
        return geom2d::Region{Polyline::rectangle(Vec2(z0, 0.0), Vec2(z1, r)), {}};
    };
    const Regions profile = geom2d::unite({band(-123.0, -78.0, 32.5), band(-78.0, -20.0, 20.0),
                                           band(-20.0, -16.0, 16.0), band(-16.0, 0.0, 18.0)},
                                          {}, {1e-4});
    LatheStock stock(profile);
    const tooling::Tool tool = insert(tooling::ToolType::ThreadingInsert);
    const Polyline shape = tooling::turningShape(tool).outline;
    for (const double depth : {0.6, 1.0, 1.2268}) {
        stock.cutThread(shape, Vec2(6.0, 18.0 - depth), Vec2(-14.0, 18.0 - depth), 2.0);
    }
    const double resolution = 0.2;
    const Stock plain = Stock::fromRevolvedProfile(profile, resolution, false);
    const Stock threaded = latheStockDexels(stock, resolution, false);
    const DexelGrid& a = plain.grid(2);
    const DexelGrid& b = threaded.grid(2);
    REQUIRE(a.nu() == b.nu());
    REQUIRE(a.nv() == b.nv());
    // Inside the thread's root (radius 16.77, less a ray spacing), no ray changes; at the
    // thread, some do.
    std::size_t inside = 0, changed = 0, cut = 0;
    for (int j = 0; j < a.nv(); ++j) {
        for (int i = 0; i < a.nu(); ++i) {
            const double r = std::hypot(a.u(i), a.v(j));
            if (r < 16.5) {
                ++inside;
                changed += a.ray(i, j) == b.ray(i, j) ? 0 : 1;
            } else if (r < 18.0 && a.ray(i, j) != b.ray(i, j)) {
                ++cut;
            }
        }
    }
    CHECK(inside > 10000);
    CHECK(changed == 0);
    CHECK(cut > 100);
}

TEST_CASE("a hole beside the profile", "[sim][lathe]") {
    const double radius = 15.0;
    const LatheStock bar = LatheStock::cylinder(-40, 0, radius);
    const std::vector<Vec2> flat{{0.0, 3.0}, {100.0, 3.0}};
    SECTION("a blind hole in the front face, off the axis") {
        LatheStock s = bar;
        s.cutHole({Vec3(8, 0, -10), Vec3::UnitZ(), 40.0, flat});
        const double expected = bar.volume() - kPi * 9.0 * 10.0;
        CHECK(s.volume() == Approx(expected).epsilon(0.01));
        const DisplayMesh m = latheStockMesh(s, 0.005, {}, {});
        CHECK(meshVolume(m) == Approx(expected).epsilon(0.01));
        // Nothing of the surface is left inside the hole above its bottom.
        for (const auto& v : m.positions) {
            if (v[2] > -9.9f) {
                CHECK(std::hypot(v[0] - 8.0f, v[1]) > 2.99f);
            }
        }
    }
    SECTION("a cross hole, right through") {
        LatheStock s = bar;
        s.cutHole({Vec3(-20, 0, -20), Vec3::UnitX(), 40.0, flat});
        // A cylinder through a cylinder: about the diameter's length of it, a little less.
        const double removed = bar.volume() - s.volume();
        CHECK(removed == Approx(kPi * 9.0 * 30.0).epsilon(0.03));
        const DisplayMesh m = latheStockMesh(s, 0.005, {}, {});
        CHECK(meshVolume(m) == Approx(s.volume()).epsilon(0.01));
    }
    SECTION("the same hole deeper is one hole") {
        LatheStock s = bar;
        s.cutHole({Vec3(8, 0, -5), Vec3::UnitZ(), 35.0, flat});
        s.cutHole({Vec3(8, 0, -10), Vec3::UnitZ(), 40.0, flat});
        s.cutHole({Vec3(8, 0, -7), Vec3::UnitZ(), 37.0, flat});
        REQUIRE(s.holes().size() == 1);
        CHECK(s.holes().front().tip.z() == Approx(-10.0));
    }
    SECTION("no cuts: exactly the revolved profile") {
        const DisplayMesh a = latheStockMesh(bar, 0.005, {}, {});
        const DisplayMesh b = revolvedMesh(bar.profile(), 0.005, ProfileColour{});
        CHECK(a.positions == b.positions);
        CHECK(a.indices == b.indices);
    }
}

TEST_CASE("threading and parting off", "[strategies][lathe]") {
    const Regions part = rect(-40, 0, 0, 10);
    const Regions stockProfile = rect(-50, 0, 0, 10);
    {
        Bench b{insert(tooling::ToolType::ThreadingInsert)};
        strategies::TurnThreadParams p;
        p.length = 20.0;
        p.passes = 5;
        p.springPasses = 1;
        const auto tp = strategies::turnThread({part, stockProfile}, p, b.context());
        CHECK(tp.warnings.empty());
        CHECK(tp.surfaceSpeed == 0.0); // constant rpm for threads
        std::vector<double> radii;
        for (const auto& m : tp.moves) {
            if (m.pitch > 0.0) {
                CHECK(m.pitch == 1.5);
                CHECK_THAT(m.end.z(), WithinAbs(-20.0, 1e-9));
                radii.push_back(m.end.x());
            }
        }
        REQUIRE(radii.size() == 6);
        CHECK_THAT(radii.back(), WithinAbs(10.0 - 0.6134 * 1.5, 1e-9));
        CHECK_THAT(radii[radii.size() - 2], WithinAbs(radii.back(), 1e-12)); // spring pass
        for (std::size_t k = 1; k + 1 < radii.size(); ++k) {
            CHECK(radii[k] < radii[k - 1]);
        }
    }
    {
        Bench b{insert(tooling::ToolType::PartingInsert)};
        const auto tp = strategies::turnPartOff({part, stockProfile}, {}, b.context());
        double lowest = 1e9;
        for (const auto& m : tp.moves) {
            if (m.feedClass == toolpath::FeedClass::Cut) {
                CHECK_THAT(m.end.z(),
                           WithinAbs(-43.0, 1e-9)); // left corner: 3 mm insert behind -40
                lowest = std::min(lowest, m.end.x());
            }
        }
        CHECK_THAT(lowest, WithinAbs(-0.5, 1e-9));
        // The end of the cut runs at its own feed, which is no share of the cutting feed.
        strategies::Context ctx = b.context();
        ctx.feeds.partOffEnd = 0.07 * ctx.feeds.spindle;
        const auto ending = strategies::turnPartOff({part, stockProfile}, {}, ctx);
        std::vector<double> rates;
        for (const auto& m : ending.moves) {
            if (m.feedClass == toolpath::FeedClass::Cut) {
                rates.push_back(m.feedRate);
            }
        }
        REQUIRE(rates.size() == 2);
        CHECK(rates[0] == ctx.feeds.cut);
        CHECK(rates[1] == ctx.feeds.partOffEnd);
        // Without a distance nothing runs at it, so it need not be set.
        ctx.feeds.partOffEnd = 0.0;
        CHECK_THROWS_WITH(strategies::turnPartOff({part, stockProfile}, {}, ctx),
                          Catch::Matchers::ContainsSubstring("the part-off end feed of T1 is 0"));
        strategies::TurnPartOffParams straight;
        straight.slowDistance = 0.0;
        for (const auto& m : strategies::turnPartOff({part, stockProfile}, straight, ctx).moves) {
            if (m.feedClass == toolpath::FeedClass::Cut) {
                CHECK(m.feedRate == ctx.feeds.cut);
            }
        }
        LatheStock stock(stockProfile);
        run(stock, b.tool, tp);
        // The part is separated: nothing joins z > -40 to z < -43 any more.
        const auto pieces = stock.profile();
        CHECK(pieces.size() == 2);
    }
}

TEST_CASE("bodies turning with the spindle: the area they sweep", "[sim][lathe][chuck]") {
    // A jaw: a block from radius 16 to 40 across Y -10..10, Z -90..-50.
    const geom3d::Mesh jaw = boxMesh({Vec3(16, -10, -90), Vec3(40, 10, -50)});
    const Regions area = revolvedEnvelope(jaw, 0.5);
    REQUIRE(area.size() == 1);
    const geom2d::Aabb2 b = area.front().bounds();
    CHECK_THAT(b.min.x(), WithinAbs(-90, 1e-6));
    CHECK_THAT(b.max.x(), WithinAbs(-50, 1e-6));                    // the front, not the next slice
    CHECK_THAT(b.min.y(), WithinAbs(16, 1e-6));                     // its nearest point to the axis
    CHECK_THAT(b.max.y(), WithinAbs(std::hypot(40.0, 10.0), 1e-6)); // its far corners
    CHECK_THAT(area.front().area(), WithinAbs(40 * (std::hypot(40.0, 10.0) - 16), 1e-3));
    // Grown, and a body across the axis reaching it.
    const Regions grown = revolvedEnvelope(jaw, 0.5, 2.0);
    CHECK_THAT(grown.front().bounds().min.y(), WithinAbs(14, 1e-6));
    CHECK_THAT(grown.front().bounds().max.x(), WithinAbs(-48, 1e-6));
    const Regions across = revolvedEnvelope(boxMesh({Vec3(-5, -5, 0), Vec3(5, 5, 10)}), 1.0);
    CHECK_THAT(across.front().bounds().min.y(), WithinAbs(0, 1e-6));
    CHECK_THROWS(revolvedEnvelope(jaw, 0.0));
}

TEST_CASE("turning toolpaths checked against the chuck", "[sim][lathe][chuck]") {
    const std::vector<LatheBody> bodies{
        {"Jaw", revolvedEnvelope(boxMesh({Vec3(16, -10, -90), Vec3(40, 10, -50)}), 0.5)}};
    const Polyline insert = Polyline::rectangle(Vec2(0, 0), Vec2(3, 10)); // behind and above
    toolpath::Toolpath tp;
    tp.start = Vec3(20, 0, 5);
    auto move = [&](toolpath::MoveKind kind, double x, double z) {
        toolpath::Move m;
        m.kind = kind;
        m.end = Vec3(x, 0, z);
        m.feedRate = kind == toolpath::MoveKind::Rapid ? 0.0 : 1.0;
        tp.moves.push_back(m);
    };
    move(toolpath::MoveKind::Rapid, 14, 2);
    move(toolpath::MoveKind::Linear, 14, -45); // stops in front of the jaw
    move(toolpath::MoveKind::Rapid, 20, -45);
    move(toolpath::MoveKind::Rapid, 20, 5);
    CHECK(checkTurningFixtures(tp, insert, bodies).empty());
    // Running on past the jaw front: the insert (reaching 10 up from radius 14) hits it; the
    // moves after it, still in it, are the same collision.
    tp.moves[1].end.z() = -60;
    tp.moves[2].end.z() = -60;
    const auto hits = checkTurningFixtures(tp, insert, bodies);
    REQUIRE(hits.size() == 1);
    CHECK(hits.front().body == "Jaw");
    CHECK(hits.front().toolPart == "insert");
    CHECK(hits.front().firstMove == 1);
    CHECK(hits.front().lastMove == 3);
    CHECK(hits.front().position.z() < -50 + 1e-6);
}

TEST_CASE("a turning insert's rapids against the stock", "[sim][lathe]") {
    const geom2d::Polyline insert = geom2d::Polyline::rectangle(Vec2(0.0, -0.5), Vec2(1.0, 0.0));
    toolpath::Toolpath path;
    path.start = Vec3(30.0, 0.0, 30.0);
    const auto rapidTo = [&](const Vec3& end) {
        toolpath::Move move;
        move.kind = toolpath::MoveKind::Rapid;
        move.feedClass = toolpath::FeedClass::Rapid;
        move.end = end;
        path.moves.push_back(move);
    };
    LatheStock stock = LatheStock::cylinder(-40.0, 0.0, 10.0);
    std::vector<Collision> hits;
    SECTION("clear of the bar") {
        rapidTo(Vec3(30.0, 0.0, -30.0));
        rapidTo(Vec3(10.5, 0.0, -30.0));
        simulateTurning(stock, insert, path, 0, 2, nullptr, &hits);
        CHECK(hits.empty());
    }
    SECTION("through the bar, reported at the move") {
        rapidTo(Vec3(5.0, 0.0, 10.0));
        rapidTo(Vec3(5.0, 0.0, -30.0));
        rapidTo(Vec3(30.0, 0.0, -30.0));
        simulateTurning(stock, insert, path, 0, 3, nullptr, &hits);
        REQUIRE(hits.size() == 1);
        CHECK(hits[0].kind == CollisionKind::Rapid);
        CHECK(hits[0].firstMove == 1);
        // As deep as the insert goes below the bar's surface (#389): its lower edge, at r 4.5, is
        // 5.5 mm under the bar's diameter. The spindle axis is inside the bar, not a surface.
        CHECK_THAT(hits[0].depth, WithinAbs(5.5, 0.1));
    }
    SECTION("resting on a wall it has just cut is not one") {
        toolpath::Move cut;
        cut.kind = toolpath::MoveKind::Linear;
        cut.end = Vec3(5.0, 0.0, -20.0);
        cut.feedRate = 1.0;
        rapidTo(Vec3(10.5, 0.0, -20.0));
        path.moves.push_back(cut);
        rapidTo(Vec3(30.0, 0.0, -20.0));
        simulateTurning(stock, insert, path, 0, 3, nullptr, &hits);
        CHECK(hits.empty());
    }
}

TEST_CASE("a rapid collision's depth is how far the insert runs into the material (#389)",
          "[sim][lathe][simulation]") {
    const geom2d::Polyline insert = geom2d::Polyline::rectangle(Vec2(0.0, -0.5), Vec2(1.0, 0.0));
    toolpath::Toolpath path;
    path.start = Vec3(30.0, 0.0, 30.0);
    const auto rapidTo = [&](const Vec3& end) {
        toolpath::Move move;
        move.kind = toolpath::MoveKind::Rapid;
        move.feedClass = toolpath::FeedClass::Rapid;
        move.end = end;
        path.moves.push_back(move);
    };
    // A tube: radius 4 to 10, 40 long.
    LatheStock stock = LatheStock::cylinder(-40.0, 0.0, 10.0, 4.0);
    std::vector<Collision> hits;
    SECTION("along the bore, 0.5 into its wall") {
        rapidTo(Vec3(4.5, 0.0, 10.0));
        rapidTo(Vec3(4.5, 0.0, -30.0));
        simulateTurning(stock, insert, path, 0, 2, nullptr, &hits);
        REQUIRE(hits.size() == 1);
        CHECK(hits[0].firstMove == 1);
        CHECK(hits[0].depth == Approx(0.5).margin(0.05));
    }
    SECTION("out through the wall, 6 thick: 3 deep at its middle") {
        rapidTo(Vec3(3.0, 0.0, 10.0));
        rapidTo(Vec3(3.0, 0.0, -20.0));
        rapidTo(Vec3(30.0, 0.0, -20.0));
        simulateTurning(stock, insert, path, 0, 3, nullptr, &hits);
        REQUIRE(hits.size() == 1);
        CHECK(hits[0].firstMove == 2);
        CHECK(hits[0].depth == Approx(3.0).margin(0.05));
    }
    SECTION("into the front face, 2 deep") {
        rapidTo(Vec3(7.0, 0.0, 10.0));
        rapidTo(Vec3(7.0, 0.0, -2.0));
        simulateTurning(stock, insert, path, 0, 2, nullptr, &hits);
        REQUIRE(hits.size() == 1);
        CHECK(hits[0].depth == Approx(2.0).margin(0.05));
    }
}

TEST_CASE("a threading pass's retract out of its groove is no rapid collision (#389)",
          "[sim][lathe][simulation]") {
    const tooling::Tool tool = insert(tooling::ToolType::ThreadingInsert);
    const geom2d::Polyline shape = tooling::turningShape(tool).outline;
    const double lead = 1.5;
    LatheStock stock = LatheStock::cylinder(-40.0, 0.0, 10.0);
    toolpath::Toolpath path;
    path.tipQuadrant = 3;
    path.start = Vec3(15.0, 0.0, 5.0);
    const auto to = [&](const Vec3& end, double pitch = 0.0) {
        toolpath::Move move;
        move.kind = pitch > 0.0 ? toolpath::MoveKind::Linear : toolpath::MoveKind::Rapid;
        move.feedClass = pitch > 0.0 ? toolpath::FeedClass::Cut : toolpath::FeedClass::Rapid;
        move.feedRate = pitch > 0.0 ? 1000.0 : 0.0;
        move.pitch = pitch;
        move.end = end;
        path.moves.push_back(move);
    };
    // Passes 0.3, 0.6 and 0.9 deep, each out of its groove and back to the start, as
    // strategies::turnThread does.
    for (const double depth : {0.3, 0.6, 0.9}) {
        to(Vec3(10.0 - depth, 0.0, 5.0));
        to(Vec3(10.0 - depth, 0.0, -25.0), lead);
        to(Vec3(15.0, 0.0, -25.0));
        to(Vec3(15.0, 0.0, 5.0));
    }
    std::vector<Collision> hits;
    SECTION("passes ending in the bar") {
        simulateTurning(stock, shape, path, 0, path.moves.size(), nullptr, &hits);
        CHECK(stock.threads().size() == 3);
        CHECK(hits.empty());
    }
    SECTION("a rapid through the bar after them still is one") {
        to(Vec3(8.0, 0.0, 5.0));
        to(Vec3(8.0, 0.0, -30.0));
        simulateTurning(stock, shape, path, 0, path.moves.size(), nullptr, &hits);
        REQUIRE(hits.size() == 1);
        CHECK(hits[0].kind == CollisionKind::Rapid);
        CHECK(hits[0].firstMove == path.moves.size() - 1);
        CHECK(hits[0].depth == Approx(2.0).margin(0.1));
    }
    SECTION("a rapid deeper than the pass, straight after it, is one") {
        // The last pass without its retract and return: then a rapid 0.5 down past its groove at
        // its end, the move the groove allowance applies to.
        path.moves.resize(path.moves.size() - 2);
        REQUIRE(path.moves.back().pitch > 0.0);
        to(Vec3(8.6, 0.0, -25.0));
        simulateTurning(stock, shape, path, 0, path.moves.size(), nullptr, &hits);
        REQUIRE(hits.size() == 1);
        CHECK(hits[0].kind == CollisionKind::Rapid);
        CHECK(hits[0].firstMove == path.moves.size() - 1);
        CHECK(hits[0].depth > 0.1);
    }
}

TEST_CASE("a turning tool's body against the stock and across the axis", "[sim][lathe]") {
    // A bar's body behind the tip along +Z, 10 wide, its axis 6 below the tip: in a bore of radius
    // 5 it reaches 11 - 5 past the axis (r = -6.. +4 at a tip radius of 5 - 1, say).
    const geom2d::Polyline insert = geom2d::Polyline::rectangle(Vec2(0.0, -0.5), Vec2(1.0, 0.0));
    const std::vector<geom2d::Polyline> body{
        geom2d::Polyline::rectangle(Vec2(2.0, -11.0), Vec2(40.0, -1.0))};
    toolpath::Toolpath path;
    path.start = Vec3(4.0, 0.0, 30.0);
    toolpath::Move move;
    move.kind = toolpath::MoveKind::Linear;
    move.end = Vec3(4.0, 0.0, 0.0);
    move.feedRate = 1.0;
    path.moves.push_back(move);
    SECTION("the far side meets the wall across the axis") {
        const auto hits =
            checkTurningBody(path, insert, body, LatheStock::cylinder(-10.0, 20.0, 30.0, 5.0));
        REQUIRE(hits.size() == 1);
        CHECK(hits[0].kind == CollisionKind::Holder);
        // The same with the bore wide enough for it.
        CHECK(checkTurningBody(path, insert, body, LatheStock::cylinder(-10.0, 20.0, 30.0, 7.5))
                  .empty());
    }
    SECTION("the chuck too, only when asked to look across the axis") {
        const std::vector<LatheBody> chuck{
            {"jaw", {{geom2d::Polyline::rectangle(Vec2(10.0, 6.0), Vec2(12.0, 9.0)), {}}}}};
        CHECK(checkTurningFixtures(path, body[0], chuck).empty());
        const auto hits = checkTurningFixtures(path, body[0], chuck, 200, nullptr, true);
        REQUIRE(hits.size() == 1);
        CHECK(hits[0].body == "jaw");
    }
}

TEST_CASE("a bar pulled out of the chuck (DL-0091)", "[sim][lathe][barpull]") {
    // A Ø40 bar from z -60 to 0, a part parted off in front of it (z 3 to 30).
    LatheStock stock(geom2d::unite(LatheStock::cylinder(-60.0, 0.0, 20.0).profile(),
                                   LatheStock::cylinder(3.0, 30.0, 15.0).profile()));
    REQUIRE(stock.profile().size() == 2);
    SECTION("the held bar is what reaches the back end") {
        const Regions held = stock.heldBar();
        REQUIRE(held.size() == 1);
        CHECK(held[0].bounds().max.x() == Approx(0.0).margin(1e-9));
    }
    SECTION("pulled: it moves out, goes on behind as it was, and the part that came off goes") {
        const LatheStock after = stock.pulled(33.0);
        REQUIRE(after.profile().size() == 1);
        const auto box = after.profile()[0].bounds();
        CHECK(box.min.x() == Approx(-60.0).margin(1e-6)); // still in the chuck at its back
        CHECK(box.max.x() == Approx(33.0).margin(1e-6));
        CHECK(box.max.y() == Approx(20.0).margin(1e-6));
        CHECK(after.volume() == Approx(kPi * 400.0 * 93.0).epsilon(1e-6));
    }
    SECTION("a tube stays a tube behind the pull") {
        const LatheStock tube = LatheStock::cylinder(-50.0, 0.0, 20.0, 8.0);
        const LatheStock after = tube.pulled(10.0);
        CHECK(after.volume() == Approx(kPi * (400.0 - 64.0) * 60.0).epsilon(1e-6));
    }
    SECTION("how far a pull has moved it, move by move") {
        strategies::BarPullParams p;
        p.pullLength = 33.0;
        p.grip = 10.0;
        p.clearance = 2.0;
        tooling::Tool puller = tooling::makeDefaultTool(tooling::ToolType::BarPuller, 7, 40.0);
        CancelToken cancel;
        NullProgress progress;
        strategies::Feeds feeds;
        feeds.plunge = 5.0;
        feeds.pull = 20.0;
        const strategies::Context ctx{puller, feeds, {}, 0.002, cancel, progress};
        const toolpath::Toolpath tp = strategies::barPull({0.0, 20.0}, p, ctx);
        std::size_t pull = 0;
        for (std::size_t k = 0; k < tp.moves.size(); ++k) {
            if (tp.moves[k].feedRate == 20.0) {
                pull = k;
            }
        }
        REQUIRE(pull > 0);
        CHECK(barPulledBy(tp, pull) == Approx(0.0));
        CHECK(barPulledBy(tp, pull, 0.5) == Approx(16.5));
        CHECK(barPulledBy(tp, pull + 1) == Approx(33.0));
        CHECK(barPulledBy(tp, tp.moves.size()) == Approx(33.0)); // the chuck closed: no more
    }
}

TEST_CASE("turning milled dexels where the profile changed is clipping them all (#281)",
          "[sim][lathe]") {
    LatheStock before = LatheStock::cylinder(-40, 0, 10.0);
    const tooling::Tool tool = insert(tooling::ToolType::ThreadingInsert);
    before.cutThread(tooling::turningShape(tool).outline, Vec2(-5.0, 9.08), Vec2(-20.0, 9.08), 1.5);
    // Milled: a flat across the back, past the thread.
    Stock milled = latheStockDexels(before, 0.25);
    for (int axis = 0; axis < 3; ++axis) {
        DexelGrid& g = milled.grid(axis);
        for (int j = 0; j < g.nv(); ++j) {
            for (int i = 0; i < g.nu(); ++i) {
                if (axis != 0 && (axis == 1 ? g.v(j) : g.u(i)) > 7.0) {
                    g.mutableRay(i, j).clear();
                } else if (axis == 0) {
                    g.mutableRay(i, j) = intersect(g.ray(i, j), {{-20.0F, 7.0F}});
                }
            }
        }
    }
    // Then a groove turned behind the thread, and the front parted down.
    LatheStock after = before;
    after.subtract(geom2d::unite(rect(-30, -25, 6, 11), rect(-2, 0.5, 3, 11)));
    Stock all = milled;
    clipToLathe(all, after);
    Stock window = milled;
    clipTurned(window, before, after);
    // The same rays. Where they differ, clipToLathe stamped the thread on again from a mesh of the
    // whole profile, whose facets cut a ray grazing the groove's floor a little short; clipTurned
    // has it from the exact profile.
    for (int axis = 0; axis < 3; ++axis) {
        const DexelGrid& a = all.grid(axis);
        const DexelGrid& w = window.grid(axis);
        double worst = 0.0;
        bool sameCount = true;
        for (int j = 0; j < a.nv(); ++j) {
            for (int i = 0; i < a.nu(); ++i) {
                const IntervalList& p = a.ray(i, j);
                const IntervalList& q = w.ray(i, j);
                if (p.size() != q.size()) {
                    sameCount = false;
                    continue;
                }
                for (std::size_t k = 0; k < p.size(); ++k) {
                    worst = std::max({worst, std::abs(static_cast<double>(p[k].lo - q[k].lo)),
                                      std::abs(static_cast<double>(p[k].hi - q[k].hi))});
                }
            }
        }
        INFO("axis " << axis);
        CHECK(sameCount);
        CHECK(worst < 0.02);
    }
    CHECK(window.volume() == Approx(all.volume()).epsilon(1e-4));
    CHECK(window.volume() < milled.volume() - 100.0);
    { // A cut since (a thread turned after the milling): all of it, its thread included.
        LatheStock threaded = after;
        threaded.cutThread(tooling::turningShape(tool).outline, Vec2(-32.0, 9.08),
                           Vec2(-38.0, 9.08), 1.5);
        Stock again = all;
        clipToLathe(again, threaded);
        Stock turned = all;
        clipTurned(turned, after, threaded);
        CHECK(turned.volume() == Approx(again.volume()).epsilon(1e-9));
    }
}

TEST_CASE("an inside thread run into a bore's floor takes off the dexels only what its insert "
          "reached (#431)",
          "[sim][lathe][simulation]") {
    // The adapter of #431: an M24x1.5 thread in a bore of radius 11.2 down to a floor at Z -14,
    // behind it a bore of radius 8. The insert (a 60 degree point, 4.5 tall) runs to Z -13, its
    // flanks a little past the floor: below the floor, at a radius r, it reaches no further than
    // Z -13 - (12 - r) tan 30. The thread's mesh drew the floor with other angles round than the
    // bore below it, and the Z rays through the gap between them lost all of the thread's band
    // (to Z -15.65 at a spacing of 0.05): the deepest gouge read twice the real one.
    const auto band = [](double z0, double z1, double r0, double r1) {
        return geom2d::Region{Polyline::rectangle(Vec2(z0, r0), Vec2(z1, r1)), {}};
    };
    const Regions profile =
        geom2d::unite({band(-60.0, -14.0, 8.0, 20.0), band(-14.0, 0.0, 11.2, 20.0)}, {}, {1e-4});
    const double half = 4.5 * std::tan(kPi / 6.0);
    const Polyline point =
        Polyline::fromPoints({Vec2(-half, -4.5), Vec2(half, -4.5), Vec2(0.0, 0.0)}, true);
    LatheStock stock(profile);
    for (const double tip : {11.5195, 11.6568, 11.7622, 11.851, 11.9293, 12.0}) {
        stock.cutThread(point, Vec2(3.5, tip), Vec2(-13.0, tip), 1.5);
    }
    for (const double resolution : {0.05, 0.1}) {
        CAPTURE(resolution);
        const Stock threaded = latheStockDexels(stock, resolution, false);
        const DexelGrid& g = threaded.grid(2);
        std::size_t rays = 0, lost = 0;
        double lowest = 0.0; // the lowest top of a ray that lost material
        for (int j = 0; j < g.nv(); ++j) {
            for (int i = 0; i < g.nu(); ++i) {
                const double r = std::hypot(g.u(i), g.v(j));
                if (r < 8.0 + resolution || r > 11.2 - resolution) {
                    continue;
                }
                ++rays;
                const IntervalList& ray = g.ray(i, j);
                const double top = ray.empty() ? -60.0 : static_cast<double>(ray.back().hi);
                const double reach =
                    std::min(-14.0, -13.0 - (12.0 - r) * std::tan(kPi / 6.0) - resolution);
                if (top < reach) {
                    ++lost;
                    lowest = std::min(lowest, top);
                }
            }
        }
        INFO("lowest " << lowest);
        CHECK(rays > 10000);
        CHECK(lost == 0);
    }
}

TEST_CASE("a long thread's surface meets the bar beside it on the same points round",
          "[sim][lathe]") {
    // A 0.5 mm lead along 150 mm of a bar of radius 20: thousands of rows along it, which alone
    // would take fewer segments round than the bar beyond the thread (71 at 0.02 mm). The two
    // share their rims only on the same angles, or the surface has gaps at their edge.
    const double radius = 20.0;
    const double chord = 0.02;
    LatheStock bar = LatheStock::cylinder(-200, 0, radius);
    const double half = 0.5 * std::tan(kPi / 6.0);
    const Polyline point =
        Polyline::fromPoints({Vec2(-half, 0.5), Vec2(half, 0.5), Vec2(0.0, 0.0)}, true);
    bar.cutThread(point, Vec2(5.0, radius - 0.3), Vec2(-150.0, radius - 0.3), 0.5);
    const DisplayMesh m = latheStockMesh(bar, chord, {}, {});
    // The angles round of every point on the bar's outside, uncut.
    std::vector<double> angles;
    for (const auto& p : m.positions) {
        const double x = static_cast<double>(p[0]);
        const double y = static_cast<double>(p[1]);
        if (std::abs(std::hypot(x, y) - radius) < 1e-4) {
            angles.push_back(std::atan2(y, x));
        }
    }
    std::sort(angles.begin(), angles.end());
    std::size_t distinct = 0;
    for (std::size_t k = 0; k < angles.size(); ++k) {
        distinct += (k == 0 || angles[k] - angles[k - 1] > 1e-4) ? 1 : 0;
    }
    CHECK(distinct == static_cast<std::size_t>(revolvedSegments(radius, chord)));
}
