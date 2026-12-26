// SPDX-FileCopyrightText: OxCAM contributors
// SPDX-License-Identifier: GPL-3.0-or-later
//
// Soft jaws that set the part along the jaws at a stop, and ones with a flat moving jaw (DL-0145,
// #578).

#include "DocumentProbe.hpp"
#include "SoftJawVise.hpp"
#include "TestProject.hpp"

#include <ocam/cad/Features.hpp>
#include <ocam/cad/Primitives.hpp>
#include <ocam/cad/Section.hpp>
#include <ocam/cad/SubShape.hpp>
#include <ocam/document/Commands.hpp>
#include <ocam/document/GeometryIds.hpp>
#include <ocam/document/ProjectIo.hpp>
#include <ocam/document/SoftJaws.hpp>
#include <ocam/foundation/Error.hpp>
#include <ocam/geom2d/Clip.hpp>

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>
#include <catch2/matchers/catch_matchers_exception.hpp>
#include <catch2/matchers/catch_matchers_string.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <filesystem>
#include <functional>
#include <numbers>
#include <string>
#include <vector>

using namespace ocam;
using namespace ocam::document;
using Catch::Matchers::ContainsSubstring;
using Catch::Matchers::MessageMatches;

namespace {

using T = cad::SubShapeType;

// In the jaws' frame, as in SoftJawsTest: the vise closes along X, the jaw tops at Z 0.

cad::Model moved(const cad::Model& m, const Vec3& by) {
    Transform3 t = Transform3::Identity();
    t.translation() = by;
    return cad::transformed(m, t);
}

/// 40 x 60 mm, 6 mm in the jaws, its corners rounded by `corner` and its +Y end `slant` out at -X.
cad::Model block(double corner = 0.0, double slant = 0.0) {
    const std::vector<Vec3> outline{
        {-20, -30, -6}, {20, -30, -6}, {20, 30, -6}, {-20, 30 + slant, -6}};
    cad::Model m = cad::prismSolid(outline, {0, 0, 16});
    if (corner > 0.0) {
        for (const double x : {-1.0, 1.0}) {
            for (const double y : {-1.0, 1.0}) {
                const Vec3 at(x * (20 - corner), y * (30 - corner), -7);
                const cad::Model square =
                    cad::boxSolid({std::min(at.x(), x * 21), std::min(at.y(), y * 31), -7},
                                  {corner + 1, corner + 1, 18});
                m = cad::subtracted(
                    m, cad::subtracted(square, cad::cylinderSolid(at, Vec3::UnitZ(), corner, 18)));
            }
        }
    }
    return m;
}

/// A step half way along, wider above: a floor 3 mm under the jaw tops at all four sides.
cad::Model stepped() {
    cad::Model m = cad::boxSolid({-22, -34, -6}, {44, 68, 16});
    return cad::subtracted(m, cad::subtracted(cad::boxSolid({-30, -40, -7}, {60, 80, 4}),
                                              cad::boxSolid({-18, -30, -8}, {36, 60, 6})));
}

/// The flat face that looks along `normal`, furthest along it.
int faceOf(const cad::Model& m, const Vec3& normal) {
    int found = 0;
    double most = -1e9;
    for (int f = 1; f <= cad::subShapeCount(m, T::Face); ++f) {
        const auto g = cad::subShapeGeometry(m, T::Face, f);
        if (g.kind == cad::SubShapeGeometry::Kind::Plane &&
            g.direction.dot(normal.normalized()) > 0.9999 && g.point.dot(normal) > most) {
            most = g.point.dot(normal);
            found = f;
        }
    }
    REQUIRE(found > 0);
    return found;
}

SoftJawBlanks between(cad::Model part, double gap) {
    SoftJawBlanks in;
    in.part = std::move(part);
    in.names = {"'One jaw'", "'Other jaw'"};
    in.blanks = {cad::boxSolid({-gap / 2 - 35, -50, -30}, {35, 100, 30}),
                 cad::boxSolid({gap / 2, -50, -30}, {35, 100, 30})};
    return in;
}

std::array<cad::Model, 2> cut(const SoftJawBlanks& in, double gap, double clearance,
                              double relief = 0.0) {
    CancelToken cancel;
    NullProgress progress;
    return cutSoftJaws(in, gap, clearance, relief, LengthUnit::Millimeter, cancel, progress);
}

double overlap(const cad::Model& a, const cad::Model& b) {
    return a.info().volume - cad::subtracted(a, b).info().volume;
}

constexpr double kGap = 3.0;
constexpr double kNone = 0.035; ///< Walls that touch share this, half a micron deep [mm2].

/// What there is of a solid at heights from the part's bottom to the jaw tops, none at a floor.
using Layers = std::vector<geom2d::Regions>;
Layers layersOf(const cad::Model& m) {
    Layers out;
    for (const double z : {-5.95, -4.6, -3.05, -2.95, -1.5, -0.05}) {
        out.push_back(cad::sectionAtZ(m, z, 1e-4));
    }
    return out;
}

/// The most that `a`, moved by `by`, and `b` have in common at one height [mm2].
double shared(const Layers& a, const Vec2& by, const Layers& b) {
    double most = 0.0;
    for (std::size_t i = 0; i < a.size(); ++i) {
        geom2d::Regions there = a[i];
        const auto shift = [&](geom2d::Polyline& line) {
            std::vector<geom2d::Vertex> v = line.vertices();
            for (geom2d::Vertex& p : v) {
                p.p += by;
            }
            line = geom2d::Polyline(std::move(v), true);
        };
        for (geom2d::Region& r : there) {
            shift(r.outer);
            std::ranges::for_each(r.holes, shift);
        }
        most = std::max(
            most, geom2d::totalArea(geom2d::intersect(there, b[i], {.chordTolerance = 1e-4})));
    }
    return most;
}

/// The jaw as it holds the part: in by the clearance.
cad::Model held(const std::array<cad::Model, 2>& jaws, std::size_t j, double clearance) {
    return moved(jaws[j], {j == 0 ? clearance : -clearance, 0, 0});
}

} // namespace

TEST_CASE("a stop sets the part along the jaws at its own size", "[document][softjaws][stops]") {
    struct Case {
        const char* name;
        cad::Model part;
        Vec3 plus; ///< The way its +Y end looks.
    };
    const std::vector<Case> cases{{"square", block(), Vec3::UnitY()},
                                  {"rounded corners", block(8), Vec3::UnitY()},
                                  {"slanted end", block(0, 15), Vec3(15, 40, 0).normalized()},
                                  {"stepped", stepped(), Vec3::UnitY()}};
    const std::size_t fixed = GENERATE(0U, 1U);
    const double clearance = GENERATE(0.0254, 0.2);
    const double relief = GENERATE(0.0, 6.0);
    const bool flat = GENERATE(false, true);
    for (const Case& c : cases) {
        const int low = faceOf(c.part, -Vec3::UnitY());
        const int high = faceOf(c.part, c.plus);
        for (const auto& stops : std::vector<std::vector<int>>{{low}, {high}, {low, high}}) {
            CAPTURE(c.name, fixed, clearance, relief, flat, stops);
            SoftJawBlanks in = between(c.part, kGap);
            in.fixed = fixed;
            in.stops = stops;
            in.flat = flat;
            // The first jaw could not come off the slanted end, so it has no wall there.
            const bool open = std::string(c.name) == "slanted end";
            if (open && fixed == 0 && std::ranges::count(stops, high) > 0) {
                CHECK_THROWS_MATCHES(
                    cut(in, kGap, clearance, relief), Error,
                    MessageMatches(ContainsSubstring("pull straight back past the part")));
                continue;
            }
            const auto jaws = cut(in, kGap, clearance, relief);
            const Layers part = layersOf(c.part);
            const std::array<Layers, 2> walls{layersOf(jaws[0]), layersOf(jaws[1])};
            const auto in2 = [&](std::size_t j) {
                return Vec2(j == 0 ? clearance : -clearance, 0.0); // as it holds the part
            };
            for (std::size_t j = 0; j < 2; ++j) {
                // From closed on the part, past where it was cut, to well off it; and lifted out.
                for (const double back : {0.0, 0.5 * clearance, clearance, 1.0, 20.0}) {
                    CAPTURE(j, back);
                    CHECK(shared(walls[j], in2(j) + Vec2(j == 0 ? -back : back, 0.0), part) <
                          kNone);
                }
                CHECK(overlap(held(jaws, j, clearance), moved(c.part, {0, 0, 2})) < 0.25);
            }
            const auto on = [&](std::size_t j, double by) {
                return shared(walls[j], in2(j) - Vec2(0.0, by), part);
            };
            for (const double way : {-1.0, 1.0}) {
                const bool stopped = std::ranges::count(stops, way < 0 ? low : high) > 0;
                CAPTURE(way);
                // 5 um on at a stop is in the jaw; without one there is the clearance. (The rounds
                // of the corners touch sooner: the jaw came in by the clearance.)
                const bool square = std::string(c.name) != "rounded corners";
                if (stopped) {
                    CHECK(on(fixed, way * 0.005) > kNone);
                } else {
                    CHECK(on(fixed, way * 0.5 * clearance) < (square ? kNone : 0.2));
                    CHECK((open || on(fixed, way * 3.0 * clearance) > 0.2));
                }
                if (!flat) {
                    CHECK(on(1 - fixed, way * 0.5 * clearance) < (square ? kNone : 0.2));
                    CHECK((open || on(1 - fixed, way * 3.0 * clearance) > 0.2));
                } else if (c.plus == Vec3::UnitY()) {
                    CHECK(on(1 - fixed, way * 4.0) < kNone); // free along it
                }
            }
        }
    }
}

TEST_CASE("a stop on a round part sets it both ways along the jaws",
          "[document][softjaws][stops]") {
    const cad::Model bar = cad::cylinderSolid({0, 0, -6}, Vec3::UnitZ(), 20, 16);
    int side = 0;
    for (int f = 1; f <= cad::subShapeCount(bar, T::Face); ++f) {
        side = cad::subShapeGeometry(bar, T::Face, f).kind == cad::SubShapeGeometry::Kind::Plane
                   ? side
                   : f;
    }
    SoftJawBlanks in = between(bar, kGap);
    in.stops = {side};
    const auto jaws = cut(in, kGap, 0.2);
    const Layers part = layersOf(bar);
    const Layers first = layersOf(jaws[0]);
    const Layers second = layersOf(jaws[1]);
    for (const double back : {0.0, 0.1, 0.2, 5.0}) {
        CAPTURE(back);
        CHECK(shared(first, {0.2 - back, 0}, part) < kNone);
        CHECK(shared(second, {back - 0.2, 0}, part) < kNone);
    }
    for (const double way : {-1.0, 1.0}) {
        const double at = shared(first, {0.2, way * 0.1}, part);
        CHECK(at > 1.0);
        CHECK(shared(second, {-0.2, way * 0.1}, part) < at / 2);
    }
}

TEST_CASE("a stop's wall runs on into the rounded corner beside it",
          "[document][softjaws][stops]") {
    // It would have a notch as deep as the clearance where the end's flat stops.
    SoftJawBlanks in = between(block(8), kGap);
    const auto plain = cut(in, kGap, 0.2);
    in.stops = {faceOf(in.part, Vec3::UnitY())};
    const auto jaws = cut(in, kGap, 0.2);
    CHECK(cad::subShapeCount(jaws[0], T::Face) <= cad::subShapeCount(plain[0], T::Face) + 1);
    CHECK(overlap(jaws[1], plain[1]) == Catch::Approx(plain[1].info().volume));
    CHECK(jaws[1].info().volume == Catch::Approx(plain[1].info().volume));
}

TEST_CASE("a flat moving jaw has one straight wall across at each floor",
          "[document][softjaws][stops]") {
    const double clearance = GENERATE(0.0, 0.1);
    const std::size_t fixed = GENERATE(0U, 1U);
    CAPTURE(clearance, fixed);
    const auto taken = [&](const cad::Model& part) {
        SoftJawBlanks in = between(part, kGap);
        const auto shaped = cut(in, kGap, clearance);
        in.flat = true;
        in.fixed = fixed;
        const auto jaws = cut(in, kGap, clearance);
        CHECK(jaws[fixed].info().volume == Catch::Approx(shaped[fixed].info().volume));
        CHECK(overlap(held(jaws, 1 - fixed, clearance), part) < kNone);
        // Moved onto the jaw, the part hits it.
        CHECK(overlap(held(jaws, 1 - fixed, clearance),
                      moved(part, {fixed == 0 ? 0.05 : -0.05, 0, 0})) > 0.1);
        return in.blanks[1 - fixed].info().volume - jaws[1 - fixed].info().volume;
    };
    const double open = kGap / 2 - clearance;
    // From the gap to the part's side, all along the jaw.
    CHECK(taken(block()) == Catch::Approx((20 - open) * 100 * 6).epsilon(1e-6));
    CHECK(taken(stepped()) ==
          Catch::Approx(((18 - open) * 3 + (22 - open) * 3) * 100).epsilon(1e-6));
    // A bar touches it along a line.
    CHECK(taken(cad::cylinderSolid({0, 0, -6}, Vec3::UnitZ(), 20, 16)) ==
          Catch::Approx((20 - open) * 100 * 6).epsilon(1e-4));
}

TEST_CASE("a flat moving jaw may be shorter than the part", "[document][softjaws][stops]") {
    SoftJawBlanks in = between(block(), kGap);
    in.blanks[1] = cad::boxSolid({kGap / 2, -20, -30}, {35, 40, 30});
    CHECK_THROWS_MATCHES(cut(in, kGap, 0.0), Error,
                         MessageMatches(ContainsSubstring("reaches past the end")));
    in.flat = true;
    const auto jaws = cut(in, kGap, 0.0);
    CHECK(overlap(jaws[1], in.part) < kNone);
}

TEST_CASE("a flat moving jaw touches a part that slopes on past its end",
          "[document][softjaws][stops]") {
    const double clearance = GENERATE(0.0, 0.0254, 0.2);
    const double way = GENERATE(-1.0, 1.0);
    CAPTURE(clearance, way);
    // Widest at its end, 10 mm past the jaw's: 30 from the middle where the jaw ends.
    std::vector<Vec3> outline{{-20, -30, -6}, {5, -30, -6}, {35, 30, -6}, {-20, 30, -6}};
    for (Vec3& p : outline) {
        p.x() *= way;
    }
    SoftJawBlanks in = between(cad::prismSolid(outline, {0, 0, 16}), kGap);
    const std::size_t flat = way > 0 ? 1 : 0;
    in.blanks[flat] = cad::boxSolid({way > 0 ? kGap / 2 : -kGap / 2 - 45, -20, -30}, {45, 40, 30});
    in.flat = true;
    in.fixed = 1 - flat;
    const auto jaws = cut(in, kGap, clearance);
    CHECK(in.blanks[flat].info().volume - jaws[flat].info().volume ==
          Catch::Approx((30 + clearance - kGap / 2) * 40 * 6).epsilon(1e-6));
    CHECK(overlap(held(jaws, flat, clearance), in.part) < kNone);
    CHECK(overlap(held(jaws, flat, clearance), moved(in.part, {way * 0.05, 0, 0})) > 1e-3);
}

TEST_CASE("a flat jaw needs some wall left where the part touches it",
          "[document][softjaws][stops]") {
    const double clearance = GENERATE(0.0, 0.0254, 0.5);
    const std::size_t flat = GENERATE(0U, 1U);
    CAPTURE(clearance, flat);
    const auto refusal = [&](const cad::Model& part, const std::vector<cad::Model>& hollows) {
        SoftJawBlanks in = between(part, kGap);
        in.flat = true;
        in.fixed = 1 - flat;
        for (const cad::Model& hollow : hollows) {
            in.blanks[flat] = cad::subtracted(in.blanks[flat], hollow);
        }
        try {
            (void)cut(in, kGap, clearance);
        } catch (const Error& e) {
            return std::string(e.what());
        }
        return std::string();
    };
    // A bar touches the jaw along one line, at Y 0. Open to the gap, 2 mm past where it does.
    const auto notch = [](double y, double width, double z) {
        return cad::boxSolid({-22, y, z}, {44, width, 50});
    };
    const cad::Model bar = cad::cylinderSolid({0, 0, -6}, Vec3::UnitZ(), 20, 16);
    CHECK(refusal(bar, {}).empty());
    CHECK_THAT(refusal(bar, {notch(-2, 4, -40)}), ContainsSubstring("no wall left"));
    CHECK(refusal(bar, {notch(-2, 4, -3)}).empty()); // the lower half is left
    CHECK(refusal(bar, {notch(1, 4, -40)}).empty()); // beside the line
    // A bolt hole across the line.
    CHECK(refusal(bar, {cad::cylinderSolid({-50, 0, -3}, Vec3::UnitX(), 2, 100)}).empty());
    // A flat side is held beside a notch, and not when it has none of the wall.
    CHECK(refusal(block(), {notch(-2, 4, -40)}).empty());
    CHECK_THAT(refusal(block(), {notch(-31, 62, -40)}), ContainsSubstring("no wall left"));
}

TEST_CASE("a stop that cannot set the part along the jaws is refused with the reason",
          "[document][softjaws][stops]") {
    const auto refusal = [](const cad::Model& part, int face, std::size_t fixed = 0) {
        SoftJawBlanks in = between(part, kGap);
        in.stops = {face};
        in.fixed = fixed;
        try {
            (void)cut(in, kGap, 0.05);
        } catch (const Error& e) {
            return std::string(e.what());
        }
        return std::string();
    };
    const cad::Model part = block();
    CHECK_THAT(refusal(part, faceOf(part, Vec3::UnitZ())), ContainsSubstring("not upright"));
    CHECK_THAT(refusal(part, faceOf(part, Vec3::UnitX())), ContainsSubstring("straight across"));
    // A notch in the end above the jaw tops.
    const cad::Model high = cad::subtracted(part, cad::boxSolid({-30, 20, 4}, {60, 20, 20}));
    int upper = 0;
    for (int f = 1; f <= cad::subShapeCount(high, T::Face); ++f) {
        const auto g = cad::subShapeGeometry(high, T::Face, f);
        upper = g.direction.y() > 0.99 && std::abs(g.point.y() - 20) < 1e-6 ? f : upper;
    }
    CHECK_THAT(refusal(high, upper), ContainsSubstring("above the jaw tops"));
    // The end of a tongue that only the other jaw has.
    const std::vector<Vec3> outline{{-20, -30, -6}, {20, -30, -6}, {20, 30, -6},
                                    {8, 30, -6},    {8, 10, -6},   {-20, 10, -6}};
    const cad::Model ell = cad::prismSolid(outline, {0, 0, 16});
    const int tongue = faceOf(ell, Vec3::UnitY());
    CHECK_THAT(refusal(ell, tongue, 0), ContainsSubstring("does not reach into 'One jaw'"));
    CHECK(refusal(ell, tongue, 1).empty());
}

TEST_CASE("a stop behind an overhang is cleared, or the jaw stays solid there",
          "[document][softjaws][stops]") {
    // A square notch turned into the corner at -X, +Y: its short wall looks back at the other jaw.
    const Vec3 inside(-12, 9, -7);
    const Vec3 corner(-20, 14, -7);
    const Vec3 end(-5, 20, -7);
    const Vec3 up = inside + 4.0 * (corner - inside);
    const Vec3 out = inside + 4.0 * (end - inside);
    const std::vector<Vec3> notch{inside, out, up + out - inside, up};
    cad::Model part = cad::subtracted(block(), cad::prismSolid(notch, {0, 0, 18}));
    Vec3 shortWall = Vec3(5, 8, 0).normalized();
    Vec3 longWall = Vec3(-11, 7, 0).normalized();
    const std::size_t fixed = GENERATE(0U, 1U);
    const double way = fixed == 0 ? 1.0 : -1.0;
    if (fixed == 1) {
        part =
            cad::transformed(part, Transform3(Eigen::AngleAxisd(std::numbers::pi, Vec3::UnitZ())));
        shortWall = -shortWall;
        longWall = -longWall;
    }
    const double clearance = GENERATE(0.0, 0.0254, 0.2);
    const double relief = GENERATE(0.0, 3.3);
    const bool both = GENERATE(false, true);
    CAPTURE(fixed, clearance, relief, both);
    const int face = faceOf(part, shortWall);
    SoftJawBlanks in = between(part, kGap);
    in.fixed = fixed;
    const auto plain = cut(in, kGap, clearance, relief);
    in.stops = {face};
    if (both) {
        in.stops.push_back(faceOf(part, longWall));
        CHECK_NOTHROW([&] {
            SoftJawBlanks one = in;
            one.stops = {in.stops[1]}; // the long wall is no overhang
            (void)cut(one, kGap, clearance, relief);
        }());
    }
    try {
        (void)cut(in, kGap, clearance, relief);
        FAIL("the jaw is cleared there");
    } catch (const SoftJawStopError& e) {
        CHECK(e.overhang());
        CHECK(e.face() == face);
        CHECK_THAT(e.what(), ContainsSubstring("Face " + std::to_string(face) +
                                               " so it can pull straight back"));
    }
    in.solidStops = {face};
    const auto jaws = cut(in, kGap, clearance, relief);
    // More of the fixed jaw is left, and the other one is as it was.
    CHECK(jaws[fixed].info().volume > plain[fixed].info().volume + 20.0);
    CHECK(jaws[1 - fixed].info().volume == Catch::Approx(plain[1 - fixed].info().volume));
    CHECK(overlap(jaws[1 - fixed], plain[1 - fixed]) ==
          Catch::Approx(plain[1 - fixed].info().volume));
    const Layers walls = layersOf(jaws[fixed]);
    const Layers held0 = layersOf(part);
    // From where it is cut to closed on the part, and lifted out from either.
    for (const double by : {0.0, 0.25, 0.5, 0.75, 1.0}) {
        const double x = way * by * clearance;
        CAPTURE(by);
        CHECK(shared(walls, {x, 0.0}, held0) < kNone);
        for (const double z : {0.5, 2.0, 5.0}) {
            // The walls touch where the jaw is closed, as they do without the stop.
            const cad::Model lifted = moved(part, {0, 0, z});
            // Touching walls can measure as less than nothing (seen on macOS).
            CHECK(overlap(moved(jaws[fixed], {x, 0, 0}), lifted) <
                  std::max(0.0, overlap(moved(plain[fixed], {x, 0, 0}), lifted)) + 0.01);
        }
    }
    // The part's own size where it is cut, and it cannot pull straight back.
    CHECK(shared(walls, {0.0, -way * 0.02}, held0) > kNone);
    CHECK(shared(walls, {-way * 1.0, 0.0}, held0) > 1.0);
    // Both jaws moving, neither can stay solid.
    in.bothMove = true;
    CHECK_THROWS_MATCHES(cut(in, kGap, clearance, relief), Error,
                         MessageMatches(ContainsSubstring("both jaws of this vise move")));
    in.solidStops.clear();
    CHECK_THROWS_MATCHES(cut(in, kGap, clearance, relief), Error,
                         MessageMatches(ContainsSubstring("both jaws of this vise move")));
}

TEST_CASE("a jaw solid at a stop stays out of a recess that opens into the notch",
          "[document][softjaws][stops]") {
    // The notch of the case above, and a round recess in the underside that just reaches its tip.
    const Vec3 inside(-12, 9, -7);
    const Vec3 corner(-20, 14, -7);
    const Vec3 end(-5, 20, -7);
    const Vec3 up = inside + 4.0 * (corner - inside);
    const Vec3 out = inside + 4.0 * (end - inside);
    const std::vector<Vec3> notch{inside, out, up + out - inside, up};
    const cad::Model notched = cad::subtracted(block(), cad::prismSolid(notch, {0, 0, 18}));
    const cad::Model recess = cad::cylinderSolid({-10.9, 4.3, -6}, Vec3::UnitZ(), 5.0, 1.5);
    const cad::Model part = cad::subtracted(notched, recess);
    const double clearance = GENERATE(0.0, 0.0254, 0.2);
    const double relief = GENERATE(0.0, 3.3);
    CAPTURE(clearance, relief);
    const auto solidAt = [&](const cad::Model& of) {
        SoftJawBlanks in = between(of, kGap);
        in.stops = {faceOf(of, Vec3(5, 8, 0))};
        in.solidStops = in.stops;
        return cut(in, kGap, clearance, relief)[0];
    };
    const cad::Model jaw = solidAt(part);
    const cad::Model without = solidAt(notched);
    // Nothing of the jaw is under the part there, and the rest is as without the recess.
    CHECK(overlap(jaw, cad::subtracted(recess, cad::prismSolid(notch, {0, 0, 18}))) < 0.01);
    CHECK(jaw.info().volume == Catch::Approx(without.info().volume).margin(0.5));
}

TEST_CASE("a round that the jaw's wall only runs past is no stop", "[document][softjaws][stops]") {
    // Only the other jaw has the round corner's wall.
    const std::vector<Vec3> outline{{-20, -30, -6}, {20, -30, -6}, {20, 30, -6},
                                    {8, 30, -6},    {8, 10, -6},   {-20, 10, -6}};
    const cad::Model square = cad::boxSolid({12, 22, -7}, {9, 9, 18});
    const cad::Model part = cad::subtracted(
        cad::prismSolid(outline, {0, 0, 16}),
        cad::subtracted(square, cad::cylinderSolid({12, 22, -7}, Vec3::UnitZ(), 8, 18)));
    int round = 0;
    for (int f = 1; f <= cad::subShapeCount(part, T::Face); ++f) {
        round =
            cad::subShapeGeometry(part, T::Face, f).kind == cad::SubShapeGeometry::Kind::Cylinder
                ? f
                : round;
    }
    REQUIRE(round > 0);
    SoftJawBlanks in = between(part, kGap);
    in.stops = {round};
    CHECK_THROWS_MATCHES(cut(in, kGap, 0.2), Error,
                         MessageMatches(ContainsSubstring("does not reach into")));
    in.fixed = 1;
    CHECK_NOTHROW(cut(in, kGap, 0.2));
}

TEST_CASE("a stop needs some of its wall left in a jaw with a notch or hole there",
          "[document][softjaws][stops]") {
    const auto refusal = [](const cad::Model& part, const cad::Model& hollow, double clearance) {
        SoftJawBlanks in = between(part, kGap);
        in.blanks[0] = cad::subtracted(in.blanks[0], hollow);
        in.stops = {faceOf(part, Vec3::UnitY())};
        try {
            (void)cut(in, kGap, clearance);
        } catch (const Error& e) {
            return std::string(e.what());
        }
        return std::string();
    };
    const double clearance = GENERATE(0.0, 0.0254, 0.5);
    CAPTURE(clearance);
    const cad::Model part = cad::boxSolid({-10, -10, -6}, {20, 20, 16});
    // Open to the gap, past the part's end: all the way down, half way, and beside most of it.
    CHECK_THAT(refusal(part, cad::boxSolid({-15, 9, -40}, {20, 3, 50}), clearance),
               ContainsSubstring("a notch or a hole there"));
    CHECK(refusal(part, cad::boxSolid({-15, 9, -3}, {20, 3, 10}), clearance).empty());
    CHECK(refusal(part, cad::boxSolid({-9, 9, -40}, {20, 3, 50}), clearance).empty());
    // A bolt hole across the end, and one clear of it.
    CHECK(
        refusal(part, cad::cylinderSolid({-50, 10, -3}, Vec3::UnitX(), 2, 60), clearance).empty());
    CHECK(
        refusal(part, cad::cylinderSolid({-50, 40, -20}, Vec3::UnitX(), 2, 60), clearance).empty());
    // The end of the upper step, with a notch there that leaves the wall of the lower one.
    CHECK_THAT(refusal(stepped(), cad::boxSolid({-30, 29, -3}, {40, 12, 10}), clearance),
               ContainsSubstring("a notch or a hole there"));
}

namespace {

struct Held {
    Document doc;
    Uuid part;
    Uuid setup;

    explicit Held(double clearance, const WorkholdingPackage& vise = ::ocam::test::softJawVise(),
                  const cad::Model& model = cad::boxSolid({0, 0, 0}, {60, 40, 25})) {
        part = ::ocam::test::edit(doc).addImportedModel(::ocam::test::imported("Part", model));
        setup = ::ocam::test::edit(doc).addSetup(part);
        CancelToken cancel;
        NullProgress progress;
        doc.useWorkholding(vise, importWorkholdingBodies(vise, cancel, progress), setup);
        change([&](Setup& s) {
            s.workholding->rotation = 90;
            s.workholding->softJaws->clearance = clearance;
        });
    }
    void change(const std::function<void(Setup&)>& f) {
        ::ocam::test::edit(doc).modify("change", [&](Project& p) { f(*p.findSetup(setup)); });
    }
    const Setup& holds() const { return *doc.project().findSetup(setup); }
    SoftJawsReport generate() { return ::ocam::test::edit(doc).generateSoftJaws(setup); }
    ShapeRef face(const Uuid& model, const Vec3& normal) const {
        const cad::Model& m = *doc.model(model);
        const int f = faceOf(m, normal);
        return {model, T::Face, f, cad::signatureOf(m, T::Face, f)};
    }
};

/// Makes the vise's other jaw move as well, the opposite way.
void bothMove(WorkholdingTemplate& w) {
    WorkholdingMember other;
    other.name = "Opposite jaw";
    other.direction = -w.members.front().direction;
    other.minTravel = w.members.front().minTravel;
    other.maxTravel = w.members.front().maxTravel;
    other.linkedTo = w.members.front().name;
    w.members.push_back(other);
    for (WorkholdingPart& p : w.parts) {
        if (p.name.starts_with("Fixed")) {
            p.member = other.name;
        }
    }
    REQUIRE(w.validate().empty());
}

WorkholdingPackage selfCentring() {
    WorkholdingPackage pkg = ::ocam::test::softJawVise();
    bothMove(pkg.workholding);
    return pkg;
}

} // namespace

TEST_CASE("a zero picked on a stop's wall is on the part's end, also when the project is reopened",
          "[document][softjaws][stops][wcs]") {
    const bool flat = GENERATE(false, true);
    Held h(0.2);
    h.change([&](Setup& s) {
        s.workholding->softJaws->stops = {SoftJawStop{h.face(h.part, Vec3::UnitX())}};
        s.workholding->softJaws->flat = flat;
    });
    const Uuid jaws = h.generate().model;
    CHECK_FALSE(softJawsOutOfDate(h.doc, h.holds()));
    // The wall the part's end is against: it looks back at it, 0.2 mm nearer than without a stop.
    const cad::Model& m = *h.doc.model(jaws);
    const Transform3 at = h.doc.project().findModel(jaws)->placement.toParent();
    int wall = 0;
    for (int f = 1; f <= cad::subShapeCount(m, T::Face); ++f) {
        const auto g = cad::subShapeGeometry(m, T::Face, f);
        if (g.kind == cad::SubShapeGeometry::Kind::Plane &&
            (at.linear() * g.direction).x() < -0.9999 &&
            std::abs((at * g.point).x() - 60.0) < 1e-3) {
            wall = f;
        }
    }
    REQUIRE(wall > 0);
    h.change([&](Setup& s) {
        WcsOrigin o;
        o.from = OriginFrom::Point;
        o.point = ShapeRef{jaws, T::Face, wall, cad::signatureOf(m, T::Face, wall)};
        s.originFrom = o;
    });
    const auto onEnd = [&](const Document& doc) {
        CHECK(std::abs(doc.project().findSetup(h.setup)->wcs.origin.x() - 60.0) < 1e-3);
    };
    onEnd(h.doc);
    const auto file = std::filesystem::temp_directory_path() /
                      (flat ? "ocam_stop_zero_flat.ocam" : "ocam_stop_zero.ocam");
    h.doc.save(file);
    Document again = Document::open(file);
    onEnd(again);
    CHECK(again.project() == h.doc.project());
    CHECK_FALSE(softJawsOutOfDate(again, *again.project().findSetup(h.setup)));
    // Generated again with another clearance the wall is where it was, and so is the zero.
    ::ocam::test::edit(again).modify("clearance", [&](Project& p) {
        p.findSetup(h.setup)->workholding->softJaws->clearance = 0.4;
    });
    CHECK(softJawsOutOfDate(again, *again.project().findSetup(h.setup)));
    CHECK(::ocam::test::edit(again).generateSoftJaws(h.setup).picks.broken.empty());
    onEnd(again);
    std::filesystem::remove(file);
}

TEST_CASE("a stop follows its face when the part's model is replaced, or is reported",
          "[document][softjaws][stops]") {
    Held h(0.1);
    h.change([&](Setup& s) {
        s.workholding->softJaws->stops = {SoftJawStop{h.face(h.part, Vec3::UnitX())}};
    });
    h.generate();
    const auto replace = [&](const cad::Model& with) {
        return ::ocam::test::edit(h.doc).replaceModel(h.part, ::ocam::test::imported("New", with));
    };
    SECTION("the same face, numbered otherwise") {
        const auto r =
            replace(cad::subtracted(cad::boxSolid({0, 0, 0}, {60, 40, 25}),
                                    cad::cylinderSolid({20, 20, -1}, Vec3::UnitZ(), 5, 40)));
        CHECK(r.broken.empty());
        CHECK(softJawsOutOfDate(h.doc, h.holds())); // another part
        h.generate();
        CHECK(h.holds().workholding->softJaws->stops.size() == 1);
        CHECK(h.holds().workholding->softJaws->stops[0].index ==
              faceOf(*h.doc.model(h.part), Vec3::UnitX()));
    }
    SECTION("gone") {
        const auto r = replace(cad::cylinderSolid({30, 20, 0}, Vec3::UnitZ(), 20, 25));
        REQUIRE(r.broken.size() == 1);
        CHECK(r.broken[0].modelId == h.part);
        const Json check = commands::query(h.doc, "project.check", Json::object());
        REQUIRE(check.at("broken").size() == 1);
        CHECK(check.at("broken")[0].at("setup").at("id") == h.setup.toString());
        CHECK(check.at("broken")[0].at("what") == "soft_jaws/stops");
        CHECK(check.at("ok") == false);
        CHECK(h.holds().workholding->softJaws->stops.size() == 1); // kept, to be picked again
        CHECK(softJawsOutOfDate(h.doc, h.holds()));
        CHECK_THROWS_MATCHES(h.generate(), Error,
                             MessageMatches(ContainsSubstring("no longer on the part")));
    }
}

TEST_CASE("a self-centring vise takes stops on its first jaw and no flat jaw",
          "[document][softjaws][stops]") {
    Held h(0.1, selfCentring());
    const WorkholdingTemplate& w = h.doc.project().workholdings.front();
    CHECK_FALSE(fixedSoftJaw(w, w.holdings.front()));
    const WorkholdingTemplate one = ::ocam::test::softJawVise().workholding;
    CHECK(fixedSoftJaw(one, one.holdings.front()) == 0);
    h.change([&](Setup& s) {
        s.workholding->softJaws->stops = {SoftJawStop{h.face(h.part, Vec3::UnitX())}};
    });
    const auto made = h.generate();
    CHECK(h.doc.project().findModel(made.model)->softJaws->fixed == 0);
    const std::string setup = h.setup.toString();
    CHECK_THROWS_MATCHES(
        commands::run(h.doc, "setup.workholding",
                      {{"setup", setup}, {"fields", {{"soft_jaws", {{"moving_jaw", "flat"}}}}}}),
        Error, MessageMatches(ContainsSubstring("both jaws")));
    h.change([](Setup& s) { s.workholding->softJaws->flat = true; });
    CHECK_THROWS_MATCHES(h.generate(), Error, MessageMatches(ContainsSubstring("both jaws")));
}

TEST_CASE("jaws solid at a stop are refused once both jaws of the vise move",
          "[document][softjaws][stops]") {
    int made = 0;
    for (const double side : {-1.0, 1.0}) {
        // Modelled as far apart as the jaws are cut, all of the vise stays where it is.
        Held h(0.05,
               ::ocam::test::softJawVise(::ocam::test::JawsAre::OwnModels, 55.0, 15.0, 0.0, kGap),
               ::ocam::test::softJawNotchedLever(side));
        const Vec3 wall = Vec3(-4.7, -side * 3.0, 0).normalized();
        h.change([&](Setup& s) {
            s.workholding->softJaws->gap = kGap;
            s.workholding->softJaws->stops = {SoftJawStop{h.face(h.part, wall), true}};
        });
        try {
            h.generate();
        } catch (const Error& e) {
            CHECK_THAT(std::string(e.what()), ContainsSubstring("does not reach into"));
            continue;
        }
        ++made;
        CHECK_FALSE(softJawsOutOfDate(h.doc, h.holds()));
        ::ocam::test::edit(h.doc).modify("Both jaws move",
                                         [](Project& p) { bothMove(p.workholdings.front()); });
        CHECK(softJawsOutOfDate(h.doc, h.holds()));
        CHECK_THROWS_MATCHES(h.generate(), Error, MessageMatches(ContainsSubstring("both jaws")));
    }
    CHECK(made == 1);
}

TEST_CASE("stops and a flat jaw by commands", "[document][softjaws][stops][commands]") {
    Held h(0.1);
    Document& doc = h.doc;
    const std::string setup = h.setup.toString();
    const auto run = [&](const Json& args) {
        return commands::run(doc, "setup.workholding", args);
    };
    const auto id = [&](GeometryKind kind, int index) {
        return geometryId(doc.project(), *doc.project().findModel(h.part), kind, index);
    };
    const std::string end = id(GeometryKind::Face, faceOf(*doc.model(h.part), Vec3::UnitX()));
    Json got = run({{"setup", setup},
                    {"stops", {end}},
                    {"fields", {{"soft_jaws", {{"moving_jaw", "flat"}}}}}})
                   .at("soft_jaws");
    CHECK(got.at("stops").at(0).at("id") == end);
    CHECK(got.at("moving_jaw") == "flat");
    const Json made = commands::run(doc, "setup.generate_soft_jaws", {{"setup", setup}});
    CHECK(made.at("model").at("soft_jaws").at("moving_jaw") == "flat");
    CHECK(made.at("model").at("soft_jaws").at("stops").size() == 1);
    // Other fields leave them.
    got =
        run({{"setup", setup}, {"fields", {{"soft_jaws", {{"clearance", 0.2}}}}}}).at("soft_jaws");
    CHECK(got.at("stops").size() == 1);
    CHECK(got.at("out_of_date") == true);
    CHECK_THROWS_MATCHES(run({{"setup", setup}, {"stops", {id(GeometryKind::Edge, 1)}}}), Error,
                         MessageMatches(ContainsSubstring("a face of the setup's part")));
    got = run({{"setup", setup},
               {"stops", Json::array()},
               {"fields", {{"soft_jaws", {{"moving_jaw", "part_shape"}}}}}})
              .at("soft_jaws");
    CHECK(got.at("stops").empty());
    CHECK(got.at("moving_jaw") == "part_shape");
}

TEST_CASE("a jaw stays solid at a stop behind an overhang by commands and in the project",
          "[document][softjaws][stops][commands]") {
    // The notch is on the fixed jaw's side with one of the two levers.
    const auto shortWall = [](double side) {
        return Vec3(-4.7, -side * 3.0, 0).normalized();
    };
    int asked = 0;
    for (const double side : {-1.0, 1.0}) {
        Held h(0.05, ::ocam::test::softJawVise(), ::ocam::test::softJawNotchedLever(side));
        Document& doc = h.doc;
        const std::string setup = h.setup.toString();
        const int face = faceOf(*doc.model(h.part), shortWall(side));
        const std::string id =
            geometryId(doc.project(), *doc.project().findModel(h.part), GeometryKind::Face, face);
        commands::run(doc, "setup.workholding", {{"setup", setup}, {"stops", {id}}});
        const Json generate{{"setup", setup}};
        try {
            commands::run(doc, "setup.generate_soft_jaws", generate);
            FAIL("the wall is behind an overhang, or in the other jaw");
        } catch (const Error& e) {
            const std::string why = e.what();
            CHECK_THAT(why, ContainsSubstring("Face " + std::to_string(face)));
            if (why.find("keep_solid") == std::string::npos) {
                CHECK_THAT(why, ContainsSubstring("does not reach into"));
                continue;
            }
            CHECK_THAT(why, ContainsSubstring("pull straight back past the part"));
        }
        ++asked;
        CHECK_THROWS_MATCHES(
            commands::run(doc, "setup.workholding",
                          {{"setup", setup},
                           {"keep_solid",
                            {geometryId(doc.project(), *doc.project().findModel(h.part),
                                        GeometryKind::Face, face == 1 ? 2 : 1)}}}),
            Error, MessageMatches(ContainsSubstring("not one of the stops")));
        const Json got =
            commands::run(doc, "setup.workholding", {{"setup", setup}, {"keep_solid", {id}}});
        CHECK(got.at("soft_jaws").at("stops").at(0).at("keep_solid") == true);
        const Json made = commands::run(doc, "setup.generate_soft_jaws", generate);
        CHECK(made.at("model").at("soft_jaws").at("solid_stops") == Json::array({face}));
        CHECK_FALSE(softJawsOutOfDate(doc, h.holds()));
        CHECK_NOTHROW(h.generate()); // not asked again

        const auto file = std::filesystem::temp_directory_path() /
                          ("ocam_solid_" + Uuid::generate().toString() + ".ocam");
        doc.save(file);
        const Document again = Document::open(file);
        std::filesystem::remove(file);
        CHECK(again.project() == doc.project());
        CHECK_FALSE(softJawsOutOfDate(again, *again.project().findSetup(h.setup)));

        // The stops given again keep it; without it, or with the stop taken out, it is gone.
        commands::run(doc, "setup.workholding", {{"setup", setup}, {"stops", {id}}});
        CHECK(h.holds().workholding->softJaws->stops[0].keepSolid);
        commands::run(doc, "setup.workholding", {{"setup", setup}, {"keep_solid", Json::array()}});
        CHECK_FALSE(h.holds().workholding->softJaws->stops[0].keepSolid);
        CHECK(softJawsOutOfDate(doc, h.holds()));
        commands::run(doc, "setup.workholding", {{"setup", setup}, {"keep_solid", {id}}});
        commands::run(doc, "setup.workholding", {{"setup", setup}, {"stops", Json::array()}});
        commands::run(doc, "setup.workholding", {{"setup", setup}, {"stops", {id}}});
        CHECK_FALSE(h.holds().workholding->softJaws->stops[0].keepSolid);
    }
    CHECK(asked == 1);
}

TEST_CASE("soft jaws start with the vise's usual gap, clearance and corner relief",
          "[document][softjaws][stops]") {
    WorkholdingPackage vise = ::ocam::test::softJawVise();
    CHECK_FALSE(toJson(vise.workholding).contains("soft_jaws_start"));
    vise.workholding.softJawGap = 5.0;
    vise.workholding.softJawClearance = 0.05;
    vise.workholding.softJawRelief = 6.0;
    CHECK(workholdingFromJson(toJson(vise.workholding), "vise") == vise.workholding);

    Document doc;
    const Uuid part = ::ocam::test::edit(doc).addImportedModel(
        ::ocam::test::imported("Part", cad::boxSolid({0, 0, 0}, {60, 40, 25})));
    const Uuid setup = ::ocam::test::edit(doc).addSetup(part);
    CancelToken cancel;
    NullProgress progress;
    const auto use = [&](const WorkholdingPackage& w) {
        doc.useWorkholding(w, importWorkholdingBodies(w, cancel, progress), setup);
        return *doc.project().findSetup(setup)->workholding->softJaws;
    };
    SoftJaws soft = use(vise);
    CHECK(soft.gap == 5.0);
    CHECK(soft.clearance == 0.05);
    CHECK(soft.relief == 6.0);
    // Another value in the library is for the next setup, not for this one.
    vise.workholding.softJawClearance = 0.1;
    CHECK(use(vise).clearance == 0.05);
    // A vise without them: as before.
    soft = use(::ocam::test::softJawVise());
    CHECK(soft == SoftJaws{.gap = doc.project().displayUnit == LengthUnit::Inch ? 3.175 : 3.0});
}
