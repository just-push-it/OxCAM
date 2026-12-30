// SPDX-FileCopyrightText: OxCAM contributors
// SPDX-License-Identifier: GPL-3.0-or-later
//
// The reliefs of soft jaws one by one: listed, changed, sharp, into one wall, and spots kept solid
// (DL-0145, #578).

#include "DocumentProbe.hpp"
#include "SoftJawVise.hpp"

#include <ocam/cad/Features.hpp>
#include <ocam/cad/Model.hpp>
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
#include <fmt/format.h>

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

/// The block with its corner at +X, +Y taken out: that jaw has a point at 10, 10.
cad::Model stepped() {
    return cad::subtracted(block(), cad::boxSolid({10, 10, -7}, {11, 21, 18}));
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

TEST_CASE("a point of the soft jaws is cut off straight", "[document][softjaws][reliefs]") {
    const double clearance = GENERATE(0.0, 0.0254, 0.2);
    const double relief = GENERATE(0.0, 2.0);
    CAPTURE(clearance, relief);
    SECTION("where two flat walls meet") {
        const cad::Model part = stepped();
        const int edge = edgeAt(part, 10, 10);
        SoftJawBlanks in = between(part);
        const auto plain = cut(in, clearance, relief);
        // Not listed until it is added.
        const auto before = rows(in, clearance, relief);
        CHECK(std::ranges::find(before, edge, &Row::index) == before.end());
        for (const double size : {0.0, 0.5, 3.0}) {
            CAPTURE(size);
            in.reliefs = {{T::Edge, edge, size, 0}};
            std::vector<std::string> warnings;
            const auto jaws = cut(in, clearance, relief, &warnings);
            CHECK(warnings.empty());
            CHECK(jaws[0].info().volume == Approx(plain[0].info().volume).epsilon(1e-9));
            CHECK(plain[1].info().volume - jaws[1].info().volume ==
                  Approx(0.5 * size * size * 6.0).margin(0.02));
            CHECK(overlap(jaws[1], part) < 1e-3);
            // Straight from the one wall to the other.
            const Vec2 tip(10 + clearance, 10 + clearance);
            for (const double t : {0.1, 0.5, 0.9}) {
                const Vec2 on = tip + size * Vec2(t, 1.0 - t);
                CHECK(solidAt(level(jaws[1]), on + Vec2(0.01, 0.01)));
                CHECK((size == 0.0 || !solidAt(level(jaws[1]), on - Vec2(0.01, 0.01))));
            }
            const auto all = rows(in, clearance, relief);
            REQUIRE(all.size() == before.size() + 1);
            CHECK(std::equal(before.begin(), before.end(), all.begin()));
            CHECK(all.back().index == edge);
            CHECK(all.back().point);
            CHECK(all.back().size == size);
            CHECK(all.back().faces.size() == 2);
            CHECK((size == 0.0 || all.back().jaw == 1U));
        }
        in.reliefs = {{T::Edge, edge, 3.0, faceOf(part, {1, 0, 0})}};
        CHECK_THROWS_MATCHES(cut(in, clearance, relief), Error,
                             MessageMatches(ContainsSubstring("the jaw has a point there")));
    }
    SECTION("where a flat wall meets a round one") {
        // An arm 20 mm wide into a round end of 15 mm radius.
        const double y = 15 - std::sqrt(15.0 * 15 - 100);
        const double bulge = std::tan(0.25 * (3.14159265358979 - std::asin(10.0 / 15.0)));
        const cad::Model part = cad::regionSolid({geom2d::Polyline({{{-10, -30}, 0.0},
                                                                    {{10, -30}, 0.0},
                                                                    {{10, y}, bulge},
                                                                    {{0, 30}, bulge},
                                                                    {{-10, y}, 0.0}},
                                                                   true),
                                                  {}},
                                                 -6, 10);
        SoftJawBlanks in = between(part);
        const auto plain = cut(in, clearance, relief);
        in.reliefs = {{T::Edge, edgeAt(part, 10, y), 2.0, 0},
                      {T::Edge, edgeAt(part, -10, y), 2.0, 0}};
        const auto jaws = cut(in, clearance, relief);
        // Along the straight wall, and to the round one.
        const double r = 15 + clearance;
        const double x = 10 + clearance;
        const Vec2 tip(x, 15 - std::sqrt(r * r - x * x));
        const Vec2 a = tip - Vec2(0, 2);
        const double turn = 2.0 * std::asin(1.0 / r);
        const Vec2 from = tip - Vec2(0, 15);
        const Vec2 b = Vec2(0, 15) + Vec2(from.x() * std::cos(turn) - from.y() * std::sin(turn),
                                          from.x() * std::sin(turn) + from.y() * std::cos(turn));
        const Vec2 way = (b - a).normalized();
        const Vec2 into(way.y(), -way.x());
        for (const double side : {-1.0, 1.0}) {
            const auto now = level(jaws[side < 0.0 ? 0 : 1]);
            const auto was = level(plain[side < 0.0 ? 0 : 1]);
            for (const double t : {0.05, 0.5, 0.95}) {
                CAPTURE(side, t);
                const Vec2 in2 = a + t * (b - a) + 0.02 * into;
                const Vec2 off = a + t * (b - a) - 0.02 * into;
                CHECK(solidAt(now, {side * in2.x(), in2.y()}));
                CHECK_FALSE(solidAt(now, {side * off.x(), off.y()}));
                CHECK((t != 0.5 || solidAt(was, {side * off.x(), off.y()})));
            }
        }
    }
    SECTION("not where the jaws have none") {
        SoftJawBlanks in = between(stepped());
        in.flat = true;
        in.reliefs = {{T::Edge, edgeAt(in.part, 10, 10), 3.0, 0}};
        std::vector<std::string> warnings;
        (void)cut(in, clearance, relief, &warnings);
        REQUIRE(warnings.size() == 1);
        CHECK_THAT(warnings[0], ContainsSubstring("they have no point there"));
    }
    SECTION("not above the jaws") {
        // A corner taken out from 2 mm above the jaw tops on.
        SoftJawBlanks in =
            between(cad::subtracted(block(), cad::boxSolid({10, 10, 2}, {11, 21, 18})));
        const auto plain = cut(in, clearance, relief);
        in.reliefs = {{T::Edge, edgeAt(in.part, 10, 10), 3.0, 0}};
        std::vector<std::string> warnings;
        const auto jaws = cut(in, clearance, relief, &warnings);
        REQUIRE(warnings.size() == 1);
        CHECK(warnings[0] == fmt::format("the corner relief at Edge {} is not in the jaws: it is "
                                         "above them",
                                         in.reliefs[0].index));
        CHECK(jaws[1].info().volume == Approx(plain[1].info().volume).epsilon(1e-12));
        in.reliefs[0].size = 0.0;
        warnings.clear();
        (void)cut(in, clearance, relief, &warnings);
        CHECK(warnings.empty());
    }
}

TEST_CASE("a wall of the soft jaws is cut deeper", "[document][softjaws][reliefs]") {
    const double clearance = GENERATE(0.0, 0.0254, 0.2);
    const double relief = GENERATE(0.0, 2.0);
    CAPTURE(clearance, relief);
    const double r = 0.5 * relief;
    /// What the cutter leaves in one of the two corners.
    const auto left = [&](double depth, double radius) {
        if (depth >= radius) {
            return radius * radius * (1.0 - 3.14159265358979 / 4.0);
        }
        const double wide = std::sqrt(depth * (2.0 * radius - depth));
        const double a = std::acos(1.0 - depth / radius);
        return depth * wide - (0.5 * radius * radius * a - 0.5 * (radius - depth) * wide);
    };
    SECTION("from one place to another") {
        const cad::Model part = block();
        const int face = faceOf(part, {1, 0, 0});
        SoftJawBlanks in = between(part);
        const auto plain = cut(in, clearance, relief);
        const bool other = GENERATE(false, true);
        for (const double depth : {0.3, 1.0, 2.5}) {
            CAPTURE(other, depth);
            in.walls = {{face, depth, 5.0, 25.0, Vec2(0, other ? 30 : -30)}};
            const auto jaws = cut(in, clearance, relief);
            CHECK(jaws[0].info().volume == Approx(plain[0].info().volume).epsilon(1e-9));
            const double low = other ? 5.0 : -25.0;
            CHECK(plain[1].info().volume - jaws[1].info().volume ==
                  Approx((20.0 * depth - (relief > 0.0 ? 2.0 * left(depth, r) : 0.0)) * 6.0)
                      .margin(0.2));
            const auto now = level(jaws[1]);
            const double wall = 20.0 + clearance;
            CHECK_FALSE(solidAt(now, {wall + depth - 0.01, low + 10}));
            CHECK(solidAt(now, {wall + depth + 0.01, low + 10}));
            // At the wall it opens from From to To, whatever the radius.
            for (const double y : {low, low + 20.0}) {
                const double in2 = y == low ? 1.0 : -1.0;
                CHECK(solidAt(now, {wall + 0.005, y - 0.01 * in2}));
                CHECK_FALSE(solidAt(now, {wall + 0.005, y + 0.1 * in2}));
            }
            const auto all = rows(in, clearance, relief);
            CHECK(all.back().kind == Row::Kind::Wall);
            CHECK(all.back().index == face);
            CHECK(all.back().jaw == 1U);
            CHECK(all.back().size == depth);
            CHECK(all.back().from == 5.0);
            CHECK(all.back().to == 25.0);
            CHECK(all.size() == rows(between(part), clearance, relief).size() + 1);
        }
        // Too short for the cutter: the largest radius that goes in, as deep as set.
        in.walls = {{face, 1.0, 5.0, 6.0, Vec2(0, -30)}};
        const auto now = cut(in, clearance, relief);
        CHECK(plain[1].info().volume - now[1].info().volume ==
              Approx((1.0 - (relief > 0.0 ? 2.0 * left(1.0, 0.5) : 0.0)) * 6.0).epsilon(0.02));
        CHECK_FALSE(solidAt(level(now[1]), {20.0 + clearance + 0.97, -24.5}));

        in.walls = {{face, 1.0, 25.0, 5.0, Vec2(0, -30)}};
        CHECK_THROWS_MATCHES(cut(in, clearance, relief), Error,
                             MessageMatches(ContainsSubstring("To must be more than From")));
        in.walls = {{faceOf(part, {0, 0, 1}), 1.0, 0.0, {}, Vec2(0, 0)}};
        CHECK_THROWS_MATCHES(cut(in, clearance, relief), Error,
                             MessageMatches(ContainsSubstring("not at an upright face")));
        in.walls = {{face, 0.0, 0.0, {}, Vec2(0, 0)}};
        CHECK(cut(in, clearance, relief)[1].info().volume ==
              Approx(plain[1].info().volume).epsilon(1e-9));
    }
    SECTION("all of it") {
        // From a point of the jaw to an inside corner, whose other wall it goes on to.
        const cad::Model part = stepped();
        // The wall at x = 10, from y = 10 to 30.
        int inner = 0;
        for (int f = 1; f <= cad::subShapeCount(part, T::Face); ++f) {
            const auto g = cad::subShapeGeometry(part, T::Face, f);
            if (g.direction.x() > 0.9999 && std::abs(g.point.x() - 10.0) < 1e-6) {
                inner = f;
            }
        }
        REQUIRE(inner > 0);
        SoftJawBlanks in = between(part);
        const auto plain = cut(in, clearance, 0.0);
        in.walls = {{inner, 1.0, 0.0, {}, Vec2(0, 10)}};
        const auto jaws = cut(in, clearance, 0.0);
        CHECK(plain[1].info().volume - jaws[1].info().volume == Approx(20.0 * 6.0).epsilon(2e-3));
        const auto now = level(jaws[1]);
        CHECK_FALSE(solidAt(now, {10 + clearance + 0.5, 30 + clearance - 0.005}));
        CHECK(solidAt(now, {10 + clearance + 0.5, 30 + clearance + 0.005}));
        CHECK_FALSE(solidAt(now, {10 + clearance + 0.5, 10 + clearance + 0.005}));
        // No sliver at the part's corner.
        CHECK_FALSE(solidAt(now, {10 + 0.9 * clearance - 0.001, 30 + clearance - 0.001}));
        CHECK(solidAt(now, {10 + clearance + 1.01, 10 + clearance + 0.01}));
        CHECK_NOTHROW(cut(in, clearance, relief));
    }
    SECTION("round walls") {
        const bool whole = GENERATE(false, true);
        const cad::Model round = cad::cylinderSolid({0, 0, -6}, Vec3::UnitZ(), 20, 16);
        const cad::Model part =
            whole ? round : cad::subtracted(round, cad::boxSolid({15, -30, -7}, {20, 60, 18}));
        int face = 0;
        for (int f = 1; f <= cad::subShapeCount(part, T::Face); ++f) {
            if (cad::subShapeGeometry(part, T::Face, f).kind ==
                cad::SubShapeGeometry::Kind::Cylinder) {
                face = f;
            }
        }
        constexpr double kPi = 3.14159265358979;
        const double half = std::acos(15.0 / 20.0); // of what is cut off
        CAPTURE(whole);
        SoftJawBlanks in = between(part);
        const double length = 20.0 * (whole ? 2.0 * kPi : 2.0 * (kPi - half));
        const Row picked = softJawReliefAt(part, Row::Kind::Wall, T::Face, face, {20, 0, 0});
        CHECK(picked.length == Approx(length).epsilon(1e-5));
        // 10 degrees either side of straight across at -X.
        const Vec2 centroid = cad::signatureOf(part, T::Face, face).centroid.head<2>();
        const Vec2 start = (whole ? Vec2(20, 0) : Vec2(15, 20 * std::sin(half))) - centroid;
        const double middle = whole ? 20.0 * kPi : 20.0 * (kPi - half);
        const double by = 20.0 * kPi / 18.0;
        in.walls = {{face, 1.0, middle - by, middle + by, start}};
        const auto jaws = cut(in, clearance, 0.0);
        const auto plain = cut(between(part), clearance, 0.0);
        const std::size_t j = 0; // half way round from +X
        const double side = -1.0;
        CHECK(jaws[1 - j].info().volume == Approx(plain[1 - j].info().volume).epsilon(1e-8));
        const double was = 20.0 + clearance;
        CHECK(plain[j].info().volume - jaws[j].info().volume ==
              Approx(kPi / 18.0 * ((was + 1) * (was + 1) - was * was) * 6.0).epsilon(3e-3));
        const auto now = level(jaws[j]);
        for (const double angle : {-9.8, 0.0, 9.8}) {
            const Vec2 d(side * std::cos(angle * kPi / 180), std::sin(angle * kPi / 180));
            CHECK_FALSE(solidAt(now, (was + 0.99) * d));
            CHECK(solidAt(now, (was + 1.01) * d));
        }
        // All of it, in both jaws.
        in.walls = {{face, 0.5, 0.0, {}, start}};
        std::vector<std::string> warnings;
        const auto both = cut(in, clearance, relief, &warnings);
        CHECK(both[0].info().volume < plain[0].info().volume - 10.0);
        CHECK(both[1].info().volume < plain[1].info().volume - 10.0);
    }
    SECTION("said when nothing is cut") {
        // Much deeper than the jaw's nose there is round, and too short for the cutter.
        const cad::Model part =
            cad::subtracted(block(), cad::cylinderSolid({20, 0, -7}, Vec3::UnitZ(), 2.0, 20));
        int face = 0;
        for (int f = 1; f <= cad::subShapeCount(part, T::Face); ++f) {
            if (cad::subShapeGeometry(part, T::Face, f).kind ==
                cad::SubShapeGeometry::Kind::Cylinder) {
                face = f;
            }
        }
        const Vec2 start = Vec2(20, -2) - cad::signatureOf(part, T::Face, face).centroid.head<2>();
        SoftJawBlanks in = between(part);
        const double plain = cut(in, clearance, 3.0)[1].info().volume;
        for (const double depth : {1.0, 3.0, 5.0}) {
            CAPTURE(depth);
            in.walls = {{face, depth, 0.0, 1.5, start}};
            std::vector<std::string> warnings;
            const double volume = cut(in, clearance, 3.0, &warnings)[1].info().volume;
            if (depth < 5.0) {
                CHECK(volume < plain - 0.1);
                CHECK(warnings.empty());
            } else {
                CHECK(volume == Approx(plain).margin(0.01));
                REQUIRE(warnings.size() == 1);
                CHECK(warnings[0] == fmt::format("the wall relief at Face {} is not in the jaws: "
                                                 "nothing is cut there",
                                                 face));
            }
        }
    }
    SECTION("where the jaws have no wall, or a stop loses it") {
        const cad::Model part = notched();
        const int face = faceOf(part, Vec3(5, 8, 0));
        SoftJawBlanks in = between(part);
        in.walls = {{face, 1.0, 0.0, {}, Vec2(0, 0)}};
        std::vector<std::string> warnings;
        (void)cut(in, clearance, 0.0, &warnings); // cleared behind the overhang
        REQUIRE(warnings.size() == 1);
        CHECK_THAT(warnings[0], ContainsSubstring("the wall relief at Face " +
                                                  std::to_string(face) + " is not in the jaws"));
        in.solidStops = {face};
        warnings.clear();
        (void)cut(in, clearance, 0.0, &warnings);
        CHECK(warnings.empty());
        in.stops = {face};
        CHECK_THROWS_MATCHES(
            cut(in, clearance, 0.0), SoftJawStopError,
            MessageMatches(ContainsSubstring("the wall relief at Face " + std::to_string(face) +
                                             " leaves no wall there")));
        in.walls[0].to = 1.0;
        CHECK_NOTHROW(cut(in, clearance, 0.0));
    }
}

TEST_CASE("a relief is added at a corner or a wall of the part", "[document][softjaws][reliefs]") {
    const cad::Model part = stepped();
    const Row point = softJawReliefAt(part, Row::Kind::Corner, T::Edge, edgeAt(part, 10, 10), {});
    CHECK(point.point);
    CHECK(point.faces.size() == 2);
    const Row corner = softJawReliefAt(part, Row::Kind::Corner, T::Edge, edgeAt(part, 10, 30), {});
    CHECK_FALSE(corner.point);
    CHECK(corner.faces.size() == 2);
    const int side = faceOf(part, {-1, 0, 0});
    for (const double y : {-30.0, 30.0}) {
        const Row wall = softJawReliefAt(part, Row::Kind::Wall, T::Face, side, {-20, 0.1 * y, 0});
        CHECK(wall.length == Approx(60.0));
        CHECK(wall.start.y() == Approx(y));
    }
    CHECK_THROWS(softJawReliefAt(part, Row::Kind::Wall, T::Face, faceOf(part, {0, 0, 1}), {}));
    CHECK_THROWS(softJawReliefAt(part, Row::Kind::Corner, T::Face, side, {}));
    CHECK_THROWS(softJawReliefAt(part, Row::Kind::Wall, T::Edge, 1, {}));
}

TEST_CASE("a corner is a point of the jaw by its own edge", "[document][softjaws][reliefs]") {
    const auto isPoint = [](const cad::Model& part, double x, double y) {
        return softJawReliefAt(part, Row::Kind::Corner, T::Edge, edgeAt(part, x, y), {}).point;
    };
    // The walls beside it go on past it, higher up.
    for (double x = 5; x < 90; x += 5) {
        CAPTURE(x);
        SECTION("a rib lower than the wall, " + std::to_string(x)) {
            cad::Model part = cad::boxSolid({0, 0, -6}, {100, 60, 16});
            part = cad::subtracted(part, cad::boxSolid({-1, 50, -2}, {102, 11, 13}));
            part = cad::subtracted(part, cad::boxSolid({-1, 50, -7}, {x + 1, 11, 5}));
            part = cad::subtracted(part, cad::boxSolid({x + 10, 50, -7}, {100, 11, 5}));
            CHECK(isPoint(part, x, 50));
            CHECK(isPoint(part, x + 10, 50));
            CHECK_FALSE(isPoint(part, x, 60));
            CHECK_FALSE(isPoint(part, x + 10, 60));
        }
        SECTION("an end cut away underneath, " + std::to_string(x)) {
            const cad::Model whole = cad::boxSolid({0, 0, -6}, {100, 50, 16});
            const cad::Model left =
                cad::subtracted(whole, cad::boxSolid({-1, -1, -7}, {x + 1, 52, 5}));
            const cad::Model right =
                cad::subtracted(whole, cad::boxSolid({x, -1, -7}, {101, 52, 5}));
            for (const double y : {0.0, 50.0}) {
                CHECK_FALSE(isPoint(left, x, y));
                CHECK_FALSE(isPoint(right, x, y));
            }
        }
    }
}

TEST_CASE("wall reliefs of freeform, split and grooved walls", "[document][softjaws][reliefs]") {
    const double clearance = GENERATE(0.0, 0.0254);
    CAPTURE(clearance);
    const auto imported = [](const char* file) {
        return cad::Model::importStep(std::filesystem::path(OCAM_FIXTURE_DIR) / file);
    };
    const auto freeform = [](const cad::Model& part) {
        int face = 0;
        for (int f = 1; f <= cad::subShapeCount(part, T::Face); ++f) {
            if (cad::subShapeGeometry(part, T::Face, f).kind !=
                cad::SubShapeGeometry::Kind::Plane) {
                face = f;
            }
        }
        return face;
    };
    SECTION("out, round the end and back") {
        const cad::Model part = imported("bent_wall.step");
        const int face = freeform(part);
        for (const double y : {-2.0, 2.0}) {
            const Row row = softJawReliefAt(part, Row::Kind::Wall, T::Face, face, {40, y, 0});
            CHECK(row.length == Approx(76.0 + 2.0 * 3.14159265358979).margin(0.3));
            CHECK(row.start.x() == Approx(40.0));
            CHECK(row.start.y() == Approx(y));
            CHECK_FALSE(
                softJawReliefAt(part, Row::Kind::Corner, T::Edge, edgeAt(part, 40, y), {}).point);
        }
    }
    SECTION("bent both ways") {
        // y = 0.2 (x - 0.5)^3 up to x = 1: the middle of the bend is on the line between its ends.
        const cad::Model part = imported("wavy_wall.step");
        const auto course = cad::wallCourse(part, freeform(part), Vec3::UnitZ());
        REQUIRE(course.size() > 2);
        for (int i = 0; i <= 100; ++i) {
            const double x = 0.01 * i;
            const Vec2 on(x, 0.2 * std::pow(x - 0.5, 3));
            double least = 1e9;
            for (std::size_t k = 1; k < course.size(); ++k) {
                const Vec2 a = course[k - 1].first.head<2>();
                const Vec2 e = course[k].first.head<2>() - a;
                const double t = std::clamp((on - a).dot(e) / e.squaredNorm(), 0.0, 1.0);
                least = std::min(least, (a + t * e - on).norm());
            }
            CAPTURE(x);
            CHECK(least < 1.2e-4);
        }
        // Between the jaws, the bend at the other jaw, tighter than some of the depths.
        Transform3 turned = Transform3::Identity();
        turned.linear() =
            Eigen::AngleAxisd(0.5 * 3.14159265358979, Vec3::UnitZ()).toRotationMatrix();
        turned.translation() = Vec3(8, -16, 0);
        SoftJawBlanks in = between(cad::transformed(part, turned));
        const int face = freeform(in.part);
        const Vec2 start =
            Vec2(8, -16) - cad::signatureOf(in.part, T::Face, face).centroid.head<2>();
        const double plain = cut(in, clearance, 0.0)[1].info().volume;
        for (const double depth : {1.0, 3.0}) {
            for (const double to : {0.75, 8.0}) {
                CAPTURE(depth, to);
                in.walls = {{face, depth, 0.0, to, start}};
                const auto jaw = cut(in, clearance, 0.0)[1];
                const double taken = plain - jaw.info().volume;
                CHECK(taken > 0.7 * 6.0 * depth * to);
                CHECK(taken < 1.1 * 6.0 * (depth + 0.1) * (to + 0.5));
                // All of it, with nothing left standing across the middle of the bend.
                const auto at = level(jaw);
                for (double x = 0.4; x < std::min(to, 1.2); x += 0.01) {
                    CAPTURE(x);
                    CHECK_FALSE(solidAt(at, {8.0 + 0.7 * depth, -16.0 + x}));
                }
            }
        }
        // As a cutter leaves it: open from the wall to its floor, though it narrows on the way.
        for (const double depth : {3.0, 5.0}) {
            CAPTURE(depth);
            in.walls = {{face, depth, 0.0, 1.5, start}};
            const auto at = level(cut(in, clearance, 3.0)[1]);
            for (double deep = 0.1; deep < depth - 0.8; deep += 0.05) {
                CAPTURE(deep);
                CHECK_FALSE(solidAt(at, {8.0 + deep, -15.25 + 0.15 * deep}));
            }
        }
    }
    SECTION("all the way round an ellipse") {
        const cad::Model part = imported("ellipse_wall.step");
        const int face = freeform(part);
        // Its length by summing.
        double length = 0.0;
        for (int i = 0; i < 100000; ++i) {
            const double a = (i + 0.5) * 2.0 * 3.14159265358979 / 1e5;
            length += std::hypot(28 * std::sin(a), 20 * std::cos(a)) * 2.0 * 3.14159265358979 / 1e5;
        }
        const Row row = softJawReliefAt(part, Row::Kind::Wall, T::Face, face, {0, 20, 0});
        CHECK(row.length == Approx(length).epsilon(1e-5));
        CHECK((row.start.head<2>() - Vec2(0, 20)).norm() < 1e-3);
        SoftJawBlanks in = between(part);
        // Counter-clockwise: 5 to 15 mm on from +Y is on the -X side.
        const Vec2 start = Vec2(0, 20) - cad::signatureOf(part, T::Face, face).centroid.head<2>();
        in.walls = {{face, 1.0, 5.0, 15.0, start}};
        const auto some = cut(in, clearance, 0.0);
        CHECK_FALSE(solidAt(level(some[0]), {-9.9, 19.3}));
        CHECK(solidAt(level(some[1]), {9.9, 19.3}));
        in.walls = {{face, 1.0, 0.0, {}, start}};
        const auto all = cut(in, clearance, 0.0);
        for (int i = 0; i < 180; ++i) {
            const double a = i * 3.14159265358979 / 90;
            const Vec2 n = Vec2(20 * std::cos(a), 28 * std::sin(a)).normalized();
            const Vec2 on(28 * std::cos(a), 20 * std::sin(a));
            if (std::abs(on.x()) > 4.0) {
                CAPTURE(i);
                const auto jaw = level(all[on.x() < 0.0 ? 0 : 1]);
                CHECK_FALSE(solidAt(jaw, on + (clearance + 0.98) * n));
                CHECK(solidAt(jaw, on + (clearance + 1.02) * n));
            }
        }
    }
    SECTION("a flat wall in two faces is cut as one") {
        const std::vector<Vec3> outline{
            {-20, -30, -6}, {20, -30, -6}, {20, 5, -6}, {20, 30, -6}, {-20, 30, -6}};
        const cad::Model split = cad::prismSolid(outline, {0, 0, 16});
        std::vector<int> halves;
        for (int f = 1; f <= cad::subShapeCount(split, T::Face); ++f) {
            const auto g = cad::subShapeGeometry(split, T::Face, f);
            if (g.kind == cad::SubShapeGeometry::Kind::Plane && g.direction.x() > 0.9999) {
                halves.push_back(f);
            }
        }
        REQUIRE(halves.size() == 2);
        SoftJawBlanks one = between(block());
        one.walls = {{faceOf(block(), {1, 0, 0}), 1.0, 0.0, {}, Vec2(0, 0)}};
        SoftJawBlanks two = between(split);
        for (const int f : halves) {
            two.walls.push_back({f, 1.0, 0.0, {}, Vec2(0, 0)});
        }
        for (const double relief : {0.0, 4.0}) {
            CAPTURE(relief);
            CHECK(cut(two, clearance, relief)[1].info().volume ==
                  Approx(cut(one, clearance, relief)[1].info().volume).margin(0.05));
        }
    }
    SECTION("either face beside a groove, and To typed as it is shown") {
        const cad::Model ring = cad::subtracted(cad::boxSolid({-21, -31, -4}, {42, 62, 1}),
                                                cad::boxSolid({-19, -29, -5}, {38, 58, 3}));
        const cad::Model part = cad::subtracted(block(), ring);
        std::vector<int> faces;
        for (int f = 1; f <= cad::subShapeCount(part, T::Face); ++f) {
            const auto g = cad::subShapeGeometry(part, T::Face, f);
            if (g.kind == cad::SubShapeGeometry::Kind::Plane && g.direction.x() > 0.9999 &&
                std::abs(g.point.x() - 20.0) < 1e-6) {
                faces.push_back(f);
            }
        }
        REQUIRE(faces.size() == 2);
        std::vector<double> volumes;
        for (const int f : faces) {
            for (const std::optional<double> to :
                 {std::optional<double>(), std::optional(59.99996)}) {
                SoftJawBlanks in = between(part);
                in.walls = {{f, 1.0, 0.0, to, Vec2(0, -30)}};
                volumes.push_back(cut(in, clearance, 0.0)[1].info().volume);
            }
        }
        CHECK(volumes[1] == Approx(volumes[0]).margin(0.01));
        CHECK(volumes[2] == Approx(volumes[0]).margin(0.01));
        CHECK(volumes[3] == Approx(volumes[0]).margin(0.01));
        // Its two edges above each other are one corner.
        std::vector<Vec2> places;
        for (int e = 1; e <= cad::subShapeCount(part, T::Edge); ++e) {
            const auto g = cad::subShapeGeometry(part, T::Edge, e);
            if (g.kind == cad::SubShapeGeometry::Kind::Line && std::abs(g.direction.z()) > 0.9999 &&
                (g.point.head<2>() - Vec2(20, 30)).norm() < 1e-6) {
                places.push_back(softJawReliefAt(part, Row::Kind::Corner, T::Edge, e, {}).at);
            }
        }
        REQUIRE(places.size() == 2);
        CHECK((places[0] - places[1]).norm() < 1e-9);
    }
    SECTION("past the end of the jaw") {
        SoftJawBlanks in = between(block());
        in.walls = {{faceOf(in.part, {0, 1, 0}), 25.0, 0.0, {}, Vec2(0, 0)}};
        CHECK_THROWS_MATCHES(cut(in, clearance, 0.0), Error,
                             MessageMatches(ContainsSubstring("the wall relief at Face") &&
                                            ContainsSubstring("goes past the end")));
    }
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
    CHECK_THROWS_MATCHES(commands::run(doc, "setup.generate_soft_jaws", Json{{"setup", setup}}),
                         Error, MessageMatches(ContainsSubstring("is no longer on the part")));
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

TEST_CASE("a wall relief by commands starts at the end with the lower X",
          "[document][softjaws][reliefs][commands]") {
    // The wall towards -X leans over by 0.02 mm, less than the setup's other axis is long.
    const double lean = GENERATE(0.02, -0.02, 0.0);
    CAPTURE(lean);
    Document doc;
    const std::vector<Vec3> outline{{lean, 0, 0}, {60, 0, 0}, {60, 100, 0}, {0, 100, 0}};
    const cad::Model shape = cad::prismSolid(outline, {0, 0, 25});
    const Uuid part =
        ::ocam::test::edit(doc).addImportedModel(::ocam::test::imported("Part", shape));
    const Uuid setupId = ::ocam::test::edit(doc).addSetup(part);
    const WorkholdingPackage vise = ::ocam::test::softJawVise();
    CancelToken cancel;
    NullProgress progress;
    doc.useWorkholding(vise, importWorkholdingBodies(vise, cancel, progress), setupId);
    const int face = faceOf(shape, {-100, -lean, 0});
    const std::string wall =
        geometryId(doc.project(), *doc.project().findModel(part), GeometryKind::Face, face);
    const auto start = [&](std::optional<Json> given) {
        Json item{{"face", wall}, {"depth", 1.0}, {"to", 5.0}};
        if (given) {
            item["start"] = *given;
        }
        commands::run(doc, "setup.workholding",
                      {{"setup", setupId.toString()}, {"walls", Json::array({item})}});
        return doc.project().findSetup(setupId)->workholding->softJaws->walls.at(0).start;
    };
    // The same X: the lower Y.
    CHECK(start({}).y() == Approx(lean > 0.0 ? 100.0 : 0.0).margin(1e-6));
    CHECK(start(Json{0.0, 99.0, 0.0}).y() == Approx(100.0));
    CHECK(start(Json{0.0, 1.0, 0.0}).y() == Approx(0.0).margin(1e-6));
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

TEST_CASE("walls and points of a setup's soft jaws by commands and in the project",
          "[document][softjaws][reliefs][commands]") {
    Document doc;
    const cad::Model shape = cad::subtracted(cad::boxSolid({0, 0, 0}, {60, 40, 25}),
                                             cad::boxSolid({40, 25, -1}, {21, 16, 27}));
    const Uuid part =
        ::ocam::test::edit(doc).addImportedModel(::ocam::test::imported("Part", shape));
    const Uuid setupId = ::ocam::test::edit(doc).addSetup(part);
    const WorkholdingPackage vise = ::ocam::test::softJawVise();
    CancelToken cancel;
    NullProgress progress;
    doc.useWorkholding(vise, importWorkholdingBodies(vise, cancel, progress), setupId);
    ::ocam::test::edit(doc).modify(
        "Vise", [&](Project& p) { p.findSetup(setupId)->workholding->rotation = 90; });
    const std::string setup = setupId.toString();
    const auto soft = [&]() -> const SoftJaws& {
        return *doc.project().findSetup(setupId)->workholding->softJaws;
    };
    const auto id = [&](T type, int index) {
        return geometryId(doc.project(), *doc.project().findModel(part),
                          type == T::Edge ? GeometryKind::Edge : GeometryKind::Face, index);
    };
    const auto run = [&](Json args) {
        args["setup"] = setup;
        return commands::run(doc, "setup.workholding", args).at("soft_jaws");
    };
    const auto generate = [&] {
        return commands::run(doc, "setup.generate_soft_jaws", {{"setup", setup}});
    };
    generate();
    const int face = faceOf(shape, {0, -1, 0});
    const std::string wall = id(T::Face, face);
    const int edge = edgeAt(shape, 40, 25);
    const std::string point = id(T::Edge, edge);

    const Json got = run({{"walls", Json::array({{{"face", wall}, {"depth", 1.0}}})},
                          {"reliefs", Json::array({{{"corner", point}, {"size", 2.0}}})}});
    REQUIRE(got.at("walls").size() == 1);
    CHECK(got.at("walls")[0].at("face").at("id") == wall);
    CHECK_FALSE(got.at("walls")[0].contains("to"));
    CHECK(got.at("out_of_date") == true);
    CHECK(soft().walls[0].start.x() == Approx(0.0).margin(1e-9));
    CHECK(soft().walls[0].start.y() == Approx(0.0).margin(1e-9));
    // All of the wall it is held by.
    CHECK_THAT(generate().value("warnings", Json::array()).dump(),
               ContainsSubstring("no upright wall that holds the part"));
    auto all = softJawReliefs(doc, *doc.project().findSetup(setupId), cancel);
    REQUIRE(all.size() == 2);
    CHECK(all[0].point);
    CHECK(all[0].index == edge);
    CHECK(all[0].jaw.has_value());
    CHECK(all[1].kind == Row::Kind::Wall);
    CHECK(all[1].length == Approx(60.0));

    run({{"walls", Json::array({{{"face", wall},
                                 {"depth", 1.0},
                                 {"from", 5.0},
                                 {"to", 20.0},
                                 {"start", {58.0, 0.0, 3.0}}}})}});
    CHECK(softJawsOutOfDate(doc, *doc.project().findSetup(setupId)));
    CHECK(soft().walls[0].start.x() == Approx(60.0));
    CHECK(soft().walls[0].to == 20.0);
    CHECK(soft().reliefs.size() == 1);
    CHECK(generate().value("warnings", Json::array()).empty());
    CHECK_FALSE(softJawsOutOfDate(doc, *doc.project().findSetup(setupId)));

    const auto file = std::filesystem::temp_directory_path() /
                      ("ocam_walls_" + Uuid::generate().toString() + ".ocam");
    doc.save(file);
    const Document again = Document::open(file);
    std::filesystem::remove(file);
    CHECK(again.project() == doc.project());
    CHECK_FALSE(softJawsOutOfDate(again, *again.project().findSetup(setupId)));

    const auto refused = [&](const char* list, const Json& item, const char* why) {
        CHECK_THROWS_MATCHES(run({{list, Json::array({item})}}), Error,
                             MessageMatches(ContainsSubstring(why)));
    };
    refused("walls", {{"face", wall}}, "its depth");
    refused("walls", {{"face", wall}, {"depth", -1.0}}, "0 or more");
    refused("walls", {{"face", wall}, {"depth", 1.0}, {"size", 1.0}}, "face, depth, from, to");
    refused("walls", {{"face", wall}, {"depth", 1.0}, {"start", 1.0}}, "[x, y, z]");
    refused("walls", {{"face", id(T::Face, faceOf(shape, {0, 0, 1}))}, {"depth", 1.0}}, "upright");
    refused("reliefs",
            {{"corner", point},
             {"size", 1.0},
             {"into", id(T::Face, cad::facesAround(shape, T::Edge, edge)[0])}},
            "has a point there");

    // Gone with the part: kept, and picked again.
    ::ocam::test::edit(doc).replaceModel(
        part,
        ::ocam::test::imported("New", cad::cylinderSolid({30, 20, 0}, Vec3::UnitZ(), 20, 25)));
    all = softJawReliefs(doc, *doc.project().findSetup(setupId), cancel);
    REQUIRE(std::ranges::count(all, true, &Row::missing) == 2);
    run({{"reliefs", Json::array()}});
    CHECK_THROWS_MATCHES(generate(), Error,
                         MessageMatches(ContainsSubstring("the wall relief at Face") &&
                                        ContainsSubstring("pick it again")));
}
