// SPDX-FileCopyrightText: OxCAM contributors
// SPDX-License-Identifier: GPL-3.0-or-later
//
// Boundary sketches (DL-0105): the document's sketches, solved by libs/sketch, their closed
// profiles, their file form and their commands.

#include "DocumentProbe.hpp"

#include <ocam/document/Commands.hpp>
#include <ocam/document/ProjectIo.hpp>
#include <ocam/document/Sketch.hpp>
#include <ocam/foundation/Error.hpp>
#include <ocam/foundation/Json.hpp>

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_string.hpp>

#include <algorithm>
#include <cmath>
#include <filesystem>
#include <numbers>
#include <string>

using namespace ocam;
using namespace ocam::document;
namespace cmd = ocam::document::commands;
using Catch::Approx;
using Catch::Matchers::ContainsSubstring;
using K = ocam::sketch::ConstraintKind;

namespace {

SketchEntity point(int id, double x, double y) {
    SketchEntity e;
    e.id = id;
    e.shape = SketchShape::Point;
    e.at = Vec2(x, y);
    return e;
}

SketchEntity shape(int id, SketchShape s, std::array<int, 3> points, double radius = 0.0) {
    SketchEntity e;
    e.id = id;
    e.shape = s;
    e.points = points;
    e.radius = radius;
    return e;
}

SketchConstraint constraint(int id, K kind, std::array<int, 3> refs, double value = 0.0) {
    SketchConstraint c;
    c.id = id;
    c.kind = kind;
    c.refs = refs;
    c.value = value;
    return c;
}

/// A rectangle drawn roughly: points 1-4 counter-clockwise from (x0, y0), lines 5-8.
Sketch rectangle(double x0, double y0, double x1, double y1) {
    Sketch s;
    s.name = "Rectangle";
    s.entities = {point(1, x0, y0),
                  point(2, x1, y0),
                  point(3, x1, y1),
                  point(4, x0, y1),
                  shape(5, SketchShape::Line, {1, 2, 0}),
                  shape(6, SketchShape::Line, {2, 3, 0}),
                  shape(7, SketchShape::Line, {3, 4, 0}),
                  shape(8, SketchShape::Line, {4, 1, 0})};
    return s;
}

std::string utf8(const std::filesystem::path& p) {
    const std::u8string text = p.u8string();
    return {text.begin(), text.end()};
}

} // namespace

TEST_CASE("a sketch's closed profiles", "[document][sketch]") {
    SECTION("a rectangle with a circle in it is one region with an island") {
        Sketch s = rectangle(0, 0, 40, 20);
        s.entities.push_back(point(9, 20, 10));
        s.entities.push_back(shape(10, SketchShape::Circle, {9, 0, 0}, 5.0));
        const SketchProfiles p = sketchProfiles(s, 1e-3);
        CHECK(p.openEnds.empty());
        REQUIRE(p.regions.size() == 1);
        CHECK(p.regions[0].holes.size() == 1);
        CHECK(p.regions[0].area() == Approx(800.0 - std::numbers::pi * 25.0).epsilon(1e-6));
    }
    SECTION("construction shapes are left out") {
        Sketch s = rectangle(0, 0, 40, 20);
        s.entities.push_back(point(9, 20, 10));
        SketchEntity c = shape(10, SketchShape::Circle, {9, 0, 0}, 5.0);
        c.construction = true;
        s.entities.push_back(c);
        const SketchProfiles p = sketchProfiles(s, 1e-3);
        REQUIRE(p.regions.size() == 1);
        CHECK(p.regions[0].holes.empty());
    }
    SECTION("ends that meet within the tolerance chain, in any direction") {
        Sketch s = rectangle(0, 0, 40, 20);
        s.entities[6].points = {4, 3, 0}; // drawn the other way
        s.entities.push_back(point(9, 0.0, 20.0005));
        s.entities[7].points = {9, 1, 0}; // its own point at the corner
        const SketchProfiles p = sketchProfiles(s, 1e-3);
        CHECK(p.openEnds.empty());
        REQUIRE(p.regions.size() == 1);
        CHECK(p.regions[0].area() == Approx(800.0).epsilon(1e-4));
    }
    SECTION("a slot of two lines and two arcs") {
        // Centres (0, 0) and (30, 0), radius 5: arcs counter-clockwise from their start.
        Sketch s;
        s.entities = {point(1, 0, 0),
                      point(2, 30, 0),
                      point(3, 0, -5),
                      point(4, 30, -5),
                      point(5, 30, 5),
                      point(6, 0, 5),
                      shape(7, SketchShape::Line, {3, 4, 0}),
                      shape(8, SketchShape::Arc, {2, 4, 5}),
                      shape(9, SketchShape::Line, {5, 6, 0}),
                      shape(10, SketchShape::Arc, {1, 6, 3})};
        const SketchProfiles p = sketchProfiles(s, 1e-3);
        CHECK(p.openEnds.empty());
        REQUIRE(p.regions.size() == 1);
        CHECK(p.regions[0].area() == Approx(300.0 + std::numbers::pi * 25.0).epsilon(1e-6));
    }
    SECTION("a chain that does not close gives its ends") {
        Sketch s = rectangle(0, 0, 40, 20);
        s.entities.pop_back();
        const SketchProfiles p = sketchProfiles(s, 1e-3);
        CHECK(p.regions.empty());
        REQUIRE(p.openEnds.size() == 2);
    }
}

TEST_CASE("solving a sketch", "[document][sketch]") {
    Sketch s = rectangle(0.3, -0.2, 41, 19.5);
    s.constraints = {
        constraint(9, K::Horizontal, {5, 0, 0}),   constraint(10, K::Vertical, {6, 0, 0}),
        constraint(11, K::Horizontal, {7, 0, 0}),  constraint(12, K::Vertical, {8, 0, 0}),
        constraint(13, K::Fix, {1, 0, 0}),         constraint(14, K::Length, {5, 0, 0}, 40.0),
        constraint(15, K::Length, {6, 0, 0}, 20.0)};
    s.constraints[4].at = Vec2(0, 0); // fixed at the origin
    SketchStatus st = solveSketch(s);
    CHECK(st.solved);
    CHECK(st.dof == 0);
    CHECK(st.freedom == sketch::Freedom::Fully);
    CHECK(st.freeEntities.empty());
    CHECK((s.point(3) - Vec2(40, 20)).norm() < 1e-6);
    CHECK(validateSketch(s).empty());

    SECTION("a new value moves the geometry") {
        s.constraints[6].value = 25.0;
        st = solveSketch(s);
        CHECK(st.solved);
        CHECK((s.point(3) - Vec2(40, 25)).norm() < 1e-6);
    }
    SECTION("a conflicting dimension is named by its id") {
        s.constraints.push_back(constraint(16, K::Length, {7, 0, 0}, 30.0));
        st = solveSketch(s);
        CHECK_FALSE(st.solved);
        CHECK(st.freedom == sketch::Freedom::Over);
        CHECK_FALSE(st.conflicting.empty());
    }
    SECTION("broken references are problems") {
        s.constraints.push_back(constraint(16, K::Length, {99, 0, 0}, 30.0));
        s.entities.push_back(shape(17, SketchShape::Line, {1, 5, 0}));
        const auto problems = validateSketch(s);
        CHECK(problems.size() == 2);
        CHECK_THROWS_AS(solveSketch(s), Error);
    }
}

TEST_CASE("sketches are saved with the project", "[document][sketch]") {
    Project p;
    Sketch s = rectangle(0, 0, 40, 20);
    s.origin = Vec3(1, 2, 3);
    s.normal = Vec3(0, 0, -1);
    s.entities.push_back(point(9, 20, 10));
    SketchEntity c = shape(10, SketchShape::Circle, {9, 0, 0}, 5.0);
    c.construction = true;
    s.entities.push_back(c);
    s.constraints = {constraint(11, K::Horizontal, {5, 0, 0}),
                     constraint(12, K::Distance, {1, 3, 0}, 44.7),
                     constraint(13, K::Angle, {5, 6, 0}, std::numbers::pi / 2.0),
                     constraint(14, K::Fix, {1, 0, 0})};
    p.sketches = {s};
    Setup setup;
    Operation op;
    op.type = "zlevel_rough";
    op.boundarySketch = s.id;
    setup.operations = {op};
    p.setups = {setup};
    const Project back = projectFromJson(toJson(p), "test");
    CHECK(back.sketches == p.sketches);
    CHECK(back.setups.at(0).operations.at(0).boundarySketch == s.id);
    const auto mentions = [](const std::vector<std::string>& problems, const std::string& text) {
        return std::any_of(problems.begin(), problems.end(), [&](const std::string& problem) {
            return problem.find(text) != std::string::npos;
        });
    };
    CHECK_FALSE(mentions(back.validate(), "sketch"));
    p.setups[0].operations[0].boundarySketch = Uuid::generate();
    CHECK(mentions(p.validate(), "its boundary references a missing sketch"));
}

TEST_CASE("sketch commands", "[document][sketch][commands]") {
    Document doc = cmd::newProject(Json{{"name", "Sketches"}});
    (void)cmd::run(
        doc, "model.import",
        Json{{"path", utf8(std::filesystem::path(OCAM_FIXTURE_DIR) / "block_pocket.step")}});
    const Json rect = sketchToJson(rectangle(0.5, 0, 40, 20.5));
    Json fields{{"entities", rect.at("entities")},
                {"constraints", Json::array({{{"id", 9}, {"kind", "horizontal"}, {"refs", {5}}},
                                             {{"id", 10}, {"kind", "vertical"}, {"refs", {6}}},
                                             {{"id", 11}, {"kind", "horizontal"}, {"refs", {7}}},
                                             {{"id", 12}, {"kind", "vertical"}, {"refs", {8}}},
                                             {{"id", 13}, {"kind", "fix"}, {"refs", {1}}}})}};
    const Json added = cmd::run(doc, "sketch.add", Json{{"name", "Window"}, {"fields", fields}});
    REQUIRE(doc.project().sketches.size() == 1);
    const Sketch s = doc.project().sketches.front(); // a copy: edits replace the project
    CHECK(added.at("id") == s.id.toString());
    // Solved when added, the fixed point where it was drawn.
    CHECK((s.point(1) - Vec2(0.5, 0.0)).norm() < 1e-9);
    CHECK(std::abs(s.point(4).x() - 0.5) < 1e-9);

    Json got = cmd::run(doc, "sketch.get", Json{{"sketch", "Window"}});
    CHECK(got.at("status").at("dof") == 2);
    CHECK(got.at("status").at("freedom") == "under-constrained");
    CHECK(got.at("profiles").at("count") == 1);

    // Dimensions by a merge of the constraints list (replaced whole).
    Json constraints = got.at("constraints");
    constraints.push_back({{"id", 14}, {"kind", "length"}, {"refs", {5}}, {"value", 30.0}});
    constraints.push_back({{"id", 15}, {"kind", "length"}, {"refs", {6}}, {"value", 10.0}});
    (void)cmd::run(doc, "sketch.set",
                   Json{{"sketch", "Window"}, {"fields", {{"constraints", constraints}}}});
    got = cmd::run(doc, "sketch.get", Json{{"sketch", "Window"}});
    CHECK(got.at("status").at("freedom") == "fully constrained");
    CHECK(got.at("profiles").at("areas").at(0).get<double>() == Approx(300.0));

    // An operation takes it as its boundary; it cannot be deleted meanwhile.
    (void)cmd::run(doc, "setup.add", Json{{"name", "Top"}});
    const Json op = cmd::run(doc, "operation.add",
                             Json{{"setup", "Top"},
                                  {"type", "zlevel_rough"},
                                  {"parameters", {{"boundary", "sketch"}}},
                                  {"boundary_sketch", "Window"}});
    CHECK(doc.project().setups.front().operations.front().boundarySketch == s.id);
    CHECK_THROWS_WITH(cmd::run(doc, "sketch.remove", Json{{"sketch", "Window"}}),
                      ContainsSubstring("is used by operation"));
    CHECK_THROWS_WITH(cmd::run(doc, "operation.set",
                               Json{{"operation", op.at("id")}, {"boundary_sketch", "Door"}}),
                      ContainsSubstring("no sketch 'Door'"));
    (void)cmd::run(doc, "operation.set", Json{{"operation", op.at("id")}, {"boundary_sketch", ""}});
    (void)cmd::run(doc, "sketch.remove", Json{{"sketch", "Window"}});
    CHECK(doc.project().sketches.empty());

    // On a face: the plane is the face's.
    const Json faces =
        cmd::run(doc, "model.faces", Json{{"model", "block_pocket"}, {"kind", "plane"}});
    std::string top;
    double highest = -1e9;
    for (const Json& f : faces.at("faces")) {
        if (f.contains("direction") && f.at("direction").at(2).get<double>() > 0.99 &&
            f.at("point").at(2).get<double>() > highest) {
            highest = f.at("point").at(2).get<double>();
            top = f.at("id").get<std::string>();
        }
    }
    REQUIRE_FALSE(top.empty());
    (void)cmd::run(doc, "sketch.add", Json{{"face", top}});
    const Sketch onFace = doc.project().sketches.front();
    CHECK(onFace.name == "Sketch 1");
    CHECK(onFace.faceModel.has_value());
    CHECK(std::abs(onFace.origin.z() - highest) < 1e-6);
    CHECK((onFace.normal - Vec3::UnitZ()).norm() < 1e-9);
    CHECK_THROWS_WITH(
        cmd::run(
            doc, "sketch.add",
            Json{{"fields", {{"entities", {{{"id", 1}, {"shape", "line"}, {"points", {2, 3}}}}}}}}),
        ContainsSubstring("refers to point 2"));
}
