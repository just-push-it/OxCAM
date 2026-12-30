// SPDX-FileCopyrightText: OxCAM contributors
// SPDX-License-Identifier: GPL-3.0-or-later
//
// The reliefs of soft jaws one by one: listed, changed, sharp, into one wall, and spots kept solid
// (DL-0145, #578).

#include "DocumentProbe.hpp"
#include "SoftJawVise.hpp"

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
#include <ocam/geom2d/PathOps.hpp>

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>
#include <catch2/matchers/catch_matchers_exception.hpp>
#include <catch2/matchers/catch_matchers_string.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <filesystem>
#include <optional>
#include <string>
#include <vector>

using namespace ocam;
using namespace ocam::document;
using Catch::Approx;
using Catch::Matchers::ContainsSubstring;
using Catch::Matchers::MessageMatches;

namespace {

using T = cad::SubShapeType;
using Row = SoftJawReliefRow;
using Relief = SoftJawsSpec::Relief;

constexpr double kGap = 3.0;
constexpr auto kUnit = LengthUnit::Millimeter;

// In the jaws' frame: the vise closes along X, the jaw tops at Z 0.

/// 40 x 60 mm, 6 mm in the jaws, its +Y end `slant` out at -X.
cad::Model block(double slant = 0.0) {
    const std::vector<Vec3> outline{
        {-20, -30, -6}, {20, -30, -6}, {20, 30, -6}, {-20, 30 + slant, -6}};
    return cad::prismSolid(outline, {0, 0, 16});
}

/// A square notch turned into the corner at -X, +Y: its short wall is behind an overhang.
cad::Model notched() {
    const Vec3 inside(-12, 9, -7);
    const Vec3 up = inside + 4.0 * Vec3(-8, 5, 0);
    const Vec3 out = inside + 4.0 * Vec3(7, 11, 0);
    const std::vector<Vec3> notch{inside, out, up + out - inside, up};
    return cad::subtracted(block(), cad::prismSolid(notch, {0, 0, 18}));
}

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

/// The upright edge at a place.
int edgeAt(const cad::Model& m, double x, double y) {
    for (int e = 1; e <= cad::subShapeCount(m, T::Edge); ++e) {
        const auto g = cad::subShapeGeometry(m, T::Edge, e);
        if (g.kind == cad::SubShapeGeometry::Kind::Line && std::abs(g.direction.z()) > 0.9999 &&
            (g.point.head<2>() - Vec2(x, y)).norm() < 1e-6) {
            return e;
        }
    }
    FAIL("no such edge");
    return 0;
}

SoftJawBlanks between(cad::Model part) {
    SoftJawBlanks in;
    in.part = std::move(part);
    in.names = {"'One jaw'", "'Other jaw'"};
    in.blanks = {cad::boxSolid({-kGap / 2 - 35, -50, -30}, {35, 100, 30}),
                 cad::boxSolid({kGap / 2, -50, -30}, {35, 100, 30})};
    return in;
}

std::array<cad::Model, 2> cut(const SoftJawBlanks& in, double clearance, double relief,
                              std::vector<std::string>* warnings = nullptr) {
    CancelToken cancel;
    NullProgress progress;
    return cutSoftJaws(in, kGap, clearance, relief, kUnit, cancel, progress, warnings);
}

std::vector<Row> rows(const SoftJawBlanks& in, double clearance, double relief) {
    return softJawReliefs(in, kGap, clearance, relief, kUnit, CancelToken());
}

std::vector<Row> ofKind(const std::vector<Row>& all, Row::Kind kind) {
    std::vector<Row> out;
    std::ranges::copy_if(all, std::back_inserter(out),
                         [&](const Row& r) { return r.kind == kind; });
    return out;
}

double overlap(const cad::Model& a, const cad::Model& b) {
    return a.info().volume - cad::subtracted(a, b).info().volume;
}

/// What one jaw has that the other has not, within a box about a place.
double differs(const cad::Model& a, const cad::Model& b, const Vec2& at, double size) {
    const cad::Model box =
        cad::boxSolid({at.x() - size, at.y() - size, -7}, {2 * size, 2 * size, 8});
    return std::abs(overlap(a, box) - overlap(b, box)) +
           (overlap(a, box) - overlap(cad::subtracted(a, cad::subtracted(a, b)), box));
}

geom2d::Regions level(const cad::Model& m) {
    return cad::sectionAtZ(m, -3.0, 1e-4);
}
bool solidAt(const geom2d::Regions& jaw, const Vec2& p) {
    return std::ranges::any_of(jaw, [&](const auto& r) { return r.contains(p); });
}
bool isAt(const geom2d::Regions& jaw, const Vec2& p, double within) {
    return std::ranges::any_of(
        jaw, [&](const auto& r) { return geom2d::closestPoint(r.outer, p).distance < within; });
}

} // namespace

TEST_CASE("the reliefs of soft jaws are listed", "[document][softjaws][reliefs]") {
    const double clearance = GENERATE(0.0, 0.0254, 0.2);
    CAPTURE(clearance);
    SECTION("each corner by its edge and walls") {
        const cad::Model part = block();
        const auto all = rows(between(part), clearance, 3.0);
        REQUIRE(all.size() == 4);
        for (std::size_t i = 0; i < 4; ++i) {
            const double x = i < 2 ? -20 : 20;
            const double y = i % 2 == 0 ? -30 : 30;
            CAPTURE(i);
            CHECK(all[i].kind == Row::Kind::Corner);
            CHECK(all[i].jaw == i / 2);
            CHECK(all[i].type == T::Edge);
            CHECK(all[i].index == edgeAt(part, x, y));
            CHECK(all[i].size == 3.0);
            CHECK_FALSE(all[i].changed);
            std::vector<int> walls{faceOf(part, {x, 0, 0}), faceOf(part, {0, y, 0})};
            std::vector<int> got = all[i].faces;
            std::ranges::sort(walls);
            std::ranges::sort(got);
            CHECK(got == walls);
        }
        CHECK(rows(between(part), clearance, 0.0).empty());
    }
    SECTION("one row for a corner on two floors, and one for each round") {
        // Its lower 3 mm are narrower at one end only; rounds of 1 mm at the other.
        cad::Model part = cad::subtracted(block(), cad::boxSolid({-21, 25, -7}, {42, 6, 4}));
        for (const double x : {-1.0, 1.0}) {
            const cad::Model square = cad::boxSolid({x > 0 ? 19.0 : -21.0, -31, -7}, {2, 2, 18});
            part = cad::subtracted(
                part, cad::subtracted(
                          square, cad::cylinderSolid({x * 19, -29, -7}, Vec3::UnitZ(), 1.0, 18)));
        }
        const auto all = rows(between(part), clearance, 6.0);
        REQUIRE(all.size() == 6);
        for (std::size_t j = 0; j < 2; ++j) {
            CHECK(all[3 * j].type == T::Face);
            CHECK(cad::subShapeGeometry(part, T::Face, all[3 * j].index).radius == Approx(1.0));
            CHECK(all[3 * j].faces.size() == 2);
            const double x = j == 0 ? -20 : 20;
            CHECK(all[3 * j + 1].index == edgeAt(part, x, 25));
            CHECK(all[3 * j + 2].index == edgeAt(part, x, 30));
        }
        // A round the cutter goes into needs none.
        CHECK(rows(between(part), clearance, 1.0).size() == 4);
    }
    SECTION("not a wide round that ends at a corner") {
        // A round boss of 20 mm radius cut flat at one end: sharp where the two meet.
        const cad::Model part =
            cad::subtracted(cad::cylinderSolid({0, 0, -6}, Vec3::UnitZ(), 20, 16),
                            cad::boxSolid({-30, 15, -7}, {60, 20, 18}));
        SoftJawBlanks in = between(part);
        const auto all = ofKind(rows(in, clearance, 3.0), Row::Kind::Corner);
        REQUIRE(all.size() == 2);
        const auto plain = cut(in, clearance, 3.0);
        for (const Row& r : all) {
            CHECK(r.type == T::Edge);
            in.reliefs = {{r.type, r.index, 0.0, 0}};
            CHECK(cut(in, clearance, 3.0)[*r.jaw].info().volume >
                  plain[*r.jaw].info().volume + 0.1);
        }
    }
    SECTION("overhangs") {
        const cad::Model part = notched();
        const int face = faceOf(part, Vec3(5, 8, 0));
        SoftJawBlanks in = between(part);
        const auto spot = [&] {
            return ofKind(rows(in, clearance, 3.0), Row::Kind::Overhang);
        };
        REQUIRE(spot().size() == 1);
        CHECK(spot()[0].jaw == 0U);
        CHECK(spot()[0].faces == std::vector<int>{face});
        CHECK(spot()[0].canKeep);
        CHECK_FALSE(spot()[0].solid);
        in.solidStops = {face};
        CHECK(spot()[0].solid);
        // A stop it refuses does not keep the list from showing.
        in.solidStops.clear();
        in.stops = {face};
        CHECK_THROWS(cut(in, clearance, 3.0));
        CHECK(spot()[0].canKeep);
        in.solidStops = {face};
        CHECK(spot()[0].solid);
        in.stops.clear();
        in.solidStops.clear();
        in.bothMove = true;
        CHECK_FALSE(spot()[0].canKeep);
        in.bothMove = false;
        in.fixed = 1;
        CHECK_FALSE(spot()[0].canKeep);
    }
}

TEST_CASE("a corner of the soft jaws has its own relief", "[document][softjaws][reliefs]") {
    const double clearance = GENERATE(0.0, 0.0254, 0.2);
    const double relief = GENERATE(0.0, 3.0);
    CAPTURE(clearance, relief);
    const cad::Model part = block(15);
    SoftJawBlanks in = between(part);
    const auto plain = cut(in, clearance, relief);
    const Vec2 corner(20, -30);
    const int edge = edgeAt(part, 20, -30);

    // The size they all have: the same jaws.
    in.reliefs = {{T::Edge, edge, relief, 0}};
    auto jaws = cut(in, clearance, relief);
    CHECK(differs(jaws[1], plain[1], {0, 0}, 60) < 1e-3);

    for (const double size : {0.0, 1.0, 5.0}) {
        CAPTURE(size);
        in.reliefs = {{T::Edge, edge, size, 0}};
        jaws = cut(in, clearance, relief);
        // Only there, and as all of them would be at that size.
        CHECK(jaws[0].info().volume == Approx(plain[0].info().volume).epsilon(1e-9));
        CHECK(differs(jaws[1], plain[1], {20, 30}, 8) < 1e-3);
        const auto all = cut(between(part), clearance, size);
        CHECK(differs(jaws[1], all[1], corner, 8) < 0.01);
        CHECK(overlap(jaws[1], part) < 1e-3);
        const auto listed = ofKind(rows(in, clearance, relief), Row::Kind::Corner);
        const auto row = std::ranges::find(listed, edge, &Row::index);
        if (relief > 0.0 || size > 0.0) {
            REQUIRE(row != listed.end());
            CHECK(row->size == size);
            CHECK(row->changed);
        }
        CHECK(listed.size() == (relief > 0.0 ? 4U : size > 0.0 ? 1U : 0U));
    }
}

TEST_CASE("a relief where a stop's wall ends beside a cleared one has the corner of the two",
          "[document][softjaws][reliefs]") {
    // The stop has no clearance, the line the jaw is cleared along behind the short wall has.
    const double clearance = GENERATE(0.0254, 0.05, 0.2);
    CAPTURE(clearance);
    const cad::Model part = notched();
    const int stop = faceOf(part, Vec3(-11, 7, 0));
    const int behind = faceOf(part, Vec3(5, 8, 0));
    const int corner = edgeAt(part, -12, 9);
    SoftJawBlanks in = between(part);
    in.stops = {stop};
    const auto found = [&] {
        const auto all = ofKind(rows(in, clearance, 3.0), Row::Kind::Corner);
        for (const Row& r : all) {
            CHECK(r.index > 0);
            CHECK(r.faces.size() == 2);
        }
        const auto it = std::ranges::find(all, corner, &Row::index);
        REQUIRE(it != all.end());
        return *it;
    };
    std::vector<int> walls = found().faces;
    std::ranges::sort(walls);
    CHECK(walls == std::vector<int>{std::min(stop, behind), std::max(stop, behind)});
    CHECK(found().jaw == 0U);
    CHECK(found().size == 3.0);
    // The step is only as high as the clearance: into both walls next to nothing is cut there.
    const double plain = cut(in, clearance, 3.0)[0].info().volume;
    for (const double size : {0.0, 2.0, 5.0}) {
        CAPTURE(size);
        in.reliefs = {{T::Edge, corner, size, 0}};
        CHECK(found().changed);
        CHECK(found().size == size);
        const double own = cut(in, clearance, 3.0)[0].info().volume;
        CHECK(own == Approx(plain).margin(1.0));
        CHECK((size > 0.0 || own > plain));
    }
    // Into the one that is cleared it goes into the jaw, more with a larger cutter.
    double last = plain;
    for (const double size : {3.0, 5.0}) {
        CAPTURE(size);
        in.reliefs = {{T::Edge, corner, size, behind}};
        CHECK(found().into == behind);
        const double own = cut(in, clearance, 3.0)[0].info().volume;
        CHECK(own < last - 1.0);
        last = own;
    }
    in.reliefs = {{T::Edge, corner, 3.0, stop}};
    CHECK(found().into == stop);
    CHECK(cut(in, clearance, 3.0)[0].info().volume <= plain + 1.0);
}

TEST_CASE("a corner of the soft jaws is relieved into one wall", "[document][softjaws][reliefs]") {
    const double clearance = GENERATE(0.0, 0.0254, 0.2);
    const double slant = GENERATE(0.0, 15.0, -15.0);
    const bool intoEnd = GENERATE(false, true);
    const bool stop = GENERATE(false, true);
    CAPTURE(clearance, slant, intoEnd, stop);
    const cad::Model part = block(slant);
    // Both jaws come off the end that goes up towards -X only at +X.
    const double x = slant > 0.0 ? 20.0 : -20.0;
    const std::size_t j = x < 0.0 ? 0 : 1;
    const Vec2 corner(x, x < 0.0 ? 30.0 + slant : 30.0);
    if (slant < 0.0) {
        return; // that end leans back at -X: the jaw is cleared there, below
    }
    const int side = faceOf(part, {x, 0, 0});
    const int end = faceOf(part, Vec3(slant, 40, 0));
    SoftJawBlanks in = between(part);
    in.fixed = j;
    if (stop) {
        in.stops = {end};
    }
    const double size = 5.0;
    in.reliefs = {{T::Edge, edgeAt(part, corner.x(), corner.y()), size, intoEnd ? end : side}};
    const cad::Model jaw = cut(in, clearance, 0.0)[j];
    const cad::Model sharp = [&] {
        SoftJawBlanks without = in;
        without.reliefs.clear();
        return cut(without, clearance, 0.0)[j];
    }();
    // Nothing of the jaw is in the part, to 2 um.
    CHECK(geom2d::totalArea(geom2d::intersect(level(jaw), geom2d::offset(level(part), -0.002))) <
          1e-9);
    CHECK(sharp.info().volume - jaw.info().volume > 5.0);
    const geom2d::Regions now = level(jaw);
    const geom2d::Regions was = level(sharp);
    const Vec2 alongEnd = Vec2(-40, slant).normalized() * (x < 0.0 ? -1.0 : 1.0);
    const Vec2 kept = intoEnd ? Vec2(0, -1) : alongEnd;
    const Vec2 taken = intoEnd ? alongEnd : Vec2(0, -1);
    const Vec2 outEnd = Vec2(slant, 40).normalized();
    const Vec2 out = intoEnd ? Vec2(x / 20, 0) : outEnd;
    const Vec2 outTaken = intoEnd ? outEnd : Vec2(x / 20, 0);
    // All of the other wall is left, up to the corner; the one is cut from the corner on.
    for (const double s : {0.05, 0.5, 1.0, 2.0, 4.0, 8.0}) {
        CAPTURE(s);
        const Vec2 on = corner + s * kept + (2.0 * clearance + 0.01) * out;
        CHECK(solidAt(was, on));
        CHECK(solidAt(now, on));
    }
    CHECK(solidAt(was, corner + 1.0 * taken + (2.0 * clearance + 0.01) * outTaken));
    CHECK_FALSE(solidAt(now, corner + 1.0 * taken + 0.5 * outTaken));
    // The cutter's edge gets level with the part's corner: a disc against the wall that is left.
    // A stop's wall is where the jaw has come in by the clearance.
    const double off = stop && !intoEnd ? clearance * std::abs(outEnd.x()) : clearance;
    const Vec2 centre = corner + (off - size / 2.0) * out;
    int inside = 0;
    for (int k = 0; k < 360; ++k) {
        const double a = k * 3.14159265358979 / 180.0;
        inside += solidAt(now, centre + (size / 2.0 - 0.02) * Vec2(std::cos(a), std::sin(a)));
    }
    CHECK(inside == 0);
    CHECK(isAt(now, corner + off * out, 0.02));
}

TEST_CASE("a relief at a wall behind an overhang goes into the wall that is there",
          "[document][softjaws][reliefs]") {
    // The jaw is cleared behind the notch's short wall, so the corner's other wall is that cut.
    const double clearance = GENERATE(0.0, 0.0254);
    CAPTURE(clearance);
    const cad::Model part = notched();
    const int face = faceOf(part, Vec3(5, 8, 0));
    const auto corners = ofKind(rows(between(part), clearance, 3.0), Row::Kind::Corner);
    const auto at = std::ranges::find_if(corners, [&](const Row& r) {
        return r.jaw == 0U && std::ranges::find(r.faces, face) != r.faces.end();
    });
    REQUIRE(at != corners.end());
    REQUIRE(at->faces.size() == 2);
    const int other = at->faces[0] == face ? at->faces[1] : at->faces[0];
    SoftJawBlanks in = between(part);
    const auto volume = [&](int into, bool solid) {
        in.reliefs = {{at->type, at->index, 3.0, into}};
        in.solidStops = solid ? std::vector<int>{face} : std::vector<int>{};
        const auto jaws = cut(in, clearance, 0.0);
        CHECK(overlap(jaws[0], part) < 0.05);
        return jaws[0].info().volume;
    };
    for (const bool solid : {false, true}) {
        CAPTURE(solid);
        const double both = volume(0, solid);
        CHECK(std::abs(volume(other, solid) - both) > 0.1);
        CHECK(std::abs(volume(face, solid) - both) > 0.1);
    }
}

TEST_CASE("a soft jaw stays solid at a face that is no stop", "[document][softjaws][reliefs]") {
    const double clearance = GENERATE(0.0, 0.0254, 0.2);
    const double relief = GENERATE(0.0, 3.3);
    CAPTURE(clearance, relief);
    const cad::Model part = notched();
    SoftJawBlanks in = between(part);
    const auto plain = cut(in, clearance, relief);
    in.solidStops = {faceOf(part, Vec3(5, 8, 0))};
    const auto jaws = cut(in, clearance, relief);
    CHECK(jaws[0].info().volume > plain[0].info().volume + 20.0);
    CHECK(jaws[1].info().volume == Approx(plain[1].info().volume));
    for (const double by : {0.0, 0.5, 1.0}) {
        Transform3 at = Transform3::Identity();
        at.translation() = Vec3(-by * clearance, 0, 0);
        CHECK(overlap(jaws[0], cad::transformed(part, at)) <
              overlap(plain[0], cad::transformed(part, at)) + 0.02);
        at.translation().z() = 3.0;
        CHECK(overlap(jaws[0], cad::transformed(part, at)) <
              overlap(plain[0], cad::transformed(part, at)) + 0.02);
    }
    // The clearance is there, as at any other wall.
    if (clearance > 0.0) {
        Transform3 at = Transform3::Identity();
        const Vec2 in2 = Vec2(5, 8).normalized() * (0.9 * clearance);
        at.translation() = Vec3(in2.x(), 0, 0);
        CHECK(overlap(jaws[0], cad::transformed(part, at)) <
              overlap(plain[0], cad::transformed(part, at)) + 0.02);
    }
    in.bothMove = true;
    CHECK_THROWS_MATCHES(cut(in, clearance, relief), Error,
                         MessageMatches(ContainsSubstring("both jaws of this vise move")));
}

TEST_CASE("a changed relief that takes a wall is refused or said",
          "[document][softjaws][reliefs]") {
    const cad::Model part = notched();
    const int face = faceOf(part, Vec3(5, 8, 0));
    SoftJawBlanks in = between(part);
    in.stops = in.solidStops = {face};
    const auto corners = ofKind(rows(in, 0.0254, 1.0), Row::Kind::Corner);
    const auto at = std::ranges::find_if(
        corners, [&](const Row& r) { return std::ranges::find(r.faces, face) != r.faces.end(); });
    REQUIRE(at != corners.end());
    CHECK_NOTHROW(cut(in, 0.0254, 1.0));
    const int other = at->faces[0] == face ? at->faces[1] : at->faces[0];
    in.reliefs = {{at->type, at->index, 25.0, 0}};
    try {
        (void)cut(in, 0.0254, 1.0);
        FAIL("nothing is left of the wall");
    } catch (const SoftJawStopError& e) {
        CHECK(e.face() == face);
        CHECK_THAT(e.what(),
                   ContainsSubstring("Face " + std::to_string(face) + " cannot be a stop"));
        CHECK_THAT(e.what(), ContainsSubstring("corner relief at Face"));
        CHECK_THAT(e.what(), ContainsSubstring("Face " + std::to_string(other)));
    }
    // Never into both walls when one is asked for.
    const cad::Model plate = block();
    SoftJawBlanks one = between(plate);
    one.reliefs = {{T::Edge, edgeAt(plate, 20, 30), 3.0, faceOf(plate, Vec3::UnitZ())}};
    CHECK_THROWS_MATCHES(cut(one, 0.0, 0.0), Error, MessageMatches(ContainsSubstring("only")));
    one.reliefs.clear();
    one.solidStops = {faceOf(plate, Vec3::UnitZ())};
    CHECK_THROWS_MATCHES(cut(one, 0.0, 0.0), Error,
                         MessageMatches(ContainsSubstring("not upright")));

    // Corner relief too big for the pocket: only the corners that use it need it to fit.
    one.solidStops.clear();
    CHECK_THROWS_MATCHES(cut(one, 0.0, 70.0), Error,
                         MessageMatches(ContainsSubstring("cannot be relieved")));
    const Relief top{T::Edge, edgeAt(plate, 20, 30), 0.0, 0};
    const Relief bottom{T::Edge, edgeAt(plate, 20, -30), 0.0, 0};
    const Relief topLeft{T::Edge, edgeAt(plate, -20, 30), 0.0, 0};
    const Relief bottomLeft{T::Edge, edgeAt(plate, -20, -30), 0.0, 0};
    one.reliefs = {top, bottom, topLeft, bottomLeft};
    const auto sharp = cut(one, 0.0, 70.0);
    const auto plain = cut(between(plate), 0.0, 0.0);
    for (const std::size_t j : {0U, 1U}) {
        CHECK(sharp[j].info().volume == Approx(plain[j].info().volume).margin(0.01));
    }
    CHECK(ofKind(rows(one, 0.0, 70.0), Row::Kind::Corner).size() == 4);
    one.reliefs.pop_back();
    CHECK_THROWS_MATCHES(cut(one, 0.0, 70.0), Error,
                         MessageMatches(ContainsSubstring("cannot be relieved")));

    // An edge that lies down is no corner; at 0 it is not in the way.
    in.stops.clear();
    in.solidStops.clear();
    int lying = 1;
    while (std::abs(cad::subShapeGeometry(part, T::Edge, lying).direction.z()) > 0.5) {
        ++lying;
    }
    in.reliefs = {{T::Edge, lying, 2.0, 0}};
    CHECK_THROWS_MATCHES(cut(in, 0.0, 1.0), Error,
                         MessageMatches(ContainsSubstring("not at an upright corner")));
    in.reliefs[0].size = 0.0;
    CHECK_NOTHROW(cut(in, 0.0, 1.0));

    // Nothing left to hold the part by: cut, and said.
    const cad::Model bar = cad::boxSolid({-20, -6, -6}, {40, 12, 16});
    SoftJawBlanks narrow = between(bar);
    std::vector<std::string> warnings;
    (void)cut(narrow, 0.0, 0.0, &warnings);
    CHECK(warnings.empty());
    narrow.reliefs = {{T::Edge, edgeAt(bar, 20, 6), 11.0, 0},
                      {T::Edge, edgeAt(bar, 20, -6), 11.0, 0}};
    (void)cut(narrow, 0.0, 0.0, &warnings);
    REQUIRE(warnings.size() == 1);
    // As before where nothing is changed.
    SoftJawBlanks same = between(bar);
    CHECK_THROWS_MATCHES(cut(same, 0.0, 11.0), Error,
                         MessageMatches(ContainsSubstring("no upright side of the part to hold")));
    CHECK_THAT(warnings[0], ContainsSubstring("'Other jaw'"));
}

TEST_CASE("the reliefs of a setup's soft jaws by commands and in the project",
          "[document][softjaws][reliefs][commands]") {
    Document doc;
    const Uuid part = ::ocam::test::edit(doc).addImportedModel(
        ::ocam::test::imported("Part", cad::boxSolid({0, 0, 0}, {60, 40, 25})));
    const Uuid setupId = ::ocam::test::edit(doc).addSetup(part);
    const WorkholdingPackage vise = ::ocam::test::softJawVise();
    CancelToken cancel;
    NullProgress progress;
    doc.useWorkholding(vise, importWorkholdingBodies(vise, cancel, progress), setupId);
    ::ocam::test::edit(doc).modify("Vise", [&](Project& p) {
        p.findSetup(setupId)->workholding->rotation = 90;
        p.findSetup(setupId)->workholding->softJaws->relief = 3.0;
    });
    const std::string setup = setupId.toString();
    const auto holds = [&]() -> const Setup& {
        return *doc.project().findSetup(setupId);
    };
    const auto run = [&](Json args) {
        args["setup"] = setup;
        return commands::run(doc, "setup.workholding", args).at("soft_jaws");
    };
    const auto id = [&](T type, int index) {
        return geometryId(doc.project(), *doc.project().findModel(part),
                          type == T::Edge ? GeometryKind::Edge : GeometryKind::Face, index);
    };
    commands::run(doc, "setup.generate_soft_jaws", {{"setup", setup}});
    const std::vector<Row> all = softJawReliefs(doc, holds(), cancel);
    REQUIRE(all.size() == 4);
    const std::string corner = id(T::Edge, all[0].index);
    const std::string wall = id(T::Face, all[0].faces[0]);

    const Json got = run({{"reliefs", Json::array({{{"corner", corner}, {"size", 0.0}}})}});
    CHECK(got.at("reliefs").size() == 1);
    CHECK(got.at("reliefs")[0].at("id") == corner);
    CHECK(got.at("out_of_date") == true);
    commands::run(doc, "setup.generate_soft_jaws", {{"setup", setup}});
    CHECK_FALSE(softJawsOutOfDate(doc, holds()));
    std::vector<Row> now = softJawReliefs(doc, holds(), cancel);
    REQUIRE(now.size() == 4);
    CHECK(now[0].size == 0.0);
    CHECK(now[0].changed);
    CHECK(std::vector<Row>(now.begin() + 1, now.end()) ==
          std::vector<Row>(all.begin() + 1, all.end()));
    run({{"reliefs", Json::array({{{"corner", corner}, {"size", 4.0}, {"into", wall}}})}});
    CHECK(softJawsOutOfDate(doc, holds()));
    commands::run(doc, "setup.generate_soft_jaws", {{"setup", setup}});
    run({{"fields", {{"soft_jaws", {{"clearance", 0.05}}}}}}); // other fields leave them
    now = softJawReliefs(doc, holds(), cancel);
    CHECK(now[0].into == all[0].faces[0]);
    run({{"keep_solid", {wall}}});
    CHECK(holds().workholding->softJaws->solid.size() == 1);
    // There is no overhang: listed all the same, to be taken off.
    CHECK(ofKind(softJawReliefs(doc, holds(), cancel), Row::Kind::Overhang).size() == 1);
    // What no jaws can be cut with is still listed.
    {
        Setup none = holds();
        none.workholding->softJaws->reliefs[0].size = 500.0;
        const std::vector<Row> left = softJawReliefs(doc, none, cancel);
        REQUIRE(left.size() == 2);
        CHECK(left[0].size == 500.0);
        CHECK_FALSE(left[0].jaw.has_value());
    }
    commands::run(doc, "setup.generate_soft_jaws", {{"setup", setup}});

    const auto file = std::filesystem::temp_directory_path() /
                      ("ocam_reliefs_" + Uuid::generate().toString() + ".ocam");
    doc.save(file);
    const Document again = Document::open(file);
    std::filesystem::remove(file);
    CHECK(again.project() == doc.project());
    CHECK_FALSE(softJawsOutOfDate(again, *again.project().findSetup(setupId)));

    const auto refused = [&](const Json& relief, const char* why) {
        CHECK_THROWS_MATCHES(run({{"reliefs", Json::array({relief})}}), Error,
                             MessageMatches(ContainsSubstring(why)));
    };
    refused({{"corner", corner}}, "its size");
    refused({{"corner", corner}, {"size", -1.0}}, "0 or more");
    refused({{"corner", corner}, {"size", 1.0}, {"depth", 1.0}}, "corner, size and into");
    int away = 1;
    while (std::ranges::find(all[0].faces, away) != all[0].faces.end()) {
        ++away;
    }
    refused({{"corner", corner}, {"size", 1.0}, {"into", id(T::Face, away)}}, "meet at the corner");

    // An edge and a face have the same number.
    for (const Row& r : ofKind(all, Row::Kind::Corner)) {
        for (const int face : r.faces) {
            CHECK_NOTHROW(run({{"reliefs", Json::array({{{"corner", id(T::Edge, r.index)},
                                                         {"size", 4.0},
                                                         {"into", id(T::Face, face)}}})}}));
        }
    }
    // Without a part everything set is missing.
    {
        Setup none = holds();
        none.modelId.reset();
        now = softJawReliefs(doc, none, cancel);
        CHECK(now.size() == 2);
        CHECK(std::ranges::all_of(now, &Row::missing));
    }

    // The edge goes with the part: it is kept and shown, and generating asks for it.
    ::ocam::test::edit(doc).replaceModel(
        part,
        ::ocam::test::imported("New", cad::cylinderSolid({30, 20, 0}, Vec3::UnitZ(), 20, 25)));
    now = softJawReliefs(doc, holds(), cancel);
    CHECK(std::ranges::count(now, true, &Row::missing) == 2);
    CHECK_THROWS_MATCHES(
        commands::run(doc, "setup.generate_soft_jaws", Json{{"setup", setup}}), Error,
        MessageMatches(ContainsSubstring("no longer on the part: remove it from Reliefs")));
    run({{"reliefs", Json::array()}, {"keep_solid", Json::array()}});
    CHECK(holds().workholding->softJaws->reliefs.empty());
    CHECK_NOTHROW(commands::run(doc, "setup.generate_soft_jaws", {{"setup", setup}}));
}

TEST_CASE("a project with soft jaw reliefs and a face kept solid opens again with the same values",
          "[document][softjaws][reliefs]") {
    Document doc;
    const Uuid part = ::ocam::test::edit(doc).addImportedModel(
        ::ocam::test::imported("Part", cad::boxSolid({0, 0, 0}, {60, 40, 25})));
    const Uuid setupId = ::ocam::test::edit(doc).addSetup(part);
    const WorkholdingPackage vise = ::ocam::test::softJawVise();
    CancelToken cancel;
    NullProgress progress;
    doc.useWorkholding(vise, importWorkholdingBodies(vise, cancel, progress), setupId);
    ::ocam::test::edit(doc).modify("Vise", [&](Project& p) {
        p.findSetup(setupId)->workholding->rotation = 90;
        p.findSetup(setupId)->workholding->softJaws->relief = 3.0;
    });
    const std::vector<Row> corners =
        ofKind(softJawReliefs(doc, *doc.project().findSetup(setupId), cancel), Row::Kind::Corner);
    REQUIRE(corners.size() == 4);
    const int wall = corners[1].faces.at(0);
    const auto ref = [&](T type, int index) {
        return ShapeRef{part, type, index, cad::signatureOf(*doc.model(part), type, index)};
    };
    // Set as the window does. The jaws are generated with them and keep what they were cut with.
    ::ocam::test::edit(doc).modify("Reliefs", [&](Project& p) {
        SoftJaws& set = *p.findSetup(setupId)->workholding->softJaws;
        set.reliefs = {{ref(T::Edge, corners[0].index), 0.0, {}},
                       {ref(T::Edge, corners[1].index), 4.0, ref(T::Face, wall)},
                       {ref(T::Edge, corners[2].index), 5.0, {}}};
        set.solid = {ref(T::Face, wall)};
    });
    ::ocam::test::edit(doc).generateSoftJaws(setupId);

    const auto check = [&](const Project& project) {
        const SoftJaws& set = *project.findSetup(setupId)->workholding->softJaws;
        REQUIRE(set.reliefs.size() == 3);
        CHECK(set.reliefs[0].size == 0.0);
        CHECK_FALSE(set.reliefs[0].into.has_value());
        CHECK(set.reliefs[1].size == 4.0);
        REQUIRE(set.reliefs[1].into.has_value());
        CHECK(set.reliefs[1].into->index == wall);
        CHECK(set.reliefs[2].size == 5.0);
        CHECK_FALSE(set.reliefs[2].into.has_value());
        REQUIRE(set.solid.size() == 1);
        CHECK(set.solid[0].index == wall);
        REQUIRE(set.model.has_value());
        const SoftJawsSpec& made = *project.findModel(*set.model)->softJaws;
        CHECK(made.reliefs.size() == 3);
        CHECK(made.solidStops == std::vector<int>{wall});
        CHECK(project == doc.project());
    };
    check(doc.project());
    const auto file = std::filesystem::temp_directory_path() /
                      ("ocam_reopen_" + Uuid::generate().toString() + ".ocam");
    doc.save(file);
    std::optional<Document> again;
    CHECK_NOTHROW(again.emplace(Document::open(file)));
    std::filesystem::remove(file);
    REQUIRE(again.has_value());
    check(again->project());
    // Builds from before format 15 wrote them in format 14.
    Json older = toJson(doc.project());
    older["version"] = 14;
    check(projectFromJson(older, "older"));
}

TEST_CASE("only the fixed jaw can be kept solid, whichever it is",
          "[document][softjaws][reliefs]") {
    // A slanted slot in each side.
    cad::Model shape = cad::boxSolid({0, 0, 0}, {60, 40, 25});
    const std::vector<std::vector<Vec3>> slots{
        {{25, 45, -1}, {35, 45, -1}, {45, 30, -1}, {35, 30, -1}},
        {{65, 15, -1}, {65, 25, -1}, {50, 35, -1}, {50, 25, -1}},
        {{35, -5, -1}, {25, -5, -1}, {15, 10, -1}, {25, 10, -1}},
        {{-5, 25, -1}, {-5, 15, -1}, {10, 5, -1}, {10, 15, -1}}};
    for (const std::vector<Vec3>& slot : slots) {
        shape = cad::subtracted(shape, cad::prismSolid(slot, {0, 0, 27}));
    }
    const std::size_t fixed = GENERATE(0U, 1U);
    WorkholdingPackage vise = ::ocam::test::softJawVise();
    StockHolding& jaws = vise.workholding.holdings.front();
    if (fixed == 1) {
        std::swap(jaws.faceA, jaws.faceB);
    }
    REQUIRE(fixedSoftJaw(vise.workholding, jaws) == static_cast<int>(fixed));
    Document doc;
    const Uuid part =
        ::ocam::test::edit(doc).addImportedModel(::ocam::test::imported("Part", shape));
    const Uuid setupId = ::ocam::test::edit(doc).addSetup(part);
    CancelToken cancel;
    NullProgress progress;
    doc.useWorkholding(vise, importWorkholdingBodies(vise, cancel, progress), setupId);
    const auto spots =
        ofKind(softJawReliefs(doc, *doc.project().findSetup(setupId), cancel), Row::Kind::Overhang);
    for (const std::size_t j : {0U, 1U}) {
        REQUIRE(std::ranges::count(spots, std::optional(j), &Row::jaw) > 0);
    }
    for (const Row& r : spots) {
        CHECK(r.canKeep == (r.jaw == fixed));
    }
}
