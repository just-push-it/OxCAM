// SPDX-FileCopyrightText: OxCAM contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#include <ocam/geom2d/Clip.hpp>
#include <ocam/geom2d/Region.hpp>

#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_floating_point.hpp>

#include <algorithm>
#include <cmath>

using namespace ocam;
using namespace ocam::geom2d;
using Catch::Matchers::WithinAbs;
using Catch::Matchers::WithinRel;

namespace {

Region square(double x0, double y0, double size) {
    return Region{Polyline::rectangle({x0, y0}, {x0 + size, y0 + size}), {}};
}

} // namespace

TEST_CASE("buildRegions nests outers, holes and islands", "[geom2d][region]") {
    std::vector<Polyline> loops;
    loops.push_back(Polyline::circle({50, 50}, 20));          // hole
    loops.push_back(Polyline::rectangle({45, 45}, {55, 55})); // island in the hole
    Polyline outer = Polyline::rectangle({0, 0}, {100, 100});
    outer.reverse(); // orientation is ignored
    loops.push_back(outer);
    loops.push_back(Polyline::rectangle({200, 0}, {210, 10}));      // separate part
    loops.push_back(Polyline::fromPoints({{0, 0}, {1, 1}}, false)); // open: dropped

    const Regions regions = buildRegions(loops);
    REQUIRE(regions.size() == 3);

    // Largest first.
    CHECK(regions[0].holes.size() == 1);
    CHECK_THAT(regions[0].area(), WithinRel(10000.0 - kPi * 400.0, 1e-12));
    CHECK(regions[0].outer.isCounterClockwise());
    CHECK_FALSE(regions[0].holes[0].isCounterClockwise());
    CHECK_THAT(totalArea(regions), WithinRel(10000.0 - kPi * 400.0 + 100.0 + 100.0, 1e-12));

    CHECK(regions[0].contains({10, 10}));
    CHECK_FALSE(regions[0].contains({50, 40}));
    CHECK_FALSE(regions[0].contains({50, 50})); // inside the island, which is its own region
}

TEST_CASE("offset grows and shrinks", "[geom2d][clip]") {
    const Regions sq{square(0, 0, 10)};
    const ClipOptions opts{1e-4};

    const Regions grown = offset(sq, 1.0, opts);
    REQUIRE(grown.size() == 1);
    CHECK_THAT(totalArea(grown), WithinAbs(100.0 + 40.0 + kPi, 2e-3));

    ClipOptions miter = opts;
    miter.join = JoinStyle::Miter;
    CHECK_THAT(totalArea(offset(sq, 1.0, miter)), WithinAbs(144.0, 1e-6));

    const Regions shrunk = offset(sq, -1.0, opts);
    REQUIRE(shrunk.size() == 1);
    CHECK_THAT(totalArea(shrunk), WithinAbs(64.0, 1e-6));

    CHECK(offset(sq, -5.1, opts).empty());
}

TEST_CASE("offset shrinks holes when the region grows", "[geom2d][clip]") {
    Polyline hole = Polyline::circle({50, 50}, 10);
    hole.reverse();
    const Regions plate{Region{Polyline::rectangle({0, 0}, {100, 100}), {hole}}};
    const Regions inset = offset(plate, -2.0, {1e-4});
    REQUIRE(inset.size() == 1);
    REQUIRE(inset[0].holes.size() == 1);
    CHECK_THAT(inset[0].holes[0].area(), WithinRel(kPi * 144.0, 1e-4));
    CHECK_THAT(inset[0].outer.area(), WithinAbs(96.0 * 96.0, 1e-6));
}

TEST_CASE("offset splits a region through a narrow neck", "[geom2d][clip]") {
    // Two 10x10 squares joined by a 2 mm wide bridge.
    const Regions dumbbell = unite(Regions{square(0, 0, 10), square(14, 0, 10)},
                                   Regions{Region{Polyline::rectangle({10, 4}, {14, 6}), {}}});
    REQUIRE(dumbbell.size() == 1);
    CHECK(offset(dumbbell, -1.5, {1e-4}).size() == 2);
}

TEST_CASE("offset with a reversed sliver on top is not inside out", "[geom2d][clip]") {
    // Clipper2 takes the direction of the topmost loop for that of the whole set. With a hairline
    // up there that runs clockwise, shapes to shrink a little vanished, and of shapes to grow next
    // to nothing was left.
    const auto loop = [](std::vector<Vec2> pts) {
        return Polyline::fromPoints(std::move(pts), true);
    };
    const std::vector<Polyline> slivers{
        loop({{2, 15}, {4, 15.0001}, {6, 15}}),   // 2e-4 mm²
        loop({{2, 15}, {3, 15.000001}, {4, 15}}), // 1e-6 mm²
        // Anticlockwise as it is, clockwise once rounded to Clipper2's 1e-6 mm.
        loop({{2, 15.00000049}, {6, 15.00000151}, {5, 15.0000014}}),
    };
    REQUIRE_FALSE(slivers[0].isCounterClockwise());
    REQUIRE_FALSE(slivers[1].isCounterClockwise());
    REQUIRE(slivers[2].isCounterClockwise());

    const Region plain = square(0, 0, 10);
    Region holed = plain;
    Polyline hole = Polyline::rectangle({4, 4}, {6, 6});
    hole.reverse();
    holed.holes.push_back(hole);

    for (const Region& shape : {plain, holed}) {
        const double shrunk = totalArea(offset({shape}, -0.1));
        const double grown = totalArea(offset({shape}, 0.1));
        for (std::size_t k = 0; k < slivers.size(); ++k) {
            INFO((shape.holes.empty() ? "square" : "square with a hole") << ", sliver " << k);
            Polyline turned = slivers[k];
            turned.reverse();
            for (const Polyline& sliver : {slivers[k], turned}) {
                // Grown, the sliver is a strip 0.2 mm wide with round ends.
                const double strip = 0.2 * sliver.bounds().size().x() + kPi * 0.01;
                const Region hairline{sliver, {}};
                for (const Regions& set : {Regions{shape, hairline}, Regions{hairline, shape}}) {
                    const Regions smaller = offset(set, -0.1);
                    CHECK(smaller.size() == 1);
                    CHECK_THAT(totalArea(smaller), WithinAbs(shrunk, 1e-6));
                    const Regions bigger = offset(set, 0.1);
                    CHECK(bigger.size() == 2);
                    CHECK_THAT(totalArea(bigger), WithinAbs(grown + strip, 2e-3));
                }
            }
        }
    }
}

TEST_CASE("offset with a hole on top is not inside out", "[geom2d][clip]") {
    // A hole runs clockwise, and rounding can put one above its outer loop: here a corner of it by
    // a millionth of a millimetre.
    const auto notched = [](double top) {
        return Regions{Region{Polyline::rectangle({0, 0}, {10, 10}),
                              {Polyline::fromPoints({{4, 4}, {5, top}, {6, 4}}, true)}}};
    };
    for (const double delta : {-0.1, 0.1}) {
        const double below = totalArea(offset(notched(9.999999), delta));
        REQUIRE(below > 80.0);
        CHECK_THAT(totalArea(offset(notched(10.000001), delta)), WithinAbs(below, 1e-3));
    }

    // And here a round one, in a ring thinner than the chords its circles are cut into.
    Polyline inner = Polyline::circle({0, 0}, 5.7195);
    inner.reverse();
    const Region ring{Polyline::circle({0, 0}, 5.72), {inner}};
    const Regions both{ring, square(100, -5, 10)};
    CHECK_THAT(totalArea(offset(both, -0.1)), WithinAbs(9.8 * 9.8, 1e-3));
    CHECK_THAT(totalArea(offset(both, 0.1)),
               WithinAbs(100.0 + 4.0 + kPi * 0.01 + 2.0 * kPi * 5.72 * 0.2, 0.05));
}

TEST_CASE("offset of outlines without any width", "[geom2d][clip]") {
    // On Clipper2's grid these have no area, so no direction either: shrunk, they came out grown.
    const auto flat = [](double y) {
        return Region{Polyline::fromPoints({{2, y}, {6, y}, {4, y + 1e-7}}, true), {}};
    };
    CHECK(offset({flat(15)}, -0.1).empty());
    CHECK(offset({flat(15), flat(20)}, -0.1).empty());
    CHECK(offset({flat(15), flat(20)}, 0.1).size() == 2);

    // Far from the origin the area Clipper2 works out is a rounding error. This one comes out
    // clockwise both ways round, and on top of a square it turned that inside out.
    const double y = 200.000049;
    const Region line{
        Polyline::fromPoints({{32, y}, {3.555555, y}, {160.999999, y}, {141, y}}, true), {}};
    CHECK_THAT(totalArea(offset({square(0, 0, 10), line}, -0.1)), WithinAbs(9.8 * 9.8, 1e-3));
    CHECK(totalArea(offset({square(0, 0, 10), line}, 0.1)) > 104.0);
}

TEST_CASE("offset takes a loop for what it is, whichever way it runs", "[geom2d][clip]") {
    Region clockwise = square(0, 0, 10); // a profile typed in from the other end, say
    clockwise.outer.reverse();
    const double grown = totalArea(offset({square(0, 0, 10)}, 0.1));
    CHECK_THAT(totalArea(offset({clockwise}, -0.1)), WithinAbs(9.8 * 9.8, 1e-3));
    CHECK_THAT(totalArea(offset({clockwise}, 0.1)), WithinAbs(grown, 1e-3));
    for (const double y : {1.0, -1.0}) { // the other square is the higher one, the lower one
        const Regions both{clockwise, square(20, y, 10)};
        CHECK_THAT(totalArea(offset(both, -0.1)), WithinAbs(2.0 * 9.8 * 9.8, 1e-3));
        CHECK_THAT(totalArea(offset(both, 0.1)), WithinAbs(2.0 * grown, 1e-3));
    }
    const Region holed{Polyline::rectangle({0, 0}, {10, 10}),
                       {Polyline::rectangle({4, 4}, {6, 6})}};
    const double inset = totalArea(offset({holed}, -0.5, {1e-4}));
    CHECK_THAT(inset, WithinAbs(9.0 * 9.0 - 8.0 - kPi * 0.25, 1e-3));
}

TEST_CASE("offset of loops that all run the wrong way", "[geom2d][clip]") {
    // Nothing beside them runs the right way, so thin or not they are what they are in their
    // region. These are thinner than the tolerance.
    const auto thin = [](double y, bool clockwise) {
        Polyline loop = Polyline::rectangle({0, y}, {10, y + 0.001});
        if (clockwise) {
            loop.reverse();
        }
        return Region{loop, {}};
    };
    for (const double delta : {0.0001, -0.0001, 0.02, 5.0}) {
        INFO("offset by " << delta);
        const double area = totalArea(offset({thin(0, false)}, delta));
        REQUIRE(area > 0.0);
        CHECK_THAT(totalArea(offset({thin(0, true)}, delta)), WithinAbs(area, 1e-6));
        const Regions two = offset({thin(0, true), thin(20, true)}, delta);
        CHECK(two.size() == 2);
        CHECK_THAT(totalArea(two), WithinAbs(2.0 * area, 1e-6));
    }

    Region holed = square(0, 0, 10);
    holed.outer.reverse();
    holed.holes.push_back(Polyline::rectangle({4, 4}, {6, 6}));
    const double inset = totalArea(offset({holed}, -0.5, {1e-4}));
    CHECK_THAT(inset, WithinAbs(9.0 * 9.0 - 8.0 - kPi * 0.25, 1e-3));
}

TEST_CASE("offset of a square with a long thin tail", "[geom2d][clip]") {
    // On average these loops are thinner than the tolerance, and the square on them is not.
    const ClipOptions options{0.01};
    const Region beside = square(0, 20, 10); // runs the right way
    const auto keepsSquare = [&](const Polyline& loop, double delta) {
        const Regions result = offset({Region{loop, {}}, beside}, delta, options);
        return std::ranges::any_of(result, [](const Region& r) { return r.contains({0.5, 0.5}); });
    };

    const Polyline tailed = Polyline::fromPoints(
        {{0, 0}, {1, 0}, {1, 0.5}, {61, 0.5}, {61, 0.5001}, {1, 0.5001}, {1, 1}, {0, 1}}, true);
    REQUIRE(tailed.isCounterClockwise());
    Polyline turned = tailed;
    turned.reverse();
    // Here only the tail runs the wrong way, and there is more in it than in the square.
    const Polyline crossed = Polyline::fromPoints(
        {{0, 0}, {1, 0}, {1, 0.509}, {201, 0.509}, {201, 0.5}, {1, 0.5}, {1, 1}, {0, 1}}, true);
    REQUIRE_FALSE(crossed.isCounterClockwise());

    for (const double delta : {0.6, 0.1, -0.1}) {
        INFO("offset by " << delta);
        CHECK(keepsSquare(tailed, delta));
        CHECK(keepsSquare(turned, delta));
        CHECK(keepsSquare(crossed, delta));
        CHECK_THAT(
            totalArea(offset({Region{turned, {}}, beside}, delta, options)),
            WithinAbs(totalArea(offset({Region{tailed, {}}, beside}, delta, options)), 1e-6));
    }
}

TEST_CASE("offset keeps a long mitred corner and adds nothing of its own", "[geom2d][clip]") {
    // For Clipper2, offset() puts a square on top of the set and takes it out of the result again.
    const Regions spike{Region{Polyline::fromPoints({{-1, 0}, {1, 0}, {0, 10}}, true), {}}};
    const Regions grown = offset(spike, 5.0, {1e-3, JoinStyle::Miter, 12.0});
    REQUIRE(grown.size() == 1);
    CHECK_THAT(grown[0].bounds().max.y(), WithinAbs(10.0 + 5.0 * std::sqrt(101.0), 1e-3));
    CHECK(offset(spike, 500.0).size() == 1);
    CHECK(offset(spike, 0.0).size() == 1);
}

TEST_CASE("booleans", "[geom2d][clip]") {
    const Regions a{square(0, 0, 10)};
    const Regions b{square(5, 5, 10)};
    CHECK_THAT(totalArea(unite(a, b)), WithinAbs(175.0, 1e-6));
    CHECK_THAT(totalArea(intersect(a, b)), WithinAbs(25.0, 1e-6));
    CHECK_THAT(totalArea(subtract(a, b)), WithinAbs(75.0, 1e-6));

    const Regions punched = subtract(Regions{square(0, 0, 10)}, Regions{square(3, 3, 4)});
    REQUIRE(punched.size() == 1);
    CHECK(punched[0].holes.size() == 1);
    CHECK_THAT(punched[0].area(), WithinAbs(84.0, 1e-6));
}

TEST_CASE("clipping open paths keeps their direction", "[geom2d][clip]") {
    const Regions box{square(0, 0, 10)};
    // A line across the square, right to left: the part inside runs right to left too.
    const auto across = clipPaths({{Vec2(15, 5), Vec2(-5, 5)}}, box, true);
    REQUIRE(across.size() == 1);
    CHECK_THAT(across[0].front().x(), WithinAbs(10.0, 1e-6));
    CHECK_THAT(across[0].back().x(), WithinAbs(0.0, 1e-6));
    // Outside: the two ends, each in the line's direction.
    const auto outside = clipPaths({{Vec2(15, 5), Vec2(-5, 5)}}, box, false);
    REQUIRE(outside.size() == 2);
    for (const auto& piece : outside) {
        CHECK(piece.front().x() > piece.back().x());
    }
    // A closed loop inside comes back whole, still clockwise.
    const std::vector<Vec2> loop{Vec2(2, 2), Vec2(2, 8), Vec2(8, 8), Vec2(8, 2), Vec2(2, 2)};
    const auto kept = clipPaths({loop}, box, true);
    REQUIRE(kept.size() == 1);
    CHECK((kept[0].front() - kept[0].back()).norm() < 1e-6);
    double area = 0.0;
    for (std::size_t i = 0; i + 1 < kept[0].size(); ++i) {
        area += kept[0][i].x() * kept[0][i + 1].y() - kept[0][i + 1].x() * kept[0][i].y();
    }
    CHECK(area < 0.0);
}

TEST_CASE("offset nests a ring by its loops' orientation (#370)", "[geom2d][clip]") {
    // The tool centres of a pocket's level (an outer with one hole) and a ring of them round a
    // post standing in that hole, cut down from 3D roughing's (#370). Grown by 0.02 mm, Clipper2's
    // tree put the ring's outer loop under the pocket's outer and its hole a level deeper: read
    // by the tree, the ring's hole (the post and its keep-out) became an area the tool may go.
    const auto loop = [](std::vector<Vec2> pts) {
        return Polyline::fromPoints(std::move(pts), true);
    };
    const Region pocket{loop({{235.2030553817749, 22.707987785339355},
                              {234.84267616271973, 106.98989105224609},
                              {233.49312686920166, 108.12146282196045},
                              {21.363784790039062, 107.25973320007324},
                              {21.724116325378418, 21.376567840576172},
                              {230.50498676300049, 20.578581809997559}}),
                        {loop({{21.961196899414062, 24.272768020629883},
                               {22.436376571655273, 106.36682796478271},
                               {198.30709457397461, 98.923365592956543},
                               {198.10146999359131, 98.893894195556641},
                               {198.08187580108643, 98.890766143798828},
                               {198.08185195922852, 98.890772819519043},
                               {198.08185386657715, 98.890765190124512},
                               {198.04861259460449, 98.885497093200684},
                               {214.49343776702881, 33.973213195800781},
                               {214.49346542358398, 33.973237037658691},
                               {214.49386692047119, 33.973383903503418},
                               {214.49389457702637, 33.973381042480469},
                               {214.49389457702637, 33.973381996154785},
                               {214.81025123596191, 34.088621139526367},
                               {230.50495624542236, 21.961196899414062}})}};
    const Region ring{loop({{55.483779907226562, 40.366303443908691},
                            {59.94066047668457, 40.770705223083496},
                            {73.729778289794922, 48.642403602600098},
                            {76.294840812683105, 52.188182830810547},
                            {79.542195320129395, 66.993762016296387},
                            {78.690336227416992, 71.312475204467773},
                            {72.320489883422852, 81.842189788818359},
                            {63.450249671936035, 87.301127433776855},
                            {47.697094917297363, 87.326851844787598},
                            {37.057470321655273, 80.024828910827637},
                            {32.323129653930664, 71.104284286499023},
                            {31.666719436645508, 60.932597160339355},
                            {34.573171615600586, 52.541435241699219},
                            {40.385116577148438, 45.714633941650391}}),
                      {loop({{56.708867073059082, 87.223381996154785},
                             {70.933773994445801, 81.248715400695801},
                             {55.285072326660156, 41.748275756835938}})}};
    REQUIRE(pocket.outer.isCounterClockwise());
    REQUIRE_FALSE(ring.holes[0].isCounterClockwise());
    const Regions grown = offset({pocket, ring}, 0.02, ClipOptions{0.002});
    const Vec2 inRingHole(60.98, 70.07);
    const Vec2 onRing(37.0, 60.0);
    REQUIRE(ring.holes[0].contains(inRingHole));
    REQUIRE(ring.contains(onRing));
    CHECK(grown.size() == 2);
    for (const Region& piece : grown) {
        CHECK_FALSE(piece.contains(inRingHole));
        CHECK(piece.outer.isCounterClockwise());
    }
    CHECK(std::any_of(grown.begin(), grown.end(),
                      [&](const Region& piece) { return piece.contains(onRing); }));
    // Grown by a fiftieth of a millimetre all round: a little more than it was.
    const double before = pocket.area() + ring.area();
    CHECK(totalArea(grown) > before);
    CHECK(totalArea(grown) < before + 50.0);
}

TEST_CASE("simplify drops the vertices within epsilon of their neighbours' line",
          "[geom2d][clip]") {
    // A 10 mm square with a hole, every side cut into 100 pieces that wobble by 1 micron.
    const auto wobbly = [](double x0, double y0, double size, bool hole) {
        std::vector<Vec2> pts;
        const Vec2 corners[] = {{x0, y0}, {x0 + size, y0}, {x0 + size, y0 + size}, {x0, y0 + size}};
        for (int side = 0; side < 4; ++side) {
            const Vec2 a = corners[side];
            const Vec2 b = corners[(side + 1) % 4];
            const Vec2 normal = Vec2(b.y() - a.y(), a.x() - b.x()).normalized();
            for (int i = 0; i < 100; ++i) {
                pts.push_back(a + (b - a) * (i / 100.0) + normal * (i % 2 == 0 ? 0.0 : 0.001));
            }
        }
        if (hole) {
            std::reverse(pts.begin(), pts.end());
        }
        return Polyline::fromPoints(pts, true);
    };
    const Regions regions{Region{wobbly(0, 0, 10, false), {wobbly(4, 4, 2, true)}}};
    const Regions simple = simplify(regions, 0.01);
    REQUIRE(simple.size() == 1);
    REQUIRE(simple[0].holes.size() == 1);
    CHECK(simple[0].outer.vertices().size() == 4);
    CHECK(simple[0].holes[0].vertices().size() == 4);
    CHECK_THAT(totalArea(simple), WithinAbs(100.0 - 4.0, 0.05));

    // Vertices farther from the line than epsilon stay.
    const Regions kept = simplify(regions, 0.0001);
    CHECK(kept[0].outer.vertices().size() > 300);
}

TEST_CASE("pocket loops shrunk from the first loop thinned stay where shrinking at once puts them",
          "[geom2d][clip]") {
    // How a pocket builds its loops (#491): the first is the area shrunk by a stepover and thinned
    // to half the tolerance, each other the first shrunk by k - 1 stepovers. Thinning each loop
    // from the one before instead moved the loops up to 0.1 mm off over 96 loops here, a little
    // more every loop, the thinned chords' sag on the round islands adding up.
    const double tol = 0.01;
    const double stepover = 0.25;
    const ClipOptions clip{tol};
    Region pocket{Polyline::rectangle({0, 0}, {60, 40}), {}};
    Polyline island = Polyline::circle({18, 20}, 7);
    island.reverse();
    pocket.holes.push_back(island);
    Polyline small = Polyline::circle({44, 14}, 3);
    small.reverse();
    pocket.holes.push_back(small);
    const Regions start = offset(Regions{pocket}, -3.0, clip); // a 6 mm tool's centres
    const Regions first = simplify(offset(start, -stepover, clip), 0.5 * tol, clip);

    int levels = 0;
    for (int k = 1;; ++k) {
        const Regions level = k == 1 ? first : offset(first, -(k - 1) * stepover, clip);
        const Regions atOnce = offset(start, -k * stepover, clip);
        if (level.empty() && atOnce.empty()) {
            break;
        }
        INFO("loop " << k);
        // Within the tolerance of each other both ways, so each loop is a stepover from the next
        // give or take twice the tolerance, and no band between them is wider than that.
        CHECK(totalArea(subtract(level, offset(atOnce, tol, clip), clip)) < 1e-5);
        CHECK(totalArea(subtract(offset(atOnce, -tol, clip), level, clip)) < 1e-5);
        // And all of the area shrunk at once within the tolerance of the loop: a thin tip of it
        // the loop lacks shows here and not above, where shrinking by the tolerance takes it off.
        CHECK(totalArea(subtract(atOnce, offset(level, tol, clip), clip)) < 1e-5);
        ++levels;
    }
    CHECK(levels > 35);
}
