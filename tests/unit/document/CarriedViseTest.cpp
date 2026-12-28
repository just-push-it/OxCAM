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
#include <ocam/document/Wcs.hpp>
#include <ocam/document/Workholding.hpp>
#include <ocam/foundation/Error.hpp>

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

TEST_CASE("the vise follows a sketch and a pattern in the earlier setup",
          "[document][workholding][carried-vise]") {
    TurnedOver f;
    const auto keyOf = [&] {
        return toolpathInputKey(f.doc, f.setup(), f.setup().operations.front());
    };
    SECTION("the sketch an earlier operation stays in, and the workholding it keeps clear of") {
        Sketch sketch;
        sketch.name = "Boundary";
        f.edit([&](Project& p) {
            p.sketches.push_back(sketch);
            p.findSetup(f.first)->operations.back().boundarySketch = sketch.id;
        });
        const std::string before = keyOf();
        f.edit([&](Project& p) {
            SketchEntity point;
            point.id = 1;
            point.at = Vec2(1, 2);
            p.sketches.back().entities.push_back(point);
        });
        const std::string moved = keyOf();
        CHECK(moved != before);
        f.edit([&](Project& p) {
            // Its own workholding, apart from the second setup's.
            WorkholdingTemplate other =
                *p.findWorkholding(p.findSetup(f.first)->workholding->templateId);
            other.id = Uuid::generate();
            p.workholdings.push_back(other);
            p.findSetup(f.first)->workholding->templateId = other.id;
        });
        const std::string apart = keyOf();
        f.edit([&](Project& p) { p.workholdings.back().holdings.front().gripDepth += 1.0; });
        CHECK(keyOf() != apart);
    }
    SECTION("a zero on the vise, when the copies of an earlier operation move") {
        OperationFolder folder;
        folder.pattern = OperationPattern{};
        folder.pattern->first.axis = PatternAxis::Y;
        folder.pattern->first.flip = true; // into the side the fixed jaw closes on
        folder.pattern->first.spacing = 2.0;
        f.edit([&](Project& p) {
            Setup& s = *p.findSetup(f.first);
            s.folders.push_back(folder);
            s.operations.back().folder = folder.id;
            WcsOrigin on;
            on.from = OriginFrom::FixtureBox;
            on.box = {1, 0, 2};
            p.findSetup(f.second)->originFrom = on;
        });
        const double opening = setupWorkholdingPose(f.doc, f.setup())->opening;
        CHECK_THAT(opening, WithinAbs(58.0, kNear));
        const Vec3 zero = f.setup().wcs.origin;
        f.edit(
            [&](Project& p) { p.findSetup(f.first)->folders.back().pattern->first.spacing = 5.0; });
        CHECK_THAT(setupWorkholdingPose(f.doc, f.setup())->opening, WithinAbs(55.0, kNear));
        const auto resolved = resolveWcsOrigin(f.doc, f.setup());
        CHECK_THAT((*resolved - f.setup().wcs.origin).norm(), WithinAbs(0.0, kNear));
        CHECK((f.setup().wcs.origin - zero).norm() > 1.0);
    }
}

TEST_CASE("the vise stays on the part when the second setup's zero moves",
          "[document][workholding][carried-vise]") {
    TurnedOver f;
    const auto inProject = [&] {
        std::vector<Vec3> at;
        const auto pose = setupWorkholdingPose(f.doc, f.setup());
        for (const PosedPart& part : pose->parts) {
            at.push_back(f.setup().wcs.toParent() * part.toWcs.translation());
        }
        return at;
    };
    const std::vector<Vec3> before = inProject();
    f.edit([&](Project& p) { p.findSetup(f.second)->wcs.origin = Vec3(50, 35, 4); });
    const std::vector<Vec3> after = inProject();
    REQUIRE(after.size() == before.size());
    for (std::size_t k = 0; k < after.size(); ++k) {
        CHECK_THAT((after[k] - before[k]).norm(), WithinAbs(0.0, kNear));
    }
}

TEST_CASE("working out what a vise closes on can be cancelled",
          "[document][workholding][carried-vise]") {
    TurnedOver f;
    f.doc.toolpathCache().clear();
    CancelToken cancelled;
    cancelled.requestCancel();
    CHECK_THROWS_AS(workOutCarriedStock(f.doc, f.setup(), cancelled), OperationCancelled);
    CHECK(waitsForCarriedStock(f.doc, f.setup()));
    CHECK_FALSE(shownStockLeft(f.doc, f.setup(), true));
    workOutCarriedStock(f.doc, f.setup(), f.cancel);
    CHECK_FALSE(waitsForCarriedStock(f.doc, f.setup()));
    // What views draw: the sides as milled, out to where the block still is under them.
    const auto left = shownStockLeft(f.doc, f.setup(), true);
    REQUIRE(left);
    CHECK(left->stock);
    CHECK_FALSE(shownStockLeft(f.doc, *f.doc.project().findSetup(f.first)));
}

TEST_CASE(
    "whatever an earlier setup's cuts depend on reaches the toolpaths and the zero of the next",
    "[document][workholding][carried-vise]") {
    TurnedOver f;
    machine::Machine own = *findMachineFor(f.doc.project(), f.setup());
    own.id = "own";
    LatheFitting centre;
    centre.name = "Centre";
    f.edit([&](Project& p) {
        p.machines.push_back(own);
        p.fittings.push_back(centre);
        p.variables.push_back({"deep", "-25", ""});
        Setup& s = *p.findSetup(f.first);
        s.machine = own.id;
        s.operations.back().formulas["heights.bottom"] = "#deep";
        tooling::Holder holder;
        holder.name = "Holder";
        holder.profile = geom2d::Polyline::fromPoints({{0, 0}, {20, 0}, {20, 50}, {0, 50}}, false);
        p.tools.holders.push_back(holder);
        p.tools.tools.front().holderId = holder.id;
        WcsOrigin on;
        on.from = OriginFrom::FixtureBox;
        on.box = {1, 0, 2};
        p.findSetup(f.second)->originFrom = on;
    });
    CHECK_THAT(setupWorkholdingPose(f.doc, f.setup())->opening, WithinAbs(60.0, kNear));
    struct Case {
        const char* name;
        std::function<void(Project&)> change;
        double opening;
    };
    const auto sides = [&](Project& p) -> Operation& {
        return p.findSetup(f.first)->operations.back();
    };
    const std::vector<Case> cases{
        // 10 deep is less than the 12 the second setup's jaws hold: the block's width is left.
        {"a height",
         [&](Project& p) {
             sides(p).formulas.clear();
             sides(p).heights.bottom.offset = -10.0;
         },
         80.0},
        {"a variable that is gone", [&](Project& p) { p.variables.clear(); }, 80.0},
        {"a variable's value", [&](Project& p) { p.variables.front().value = "-10"; }, 80.0},
        {"stock to leave", [&](Project& p) { sides(p).parameters["stock_to_leave_xy"] = 1.0; },
         62.0},
        {"the first setup's stock",
         [&](Project& p) {
             sides(p).enabled = false;
             p.findSetup(f.first)->stock.offsetSide = 12.0;
         },
         84.0},
        {"the tool", [&](Project& p) { p.tools.tools.front().stickout = 70.0; }, 60.0},
        {"its holder",
         [&](Project& p) {
             p.tools.holders.front().profile =
                 geom2d::Polyline::fromPoints({{0, 0}, {21, 0}, {21, 50}, {0, 50}}, false);
         },
         60.0},
    };
    for (const Case& c : cases) {
        DYNAMIC_SECTION(c.name) {
            const std::string before =
                toolpathInputKey(f.doc, f.setup(), f.setup().operations.front());
            f.edit(c.change);
            CHECK(toolpathInputKey(f.doc, f.setup(), f.setup().operations.front()) != before);
            CHECK_THAT(setupWorkholdingPose(f.doc, f.setup())->opening,
                       WithinAbs(c.opening, kNear));
            const auto measured = resolveWcsOrigin(f.doc, f.setup());
            REQUIRE(measured);
            CHECK_THAT((*measured - f.setup().wcs.origin).norm(), WithinAbs(0.0, kNear));
        }
    }
    // What only refuses or trims an earlier toolpath: the key alone.
    f.edit([&](Project& p) { p.findSetup(f.second)->originFrom.reset(); });
    const auto changes = [&](const std::function<void(Project&)>& change) {
        const std::string before = toolpathInputKey(f.doc, f.setup(), f.setup().operations.front());
        f.edit(change);
        return toolpathInputKey(f.doc, f.setup(), f.setup().operations.front()) != before;
    };
    SECTION("the machine a tilted operation runs on") {
        f.edit([&](Project& p) { sides(p).orientation = ToolOrientation{}; });
        CHECK(changes([](Project& p) { p.machines.front().axes.front().max += 10.0; }));
    }
    SECTION("the tailstock's centre") {
        f.edit([&](Project& p) {
            LatheTailstock t;
            t.centre = p.fittings.front().id;
            p.findSetup(f.first)->tailstock = t;
        });
        CHECK(changes([](Project& p) { p.fittings.front().sha256 = std::string(64, 'a'); }));
    }
}
