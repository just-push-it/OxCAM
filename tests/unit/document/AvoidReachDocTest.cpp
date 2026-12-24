// SPDX-FileCopyrightText: OxCAM contributors
// SPDX-License-Identifier: GPL-3.0-or-later
//
// Avoid / trim where the tool cannot reach the depth (DL-0114, #402, #403, ADR-0013): holes
// deeper than the drill reaches are left out, and an operation with none left is refused, not
// a program of rapids with an "ok"; a contour deeper than the flutes is cut down to where the
// tool reaches, without re-entries piled at its lead-out, and refused when nothing is left.

#include "DocumentProbe.hpp"
#include "FixtureSpecs.hpp"
#include "TestProject.hpp"

#include <ocam/cad/Features.hpp>
#include <ocam/document/Generate.hpp>
#include <ocam/foundation/Error.hpp>

#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_string.hpp>

#include <algorithm>
#include <cmath>
#include <filesystem>
#include <functional>
#include <limits>

using namespace ocam;
using namespace ocam::document;
using Catch::Matchers::StartsWith;

namespace {

struct Bench {
    Document doc;
    Uuid modelId;
    Uuid setupId;
    Uuid opId;
    CancelToken cancel;
    NullProgress progress;

    Bench(const char* step, tooling::Tool tool, const std::string& type,
          std::vector<ShapeRef> geometry = {}, PresetOverrides overrides = {}) {
        tool = testing::withPreset(std::move(tool));
        modelId = ::ocam::test::edit(doc).importModel(
            std::filesystem::path(OCAM_FIXTURE_DIR) / step, cancel, progress);
        setupId = ::ocam::test::edit(doc).addSetup(modelId);
        ::ocam::test::edit(doc).modify("tool", [&](Project& p) { p.tools.tools.push_back(tool); });
        Operation op;
        op.name = type;
        op.type = type;
        op.toolId = tool.id;
        op.presetId = tool.presets.front().id;
        op.geometry = std::move(geometry);
        op.presetOverrides = overrides;
        opId = op.id;
        ::ocam::test::edit(doc).modify(
            "op", [&](Project& p) { p.findSetup(setupId)->operations.push_back(op); });
    }

    const Setup& setup() const { return *doc.project().findSetup(setupId); }
    const Operation& op() const { return setup().operations.front(); }

    void set(const char* key, const Json& value) {
        ::ocam::test::edit(doc).modify("param", [&](Project& p) {
            p.findSetup(setupId)->operations.front().parameters[key] = value;
        });
    }
    void modifyOp(const std::function<void(Operation&)>& f) {
        ::ocam::test::edit(doc).modify(
            "op", [&](Project& p) { f(p.findSetup(setupId)->operations.front()); });
    }
    void modifyTool(const std::function<void(tooling::Tool&)>& f) {
        ::ocam::test::edit(doc).modify("tool", [&](Project& p) { f(p.tools.tools.front()); });
    }
    toolpath::Toolpath generate() { return generateToolpath(doc, setup(), op(), cancel, progress); }

    /// Selects the model's bottom face (an outside contour of it).
    void selectBottom() {
        const cad::Model& model = *doc.model(modelId);
        ShapeRef ref;
        for (const auto& f : cad::findPlanarFaces(model)) {
            if (std::abs(f.height) < 1e-6) {
                ref = {modelId, cad::SubShapeType::Face, f.face,
                       cad::signatureOf(model, cad::SubShapeType::Face, f.face)};
            }
        }
        REQUIRE(ref.index > 0);
        modifyOp([&](Operation& op) { op.geometry = {ref}; });
    }
};

std::size_t countKind(const toolpath::Toolpath& tp, toolpath::MoveKind kind) {
    return static_cast<std::size_t>(std::count_if(
        tp.moves.begin(), tp.moves.end(), [kind](const auto& m) { return m.kind == kind; }));
}

std::size_t countClass(const toolpath::Toolpath& tp, toolpath::FeedClass c) {
    return static_cast<std::size_t>(std::count_if(tp.moves.begin(), tp.moves.end(),
                                                  [c](const auto& m) { return m.feedClass == c; }));
}

/// The XY extent, and the lowest point, of the cutting moves (FeedClass::Cut).
struct CutExtent {
    double minX = std::numeric_limits<double>::infinity(), maxX = -minX;
    double minY = minX, maxY = -minX, minZ = minX;
};
CutExtent cutExtent(const toolpath::Toolpath& tp, double atZ) {
    CutExtent e;
    for (const auto& run : toolpath::sampleRuns(tp, 0.01)) {
        if (run.feedClass != toolpath::FeedClass::Cut) {
            continue;
        }
        for (const Vec3& q : run.points) {
            e.minZ = std::min(e.minZ, q.z());
            if (std::abs(q.z() - atZ) < 1e-6) {
                e.minX = std::min(e.minX, q.x());
                e.maxX = std::max(e.maxX, q.x());
                e.minY = std::min(e.minY, q.y());
                e.maxY = std::max(e.maxY, q.y());
            }
        }
    }
    return e;
}

} // namespace

TEST_CASE("avoid / trim leaves out holes the drill cannot reach, and refuses when all are (#402)",
          "[document][generate][collisions][reach]") {
    using namespace fixtures::hole_plate;
    // A Ø6 drill of only 4 mm of flute. In the Ø6 drill-point hole, 8 deep, its shank, as wide as
    // the hole, would rub the hole's wall; in the Ø8 flat-bottomed hole, 6 deep, it clears it.
    Bench b("hole_plate.step", tooling::makeDrill(1, kDrillDiameter, kDrillTipAngle, 4.0, 60.0),
            "drill");
    const auto wall = [&](double diameter) {
        const cad::Model& model = *b.doc.model(b.modelId);
        for (const auto& hole : cad::findHoles(model)) {
            if (std::abs(hole.diameter - diameter) < 1e-6) {
                return ShapeRef{
                    b.modelId, cad::SubShapeType::Face, hole.faces.front(),
                    cad::signatureOf(model, cad::SubShapeType::Face, hole.faces.front())};
            }
        }
        FAIL("no hole of diameter " << diameter);
        return ShapeRef{};
    };
    const ShapeRef deep = wall(kDrillDiameter);
    const ShapeRef wide = wall(kFlatDiameter);

    // Both holes: the one out of reach is left out without a word (ADR-0013), the other drilled.
    b.modifyOp([&](Operation& op) { op.geometry = {deep, wide}; });
    b.set("collision_detection", "disabled");
    const toolpath::Toolpath both = b.generate();
    CHECK(countKind(both, toolpath::MoveKind::Cycle) == 2);
    b.set("collision_detection", "avoid");
    const toolpath::Toolpath some = b.generate();
    CHECK(countKind(some, toolpath::MoveKind::Cycle) == 1);
    CHECK(some.warnings == both.warnings);

    // Only the hole out of reach: nothing is left to generate, refused, naming why.
    b.modifyOp([&](Operation& op) { op.geometry = {deep}; });
    CHECK_THROWS_WITH(b.generate(),
                      "Avoid / trim left nothing to cut: the shank would touch the part");
    // Fail refuses it at the cycle; Disabled drills it.
    b.set("collision_detection", "fail");
    CHECK_THROWS_WITH(b.generate(), StartsWith("Shank "));
    b.set("collision_detection", "disabled");
    const toolpath::Toolpath unchecked = b.generate();
    CHECK(countKind(unchecked, toolpath::MoveKind::Cycle) == 1);
    // Long enough flutes: drilled under Avoid / trim, as under Disabled.
    b.set("collision_detection", "avoid");
    b.modifyTool([](tooling::Tool& t) { t.mill.fluteLength = 15.0; });
    const toolpath::Toolpath drilled = b.generate();
    CHECK(countKind(drilled, toolpath::MoveKind::Cycle) == 1);
    CHECK(drilled.moves == unchecked.moves);
}

TEST_CASE("avoid / trim cuts a contour down to the tool's reach, or refuses it (#403)",
          "[document][generate][collisions][reach]") {
    using namespace fixtures::block_pocket;
    // The block's outside, 31 deep from the stock's top (WCS: the part's top at -1, its bottom at
    // -31), with a Ø6 end mill of 10 mm of flute: the shank rubs the wall below a tip at -11.
    SECTION("one level at the bottom: nothing is left to cut") {
        Bench b("block_pocket.step", tooling::makeFlatEndMill(1, 6.0, 10.0, 50.0), "contour2d", {},
                testing::stepDown(40.0));
        b.selectBottom();
        b.set("collision_detection", "disabled");
        const toolpath::Toolpath unchecked = b.generate();
        CHECK(cutExtent(unchecked, -31.0).minZ < -31.0 + 1e-6);
        b.set("collision_detection", "avoid");
        CHECK_THROWS_WITH(b.generate(),
                          "Avoid / trim left nothing to cut: the shank would touch the part");
    }
    SECTION("levels 5 mm apart: cut all the way round down to the reach") {
        Bench b("block_pocket.step", tooling::makeFlatEndMill(1, 6.0, 10.0, 50.0), "contour2d", {},
                testing::stepDown(5.0));
        b.selectBottom();
        b.set("multiple_step_downs", true);
        b.set("collision_detection", "disabled");
        const toolpath::Toolpath unchecked = b.generate();
        const toolpath::Toolpath trimmed = [&] {
            b.set("collision_detection", "avoid");
            return b.generate();
        }();
        // No re-entries piled up at the lead-outs: no ramp the strategy did not make, and about
        // as many moves as the untrimmed toolpath (its lifts over the wall), not thousands.
        CHECK(countClass(trimmed, toolpath::FeedClass::Ramp) <=
              countClass(unchecked, toolpath::FeedClass::Ramp));
        CHECK(trimmed.moves.size() < 2 * unchecked.moves.size());
        // The lowest level the tool reaches goes round the whole block (WCS: X 1 to 101, Y 1 to
        // 61); none is cut below the reach.
        const double lowest = cutExtent(trimmed, 0.0).minZ;
        CHECK(lowest > -11.0 - 1e-6);
        CHECK(lowest < -4.0);
        const CutExtent at = cutExtent(trimmed, lowest);
        CHECK(at.minX < 1.0);
        CHECK(at.maxX > kLength + 1.0);
        CHECK(at.minY < 1.0);
        CHECK(at.maxY > kWidth + 1.0);
    }
}

TEST_CASE("avoid / trim refuses parallel finishing with nothing in reach (#542)",
          "[document][generate][collisions][reach][parallel]") {
    using namespace fixtures::block_pocket;
    // The pocket is 40 x 20 and 10 deep. A Ø28 holder 8 above the tip of a Ø6 ball reaches over
    // its walls from anywhere in it.
    Bench b("block_pocket.step", tooling::makeBallEndMill(1, 6.0, 8.0, 50.0), "parallel3d");
    tooling::HolderDimensions nose;
    nose.noseDiameter = 28.0;
    const tooling::Holder chuck = tooling::makeHolder("chuck", nose);
    ::ocam::test::edit(b.doc).modify("holder",
                                     [&](Project& p) { p.tools.holders.push_back(chuck); });
    b.modifyTool([&](tooling::Tool& t) {
        t.holderId = chuck.id;
        t.stickout = 8.0;
    });
    // All of the part: its top is in reach, the pocket's floor is left out without a word.
    CHECK(cutExtent(b.generate(), -1.0).minZ > -9.0);

    // Only the pocket's floor: nothing is left.
    const cad::Model& model = *b.doc.model(b.modelId);
    ShapeRef floor;
    for (const auto& f : cad::findPlanarFaces(model)) {
        const auto sig = cad::signatureOf(model, cad::SubShapeType::Face, f.face);
        if (std::abs(sig.centroid.z() - 20.0) < 1e-6) {
            floor = {b.modelId, cad::SubShapeType::Face, f.face, sig};
        }
    }
    REQUIRE(floor.index > 0);
    b.modifyOp([&](Operation& op) { op.geometry = {floor}; });
    b.set("boundary", "faces");
    b.set("boundary_tool", "inside");
    CHECK_THROWS_WITH(b.generate(),
                      "Avoid / trim left nothing to cut: the holder would touch the part");
    b.set("collision_detection", "disabled");
    CHECK(cutExtent(b.generate(), -11.0).minZ < -10.99);
}
