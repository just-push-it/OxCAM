// SPDX-FileCopyrightText: OxCAM contributors
// SPDX-License-Identifier: GPL-3.0-or-later
//
// A floor that faces away from the tool (#404): a pocket cleared from the top down to it goes
// through the part, so generation refuses it and names the orientation that faces it. In a
// 3-axis setup (a face looking down) and in a tilted frame (a 4th axis turned the wrong way).

#include "DocumentProbe.hpp"
#include "FixtureSpecs.hpp"
#include "TestProject.hpp"

#include <ocam/cad/SubShape.hpp>
#include <ocam/document/Generate.hpp>
#include <ocam/foundation/Error.hpp>
#include <ocam/geom3d/Bounds.hpp>
#include <ocam/toolpath/Toolpath.hpp>

#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_string.hpp>
#include <fmt/format.h>
#include <fmt/ranges.h>

#include <cmath>
#include <filesystem>
#include <limits>
#include <optional>
#include <string>

using namespace ocam;
using namespace ocam::document;
using Catch::Matchers::ContainsSubstring;

namespace {

using namespace fixtures::block_pocket;

struct Fixture {
    Document doc;
    Uuid modelId;
    Uuid setupId;
    CancelToken cancel;
    NullProgress progress;

    explicit Fixture(const char* machine, const char* step = "block_pocket.step") {
        modelId = ::ocam::test::edit(doc).importModel(
            std::filesystem::path(OCAM_FIXTURE_DIR) / step, cancel, progress);
        setupId = ::ocam::test::edit(doc).addSetup(modelId);
        ::ocam::test::edit(doc).modify("machine", [&](Project& p) {
            Setup& s = *p.findSetup(setupId);
            s.machine = machine;
            s.stock.offsetSide = 2.0;
            s.stock.offsetTop = 1.0;
        });
    }

    /// From the setup's WCS to the model's coordinates.
    Transform3 toModel() const {
        return modelToWcs(*doc.project().findModel(modelId), *doc.project().findSetup(setupId))
            .inverse();
    }

    /// The planar face whose outward normal is `normal` and whose centroid lies at `along` on it.
    ShapeRef face(const Vec3& normal, double along) const {
        const cad::Model& model = *doc.model(modelId);
        for (int i = 1; i <= cad::subShapeCount(model, cad::SubShapeType::Face); ++i) {
            const auto g = cad::subShapeGeometry(model, cad::SubShapeType::Face, i);
            if (g.kind == cad::SubShapeGeometry::Kind::Plane &&
                (g.direction - normal).norm() < 1e-9 &&
                std::abs(g.point.dot(normal) - along) < 1e-6) {
                return {modelId, cad::SubShapeType::Face, i,
                        cad::signatureOf(model, cad::SubShapeType::Face, i)};
            }
        }
        FAIL("no such face");
        return {};
    }

    /// Generates a `type` operation on `floor` turned by `tilt` degrees about the WCS X (none:
    /// no Tool orientation). The error it is refused with, empty when it generates; `bounds` the
    /// feed moves' box in the model's coordinates.
    std::string generate(const std::string& type, const ShapeRef& floor, std::optional<double> tilt,
                         geom3d::Aabb3* bounds = nullptr, toolpath::Toolpath* out = nullptr) {
        tooling::Tool tool = testing::withPreset(tooling::makeFlatEndMill(1, 6.0, 20.0, 60.0));
        Operation op;
        op.name = type;
        op.type = type;
        op.toolId = tool.id;
        op.presetId = tool.presets.front().id;
        op.geometry = {floor};
        op.parameters = Json::object();
        op.heights.bottom = {HeightRef::Geometry, 0.0};
        if (tilt) {
            op.orientation = ToolOrientation::fromAngles({degToRad(*tilt), 0.0, 0.0});
        }
        ::ocam::test::edit(doc).modify("op", [&](Project& p) {
            p.tools.tools.push_back(tool);
            p.findSetup(setupId)->operations.push_back(op);
        });
        const Setup* owner = nullptr;
        const Operation* added = doc.project().findOperation(op.id, &owner);
        try {
            const toolpath::Toolpath tp = generateToolpath(doc, *owner, *added, cancel, progress);
            const Transform3 toModel =
                modelToWcs(*doc.project().findModel(modelId), *owner).inverse();
            geom3d::Aabb3 box;
            for (const toolpath::Move& m : tp.moves) {
                if (m.kind != toolpath::MoveKind::Rapid) {
                    box.extend(toModel * m.end);
                }
            }
            if (bounds) {
                *bounds = box;
            }
            if (out) {
                *out = tp;
            }
            UNSCOPED_INFO(fmt::format("{} generated {} moves: feeds in x {:.3f}..{:.3f}, y "
                                      "{:.3f}..{:.3f}, z {:.3f}..{:.3f}; warnings: {}",
                                      type, tp.moves.size(), box.min.x(), box.max.x(), box.min.y(),
                                      box.max.y(), box.min.z(), box.max.z(),
                                      fmt::join(tp.warnings, "; ")));
            return {};
        } catch (const Error& e) {
            return e.what();
        }
    }
};

} // namespace

TEST_CASE("a 3-axis pocket on a face looking down is refused (#404)",
          "[document][generate][orientation][floor_facing]") {
    Fixture f("generic-3axis");
    const ShapeRef floor = f.face(Vec3::UnitZ(), kHeight - kPocketDepth);
    const ShapeRef bottom = f.face(-Vec3::UnitZ(), 0.0);

    SECTION("the pocket's floor, facing the tool, is cut inside the pocket") {
        geom3d::Aabb3 box;
        CHECK(f.generate("pocket2d", floor, std::nullopt, &box).empty());
        REQUIRE_FALSE(box.isEmpty());
        CHECK(box.min.z() > kHeight - kPocketDepth - 1e-3);
    }
    SECTION("the part's bottom face: its whole area would be cut through the part") {
        for (const char* type : {"pocket2d", "plunge_rough"}) {
            const std::string refused = f.generate(type, bottom, std::nullopt);
            INFO(type);
            CHECK_THAT(refused, ContainsSubstring("the selected floor faces away from the tool"));
            CHECK_THAT(refused, ContainsSubstring("from the other side (Tool orientation Tilt "
                                                  "180°, or another setup)"));
        }
    }
}

TEST_CASE("a 4th-axis pocket tilted away from its floor is refused (#404)",
          "[document][generate][orientation][rotary][floor_facing]") {
    Fixture f("generic-4axis-vmc");
    // The block's front face looks along -Y: Tilt 90 (the tool along -Y) faces it.
    const ShapeRef front = f.face(-Vec3::UnitY(), 0.0);

    SECTION("tilted towards it, the stock in front of it is cut") {
        geom3d::Aabb3 box;
        CHECK(f.generate("pocket2d", front, 90.0, &box).empty());
        // In front of the block (the model's y = 0), never into it.
        REQUIRE_FALSE(box.isEmpty());
        CHECK(box.max.y() < 1e-3);
    }
    SECTION("tilted away from it, the pocket would go through the block") {
        const std::string refused = f.generate("pocket2d", front, -90.0);
        CHECK_THAT(refused, ContainsSubstring("the selected floor faces away from the tool"));
        CHECK_THAT(refused, ContainsSubstring("Tool orientation Tilt -90°: use Tilt 90°"));
    }
    SECTION("the pocket's floor turned over (Tilt 180): the tool comes from under the block") {
        const ShapeRef floor = f.face(Vec3::UnitZ(), kHeight - kPocketDepth);
        const std::string refused = f.generate("pocket2d", floor, 180.0);
        CHECK_THAT(refused, ContainsSubstring("the selected floor faces away from the tool"));
        CHECK_THAT(refused, ContainsSubstring("Tool orientation Tilt 180°: use Tilt 0°"));
    }
}

TEST_CASE("a pocket clears over a hole going down from its floor, round an island",
          "[document][generate][pocket]") {
    for (const char* type : {"pocket2d", "plunge_rough"}) {
        INFO(type);
        SECTION(type) {
            // The slot's floor, a through hole in it: the tool goes over the hole's centre.
            using namespace fixtures::slot_plate;
            Fixture f("generic-3axis", "slot_plate.step");
            const ShapeRef floor = f.face(Vec3::UnitZ(), kFloor);
            toolpath::Toolpath tp;
            REQUIRE(f.generate(type, floor, std::nullopt, nullptr, &tp).empty());
            const Transform3 toModel = f.toModel();
            // What each leaves on the floor by default.
            const double cutZ = kFloor + (std::string(type) == "pocket2d" ? 0.3 : 0.0);
            double nearest = std::numeric_limits<double>::infinity();
            for (const toolpath::Move& m : tp.moves) {
                const Vec3 p = toModel * m.end;
                if (m.kind != toolpath::MoveKind::Rapid && std::abs(p.z() - cutZ) < 1e-3) {
                    nearest =
                        std::min(nearest, (p.head<2>() - Vec2(kSlotHole[0], kSlotHole[1])).norm());
                }
            }
            CHECK(nearest < kHoleDiameter / 2.0);
        }
    }
    for (const char* type : {"pocket2d", "plunge_rough"}) {
        SECTION(fmt::format("{}: a boss standing in a recess of the floor is kept out", type)) {
            namespace rb = fixtures::recess_boss;
            Fixture f("generic-3axis", "recess_boss.step");
            const ShapeRef floor = f.face(Vec3::UnitZ(), rb::kFloor);
            toolpath::Toolpath tp;
            REQUIRE(f.generate(type, floor, std::nullopt, nullptr, &tp).empty());
            const Transform3 toModel = f.toModel();
            double tall = std::numeric_limits<double>::infinity();
            double low = tall;
            for (const toolpath::Move& m : tp.moves) {
                const Vec3 p = toModel * m.end;
                if (p.z() < rb::kHeight - 1e-3) {
                    tall = std::min(tall, (p.head<2>() - Vec2(rb::kTall[0], rb::kTall[1])).norm());
                    low = std::min(low, (p.head<2>() - Vec2(rb::kLow[0], rb::kLow[1])).norm());
                }
            }
            CHECK(tall > rb::kBossDiameter / 2.0 + 3.0 - 0.01); // the 6 mm tool beside it
            CHECK(tall < rb::kRecessDiameter / 2.0);            // over the recess round it
            CHECK(low < rb::kRecessDiameter / 2.0 - 3.0);
        }
    }
    for (const char* type : {"pocket2d", "plunge_rough"}) {
        SECTION(fmt::format("{}: posts standing on the floor are still kept out", type)) {
            namespace pp = fixtures::posts_pocket;
            Fixture f("generic-3axis", "posts_pocket.step");
            const ShapeRef floor = f.face(Vec3::UnitZ(), pp::kHeight - pp::kPocketDepth);
            toolpath::Toolpath tp;
            REQUIRE(f.generate(type, floor, std::nullopt, nullptr, &tp).empty());
            const Transform3 toModel = f.toModel();
            for (const toolpath::Move& m : tp.moves) {
                const Vec3 p = toModel * m.end;
                if (m.kind != toolpath::MoveKind::Rapid && p.z() < pp::kHeight - 1e-3) {
                    CHECK((p.head<2>() - Vec2(pp::kSmallX, pp::kSmallY)).norm() >
                          pp::kSmallDiameter / 2.0 + 3.0 - 0.01);
                }
            }
        }
    }
}
