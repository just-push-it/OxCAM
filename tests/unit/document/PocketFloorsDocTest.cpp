// SPDX-FileCopyrightText: OxCAM contributors
// SPDX-License-Identifier: GPL-3.0-or-later
//
// A 2D pocket on picked floors at different heights (#510, DL-0132): the simulated stock has
// each floor at its own height, Bottom on the selected geometry moves each by its offset, and any
// other Bottom is one height for all.

#include "DocumentProbe.hpp"
#include "FixtureSpecs.hpp"
#include "TestProject.hpp"

#include <ocam/cad/Features.hpp>
#include <ocam/cad/SubShape.hpp>
#include <ocam/document/Generate.hpp>
#include <ocam/document/Simulate.hpp>
#include <ocam/foundation/Error.hpp>
#include <ocam/toolpath/Toolpath.hpp>

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_string.hpp>
#include <fmt/format.h>
#include <fmt/ranges.h>

#include <algorithm>
#include <cmath>
#include <filesystem>
#include <limits>
#include <vector>

using namespace ocam;
using namespace ocam::document;
using Catch::Approx;
using Catch::Matchers::ContainsSubstring;

namespace {

using namespace fixtures::stepped_pockets;

struct Fixture {
    Document doc;
    Uuid modelId;
    Uuid setupId;
    Uuid opId;
    CancelToken cancel;
    NullProgress progress;

    explicit Fixture(double diameter = 8.0) {
        modelId = ::ocam::test::edit(doc).importModel(
            std::filesystem::path(OCAM_FIXTURE_DIR) / "stepped_pockets.step", cancel, progress);
        setupId = ::ocam::test::edit(doc).addSetup(modelId);
        const tooling::Tool tool =
            testing::withPreset(tooling::makeFlatEndMill(1, diameter, 25.0, 70.0));
        ::ocam::test::edit(doc).modify("op", [&](Project& p) {
            p.tools.tools.push_back(tool);
            Setup& s = *p.findSetup(setupId);
            s.machine = "generic-3axis";
            s.stock.offsetTop = 0.0;
            Operation op;
            op.name = "Pockets";
            op.type = "pocket2d";
            op.toolId = tool.id;
            op.presetId = tool.presets.front().id;
            op.parameters = Json{{"stock_to_leave_xy", 0.0}, {"stock_to_leave_z", 0.0}};
            opId = op.id;
            s.operations.push_back(op);
        });
    }

    ShapeRef face(double height) const {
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

    template <class F> void edit(const F& change) {
        ::ocam::test::edit(doc).modify("edit", [&](Project& p) { change(*p.findOperation(opId)); });
    }

    void pick(const std::vector<double>& heights) {
        std::vector<ShapeRef> refs;
        for (const double height : heights) {
            refs.push_back(face(height));
        }
        edit([&](Operation& op) { op.geometry = refs; });
    }

    toolpath::Toolpath generate() {
        const Setup* owner = nullptr;
        const Operation* op = doc.project().findOperation(opId, &owner);
        return generateToolpath(doc, *owner, *op, cancel, progress);
    }

    /// The lowest the tool feeds with its centre in the model's box `b`, model height.
    double lowestIn(const toolpath::Toolpath& tp, const Box& b) const {
        const Transform3 toModel =
            modelToWcs(*doc.project().findModel(modelId), *doc.project().findSetup(setupId))
                .inverse();
        double z = std::numeric_limits<double>::infinity();
        for (const toolpath::PathRun& run : toolpath::sampleRuns(tp)) {
            for (const Vec3& q : run.points) {
                const Vec3 p = toModel * q;
                if (p.x() > b.x0 && p.x() < b.x1 && p.y() > b.y0 && p.y() < b.y1) {
                    z = std::min(z, p.z());
                }
            }
        }
        return z;
    }
};

const std::vector<double> kFloors{kIsland.floor, kShallow.floor, kDeep.floor, kOuter.floor,
                                  kInner.floor,  kRoundFloor,    kOpen.floor};

} // namespace

TEST_CASE("a 2D pocket cuts each picked floor to its own height (#510)",
          "[document][generate][pocket_floors]") {
    Fixture f;
    f.pick(kFloors);

    for (const bool steps : {false, true}) {
        f.edit([&](Operation& op) {
            op.parameters["multiple_step_downs"] = steps;
            op.presetOverrides = testing::stepDown(4.0);
        });
        INFO("multiple step downs " << steps);
        const toolpath::Toolpath tp = f.generate();
        INFO(fmt::format("warnings: {}", fmt::join(tp.warnings, "; ")));
        CHECK(tp.warnings.empty());
        CHECK(f.lowestIn(tp, kIsland) == Approx(kIsland.floor));
        CHECK(f.lowestIn(tp, {15, 65, 40, 95, 0}) == Approx(kShallow.floor));
        CHECK(f.lowestIn(tp, kDeep) == Approx(kDeep.floor));
        CHECK(f.lowestIn(tp, {92, 52, 98, 98, 0}) == Approx(kOuter.floor));
        CHECK(f.lowestIn(tp, {105, 60, 112, 90, 0}) == Approx(kInner.floor));
        CHECK(f.lowestIn(tp, kInner) == Approx(kRoundFloor));
        CHECK(f.lowestIn(tp, kOpen) == Approx(kOpen.floor));

        SimulationOptions options;
        options.resolution = 0.25;
        const SetupSimulation sim = simulateSetup(f.doc, f.setupId, options, f.cancel, f.progress);
        REQUIRE(sim.operations.size() == 1);
        CHECK(sim.operations.front().error.empty());
        CHECK(sim.operations.front().collisions.empty());
        REQUIRE(sim.comparison);
        CHECK(sim.comparison->maxGouge < 0.05);
        // The stock over the middle of every floor, and over the filleted step's slope: down to
        // the upper floor, no ridge left between the two.
        const Transform3 toWcs = modelToWcs(*f.doc.project().findModel(f.modelId),
                                            *f.doc.project().findSetup(f.setupId));
        const auto topAt = [&](double x, double y) {
            const Vec3 at = toWcs * Vec3(x, y, 0.0);
            const sim::DexelGrid& grid = sim.operations.front().stockAfter.grid(2);
            const auto& ray = grid.ray(static_cast<int>((at.x() - grid.u0()) / grid.spacing()),
                                       static_cast<int>((at.y() - grid.v0()) / grid.spacing()));
            REQUIRE_FALSE(ray.empty());
            return static_cast<double>(ray.back().hi) - at.z();
        };
        CHECK(topAt(20, 20) == Approx(kIsland.floor).margin(0.01));
        CHECK(topAt(kPost[0], kPost[1]) == Approx(kTop).margin(0.01));
        CHECK(topAt(25, 80) == Approx(kShallow.floor).margin(0.01));
        CHECK(topAt(60, 80) == Approx(kDeep.floor).margin(0.01));
        for (const double x : {44.7, 45.3, 46.0, 46.7}) {
            CHECK(topAt(x, 80) < kShallow.floor + 0.01);
        }
        CHECK(topAt(95, 75) == Approx(kOuter.floor).margin(0.01));
        CHECK(topAt(108, 75) == Approx(kInner.floor).margin(0.01));
        CHECK(topAt(kRound[0], kRound[1]) == Approx(kRoundFloor).margin(0.01));
        CHECK(topAt(87, 15) == Approx(kOpen.floor).margin(0.01));
        CHECK(topAt(140, 22) == Approx(kTop).margin(0.01)); // the slot, not picked
    }
}

TEST_CASE("the Bottom height of a 2D pocket on several floors (#510)",
          "[document][generate][heights][pocket_floors]") {
    Fixture f;
    f.pick({kShallow.floor, kDeep.floor, kOpen.floor});
    const Box shallow{15, 65, 40, 95, 0};

    SECTION("Selected geometry and an offset: the offset from each floor") {
        for (const double offset : {-1.0, 0.5}) {
            f.edit([&](Operation& op) {
                op.heights.bottom = {HeightRef::Geometry, offset, std::nullopt};
            });
            const auto tp = f.generate();
            CHECK(f.lowestIn(tp, shallow) == Approx(kShallow.floor + offset));
            CHECK(f.lowestIn(tp, kDeep) == Approx(kDeep.floor + offset));
            CHECK(f.lowestIn(tp, kOpen) == Approx(kOpen.floor + offset));
        }
    }
    SECTION("any other reference: one height, the user's, for every pocket") {
        f.edit([&](Operation& op) {
            op.heights.bottom = {HeightRef::PartBottom, 20.0, std::nullopt};
        });
        const auto tp = f.generate();
        CHECK(f.lowestIn(tp, shallow) == Approx(20.0));
        CHECK(f.lowestIn(tp, kDeep) == Approx(20.0));
        CHECK(f.lowestIn(tp, kOpen) == Approx(20.0));
    }
    SECTION("a floor picked as the Bottom") {
        const ShapeRef bottom = f.face(kDeep.floor);
        f.edit([&](Operation& op) { op.heights.bottom = {HeightRef::Picked, 0.0, bottom}; });
        const auto tp = f.generate();
        CHECK(f.lowestIn(tp, shallow) == Approx(kDeep.floor));
        CHECK(f.lowestIn(tp, kOpen) == Approx(kDeep.floor));
    }
}

TEST_CASE("what a 2D pocket on several floors says and refuses (#510)",
          "[document][generate][pocket_floors]") {
    Fixture f;

    SECTION("a slot the tool does not fit is named; the others are cut") {
        f.pick({kOpen.floor, kSlot.floor});
        const auto tp = f.generate();
        REQUIRE(tp.warnings.size() == 1);
        CHECK_THAT(tp.warnings.front(), ContainsSubstring("does not fit in the pocket at Z -7"));
        CHECK(f.lowestIn(tp, kOpen) == Approx(kOpen.floor));
        CHECK(f.lowestIn(tp, kSlot) > kTop);
    }
    SECTION("a kept toolpath's warning follows the display unit") {
        const auto warningIn = [&](LengthUnit unit) {
            ::ocam::test::edit(f.doc).modify("unit", [&](Project& p) { p.displayUnit = unit; });
            const Setup* owner = nullptr;
            const Operation* op = f.doc.project().findOperation(f.opId, &owner);
            const auto tp = cachedToolpath(f.doc, *owner, *op, f.cancel, f.progress);
            REQUIRE(tp->warnings.size() == 1);
            return tp->warnings.front();
        };
        f.pick({kOpen.floor, kSlot.floor});
        CHECK_THAT(warningIn(LengthUnit::Millimeter), ContainsSubstring(" mm"));
        CHECK_THAT(warningIn(LengthUnit::Inch), ContainsSubstring(" in"));
    }
    SECTION("a face looking down among them") {
        f.pick({kOpen.floor, kDeep.floor, 0.0});
        CHECK_THROWS_WITH(f.generate(), ContainsSubstring("faces away from the tool"));
    }
    SECTION("an edge among them") {
        f.pick({kOpen.floor, kDeep.floor});
        f.edit([&](Operation& op) {
            op.geometry.push_back(
                {f.modelId, cad::SubShapeType::Edge, 1,
                 cad::signatureOf(*f.doc.model(f.modelId), cad::SubShapeType::Edge, 1)});
        });
        CHECK_THROWS_WITH(f.generate(), ContainsSubstring("uses faces only"));
    }
}
