// SPDX-FileCopyrightText: OxCAM contributors
// SPDX-License-Identifier: GPL-3.0-or-later
//
// Outlines on a cylinder about a rotary axis (#274): one click on an edge of a groove wrapped
// around a part takes its whole outline, the short edges that close it included.

#include "FixtureSpecs.hpp"

#include <ocam/cad/Model.hpp>
#include <ocam/cad/SubShape.hpp>

#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_floating_point.hpp>

#include <algorithm>
#include <filesystem>
#include <set>
#include <vector>

using namespace ocam;
using Catch::Matchers::WithinAbs;
using Kind = cad::SubShapeGeometry::Kind;

namespace {

/// The edges between the shaft's surface and the track's face: the track's two rims.
std::vector<int> rimEdges(const cad::Model& model) {
    std::vector<int> out;
    for (int e = 1; e <= cad::subShapeCount(model, cad::SubShapeType::Edge); ++e) {
        bool shaft = false, track = false;
        for (const int f : cad::facesAround(model, cad::SubShapeType::Edge, e)) {
            const cad::SubShapeGeometry g =
                cad::subShapeGeometry(model, cad::SubShapeType::Face, f);
            shaft = shaft || (g.kind == Kind::Cylinder &&
                              std::abs(g.radius - fixtures::barrel_cam::kRadius) < 1e-6);
            track = track || g.kind == Kind::Surface;
        }
        if (shaft && track) {
            out.push_back(e);
        }
    }
    return out;
}

double lengthOf(const cad::Model& model, const std::vector<int>& edges) {
    double sum = 0.0;
    for (const int e : edges) {
        sum += cad::signatureOf(model, cad::SubShapeType::Edge, e).measure;
    }
    return sum;
}

} // namespace

TEST_CASE("an outline on a cylinder about the rotary axis", "[cad][subshape][wrap]") {
    using namespace fixtures::barrel_cam;
    const cad::Model model =
        cad::Model::importStep(std::filesystem::path(OCAM_FIXTURE_DIR) / "barrel_cam.step");
    const Vec3 origin = Vec3::Zero();
    const Vec3 axis = Vec3::UnitX();
    const std::vector<int> rims = rimEdges(model);
    // Each rim is cut at the shaft's seam and where the track's face starts: a short edge
    // between them, and the rest of the way round.
    REQUIRE(rims.size() >= 4);

    SECTION("a click on any edge of a rim takes the whole rim, the short edge with it") {
        std::set<std::vector<int>> loops;
        for (const int e : rims) {
            std::vector<int> loop = cad::edgeLoopAround(model, e, origin, axis);
            INFO("edge " << e);
            CHECK(std::find(loop.begin(), loop.end(), e) != loop.end());
            CHECK(loop.size() >= 2);
            // A rim goes once round the part: longer than the shaft's circumference.
            CHECK(lengthOf(model, loop) > 2.0 * kPi * kRadius);
            // Each edge on to the next, end to start, the last back to the first.
            for (std::size_t k = 0; k < loop.size(); ++k) {
                const auto [a0, a1] = cad::edgeVertices(model, loop[k]);
                const auto [b0, b1] = cad::edgeVertices(model, loop[(k + 1) % loop.size()]);
                CHECK((a0 == b0 || a0 == b1 || a1 == b0 || a1 == b1));
            }
            // A short edge closes it.
            CHECK(std::any_of(loop.begin(), loop.end(), [&](int i) {
                return cad::signatureOf(model, cad::SubShapeType::Edge, i).measure < 20.0;
            }));
            std::sort(loop.begin(), loop.end());
            loops.insert(loop);
        }
        // The two rims, every rim edge in one of them.
        REQUIRE(loops.size() == 2);
        std::vector<int> all;
        for (const std::vector<int>& l : loops) {
            all.insert(all.end(), l.begin(), l.end());
        }
        std::sort(all.begin(), all.end());
        std::vector<int> sorted = rims;
        std::sort(sorted.begin(), sorted.end());
        CHECK(all == sorted);
        // Mirror images of each other: as long.
        CHECK_THAT(lengthOf(model, *loops.begin()),
                   WithinAbs(lengthOf(model, *loops.rbegin()), 0.01));
    }

    SECTION("the seam is no part of an outline: an end of the shaft is its circle alone") {
        for (int e = 1; e <= cad::subShapeCount(model, cad::SubShapeType::Edge); ++e) {
            const cad::SubShapeGeometry g =
                cad::subShapeGeometry(model, cad::SubShapeType::Edge, e);
            if (g.kind == Kind::Circle) {
                CHECK(cad::edgeLoopAround(model, e, origin, axis) == std::vector<int>{e});
            }
        }
    }

    SECTION("only about the axis given") {
        const int e = rims.front();
        CHECK(cad::edgeLoopAround(model, e, origin + Vec3(0.0, 1.0, 0.0), axis).empty());
        CHECK(cad::edgeLoopAround(model, e, origin, Vec3::UnitZ()).empty());
        // The loops across a tool axis find none: the rim is not on a flat face.
        CHECK(cad::edgeLoopOf(model, e, Vec3::UnitZ()) == std::vector<int>{e});
    }
}
