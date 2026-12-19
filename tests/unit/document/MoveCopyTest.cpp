// SPDX-FileCopyrightText: OxCAM contributors
// SPDX-License-Identifier: GPL-3.0-or-later
//
// Organizing a program (#140): several operations moved as one undo step, operations pasted with
// new ids and Duplicate's names, and what a move or a paste into another setup does with what
// the operation refers to: never computed in the wrong setup's frame without the user knowing.

#include "DocumentProbe.hpp"
#include "FixtureSpecs.hpp"

#include <ocam/document/Commands.hpp>
#include <ocam/document/ProjectIo.hpp>
#include <ocam/foundation/Error.hpp>

#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_string.hpp>

#include <cmath>
#include <filesystem>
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

/// hole_levels.step with setups Op 1 and Op 2 on it and drills A, B, C and D in Op 1, A with the
/// 6 mm holes picked.
struct Program {
    Document doc;

    Program() : doc(cmd::newProject(Json{{"name", "Plate"}})) {
        (void)cmd::run(doc, "model.import", Json{{"path", fixture("hole_levels.step")}});
        (void)cmd::run(doc, "setup.add", Json{{"name", "Op 1"}});
        (void)cmd::run(doc, "setup.add", Json{{"name", "Op 2"}});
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
        (void)cmd::run(doc, "operation.add",
                       Json{{"setup", "Op 1"},
                            {"type", "drill"},
                            {"name", "A"},
                            {"geometry", {{"same_size_as", sixMm}}}});
        for (const char* name : {"B", "C", "D"}) {
            (void)cmd::run(doc, "operation.add",
                           Json{{"setup", "Op 1"}, {"type", "drill"}, {"name", name}});
        }
    }

    const Setup& setup(const char* name) const {
        for (const Setup& s : doc.project().setups) {
            if (s.name == name) {
                return s;
            }
        }
        FAIL("no setup " << name);
        return doc.project().setups.front();
    }
    std::vector<std::string> names(const char* setupName) const {
        std::vector<std::string> out;
        for (const Operation& op : setup(setupName).operations) {
            out.push_back(op.name);
        }
        return out;
    }
    const Operation& op(const std::string& name) const {
        for (const Setup& s : doc.project().setups) {
            for (const Operation& o : s.operations) {
                if (o.name == name) {
                    return o;
                }
            }
        }
        FAIL("no operation " << name);
        return doc.project().setups.front().operations.front();
    }
    Json move(const std::string& name, const char* to, const Json& place) {
        Json args{{"operation", name}, {"setup", to}};
        args.update(place);
        return Json{{"command", "operation.move"}, {"args", args}};
    }
};

using Names = std::vector<std::string>;

} // namespace

TEST_CASE("several operations move as one undo step, in their order",
          "[document][commands][edits][organize]") {
    Program f;
    SECTION("within a setup: in front of another operation") {
        (void)cmd::runBatch(f.doc,
                            Json::array({f.move("B", "Op 1", {{"before", "A"}}),
                                         f.move("D", "Op 1", {{"before", "A"}})}),
                            "Move 2 operations");
        CHECK(f.names("Op 1") == Names{"B", "D", "A", "C"});
        (void)cmd::runAction(f.doc, "undo", Json::object());
        CHECK(f.names("Op 1") == Names{"A", "B", "C", "D"});
    }
    SECTION("to another setup: at its end, then in front of one there") {
        (void)cmd::runBatch(f.doc,
                            Json::array({f.move("B", "Op 2", {{"index", 99}}),
                                         f.move("C", "Op 2", {{"index", 99}})}),
                            "Move 2 operations");
        CHECK(f.names("Op 1") == Names{"A", "D"});
        CHECK(f.names("Op 2") == Names{"B", "C"});
        (void)cmd::runBatch(f.doc, Json::array({f.move("A", "Op 2", {{"before", "C"}}),
                                                f.move("D", "Op 2", {{"before", "C"}})}));
        CHECK(f.names("Op 1").empty());
        CHECK(f.names("Op 2") == Names{"B", "A", "D", "C"});
        // The same setup and model, the same WCS: nothing needs the user's attention.
        CHECK(f.op("A").enabled);
    }
    SECTION("before is an operation of the setup it goes to; index or before is needed") {
        CHECK(refused(f.doc, "operation.move",
                      Json{{"operation", "B"}, {"setup", "Op 2"}, {"before", "A"}})
                  .path() == "/before");
        CHECK(refused(f.doc, "operation.move", Json{{"operation", "B"}}).path() == "/index");
    }
}

TEST_CASE("an operation moved to another setup is never computed in a frame it was not set up "
          "in without the user knowing",
          "[document][commands][edits][organize]") {
    Program f;
    SECTION("a setup holding the part turned another way: its tool axis would change, so it is "
            "turned off and the result says why") {
        ::ocam::test::edit(f.doc).modify("turn", [&](Project& p) {
            Setup& s = *p.findSetup(f.setup("Op 2").id);
            s.wcs.zAxis = Vec3(0, 0, -1); // flipped over
            s.wcs.xAxis = Vec3(1, 0, 0);
        });
        const Json r = cmd::run(f.doc, "operation.move",
                                Json{{"operation", "B"}, {"setup", "Op 2"}, {"index", 0}});
        CHECK_FALSE(f.op("B").enabled);
        REQUIRE(r.contains("notes"));
        CHECK_THAT(r.at("notes")[0].get<std::string>(), ContainsSubstring("'B' is turned off"));
        CHECK_THAT(r.at("notes")[0].get<std::string>(), ContainsSubstring("tool axis"));
    }
    SECTION("a tool orientation of its own keeps its direction on the part") {
        ::ocam::test::edit(f.doc).modify("turn", [&](Project& p) {
            Setup& s = *p.findSetup(f.setup("Op 2").id);
            s.wcs.zAxis = Vec3(1, 0, 0); // the part's +X up
            s.wcs.xAxis = Vec3(0, 1, 0);
            ToolOrientation o;
            o.zAxis = Vec3(1, 0, 0); // along the part's +X in Op 1 (WCS = the project's axes)
            o.xAxis = Vec3(0, 1, 0);
            p.findOperation(f.op("C").id)->orientation = o;
        });
        const Json r = cmd::run(f.doc, "operation.move",
                                Json{{"operation", "C"}, {"setup", "Op 2"}, {"index", 0}});
        CHECK_FALSE(r.contains("notes"));
        CHECK(f.op("C").enabled);
        REQUIRE(f.op("C").orientation);
        // The part's +X is Op 2's Z.
        CHECK((f.op("C").orientation->zAxis - Vec3(0, 0, 1)).norm() < 1e-9);
        CHECK((f.op("C").orientation->xAxis - Vec3(1, 0, 0)).norm() < 1e-9);
    }
    SECTION("a turned tool orientation loses its turns' formulas: they gave them in the other "
            "WCS") {
        ::ocam::test::edit(f.doc).modify("turn", [&](Project& p) {
            Setup& s = *p.findSetup(f.setup("Op 2").id);
            s.wcs.zAxis = Vec3(1, 0, 0);
            s.wcs.xAxis = Vec3(0, 1, 0);
            p.findOperation(f.op("C").id)->orientation =
                ToolOrientation::fromAngles({degToRad(30.0), 0.0, 0.0});
        });
        (void)cmd::run(f.doc, "operation.set",
                       Json{{"operation", "C"}, {"formulas", {{"orientation.tilt", "30"}}}});
        REQUIRE(f.op("C").formulas.contains("orientation.tilt"));
        const Vec3 before = f.op("C").orientation->zAxis;
        const Mat3 turn = f.setup("Op 2").wcs.toParent().linear().transpose() *
                          f.setup("Op 1").wcs.toParent().linear();
        (void)cmd::run(f.doc, "operation.move",
                       Json{{"operation", "C"}, {"setup", "Op 2"}, {"index", 0}});
        CHECK_FALSE(f.op("C").formulas.contains("orientation.tilt"));
        CHECK((f.op("C").orientation->zAxis - turn * before).norm() < 1e-9);
    }
    SECTION("a setup that does not hold the model its geometry is on: turned off") {
        (void)cmd::run(f.doc, "setup.add", Json{{"name", "Empty"}, {"model", ""}});
        const Json r = cmd::run(f.doc, "operation.move",
                                Json{{"operation", "A"}, {"setup", "Empty"}, {"index", 0}});
        CHECK_FALSE(f.op("A").enabled);
        REQUIRE(r.contains("notes"));
        CHECK_THAT(r.at("notes")[0].get<std::string>(), ContainsSubstring("does not hold"));
        // Its picks are kept, for when the user puts it back or picks again.
        CHECK_FALSE(f.op("A").geometry.empty());
    }
    SECTION("its post option values go with it to a setup with the same post") {
        const std::string id = f.op("B").id.toString();
        ::ocam::test::edit(f.doc).modify("options", [&](Project& p) {
            p.findSetup(f.setup("Op 1").id)->postOptions =
                Json{{"operations", {{id, {{"comment", "keep"}}}}}};
        });
        (void)cmd::run(f.doc, "operation.move",
                       Json{{"operation", "B"}, {"setup", "Op 2"}, {"index", 0}});
        CHECK_FALSE(f.setup("Op 1").postOptions.at("operations").contains(id));
        CHECK(f.setup("Op 2").postOptions.at("operations").at(id) == Json{{"comment", "keep"}});
    }
}

TEST_CASE("operations paste with new ids and Duplicate's names, as one undo step",
          "[document][commands][edits][organize]") {
    Program f;
    const std::string op1 = f.setup("Op 1").id.toString();
    const Json copied = Json::array({operationToJson(f.op("A")), operationToJson(f.op("C"))});
    SECTION("in front of an operation of the same setup") {
        const Json r = cmd::run(
            f.doc, "operation.paste",
            Json{{"setup", "Op 1"}, {"from_setup", op1}, {"operations", copied}, {"before", "B"}});
        CHECK(f.names("Op 1") == Names{"A", "A (copy)", "C (copy)", "B", "C", "D"});
        REQUIRE(r.at("operations").size() == 2);
        CHECK(r.at("operations")[0].at("id") != f.op("A").id.toString());
        CHECK(f.op("A (copy)").geometry == f.op("A").geometry);
        CHECK(f.op("A (copy)").enabled);
        (void)cmd::runAction(f.doc, "undo", Json::object());
        CHECK(f.names("Op 1") == Names{"A", "B", "C", "D"});
    }
    SECTION("pasted twice: the names stay free") {
        for (int i = 0; i < 2; ++i) {
            (void)cmd::run(f.doc, "operation.paste",
                           Json{{"setup", "Op 2"}, {"from_setup", op1}, {"operations", copied}});
        }
        CHECK(f.names("Op 2") == Names{"A (copy)", "C (copy)", "A (copy 2)", "C (copy 2)"});
    }
    SECTION("into another setup, the rules of a move") {
        ::ocam::test::edit(f.doc).modify("turn", [&](Project& p) {
            Setup& s = *p.findSetup(f.setup("Op 2").id);
            s.wcs.zAxis = Vec3(0, 0, -1);
        });
        const Json r =
            cmd::run(f.doc, "operation.paste",
                     Json{{"setup", "Op 2"}, {"from_setup", op1}, {"operations", copied}});
        CHECK_FALSE(f.op("A (copy)").enabled);
        CHECK(r.at("notes").size() == 2);
        CHECK(f.op("A").enabled); // the original stays as it is
    }
    SECTION("from a setup that has gone since: turned off, with a note") {
        const Json r = cmd::run(f.doc, "operation.paste",
                                Json{{"setup", "Op 2"},
                                     {"from_setup", Uuid::generate().toString()},
                                     {"operations", copied}});
        CHECK_FALSE(f.op("C (copy)").enabled);
        CHECK_THAT(r.at("notes")[0].get<std::string>(), ContainsSubstring("no longer"));
    }
    SECTION("no face, edge or point is made up") {
        Json forged = copied;
        forged[0]["geometry"][0]["index"] = 9999;
        CHECK(refused(f.doc, "operation.paste",
                      Json{{"setup", "Op 1"}, {"from_setup", op1}, {"operations", forged}})
                  .path() == "/operations/0");
        CHECK(f.names("Op 1") == Names{"A", "B", "C", "D"});
    }
    SECTION("a tool the project does not have: refused") {
        Json other = copied;
        other[1]["tool"] = Uuid::generate().toString();
        CHECK_THROWS_AS(
            cmd::run(f.doc, "operation.paste",
                     Json{{"setup", "Op 1"}, {"from_setup", op1}, {"operations", other}}),
            cmd::CommandError);
        CHECK(f.names("Op 1") == Names{"A", "B", "C", "D"});
    }
}
