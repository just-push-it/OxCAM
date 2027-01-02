// SPDX-FileCopyrightText: OxCAM contributors
// SPDX-License-Identifier: GPL-3.0-or-later
//
// A 2D contour's outlines each on its own side and, with Bottom on the selected geometry, each to
// its own bottom (#661, DL-0153).

#include "DocumentProbe.hpp"
#include "FixtureSpecs.hpp"
#include "TestProject.hpp"

#include <ocam/cad/Features.hpp>
#include <ocam/document/Generate.hpp>
#include <ocam/document/Simulate.hpp>
#include <ocam/sim/Compare.hpp>

#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers.hpp>
#include <catch2/matchers/catch_matchers_string.hpp>

#include <algorithm>
#include <cmath>
#include <filesystem>
#include <limits>
#include <string>
#include <vector>

using namespace ocam;
using namespace ocam::document;
using Catch::Matchers::ContainsSubstring;
namespace walls = ocam::fixtures::contour_walls;
namespace pockets = ocam::fixtures::stepped_pockets;

namespace {

/// One of the blocks with a 2D contour on it.
struct Part {
    CancelToken cancel;
    NullProgress progress;
    Document doc;
    Uuid modelId;
    Uuid setupId;
    tooling::Tool tool;

    Part(const std::string& step, double diameter)
        : tool(testing::withPreset(tooling::makeFlatEndMill(1, diameter, 35.0, 60.0))) {
        modelId = ::ocam::test::edit(doc).importModel(
            std::filesystem::path(OCAM_FIXTURE_DIR) / step, cancel, progress);
        setupId = ::ocam::test::edit(doc).addSetup(modelId);
        ::ocam::test::edit(doc).modify("tool", [&](Project& p) { p.tools.tools.push_back(tool); });
    }

    const cad::Model& model() const { return *doc.model(modelId); }

    ShapeRef ref(cad::SubShapeType type, int index) const {
        return {modelId, type, index, cad::signatureOf(model(), type, index)};
    }

    /// The flat face looking up at a height, nearest a point.
    ShapeRef floor(double z, double x, double y) const {
        int best = 0;
        double nearest = std::numeric_limits<double>::infinity();
        for (const auto& f : cad::findPlanarFaces(model())) {
            const Vec3 c = cad::signatureOf(model(), cad::SubShapeType::Face, f.face).centroid;
            const double away = std::hypot(c.x() - x, c.y() - y);
            if (std::abs(f.height - z) < 1e-6 && away < nearest) {
                nearest = away;
                best = f.face;
            }
        }
        REQUIRE(best > 0);
        return ref(cad::SubShapeType::Face, best);
    }

    ShapeRef floor(const pockets::Box& box) const {
        return floor(box.floor, 0.5 * (box.x0 + box.x1), 0.5 * (box.y0 + box.y1));
    }

    /// The walls whose centroid is within a box about a point, `half` each way.
    std::vector<ShapeRef> wallsAbout(double x, double y, double halfX, double halfY) const {
        std::vector<ShapeRef> out;
        for (int i = 1; i <= cad::subShapeCount(model(), cad::SubShapeType::Face); ++i) {
            if (!cad::isWallFace(model(), i, Vec3::UnitZ())) {
                continue;
            }
            const ShapeRef wall = ref(cad::SubShapeType::Face, i);
            const Vec3& c = wall.signature.centroid;
            if (std::abs(c.x() - x) < halfX && std::abs(c.y() - y) < halfY) {
                out.push_back(wall);
            }
        }
        REQUIRE_FALSE(out.empty());
        return out;
    }

    Uuid contour(std::vector<ShapeRef> geometry, HeightSetting bottom = {HeightRef::Geometry},
                 Json params = Json::object(), double stepDown = 40.0) {
        Operation op;
        op.name = op.type = "contour2d";
        op.toolId = tool.id;
        op.presetId = tool.presets.front().id;
        op.geometry = std::move(geometry);
        op.parameters = std::move(params);
        op.presetOverrides = testing::stepDown(stepDown);
        op.heights.bottom = bottom;
        ::ocam::test::edit(doc).modify(
            "op", [&](Project& p) { p.findSetup(setupId)->operations = {op}; });
        return op.id;
    }

    toolpath::Toolpath generate(const Uuid& id) {
        return generateToolpath(doc, *doc.project().findSetup(setupId),
                                *doc.project().findOperation(id), cancel, progress);
    }

    double gouge() {
        SimulationOptions options;
        options.resolution = 0.3;
        const SetupSimulation sim = simulateSetup(doc, setupId, options, cancel, progress);
        REQUIRE(sim.operations.size() == 1);
        INFO(sim.operations.front().error);
        REQUIRE(sim.operations.front().error.empty());
        REQUIRE(sim.comparison);
        return sim.comparison->gougeVolume;
    }

    Vec3 inModel(const Vec3& q) const {
        return doc.project().findSetup(setupId)->wcs.toParent() * q;
    }
};

/// The ends of the cut moves, in the model's coordinates.
std::vector<Vec3> cutEnds(const Part& part, const toolpath::Toolpath& tp) {
    std::vector<Vec3> out;
    for (const auto& m : tp.moves) {
        if (m.feedClass == toolpath::FeedClass::Cut && m.kind != toolpath::MoveKind::Rapid) {
            out.push_back(part.inModel(m.end));
        }
    }
    return out;
}

/// The heights the cut runs at inside a box, highest first.
std::vector<double> heightsIn(const std::vector<Vec3>& cut, const pockets::Box& box) {
    std::vector<double> out;
    for (const Vec3& q : cut) {
        if (q.x() > box.x0 && q.x() < box.x1 && q.y() > box.y0 && q.y() < box.y1 &&
            std::none_of(out.begin(), out.end(),
                         [&](double z) { return std::abs(z - q.z()) < 1e-6; })) {
            out.push_back(q.z());
        }
    }
    std::sort(out.rbegin(), out.rend());
    return out;
}

bool near(double a, double b) {
    return std::abs(a - b) < 1e-4;
}

/// The distances of the cut from the axis at a point, to 0.01 mm, without repeats.
bool runsAt(const std::vector<Vec3>& cut, const double (&at)[2], double radius) {
    return std::any_of(cut.begin(), cut.end(), [&](const Vec3& q) {
        return std::abs(std::hypot(q.x() - at[0], q.y() - at[1]) - radius) < 0.05;
    });
}

} // namespace

TEST_CASE("with Bottom on the selected geometry each outline is cut to its own bottom",
          "[document][generate][simulate][contour]") {
    using namespace pockets;
    Part part("stepped_pockets.step", 6.0);
    const std::vector<ShapeRef> floors{part.floor(kIsland), part.floor(kInner)};

    SECTION("the floors' own heights") {
        const auto cut = cutEnds(part, part.generate(part.contour(floors)));
        CHECK(near(heightsIn(cut, kIsland).back(), kIsland.floor));
        CHECK(near(heightsIn(cut, kInner).back(), kInner.floor));
        CHECK(part.gouge() < 0.5);
    }
    SECTION("an offset moves them all") {
        const auto cut =
            cutEnds(part, part.generate(part.contour(floors, {HeightRef::Geometry, 1.5})));
        CHECK(near(heightsIn(cut, kIsland).back(), kIsland.floor + 1.5));
        CHECK(near(heightsIn(cut, kInner).back(), kInner.floor + 1.5));
    }
    SECTION("one that is above the Top is refused, as the Bottom of all of them is") {
        const auto withTop = [&](double top, double offset) {
            const Uuid id = part.contour(floors, {HeightRef::Geometry, offset});
            ::ocam::test::edit(part.doc).modify("top", [&](Project& p) {
                p.findOperation(id)->heights.top = HeightSetting{HeightRef::PartTop, top - kTop};
            });
            return part.generate(id);
        };
        REQUIRE(kIsland.floor > kInner.floor + 2.0);
        CHECK_THROWS_WITH(withTop(kIsland.floor - 1.0, 0.0),
                          ContainsSubstring("the bottom height is above the top height"));
        CHECK_THROWS_WITH(withTop(kIsland.floor + 1.0, 1.5),
                          ContainsSubstring("the bottom height is above the top height"));
        const auto cut = cutEnds(part, withTop(kIsland.floor, 0.0)); // at the Top: one pass there
        CHECK(near(heightsIn(cut, kIsland).back(), kIsland.floor));
        CHECK(near(heightsIn(cut, kInner).back(), kInner.floor));
    }
    SECTION("any other Bottom is one depth for all") {
        const auto cut =
            cutEnds(part, part.generate(part.contour(floors, {HeightRef::PartTop, -7.0})));
        CHECK(near(heightsIn(cut, kIsland).back(), kTop - 7.0));
        CHECK(near(heightsIn(cut, kInner).back(), kTop - 7.0));
    }
    SECTION("step downs go from the Top to each bottom") {
        const auto cut =
            cutEnds(part, part.generate(part.contour(floors, {HeightRef::Geometry},
                                                     Json{{"multiple_step_downs", true}}, 2.0)));
        for (const auto& [box, bottom] :
             {std::pair{kIsland, kIsland.floor}, std::pair{kInner, kInner.floor}}) {
            const std::vector<double> levels = heightsIn(cut, box);
            REQUIRE(levels.size() == static_cast<std::size_t>(std::ceil((kTop - bottom) / 2.0)));
            CHECK(near(levels.back(), bottom));
            CHECK(levels.front() < kTop);
        }
    }
    SECTION("tabs are measured from each bottom") {
        const auto cut =
            cutEnds(part, part.generate(part.contour(
                              floors, {HeightRef::Geometry},
                              Json{{"tabs", true}, {"tab_count", 2}, {"tab_height", 1.0}})));
        for (const auto& [box, bottom] :
             {std::pair{kIsland, kIsland.floor}, std::pair{kInner, kInner.floor}}) {
            const std::vector<double> levels = heightsIn(cut, box);
            REQUIRE(levels.size() == 2);
            CHECK(near(levels.front(), bottom + 1.0));
            CHECK(near(levels.back(), bottom));
        }
    }
}

TEST_CASE("pocket walls with a radius at the foot are cut from inside",
          "[document][generate][simulate][contour]") {
    using namespace walls;
    Part part("contour_feet.step", 8.0);
    const double bottom = kFloor + kFootRadius;
    SECTION("the pocket's walls") {
        // The walls of the pocket, not those of the block, the boss or the bore.
        std::vector<ShapeRef> picked =
            part.wallsAbout(0.5 * kLength, 0.5 * kWidth, 0.5 * kLength - 1.0, 0.5 * kWidth - 1.0);
        std::erase_if(picked, [](const ShapeRef& w) {
            const Vec3& c = w.signature.centroid;
            return std::hypot(c.x() - kIsland[0], c.y() - kIsland[1]) < 25.0;
        });
        REQUIRE(picked.size() == 8);
        const auto cut = cutEnds(part, part.generate(part.contour(picked)));
        REQUIRE_FALSE(cut.empty());
        for (const Vec3& q : cut) {
            CHECK(q.x() > kPocketX0 + 3.9);
            CHECK(q.x() < kPocketX1 - 3.9);
            CHECK(q.z() > bottom - 1e-4);
        }
        CHECK(part.gouge() < 0.5);
    }
    SECTION("the boss's wall") {
        std::vector<ShapeRef> picked;
        for (const ShapeRef& w : part.wallsAbout(kIsland[0], kIsland[1], 20.0, 20.0)) {
            if (std::abs(cad::subShapeGeometry(part.model(), w.type, w.index).radius -
                         kFeetBossRadius) < 1e-6) {
                picked.push_back(w);
            }
        }
        REQUIRE_FALSE(picked.empty());
        const auto cut = cutEnds(part, part.generate(part.contour(picked)));
        CHECK(runsAt(cut, kIsland, kFeetBossRadius + 4.0));
        CHECK_FALSE(runsAt(cut, kIsland, kFeetBossRadius - 4.0));
        CHECK(part.gouge() < 0.5);
    }
    SECTION("the side set with the gear button is used as set") {
        std::vector<ShapeRef> picked;
        for (const ShapeRef& w : part.wallsAbout(kIsland[0], kIsland[1], 20.0, 20.0)) {
            if (std::abs(cad::subShapeGeometry(part.model(), w.type, w.index).radius -
                         kFeetBossRadius) < 1e-6) {
                picked.push_back(w);
                picked.back().side = GeometrySide::Inside;
            }
        }
        const auto cut = cutEnds(part, part.generate(part.contour(picked)));
        CHECK(runsAt(cut, kIsland, kFeetBossRadius - 4.0));
    }
}

TEST_CASE("outlines inside one another are each cut on their own side",
          "[document][generate][simulate][contour]") {
    using namespace walls;
    Part part("contour_feet.step", 8.0);
    // The top edges of the pocket, the bore and the block's outside.
    std::vector<ShapeRef> pocket, bore, outside;
    for (int i = 1; i <= cad::subShapeCount(part.model(), cad::SubShapeType::Edge); ++i) {
        const ShapeRef edge = part.ref(cad::SubShapeType::Edge, i);
        const Vec3& c = edge.signature.centroid;
        const auto shape = cad::subShapeGeometry(part.model(), cad::SubShapeType::Edge, i);
        if (std::abs(c.z() - kTop) > 1e-6) {
            continue;
        }
        const double fromBore = std::hypot(c.x() - kIsland[0], c.y() - kIsland[1]);
        if (fromBore < 1.0) {
            if (std::abs(shape.radius - kFeetBoreRadius) < 1e-6) {
                bore.push_back(edge);
            }
        } else if (c.x() < 0.5 || c.x() > kLength - 0.5 || c.y() < 0.5 || c.y() > kWidth - 0.5) {
            outside.push_back(edge);
        } else {
            pocket.push_back(edge);
        }
    }
    REQUIRE(pocket.size() == 8);
    REQUIRE(bore.size() == 1);
    REQUIRE(outside.size() == 4);
    const auto picked = [](std::vector<std::vector<ShapeRef>> loops) {
        std::vector<ShapeRef> out;
        int number = 0;
        for (std::vector<ShapeRef>& loop : loops) {
            ++number;
            for (ShapeRef& edge : loop) {
                edge.contour = number;
                out.push_back(edge);
            }
        }
        return out;
    };
    const HeightSetting bottom{HeightRef::PartTop, -8.0};

    SECTION("a bore in a pocket, both inside") {
        const auto cut = cutEnds(part, part.generate(part.contour(picked({pocket, bore}), bottom)));
        CHECK(runsAt(cut, kIsland, kFeetBoreRadius - 4.0));
        CHECK_FALSE(runsAt(cut, kIsland, kFeetBoreRadius + 4.0));
        CHECK(std::any_of(cut.begin(), cut.end(),
                          [](const Vec3& q) { return near(q.x(), kPocketX0 + 4.0); }));
        CHECK(part.gouge() < 0.5);
    }
    SECTION("with the block's outside") {
        const auto cut =
            cutEnds(part, part.generate(part.contour(picked({outside, pocket, bore}), bottom)));
        CHECK(runsAt(cut, kIsland, kFeetBoreRadius - 4.0));
        CHECK(std::any_of(cut.begin(), cut.end(), [](const Vec3& q) { return near(q.x(), -4.0); }));
        CHECK(part.gouge() < 0.5);
    }
    SECTION("the side set with the gear button is used as set") {
        for (ShapeRef& edge : bore) {
            edge.side = GeometrySide::Outside;
        }
        const auto cut = cutEnds(part, part.generate(part.contour(picked({pocket, bore}), bottom)));
        CHECK(runsAt(cut, kIsland, kFeetBoreRadius + 4.0));
        CHECK_FALSE(runsAt(cut, kIsland, kFeetBoreRadius - 4.0));
    }
    SECTION("a side set on one edge of an outline wins over the automatic side of the others") {
        for (std::size_t set = 0; set < pocket.size(); ++set) {
            INFO("set on edge " << set);
            std::vector<ShapeRef> one = pocket;
            one[set].side = GeometrySide::Outside;
            const auto cut = cutEnds(part, part.generate(part.contour(picked({one}), bottom)));
            CHECK(std::any_of(cut.begin(), cut.end(),
                              [](const Vec3& q) { return near(q.x(), kPocketX0 - 4.0); }));
            CHECK(std::none_of(cut.begin(), cut.end(),
                               [](const Vec3& q) { return near(q.x(), kPocketX0 + 4.0); }));
        }
    }
    SECTION("edges along the tool axis are refused") {
        std::vector<ShapeRef> upright;
        for (int i = 1; i <= cad::subShapeCount(part.model(), cad::SubShapeType::Edge); ++i) {
            const auto shape = cad::subShapeGeometry(part.model(), cad::SubShapeType::Edge, i);
            if (shape.kind == cad::SubShapeGeometry::Kind::Line &&
                std::abs(shape.direction.z()) > 0.999) {
                upright.push_back(part.ref(cad::SubShapeType::Edge, i));
            }
        }
        REQUIRE_FALSE(upright.empty());
        CHECK_THROWS_WITH(part.generate(part.contour({upright.front()}, bottom)),
                          ContainsSubstring("tool axis"));
        CHECK_THROWS_WITH(part.generate(part.contour(upright, bottom)),
                          ContainsSubstring("tool axis"));
        // With an outline too: nothing picked is left out without a word.
        std::vector<ShapeRef> both = picked({pocket});
        both.push_back(upright.front());
        CHECK_THROWS_WITH(part.generate(part.contour(both, bottom)),
                          ContainsSubstring("tool axis"));
        // Also on the same side, chained together with it: the block's own corners.
        for (const ShapeRef& edge : upright) {
            const Vec3& at = edge.signature.centroid;
            if (at.x() > 1e-6) {
                continue;
            }
            both = picked({pocket});
            both.push_back(edge);
            for (ShapeRef& ref : both) {
                ref.side = GeometrySide::Inside;
            }
            INFO("edge at X" << at.x() << " Y" << at.y());
            CHECK_THROWS_WITH(part.generate(part.contour(both, bottom)),
                              ContainsSubstring("tool axis"));
        }
    }
}
