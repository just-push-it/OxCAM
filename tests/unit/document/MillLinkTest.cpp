// SPDX-FileCopyrightText: OxCAM contributors
// SPDX-License-Identifier: GPL-3.0-or-later
//
// A mill's moves between operations (DL-0099): the simulation plays what the NC program does,
// and checks it.

#include "DocumentProbe.hpp"
#include "FixtureSpecs.hpp"
#include "TestProject.hpp"

#include <ocam/cad/Features.hpp>
#include <ocam/document/PostSetup.hpp>
#include <ocam/document/Simulate.hpp>
#include <ocam/document/SimulationCache.hpp>
#include <ocam/machine/Link.hpp>

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <cmath>
#include <filesystem>
#include <vector>

using namespace ocam;
using namespace ocam::document;
using Kind = machine::LinkStep::Kind;

namespace {

ShapeRef faceAtHeight(const Document& doc, const Uuid& modelId, double height) {
    const cad::Model& model = *doc.model(modelId);
    ShapeRef ref;
    for (const auto& f : cad::findPlanarFaces(model)) {
        if (std::abs(f.height - height) < 1e-6) {
            ref = {modelId, cad::SubShapeType::Face, f.face,
                   cad::signatureOf(model, cad::SubShapeType::Face, f.face)};
        }
    }
    REQUIRE(ref.index > 0);
    return ref;
}

struct Block {
    CancelToken cancel;
    NullProgress progress;
    Document doc;
    Uuid modelId;
    Uuid setupId;
    tooling::Tool big = testing::withPreset(tooling::makeFlatEndMill(1, 10.0, 22.0, 72.0));
    tooling::Tool small = testing::withPreset(tooling::makeFlatEndMill(2, 6.0, 15.0, 57.0));

    Block() {
        modelId = ::ocam::test::edit(doc).importModel(
            std::filesystem::path(OCAM_FIXTURE_DIR) / "block_pocket.step", cancel, progress);
        setupId = ::ocam::test::edit(doc).addSetup(modelId);
        ::ocam::test::edit(doc).modify("tools", [&](Project& p) {
            p.tools.tools.push_back(big);
            p.tools.tools.push_back(small);
        });
    }

    Operation& add(Project& p, const char* type, const tooling::Tool& tool,
                   std::vector<ShapeRef> geometry, Json params, PresetOverrides po = {}) {
        Operation op;
        op.name = type;
        op.type = type;
        op.toolId = tool.id;
        op.presetId = tool.presets.front().id;
        op.geometry = std::move(geometry);
        op.parameters = std::move(params);
        op.presetOverrides = po;
        p.findSetup(setupId)->operations.push_back(op);
        return p.findSetup(setupId)->operations.back();
    }
};

/// The motion of a link in the NC program: from the operation's begin to the move that puts the
/// tool on its toolpath's start.
std::vector<Kind> programLink(const post::NcProgram& program, int operation, const Vec3& start) {
    std::vector<Kind> out;
    bool in = false;
    for (const post::NcInstr& i : program.instrs) {
        if (i.op == post::NcOp::OperationBegin) {
            in = i.operation == operation;
            continue;
        }
        if (!in) {
            continue;
        }
        switch (i.op) {
        case post::NcOp::HomeZ:
            out.push_back(Kind::HomeZ);
            break;
        case post::NcOp::ToolChange:
            out.push_back(Kind::ToolChange);
            break;
        case post::NcOp::Index:
            out.push_back(Kind::Index);
            break;
        case post::NcOp::Rapid:
        case post::NcOp::ToolLength: {
            out.push_back(i.op == post::NcOp::Rapid ? Kind::Rapid : Kind::ToolLength);
            const bool full =
                !std::isnan(i.target.x()) && !std::isnan(i.target.y()) && !std::isnan(i.target.z());
            if (full && (i.target - start).norm() < 1e-9) {
                return out;
            }
            break;
        }
        default:
            break;
        }
    }
    FAIL("the program never reaches the operation's start");
    return out;
}

/// The simulation's steps, the Z move of a tool change and the change itself as one.
std::vector<Kind> simulatedLink(const machine::MillMotion& motion) {
    std::vector<Kind> out;
    for (const machine::MillStep& s : motion.steps) {
        if (s.kind == Kind::ToolChange && !out.empty() && out.back() == Kind::ToolChange) {
            continue;
        }
        out.push_back(s.kind);
    }
    return out;
}

} // namespace

TEST_CASE("a mill's moves between operations are the program's", "[document][simulate][link]") {
    using namespace fixtures::block_pocket;
    Block f;
    ::ocam::test::edit(f.doc).modify("operations", [&](Project& p) {
        f.add(p, "facing", f.big, {}, Json::object());
        f.add(p, "pocket2d", f.small, {faceAtHeight(f.doc, f.modelId, kHeight - kPocketDepth)},
              Json{{"multiple_step_downs", true}}, testing::stepDown(5.0));
        f.add(p, "contour2d", f.big, {faceAtHeight(f.doc, f.modelId, 0.0)},
              Json{{"bottom_offset", 0.5}, {"multiple_step_downs", true}}, testing::stepDown(10.0));
        // The same tool again: no tool change. Shank / neck off: one level 29.5 deep, past the
        // 22 mm of flute, and Avoid / trim would refuse it (#403). The link is the point here.
        f.add(p, "contour2d", f.big, {faceAtHeight(f.doc, f.modelId, 0.0)},
              Json{{"bottom_offset", 0.5}, {"check_shank", false}}, testing::stepDown(31.0));
    });
    SimulationOptions options;
    options.resolution = 0.5;
    options.compare = false;
    const SetupSimulation sim = simulateSetup(f.doc, f.setupId, options, f.cancel, f.progress);
    REQUIRE(sim.operations.size() == 4);
    const machine::Machine& machine = *sim.machine;
    const machine::MachineModel model = machine::effectiveModel(machine);
    const LoweredSetup lowered =
        lowerSetup(f.doc, f.setupId, machine, post::LowerOptions{}, f.cancel, f.progress);
    REQUIRE(lowered.ok());

    for (std::size_t k = 0; k < sim.operations.size(); ++k) {
        const OperationSimulation& op = sim.operations[k];
        INFO("operation " << k << ": " << op.name << " " << op.error);
        REQUIRE(op.error.empty());
        REQUIRE(op.millMotion);
        REQUIRE(op.mount);
        const machine::MillMotion& motion = *op.millMotion;
        // Every step the program has, in its order.
        CHECK(simulatedLink(motion) ==
              programLink(lowered.program, static_cast<int>(k), op.toolpath.start));
        // It ends with the tool on the toolpath's start and starts where the last one ended.
        const double gauge = sim::gaugeLength(*op.tool);
        CHECK((machine::toolPoseAt(model, motion.steps.back().to, op.mount->carrier, op.mount->wcs,
                                   gauge)
                   .tip -
               op.toolpath.start)
                  .norm() < 1e-6);
        if (k == 0) {
            // From the tool change position, machine Z home.
            CHECK(motion.start.linear.z() == Catch::Approx(machine::homeZ(machine)));
        } else {
            const OperationSimulation& before = sim.operations[k - 1];
            CHECK((machine::toolPoseAt(model, motion.start, op.mount->carrier, op.mount->wcs,
                                       sim::gaugeLength(*before.tool))
                       .tip -
                   before.toolpath.moves.back().end)
                      .norm() < 1e-6);
        }
        // A tool change on the way: up to Z home, the tools swap, the new one comes down.
        const bool change = k < 3;
        CHECK((motion.toolFrom > 0) == change);
        if (change) {
            CHECK(motion.steps[motion.toolFrom - 1].to.linear.z() ==
                  Catch::Approx(machine::homeZ(machine)));
            // The tools swap at once (#172).
            CHECK(motion.steps[motion.toolFrom - 1].duration == 0.0);
        }
        CHECK(motion.duration() > 0.0);
        // Nothing is in the way of these.
        CHECK(std::none_of(op.collisions.begin(), op.collisions.end(),
                           [](const sim::Collision& c) { return !c.during.empty(); }));
    }

    // Kept in the cache.
    const std::string bytes = encodeSimulation(sim, "key");
    const auto back = decodeSimulation(bytes, "key", f.doc, *f.doc.project().findSetup(f.setupId));
    REQUIRE(back);
    for (std::size_t k = 0; k < sim.operations.size(); ++k) {
        CHECK(back->operations[k].millMotion == sim.operations[k].millMotion);
    }
}

TEST_CASE("a collision on the way between operations is reported", "[document][simulate][link]") {
    using namespace fixtures::block_pocket;
    Block f;
    // Stock 10 mm above the part and both operations' rapids 2 mm above the part: the outside
    // contour ends beside the block, the pocket's wall finish starts over the pocket, and going
    // across between them runs through the stock.
    const HeightSetting top{HeightRef::PartTop, 0.0, std::nullopt};
    const HeightSetting retract{HeightRef::PartTop, 1.0, std::nullopt};
    const HeightSetting clearance{HeightRef::PartTop, 2.0, std::nullopt};
    ::ocam::test::edit(f.doc).modify("operations", [&](Project& p) {
        p.findSetup(f.setupId)->stock.offsetTop = 10.0;
        for (const double floor : {0.0, kHeight - kPocketDepth}) {
            // Shank / neck off: the outside is 40 deep in one level, past the 22 mm of flute,
            // and Avoid / trim would refuse it (#403). The link between them is the point here.
            Operation& op = f.add(p, "contour2d", f.big, {faceAtHeight(f.doc, f.modelId, floor)},
                                  Json{{"check_shank", false}}, testing::stepDown(40.0));
            op.heights.top = top;
            op.heights.retract = retract;
            op.heights.clearance = clearance;
        }
    });
    SimulationOptions options;
    options.resolution = 0.5;
    options.compare = false;
    const SetupSimulation sim = simulateSetup(f.doc, f.setupId, options, f.cancel, f.progress);
    REQUIRE(sim.operations.size() == 2);
    for (const auto& op : sim.operations) {
        INFO(op.name << ": " << op.error);
        REQUIRE(op.error.empty());
    }
    const OperationSimulation& wall = sim.operations[1];
    REQUIRE(wall.millMotion);
    const auto between = std::find_if(wall.collisions.begin(), wall.collisions.end(),
                                      [](const sim::Collision& c) { return !c.during.empty(); });
    REQUIRE(between != wall.collisions.end());
    CHECK(between->during == machine::toString(Kind::Rapid));
    CHECK(between->kind == sim::CollisionKind::Rapid);
    CHECK(between->firstMove == 0);
}
