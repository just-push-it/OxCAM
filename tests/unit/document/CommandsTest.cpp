// SPDX-FileCopyrightText: OxCAM contributors
// SPDX-License-Identifier: GPL-3.0-or-later
//
// The command layer (ADR-0010 phase 1): the catalog and its schemas, argument checks, the
// structured errors, geometry ids bound to a model's revision, and the queries.

#include "DocumentProbe.hpp"
#include "FixtureSpecs.hpp"
#include "TestProject.hpp"

#include <ocam/cad/SubShape.hpp>
#include <ocam/document/Commands.hpp>
#include <ocam/document/GeometryIds.hpp>
#include <ocam/foundation/Error.hpp>
#include <ocam/foundation/Units.hpp>
#include <ocam/strategies/Common.hpp>
#include <ocam/strategies/Strategies.hpp>
#include <ocam/strategies/Surface.hpp>
#include <ocam/tooling/Tool.hpp>

#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_floating_point.hpp>
#include <catch2/matchers/catch_matchers_string.hpp>
#include <fmt/format.h>

#include <algorithm>
#include <cmath>
#include <filesystem>
#include <set>

using namespace ocam;
using namespace ocam::document;
namespace cmd = ocam::document::commands;
using Catch::Matchers::ContainsSubstring;
using Catch::Matchers::WithinAbs;

namespace {

/// hole_levels.step with a setup on it and a drill (with a preset) in the project.
struct HoleProject {
    Document doc;
    Uuid modelId;
    Uuid setupId;
    tooling::Tool drill;

    HoleProject() {
        CancelToken cancel;
        NullProgress progress;
        modelId = ::ocam::test::edit(doc).importModel(
            std::filesystem::path(OCAM_FIXTURE_DIR) / "hole_levels.step", cancel, progress);
        setupId = ::ocam::test::edit(doc).addSetup(modelId);
        ::ocam::test::edit(doc).modify("rename",
                                       [&](Project& p) { p.findSetup(setupId)->name = "Op 1"; });
        drill = testing::withPreset(
            tooling::makeDrill(3, fixtures::hole_levels::kDiameter, degToRad(118.0), 40.0, 90.0));
        ::ocam::test::edit(doc).modify("tool", [&](Project& p) { p.tools.tools.push_back(drill); });
    }

    const ModelEntry& model() const { return *doc.project().findModel(modelId); }

    Uuid addDrill(const std::string& name, std::vector<ShapeRef> geometry, Json params) {
        Operation op;
        op.name = name;
        op.type = "drill";
        op.toolId = drill.id;
        op.presetId = drill.presets.front().id;
        op.geometry = std::move(geometry);
        op.parameters = std::move(params);
        ::ocam::test::edit(doc).modify(
            "op", [&](Project& p) { p.findSetup(setupId)->operations.push_back(op); });
        return op.id;
    }

    ShapeRef face(int index) const {
        return {modelId, cad::SubShapeType::Face, index,
                cad::signatureOf(*doc.model(modelId), cad::SubShapeType::Face, index)};
    }
};

/// Runs a query expecting a CommandError; returns it.
cmd::CommandError refusal(const Document& doc, std::string_view name, const Json& args) {
    try {
        (void)cmd::query(doc, name, args);
    } catch (const cmd::CommandError& e) {
        return e;
    }
    FAIL("expected " << name << " to be refused");
    return cmd::CommandError(ErrorCode::Internal, "", "", "");
}

} // namespace

TEST_CASE("the command catalog: unique names, a valid schema for each", "[document][commands]") {
    const auto& catalog = cmd::catalog();
    REQUIRE(catalog.size() >= 6);
    std::set<std::string> names;
    for (const cmd::CommandInfo& c : catalog) {
        INFO(c.name);
        CHECK(names.insert(c.name).second);
        // <object>.<verb>, but for the document actions the ADR names alone (undo, save, ...).
        CHECK((c.name.find('.') != std::string::npos || c.kind == cmd::Kind::DocumentAction));
        CHECK(cmd::findCommand(c.name) == &c);
        CHECK_FALSE(c.help.empty());
        // A draft-07 schema the validator accepts, describing every declared argument.
        const Json schema = c.schema();
        CHECK_NOTHROW(SchemaValidator(schema));
        CHECK(schema.at("additionalProperties") == false);
        for (const cmd::Arg& a : c.args) {
            CHECK(schema.at("properties").contains(a.name));
        }
    }
    CHECK(cmd::findCommand("no.such") == nullptr);
    const Json all = cmd::catalogJson();
    CHECK(all.at("commands_version") == cmd::kCommandsVersion);
    CHECK(all.at("commands").size() == catalog.size());
    CHECK(all.at("commands")[0].at("kind") == "query");
}

TEST_CASE("arguments are checked against their declaration, as the schema says",
          "[document][commands]") {
    const cmd::CommandInfo& faces = *cmd::findCommand("model.faces");
    const cmd::CommandInfo& holes = *cmd::findCommand("model.holes");
    const SchemaValidator facesSchema(faces.schema());
    const SchemaValidator holesSchema(holes.schema());

    struct Case {
        const cmd::CommandInfo* command;
        const SchemaValidator* schema;
        Json args;
        std::string path; ///< Of the refusal; "-" = accepted.
    };
    const std::vector<Case> cases{
        {&faces, &facesSchema, Json{{"model", "m"}}, "-"},
        {&faces, &facesSchema, Json{{"model", "m"}, {"kind", "cylinder"}, {"limit", 5}}, "-"},
        {&faces, &facesSchema, Json{{"model", "m"}, {"near", {1, 2, 3}}}, "-"},
        {&faces, &facesSchema, Json::object(), "/model"},
        {&faces, &facesSchema, Json{{"model", 3}}, "/model"},
        {&faces, &facesSchema, Json{{"model", "m"}, {"colour", "red"}}, "/colour"},
        {&faces, &facesSchema, Json{{"model", "m"}, {"kind", "torus"}}, "/kind"},
        {&faces, &facesSchema, Json{{"model", "m"}, {"near", {1, 2}}}, "/near"},
        {&faces, &facesSchema, Json{{"model", "m"}, {"limit", 2.5}}, "/limit"},
        {&holes, &holesSchema, Json{{"setup", "s"}}, "-"},
        {&holes, &holesSchema, Json{{"operation", "o"}, {"bosses", true}}, "-"},
        {&holes, &holesSchema, Json::object(), ""},
        {&holes, &holesSchema, Json{{"setup", "s"}, {"operation", "o"}}, ""},
    };
    for (const Case& c : cases) {
        INFO(c.command->name << " " << c.args.dump());
        if (c.path == "-") {
            CHECK_NOTHROW(cmd::checkArgs(*c.command, c.args));
            CHECK_NOTHROW(c.schema->validate(c.args, "args"));
        } else {
            try {
                cmd::checkArgs(*c.command, c.args);
                FAIL("accepted");
            } catch (const cmd::CommandError& e) {
                CHECK(e.code() == ErrorCode::InvalidArgument);
                CHECK(e.command() == c.command->name);
                CHECK(e.path() == c.path);
            }
            // The published schema refuses it too.
            CHECK_THROWS_AS(c.schema->validate(c.args, "args"), Error);
        }
    }
    CHECK_THROWS_AS(cmd::checkArgs(faces, Json::array()), cmd::CommandError);
    // 200.0 is an integer in JSON Schema, and clients that have only one number type send it.
    // (The validator the tests use refuses it, so it is not asked here.)
    CHECK_NOTHROW(cmd::checkArgs(faces, Json{{"model", "m"}, {"limit", 200.0}}));
}

TEST_CASE("errors come out as structured JSON", "[document][commands]") {
    const Document doc;
    const cmd::CommandError unknown = refusal(doc, "model.paint", Json::object());
    CHECK_THAT(std::string(unknown.what()), ContainsSubstring("no command 'model.paint'"));

    const cmd::CommandError missing = refusal(doc, "setup.get", Json{{"setup", "Nope"}});
    const Json e = cmd::errorJson(missing, {}, 2);
    CHECK(e.at("code") == "InvalidArgument");
    CHECK(e.at("command") == "setup.get");
    CHECK(e.at("path") == "/setup");
    CHECK(e.at("index") == 2);
    CHECK_THAT(e.at("message").get<std::string>(), ContainsSubstring("no setup 'Nope'"));

    const Json other = cmd::errorJson(Error(ErrorCode::Io, "disk full"), "project.get");
    CHECK(other == Json{{"code", "Io"}, {"message", "disk full"}, {"command", "project.get"}});

    // run() dispatches queries too.
    Document editable;
    CHECK(cmd::run(editable, "project.get", Json::object()).at("name") == "Untitled");
}

TEST_CASE("geometry ids name a sub-shape of one revision of a model", "[document][commands]") {
    SECTION("format and parse") {
        const auto id = parseGeometryId("bracket@3f9a1c:f12");
        REQUIRE(id);
        CHECK(*id == GeometryId{"bracket", "3f9a1c", GeometryKind::Face, 12});
        CHECK(parseGeometryId("a@b:c@0a:h3") == GeometryId{"a@b:c", "0a", GeometryKind::Hole, 3});
        for (const char* bad :
             {"bracket:f12", "bracket@3f9a1c:x12", "bracket@3f9a1c:f", "bracket@3f9a1c:f0",
              "bracket@3F9A:f1", "bracket@:f1", "@3f9a:f1", "bracket@3f9a1c:f12x"}) {
            INFO(bad);
            CHECK_FALSE(parseGeometryId(bad));
        }
    }
    HoleProject f;
    const std::string rev = f.model().sha256.substr(0, kRevisionDigits);
    const std::string name = f.model().name;
    SECTION("a model's own id, resolved") {
        CHECK(modelRevision(f.model()) == rev);
        CHECK(modelRefName(f.doc.project(), f.model()) == name);
        const std::string id = geometryId(f.doc.project(), f.model(), GeometryKind::Edge, 7);
        CHECK(id == name + "@" + rev + ":e7");
        const ResolvedGeometry r = resolveGeometryId(f.doc, id, "test", "/id");
        CHECK(r.model == &f.model());
        CHECK(r.kind == GeometryKind::Edge);
        CHECK(r.index == 7);
        // By the model's id too.
        CHECK(resolveGeometryId(f.doc, f.model().id.toString() + "@" + rev + ":f1", "test", "")
                  .model == &f.model());
    }
    SECTION("refused: out of range, unknown model, another revision") {
        const int faces = cad::subShapeCount(*f.doc.model(f.modelId), cad::SubShapeType::Face);
        CHECK_THROWS_WITH(
            resolveGeometryId(f.doc, fmt::format("{}@{}:f{}", name, rev, faces + 1), "test", "/id"),
            ContainsSubstring(fmt::format("has {} faces", faces)));
        CHECK_THROWS_WITH(resolveGeometryId(f.doc, "nothing@" + rev + ":f1", "test", "/id"),
                          ContainsSubstring("no model 'nothing'"));
        // The model replaced by another file: ids of the old one are stale, never reapplied.
        const std::string old = geometryId(f.doc.project(), f.model(), GeometryKind::Face, 1);
        ::ocam::test::edit(f.doc).modify(
            "replace", [&](Project& p) { p.models.front().sha256 = std::string(64, 'b'); });
        try {
            (void)resolveGeometryId(f.doc, old, "operation.geometry", "/add/0");
            FAIL("stale id accepted");
        } catch (const cmd::CommandError& e) {
            CHECK(e.path() == "/add/0");
            CHECK(std::string(e.what()) ==
                  fmt::format("stale id {}: {} is now revision bbbbbb, query again", old, name));
        }
    }
    SECTION("a name two models share, or one with '@' in it, is written as the id") {
        ::ocam::test::edit(f.doc).modify("names",
                                         [&](Project& p) { p.models.front().name = "plate@2"; });
        CHECK(modelRefName(f.doc.project(), f.model()) == f.model().id.toString());
    }
}

TEST_CASE("model.holes: the holes along the tool axis, with revision-bound ids",
          "[document][commands][holes]") {
    using namespace fixtures::hole_levels;
    HoleProject f;
    const Json r = cmd::query(f.doc, "model.holes", Json{{"setup", "Op 1"}});
    CHECK(r.at("frame") == "setup");
    CHECK(r.at("revision") == modelRevision(f.model()));
    const Json& holes = r.at("holes");
    // Seven from the top; the cross hole along Y is not drillable from it.
    REQUIRE(holes.size() == 7);
    int ofSize = 0;
    int other = 0;
    int blind = 0;
    for (const Json& h : holes) {
        const double d = h.at("diameter").get<double>();
        ofSize += std::abs(d - kDiameter) <= 0.05 ? 1 : 0;
        other += std::abs(d - kOtherDiameter) < 1e-6 ? 1 : 0;
        CHECK_THAT(h.at("direction")[2].get<double>(), WithinAbs(-1.0, 1e-9));
        if (h.at("bottom") != "through") {
            ++blind;
            CHECK_THAT(h.at("depth").get<double>(), WithinAbs(kBlindDepth, 1e-6));
        }
        // Every id resolves on the model as it is.
        const auto id = parseGeometryId(h.at("id").get<std::string>());
        REQUIRE(id);
        CHECK(id->kind == GeometryKind::Hole);
        for (const Json& face : h.at("faces")) {
            CHECK(resolveGeometryId(f.doc, face.get<std::string>(), "test", "").kind ==
                  GeometryKind::Face);
        }
    }
    CHECK(ofSize == 6);
    CHECK(other == 1);
    CHECK(blind == 1);
    // Two levels, kHigh - kLow apart, in the WCS.
    std::set<long> tops;
    for (const Json& h : holes) {
        tops.insert(std::lround(h.at("top_z").get<double>() * 1000.0));
    }
    REQUIRE(tops.size() == 2);
    CHECK(*tops.rbegin() - *tops.begin() == std::lround((kHigh - kLow) * 1000.0));

    // The same through an operation of the setup.
    f.addDrill("Drill", {}, Json::object());
    CHECK(cmd::query(f.doc, "model.holes", Json{{"operation", "Drill"}}).at("holes").size() == 7);
    CHECK(refusal(f.doc, "model.holes", Json{{"setup", "Op 9"}}).path() == "/setup");
}

TEST_CASE("model.faces and model.edges list the exact geometry", "[document][commands]") {
    HoleProject f;
    const cad::Model& model = *f.doc.model(f.modelId);
    const Json all = cmd::query(f.doc, "model.faces", Json{{"model", f.model().name}});
    CHECK(all.at("total") == cad::subShapeCount(model, cad::SubShapeType::Face));
    CHECK(all.at("frame") == "project");

    const Json cylinders =
        cmd::query(f.doc, "model.faces", Json{{"model", f.model().name}, {"kind", "cylinder"}});
    REQUIRE(cylinders.at("total").get<int>() > 0);
    for (const Json& c : cylinders.at("faces")) {
        CHECK(c.at("kind") == "cylinder");
        CHECK(c.contains("radius"));
        CHECK(c.contains("axis_start"));
    }
    // Nearest first, at most `limit`.
    const Json near = cmd::query(
        f.doc, "model.faces", Json{{"model", f.model().name}, {"near", {0, 0, 0}}, {"limit", 3}});
    REQUIRE(near.at("faces").size() == 3);
    CHECK(near.at("truncated") == true);
    CHECK(near.at("faces")[0].at("distance") <= near.at("faces")[1].at("distance"));

    const Json edges =
        cmd::query(f.doc, "model.edges", Json{{"model", f.model().name}, {"kind", "circle"}});
    REQUIRE(edges.at("total").get<int>() > 0);
    CHECK(edges.at("edges")[0].contains("length"));
    // In the setup's WCS, the stock top corner is the origin: the part lies below Z 0.
    const Json inSetup =
        cmd::query(f.doc, "model.faces", Json{{"model", f.model().name}, {"setup", "Op 1"}});
    CHECK(inSetup.at("frame") == "setup");
    for (const Json& face : inSetup.at("faces")) {
        CHECK(face.at("point")[2].get<double>() <= 1e-6);
    }
}

TEST_CASE("project.get, setup.get and operation.get", "[document][commands]") {
    HoleProject f;
    const ShapeRef wall = f.face(1);
    const Uuid opId = f.addDrill("Drill 6", {wall}, Json{{"peck_depth", 2.0}});

    const Json project = cmd::query(f.doc, "project.get", Json::object());
    REQUIRE(project.at("models").size() == 1);
    CHECK(project.at("models")[0].at("revision") == modelRevision(f.model()));
    CHECK(project.at("tools")[0].at("number") == 3);
    CHECK(project.at("setups")[0].at("name") == "Op 1");
    CHECK(project.at("problems").is_array());

    const Json setup = cmd::query(f.doc, "setup.get", Json{{"setup", "Op 1"}});
    CHECK(setup.at("part") == f.model().name);
    CHECK(setup.at("stock").at("kind") == "box");
    REQUIRE(setup.at("operations").size() == 1);
    CHECK(setup.at("operations")[0].at("tool") == "T3 " + f.drill.name);

    // By name and by id alike.
    const Json op = cmd::query(f.doc, "operation.get", Json{{"operation", opId.toString()}});
    CHECK(op == cmd::query(f.doc, "operation.get", Json{{"operation", "Drill 6"}}));
    CHECK(op.at("setup") == "Op 1");
    CHECK(op.at("geometry") ==
          Json::array({Json{{"id", geometryId(f.doc.project(), f.model(), GeometryKind::Face, 1)},
                            {"side", "default"}}}));

    // Every parameter of the strategy, with the value generation uses and where it comes from.
    const strategies::StrategyInfo& info = *strategies::findStrategy("drill");
    const Json& params = op.at("parameters");
    REQUIRE(params.size() == info.params.size());
    for (std::size_t i = 0; i < params.size(); ++i) {
        INFO(info.params[i].key);
        CHECK(params[i].at("key") == info.params[i].key);
        CHECK(params[i].at("set") == (info.params[i].key == "peck_depth"));
        CHECK_FALSE(params[i].contains("problem"));
    }
    // Derived values as the editors show them, from the preset as generation reads it.
    const strategies::Feeds feeds = strategies::feedsFor(f.drill, &f.drill.presets.front());
    CHECK_THAT(op.at("derived").at("spindle_rpm").get<double>(),
               WithinAbs(feeds.spindle * 60.0, 1e-5));
    CHECK_THAT(op.at("derived").at("cut_feed_mm_min").get<double>(),
               WithinAbs(feeds.cut * 60.0, 1e-5));
    CHECK(op.at("heights").contains("values"));

    // A pick that no longer matches the model is reported, not dropped.
    ShapeRef lost = wall;
    lost.signature.centroid += Vec3(500, 0, 0);
    f.addDrill("Lost", {lost}, Json::object());
    const Json broken = cmd::query(f.doc, "operation.get", Json{{"operation", "Lost"}});
    CHECK(broken.at("geometry")[0].at("broken") == true);
}

TEST_CASE("operation.get: nothing set is no problem, in any strategy", "[document][commands]") {
    // Generation reads many parameters only when they are set (a peck depth, a lead radius), so
    // a default outside the range is not one the operation uses.
    HoleProject f;
    for (const strategies::StrategyInfo& info : strategies::strategies()) {
        Operation op;
        op.name = "Op " + info.id;
        op.type = info.id;
        op.toolId = f.drill.id;
        op.parameters = Json::object();
        ::ocam::test::edit(f.doc).modify(
            "op", [&](Project& p) { p.findSetup(f.setupId)->operations.push_back(op); });
        const Json got = cmd::query(f.doc, "operation.get", Json{{"operation", op.name}});
        for (const Json& param : got.at("parameters")) {
            INFO(info.id << " " << param.dump());
            CHECK_FALSE(param.contains("problem"));
            CHECK(param.at("set") == false);
            CHECK(param.at("from") != "operation");
            if (param.at("kind") == "integer") {
                CHECK(param.at("value").is_number_integer());
            }
        }
    }
    // A value the operation sets outside the range is.
    const Uuid bad = f.addDrill("Bad", {}, Json{{"peck_depth", -1.0}});
    const Json got = cmd::query(f.doc, "operation.get", Json{{"operation", bad.toString()}});
    const auto peck = std::find_if(got.at("parameters").begin(), got.at("parameters").end(),
                                   [](const Json& p) { return p.at("key") == "peck_depth"; });
    REQUIRE(peck != got.at("parameters").end());
    CHECK_THAT(peck->at("problem").get<std::string>(), ContainsSubstring("peck_depth"));
}

TEST_CASE("3D roughing's stay-down distance and retract type, through the commands",
          "[document][commands][clearing][links]") {
    // The schema an agent reads (describe_command) has both, with their defaults.
    const cmd::CommandInfo* set = cmd::findCommand("operation.set");
    REQUIRE(set != nullptr);
    const Json properties = cmd::describe(*set)
                                .at("parameters_by_type")
                                .at("zlevel_rough")
                                .at("parameters")
                                .at("properties");
    // (Each is its schema or null, which unsets it.)
    const Json& stayDown = properties.at("max_stay_down").at("anyOf").at(0);
    CHECK(stayDown.at("type") == "number");
    CHECK(stayDown.at("default") == 20.0);
    CHECK(stayDown.at("minimum") == 0.0);
    CHECK_THAT(properties.at("max_stay_down").at("description").get<std::string>(),
               ContainsSubstring("[mm]"));
    const Json& retractType = properties.at("retract_type").at("anyOf").at(0);
    CHECK(retractType.at("enum") == Json::array({"minimum", "full"}));
    CHECK(retractType.at("default") == "minimum");

    // An operation reports the defaults while it sets nothing, and what operation.set sets.
    HoleProject f;
    Operation op;
    op.name = "Rough";
    op.type = "zlevel_rough";
    op.toolId = f.drill.id;
    op.parameters = Json::object();
    ::ocam::test::edit(f.doc).modify(
        "op", [&](Project& p) { p.findSetup(f.setupId)->operations.push_back(op); });
    const auto value = [&](const char* key) {
        const Json got = cmd::query(f.doc, "operation.get", Json{{"operation", "Rough"}});
        for (const Json& param : got.at("parameters")) {
            if (param.at("key") == key) {
                return param;
            }
        }
        FAIL("no parameter " << key);
        return Json();
    };
    CHECK(value("max_stay_down").at("value") == 20.0);
    CHECK(value("max_stay_down").at("set") == false);
    CHECK(value("retract_type").at("value") == "minimum");
    (void)cmd::run(f.doc, "operation.set",
                   Json{{"operation", "Rough"},
                        {"parameters", {{"max_stay_down", 5.0}, {"retract_type", "full"}}}});
    CHECK(value("max_stay_down").at("value") == 5.0);
    CHECK(value("max_stay_down").at("set") == true);
    CHECK(value("retract_type").at("value") == "full");
    // And generation reads them so (with an end mill's preset: the step down is its ap).
    const Operation& stored = f.doc.project().findSetup(f.setupId)->operations.back();
    tooling::Tool mill = tooling::makeFlatEndMill(1, 6.0, 25.0, 60.0);
    tooling::CuttingPreset preset = tooling::defaultPreset(mill);
    preset.axialDepth = 2.0;
    const strategies::ZLevelRoughParams zp =
        strategies::zLevelRoughParams(stored.parameters, mill, &preset);
    CHECK(zp.maxStayDown == 5.0);
    CHECK(zp.fullRetract);
    const strategies::ZLevelRoughParams unset =
        strategies::zLevelRoughParams(Json::object(), mill, &preset);
    CHECK(unset.maxStayDown == 20.0);
    CHECK_FALSE(unset.fullRetract);
    // Out of range, refused.
    CHECK_THROWS(cmd::run(f.doc, "operation.set",
                          Json{{"operation", "Rough"}, {"parameters", {{"max_stay_down", -1.0}}}}));
}

TEST_CASE("operation.get: an unset ramp angle is the preset's, as generation reads it",
          "[document][commands]") {
    HoleProject f;
    tooling::Tool mill = testing::withPreset(tooling::makeFlatEndMill(4, 6.0, 20.0, 60.0));
    mill.presets.front().rampAngle = degToRad(5.0);
    ::ocam::test::edit(f.doc).modify("tool", [&](Project& p) { p.tools.tools.push_back(mill); });
    const auto addPocket = [&](const std::string& name, Json params) {
        Operation op;
        op.name = name;
        op.type = "pocket2d";
        op.toolId = mill.id;
        op.presetId = mill.presets.front().id;
        op.parameters = std::move(params);
        ::ocam::test::edit(f.doc).modify(
            "op", [&](Project& p) { p.findSetup(f.setupId)->operations.push_back(op); });
        return cmd::query(f.doc, "operation.get", Json{{"operation", name}});
    };
    const auto rampAngle = [](const Json& op) {
        for (const Json& p : op.at("parameters")) {
            if (p.at("key") == "ramp_angle") {
                return p;
            }
        }
        FAIL("no ramp_angle");
        return Json();
    };
    const Json values = Json{{"entry", "ramp"}};
    const Json unset = rampAngle(addPocket("From preset", values));
    CHECK(unset.at("from") == "preset");
    const double generated =
        strategies::pocketParams(values, mill, &mill.presets.front()).rampAngle;
    CHECK_THAT(unset.at("value").get<double>(), WithinAbs(radToDeg(generated), 1e-6));
    CHECK_THAT(unset.at("value").get<double>(), WithinAbs(5.0, 1e-6));

    Json own = values;
    own["ramp_angle"] = 3.0;
    const Json set = rampAngle(addPocket("Own", own));
    CHECK(set.at("from") == "operation");
    CHECK_THAT(radToDeg(strategies::pocketParams(own, mill, &mill.presets.front()).rampAngle),
               WithinAbs(set.at("value").get<double>(), 1e-6));

    const Json preset = cmd::query(f.doc, "operation.get", Json{{"operation", "Own"}});
    CHECK_THAT(preset.at("preset").at("ramp_angle_deg").get<double>(), WithinAbs(5.0, 1e-6));
    CHECK(preset.at("preset").contains("feed_per_tooth_mm"));
    CHECK(preset.at("derived").contains("cut_feed_mm_min"));
}

TEST_CASE("operation.get: the feeds each kind of tool is set with", "[document][commands]") {
    HoleProject f;
    const auto add = [&](tooling::ToolType type, int number, const std::string& strategy) {
        tooling::Tool tool = testing::withPreset(tooling::makeDefaultTool(type, number));
        ::ocam::test::edit(f.doc).modify("tool",
                                         [&](Project& p) { p.tools.tools.push_back(tool); });
        Operation op;
        op.name = strategy;
        op.type = strategy;
        op.toolId = tool.id;
        op.presetId = tool.presets.front().id;
        ::ocam::test::edit(f.doc).modify(
            "op", [&](Project& p) { p.findSetup(f.setupId)->operations.push_back(op); });
        return cmd::query(f.doc, "operation.get", Json{{"operation", strategy}});
    };
    // Turning: per revolution; the spindle speed follows the cutting diameter, so none derived.
    const Json turn = add(tooling::ToolType::TurningInsert, 10, "turn_face");
    CHECK(turn.at("preset").contains("feed_per_rev_mm"));
    CHECK(turn.at("preset").contains("lead_feed_per_rev_mm"));
    CHECK_FALSE(turn.at("preset").contains("feed_per_tooth_mm"));
    CHECK_FALSE(turn.at("preset").contains("part_off_end_feed_per_rev_mm"));
    CHECK_FALSE(turn.contains("derived"));
    const Json partOff = add(tooling::ToolType::GroovingInsert, 11, "turn_partoff");
    CHECK(partOff.at("preset").contains("part_off_end_feed_per_rev_mm"));
    // A bar puller: the spindle stands still; a feed onto the bar and a pull feed.
    const Json pull = add(tooling::ToolType::BarPuller, 12, "bar_pull");
    CHECK(pull.at("preset").contains("pull_feed_mm_min"));
    CHECK_FALSE(pull.at("preset").contains("surface_speed_m_min"));
    CHECK(pull.at("derived").at("spindle_rpm") == 0);
    CHECK(pull.at("derived").contains("pull_feed_mm_min"));
    // A drill: the feed per revolution it is shown with.
    const Json drill =
        cmd::query(f.doc, "operation.get",
                   Json{{"operation", f.addDrill("D", {}, Json::object()).toString()}});
    CHECK_THAT(drill.at("derived").at("feed_per_rev_mm").get<double>(),
               WithinAbs(f.drill.presets.front().feedPerTooth * f.drill.mill.flutes, 1e-6));
}

TEST_CASE("project.get and setup.get report a machine the project does not have",
          "[document][commands]") {
    HoleProject f;
    ::ocam::test::edit(f.doc).modify(
        "machine", [&](Project& p) { p.findSetup(f.setupId)->machine = "no-such-machine"; });
    const Json project = cmd::query(f.doc, "project.get", Json::object());
    const Json& machine = project.at("setups")[0].at("machine");
    CHECK(machine.at("id").is_null());
    CHECK_THAT(machine.at("problem").get<std::string>(), ContainsSubstring("no-such-machine"));
    const Json setup = cmd::query(f.doc, "setup.get", Json{{"setup", "Op 1"}});
    CHECK(setup.at("machine") == machine);
}
