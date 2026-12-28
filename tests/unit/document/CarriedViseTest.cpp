// SPDX-FileCopyrightText: OxCAM contributors
// SPDX-License-Identifier: GPL-3.0-or-later
//
// A vise in a later mill setup closes on what the earlier setups left between its jaws (DL-0150,
// #615): a block milled to size on its four sides and faced, then turned over.

#include "DocumentProbe.hpp"
#include "FixtureSpecs.hpp"
#include "TestProject.hpp"

#include <ocam/cad/Features.hpp>
#include <ocam/cad/Primitives.hpp>
#include <ocam/cad/SubShape.hpp>
#include <ocam/document/Commands.hpp>
#include <ocam/document/Generate.hpp>
#include <ocam/document/PostSetup.hpp>
#include <ocam/document/Simulate.hpp>
#include <ocam/document/ToolpathCache.hpp>
#include <ocam/document/Workholding.hpp>

#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_floating_point.hpp>

#include <algorithm>
#include <filesystem>

using namespace ocam;
using namespace ocam::document;
using Catch::Matchers::WithinAbs;

namespace {

const std::filesystem::path kFixtures(OCAM_FIXTURE_DIR);
constexpr double kNear = 0.01;

/// A 100 x 60 x 25 part out of a 120 x 80 x 35 block: 10 more on each side, 2 on top, 8 below.
/// The first setup faces the top and mills the four sides; the second turns it over and holds it
/// 12 deep on them, with a 6 mm end mill going round them 18 deep.
struct TurnedOver {
    Document doc;
    Uuid first;
    Uuid second;
    CancelToken cancel;
    NullProgress progress;

    explicit TurnedOver(WorkholdingPackage vise = loadWorkholdingFile(kFixtures / "vise.ocamhold"),
                        int rotation = 90) {
        const auto step = std::filesystem::temp_directory_path() /
                          ("oxcam_carried_vise_" + Uuid::generate().toString() + ".step");
        cad::boxSolid(Vec3::Zero(), Vec3(100, 60, 25)).exportStep(step);
        const Uuid model = ::ocam::test::edit(doc).importModel(step, cancel, progress);
        std::filesystem::remove(step);
        first = ::ocam::test::edit(doc).addSetup(model);
        const tooling::Tool big =
            testing::withPreset(tooling::makeFlatEndMill(1, 16.0, 40.0, 100.0));
        const tooling::Tool small =
            testing::withPreset(tooling::makeFlatEndMill(2, 6.0, 30.0, 75.0));
        const auto face = [&](double z) {
            const cad::Model& m = *doc.model(model);
            ShapeRef out;
            for (const auto& f : cad::findPlanarFaces(m)) {
                if (std::abs(f.height - z) < 1e-6) {
                    out = {model, cad::SubShapeType::Face, f.face,
                           cad::signatureOf(m, cad::SubShapeType::Face, f.face)};
                }
            }
            return out;
        };
        const auto op = [](const char* name, const char* type, const tooling::Tool& tool,
                           std::vector<ShapeRef> geometry, double bottom, double ap) {
            Operation o;
            o.name = name;
            o.type = type;
            o.toolId = tool.id;
            o.presetId = tool.presets.front().id;
            o.geometry = std::move(geometry);
            o.presetOverrides = testing::stepDown(ap);
            o.parameters = Json::object();
            o.heights = defaultHeights(o);
            o.heights.bottom = {HeightRef::Origin, bottom, std::nullopt};
            return o;
        };
        const WorkholdingPackage plain = loadWorkholdingFile(kFixtures / "vise.ocamhold");
        ::ocam::test::edit(doc).modify("First", [&](Project& p) {
            p.tools.tools = {big, small};
            Setup& s = *p.findSetup(first);
            s.originFrom.reset();
            s.wcs.origin = Vec3(0, 0, 25);
            s.stock = Stock{};
            s.stock.kind = StockKind::Box;
            s.stock.size = StockSize::OffsetFromPart;
            s.stock.offsetSide = 10.0;
            s.stock.offsetTop = 2.0;
            s.stock.offsetBottom = 8.0;
            s.operations = {op("Face", "facing", big, {}, 0.0, 2.0),
                            op("Sides", "contour2d", big, {face(25.0)}, -25.0, 25.0)};
        });
        doc.useWorkholding(plain, importWorkholdingBodies(plain, cancel, progress), first);
        ::ocam::test::edit(doc).modify("Vise", [&](Project& p) {
            p.findSetup(first)->workholding->rotation = 90;
            p.findSetup(first)->workholding->gripDepth = 6.0;
        });
        second = ::ocam::test::edit(doc).addSetup(model);
        ::ocam::test::edit(doc).modify("Second", [&](Project& p) {
            Setup& s = *p.findSetup(second);
            s.originFrom.reset();
            s.wcs.origin = Vec3(0, 60, 0);
            s.wcs.zAxis = -Vec3::UnitZ();
            s.stockAxes = StockAxes{Vec3::UnitX(), -Vec3::UnitZ(), std::nullopt};
            s.operations = {op("Round", "contour2d", small, {face(0.0)}, -18.0, 18.0)};
        });
        doc.useWorkholding(vise, importWorkholdingBodies(vise, cancel, progress), second);
        set(Json{{"rotation", rotation}, {"grip_depth", 12.0}});
    }

    void set(const Json& fields) {
        (void)commands::run(doc, "setup.workholding",
                            Json{{"setup", second.toString()}, {"fields", fields}});
    }
    void edit(const std::function<void(Project&)>& change) {
        ::ocam::test::edit(doc).modify("change", change);
    }
    const Setup& setup() const { return *doc.project().findSetup(second); }
    geom3d::Aabb3 body(const std::string& name) const {
        for (const auto& b : fixtureBodiesInWcs(doc, setup())) {
            if (b.name == name) {
                return b.mesh.bounds();
            }
        }
        FAIL("no body " << name);
        return {};
    }
};

/// The fixed jaw against the part's side at Y0, the moving one against that at Y60, their tops 12
/// above the part's faced underside (Z-25).
void checkOnThePart(const TurnedOver& f) {
    CHECK_THAT(f.body("Fixed jaw").max.y(), WithinAbs(0.0, kNear));
    CHECK_THAT(f.body("Moving jaw").min.y(), WithinAbs(60.0, kNear));
    CHECK_THAT(f.body("Fixed jaw").max.z(), WithinAbs(-13.0, kNear));
}

} // namespace

TEST_CASE("a vise in a later setup closes on what the earlier one left",
          "[document][workholding][carried-vise]") {
    TurnedOver f;
    CHECK(closesOnCarriedStock(f.doc.project(), f.setup()));
    CHECK_FALSE(closesOnCarriedStock(f.doc.project(), *f.doc.project().findSetup(f.first)));
    const auto pose = setupWorkholdingPose(f.doc, f.setup());
    REQUIRE(pose);
    // 60, not the 80 the block was, nor the 80 of what is still left above the jaws.
    CHECK_THAT(pose->opening, WithinAbs(60.0, kNear));
    checkOnThePart(f);
    CHECK_THAT(f.body("Fixed jaw").min.x(), WithinAbs(0.0, 1e-6)); // along the jaws as it was

    // The toolpath keeps clear of the jaws there; one generated without a vise runs into them.
    const Operation& round = f.setup().operations.front();
    SimulationOptions options;
    options.compare = false;
    options.resolution = 1.0;
    CHECK(simulateSetup(f.doc, f.second, options, f.cancel, f.progress).fixtureCollisionCount() ==
          0);
    Setup bare = f.setup();
    bare.workholding.reset();
    const toolpath::Toolpath free = generateToolpath(f.doc, bare, round, f.cancel, f.progress);
    options.toolpathFor = [&](const Operation& o) {
        return o.id == round.id ? std::optional(free) : std::nullopt;
    };
    CHECK(simulateSetup(f.doc, f.second, options, f.cancel, f.progress).fixtureCollisionCount() >
          0);

    SECTION("the fixed jaw on the other side") {
        f.set(Json{{"rotation", 270}});
        CHECK_THAT(f.body("Fixed jaw").min.y(), WithinAbs(60.0, kNear));
        CHECK_THAT(f.body("Moving jaw").max.y(), WithinAbs(0.0, kNear));
    }
    SECTION("closing along the part's length") {
        f.set(Json{{"rotation", 0}});
        CHECK_THAT(setupWorkholdingPose(f.doc, f.setup())->opening, WithinAbs(100.0, kNear));
    }
    SECTION("Manual opens to what is typed, its first jaw against the part") {
        f.set(Json{{"jaws", "opening"}, {"opening", 70.0}});
        CHECK(setupWorkholdingPose(f.doc, f.setup())->opening == 70.0);
        CHECK_THAT(f.body("Fixed jaw").max.y(), WithinAbs(0.0, kNear));
        CHECK_THAT(f.body("Moving jaw").min.y(), WithinAbs(70.0, kNear));
    }
    SECTION("a third setup that keeps this vise has it where it is") {
        const Uuid third = ::ocam::test::edit(f.doc).addSetup(f.setup().modelId);
        f.edit([&](Project& p) {
            Setup& s = *p.findSetup(third);
            s.wcs = p.findSetup(f.second)->wcs;
            s.stock.workholdingFromSource = true;
        });
        const Setup& s = *f.doc.project().findSetup(third);
        CHECK(closesOnCarriedStock(f.doc.project(), s));
        CHECK_THAT(setupWorkholdingPose(f.doc, s)->opening, WithinAbs(60.0, kNear));
    }
    SECTION("the first setup's own stock is as before") {
        CHECK_THAT(setupWorkholdingPose(f.doc, *f.doc.project().findSetup(f.first))->opening,
                   WithinAbs(80.0, 1e-9));
    }
}

TEST_CASE("parallels are under the part an earlier setup left",
          "[document][workholding][parallels][carried-vise]") {
    WorkholdingPackage vise = loadWorkholdingFile(kFixtures / "vise.ocamhold");
    WorkholdingDatum bed;
    bed.name = "Bed";
    bed.kind = DatumKind::Typed;
    bed.shape = DatumShape::Plane;
    bed.point = Vec3(0, 45, fixtures::vise::kBaseTop);
    bed.direction = Vec3::UnitZ();
    vise.workholding.datums.push_back(bed);
    vise.workholding.holdings.front().bed = "Bed";
    vise.workholding.parallels = {3.175, {6.35}, 152.4};
    TurnedOver f;
    f.doc.useWorkholding(vise, importWorkholdingBodies(vise, f.cancel, f.progress), f.second);
    f.set(Json{{"parallel_height", 19.05}, {"parallel_thickness", 6.35}});
    CHECK_THAT(f.body("Parallel 1").max.z(), WithinAbs(-25.0, kNear));
    CHECK_THAT(f.body("Parallel 1").min.y(), WithinAbs(0.0, kNear));
    CHECK_THAT(f.body("Parallel 2").max.y(), WithinAbs(60.0, kNear));
}

TEST_CASE("the vise follows a change in the earlier setup",
          "[document][workholding][carried-vise]") {
    TurnedOver f;
    // The zero at the moving jaw's gripping face.
    f.edit([&](Project& p) {
        Setup& s = *p.findSetup(f.second);
        WcsOrigin on;
        on.from = OriginFrom::FixtureBox;
        on.box = {1, 0, 2};
        s.originFrom = on;
    });
    CHECK_FALSE(waitsForCarriedStock(f.doc, f.setup()));
    const auto keyOf = [&] {
        return toolpathInputKey(f.doc, f.setup(), f.setup().operations.front());
    };
    const std::string before = keyOf();
    const double zero = f.setup().wcs.origin.y();
    // The sides left uncut: the block is still 80 wide.
    f.edit([&](Project& p) { p.findSetup(f.first)->operations.back().enabled = false; });
    CHECK(keyOf() != before);
    CHECK_THAT(setupWorkholdingPose(f.doc, f.setup())->opening, WithinAbs(80.0, kNear));
    CHECK_THAT(std::abs(f.setup().wcs.origin.y() - zero), WithinAbs(10.0, kNear));

    // Not worked out yet: shown around the first block, without waiting, until it is.
    f.edit([&](Project& p) { p.findSetup(f.second)->originFrom.reset(); });
    f.edit([&](Project& p) { p.findSetup(f.first)->operations.back().enabled = true; });
    f.doc.toolpathCache().clear();
    CHECK(waitsForCarriedStock(f.doc, f.setup()));
    CHECK_THAT(shownWorkholdingPose(f.doc, f.setup(), true)->opening, WithinAbs(80.0, 1e-9));
    CHECK_THAT(shownWorkholdingPose(f.doc, f.setup())->opening, WithinAbs(60.0, kNear));
    CHECK_FALSE(waitsForCarriedStock(f.doc, f.setup()));
    CHECK_THAT(shownWorkholdingPose(f.doc, f.setup(), true)->opening, WithinAbs(60.0, kNear));
}
