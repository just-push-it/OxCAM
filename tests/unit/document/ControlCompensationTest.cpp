// SPDX-FileCopyrightText: OxCAM contributors
// SPDX-License-Identifier: GPL-3.0-or-later
//
// Milling with the control's cutter compensation, simulated as the control cuts it (DL-0136).

#include "DocumentProbe.hpp"
#include "FixtureSpecs.hpp"
#include "TestProject.hpp"

#include <ocam/cad/Features.hpp>
#include <ocam/document/Generate.hpp>
#include <ocam/document/Simulate.hpp>
#include <ocam/sim/Compare.hpp>

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <cmath>
#include <filesystem>
#include <string>
#include <tuple>
#include <vector>

using namespace ocam;
using namespace ocam::document;
using Catch::Approx;

namespace {

using namespace fixtures::block_pocket;

/// The block with its pocket: faced, pocketed, the pocket's wall and the outside finished with a
/// 6 mm end mill.
struct Block {
    CancelToken cancel;
    NullProgress progress;
    Document doc;
    Uuid modelId;
    Uuid setupId;
    Uuid outside;
    Uuid wall;

    Block() {
        modelId = ::ocam::test::edit(doc).importModel(
            std::filesystem::path(OCAM_FIXTURE_DIR) / "block_pocket.step", cancel, progress);
        setupId = ::ocam::test::edit(doc).addSetup(modelId);
        const tooling::Tool tool =
            testing::withPreset(tooling::makeFlatEndMill(1, 6.0, 35.0, 50.0));
        ::ocam::test::edit(doc).modify("setup", [&](Project& p) {
            p.tools.tools.push_back(tool);
            const ShapeRef floor = faceAt(kHeight - kPocketDepth);
            add(p, "facing", {}, Json::object(), 0.0);
            add(p, "pocket2d", {floor},
                Json{{"multiple_step_downs", true}, {"stock_to_leave_xy", 0.5}}, 5.0);
            wall = add(p, "contour2d", {floor}, Json::object(), 0.0);
            outside = add(p, "contour2d", {faceAt(0.0)}, Json{{"multiple_step_downs", true}}, 10.0);
        });
    }

    ShapeRef faceAt(double height) const {
        const cad::Model& model = *doc.model(modelId);
        for (const auto& f : cad::findPlanarFaces(model)) {
            if (std::abs(f.height - height) < 1e-6) {
                return {modelId, cad::SubShapeType::Face, f.face,
                        cad::signatureOf(model, cad::SubShapeType::Face, f.face)};
            }
        }
        FAIL("no face at " << height);
        return {};
    }

    Uuid add(Project& p, const std::string& type, std::vector<ShapeRef> geometry, Json params,
             double ap) {
        Operation op;
        op.name = type;
        op.type = type;
        op.toolId = p.tools.tools.front().id;
        op.presetId = p.tools.tools.front().presets.front().id;
        op.geometry = std::move(geometry);
        op.parameters = std::move(params);
        if (ap > 0.0) {
            op.presetOverrides = testing::stepDown(ap);
        }
        p.findSetup(setupId)->operations.push_back(op);
        return op.id;
    }

    void set(const std::string& key, const Json& value) {
        ::ocam::test::edit(doc).modify("set", [&](Project& p) {
            for (const Uuid& id : {wall, outside}) {
                p.findOperation(id)->parameters[key] = value;
            }
        });
    }

    SetupSimulation simulate() {
        SimulationOptions options;
        options.resolution = 0.2;
        SetupSimulation sim = simulateSetup(doc, setupId, options, cancel, progress);
        for (const auto& op : sim.operations) {
            INFO(op.name << ": " << op.error);
            REQUIRE(op.error.empty());
            CHECK(op.rotary.angles.size() == op.toolpath.moves.size());
        }
        REQUIRE(sim.comparison);
        return sim;
    }
};

} // namespace

TEST_CASE("a contour compensated in the control simulates as the control cuts it",
          "[document][simulate][compensation]") {
    Block b;
    b.set("lead_length", 4.0);
    b.set("vertical_lead_in", 0.0);
    b.set("vertical_lead_out", 0.0);
    for (const char* direction : {"climb", "conventional"}) {
        INFO(direction);
        b.set("direction", direction);
        b.set("compensation", "computer");
        const SetupSimulation computer = b.simulate();
        b.set("compensation", "control");
        const SetupSimulation control = b.simulate();
        // The program is the wall itself; the tool's centre keeps its radius off it.
        const auto program =
            generateToolpath(b.doc, *b.doc.project().findSetup(b.setupId),
                             *b.doc.project().findOperation(b.wall), b.cancel, b.progress);
        CHECK(program.compensation != toolpath::Compensation::None);
        CHECK(control.operations[2].toolpath.compensation == toolpath::Compensation::None);
        CHECK_FALSE(control.comparison->hasGouges());
        CHECK(control.comparison->maxExcess == Approx(computer.comparison->maxExcess).margin(0.05));
        CHECK(control.finalStock().volume() ==
              Approx(computer.finalStock().volume()).epsilon(0.001));
        for (const auto& op : control.operations) {
            CHECK(op.collisions.empty());
        }
    }
}

TEST_CASE("a compensated contour without a lead line gouges in the simulation as on the machine",
          "[document][simulate][compensation]") {
    // The lead-in arc brings the centre on to the wall before G41 comes on along it.
    Block b;
    b.set("compensation", "control");
    const SetupSimulation sim = b.simulate();
    CHECK(sim.comparison->hasGouges());
    // At the leads only: far less than the tool's radius all the way round.
    const double allRound = 2.0 * (kLength + kWidth) * 3.0 * kHeight;
    CHECK(sim.comparison->gougeVolume > 0.01 * allRound);
    CHECK(sim.comparison->gougeVolume < 0.5 * allRound);
}

TEST_CASE("rest machining starts from the stock the control's compensation leaves",
          "[document][simulate][compensation][rest]") {
    Block b;
    b.set("lead_length", 4.0);
    const auto stockAfterContours = [&] {
        Uuid last;
        ::ocam::test::edit(b.doc).modify("rest", [&](Project& p) {
            last = b.add(p, "contour2d", {b.faceAt(0.0)}, Json::object(), 0.0);
        });
        const double volume =
            stockBeforeOperation(b.doc, *b.doc.project().findSetup(b.setupId), last, 0.2, b.cancel,
                                 b.progress, Transform3::Identity())
                .stock.volume();
        ::ocam::test::edit(b.doc).modify(
            "remove", [&](Project& p) { p.findSetup(b.setupId)->operations.pop_back(); });
        return volume;
    };
    const double computer = stockAfterContours();
    b.set("compensation", "control");
    CHECK(stockAfterContours() == Approx(computer).epsilon(0.002));
}

TEST_CASE("the next setup's stock is the one the control's compensation leaves",
          "[document][simulate][compensation][setups]") {
    Block b;
    b.set("lead_length", 4.0);
    const Uuid second = ::ocam::test::edit(b.doc).addSetup(b.modelId);
    ::ocam::test::edit(b.doc).modify("second", [&](Project& p) {
        p.findSetup(second)->stock.kind = StockKind::FromSetup;
        p.findSetup(second)->stock.sourceSetup = b.setupId;
    });
    SimulationOptions options;
    options.resolution = 0.2;
    const double computer =
        simulateSetup(b.doc, second, options, b.cancel, b.progress).initialStock.volume();
    b.set("compensation", "control");
    CHECK(simulateSetup(b.doc, second, options, b.cancel, b.progress).initialStock.volume() ==
          Approx(computer).epsilon(0.002));
}

TEST_CASE("a tilted contour compensated in the control simulates the same after reopening",
          "[document][simulate][compensation][rest]") {
    // The pocket on the front of the block, and its wall without a lead line: G41 comes on along
    // the wall, not on the lead-in arc that the tilt breaks into lines.
    Block b;
    b.set("compensation", "control");
    Uuid last;
    ::ocam::test::edit(b.doc).modify("tilt", [&](Project& p) {
        p.models.front().placement = {Vec3::Zero(), Vec3::UnitX(), -Vec3::UnitY()};
        Setup& s = *p.findSetup(b.setupId);
        s.machine = "generic-4axis-vmc";
        std::erase_if(s.operations, [&](const Operation& op) { return op.id != b.wall; });
        last = b.add(p, "contour2d", {b.faceAt(kHeight - kPocketDepth)}, Json::object(), 0.0);
        for (Operation& op : s.operations) {
            op.orientation = ToolOrientation::fromAngles({degToRad(90.0), 0.0, 0.0});
        }
    });
    const auto results = [&](const Document& doc) {
        SimulationOptions options;
        options.resolution = 0.2;
        options.lastOperation = b.wall;
        SetupSimulation sim = simulateSetup(doc, b.setupId, options, b.cancel, b.progress);
        INFO(sim.operations.front().error);
        REQUIRE(sim.operations.front().error.empty());
        const Setup& setup = *doc.project().findSetup(b.setupId);
        const Operation& wall = *doc.project().findOperation(b.wall);
        const double rest = stockBeforeOperation(doc, setup, last, 0.2, b.cancel, b.progress,
                                                 operationFrame(*doc.project().findOperation(last)))
                                .stock.volume();
        return std::tuple(*cachedToolpath(doc, setup, wall, b.cancel, b.progress),
                          sim.operations.front().toolpath, sim.finalStock().volume(), rest);
    };
    const auto before = results(b.doc);
    CHECK(std::get<0>(before).compensation != toolpath::Compensation::None);
    CHECK(std::ranges::any_of(std::get<0>(before).moves,
                              [](const toolpath::Move& m) { return m.ofArc; }));
    const std::filesystem::path path =
        std::filesystem::temp_directory_path() / "ocam_tilted_compensation.ocam";
    b.doc.save(path);
    {
        const auto after = results(Document::open(path));
        CHECK(std::get<0>(after) == std::get<0>(before));
        CHECK(std::get<1>(after).moves == std::get<1>(before).moves);
        CHECK(std::get<2>(after) == std::get<2>(before));
        CHECK(std::get<3>(after) == std::get<3>(before));
    }
    std::filesystem::remove(path);
}
