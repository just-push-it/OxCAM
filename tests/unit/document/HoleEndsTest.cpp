// SPDX-FileCopyrightText: OxCAM contributors
// SPDX-License-Identifier: GPL-3.0-or-later
//
// How deep hole operations go (DL-0140): to the hole's bottom by default, past it only as asked and
// never into a floor, and as before in the projects of earlier versions.

#include "DocumentProbe.hpp"
#include "FixtureSpecs.hpp"
#include "TestProject.hpp"

#include <ocam/cad/Features.hpp>
#include <ocam/cad/SubShape.hpp>
#include <ocam/document/Generate.hpp>
#include <ocam/document/ProjectIo.hpp>

#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_floating_point.hpp>

#include <algorithm>
#include <cmath>
#include <filesystem>
#include <limits>
#include <string>
#include <utility>

using namespace ocam;
using namespace ocam::document;
using namespace ocam::fixtures::hole_ends;
using Catch::Matchers::WithinAbs;

namespace {

struct Fixture {
    Document doc;
    Uuid modelId;
    Uuid setupId;
    CancelToken cancel;
    NullProgress progress;

    Fixture() {
        modelId = ::ocam::test::edit(doc).importModel(
            std::filesystem::path(OCAM_FIXTURE_DIR) / "hole_ends.step", cancel, progress);
        setupId = ::ocam::test::edit(doc).addSetup(modelId);
    }

    /// The operation `type` on the hole at `x`, and the lowest its tool goes, in the model's Z.
    double lowest(const std::string& type, tooling::Tool tool, double x, Json parameters) {
        tool = testing::withPreset(std::move(tool));
        const cad::Model& model = *doc.model(modelId);
        Operation op;
        op.name = type;
        op.type = type;
        op.toolId = tool.id;
        op.presetId = tool.presets.front().id;
        op.parameters = std::move(parameters);
        op.heights = defaultHeights(op);
        for (const cad::Hole& h : cad::findHoles(model)) {
            if (std::abs(h.entry.x() - x) < 1e-6 && std::abs(h.diameter - kDiameter) < 1e-6) {
                const int face = h.faces.front();
                op.geometry = {{modelId, cad::SubShapeType::Face, face,
                                cad::signatureOf(model, cad::SubShapeType::Face, face)}};
            }
        }
        REQUIRE_FALSE(op.geometry.empty());
        ::ocam::test::edit(doc).modify("op", [&](Project& p) {
            p.tools.tools = {tool};
            p.findSetup(setupId)->operations.clear();
            p.findSetup(setupId)->operations.push_back(op);
        });
        const Setup* owner = nullptr;
        const Operation* added = doc.project().findOperation(op.id, &owner);
        const toolpath::Toolpath tp = generateToolpath(doc, *owner, *added, cancel, progress);
        double z = std::numeric_limits<double>::infinity();
        for (const toolpath::Move& m : tp.moves) {
            z = std::min(z, m.end.z());
        }
        for (const toolpath::DrillCycle& c : tp.cycles) {
            z = std::min(z, c.bottomZ);
        }
        return z + owner->wcs.origin.z();
    }
};

tooling::Tool drill() {
    return tooling::makeDrill(1, 6.0, degToRad(118.0), 60.0, 100.0);
}

} // namespace

TEST_CASE("new drilling and boring operations stop at the hole's bottom", "[document][holes]") {
    Fixture f;
    const tooling::Tool mill = tooling::makeFlatEndMill(2, 5.0, 25.0, 60.0);
    for (const auto& [x, bottom] : {std::pair{kThroughX, 0.0}, std::pair{kSlotX0, kSlotFloor},
                                    std::pair{kUnderX, kUnderTop}}) {
        CAPTURE(x);
        CHECK_THAT(f.lowest("drill", drill(), x, Json::object()), WithinAbs(bottom, 1e-6));
        CHECK_THAT(f.lowest("bore", mill, x, Json::object()), WithinAbs(bottom, 1e-6));
    }
}

TEST_CASE("a breakthrough goes through a hole, not into a floor", "[document][holes]") {
    Fixture f;
    const tooling::Tool mill = tooling::makeFlatEndMill(2, 5.0, 25.0, 60.0);
    tooling::Tool tap = tooling::makeDefaultTool(tooling::ToolType::Tap, 3, 8.0);
    tap.mill.threadPitch = 1.25;
    tap.mill.fluteLength = 40.0;
    const Json past{{"breakthrough", 1.5}};
    for (const auto& [type, tool] :
         {std::pair<std::string, tooling::Tool>{"drill", drill()}, {"bore", mill}, {"tap", tap}}) {
        CAPTURE(type);
        for (const auto& [x, bottom] :
             {std::pair{kThroughX, -1.5}, std::pair{kUnderX, kUnderTop - 1.5},
              std::pair{kLedgeX, -1.5}, std::pair{kSlotX0, kSlotFloor},
              std::pair{kSlotX1, kSlotFloor}, std::pair{kHalfX, kHalfFloor}}) {
            CAPTURE(x);
            CHECK_THAT(f.lowest(type, tool, x, past), WithinAbs(bottom, 1e-6));
        }
    }
}

TEST_CASE("operations saved with the earlier depths keep them, in their fields",
          "[document][io][legacy][holes]") {
    Project p;
    Setup s;
    for (const auto& [type, parameters] :
         {std::pair<std::string, Json>{"drill", Json::object()},
          {"drill", Json{{"depth_mode", "tip"}, {"breakthrough", 0.0}}},
          {"bore", Json::object()},
          {"bore", Json{{"breakthrough", 2.0}}},
          {"tap", Json::object()},
          // A null is not set.
          {"drill", Json{{"depth_mode", nullptr}, {"breakthrough", nullptr}}},
          {"drill", Json{{"depth_mode", "tip"}, {"breakthrough", nullptr}}},
          {"bore", Json{{"breakthrough", nullptr}}}}) {
        Operation op;
        op.type = type;
        op.name = type;
        op.parameters = parameters;
        s.operations.push_back(op);
    }
    p.setups.push_back(s);
    Json saved = toJson(p);
    // This version's own files say what they mean.
    const auto same = projectFromJson(saved).setups[0].operations;
    for (std::size_t k = 0; k < same.size(); ++k) {
        CHECK(same[k].parameters == p.setups[0].operations[k].parameters);
    }
    for (const int version : {4, 5}) {
        CAPTURE(version);
        saved["version"] = version;
        const auto ops = projectFromJson(saved).setups[0].operations;
        CHECK(ops[0].parameters == Json{{"breakthrough", 1.0},
                                        {"cycle", kEarlierAutomaticCycle}, // DL-0141
                                        {"depth_mode", "full_diameter"}});
        CHECK(ops[1].parameters == Json{{"breakthrough", 0.0},
                                        {"cycle", kEarlierAutomaticCycle},
                                        {"depth_mode", "tip"}});
        CHECK(ops[2].parameters == Json{{"breakthrough", 0.5}});
        CHECK(ops[3].parameters == Json{{"breakthrough", 2.0}});
        CHECK(ops[4].parameters == Json::object());
        CHECK(ops[5].parameters == ops[0].parameters);
        CHECK(ops[6].parameters == Json{{"breakthrough", 1.0},
                                        {"cycle", kEarlierAutomaticCycle},
                                        {"depth_mode", "tip"}});
        CHECK(ops[7].parameters == Json{{"breakthrough", 0.5}});
    }
}
