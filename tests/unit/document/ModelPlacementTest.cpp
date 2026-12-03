// SPDX-FileCopyrightText: OxCAM contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#include "DocumentProbe.hpp"
#include "FixtureSpecs.hpp"

#include <ocam/cad/Features.hpp>
#include <ocam/document/Document.hpp>
#include <ocam/document/ModelPlacement.hpp>
#include <ocam/document/ProjectIo.hpp>
#include <ocam/foundation/Error.hpp>
#include <ocam/foundation/Units.hpp>

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <filesystem>

using namespace ocam;
using namespace ocam::document;
using Catch::Approx;

namespace {

using Kind = AlignFeature::Kind;

bool near(const Vec3& a, const Vec3& b, double tol = 1e-9) {
    return (a - b).norm() < tol;
}

/// A point of the model's own frame, where the placement puts it.
Vec3 placed(const Frame& f, const Vec3& local) {
    return f.toParent() * local;
}

} // namespace

TEST_CASE("a face aligns onto another model's face, with an offset", "[document][placement]") {
    // A model whose bottom face (local z = 0, normal -Z) goes onto a pad facing +Z at z = 40.
    const Frame start{{5, 6, 7}, Vec3::UnitX(), Vec3::UnitZ()};
    const AlignFeature bottom{Kind::Plane, placed(start, Vec3(10, 10, 0)), -Vec3::UnitZ()};
    const AlignFeature pad{Kind::Plane, Vec3(100, 50, 40), Vec3::UnitZ()};
    const Frame on = alignedPlacement(start, bottom, pad);
    // No turn needed; moved along Z only (the face stays where it was across the plane).
    CHECK(near(on.xAxis, Vec3::UnitX()));
    CHECK(near(on.zAxis, Vec3::UnitZ()));
    CHECK(near(on.origin, Vec3(5, 6, 40)));
    // An offset lifts it off the pad, away from the face.
    CHECK(near(alignedPlacement(start, bottom, pad, 2.5).origin, Vec3(5, 6, 42.5)));
    // Flush: the face turned to point the same way as the pad's (half a turn).
    const Frame flush = alignedPlacement(start, bottom, pad, 0.0, true);
    CHECK(near(flush.zAxis, -Vec3::UnitZ()));
    CHECK(placed(flush, Vec3(10, 10, 0)).z() == Approx(40.0));
    CHECK(placed(flush, Vec3(10, 10, 5)).z() == Approx(35.0)); // the body below the plane

    // A model lying on its side: its bottom face points along -Y; it is turned the least to face
    // the pad, about its face's centre.
    const Frame side{{0, 0, 0}, Vec3::UnitX(), Vec3::UnitY()}; // local Z along +Y
    const Vec3 centre = placed(side, Vec3(10, 10, 0));
    const AlignFeature sideBottom{Kind::Plane, centre, side.toParent().linear() * -Vec3::UnitZ()};
    const Frame upright = alignedPlacement(side, sideBottom, pad, 1.0);
    CHECK(near(upright.toParent().linear() * -Vec3::UnitZ(), -Vec3::UnitZ()));
    CHECK(placed(upright, Vec3(10, 10, 0)).z() == Approx(41.0));
    CHECK(placed(upright, Vec3(10, 10, 0)).head<2>().isApprox(centre.head<2>(), 1e-9));
    // The result is an ordinary placement: orthonormal axes.
    CHECK(upright.xAxis.norm() == Approx(1.0));
    CHECK(std::abs(upright.xAxis.dot(upright.zAxis)) < 1e-12);
}

TEST_CASE("edges, circles and points align", "[document][placement]") {
    const Frame start{{0, 0, 0}, Vec3::UnitX(), Vec3::UnitZ()};
    // A straight edge along X onto an edge along Y through (20, 0, 5): turned a quarter turn
    // about Z, moved onto the line (free along it).
    const AlignFeature edge{Kind::Line, Vec3(3, 0, 0), Vec3::UnitX()};
    const AlignFeature across{Kind::Line, Vec3(20, 0, 5), Vec3::UnitY()};
    const Frame turned = alignedPlacement(start, edge, across);
    CHECK(near(turned.xAxis, Vec3::UnitY()));
    CHECK(near(turned.zAxis, Vec3::UnitZ()));
    const Vec3 moved = placed(turned, Vec3(3, 0, 0));
    CHECK(moved.x() == Approx(20.0));
    CHECK(moved.z() == Approx(5.0));
    // The nearer way round (here not turned at all), unless flipped.
    const AlignFeature backwards{Kind::Line, Vec3(20, 0, 5), -Vec3::UnitX()};
    CHECK(near(alignedPlacement(start, edge, backwards).xAxis, Vec3::UnitX()));
    CHECK(near(alignedPlacement(start, edge, backwards, 0.0, true).xAxis, -Vec3::UnitX()));

    // A circle onto a circle: centres together, axes parallel, the offset along the axis.
    const AlignFeature hole{Kind::Circle, Vec3(1, 2, 3), Vec3::UnitZ()};
    const AlignFeature boss{Kind::Circle, Vec3(10, 20, 30), Vec3::UnitZ()};
    const Frame onBoss = alignedPlacement(start, hole, boss, 4.0);
    CHECK(near(placed(onBoss, Vec3(1, 2, 3)), Vec3(10, 20, 34)));

    // A face onto a vertex: through the point, nothing turned; the offset along the face's
    // inward normal.
    const AlignFeature face{Kind::Plane, Vec3(0, 0, 10), Vec3::UnitZ()};
    const AlignFeature corner{Kind::Point, Vec3(7, 8, 9), Vec3::Zero()};
    const Frame atCorner = alignedPlacement(start, face, corner, 1.0);
    CHECK(near(atCorner.zAxis, Vec3::UnitZ()));
    CHECK(near(placed(atCorner, Vec3(0, 0, 10)), Vec3(7, 8, 8)));

    // A face needs a direction.
    const AlignFeature flat{Kind::Plane, Vec3::Zero(), Vec3::Zero()};
    CHECK_THROWS_AS(alignedPlacement(start, flat, face), Error);
}

TEST_CASE("models turn, take angles and sit at an offset from a side", "[document][placement]") {
    const Frame start{{10, 0, 0}, Vec3::UnitX(), Vec3::UnitZ()};
    // A quarter turn about Z through (0, 0, 0) and a typed angle.
    const Frame quarter = rotatedPlacement(start, Vec3::UnitZ(), kPi / 2.0, Vec3::Zero());
    CHECK(near(quarter.origin, Vec3(0, 10, 0)));
    CHECK(near(quarter.xAxis, Vec3::UnitY()));
    const Frame typed = rotatedPlacement(start, Vec3::UnitX(), degToRad(30.0), Vec3(10, 0, 0));
    CHECK(near(typed.origin, start.origin));
    CHECK(near(typed.zAxis, Vec3(0, -0.5, std::sqrt(3.0) / 2.0)));
    CHECK_THROWS_AS(rotatedPlacement(start, Vec3::Zero(), 1.0, Vec3::Zero()), Error);

    // Angles read back as typed, the origin kept.
    const Vec3 angles(degToRad(10.0), degToRad(-35.0), degToRad(120.0));
    const Frame angled = withPlacementAngles(start, angles);
    CHECK(near(angled.origin, start.origin));
    CHECK(near(placementAngles(angled), angles, 1e-9));
    CHECK(near(placementAngles(quarter), Vec3(0, 0, kPi / 2.0), 1e-12));
    // Straight up or down (gimbal lock): the same orientation comes back.
    const Frame up = withPlacementAngles(start, Vec3(0.3, kPi / 2.0, 0.2));
    const Frame again = withPlacementAngles(start, placementAngles(up));
    CHECK(near(again.xAxis, up.xAxis.normalized(), 1e-9));
    CHECK(near(again.zAxis, up.zAxis.normalized(), 1e-9));

    // Offset from a side: the top 2 mm above the other's, the middles lined up in X, the
    // bottoms level.
    const geom3d::Aabb3 casting{Vec3(0, 0, 0), Vec3(50, 40, 20)};
    const geom3d::Aabb3 part{Vec3(100, 100, 100), Vec3(140, 130, 117)};
    const Frame f{{1, 2, 3}, Vec3::UnitX(), Vec3::UnitZ()};
    CHECK(near(offsetFromSide(f, casting, part, 2, BoxSide::Max, 2.0).origin, Vec3(1, 2, 102)));
    CHECK(near(offsetFromSide(f, casting, part, 0, BoxSide::Middle, 0.0).origin,
               Vec3(1 + 120 - 25, 2, 3)));
    CHECK(
        near(offsetFromSide(f, casting, part, 1, BoxSide::Min, 1.5).origin, Vec3(1, 2 + 98.5, 3)));
    CHECK_THROWS_AS(offsetFromSide(f, casting, part, 3, BoxSide::Max, 0.0), Error);
}

TEST_CASE("models align on their exact faces and keep the placement", "[document][placement]") {
    using namespace fixtures::block_pocket;
    CancelToken cancel;
    NullProgress progress;
    Document doc;
    const auto file = std::filesystem::path(OCAM_FIXTURE_DIR) / "block_pocket.step";
    const Uuid part = ::ocam::test::edit(doc).importModel(file, cancel, progress);
    const Uuid other = ::ocam::test::edit(doc).importModel(file, cancel, progress);
    auto face = [&](const Uuid& id, double height) {
        const cad::Model& model = *doc.model(id);
        ShapeRef ref;
        for (const auto& f : cad::findPlanarFaces(model)) {
            if (std::abs(f.height - height) < 1e-6) {
                ref = {id, cad::SubShapeType::Face, f.face,
                       cad::signatureOf(model, cad::SubShapeType::Face, f.face)};
            }
        }
        REQUIRE(ref.index > 0);
        return ref;
    };
    // The other model lies somewhere on its side.
    ::ocam::test::edit(doc).modify("move", [&](Project& p) {
        for (ModelEntry& m : p.models) {
            if (m.id == other) {
                m.placement = Frame{{200, -50, 13}, Vec3::UnitX(), Vec3::UnitY()};
            }
        }
    });
    // Its bottom face onto the part's top, 3 mm up.
    const Frame aligned = alignModel(doc, face(other, 0.0), face(part, kHeight), 3.0);
    ::ocam::test::edit(doc).modify("align", [&](Project& p) {
        for (ModelEntry& m : p.models) {
            if (m.id == other) {
                m.placement = aligned;
            }
        }
    });
    const auto box = doc.modelBounds(other);
    REQUIRE(box);
    CHECK(box->min.z() == Approx(kHeight + 3.0).margin(1e-6));
    CHECK(box->size().z() == Approx(kHeight).margin(1e-6));
    // Both on the same model: refused.
    CHECK_THROWS_AS(alignModel(doc, face(part, 0.0), face(part, kHeight)), Error);

    // The placement is saved and read back as numbers.
    const Project back = projectFromJson(toJson(doc.project()));
    const ModelEntry* entry = back.findModel(other);
    REQUIRE(entry);
    CHECK(near(entry->placement.origin, aligned.origin, 1e-9));
    CHECK(near(entry->placement.zAxis, aligned.zAxis, 1e-9));
}
