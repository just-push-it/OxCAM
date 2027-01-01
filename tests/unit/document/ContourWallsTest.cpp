// SPDX-FileCopyrightText: OxCAM contributors
// SPDX-License-Identifier: GPL-3.0-or-later
//
// The walls a 2D contour cuts from its picked faces, and its leads beside the rest of the part
// (#656, DL-0151).

#include "DocumentProbe.hpp"
#include "FixtureSpecs.hpp"
#include "TestProject.hpp"

#include <ocam/cad/Features.hpp>
#include <ocam/document/Generate.hpp>
#include <ocam/document/Simulate.hpp>
#include <ocam/sim/Compare.hpp>

#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <cmath>
#include <filesystem>
#include <limits>
#include <string>
#include <vector>

using namespace ocam;
using namespace ocam::document;
using namespace ocam::fixtures::contour_walls;

namespace {

constexpr double kR = 5.0;

/// One of the blocks with a 2D contour on it, its WCS at the part's lower left corner.
struct Part {
    CancelToken cancel;
    NullProgress progress;
    Document doc;
    Uuid modelId;
    Uuid setupId;
    tooling::Tool tool;

    explicit Part(const std::string& step, double diameter = 2.0 * kR)
        : tool(testing::withPreset(tooling::makeFlatEndMill(1, diameter, 35.0, 60.0))) {
        modelId = ::ocam::test::edit(doc).importModel(
            std::filesystem::path(OCAM_FIXTURE_DIR) / step, cancel, progress);
        setupId = ::ocam::test::edit(doc).addSetup(modelId);
        ::ocam::test::edit(doc).modify("tool", [&](Project& p) { p.tools.tools.push_back(tool); });
    }

    const cad::Model& model() const { return *doc.model(modelId); }

    ShapeRef face(int index) const {
        return {modelId, cad::SubShapeType::Face, index,
                cad::signatureOf(model(), cad::SubShapeType::Face, index)};
    }

    /// The flat faces looking up at a height.
    std::vector<ShapeRef> floorsAt(double z) const {
        std::vector<ShapeRef> out;
        for (const auto& f : cad::findPlanarFaces(model())) {
            if (std::abs(f.height - z) < 1e-6) {
                out.push_back(face(f.face));
            }
        }
        REQUIRE_FALSE(out.empty());
        return out;
    }

    /// The round walls of a radius.
    std::vector<ShapeRef> roundWalls(double radius) const {
        std::vector<ShapeRef> out;
        for (int i = 1; i <= cad::subShapeCount(model(), cad::SubShapeType::Face); ++i) {
            const auto shape = cad::subShapeGeometry(model(), cad::SubShapeType::Face, i);
            if (cad::isWallFace(model(), i, Vec3::UnitZ()) &&
                std::abs(shape.radius - radius) < 1e-6) {
                out.push_back(face(i));
            }
        }
        REQUIRE_FALSE(out.empty());
        return out;
    }

    Uuid contour(std::vector<ShapeRef> geometry, Json params = Json::object()) {
        Operation op;
        op.name = op.type = "contour2d";
        op.toolId = tool.id;
        op.presetId = tool.presets.front().id;
        op.geometry = std::move(geometry);
        op.parameters = std::move(params);
        op.presetOverrides = testing::stepDown(40.0);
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

    /// A model point in the WCS, which the setup puts at the stock's corner.
    Vec2 inWcs(double x, double y) const {
        const Setup& s = *doc.project().findSetup(setupId);
        return (s.wcs.toParent().inverse() * Vec3(x, y, 0.0)).head<2>();
    }

    double zInWcs(double z) const {
        const Setup& s = *doc.project().findSetup(setupId);
        return (s.wcs.toParent().inverse() * Vec3(0.0, 0.0, z)).z();
    }
};

/// The cut moves' path, with points along its arcs.
std::vector<Vec2> cutPoints(const toolpath::Toolpath& tp) {
    std::vector<Vec2> out;
    Vec3 at = tp.start;
    for (const auto& m : tp.moves) {
        if (m.feedClass == toolpath::FeedClass::Cut && m.kind != toolpath::MoveKind::Rapid) {
            Vec2 from = at.head<2>();
            for (const Vec3& q :
                 m.isArc() ? toolpath::sampleArc(at, m, 0.005) : std::vector<Vec3>{m.end}) {
                const int n = std::max(1, static_cast<int>((q.head<2>() - from).norm() / 0.5));
                for (int k = 1; k <= n; ++k) {
                    out.push_back(from + (q.head<2>() - from) * (static_cast<double>(k) / n));
                }
                from = q.head<2>();
            }
        }
        at = m.end;
    }
    return out;
}

/// The lowest the cut moves go.
double lowestCut(const toolpath::Toolpath& tp) {
    double z = std::numeric_limits<double>::infinity();
    for (const auto& m : tp.moves) {
        if (m.feedClass == toolpath::FeedClass::Cut) {
            z = std::min(z, m.end.z());
        }
    }
    return z;
}

double nearest(const std::vector<Vec2>& path, const Vec2& q) {
    double best = std::numeric_limits<double>::infinity();
    for (const Vec2& p : path) {
        best = std::min(best, (p - q).norm());
    }
    return best;
}

/// Whether the wall from a to b (model coordinates) is cut: the tool touches it all along.
bool wallCut(const Part& part, const toolpath::Toolpath& tp, const Vec2& a, const Vec2& b) {
    const std::vector<Vec2> path = cutPoints(tp);
    for (int k = 0; k <= 20; ++k) {
        const Vec2 q = a + (b - a) * (k / 20.0);
        if (std::abs(nearest(path, part.inWcs(q.x(), q.y())) - kR) > 0.05) {
            return false;
        }
    }
    return true;
}

bool bossCut(const Part& part, const toolpath::Toolpath& tp, const double (&at)[2], double radius) {
    const std::vector<Vec2> path = cutPoints(tp);
    for (int k = 0; k < 24; ++k) {
        const double a = 2.0 * kPi * k / 24;
        const Vec2 q = part.inWcs(at[0] + radius * std::cos(a), at[1] + radius * std::sin(a));
        if (std::abs(nearest(path, q) - kR) > 0.05) {
            return false;
        }
    }
    return true;
}

bool warns(const toolpath::Toolpath& tp, const std::string& text) {
    return std::any_of(tp.warnings.begin(), tp.warnings.end(),
                       [&](const std::string& w) { return w.find(text) != std::string::npos; });
}

} // namespace

TEST_CASE("a contour round an island keeps its leads off the pocket's wall",
          "[document][generate][simulate][contour]") {
    Part part("contour_island.step");
    const std::vector<ShapeRef> island = part.roundWalls(kIslandRadius);
    for (const Json& params :
         {Json::object(), Json{{"direction", "conventional"}}, Json{{"compensation", "control"}},
          Json{{"compensation", "wear"}, {"lead_length", 3.0}},
          Json{{"compensation", "inverse_wear"}, {"lead_length", 3.0}},
          Json{{"spring_pass", true}}}) {
        INFO(params.dump());
        const auto tp = part.generate(part.contour(island, params));
        CHECK(bossCut(part, tp, kIsland,
                      params.contains("compensation") && params["compensation"] == "control"
                          ? kIslandRadius - kR
                          : kIslandRadius));
        CHECK_FALSE(warns(tp, "made smaller"));
        CHECK_FALSE(warns(tp, "removed"));
        CHECK(part.gouge() < 0.5);
    }
}

TEST_CASE("a picked floor open on two sides has only its walls cut",
          "[document][generate][simulate][contour]") {
    Part part("contour_step.step");
    const auto tp = part.generate(part.contour(part.floorsAt(kFloor)));
    CHECK(wallCut(part, tp, Vec2(kStepX, kWidth), Vec2(kStepX, kStepY + 2.0 * kR)));
    CHECK(wallCut(part, tp, Vec2(kStepX, kStepY), Vec2(kLength, kStepY)));
    CHECK(std::abs(lowestCut(tp) - part.zInWcs(kFloor)) < 1e-6);
    // Nothing along the open edges.
    const std::vector<Vec2> path = cutPoints(tp);
    CHECK(nearest(path, part.inWcs(0.0, 0.0)) > 2.0 * kR);
    CHECK(nearest(path, part.inWcs(0.0, 0.5 * kWidth)) > 2.0 * kR);
    CHECK(part.gouge() < 0.5);

    // The side set with the gear button is the whole outline's, as before.
    std::vector<ShapeRef> outside = part.floorsAt(kFloor);
    for (ShapeRef& ref : outside) {
        ref.side = GeometrySide::Outside;
    }
    const auto around = part.generate(part.contour(outside));
    CHECK(wallCut(part, around, Vec2(0.0, 0.0), Vec2(kLength, 0.0)));
}

TEST_CASE("a picked floor with bosses on it has the bosses cut",
          "[document][generate][simulate][contour]") {
    Part part("contour_bosses.step");
    const auto tp = part.generate(part.contour(part.floorsAt(kFloor)));
    CHECK(bossCut(part, tp, kBossA, kBossRadius));
    CHECK(bossCut(part, tp, kBossB, kBossRadius));
    CHECK(std::abs(lowestCut(tp) - part.zInWcs(kFloor)) < 1e-6);
    CHECK(nearest(cutPoints(tp), part.inWcs(0.0, 0.0)) > 2.0 * kR);
    CHECK(part.gouge() < 0.5);
}

TEST_CASE("a start moved for its leads stays off the tabs", "[document][generate][contour][tabs]") {
    // The outer pass's start is where a tab is, and its leads do not fit in the middle of the gap.
    Part part("contour_island.step");
    const auto tp = part.generate(
        part.contour(part.roundWalls(kIslandRadius), Json{{"passes", 3},
                                                          {"pass_spacing", 3.0},
                                                          {"tabs", true},
                                                          {"tab_count", 2},
                                                          {"tab_width", 3.0},
                                                          {"tab_height", 2.0},
                                                          {"lead_radius", 1.0},
                                                          {"vertical_lead_in", 0.0},
                                                          {"vertical_lead_out", 0.0}}));
    // Each pass goes over each tab for the tab's width and the tool's.
    const double over = lowestCut(tp) + 2.0;
    std::vector<double> lengths;
    bool on = false;
    Vec3 at = tp.start;
    for (const auto& m : tp.moves) {
        const bool along = m.feedClass == toolpath::FeedClass::Cut &&
                           m.kind != toolpath::MoveKind::Rapid && std::abs(at.z() - over) < 1e-6 &&
                           std::abs(m.end.z() - over) < 1e-6;
        if (along) {
            if (!on) {
                lengths.push_back(0.0);
            }
            Vec3 from = at;
            for (const Vec3& q :
                 m.isArc() ? toolpath::sampleArc(at, m, 0.001) : std::vector<Vec3>{m.end}) {
                lengths.back() += (q - from).norm();
                from = q;
            }
        }
        on = along;
        at = m.end;
    }
    REQUIRE(lengths.size() == 6);
    for (const double length : lengths) {
        CHECK(length > 3.0 + 2.0 * kR - 0.1);
    }
}

TEST_CASE("faces no wall rises from are cut around the outside",
          "[document][generate][simulate][contour]") {
    Part part("contour_bosses.step");
    SECTION("the bottom") {
        const auto tp = part.generate(part.contour(part.floorsAt(0.0)));
        CHECK(wallCut(part, tp, Vec2(0.0, 0.0), Vec2(kLength, 0.0)));
        CHECK(wallCut(part, tp, Vec2(kLength, 0.0), Vec2(kLength, kWidth)));
    }
    SECTION("a boss's top") {
        const auto tp = part.generate(part.contour(part.floorsAt(kTop)));
        CHECK(bossCut(part, tp, kBossA, kBossRadius));
        CHECK(bossCut(part, tp, kBossB, kBossRadius));
    }
    CHECK(part.gouge() < 0.5);
}

TEST_CASE("picked floors that touch are one floor", "[document][generate][simulate][contour]") {
    Part wide("contour_rooms.step"); // the 9 mm passage is too narrow for the 10 mm tool
    const std::vector<ShapeRef> floors = wide.floorsAt(kFloor);
    REQUIRE(floors.size() == 3);
    const auto tp = wide.generate(wide.contour(floors));
    CHECK(wallCut(wide, tp, Vec2(kPocketX0, kPocketY0 + kR), Vec2(kPocketX0, kPocketY1 - kR)));
    CHECK(wallCut(wide, tp, Vec2(kPocketX1, kPocketY0 + kR), Vec2(kPocketX1, kPocketY1 - kR)));
    CHECK(wallCut(wide, tp, Vec2(kRoomX1, kPocketY0 + kR), Vec2(kRoomX1, 30.0)));
    CHECK(wide.gouge() < 0.5);

    // Only the passage's floor: its two walls are too close together for the tool.
    for (const ShapeRef& floor : floors) {
        const auto one = wide.generate(wide.contour({floor}));
        const bool passage = std::abs(floor.signature.centroid.x() - 0.5 * kLength) < 1.0;
        CHECK(one.moves.empty() == passage);
        CHECK(warns(one, "does not fit") == passage);
        CHECK(wide.gouge() < 0.5);
    }

    Part small("contour_rooms.step", 6.0);
    const auto through = small.generate(small.contour(small.floorsAt(kFloor)));
    const double wall = 0.5 * (kWidth - kNarrow);
    CHECK(std::abs(nearest(cutPoints(through), small.inWcs(0.5 * kLength, wall)) - 3.0) < 0.05);
    CHECK(small.gouge() < 0.5);
}

TEST_CASE("In control is clear of the wall with the lead line it starts with",
          "[document][generate][simulate][contour][compensation]") {
    Part part("contour_step.step");
    const auto bottom =
        part.generate(part.contour(part.floorsAt(0.0), Json{{"compensation", "control"}}));
    CHECK_FALSE(warns(bottom, "Lead line length"));
    CHECK(part.gouge() < 0.5);
    // A 0 the user set is used as set, and said.
    const auto none = part.generate(
        part.contour(part.floorsAt(0.0), Json{{"compensation", "control"}, {"lead_length", 0.0}}));
    CHECK(warns(none, "Lead line length is 0: In control cuts into the wall"));
    CHECK(part.gouge() > 10.0);
    // Nothing changes for the other choices.
    for (const char* other : {"computer", "wear", "inverse_wear"}) {
        const auto unset =
            part.generate(part.contour(part.floorsAt(0.0), Json{{"compensation", other}}));
        const auto zero = part.generate(
            part.contour(part.floorsAt(0.0), Json{{"compensation", other}, {"lead_length", 0.0}}));
        CHECK(unset.moves == zero.moves);
    }
}

TEST_CASE("leads run in a floor the Bottom is set under", "[document][generate][contour]") {
    Part part("contour_step.step");
    const Uuid id = part.contour(part.floorsAt(kFloor));
    ::ocam::test::edit(part.doc).modify("bottom", [&](Project& p) {
        p.findOperation(id)->heights.bottom = {HeightRef::Geometry, -1.0, std::nullopt};
    });
    const auto tp = part.generate(id);
    CHECK_FALSE(warns(tp, "lead-in/out"));
}
