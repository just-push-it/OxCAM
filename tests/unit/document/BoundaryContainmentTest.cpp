// SPDX-FileCopyrightText: OxCAM contributors
// SPDX-License-Identifier: GPL-3.0-or-later
//
// The machining boundary of every 3D strategy that has one (DL-0103, #373): each tool
// containment at a positive, a zero and a negative offset, every source of the boundary, and
// boundaries of several loops, nested even-odd.
// No move under the stock's top (cuts, entries, leads, ramps and links alike) may take the tool
// past what its containment allows.

#include "DocumentProbe.hpp"
#include "FixtureSpecs.hpp"
#include "TestProject.hpp"

#include <ocam/cad/Features.hpp>
#include <ocam/cad/SubShape.hpp>
#include <ocam/document/Generate.hpp>
#include <ocam/document/ProjectIo.hpp>
#include <ocam/document/Sketch.hpp>
#include <ocam/foundation/Json.hpp>
#include <ocam/strategies/Common.hpp>
#include <ocam/toolpath/Toolpath.hpp>

#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_string.hpp>
#include <fmt/format.h>

#include <algorithm>
#include <cmath>
#include <filesystem>
#include <limits>
#include <string>
#include <utility>
#include <vector>

using namespace ocam;
using namespace ocam::document;

namespace {

using namespace fixtures::block_pocket;
using Catch::Matchers::ContainsSubstring;

constexpr double kR = 3.0;      // every tool's radius
constexpr double kCorner = 1.0; // the bull nose's corner radius

/// A loop of a boundary source, in the model's plan: a rectangle, its corners rounded.
struct Loop {
    Vec2 lo, hi;
    double corner = 0.0;
};

/// What an operation picks for its boundary.
enum class Pick { None, Rim, Floor, TopAndFloor, RimAndFloor };

/// A boundary source on the block: its kind, the loops it comes to, nested even-odd (#373), and
/// what the operation picks for it (sketch sources draw their loops in a sketch). `reach`: points
/// in plan that roughing, parallel and flat area finishing must cut near.
struct Source {
    const char* kind;
    std::vector<Loop> loops;
    Pick pick = Pick::None;
    std::vector<Vec2> reach = {};
};

/// The signed distance from `p` to a loop: positive outside it.
double loopDistance(const Loop& l, const Vec2& p) {
    const Vec2 c = 0.5 * (l.lo + l.hi);
    const Vec2 h = 0.5 * (l.hi - l.lo) - Vec2::Constant(l.corner);
    const Vec2 q = (p - c).cwiseAbs() - h;
    return q.cwiseMax(0.0).norm() + std::min(std::max(q.x(), q.y()), 0.0) - l.corner;
}

/// The signed distance from `p` to the source's region: positive outside it. The loops lie
/// apart, so the region's outline is all of them and `p` is inside an odd number of them.
double signedDistance(const Source& s, const Vec2& p) {
    double nearest = std::numeric_limits<double>::infinity();
    bool inside = false;
    for (const Loop& l : s.loops) {
        const double d = loopDistance(l, p);
        nearest = std::min(nearest, std::abs(d));
        inside = inside != (d < 0.0);
    }
    return inside ? -nearest : nearest;
}

const Loop kBlock{{0.0, 0.0}, {kLength, kWidth}};
const Loop kPocket{
    {kPocketX, kPocketY}, {kPocketX + kPocketLength, kPocketY + kPocketWidth}, kCornerRadius};
const Source kBox{"box", {kBlock}};
const Source kSilhouette{"silhouette", {kBlock}};
/// The stock: 10 mm larger than the block on every side, so roughing finds material past every
/// boundary on the block.
constexpr double kStockSide = 10.0;
const Source kStockBox{"stock_box",
                       {{{-kStockSide, -kStockSide}, {kLength + kStockSide, kWidth + kStockSide}}}};
/// The pocket's rim, as a closed chain of edges and as the floor's outline.
const Source kRim{"contours", {kPocket}, Pick::Rim};
const Source kFloor{"faces", {kPocket}, Pick::Floor};
/// A rectangle drawn in a sketch over the block: round the pocket and over the top.
const Source kSketch{"sketch", {{{20.0, 10.0}, {80.0, 50.0}}}};

// Stacked boundaries (#373), on the block's top (the pocket is x 30..70, y 20..40).
/// Two nested contours: a ring.
const Source kNested{"sketch",
                     {{{10.0, 5.0}, {90.0, 55.0}}, {{25.0, 15.0}, {75.0, 45.0}}},
                     Pick::None,
                     {{17.5, 30.0}, {50.0, 10.0}}};
/// Three levels: a ring, and an island in its hole (over the pocket).
const Source kThreeLevels{
    "sketch",
    {{{5.0, 3.0}, {95.0, 57.0}}, {{20.0, 12.0}, {80.0, 48.0}}, {{35.0, 20.0}, {65.0, 40.0}}},
    Pick::None,
    {{12.0, 30.0}, {50.0, 30.0}}};
/// Two separate contours: both machined, nothing between them.
const Source kSeparate{"sketch",
                       {{{5.0, 5.0}, {40.0, 55.0}}, {{60.0, 5.0}, {95.0, 55.0}}},
                       Pick::None,
                       {{20.0, 30.0}, {80.0, 30.0}}};
/// Two pockets, the first with a hole.
const Source kPocketsOneHole{
    "sketch",
    {{{5.0, 5.0}, {45.0, 55.0}}, {{15.0, 15.0}, {28.0, 45.0}}, {{55.0, 5.0}, {95.0, 55.0}}},
    Pick::None,
    {{10.0, 30.0}, {36.0, 30.0}, {75.0, 30.0}}};
/// Contours of two kinds nested: the block's top edges, and the pocket floor's outline inside.
const Source kTopAndFloor{"contours", {kBlock, kPocket}, Pick::TopAndFloor, {{15.0, 30.0}}};

struct Fixture {
    Document doc;
    Uuid modelId;
    Uuid setupId;
    CancelToken cancel;
    NullProgress progress;
    std::vector<ShapeRef> rim;
    std::vector<ShapeRef> top; ///< The block's top edges round its outside.
    ShapeRef floor;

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
            if (std::abs(c.z() - kHeight) > 1e-6) {
                continue;
            }
            if (c.x() > kPocketX - 0.1 && c.x() < kPocketX + kPocketLength + 0.1 &&
                c.y() > kPocketY - 0.1 && c.y() < kPocketY + kPocketWidth + 0.1) {
                rim.push_back({modelId, cad::SubShapeType::Edge, i, sig});
            } else if (c.x() < 0.1 || c.x() > kLength - 0.1 || c.y() < 0.1 ||
                       c.y() > kWidth - 0.1) {
                top.push_back({modelId, cad::SubShapeType::Edge, i, sig});
            }
        }
        REQUIRE(rim.size() == 8);
        REQUIRE(top.size() == 4);
        for (const auto& f : cad::findPlanarFaces(model)) {
            if (std::abs(f.height - (kHeight - kPocketDepth)) < 1e-6) {
                floor = {modelId, cad::SubShapeType::Face, f.face,
                         cad::signatureOf(model, cad::SubShapeType::Face, f.face)};
            }
        }
        REQUIRE(floor.index > 0);
    }

    const Setup& setup() const { return *doc.project().findSetup(setupId); }

    /// A sketch of the source's loops (sharp rectangles), on a plane 5 mm over the block.
    Uuid sketchOf(const Source& source) {
        Sketch s;
        s.name = "Boundary";
        s.origin = Vec3(0.0, 0.0, kHeight + 5.0);
        s.xAxis = Vec3::UnitX();
        s.normal = Vec3::UnitZ();
        int id = 0;
        for (const Loop& l : source.loops) {
            const int first = id + 1;
            for (const Vec2& at :
                 {l.lo, Vec2(l.hi.x(), l.lo.y()), l.hi, Vec2(l.lo.x(), l.hi.y())}) {
                SketchEntity e;
                e.id = ++id;
                e.at = at;
                s.entities.push_back(e);
            }
            for (int k = 0; k < 4; ++k) {
                SketchEntity e;
                e.id = ++id;
                e.shape = SketchShape::Line;
                e.points = {first + k, first + (k + 1) % 4, 0};
                s.entities.push_back(e);
            }
        }
        ::ocam::test::edit(doc).modify("sketch", [&](Project& p) { p.sketches.push_back(s); });
        return s.id;
    }

    /// Adds an operation of `type` with the source as its machining boundary; `contact`: Use
    /// contact point (DL-0129), roughing and flat area finishing then with a bull nose (corner
    /// kCorner), whose flat bottom is narrower than the tool.
    Uuid add(const std::string& type, const Source& source, const std::string& containment,
             double offset, bool contact = false) {
        const bool ball = type == "parallel3d" || type == "pencil3d" || type == "steep_shallow3d";
        tooling::Tool tool = testing::withPreset(
            ball      ? tooling::makeBallEndMill(1, 2.0 * kR, 20.0, 60.0)
            : contact ? tooling::makeBullNoseEndMill(1, 2.0 * kR, kCorner, 20.0, 60.0)
                      : tooling::makeFlatEndMill(1, 2.0 * kR, 20.0, 60.0));
        Json params{
            {"boundary", source.kind}, {"boundary_tool", containment}, {"boundary_offset", offset}};
        if (contact) {
            params[std::string(strategies::kBoundaryContactKey)] = true;
        }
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
        switch (source.pick) {
        case Pick::Rim:
            op.geometry = rim;
            break;
        case Pick::Floor:
            op.geometry = {floor};
            break;
        case Pick::TopAndFloor:
            op.geometry = top;
            op.geometry.push_back(floor);
            break;
        case Pick::RimAndFloor:
            op.geometry = rim;
            op.geometry.push_back(floor);
            break;
        case Pick::None:
            break;
        }
        if (std::string(source.kind) == "sketch") {
            op.boundarySketch = sketchOf(source);
        }
        ::ocam::test::edit(doc).modify("op", [&](Project& p) {
            p.tools.tools.push_back(tool);
            p.findSetup(setupId)->operations.push_back(op);
        });
        return op.id;
    }

    toolpath::Toolpath generate(const Uuid& id) {
        const Setup* owner = nullptr;
        const Operation* op = doc.project().findOperation(id, &owner);
        REQUIRE(op != nullptr);
        return generateToolpath(doc, *owner, *op, cancel, progress);
    }

    toolpath::Toolpath generate(const std::string& type, const Source& source,
                                const std::string& containment, double offset) {
        return generate(add(type, source, containment, offset));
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

// The chord tolerance of the strategies and of the boundary's offset, added up.
constexpr double kTol = 0.025;

/// The points of a sampled run with its straight stretches filled in every 0.1 mm (sampleRuns
/// chords only the arcs): a line can leave a region that holds both its ends.
std::vector<Vec3> dense(const std::vector<Vec3>& points) {
    std::vector<Vec3> out;
    for (std::size_t k = 0; k < points.size(); ++k) {
        if (k > 0) {
            const Vec3& a = points[k - 1];
            const int n = static_cast<int>(std::ceil((points[k] - a).norm() / 0.1));
            for (int t = 1; t < n; ++t) {
                out.push_back(a + (points[k] - a) * (static_cast<double>(t) / n));
            }
        }
        out.push_back(points[k]);
    }
    return out;
}

/// The farthest the tool's centre goes past the source's outline under the stock's top, every
/// move taken (the toolpath is in the WCS, the source in the model). Checks it against `limit`
/// (checkContained: the containment's), naming the first move that breaks it. `cuts`: the
/// toolpath must go under the stock's top.
double checkWithin(const Fixture& f, const toolpath::Toolpath& tp, const Source& source,
                   double limit, bool cuts = true) {
    const Vec3 origin = f.setup().wcs.origin; // model = WCS + origin
    double farthest = -1e9;
    std::size_t under = 0;
    bool reported = false;
    for (const auto& run : toolpath::sampleRuns(tp, 0.001)) {
        for (const Vec3& q : dense(run.points)) {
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
    if (cuts) {
        CHECK(under > 0);
    }
    return farthest;
}

double checkContained(const Fixture& f, const toolpath::Toolpath& tp, const Source& source,
                      const std::string& containment, double offset, bool cuts = true) {
    return checkWithin(f, tp, source, allowed(containment, offset), cuts);
}

/// Every one of the source's reach points has a cut near it (within the tool's radius, in plan,
/// under the stock's top): each region is machined.
void checkReached(const Fixture& f, const toolpath::Toolpath& tp, const Source& source) {
    const Vec3 origin = f.setup().wcs.origin;
    for (const Vec2& point : source.reach) {
        bool cut = false;
        for (const auto& run : toolpath::sampleRuns(tp, 0.01)) {
            for (const Vec3& q : dense(run.points)) {
                if (q.z() < -1e-6 && ((q + origin).head<2>() - point).norm() <= kR) {
                    cut = true;
                    break;
                }
            }
            if (cut) {
                break;
            }
        }
        INFO("no cut near " << point.x() << ", " << point.y());
        CHECK(cut);
    }
}

/// The strategies that cut all over the block's top inside a boundary (pencil, waterline,
/// contour and steep and shallow finishing cut only at walls and corners).
bool coversTop(const std::string& type) {
    return type == "zlevel_rough" || type == "parallel3d" || type == "flat3d";
}

/// One strategy: every containment at +5, 0 and -5 on the part's box, then every source, then
/// stacked boundaries (#373).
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
                    // Parallel passes end where the ball leaves the block's edge (DL-0138).
                    const double most = allowed(containment, offset);
                    CHECK(farthest >= (type == "parallel3d" ? std::min(most, kR) : most) - 0.1);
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
    const std::pair<const char*, const Source*> stacked[] = {
        {"two nested", &kNested},
        {"three levels", &kThreeLevels},
        {"two separate", &kSeparate},
        {"two, one with a hole", &kPocketsOneHole},
        {"edges round a face", &kTopAndFloor}};
    for (const auto& [name, source] : stacked) {
        for (const char* containment : {"inside", "center", "outside"}) {
            DYNAMIC_SECTION(type << ", stacked: " << name << ", " << containment) {
                const auto tp = f.generate(type, *source, containment, 0.0);
                checkContained(f, tp, *source, containment, 0.0, false);
                if (coversTop(type)) {
                    checkReached(f, tp, *source);
                }
            }
        }
    }
    // The offset grows the region and shrinks its holes.
    for (const char* containment : {"inside", "center", "outside"}) {
        for (const double offset : {5.0, -5.0}) {
            DYNAMIC_SECTION(type << ", stacked: two nested, " << containment << " at offset "
                                 << offset) {
                const auto tp = f.generate(type, kNested, containment, offset);
                checkContained(f, tp, kNested, containment, offset, false);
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

TEST_CASE("use contact point: every 3D strategy", "[document][boundary][containment][contact]") {
    // The containment no longer applies ("outside" would let the centre past the boundary).
    // Roughing and flat area finishing keep the bull nose's flat bottom inside: the centre comes
    // to the flat's radius inside. Finishing keeps the contact inside: the centre within the
    // tool's radius of it, and on the block's flat top, where a ball touches under its axis,
    // inside.
    Fixture f;
    for (const char* type : {"zlevel_rough", "flat3d", "parallel3d", "waterline3d", "contour3d",
                             "pencil3d", "steep_shallow3d"}) {
        for (const double offset : {5.0, -5.0}) {
            DYNAMIC_SECTION(type << " at offset " << offset) {
                const std::string t = type;
                const auto tp = f.generate(f.add(t, kBox, "outside", offset, true));
                std::string warnings;
                for (const std::string& w : tp.warnings) {
                    warnings += "\n  " + w;
                }
                INFO("warnings:" << warnings);
                if (t == "zlevel_rough" || t == "flat3d") {
                    const double limit = offset - (kR - kCorner);
                    const double farthest = checkWithin(f, tp, kBox, limit);
                    if (t == "zlevel_rough") {
                        CHECK(farthest >= limit - 0.1);
                    }
                } else {
                    checkWithin(f, tp, kBox, offset + kR, t != "pencil3d");
                    if (t == "parallel3d" && offset < 0.0) {
                        // The cuts (the leads keep to the radius round it).
                        const Vec3 origin = f.setup().wcs.origin;
                        double farthest = -1e9;
                        for (const auto& run : toolpath::sampleRuns(tp, 0.001)) {
                            if (run.feedClass != toolpath::FeedClass::Cut) {
                                continue;
                            }
                            for (const Vec3& q : dense(run.points)) {
                                farthest = std::max(farthest,
                                                    signedDistance(kBox, (q + origin).head<2>()));
                            }
                        }
                        CHECK(farthest <= offset + kTol);
                        CHECK(farthest >= offset - 0.1);
                    }
                }
            }
        }
    }
}

TEST_CASE("a machining boundary's loops that touch or cross are refused",
          "[document][boundary][containment]") {
    Fixture f;
    SECTION("sketch profiles that cross") {
        const Source crossing{"sketch",
                              {{{10.0, 10.0}, {50.0, 50.0}}, {{30.0, 20.0}, {70.0, 40.0}}}};
        const Uuid id = f.add("parallel3d", crossing, "inside", 0.0);
        CHECK_THROWS_WITH(f.generate(id), ContainsSubstring("touch or cross") &&
                                              ContainsSubstring("profiles of sketch 'Boundary'"));
    }
    SECTION("a chain of edges on a face's outline") {
        const Source both{"contours", {kPocket}, Pick::RimAndFloor};
        const Uuid id = f.add("parallel3d", both, "inside", 0.0);
        CHECK_THROWS_WITH(f.generate(id),
                          ContainsSubstring("the selected contours touch or cross"));
    }
}

TEST_CASE("a project that machined outside its machining boundary must choose a containment",
          "[document][boundary][containment][io]") {
    // Machining outside a boundary is no longer offered (#373). An older project's operation
    // that machined inside keeps its containment; one that machined outside opens with a note
    // and refuses to generate until its containment is chosen.
    Fixture f;
    const Uuid inside = f.add("zlevel_rough", kBox, "center", 0.0);
    const Uuid outside = f.add("parallel3d", kBox, "inside", -20.0);
    Json saved = toJson(f.doc.project());
    for (Json& op : saved.at("setups").at(0).at("operations")) {
        const bool out = op.at("id").get<std::string>() == outside.toString();
        op.at("parameters")["boundary_side"] = out ? "outside" : "inside";
    }
    std::vector<std::string> notes;
    const Project opened = projectFromJson(saved, "project.json", &notes);
    REQUIRE(notes.size() == 1);
    CHECK_THAT(notes.front(),
               ContainsSubstring("Operation 'parallel3d'") && ContainsSubstring("Containment"));
    const Operation* in = opened.findOperation(inside);
    const Operation* out = opened.findOperation(outside);
    REQUIRE(in);
    REQUIRE(out);
    CHECK_FALSE(in->parameters.contains("boundary_side"));
    CHECK_FALSE(out->parameters.contains("boundary_side"));
    CHECK(in->parameters.at("boundary_tool") == "center");
    CHECK(out->parameters.at("boundary_tool") == kNoContainment);
    ::ocam::test::edit(f.doc).modify("open", [&](Project& p) { p = opened; });
    CHECK_THROWS_WITH(f.generate(outside), ContainsSubstring("Containment"));
    CHECK_FALSE(f.generate(inside).moves.empty());
    // Choosing one generates again.
    ::ocam::test::edit(f.doc).modify("choose", [&](Project& p) {
        p.findOperation(outside)->parameters["boundary_tool"] = "inside";
    });
    CHECK_FALSE(f.generate(outside).moves.empty());
}

TEST_CASE("an older project with a side and a boundary that is not a kind opens",
          "[document][boundary][containment][io]") {
    // A boundary of null (a hand-edited file) bounds nothing, as none: the side goes, with no
    // note, and the project opens (CodeRabbit on #380).
    Fixture f;
    const Uuid inside = f.add("zlevel_rough", kBox, "center", 0.0);
    const Uuid outside = f.add("parallel3d", kBox, "inside", 0.0);
    Json saved = toJson(f.doc.project());
    for (Json& op : saved.at("setups").at(0).at("operations")) {
        const bool out = op.at("id").get<std::string>() == outside.toString();
        op.at("parameters")["boundary_side"] = out ? "outside" : "inside";
        op.at("parameters")["boundary"] = nullptr;
    }
    std::vector<std::string> notes;
    Project opened;
    REQUIRE_NOTHROW(opened = projectFromJson(saved, "project.json", &notes));
    CHECK(notes.empty());
    for (const Uuid& id : {inside, outside}) {
        const Operation* op = opened.findOperation(id);
        REQUIRE(op);
        CHECK_FALSE(op->parameters.contains("boundary_side"));
        CHECK(op->parameters.at("boundary_tool") != kNoContainment);
    }
}

TEST_CASE("use contact point: an offset that leaves no contact region machines nothing",
          "[document][boundary][containment][contact]") {
    // The box is 60 wide: an offset of -31 leaves no contact region, while the tool centres
    // within the radius of it would still make a strip 4 wide (CodeRabbit on #382).
    Fixture f;
    for (const char* type :
         {"parallel3d", "waterline3d", "contour3d", "pencil3d", "steep_shallow3d"}) {
        DYNAMIC_SECTION(type) {
            const auto tp = f.generate(f.add(type, kBox, "inside", -31.0, true));
            bool cuts = false;
            for (const toolpath::Move& m : tp.moves) {
                cuts = cuts || m.feedClass == toolpath::FeedClass::Cut;
            }
            CHECK_FALSE(cuts);
            CHECK(std::find(tp.warnings.begin(), tp.warnings.end(),
                            "the machining boundary leaves nothing to machine") !=
                  tp.warnings.end());
        }
    }
}

TEST_CASE("use contact point: waterline and 3D contour finish the walls inside the boundary",
          "[document][boundary][containment][contact]") {
    // At the levels down the block's sides the tool is held by the wall beside it: it touches
    // the wall, which is on the silhouette (CodeRabbit on #382). The passes round the block run
    // the tool's radius out from its sides.
    Fixture f;
    const Source silhouette{"silhouette", {kBlock}};
    for (const char* type : {"waterline3d", "contour3d"}) {
        DYNAMIC_SECTION(type) {
            const auto tp = f.generate(f.add(type, silhouette, "inside", 0.0, true));
            const Vec3 origin = f.setup().wcs.origin;
            double along = 0.0; // the length cut round the block's sides, below its top
            for (const auto& run : toolpath::sampleRuns(tp, 0.5)) {
                if (run.feedClass != toolpath::FeedClass::Cut) {
                    continue;
                }
                for (std::size_t k = 1; k < run.points.size(); ++k) {
                    const Vec3 q = run.points[k] + origin;
                    if (q.z() < kHeight - 1.0 &&
                        std::abs(signedDistance(silhouette, q.head<2>()) - kR) < 0.1) {
                        along += (run.points[k] - run.points[k - 1]).head<2>().norm();
                    }
                }
            }
            // Round the block (320 mm) at least once.
            CHECK(along > 300.0);
        }
    }
}
