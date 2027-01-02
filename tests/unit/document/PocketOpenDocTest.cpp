// SPDX-FileCopyrightText: OxCAM contributors
// SPDX-License-Identifier: GPL-3.0-or-later
//
// 2D pockets on a part whose floors run out of its sides, or have a radius or chamfer at the foot
// of their walls (#660, DL-0152), each simulated against the part. And what 2D pockets of earlier
// projects open with.

#include "DocumentProbe.hpp"
#include "FixtureSpecs.hpp"
#include "TestProject.hpp"

#include <ocam/cad/Features.hpp>
#include <ocam/cad/FloorRim.hpp>
#include <ocam/cad/SubShape.hpp>
#include <ocam/document/Generate.hpp>
#include <ocam/document/ProjectIo.hpp>
#include <ocam/document/Simulate.hpp>
#include <ocam/toolpath/Toolpath.hpp>

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>
#include <fmt/format.h>
#include <fmt/ranges.h>

#include <algorithm>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <limits>
#include <string>
#include <utility>
#include <vector>

using namespace ocam;
using namespace ocam::document;
using Catch::Approx;

namespace {

using namespace fixtures::open_pockets;

struct Fixture {
    Document doc;
    Uuid modelId;
    Uuid setupId;
    Uuid opId;
    CancelToken cancel;
    NullProgress progress;

    explicit Fixture(const tooling::Tool& cutter = tooling::makeFlatEndMill(1, 8.0, 30.0, 70.0),
                     const char* file = "open_pockets.step") {
        modelId = ::ocam::test::edit(doc).importModel(
            std::filesystem::path(OCAM_FIXTURE_DIR) / file, cancel, progress);
        setupId = ::ocam::test::edit(doc).addSetup(modelId);
        const tooling::Tool tool = testing::withPreset(cutter);
        ::ocam::test::edit(doc).modify("op", [&](Project& p) {
            p.tools.tools.push_back(tool);
            Setup& s = *p.findSetup(setupId);
            s.machine = "generic-3axis";
            s.stock.offsetSide = 4.0;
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

    int faceAt(double height) const {
        for (const auto& f : cad::findPlanarFaces(*doc.model(modelId))) {
            if (std::abs(f.height - height) < 1e-6) {
                return f.face;
            }
        }
        FAIL("no face at " << height);
        return 0;
    }

    ShapeRef face(double height) const {
        const int f = faceAt(height);
        return {modelId, cad::SubShapeType::Face, f,
                cad::signatureOf(*doc.model(modelId), cad::SubShapeType::Face, f)};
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

    /// The pocket simulated: no gouge, no rapid through the stock.
    struct Cut {
        Transform3 toWcs;
        SetupSimulation sim;

        /// The height the stock stands to, in the model.
        double topAt(double x, double y) const {
            const Vec3 at = toWcs * Vec3(x, y, 0.0);
            const sim::DexelGrid& grid = sim.operations.front().stockAfter.grid(2);
            const auto& ray = grid.ray(static_cast<int>((at.x() - grid.u0()) / grid.spacing()),
                                       static_cast<int>((at.y() - grid.v0()) / grid.spacing()));
            return ray.empty() ? -std::numeric_limits<double>::infinity()
                               : static_cast<double>(ray.back().hi) - at.z();
        }

        /// The highest and the lowest it stands between two corners, 0.3 mm in from the edges.
        std::pair<double, double> over(double x0, double y0, double x1, double y1) const {
            std::pair<double, double> out{-std::numeric_limits<double>::infinity(),
                                          std::numeric_limits<double>::infinity()};
            for (double x = x0 + 0.3; x < x1 - 0.25; x += 0.5) {
                for (double y = y0 + 0.3; y < y1 - 0.25; y += 0.5) {
                    const double z = topAt(x, y);
                    out = {std::max(out.first, z), std::min(out.second, z)};
                }
            }
            return out;
        }
    };

    Cut cut() {
        SimulationOptions options;
        options.resolution = 0.2;
        Cut out{modelToWcs(*doc.project().findModel(modelId), *doc.project().findSetup(setupId)),
                simulateSetup(doc, setupId, options, cancel, progress)};
        const OperationSimulation& op = out.sim.operations.front();
        INFO(fmt::format("warnings: {}", fmt::join(op.toolpath.warnings, "; ")));
        CHECK(op.error.empty());
        CHECK(op.collisions.empty());
        REQUIRE(out.sim.comparison);
        CHECK(out.sim.comparison->maxGouge < 0.03);
        return out;
    }
};

constexpr double kFilm = 0.01;

/// `floor` cut out through the opening to the edge of the stock, its full width, and the stock
/// beside that left alone. `x0`..`y1`: the opening and the stock across it.
void checkOpening(const Fixture::Cut& cut, const Box& floor, double x0, double y0, double x1,
                  double y1) {
    INFO("floor at " << floor.floor << ", opening " << x0 << ".." << x1 << ", " << y0 << ".."
                     << y1);
    CHECK(cut.over(x0, y0, x1, y1).first < floor.floor + kFilm);
}

/// The project saved, marked as of format `version` and opened again.
Operation reopened(Document& doc, int version) {
    const auto file = std::filesystem::temp_directory_path() /
                      ("oxcam-pocket-open-" + Uuid::generate().toString() + ".ocam");
    doc.save(file);
    std::string bytes;
    {
        std::ifstream in(file, std::ios::binary);
        bytes.assign(std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>());
    }
    ArchiveContents archive = readArchive(bytes, "project");
    Json project = parseJson(archive.projectJson, "project.json");
    project["version"] = version;
    archive.projectJson = dumpJson(project);
    {
        std::ofstream out(file, std::ios::binary);
        out << writeArchive(archive);
    }
    const Document back = Document::open(file);
    std::filesystem::remove(file);
    return back.project().setups.front().operations.front();
}

} // namespace

TEST_CASE("the open sides and the feet of a floor are told from the model",
          "[document][pocket_open]") {
    const Fixture f;
    const cad::Model& model = *f.doc.model(f.modelId);
    const auto rim = [&](const Box& floor) {
        return cad::floorRim(model, f.faceAt(floor.floor), Transform3::Identity());
    };
    CHECK(rim(kCorner).open.size() == 2);
    CHECK(rim(kChannel).open.size() == 2);
    CHECK(rim(kIsland).open.size() == 1); // not the island
    CHECK(rim(kLower).open.size() == 1);
    CHECK(rim(kClosed).open.empty());
    CHECK(rim(kStep).open.size() == 3);
    for (const Box& sharp : {kCorner, kChannel, kIsland, kLower, kClosed, kStep}) {
        CHECK(rim(sharp).feet.empty());
    }
    // To the side of the block, and the deeper part it goes down to.
    CHECK(rim(kUpper).open.size() == 5);
    CHECK(rim(kUpper).feet.empty());
    CHECK(rim(kFoot).open.empty());
    CHECK(rim(kFoot).feet.size() >= 4);
    CHECK(rim(kFootOpen).open.size() == 3); // the floor's, and the ends of the radius beside it
    CHECK(rim(kFootOpen).feet.size() >= 3);
    CHECK(rim(kChamfer).open.empty());
    CHECK(rim(kChamfer).feet.size() == 4);
}

TEST_CASE("a radius split into two faces is one foot (#660)",
          "[document][generate][pocket_open][pocket_fine]") {
    const tooling::Tool tool = tooling::makeFlatEndMill(1, 8.0, 30.0, 70.0);
    Fixture whole(tool);
    Fixture split(tool, "open_pockets_split.step");
    const auto rim = [](const Fixture& f) {
        return cad::floorRim(*f.doc.model(f.modelId), f.faceAt(kFoot.floor),
                             Transform3::Identity());
    };
    CHECK(rim(split).feet.size() == 2 * rim(whole).feet.size());
    CHECK(rim(split).walls.empty());
    for (Fixture* f : {&whole, &split}) {
        f->edit([](Operation& op) {
            op.parameters["multiple_step_downs"] = false;
            op.parameters["fine_step_down"] = 0.5;
        });
        f->pick({kFoot.floor});
    }
    const Fixture::Cut a = whole.cut();
    const Fixture::Cut b = split.cut();
    for (double in = 0.3; in < kFootRadius + 2.0; in += 0.2) {
        CAPTURE(in);
        CHECK(b.topAt(kFoot.x0 + in, 90) == Approx(a.topAt(kFoot.x0 + in, 90)).margin(0.02));
    }
    CHECK(b.topAt(kFoot.x0 + 0.5, 90) < kFoot.floor + kFootRadius + 0.5);
}

TEST_CASE("open pockets are cut out through their open sides and nowhere else (#660)",
          "[document][generate][pocket_open]") {
    Fixture f;
    const double top = GENERATE(0.0, 2.0); // the stock level with the part, and above it
    const bool steps = GENERATE(false, true);
    ::ocam::test::edit(f.doc).modify(
        "stock", [&](Project& p) { p.findSetup(f.setupId)->stock.offsetTop = top; });
    f.edit([&](Operation& op) {
        op.parameters["multiple_step_downs"] = steps;
        op.presetOverrides = testing::stepDown(4.0);
    });
    CAPTURE(top, steps);
    f.pick({kCorner.floor, kChannel.floor, kIsland.floor, kUpper.floor, kLower.floor, kStep.floor});
    const Fixture::Cut cut = f.cut();
    const double edge = kWidth + 4.0;

    checkOpening(cut, kCorner, -4, -4, kCorner.x1, 20);
    checkOpening(cut, kCorner, -4, -4, 15, kCorner.y1);
    checkOpening(cut, kChannel, kChannel.x0, -4, kChannel.x1, edge);
    checkOpening(cut, kIsland, kIsland.x0, -4, kIsland.x1, 18);
    checkOpening(cut, kUpper, kUpper.x0, 110, kUpper.x1, edge);
    checkOpening(cut, kLower, kLower.x0, 100, kLower.x1, edge);
    checkOpening(cut, kStep, kStep.x0, -4, kLength + 4.0, edge);
    // The stock outside the part between them, and the island, stand as they did.
    const double whole = kTop + top - kFilm;
    for (const auto& [x0, x1] :
         {std::pair{kCorner.x1, kChannel.x0}, {kChannel.x1, kIsland.x0}, {kIsland.x1, 222.0}}) {
        CHECK(cut.over(x0, -4, x1, 0).second > whole);
    }
    CHECK(cut.over(kChannel.x1, kWidth, kUpper.x0, edge).second > whole);
    CHECK(cut.over(kUpper.x1, kWidth, 222, edge).second > whole);
    CHECK(cut.over(-4, kCorner.y1, 0, edge).second > whole);
    CHECK(cut.topAt(kPost[0], kPost[1]) > whole);
    // Nothing goes down into the stock: every one is entered from outside.
    const auto& moves = cut.sim.operations.front().toolpath.moves;
    CHECK(std::none_of(moves.begin(), moves.end(), [](const toolpath::Move& m) {
        return m.feedClass == toolpath::FeedClass::Ramp;
    }));
}

TEST_CASE("a deeper face beside the picked floor keeps its stock (#660)",
          "[document][generate][pocket_open]") {
    Fixture f;              // 8 mm
    f.pick({kUpper.floor}); // not the deeper part in it, which is open at the same side
    const Fixture::Cut cut = f.cut();
    CHECK(cut.over(kUpper.x0, 110, kLower.x0, kWidth + 4.0).first < kUpper.floor + kFilm);
    CHECK(cut.over(kLower.x1, 110, kUpper.x1, kWidth + 4.0).first < kUpper.floor + kFilm);
    CHECK(cut.over(kLower.x0 + 4.0, kLower.y0 + 4.0, kLower.x1 - 4.0, kWidth).second >
          kTop - kFilm);
}

TEST_CASE("a pocket with a radius or chamfer at its foot is cut up to the wall (#660)",
          "[document][generate][pocket_open]") {
    const double corner = GENERATE(0.0, 1.0, 3.0, 4.0); // flat, bull nose, as the foot, ball
    CAPTURE(corner);
    Fixture f(corner == 0.0   ? tooling::makeFlatEndMill(1, 8.0, 30.0, 70.0)
              : corner == 4.0 ? tooling::makeBallEndMill(1, 8.0, 30.0, 70.0)
                              : tooling::makeBullNoseEndMill(1, 8.0, corner, 30.0, 70.0));
    f.edit([&](Operation& op) {
        op.parameters["multiple_step_downs"] = true;
        op.presetOverrides = testing::stepDown(1.0);
        op.presetOverrides.radialDepth = 1.5;
    });
    f.pick({kFoot.floor, kFootOpen.floor, kChamfer.floor});
    const Fixture::Cut cut = f.cut();
    for (const Box& b : {kFoot, kFootOpen, kChamfer}) {
        INFO("floor at " << b.floor);
        // Beside the middle of a wall, where the foot is over: 0.3 mm of a step down of 1 mm.
        const double x = b.x0;
        const double y = 0.5 * (b.y0 + b.y1);
        const double foot = b.floor == kChamfer.floor ? kChamferWidth : kFootRadius;
        // The tool's own corner meets a wall over a chamfer a little higher up.
        const double over = b.floor == kChamfer.floor ? 0.42 * corner : 0.0;
        CHECK(cut.topAt(x + 0.15, y) < b.floor + foot + over + 1.01);
        // Over the foot no more stands than the step down (and the tool's own corner) leaves.
        for (double in = 0.3; in < foot; in += 0.4) {
            const double away = foot - in;
            const double part =
                b.floor == kChamfer.floor ? away : foot - std::sqrt(foot * foot - away * away);
            CHECK(cut.topAt(x + in, y) < b.floor + part + 1.05 + (corner == 1.0 ? 1.0 : 0.0));
        }
    }
    if (corner == 3.0) {
        // The tool's corner is the foot: it cuts all of it with the last level.
        CHECK(cut.topAt(kFoot.x0 + 1.5, 90) ==
              Approx(kFoot.floor + 3.0 - std::sqrt(9.0 - 2.25)).margin(0.12));
    }
    // Out through the opening, the foot's width too.
    CHECK(cut.over(kFootOpen.x0, -4, kFootOpen.x1, 0).first < kFootOpen.floor + 4.1);
}

TEST_CASE("fine step down leaves only small steps over a radius or chamfer at the foot (#660)",
          "[document][generate][pocket_open][pocket_fine]") {
    const double corner = GENERATE(0.0, 1.0, 4.0); // flat, bull nose, ball
    const bool steps = GENERATE(false, true);      // one level at the full depth, or several
    const double leave = GENERATE(0.0, 0.3);
    CAPTURE(corner, steps, leave);
    Fixture f(corner == 0.0   ? tooling::makeFlatEndMill(1, 8.0, 30.0, 70.0)
              : corner == 4.0 ? tooling::makeBallEndMill(1, 8.0, 30.0, 70.0)
                              : tooling::makeBullNoseEndMill(1, 8.0, corner, 30.0, 70.0));
    f.edit([&](Operation& op) {
        op.parameters["multiple_step_downs"] = steps;
        op.parameters["fine_step_down"] = 0.5;
        op.parameters["helix_radius"] = 2.0; // the chamfered one's floor is narrow
        op.parameters["stock_to_leave_xy"] = leave;
        op.parameters["stock_to_leave_z"] = leave;
        op.presetOverrides = testing::stepDown(4.0);
    });
    f.pick({kFoot.floor, kFootOpen.floor, kChamfer.floor});
    const Fixture::Cut cut = f.cut(); // without a gouge
    for (const Box& b : {kFoot, kFootOpen, kChamfer}) {
        INFO("floor at " << b.floor);
        const double y = 0.5 * (b.y0 + b.y1);
        const double foot = b.floor == kChamfer.floor ? kChamferWidth : kFootRadius;
        for (double in = leave + 0.3; in < foot; in += 0.4) {
            const double away = foot - in + leave; // the foot, moved out by the stock to leave
            const double part = away >= foot ? foot
                                : b.floor == kChamfer.floor
                                    ? away
                                    : foot - std::sqrt(foot * foot - away * away);
            CAPTURE(in); // a step, and the simulation's own 0.1 mm on a slope
            CHECK(cut.topAt(b.x0 + in, y) <
                  b.floor + leave + part + 0.65 + (corner > 0.0 ? 1.5 : 0.0));
        }
    }
}

TEST_CASE("the last level over a foot with a flat end mill stops where the foot starts (#660)",
          "[document][generate][pocket_open]") {
    Fixture f;
    f.pick({kFoot.floor});
    f.edit([&](Operation& op) { op.parameters["multiple_step_downs"] = false; });
    const Fixture::Cut cut = f.cut();
    CHECK(cut.topAt(kFoot.x0 + kFootRadius + 0.3, 90) == Approx(kFoot.floor).margin(0.01));
    CHECK(cut.topAt(kFoot.x0 + kFootRadius - 0.3, 90) == Approx(kTop).margin(0.01));
}

TEST_CASE("2D pockets of earlier projects keep their allowances, helix and order (#660)",
          "[document][pocket_open][io][legacy]") {
    Fixture f;
    f.pick({kFoot.floor, kFootOpen.floor});
    f.edit([](Operation& op) { op.parameters = Json{{"helix_radius", 2.5}}; });
    SECTION("floors at two heights: by pocket") {
        const Operation op = reopened(f.doc, 15);
        CHECK(op.parameters.at("order") == "pocket");
        CHECK(op.parameters.at("stock_to_leave_xy") == 0.0);
        CHECK(op.parameters.at("stock_to_leave_z") == 0.0);
        CHECK(op.parameters.at("min_helix_radius") == 2.5);
    }
    SECTION("this version's own: nothing changes") {
        CHECK(reopened(f.doc, kProjectVersion).parameters == Json{{"helix_radius", 2.5}});
    }
    SECTION("floors at one height since a model was replaced, by a little: by level") {
        // Picked 0.001 mm apart; the file that replaced the second model has its floor level with
        // the first, near enough to be the same face.
        const Uuid other = ::ocam::test::edit(f.doc).importModel(
            std::filesystem::path(OCAM_FIXTURE_DIR) / "open_pockets.step", f.cancel, f.progress);
        ShapeRef moved = f.face(kIsland.floor);
        moved.modelId = other;
        moved.signature.centroid.z() += 0.001;
        f.edit([&](Operation& op) { op.geometry = {f.face(kIsland.floor), moved}; });
        CHECK(reopened(f.doc, 15).parameters.at("order") == "level");
    }
    SECTION("one floor, or all of them to one height: by level") {
        f.pick({kFoot.floor});
        f.edit([](Operation& op) {
            op.parameters = Json{{"stock_to_leave_xy", nullptr}, {"stock_to_leave_z", 0.2}};
        });
        const Operation one = reopened(f.doc, 15);
        CHECK(one.parameters.at("order") == "level");
        CHECK(one.parameters.at("stock_to_leave_xy") == 0.0);
        CHECK(one.parameters.at("stock_to_leave_z") == 0.2);
        CHECK_FALSE(one.parameters.contains("min_helix_radius"));
        f.edit([](Operation& op) { op.parameters = Json{{"helix_radius_ratio", 1.2}}; });
        const Operation ratio = reopened(f.doc, 5);
        CHECK(ratio.parameters.at("helix_radius") == Approx(4.8));
        CHECK(ratio.parameters.at("min_helix_radius") == Approx(4.8));
        f.pick({kFoot.floor, kFootOpen.floor});
        f.edit(
            [](Operation& op) { op.heights.bottom = {HeightRef::PartBottom, 20.0, std::nullopt}; });
        CHECK(reopened(f.doc, 15).parameters.at("order") == "level");
    }
}
