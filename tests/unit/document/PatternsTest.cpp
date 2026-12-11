// SPDX-FileCopyrightText: OxCAM contributors
// SPDX-License-Identifier: GPL-3.0-or-later
//
// Toolpath patterns (#220, DL-0121): pattern folders machine their operations at every instance
// of a linear or circular pattern. The instances' transforms, the machining order, the commands,
// the file and the toolpath keys.

#include "DocumentProbe.hpp"
#include "FixtureSpecs.hpp"

#include <ocam/document/Commands.hpp>
#include <ocam/document/Folders.hpp>
#include <ocam/document/Generate.hpp>
#include <ocam/document/Patterns.hpp>
#include <ocam/document/ProjectIo.hpp>
#include <ocam/foundation/Error.hpp>

#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_string.hpp>
#include <fmt/format.h>

#include <cmath>
#include <filesystem>
#include <numbers>
#include <string>
#include <vector>

using namespace ocam;
using namespace ocam::document;
namespace cmd = ocam::document::commands;
using Catch::Matchers::ContainsSubstring;

namespace {

std::string fixture(const char* name) {
    const std::u8string text = (std::filesystem::path(OCAM_FIXTURE_DIR) / name).u8string();
    return std::string(text.begin(), text.end());
}

cmd::CommandError refused(Document& doc, std::string_view name, const Json& args) {
    try {
        (void)cmd::run(doc, name, args);
    } catch (const cmd::CommandError& e) {
        return e;
    }
    FAIL("expected " << name << " to be refused");
    return cmd::CommandError(ErrorCode::Internal, "", "", "");
}

bool near(const Vec3& a, const Vec3& b) {
    return (a - b).norm() < 1e-9;
}

/// Where instance `n` of `instances` takes a point.
Vec3 moved(const std::vector<PatternInstance>& instances, int n, const Vec3& p) {
    for (const PatternInstance& i : instances) {
        if (i.number == n) {
            return i.transform * p;
        }
    }
    FAIL("no instance " << n);
    return p;
}

std::vector<int> numbers(const std::vector<PatternInstance>& instances) {
    std::vector<int> out;
    for (const PatternInstance& i : instances) {
        out.push_back(i.number);
    }
    return out;
}

/// hole_levels.step in setup Op 1 with drills A to D, each drilling the 6 mm holes.
struct Program {
    Document doc;

    Program() : doc(cmd::newProject(Json{{"name", "Plate"}})) {
        (void)cmd::run(doc, "model.import", Json{{"path", fixture("hole_levels.step")}});
        (void)cmd::run(doc, "setup.add", Json{{"name", "Op 1"}});
        (void)cmd::run(doc, "tool.add",
                       Json{{"type", "drill"},
                            {"diameter", fixtures::hole_levels::kDiameter},
                            {"name", "6 mm drill"}});
        std::string sixMm;
        const Json holes = cmd::query(doc, "model.holes", Json{{"setup", "Op 1"}});
        for (const Json& h : holes.at("holes")) {
            if (std::abs(h.at("diameter").get<double>() - fixtures::hole_levels::kDiameter) <
                1e-6) {
                sixMm = h.at("id").get<std::string>();
            }
        }
        REQUIRE_FALSE(sixMm.empty());
        for (const char* name : {"A", "B", "C", "D"}) {
            (void)cmd::run(doc, "operation.add",
                           Json{{"setup", "Op 1"},
                                {"type", "drill"},
                                {"name", name},
                                {"geometry", {{"same_size_as", sixMm}}}});
        }
    }

    const Setup& setup() const { return doc.project().setups.front(); }
    const Operation& op(const char* name) const {
        for (const Operation& o : setup().operations) {
            if (o.name == name) {
                return o;
            }
        }
        FAIL("no operation " << name);
        return setup().operations.front();
    }
    std::string key(const char* name) const { return toolpathInputKey(doc, setup(), op(name)); }
    Json run(std::string_view name, const Json& args) { return cmd::run(doc, name, args); }
    /// The machining order as "B@1 B@2 C@1 ..." (nested: "B@2.3", outermost first).
    std::string order() const {
        std::string out;
        for (const MachiningStep& s : machiningSteps(doc, setup())) {
            if (!out.empty()) {
                out += ' ';
            }
            out += setup().operations[s.operation].name;
            if (!s.at.empty()) {
                out += '@';
                for (std::size_t k = 0; k < s.at.size(); ++k) {
                    out += fmt::format("{}{}", k > 0 ? "." : "", s.at[k].number);
                }
            }
        }
        return out;
    }
};

const Json kGrid{{"type", "linear"},
                 {"direction1", {{"axis", "x"}, {"count", 3}, {"spacing", 12.0}}},
                 {"direction2", {{"axis", "y"}, {"count", 2}, {"spacing", 20.0}}}};

} // namespace

TEST_CASE("linear patterns: one direction and a grid", "[document][patterns]") {
    OperationPattern p;
    p.first.count = 4;
    p.first.spacing = 12.0;
    PatternAxes axes;
    SECTION("one direction, spacing between neighbours") {
        const auto in = patternInstances(p, axes);
        CHECK(numbers(in) == std::vector<int>{1, 2, 3, 4});
        CHECK(in.front().transform.isApprox(Transform3::Identity()));
        CHECK(near(moved(in, 4, Vec3(1, 2, 3)), Vec3(37, 2, 3)));
    }
    SECTION("the total from first to last, flipped") {
        p.first.spacingIs = PatternSpacing::Total;
        p.first.spacing = 30.0;
        axes.first = -Vec3::UnitX(); // patternAxes applies the flip
        const auto in = patternInstances(p, axes);
        CHECK(near(moved(in, 2, Vec3::Zero()), Vec3(-10, 0, 0)));
        CHECK(near(moved(in, 4, Vec3::Zero()), Vec3(-30, 0, 0)));
    }
    SECTION("a grid, numbered along direction 1 first, skipping some") {
        p.first.count = 3;
        p.second = PatternDirection{PatternAxis::Y, std::nullopt, false, 2, 20.0};
        p.skip = {2, 6};
        const auto in = patternInstances(p, axes);
        CHECK(numbers(in) == std::vector<int>{1, 3, 4, 5});
        CHECK(near(moved(in, 3, Vec3::Zero()), Vec3(24, 0, 0)));
        CHECK(near(moved(in, 4, Vec3::Zero()), Vec3(0, 20, 0)));
        CHECK(near(moved(in, 5, Vec3::Zero()), Vec3(12, 20, 0)));
        CHECK(instanceCount(p) == 6);
        CHECK(patternSummary(p, LengthUnit::Millimeter) ==
              "Linear 3 × 2, 12 mm × 20 mm (2 skipped)");
    }
}

TEST_CASE("circular patterns: equal spacing and a set angle", "[document][patterns]") {
    OperationPattern p;
    p.kind = PatternKind::Circular;
    p.count = 6;
    PatternAxes axes;
    axes.point = Vec3(10, 0, 0);
    axes.axis = Vec3::UnitZ();
    const Vec3 at(20, 0, 5); // 10 mm from the axis, along +X
    SECTION("all round with equal spacing: 60° steps, anticlockwise from above") {
        const auto in = patternInstances(p, axes);
        REQUIRE(in.size() == 6);
        CHECK(near(moved(in, 2, at), Vec3(10 + 10 * std::cos(std::numbers::pi / 3),
                                          10 * std::sin(std::numbers::pi / 3), 5)));
        CHECK(near(moved(in, 4, at), Vec3(0, 0, 5)));
        CHECK(patternSummary(p, LengthUnit::Millimeter) == "Circular 6 × 60°");
    }
    SECTION("a total angle less than all round: first to last") {
        p.count = 3;
        p.angle = 90.0;
        CHECK(circularStep(p) == 45.0);
        const auto in = patternInstances(p, axes);
        CHECK(near(moved(in, 3, at), Vec3(10, 10, 5)));
    }
    SECTION("a set angle, clockwise") {
        p.equalSpacing = false;
        p.angle = 30.0;
        p.clockwise = true;
        const auto in = patternInstances(p, axes);
        CHECK(near(moved(in, 4, at), Vec3(10, -10, 5)));
        p.count = 14; // more than once round
        CHECK_THAT(patternProblem(p), ContainsSubstring("more than once round"));
    }
    SECTION("about the rotary axis (WCS X): the tool axis turns") {
        axes.point = Vec3::Zero();
        axes.axis = Vec3::UnitX();
        p.count = 4;
        const auto in = patternInstances(p, axes);
        CHECK(near(moved(in, 2, Vec3(5, 0, 10)), Vec3(5, -10, 0)));
        CHECK(near(in.at(1).transform.linear() * Vec3::UnitZ(), -Vec3::UnitY()));
    }
}

TEST_CASE("pattern values that make no pattern are refused", "[document][patterns]") {
    OperationPattern p;
    CHECK(patternProblem(p).empty());
    p.first.count = 0;
    CHECK_THAT(patternProblem(p), ContainsSubstring("count"));
    p.first.count = 3;
    p.first.spacing = 0.0;
    CHECK_THAT(patternProblem(p), ContainsSubstring("spacing"));
    p.first.spacing = 5.0;
    p.skip = {1};
    CHECK_THAT(patternProblem(p), ContainsSubstring("always machined"));
    p.skip = {4};
    CHECK_THAT(patternProblem(p), ContainsSubstring("no instance 4"));
}

TEST_CASE("pattern folders: commands, file and undo", "[document][commands][patterns]") {
    Program f;
    const Json r = f.run(
        "folder.add",
        Json{{"setup", "Op 1"}, {"name", "Grid"}, {"operations", {"B", "C"}}, {"pattern", kGrid}});
    CHECK(r.at("pattern").at("summary") == "Linear 3 × 2, 12 mm × 20 mm");
    CHECK(r.at("pattern").at("instances") == 6);
    REQUIRE(f.setup().folders.size() == 1);
    const OperationPattern& p = *f.setup().folders.front().pattern;
    CHECK(p.first.count == 3);
    REQUIRE(p.second);
    CHECK(p.second->axis == PatternAxis::Y);

    SECTION("folder.set changes what is given; {} makes it plain again") {
        (void)f.run("folder.set", Json{{"folder", "Grid"},
                                       {"pattern", {{"skip", {6, 2}}, {"order", "by_instance"}}}});
        const OperationPattern& q = *f.setup().folders.front().pattern;
        CHECK(q.skip == std::vector<int>{2, 6});
        CHECK(q.order == PatternOrder::ByInstance);
        CHECK(q.first.count == 3); // kept
        CHECK(f.doc.undoLabel() == "Change Grid");
        (void)f.run("folder.set",
                    Json{{"folder", "Grid"},
                         {"pattern", {{"type", "circular"}, {"count", 6}, {"centre", {1, 2}}}}});
        CHECK(f.setup().folders.front().pattern->kind == PatternKind::Circular);
        CHECK(f.setup().folders.front().pattern->centre == Vec3(1, 2, 0));
        (void)f.run("folder.set", Json{{"folder", "Grid"}, {"pattern", Json::object()}});
        CHECK_FALSE(f.setup().folders.front().pattern);
        (void)cmd::runAction(f.doc, "undo", Json::object());
        CHECK(f.setup().folders.front().pattern);
    }
    SECTION("refused values name the argument") {
        CHECK(refused(f.doc, "folder.set", Json{{"folder", "Grid"}, {"pattern", {{"skip", {1}}}}})
                  .path() == "/pattern");
        CHECK(refused(f.doc, "folder.set", Json{{"folder", "Grid"}, {"pattern", {{"count", 4}}}})
                  .path() == "/pattern/count"); // a linear pattern has no count
        CHECK(refused(f.doc, "folder.add",
                      Json{{"setup", "Op 1"}, {"pattern", {{"direction1", {{"count", 2}}}}}})
                  .path() == "/pattern/type");
    }
    SECTION("written and read with the project") {
        (void)f.run("folder.set", Json{{"folder", "Grid"}, {"pattern", {{"skip", {5}}}}});
        const Json with = toJson(f.doc.project());
        const Project back = projectFromJson(with);
        CHECK(back == f.doc.project());
        CHECK(toJson(back) == with);
        CHECK(back.validate().empty());
    }
    SECTION("setup.get shows the pattern in the tree") {
        const Json s = cmd::query(f.doc, "setup.get", Json{{"setup", "Op 1"}});
        CHECK(s.at("tree").at(1).at("pattern").at("type") == "linear");
    }
}

TEST_CASE("patterns are for mills", "[document][commands][patterns]") {
    Program f;
    test::edit(f.doc).modify("Lathe",
                             [](Project& p) { p.setups.front().machine = "generic-2axis-lathe"; });
    CHECK_THAT(refused(f.doc, "folder.add",
                       Json{{"setup", "Op 1"}, {"operations", {"A"}}, {"pattern", kGrid}})
                   .what(),
               ContainsSubstring("lathe"));
}

TEST_CASE("the machining order of pattern folders", "[document][patterns]") {
    Program f;
    const Json two{{"type", "linear"},
                   {"direction1", {{"axis", "x"}, {"count", 2}, {"spacing", 50}}}};
    (void)f.run(
        "folder.add",
        Json{{"setup", "Op 1"}, {"name", "P"}, {"operations", {"B", "C"}}, {"pattern", two}});
    SECTION("by operation: each operation at every instance") {
        CHECK(f.order() == "A B@1 B@2 C@1 C@2 D");
    }
    SECTION("by instance: every operation at an instance") {
        (void)f.run("folder.set", Json{{"folder", "P"}, {"pattern", {{"order", "by_instance"}}}});
        CHECK(f.order() == "A B@1 C@1 B@2 C@2 D");
    }
    SECTION("skipped instances are not machined") {
        (void)f.run(
            "folder.set",
            Json{{"folder", "P"}, {"pattern", {{"direction1", {{"count", 3}}}, {"skip", {2}}}}});
        CHECK(f.order() == "A B@1 B@3 C@1 C@3 D");
    }
    SECTION("nested: a pattern of patterns") {
        const Json three{{"type", "circular"}, {"count", 3}, {"centre", {0, 0}}};
        (void)f.run(
            "folder.add",
            Json{{"setup", "Op 1"}, {"name", "Q"}, {"operations", {"C"}}, {"pattern", three}});
        CHECK(f.order() == "A B@1 B@2 C@1.1 C@1.2 C@1.3 C@2.1 C@2.2 C@2.3 D");
        const std::vector<MachiningStep> copies = patternCopies(f.doc, f.setup(), f.op("C"));
        REQUIRE(copies.size() == 6);
        // The outer pattern moves the inner one's instances: instance (2, 3) is turned 240°
        // about the setup's Z, then moved 50 mm along X.
        const MachiningStep& last = copies.back();
        CHECK(last.copy == 5);
        const Vec3 p = last.transform * Vec3(10, 0, 0);
        CHECK(near(p, Vec3(50 + 10 * std::cos(4 * std::numbers::pi / 3),
                           10 * std::sin(4 * std::numbers::pi / 3), 0)));
        // Steps know their place among the copies.
        for (const MachiningStep& s : machiningSteps(f.doc, f.setup())) {
            if (f.setup().operations[s.operation].name == "C") {
                const MachiningStep& c = copies.at(s.copy);
                CHECK(c.at == s.at);
                CHECK(c.transform.isApprox(s.transform));
            }
        }
        CHECK(instanceLabel(f.setup(), copies.back()) == "instance 2 of 'P', 3 of 'Q'");
    }
}

TEST_CASE("plain folders stay out of toolpath keys; patterns only of their operations",
          "[document][patterns][key]") {
    Program f;
    const std::string a = f.key("A");
    const std::string b = f.key("B");
    const std::string d = f.key("D");
    (void)f.run("folder.add", Json{{"setup", "Op 1"}, {"name", "P"}, {"operations", {"B"}}});
    (void)f.run("folder.set", Json{{"folder", "P"}, {"pattern", kGrid}});
    const std::string b2 = f.key("B");
    CHECK(b2 != b);
    (void)f.run("folder.set", Json{{"folder", "P"}, {"pattern", {{"direction1", {{"count", 5}}}}}});
    CHECK(f.key("B") != b2);
    CHECK(f.key("A") == a);
    CHECK(f.key("D") == d);
}
