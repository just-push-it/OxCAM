// SPDX-FileCopyrightText: OxCAM contributors
// SPDX-License-Identifier: GPL-3.0-or-later
//
// The machining boundary of every 3D strategy that has one (DL-0103, #373): each tool
// containment at a positive, a zero and a negative offset, and every source of the boundary.
// No move under the stock's top (cuts, entries, leads, ramps and links alike) may take the tool
// past what its containment allows.

#include "DocumentProbe.hpp"
#include "FixtureSpecs.hpp"
#include "TestProject.hpp"

#include <ocam/cad/Features.hpp>
#include <ocam/cad/SubShape.hpp>
#include <ocam/document/Generate.hpp>
#include <ocam/document/Sketch.hpp>
#include <ocam/foundation/Json.hpp>
#include <ocam/toolpath/Toolpath.hpp>

#include <catch2/catch_test_macros.hpp>
#include <fmt/format.h>

#include <algorithm>
#include <cmath>
#include <filesystem>
#include <string>
#include <vector>

using namespace ocam;
using namespace ocam::document;

namespace {

using namespace fixtures::block_pocket;

constexpr double kR = 3.0; // every tool's radius

/// A boundary source on the block, as the rounded rectangle it comes to in the model's plan.
struct Source {
    const char* kind;
    Vec2 lo, hi;
    double corner = 0.0; ///< Its corners' radius.
};

/// The signed distance from `p` to the source's outline: positive outside it.
double signedDistance(const Source& s, const Vec2& p) {
    const Vec2 c = 0.5 * (s.lo + s.hi);
    const Vec2 h = 0.5 * (s.hi - s.lo) - Vec2::Constant(s.corner);
    const Vec2 q = (p - c).cwiseAbs() - h;
    return q.cwiseMax(0.0).norm() + std::min(std::max(q.x(), q.y()), 0.0) - s.corner;
}

const Source kBox{"box", {0.0, 0.0}, {kLength, kWidth}};
const Source kSilhouette{"silhouette", {0.0, 0.0}, {kLength, kWidth}};
/// The stock: 10 mm larger than the block on every side, so roughing finds material past every
/// boundary on the block.
constexpr double kStockSide = 10.0;
const Source kStockBox{
    "stock_box", {-kStockSide, -kStockSide}, {kLength + kStockSide, kWidth + kStockSide}};
/// The pocket's rim, as a closed chain of edges and as the floor's outline.
const Source kRim{"contours",
                  {kPocketX, kPocketY},
                  {kPocketX + kPocketLength, kPocketY + kPocketWidth},
                  kCornerRadius};
const Source kFloor{"faces",
                    {kPocketX, kPocketY},
                    {kPocketX + kPocketLength, kPocketY + kPocketWidth},
                    kCornerRadius};
/// A rectangle drawn in a sketch over the block: round the pocket and over the top.
const Source kSketch{"sketch", {20.0, 10.0}, {80.0, 50.0}};

struct Fixture {
    Document doc;
    Uuid modelId;
    Uuid setupId;
    CancelToken cancel;
    NullProgress progress;
    std::vector<ShapeRef> rim;
    ShapeRef floor;
    Uuid sketchId;

    Fixture() {
        modelId = ::ocam::test::edit(doc).importModel(
            std::filesystem::path(OCAM_FIXTURE_DIR) / "block_pocket.step", cancel, progress);
        setupId = ::ocam::test::edit(doc).addSetup(modelId);
        ::ocam::test::edit(doc).modify("stock", [&](Project& p) {
            Stock& stock = p.findSetup(setupId)->stock;
            stock.offsetSide = kStockSide;
            stock.offsetTop = 1.0;
        });
        const cad::Model& model = *doc.model(modelId);
        for (int i = 1; i <= cad::subShapeCount(model, cad::SubShapeType::Edge); ++i) {
            const auto sig = cad::signatureOf(model, cad::SubShapeType::Edge, i);
            const Vec3& c = sig.centroid;
            if (std::abs(c.z() - kHeight) < 1e-6 && c.x() > kPocketX - 0.1 &&
                c.x() < kPocketX + kPocketLength + 0.1 && c.y() > kPocketY - 0.1 &&
                c.y() < kPocketY + kPocketWidth + 0.1) {
                rim.push_back({modelId, cad::SubShapeType::Edge, i, sig});
            }
        }
        REQUIRE(rim.size() == 8);
        for (const auto& f : cad::findPlanarFaces(model)) {
            if (std::abs(f.height - (kHeight - kPocketDepth)) < 1e-6) {
                floor = {modelId, cad::SubShapeType::Face, f.face,
                         cad::signatureOf(model, cad::SubShapeType::Face, f.face)};
            }
        }
        REQUIRE(floor.index > 0);
        // The sketch's rectangle, on a plane 5 mm over the block.
        Sketch s;
        s.name = "Boundary";
        s.origin = Vec3(0.0, 0.0, kHeight + 5.0);
        s.xAxis = Vec3::UnitX();
        s.normal = Vec3::UnitZ();
        const auto point = [](int id, const Vec2& at) {
            SketchEntity e;
            e.id = id;
            e.at = at;
            return e;
        };
        const auto line = [](int id, int a, int b) {
            SketchEntity e;
            e.id = id;
            e.shape = SketchShape::Line;
            e.points = {a, b, 0};
            return e;
        };
        s.entities = {point(1, kSketch.lo), point(2, {kSketch.hi.x(), kSketch.lo.y()}),
                      point(3, kSketch.hi), point(4, {kSketch.lo.x(), kSketch.hi.y()}),
                      line(5, 1, 2),        line(6, 2, 3),
                      line(7, 3, 4),        line(8, 4, 1)};
        sketchId = s.id;
        ::ocam::test::edit(doc).modify("sketch", [&](Project& p) { p.sketches.push_back(s); });
    }

    const Setup& setup() const { return *doc.project().findSetup(setupId); }

    toolpath::Toolpath generate(const std::string& type, const Source& source,
                                const std::string& containment, double offset) {
        const bool ball = type == "parallel3d" || type == "pencil3d" || type == "steep_shallow3d";
        tooling::Tool tool =
            testing::withPreset(ball ? tooling::makeBallEndMill(1, 2.0 * kR, 20.0, 60.0)
                                     : tooling::makeFlatEndMill(1, 2.0 * kR, 20.0, 60.0));
        Json params{
            {"boundary", source.kind}, {"boundary_tool", containment}, {"boundary_offset", offset}};
        PresetOverrides overrides = testing::stepDown(5.0);
        if (type == "zlevel_rough") {
            // A boundary leaves a ring of stock standing round it: the slot inside it, closed,
            // is entered by a helix as small as it takes.
            params.update(
                Json{{"fine_step_down", 0.0}, {"flat_levels", true}, {"min_helix_radius", 0.1}});
            overrides = testing::stepDown(8.0);
        } else if (type == "parallel3d") {
            params["scallop_height"] = 0.2;
        } else if (type == "contour3d") {
            params["scallop_height"] = 0.2;
        } else if (type == "steep_shallow3d") {
            params.update(Json{{"steep_scallop", 0.2}, {"shallow_scallop", 0.2}});
        } else if (type == "pencil3d") {
            params["reference_diameter"] = 12.0;
        }
        Operation op;
        op.name = type;
        op.type = type;
        op.toolId = tool.id;
        op.presetId = tool.presets.front().id;
        op.parameters = std::move(params);
        op.presetOverrides = overrides;
        if (std::string(source.kind) == "contours") {
            op.geometry = rim;
        } else if (std::string(source.kind) == "faces") {
            op.geometry = {floor};
        } else if (std::string(source.kind) == "sketch") {
            op.boundarySketch = sketchId;
        }
        ::ocam::test::edit(doc).modify("op", [&](Project& p) {
            p.tools.tools.push_back(tool);
            p.findSetup(setupId)->operations.push_back(op);
        });
        const Setup* owner = nullptr;
        const Operation* added = doc.project().findOperation(op.id, &owner);
        return generateToolpath(doc, *owner, *added, cancel, progress);
    }
};

/// How far past the source's outline the tool's centre may go with this containment.
double allowed(const std::string& containment, double offset) {
    if (containment == "inside") {
        return offset - kR;
    }
    if (containment == "center") {
        return offset;
    }
    return offset + kR + std::max(0.05, 0.05 * kR);
}

constexpr double kTol = 0.02; // sampling and chord tolerance

/// The farthest the tool's centre goes past the source's outline under the stock's top, every
/// move taken (the toolpath is in the WCS, the source in the model). Checks it against the
/// containment, naming the first move that breaks it.
double checkContained(const Fixture& f, const toolpath::Toolpath& tp, const Source& source,
                      const std::string& containment, double offset) {
    const Vec3 origin = f.setup().wcs.origin; // model = WCS + origin
    const double limit = allowed(containment, offset);
    double farthest = -1e9;
    std::size_t under = 0;
    bool reported = false;
    for (const auto& run : toolpath::sampleRuns(tp, 0.001)) {
        for (const Vec3& q : run.points) {
            if (q.z() > -1e-6) {
                continue; // at or over the stock's top: nothing to touch
            }
            ++under;
            const Vec3 at = q + origin;
            const double d = signedDistance(source, at.head<2>());
            farthest = std::max(farthest, d);
            if (d > limit + kTol && !reported) {
                reported = true;
                // The moves round the one nearest the point, in model coordinates.
                std::size_t near = 0;
                for (std::size_t k = 0; k < tp.moves.size(); ++k) {
                    if ((tp.moves[k].end - q).norm() < (tp.moves[near].end - q).norm()) {
                        near = k;
                    }
                }
                std::string around;
                for (std::size_t k = near > 3 ? near - 3 : 0;
                     k < std::min(tp.moves.size(), near + 3); ++k) {
                    const toolpath::Move& m = tp.moves[k];
                    const Vec3 e = m.end + origin;
                    around += fmt::format("\n  move {} kind {} class {} to {:.3f}, {:.3f}, {:.3f}",
                                          k, static_cast<int>(m.kind),
                                          static_cast<int>(m.feedClass), e.x(), e.y(), e.z());
                }
                INFO(fmt::format("{} past the boundary by {:.4f} (allowed {:.4f}) at {:.3f}, "
                                 "{:.3f}, {:.3f}, feed class {}{}",
                                 source.kind, d, limit, at.x(), at.y(), at.z(),
                                 static_cast<int>(run.feedClass), around));
                CHECK(d <= limit + kTol);
            }
        }
    }
    CHECK_FALSE(reported);
    CHECK(under > 0);
    return farthest;
}

/// One strategy: every containment at +5, 0 and -5 on the part's box, then every source.
void checkStrategy(const std::string& type) {
    Fixture f;
    // On the box the material reaches past the boundary (the stock over the block's top and
    // round it): roughing and parallel finishing go as far as their containment lets them.
    const bool reaches = type == "zlevel_rough" || type == "parallel3d";
    for (const char* containment : {"inside", "center", "outside"}) {
        for (const double offset : {5.0, 0.0, -5.0}) {
            DYNAMIC_SECTION(type << ", " << containment << " at offset " << offset) {
                const auto tp = f.generate(type, kBox, containment, offset);
                const double farthest = checkContained(f, tp, kBox, containment, offset);
                if (reaches) {
                    std::string warnings;
                    for (const std::string& w : tp.warnings) {
                        warnings += "\n  " + w;
                    }
                    INFO("warnings:" << warnings);
                    CHECK(farthest >= allowed(containment, offset) - 0.1);
                }
            }
        }
    }
    for (const Source* source : {&kSilhouette, &kStockBox, &kRim, &kFloor, &kSketch}) {
        for (const char* containment : {"inside", "center", "outside"}) {
            DYNAMIC_SECTION(type << ", " << source->kind << ", " << containment) {
                const auto tp = f.generate(type, *source, containment, 0.0);
                checkContained(f, tp, *source, containment, 0.0);
            }
        }
    }
}

} // namespace

TEST_CASE("machining boundary containment: 3D roughing", "[document][boundary][containment]") {
    checkStrategy("zlevel_rough");
}
TEST_CASE("machining boundary containment: parallel", "[document][boundary][containment]") {
    checkStrategy("parallel3d");
}
TEST_CASE("machining boundary containment: waterline", "[document][boundary][containment]") {
    checkStrategy("waterline3d");
}
TEST_CASE("machining boundary containment: 3D contour", "[document][boundary][containment]") {
    checkStrategy("contour3d");
}
TEST_CASE("machining boundary containment: flat area", "[document][boundary][containment]") {
    checkStrategy("flat3d");
}
TEST_CASE("machining boundary containment: pencil", "[document][boundary][containment]") {
    checkStrategy("pencil3d");
}
TEST_CASE("machining boundary containment: steep and shallow",
          "[document][boundary][containment]") {
    checkStrategy("steep_shallow3d");
}
