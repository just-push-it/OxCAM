// SPDX-FileCopyrightText: OxCAM contributors
// SPDX-License-Identifier: GPL-3.0-or-later
//
// What a lathe setup starts with: its WCS origin on the spindle axis, so turning generates
// without moving it first (issue #392), and its turning tools' values in formulas (issue #395).

#include "DocumentProbe.hpp"
#include "FixtureSpecs.hpp"
#include "TestProject.hpp"

#include <ocam/document/Commands.hpp>
#include <ocam/document/Document.hpp>
#include <ocam/document/Formulas.hpp>
#include <ocam/document/Generate.hpp>
#include <ocam/document/Wcs.hpp>
#include <ocam/foundation/Cancel.hpp>
#include <ocam/foundation/Error.hpp>
#include <ocam/foundation/Progress.hpp>

#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_floating_point.hpp>
#include <catch2/matchers/catch_matchers_string.hpp>

#include <filesystem>
#include <string>

using namespace ocam;
using namespace ocam::document;
namespace cmd = ocam::document::commands;
using Catch::Matchers::ContainsSubstring;
using Catch::Matchers::WithinAbs;

namespace {

constexpr const char* kLathe = "generic-lathe-turret";

/// A part imported and a setup added for it, as Setup > Add Setup does, with a CNMG-style turning
/// insert (nose radius 0.8), a 3 mm grooving insert and a 2 mm pitch threading insert.
struct LatheJob {
    explicit LatheJob(const char* step) {
        modelId = ::ocam::test::edit(doc).importModel(
            std::filesystem::path(OCAM_FIXTURE_DIR) / step, cancel, progress);
        setupId = ::ocam::test::edit(doc).addSetup(modelId);
        tooling::Tool turn = tooling::makeDefaultTool(tooling::ToolType::TurningInsert, 1);
        turn.name = "Turn";
        turn.insert.noseRadius = 0.8;
        tooling::Tool groove = tooling::makeDefaultTool(tooling::ToolType::GroovingInsert, 2);
        groove.name = "Groove";
        groove.insert.width = 3.0;
        tooling::Tool thread = tooling::makeDefaultTool(tooling::ToolType::ThreadingInsert, 4);
        thread.name = "Thread";
        thread.insert.threadPitch = 2.0;
        ::ocam::test::edit(doc).modify("tools", [&](Project& p) {
            p.tools.tools = {testing::withPreset(turn), testing::withPreset(groove),
                             testing::withPreset(thread)};
            Setup& s = *p.findSetup(setupId);
            const auto add = [&](const char* name, const char* type, const tooling::Tool& tool) {
                Operation op;
                op.name = name;
                op.type = type;
                op.toolId = tool.id;
                op.presetId = tool.presets.front().id;
                op.parameters = Json::object();
                s.operations.push_back(op);
            };
            add("Face", "turn_face", p.tools.tools[0]);
            add("Rough OD", "turn_rough", p.tools.tools[0]);
            add("Groove", "turn_groove", p.tools.tools[1]);
            add("Thread", "turn_thread", p.tools.tools[2]);
        });
    }

    const Setup& setup() const { return *doc.project().findSetup(setupId); }

    /// The setup put on `machine` with `stock`, as the setup page does (setup.set).
    void putOn(const std::string& machine, const Stock& stock) {
        ::ocam::test::edit(doc).modify("lathe", [&](Project& p) {
            Setup& s = *p.findSetup(setupId);
            s.machine = machine;
            s.stock = stock;
        });
    }

    toolpath::Toolpath generate(std::size_t op) {
        return generateToolpath(doc, setup(), setup().operations.at(op), cancel, progress);
    }

    double parameter(std::size_t op, const char* key) const {
        return setup().operations.at(op).parameters.at(key).get<double>();
    }

    Document doc;
    Uuid modelId;
    Uuid setupId;
    CancelToken cancel;
    NullProgress progress;
};

Stock fixedBar(StockKind kind, double diameter, double length) {
    Stock st;
    st.kind = kind;
    st.size = StockSize::Fixed;
    st.axis = 2;
    st.diameter = diameter;
    st.length = length;
    // Centred across the part, 2 mm in front of it and long enough to stand clear of the chuck.
    st.position[2] = StockPosition{StockSide::Max, 2.0};
    return st;
}

bool near(const Vec3& a, const Vec3& b) {
    return (a - b).norm() < 1e-6;
}

} // namespace

TEST_CASE("a lathe setup's WCS origin starts on the spindle axis (issue #392)",
          "[document][wcs][lathe]") {
    SECTION("a round part on a cylinder bar: the machine chosen after the setup was added") {
        using namespace fixtures::shaft;
        LatheJob job("shaft.step");
        // Added on the default mill: the stock box's top front left corner.
        REQUIRE(job.setup().originFrom);
        CHECK(job.setup().originFrom->from == OriginFrom::StockBox);
        CHECK(job.setup().originFrom->box == std::array<int, 3>{0, 0, 2});

        job.putOn(kLathe, fixedBar(StockKind::Cylinder, 35.0, 130.0));
        REQUIRE(job.setup().originFrom);
        CHECK(job.setup().originFrom->from == OriginFrom::PartBox);
        CHECK(job.setup().originFrom->box == std::array<int, 3>{1, 1, 2});
        // The part's front face, on its axis.
        CHECK(near(job.setup().wcs.origin, Vec3(0, 0, kMajorLength + kMinorLength)));
        const toolpath::Toolpath face = job.generate(0);
        const toolpath::Toolpath rough = job.generate(1);
        CHECK_FALSE(face.moves.empty());
        CHECK_FALSE(rough.moves.empty());

        // Back on a mill: the mill's corner again.
        job.putOn("generic-3axis-vmc", job.setup().stock);
        CHECK(job.setup().originFrom->from == OriginFrom::StockBox);
        CHECK(job.setup().originFrom->box == std::array<int, 3>{0, 0, 2});
    }

    SECTION("a bored part on a hex bar, and a second setup added on the lathe") {
        using namespace fixtures::bored;
        LatheJob job("bored.step");
        job.putOn(kLathe, fixedBar(StockKind::Hex, 46.0, kLength + 50.0));
        CHECK(near(job.setup().wcs.origin, Vec3(0, 0, kLength)));
        CHECK_FALSE(job.generate(1).moves.empty());

        // A setup added after it carries on on the lathe: its origin starts on the axis.
        const Uuid second = ::ocam::test::edit(job.doc).addSetup(job.modelId);
        const Setup& s = *job.doc.project().findSetup(second);
        REQUIRE(s.originFrom);
        CHECK(s.originFrom->from == OriginFrom::PartBox);
        CHECK(s.originFrom->box == std::array<int, 3>{1, 1, 2});
    }

    SECTION("an origin the user set stays, and turning names it") {
        LatheJob job("shaft.step");
        ::ocam::test::edit(job.doc).modify(
            "origin", [&](Project& p) { p.findSetup(job.setupId)->originFrom->box = {0, 1, 2}; });
        job.putOn(kLathe, fixedBar(StockKind::Cylinder, 35.0, 130.0));
        CHECK(job.setup().originFrom->box == std::array<int, 3>{0, 1, 2});
        CHECK_THROWS_WITH(job.generate(1), ContainsSubstring("WCS origin is off the cylinder"));
    }

    SECTION("a live tool operation is refused off the axis too: it would post at the wrong X") {
        LatheJob job("shaft.step");
        ::ocam::test::edit(job.doc).modify("live mill", [&](Project& p) {
            tooling::Tool mill = tooling::makeDefaultTool(tooling::ToolType::FlatEndMill, 7);
            mill.live = true;
            p.tools.tools.push_back(testing::withPreset(mill));
            Operation op;
            op.name = "Contour";
            op.type = "contour2d";
            op.toolId = p.tools.tools.back().id;
            op.presetId = p.tools.tools.back().presets.front().id;
            op.parameters = Json::object();
            Setup& s = *p.findSetup(job.setupId);
            s.operations.push_back(op);
            s.originFrom->box = {0, 1, 2};
        });
        job.putOn("generic-lathe-live", fixedBar(StockKind::Cylinder, 35.0, 130.0));
        CHECK_THROWS_WITH(job.generate(4), ContainsSubstring("WCS origin is off the cylinder"));
    }
}

TEST_CASE("a turning tool's insert values in an operation's formulas (issue #395)",
          "[document][formula][lathe]") {
    LatheJob job("shaft.step");
    job.putOn(kLathe, fixedBar(StockKind::Cylinder, 35.0, 130.0));
    SECTION("Rough OD's stock to leave from the nose radius") {
        (void)cmd::run(job.doc, "operation.set",
                       Json{{"operation", "Rough OD"},
                            {"formulas", {{"stock_to_leave_x", "#tool_corner_radius / 2"}}}});
        CHECK_THAT(job.parameter(1, "stock_to_leave_x"), WithinAbs(0.4, 1e-9));
    }
    SECTION("a groove's plunge step from the insert's width") {
        (void)cmd::run(
            job.doc, "operation.set",
            Json{{"operation", "Groove"}, {"formulas", {{"plunge_step", "#tool_width * 0.8"}}}});
        CHECK_THAT(job.parameter(2, "plunge_step"), WithinAbs(2.4, 1e-9));
    }
    SECTION("a thread's pitch from the threading insert") {
        (void)cmd::run(job.doc, "operation.set",
                       Json{{"operation", "Thread"}, {"formulas", {{"pitch", "#tool_pitch"}}}});
        CHECK_THAT(job.parameter(3, "pitch"), WithinAbs(2.0, 1e-9));
    }
    SECTION("a value the tool does not have is refused, not 0") {
        CHECK_THROWS_WITH(cmd::run(job.doc, "operation.set",
                                   Json{{"operation", "Rough OD"},
                                        {"formulas", {{"stock_to_leave_x", "#tool_width"}}}}),
                          ContainsSubstring("not a grooving or parting insert"));
        CHECK_THROWS_WITH(cmd::run(job.doc, "operation.set",
                                   Json{{"operation", "Rough OD"},
                                        {"formulas", {{"stock_to_leave_x", "#tool_flutes / 10"}}}}),
                          ContainsSubstring("the tool is a turning tool"));
    }
}
