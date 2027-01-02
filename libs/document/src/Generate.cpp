// SPDX-FileCopyrightText: OxCAM contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#include "ocam/document/Generate.hpp"

#include "BreakEdges.hpp"
#include "InputKeys.hpp"
#include "ocam/document/FixtureHits.hpp"
#include "ocam/document/Formulas.hpp"
#include "ocam/document/HoleSelection.hpp"
#include "ocam/document/LatheFitting.hpp"
#include "ocam/document/LatheMachine.hpp"
#include "ocam/document/Patterns.hpp"
#include "ocam/document/PostSetup.hpp"
#include "ocam/document/Probing.hpp"
#include "ocam/document/ProjectIo.hpp"
#include "ocam/document/Simulate.hpp"
#include "ocam/document/Snippets.hpp"
#include "ocam/document/SoftJaws.hpp"
#include "ocam/document/ToolpathCache.hpp"
#include "ocam/document/Workholding.hpp"

#include <ocam/cad/Chain.hpp>
#include <ocam/cad/Features.hpp>
#include <ocam/cad/FloorRim.hpp>
#include <ocam/cad/Revolve.hpp>
#include <ocam/cad/Ruled.hpp>
#include <ocam/cad/Section.hpp>
#include <ocam/cad/Tessellation.hpp>
#include <ocam/foundation/Error.hpp>
#include <ocam/foundation/Formula.hpp>
#include <ocam/foundation/Sha256.hpp>
#include <ocam/foundation/Version.hpp>
#include <ocam/geom2d/Clip.hpp>
#include <ocam/geom2d/PathOps.hpp>
#include <ocam/machine/Kinematics.hpp>
#include <ocam/sim/Compare.hpp>
#include <ocam/sim/Rest.hpp>
#include <ocam/strategies/Avoidance.hpp>
#include <ocam/strategies/BackBore.hpp>
#include <ocam/strategies/EdgeBreak.hpp>
#include <ocam/strategies/MultiAxis.hpp>
#include <ocam/strategies/Probing.hpp>
#include <ocam/strategies/Strategies.hpp>
#include <ocam/strategies/Surface.hpp>
#include <ocam/strategies/Turning.hpp>
#include <ocam/tooling/Profile.hpp>
#include <ocam/tooling/TurningHolder.hpp>
#include <ocam/toolpath/Compensation.hpp>
#include <ocam/toolpath/Smoothing.hpp>

#include <fmt/format.h>
#include <fmt/ranges.h>

#include <algorithm>
#include <array>
#include <cctype>
#include <cmath>
#include <functional>
#include <iterator>
#include <limits>
#include <map>
#include <memory>
#include <optional>
#include <set>
#include <tuple>
#include <utility>

namespace ocam::document {
namespace {

using strategies::Context;

Error userError(const std::string& message) {
    return Error(ErrorCode::InvalidArgument, message);
}

/// The refusal of a toolpath with a feed move at a feed of 0 (ADR-0004): what the toolpath does
/// at that feed ("cuts") and which feed of the cutting preset it is ("feed rate"). `own`: the 0
/// is the operation's own value, not the preset's, so that is where to set it (#368).
Error zeroFeedError(std::string_view does, std::string_view feed, const std::string& presetName,
                    int toolNumber, bool own) {
    if (own) {
        return userError(fmt::format("the toolpath {} but the operation's own {} is 0: set it in "
                                     "its speeds and feeds",
                                     does, feed));
    }
    return userError(fmt::format("the toolpath {} but the {} of the cutting preset '{}' of T{} is "
                                 "0: set it in the preset or in the operation's speeds and feeds",
                                 does, feed, presetName, toolNumber));
}

/// Why a turning tool (or a hole tool on a lathe) is refused near the chuck, as the fixture hits
/// of multi-axis toolpaths say it (DL-0106): `who` ("T3's insert") comes within the setup's
/// fixture clearance of the bodies `near` names, or touches them (`touches`), in how many places
/// and where the first is, in the display unit, and only the fixes that apply (`fixes`, then
/// lowering the clearance where nothing touches; "{them}" in a fix names the bodies as "it" or
/// "them"). Positions are (radius, 0, z).
Error latheFixtureError(const std::string& who, const std::vector<sim::FixtureCollision>& near,
                        bool touches, const Setup& setup, LengthUnit unit,
                        std::vector<std::string> fixes) {
    std::vector<std::string> bodies;
    for (const sim::FixtureCollision& c : near) {
        const std::string quoted = fmt::format("'{}'", c.body);
        if (std::find(bodies.begin(), bodies.end(), quoted) == bodies.end()) {
            bodies.push_back(quoted);
        }
    }
    const std::string what =
        bodies.size() == 1
            ? bodies.front()
            : fmt::format("{} and {}",
                          fmt::join(std::vector(bodies.begin(), bodies.end() - 1), ", "),
                          bodies.back());
    const sim::FixtureCollision& first = near.front();
    const std::string place =
        fmt::format("Z {}, Ø {} {}", lengthNumber(first.position.z(), unit),
                    lengthNumber(2.0 * first.position.x(), unit), toString(unit));
    const std::string where =
        near.size() == 1 ? fmt::format("at {}", place)
                         : fmt::format("in {} places, the first at {}", near.size(), place);
    if (!touches) {
        fixes.emplace_back("lower the setup's fixture clearance");
    }
    for (std::string& fix : fixes) {
        if (const auto at = fix.find("{them}"); at != std::string::npos) {
            fix.replace(at, 6, bodies.size() == 1 ? "it" : "them");
        }
    }
    std::string fixText;
    for (std::size_t i = 0; i < fixes.size(); ++i) {
        if (i > 0) {
            fixText += i + 1 == fixes.size() ? (fixes.size() > 2 ? ", or " : " or ") : ", ";
        }
        fixText += fixes[i];
    }
    return userError(
        touches ? fmt::format("{} touches or cuts into {} {}. To fix it: {}.", who, what, where,
                              fixText)
                : fmt::format("{} comes within the setup's fixture clearance ({}) of {} {}. To "
                              "fix it: {}.",
                              who, lengthText(setup.fixtureClearance, unit), what, where, fixText));
}

// Convex hull (monotone chain) of points, counter-clockwise.
std::vector<Vec2> convexHull(std::vector<Vec2> pts) {
    std::sort(pts.begin(), pts.end(), [](const Vec2& a, const Vec2& b) {
        return a.x() < b.x() || (a.x() == b.x() && a.y() < b.y());
    });
    pts.erase(std::unique(pts.begin(), pts.end(),
                          [](const Vec2& a, const Vec2& b) { return (a - b).norm() < 1e-12; }),
              pts.end());
    if (pts.size() < 3) {
        return pts;
    }
    auto cross = [](const Vec2& o, const Vec2& a, const Vec2& b) {
        return (a.x() - o.x()) * (b.y() - o.y()) - (a.y() - o.y()) * (b.x() - o.x());
    };
    std::vector<Vec2> hull(2 * pts.size());
    std::size_t k = 0;
    for (const Vec2& p : pts) {
        while (k >= 2 && cross(hull[k - 2], hull[k - 1], p) <= 0) {
            --k;
        }
        hull[k++] = p;
    }
    for (std::size_t i = pts.size() - 1, lower = k + 1; i-- > 0;) {
        while (k >= lower && cross(hull[k - 2], hull[k - 1], pts[i]) <= 0) {
            --k;
        }
        hull[k++] = pts[i];
    }
    hull.resize(k - 1);
    return hull;
}

struct StockInWcs {
    geom2d::Regions outline; ///< XY footprint.
    double top = 0.0;
    double bottom = 0.0;
};

StockInWcs stockInWcs(const Document& doc, const Setup& setup) {
    const auto stock = doc.stockShape(setup.id);
    if (!stock) {
        throw userError("the setup's stock cannot be resolved");
    }
    const Transform3 toWcs = setup.wcs.toParent().inverse();
    StockInWcs out;
    std::vector<Vec2> footprint;
    out.top = -std::numeric_limits<double>::infinity();
    out.bottom = std::numeric_limits<double>::infinity();
    auto add = [&](const Vec3& projectPoint) {
        const Vec3 p = toWcs * projectPoint;
        footprint.push_back(p.head<2>());
        out.top = std::max(out.top, p.z());
        out.bottom = std::min(out.bottom, p.z());
    };
    if (stock->kind == StockShape::Kind::Model) {
        // A stock model: the plan view of its mesh's points, its highest and lowest point.
        const std::optional<geom3d::Mesh> mesh = stockMeshInWcs(doc, setup);
        if (!mesh) {
            throw userError("the setup's stock model is not loaded");
        }
        const Transform3 toProject = setup.wcs.toParent();
        for (const Vec3& v : mesh->vertices) {
            add(toProject * v);
        }
    } else if (stock->kind == StockShape::Kind::Box) {
        for (const Vec3& corner : stock->corners()) {
            add(corner);
        }
    } else if (stock->kind == StockShape::Kind::Hex) {
        for (const Vec3& corner : stock->hexCorners()) {
            add(corner);
        }
    } else {
        // Sample both end circles of the cylinder.
        const Vec3 a = stock->axis.normalized();
        const Vec3 u = a.unitOrthogonal();
        const Vec3 v = a.cross(u);
        for (int i = 0; i < 72; ++i) {
            const double t = 2.0 * kPi * i / 72.0;
            const Vec3 radial = (std::cos(t) * u + std::sin(t) * v) * (stock->diameter / 2.0);
            add(stock->base + radial);
            add(stock->base + a * stock->length + radial);
        }
    }
    out.outline = {geom2d::Region{geom2d::Polyline::fromPoints(convexHull(footprint), true), {}}};
    return out;
}

const cad::Model& requireModel(const Document& doc, const Uuid& modelId) {
    const cad::Model* m = doc.model(modelId);
    if (!m) {
        throw userError("a referenced model is not loaded");
    }
    return *m;
}

/// Faces nearer in height than this lie at the same height [mm].
constexpr double kSameHeight = 1e-6;

/// Outlines of a 2D contour nearer in height than this are cut to one bottom, the lower [mm].
constexpr double kSameBottom = 1e-3;

/// Planar faces referenced by the operation, as one region set at one height in the WCS. For a
/// pocket's floor (`floor`) the holes going down from it are cleared over, not kept out of.
cad::FaceOutline selectedFaces(const Document& doc, const Setup& setup, const Operation& op,
                               double tol, bool floor = false) {
    if (op.geometry.empty()) {
        throw userError("select the face that defines this operation (a horizontal face)");
    }
    cad::FaceOutline combined;
    bool first = true;
    for (const ShapeRef& ref : op.geometry) {
        const ModelEntry* entry = doc.project().findModel(ref.modelId);
        if (!entry) {
            throw userError("the operation refers to a model that is no longer in the project");
        }
        const cad::Model& model = requireModel(doc, ref.modelId);
        if (ref.type != cad::SubShapeType::Face) {
            throw userError("this operation uses faces only; remove the selected edges");
        }
        const auto index = cad::matchSubShape(model, ref.type, ref.signature, ref.index);
        if (!index) {
            throw userError("a selected face no longer exists in the model; select it again");
        }
        const cad::FaceOutline face =
            cad::faceOutline(model, *index, modelToWcs(*entry, setup), tol, !floor);
        if (first) {
            combined = face;
            first = false;
        } else {
            if (std::abs(face.z - combined.z) > kSameHeight) {
                throw userError("selected faces must lie at the same height");
            }
            combined.regions = geom2d::unite(combined.regions, face.regions, {tol});
            combined.facesUp = combined.facesUp && face.facesUp;
        }
    }
    return combined;
}

/// Refuses a floor that faces away from the tool (#404): cleared from the top down to it, its
/// area goes through the part. Names the operation's orientation and the one that faces it.
void requireFloorFacesTool(const cad::FaceOutline& floor, const Operation& op) {
    if (floor.facesUp) {
        return;
    }
    if (!op.orientation) {
        throw userError("the selected floor faces away from the tool: machine it from the other "
                        "side (Tool orientation Tilt 180°, or another setup)");
    }
    const auto degrees = [](double a) {
        const double d = std::remainder(radToDeg(a), 360.0);
        return std::abs(d) < 1e-6 ? 0.0 : std::round(d * 1e3) / 1e3;
    };
    const auto angles = [&](double tilt, double lean) {
        const double t = degrees(tilt) <= -180.0 + 1e-9 ? 180.0 : degrees(tilt);
        const double l = degrees(lean);
        return l == 0.0 ? fmt::format("Tilt {:g}°", t)
                        : fmt::format("Tilt {:g}°, Lean {:g}°", t, l);
    };
    // The tool axis turned round: Tilt by half a turn, Lean the other way.
    const OrientationAngles now = op.orientation->angles();
    throw userError(
        fmt::format("the selected floor faces away from the tool at Tool orientation {}: use {}",
                    angles(now.tilt, now.lean), angles(now.tilt + kPi, -now.lean)));
}

/// A mesh seen from above: the union of its triangles' projections, hairline gaps closed. Only
/// the triangles facing up with `upOnly` (all a closed solid needs for its outline).
geom2d::Regions planView(const geom3d::Mesh& mesh, double tol, bool upOnly) {
    geom2d::Regions pieces;
    for (std::size_t t = 0; t < mesh.triangles.size(); ++t) {
        if (upOnly && mesh.triangleNormal(t).z() <= 1e-9) {
            continue;
        }
        const auto& tri = mesh.triangles[t];
        std::vector<Vec2> pts{mesh.vertices[tri[0]].head<2>(), mesh.vertices[tri[1]].head<2>(),
                              mesh.vertices[tri[2]].head<2>()};
        geom2d::Polyline outline = geom2d::Polyline::fromPoints(pts, true);
        const double area = outline.signedArea();
        if (std::abs(area) < 1e-10) {
            continue;
        }
        if (area < 0.0) {
            outline.reverse();
        }
        pieces.push_back({std::move(outline), {}});
    }
    const geom2d::ClipOptions clip{tol};
    const double close = std::max(10.0 * tol, 0.01);
    return geom2d::offset(geom2d::offset(geom2d::unite(pieces, {}, clip), close, clip), -close,
                          clip);
}

/// The floors a 2D pocket selects (#510), each at its own height plus `offset`, in the order they
/// were picked. With floors at different heights, each has the sloped faces going up from it as
/// far as the highest: what is open between two steps, above the upper one.
std::vector<strategies::PocketFloor> selectedFloors(const Document& doc, const Setup& setup,
                                                    const Operation& op, double offset,
                                                    double tol) {
    if (op.geometry.empty()) {
        (void)selectedFaces(doc, setup, op, tol, true); // says what to select
    }
    std::vector<strategies::PocketFloor> floors;
    double highest = -std::numeric_limits<double>::infinity();
    double lowest = std::numeric_limits<double>::infinity();
    for (const ShapeRef& ref : op.geometry) {
        Operation one = op;
        one.geometry = {ref};
        const cad::FaceOutline face = selectedFaces(doc, setup, one, tol, true);
        requireFloorFacesTool(face, op);
        floors.push_back({face.regions, face.z + offset, {}});
        highest = std::max(highest, face.z);
        lowest = std::min(lowest, face.z);
    }
    if (highest - lowest <= kSameHeight) {
        return floors;
    }
    for (std::size_t k = 0; k < floors.size(); ++k) {
        const ShapeRef& ref = op.geometry[k];
        const cad::Model& model = requireModel(doc, ref.modelId);
        const Transform3 toWcs = modelToWcs(*doc.project().findModel(ref.modelId), setup);
        const int index = *cad::matchSubShape(model, ref.type, ref.signature, ref.index);
        for (const cad::FloorSide& side : cad::sidesFromFloor(model, index, toWcs, highest)) {
            geom3d::Mesh mesh = cad::tessellateFaces(model, {side.face}, {tol, 0.2});
            mesh.transform(toWcs);
            geom2d::Regions plan = planView(mesh, tol, false);
            if (!plan.empty()) {
                floors[k].sides.push_back({side.top + offset, std::move(plan)});
            }
        }
    }
    return floors;
}

/// What the part does beside the floors (DL-0152): their open sides and the feet of their walls.
/// True when there are any.
bool addRims(std::vector<strategies::PocketFloor>& floors, const Document& doc, const Setup& setup,
             const Operation& op, double tol) {
    bool any = false;
    for (std::size_t k = 0; k < floors.size(); ++k) {
        const ShapeRef& ref = op.geometry[k];
        const cad::Model& model = requireModel(doc, ref.modelId);
        const Transform3 toWcs = modelToWcs(*doc.project().findModel(ref.modelId), setup);
        const int index = *cad::matchSubShape(model, ref.type, ref.signature, ref.index);
        const cad::FloorRim rim = cad::floorRim(model, index, toWcs);
        if (!rim.open.empty()) {
            for (const cad::EdgeChain& chain : cad::edgeChains(model, rim.open, toWcs, tol)) {
                std::vector<Vec2> line = chain.path.discretize(tol);
                if (chain.path.isClosed() && !line.empty()) {
                    line.push_back(line.front());
                }
                floors[k].open.push_back(std::move(line));
            }
        }
        std::optional<Vec2> inside;
        if (!floors[k].area.empty()) {
            inside = geom2d::interiorPoint(floors[k].area.front(), tol);
        }
        for (const bool wall : {false, true}) {
            for (const int face : wall ? rim.walls : rim.feet) {
                geom3d::Mesh mesh = cad::tessellateFaces(model, {face}, {tol, 0.1});
                mesh.transform(toWcs);
                const double top = mesh.bounds().max.z();
                floors[k].feet.push_back({top, std::move(mesh), wall, inside});
            }
        }
        any = any || !floors[k].open.empty() || !floors[k].feet.empty();
    }
    return any;
}

/// The selected faces of a 3D finishing operation, in the WCS: their triangles and the plan
/// view they cover. Empty when nothing is selected.
struct SelectedSurface {
    geom3d::Mesh mesh;
    geom2d::Regions plan;
};

SelectedSurface selectedSurface(const Document& doc, const Setup& setup, const Operation& op,
                                double tol) {
    SelectedSurface out;
    for (const ShapeRef& ref : op.geometry) {
        if (ref.type != cad::SubShapeType::Face) {
            throw userError("select faces to contain this operation; remove the selected edges");
        }
        const ModelEntry* entry = doc.project().findModel(ref.modelId);
        if (!entry) {
            throw userError("the operation refers to a model that is no longer in the project");
        }
        const cad::Model& model = requireModel(doc, ref.modelId);
        const auto index = cad::matchSubShape(model, ref.type, ref.signature, ref.index);
        if (!index) {
            throw userError("a selected face no longer exists in the model; select it again");
        }
        geom3d::Mesh mesh = cad::tessellateFaces(model, {*index}, {0.005, 0.2});
        mesh.transform(modelToWcs(*entry, setup));
        out.mesh.append(mesh);
    }
    out.plan = planView(out.mesh, tol, false);
    return out;
}

/// The edges of an operation's geometry numbered as contours (ShapeRef::contour), each chained
/// in the setup's WCS (DL-0109), in the order the geometry lists them.
struct NumberedContour {
    std::vector<std::size_t> refs; ///< Its edges' places in the geometry.
    ContourChain chain;
};

/// Chains each numbered contour of the operation's geometry. Throws a user error naming what is
/// wrong with one whose edges do not make one contour.
std::vector<NumberedContour> numberedContours(const Document& doc, const Setup& setup,
                                              const Operation& op, double tol);

/// The distance between segments ab and cd, and a point of ab where it is that close.
std::pair<double, Vec2> segmentGap(const Vec2& a, const Vec2& b, const Vec2& c, const Vec2& d) {
    const auto cross = [](const Vec2& u, const Vec2& v) {
        return u.x() * v.y() - u.y() * v.x();
    };
    const Vec2 r = b - a;
    const Vec2 s = d - c;
    const double den = cross(r, s);
    if (std::abs(den) > 1e-15) {
        const double t = cross(c - a, s) / den;
        const double u = cross(c - a, r) / den;
        if (t >= 0.0 && t <= 1.0 && u >= 0.0 && u <= 1.0) {
            return {0.0, a + t * r};
        }
    }
    const auto toSegment = [](const Vec2& p, const Vec2& from, const Vec2& to) {
        const Vec2 e = to - from;
        const double len2 = e.squaredNorm();
        const double t = len2 > 0.0 ? std::clamp((p - from).dot(e) / len2, 0.0, 1.0) : 0.0;
        return (p - (from + t * e)).norm();
    };
    std::pair<double, Vec2> best{toSegment(a, c, d), a};
    for (const auto& [gap, at] : {std::pair<double, Vec2>{toSegment(b, c, d), b},
                                  std::pair<double, Vec2>{toSegment(c, a, b), c},
                                  std::pair<double, Vec2>{toSegment(d, a, b), d}}) {
        if (gap < best.first) {
            best = {gap, at};
        }
    }
    return best;
}

/// Where two of the loops touch or cross (come within `tol`), if any do. Loops apart from one
/// another nest even-odd into regions (geom2d::buildRegions); touching or crossing ones do not.
std::optional<Vec2> touchingLoops(const std::vector<geom2d::Polyline>& loops, double tol) {
    std::vector<std::vector<Vec2>> points;
    std::vector<geom2d::Aabb2> bounds;
    for (const geom2d::Polyline& loop : loops) {
        points.push_back(loop.discretize(tol));
        points.back().push_back(points.back().front());
        bounds.push_back(loop.bounds());
    }
    for (std::size_t i = 0; i < loops.size(); ++i) {
        for (std::size_t j = i + 1; j < loops.size(); ++j) {
            if (bounds[i].min.x() > bounds[j].max.x() + tol ||
                bounds[j].min.x() > bounds[i].max.x() + tol ||
                bounds[i].min.y() > bounds[j].max.y() + tol ||
                bounds[j].min.y() > bounds[i].max.y() + tol) {
                continue;
            }
            const auto& p = points[i];
            const auto& q = points[j];
            for (std::size_t a = 0; a + 1 < p.size(); ++a) {
                for (std::size_t c = 0; c + 1 < q.size(); ++c) {
                    const auto [gap, at] = segmentGap(p[a], p[a + 1], q[c], q[c + 1]);
                    if (gap <= tol) {
                        return at;
                    }
                }
            }
        }
    }
    return std::nullopt;
}

/// The regions of a machining boundary's loops, nested even-odd (#373): each outermost loop
/// bounds a region, a loop inside it a hole, a loop inside that an island, and so on. Refuses
/// loops that touch or cross, saying where (`what`: the loops).
geom2d::Regions nestedBoundary(std::vector<geom2d::Polyline> loops, double tol,
                               const std::string& what) {
    if (const auto at = touchingLoops(loops, tol)) {
        throw userError(fmt::format("{} touch or cross at X{:.3f} Y{:.3f}: a machining boundary "
                                    "takes loops that lie apart",
                                    what, at->x(), at->y()));
    }
    return geom2d::buildRegions(std::move(loops), tol);
}

/// The selected contours of a machining boundary (DL-0103), in the setup's WCS seen along its Z:
/// closed chains of edges (several, on any model: the part or a fixture), and faces by their
/// outer outline (any face: its plan view). They nest even-odd (nestedBoundary).
geom2d::Regions selectedContours(const Document& doc, const Setup& setup, const Operation& op,
                                 double tol) {
    if (op.geometry.empty()) {
        throw userError("select the closed chains of edges, or the faces, whose outline is the "
                        "machining boundary");
    }
    for (const NumberedContour& c : numberedContours(doc, setup, op, tol)) {
        if (!c.chain.path.isClosed()) {
            throw userError("an open contour does not enclose an area: the machining boundary "
                            "takes closed contours and faces; remove the open one");
        }
    }
    std::vector<geom2d::Polyline> loops;
    std::map<Uuid, std::vector<int>> edges; // by model, chained into loops
    for (const ShapeRef& ref : op.geometry) {
        const ModelEntry* entry = doc.project().findModel(ref.modelId);
        if (!entry) {
            throw userError("the operation refers to a model that is no longer in the project");
        }
        const cad::Model& model = requireModel(doc, ref.modelId);
        if (ref.type != cad::SubShapeType::Face && ref.type != cad::SubShapeType::Edge) {
            throw userError("the machining boundary's contours are edges and faces");
        }
        const auto index = cad::matchSubShape(model, ref.type, ref.signature, ref.index);
        if (!index) {
            throw userError(ref.type == cad::SubShapeType::Face
                                ? "a selected face no longer exists in the model; select it again"
                                : "a selected edge no longer exists in the model; select it again");
        }
        if (ref.type == cad::SubShapeType::Edge) {
            edges[ref.modelId].push_back(*index);
            continue;
        }
        geom3d::Mesh mesh = cad::tessellateFaces(model, {*index}, {0.005, 0.2});
        mesh.transform(modelToWcs(*entry, setup));
        for (geom2d::Region& piece : planView(mesh, tol, false)) {
            loops.push_back(std::move(piece.outer));
        }
    }
    for (const auto& [modelId, indices] : edges) {
        const ModelEntry* entry = doc.project().findModel(modelId);
        try {
            const cad::FaceOutline chained =
                cad::edgeLoops(requireModel(doc, modelId), indices, modelToWcs(*entry, setup), tol);
            for (const geom2d::Region& region : chained.regions) {
                loops.push_back(region.outer);
                loops.insert(loops.end(), region.holes.begin(), region.holes.end());
            }
        } catch (const Error& e) {
            throw userError(e.what());
        }
    }
    return nestedBoundary(std::move(loops), tol, "the selected contours");
}

/// The closed profiles of the operation's boundary sketch (DL-0105), in the setup's WCS seen
/// along its Z: the sketch's arcs discretized within `tol`, mapped from its plane.
geom2d::Regions sketchBoundary(const Document& doc, const Setup& setup, const Operation& op,
                               double tol) {
    if (!op.boundarySketch) {
        throw userError("choose the sketch whose closed profiles are the machining boundary");
    }
    const Sketch* sk = doc.project().findSketch(*op.boundarySketch);
    if (!sk) {
        throw userError("the operation's boundary sketch is no longer in the project");
    }
    const SketchProfiles profiles = sketchProfiles(*sk, tol);
    if (!profiles.openEnds.empty()) {
        const Vec2& a = profiles.openEnds[0];
        const Vec2& b = profiles.openEnds[1];
        throw userError(fmt::format("sketch '{}' has a profile that does not close: from X{:.3f} "
                                    "Y{:.3f} to X{:.3f} Y{:.3f} on the sketch",
                                    sk->name, a.x(), a.y(), b.x(), b.y()));
    }
    if (profiles.regions.empty()) {
        throw userError(fmt::format("sketch '{}' has no closed profile", sk->name));
    }
    const Transform3 toWcs = setup.wcs.toParent().inverse() * sketchPlane(doc, *sk);
    if (std::abs(toWcs.linear().col(2).z()) < 1e-6) {
        throw userError(fmt::format("the plane of sketch '{}' is along the tool axis: its profiles "
                                    "have no area seen from the tool",
                                    sk->name));
    }
    std::vector<geom2d::Polyline> loops;
    const auto map = [&](const geom2d::Polyline& loop) {
        std::vector<Vec2> pts;
        for (const Vec2& p : loop.discretize(tol)) {
            pts.push_back((toWcs * Vec3(p.x(), p.y(), 0.0)).head<2>());
        }
        loops.push_back(geom2d::Polyline::fromPoints(pts, true));
    };
    for (const geom2d::Region& region : profiles.regions) {
        map(region.outer);
        for (const geom2d::Polyline& hole : region.holes) {
            map(hole);
        }
    }
    return nestedBoundary(std::move(loops), tol, fmt::format("profiles of sketch '{}'", sk->name));
}

/// The refusal of a stock bounding box boundary on a setup whose stock cannot be had.
constexpr const char* kNoStockForBoundary =
    "the setup has no stock: set one, or choose another machining boundary";

/// The machining boundary of a 3D operation (DL-0103), in the operation's frame: where the tool
/// centre may go. None (`centres` unset) means everywhere.
struct MachiningBoundary {
    std::optional<geom2d::Regions> centres;
    /// Use contact point (DL-0129), finishing: where the tool's contact with the part may be
    /// (the boundary moved by its offset); `centres` then holds every centre whose contact can
    /// be there. Unset: off, or held by the flat bottom (`centres`).
    std::optional<geom2d::Regions> contacts;
    /// Use contact point is on: `centres` empty then machines nothing, selected faces too.
    bool contact = false;
    std::string kind; ///< The parameter's value ("none", "faces", ...).
    /// The selected faces, while the boundary is theirs (their heights bound finishing).
    SelectedSurface surface;
};

/// The machining boundary of `op` from its parameters, for a tool of radius `r` over `part` (in
/// the operation's frame). With Use contact point (DL-0129) an operation that cuts with the
/// tool's flat bottom (`flatBottom`: roughing, flat finishing) keeps the edge of that flat
/// bottom, `flatRadius` from the axis, inside; the others the point where the tool touches.
MachiningBoundary machiningBoundary(const Document& doc, const Setup& setup, const Operation& op,
                                    const strategies::ParamReader& reader, const geom3d::Mesh& part,
                                    double r, double flatRadius, bool flatBottom, double tol) {
    MachiningBoundary out;
    out.kind = reader.choice(strategies::kBoundaryKey);
    geom2d::Regions shape;
    if (out.kind == "none") {
        return out;
    }
    const bool contact = reader.flag(strategies::kBoundaryContactKey);
    if (const auto it = op.parameters.find(std::string(strategies::kBoundaryToolKey));
        !contact && it != op.parameters.end() && *it == Json(kNoContainment)) {
        throw userError("choose the machining boundary's Containment (on the Geometry tab): the "
                        "operation machined outside its boundary, which is no longer offered");
    }
    if (out.kind == "faces") {
        if (op.geometry.empty()) {
            return out; // no faces: everywhere, as before boundaries
        }
        out.surface = selectedSurface(doc, setup, op, tol);
        shape = out.surface.plan;
    } else if (out.kind == "contours") {
        shape = selectedContours(doc, setup, op, tol);
    } else if (out.kind == "sketch") {
        shape = sketchBoundary(doc, setup, op, tol);
    } else if (out.kind == "silhouette") {
        // The part's outline along the tool axis: the holes through it are inside it.
        for (geom2d::Region& piece : planView(part, tol, true)) {
            shape.push_back({std::move(piece.outer), {}});
        }
        shape = geom2d::unite(shape, {}, {tol});
    } else if (out.kind == "stock_box") {
        // The rectangle around the stock along the tool axis (round or hex stock: its box, a
        // prepared box: the box), in the operation's frame as the part is.
        const std::optional<geom3d::Mesh> stockMesh = stockMeshInWcs(doc, setup, false);
        if (!stockMesh || stockMesh->isEmpty()) {
            throw userError(kNoStockForBoundary);
        }
        const geom3d::Aabb3 b = stockMesh->bounds();
        shape = {{geom2d::Polyline::rectangle(b.min.head<2>(), b.max.head<2>()), {}}};
    } else {
        const geom3d::Aabb3 b = part.bounds();
        shape = {{geom2d::Polyline::rectangle(b.min.head<2>(), b.max.head<2>()), {}}};
    }
    const geom2d::ClipOptions clip{tol};
    const double offset = reader.number(strategies::kBoundaryOffsetKey);
    if (contact) {
        out.contact = true;
        if (flatBottom) {
            const double grow = offset - flatRadius;
            out.centres = grow == 0.0 ? shape : geom2d::offset(shape, grow, clip);
        } else {
            // The tool touches within its radius of its axis.
            out.contacts = offset == 0.0 ? shape : geom2d::offset(shape, offset, clip);
            // No contact region (an offset inward past it): no position keeps, though centres
            // within the radius of where it was would.
            out.centres = out.contacts->empty() ? geom2d::Regions{}
                                                : geom2d::offset(shape, offset + r + tol, clip);
        }
        return out;
    }
    // The tool's edge just past the boundary takes a little more than its radius, so all of the
    // boundary is reached (the selected faces' containment before boundaries had it).
    const std::string tool = reader.choice(strategies::kBoundaryToolKey);
    double grow = offset;
    if (tool == "inside") {
        grow -= r;
    } else if (tool == "outside") {
        grow += r + std::max(0.05, 0.05 * r);
    }
    out.centres = grow == 0.0 ? shape : geom2d::offset(shape, grow, clip);
    return out;
}

/// The warning of a 3D operation whose boundary leaves nothing to machine.
std::string emptyBoundaryWarning(const MachiningBoundary& boundary, bool rest) {
    if (rest) {
        return "no remaining stock to finish";
    }
    return boundary.kind == "faces" ? "the selected faces leave nothing to finish"
                                    : "the machining boundary leaves nothing to machine";
}

/// The feed height: where the tool rapids straight down from above it into the operation's top
/// (to enter its first level), the rapid stops at the feed height and the rest is fed. Entries
/// to lower levels keep the strategy's own clearance above the material they enter.
void feedFromFeedHeight(toolpath::Toolpath& tp, double feedHeight, double topZ, double plungeFeed) {
    constexpr double eps = 1e-6;
    std::vector<toolpath::Move> moves;
    moves.reserve(tp.moves.size());
    Vec3 at = tp.start;
    for (const toolpath::Move& m : tp.moves) {
        const bool straightDown = m.kind == toolpath::MoveKind::Rapid &&
                                  (m.end.head<2>() - at.head<2>()).norm() < eps &&
                                  m.end.z() < at.z() - eps;
        if (straightDown && at.z() > feedHeight + eps && m.end.z() < feedHeight - eps &&
            m.end.z() >= topZ - eps) {
            toolpath::Move rapid = m;
            rapid.end.z() = feedHeight;
            moves.push_back(rapid);
            toolpath::Move feed = m;
            feed.kind = toolpath::MoveKind::Linear;
            feed.feedClass = toolpath::FeedClass::Plunge;
            feed.feedRate = plungeFeed;
            moves.push_back(feed);
        } else {
            moves.push_back(m);
        }
        at = m.end;
    }
    tp.moves = std::move(moves);
}

/// Selected outlines of a contour or chamfer that run on one side (and, for chamfers, at one
/// height): the faces' outlines and the closed loops of the edges, united.
struct ContourOutline {
    cad::FaceOutline outline; ///< z: the lowest of them.
    GeometrySide side = GeometrySide::Default;
    /// The bosses of a floor open on some side: the walls of that floor (ContourParams::walls).
    std::vector<geom2d::Polyline> walls = {};
};

/// An open contour of a contour or chamfer (DL-0109), on its side.
struct OpenOutline {
    strategies::OpenContour contour;
    double z = 0.0; ///< Its lowest point.
    /// The wall of a floor open on some side: the walls of that floor (ContourParams::walls).
    std::vector<geom2d::Polyline> walls = {};
};

/// The open contours of a 2D contour as it cuts them: those in line whose extensions reach across
/// the gap between them joined into one (#151), at the lowest of their heights.
std::vector<OpenOutline> joinedOpen(const std::vector<OpenOutline>& open,
                                    strategies::CutDirection direction, double tol) {
    std::vector<strategies::OpenContour> contours;
    std::vector<double> z;
    for (const OpenOutline& o : open) {
        contours.push_back(o.contour);
        z.push_back(o.z);
    }
    std::vector<OpenOutline> out;
    for (auto& joined : strategies::joinInLine(contours, z, direction, tol)) {
        double lowest = z[joined.members.front()];
        std::vector<geom2d::Polyline> walls;
        for (const std::size_t k : joined.members) {
            lowest = std::min(lowest, z[k]);
            walls.insert(walls.end(), open[k].walls.begin(), open[k].walls.end());
        }
        out.push_back({std::move(joined.contour), lowest, std::move(walls)});
    }
    return out;
}

std::vector<NumberedContour> numberedContours(const Document& doc, const Setup& setup,
                                              const Operation& op, double tol) {
    std::vector<std::pair<int, NumberedContour>> found;
    for (std::size_t k = 0; k < op.geometry.size(); ++k) {
        const ShapeRef& ref = op.geometry[k];
        if (ref.contour <= 0 || ref.type != cad::SubShapeType::Edge) {
            continue;
        }
        auto it = std::find_if(found.begin(), found.end(),
                               [&](const auto& f) { return f.first == ref.contour; });
        if (it == found.end()) {
            found.push_back({ref.contour, {}});
            it = std::prev(found.end());
        }
        it->second.refs.push_back(k);
    }
    std::vector<NumberedContour> out;
    for (auto& [number, contour] : found) {
        std::vector<ShapeRef> item;
        for (const std::size_t k : contour.refs) {
            item.push_back(op.geometry[k]);
        }
        for (const ShapeRef& ref : item) {
            if (!doc.project().findModel(ref.modelId)) {
                throw userError("the operation refers to a model that is no longer in the project");
            }
            if (!cad::matchSubShape(requireModel(doc, ref.modelId), ref.type, ref.signature,
                                    ref.index)) {
                throw userError("a selected edge no longer exists in the model; select it again");
            }
        }
        std::optional<ContourChain> chain = contourChain(doc, setup, item, tol);
        if (!chain) {
            throw userError("the edges of a contour do not join end to end into one contour (or "
                            "run along the tool axis): pick it again");
        }
        contour.chain = std::move(*chain);
        out.push_back(std::move(contour));
    }
    return out;
}

/// The selection of a contour or chamfer: its closed outlines and its open contours.
struct ContourSelection {
    std::vector<ContourOutline> closed;
    std::vector<OpenOutline> open; ///< In the order of the geometry.
};

/// The selection of a contour or chamfer. The faces and closed loops of edges grouped by the
/// side each runs on and, with `byHeight` (chamfers: each at its own height), by height; highest
/// first. Outlines without a side of their own take the side they open to (automaticSide);
/// outside when that cannot be told. The open contours (DL-0109) each on its side, the one it
/// opens to unless flipped.
/// A 2D contour's picked walls (#478) as the edges along their foot, as if those had been
/// picked: the walls of a model on one side joined where their feet meet, each run of joined
/// edges a contour of its own.
Operation wallsAsFeet(const Document& doc, const Setup& setup, const Operation& op) {
    if (op.type != "contour2d") {
        return op;
    }
    Operation out = op;
    out.geometry.clear();
    int next = 0;
    for (const ShapeRef& ref : op.geometry) {
        next = std::max(next, ref.contour);
    }
    std::map<std::pair<Uuid, GeometrySide>, std::vector<int>> walls;
    for (const ShapeRef& ref : op.geometry) {
        const ModelEntry* entry = doc.project().findModel(ref.modelId);
        const cad::Model* model = doc.model(ref.modelId);
        const std::optional<int> index =
            entry && model && ref.type == cad::SubShapeType::Face
                ? cad::matchSubShape(*model, ref.type, ref.signature, ref.index)
                : std::nullopt;
        if (!index) {
            out.geometry.push_back(ref);
            continue;
        }
        const Vec3 axis = modelToWcs(*entry, setup).linear().transpose() * Vec3::UnitZ();
        if (cad::isWallFace(*model, *index, axis)) {
            walls[{ref.modelId, ref.side}].push_back(*index);
        } else if (cad::isFloorFace(*model, *index, axis)) {
            out.geometry.push_back(ref);
        } else {
            throw userError("a selected face is neither flat across the tool axis nor a wall "
                            "along it: pick the floor, the walls, or the edges along the foot");
        }
    }
    for (const auto& [key, faces] : walls) {
        const cad::Model& model = requireModel(doc, key.first);
        for (const std::vector<int>& run : cad::wallFootEdges(
                 model, faces,
                 modelToWcs(*doc.project().findModel(key.first), setup).linear().transpose() *
                     Vec3::UnitZ())) {
            ++next;
            for (const int e : run) {
                ShapeRef foot;
                foot.modelId = key.first;
                foot.type = cad::SubShapeType::Edge;
                foot.index = e;
                foot.signature = cad::signatureOf(model, cad::SubShapeType::Edge, e);
                foot.side = key.second;
                foot.contour = next;
                out.geometry.push_back(foot);
            }
        }
    }
    return out;
}

/// What a 2D contour cuts along its picked floors (DL-0151): the walls that rise from them. Floors
/// that touch count as one. A wall all round is one closed outline, with the bosses inside it as
/// its islands; a floor open on some side gives each of its walls on its own, on the floor's side.
/// `taken` (per item of `op.geometry`) is set for the faces cut this way: not for a face with a
/// side of its own, nor for one no wall rises from, which are cut around as a whole.
ContourSelection floorWallContours(const Document& doc, const Setup& setup, const Operation& op,
                                   double tol, std::vector<bool>& taken) {
    ContourSelection out;
    std::map<Uuid, std::vector<std::pair<std::size_t, int>>> picked; // item, face
    for (std::size_t k = 0; k < op.geometry.size(); ++k) {
        const ShapeRef& ref = op.geometry[k];
        const ModelEntry* entry = doc.project().findModel(ref.modelId);
        const cad::Model* model = doc.model(ref.modelId);
        if (ref.type != cad::SubShapeType::Face || ref.side != GeometrySide::Default || !entry ||
            !model) {
            continue;
        }
        if (const auto index = cad::matchSubShape(*model, ref.type, ref.signature, ref.index)) {
            picked[ref.modelId].emplace_back(k, *index);
        }
    }
    for (const auto& [modelId, items] : picked) {
        const cad::Model& model = requireModel(doc, modelId);
        const Transform3 toWcs = modelToWcs(*doc.project().findModel(modelId), setup);
        std::vector<int> faces;
        for (const auto& item : items) {
            faces.push_back(item.second);
        }
        const Vec3 axis = toWcs.linear().transpose() * Vec3::UnitZ();
        for (const cad::FloorWalls& floor : cad::floorWalls(model, faces, axis)) {
            if (floor.runs.empty()) {
                continue; // nothing rises from it: cut around, as a whole
            }
            for (const auto& [item, face] : items) {
                if (std::find(floor.faces.begin(), floor.faces.end(), face) != floor.faces.end()) {
                    taken[item] = true;
                }
            }
            // The floor itself, to tell the side of a wall it is on.
            geom2d::Regions area;
            for (const int f : floor.faces) {
                area = geom2d::unite(area, cad::faceOutline(model, f, toWcs, tol).regions, {tol});
            }
            std::vector<geom2d::Polyline> closed;
            std::vector<geom2d::Polyline> open;
            double z = std::numeric_limits<double>::infinity();
            for (const std::vector<int>& run : floor.runs) {
                for (cad::EdgeChain& chain : cad::edgeChains(model, run, toWcs, tol)) {
                    z = std::min(z, chain.z);
                    (chain.path.isClosed() ? closed : open).push_back(std::move(chain.path));
                }
            }
            std::vector<geom2d::Polyline> walls = closed;
            walls.insert(walls.end(), open.begin(), open.end());
            // Around the floor (the largest loop, where the floor is inside it), or a boss on it.
            const auto floorInside = [&](const geom2d::Polyline& loop) {
                geom2d::Polyline ccw = loop;
                if (!ccw.isCounterClockwise()) {
                    ccw.reverse();
                }
                const auto& v = ccw.vertices();
                // Just inside the middle of its first segment.
                const Vec2 a = v[0].p;
                const Vec2 b = v[1 % v.size()].p;
                Vec2 mid = 0.5 * (a + b);
                Vec2 t = (b - a).normalized();
                if (const auto arc = geom2d::arcFromBulge(a, b, v[0].bulge)) {
                    mid = arc->pointAt(0.5);
                    const Vec2 radial = (mid - arc->center).normalized();
                    t = arc->sweep > 0.0 ? Vec2(-radial.y(), radial.x())
                                         : Vec2(radial.y(), -radial.x());
                }
                const Vec2 in = mid + 5.0 * tol * Vec2(-t.y(), t.x());
                return std::any_of(area.begin(), area.end(),
                                   [&](const geom2d::Region& r) { return r.contains(in, tol); });
            };
            std::vector<geom2d::Polyline> around;
            std::vector<geom2d::Polyline> bosses;
            for (geom2d::Polyline& loop : closed) {
                const bool inside = floorInside(loop);
                if (!loop.isCounterClockwise()) {
                    loop.reverse();
                }
                (inside ? around : bosses).push_back(std::move(loop));
            }
            const auto outline = [&](geom2d::Regions regions) {
                cad::FaceOutline o;
                o.regions = std::move(regions);
                o.z = z;
                return o;
            };
            // Walled all round: the outline and the bosses inside it, as one region.
            for (geom2d::Polyline& outer : around) {
                geom2d::Region region{std::move(outer), {}};
                std::erase_if(bosses, [&](const geom2d::Polyline& boss) {
                    if (!region.outer.contains(boss.vertices().front().p, tol)) {
                        return false;
                    }
                    geom2d::Polyline hole = boss;
                    hole.reverse();
                    region.holes.push_back(std::move(hole));
                    return true;
                });
                out.closed.push_back({outline({std::move(region)}), GeometrySide::Inside});
            }
            if (!bosses.empty()) {
                geom2d::Regions regions;
                for (geom2d::Polyline& boss : bosses) {
                    regions.push_back({std::move(boss), {}});
                }
                out.closed.push_back({outline(std::move(regions)), GeometrySide::Outside, walls});
            }
            for (geom2d::Polyline& path : open) {
                // The side the floor is on, just off the middle of the first segment.
                const auto& v = path.vertices();
                Vec2 mid = 0.5 * (v[0].p + v[1].p);
                Vec2 t = (v[1].p - v[0].p).normalized();
                if (const auto arc = geom2d::arcFromBulge(v[0].p, v[1].p, v[0].bulge)) {
                    mid = arc->pointAt(0.5);
                    const Vec2 radial = (mid - arc->center).normalized();
                    t = arc->sweep > 0.0 ? Vec2(-radial.y(), radial.x())
                                         : Vec2(radial.y(), -radial.x());
                }
                const Vec2 probe = mid + 5.0 * tol * Vec2(-t.y(), t.x());
                strategies::OpenContour contour;
                contour.path = std::move(path);
                contour.left = std::any_of(area.begin(), area.end(), [&](const geom2d::Region& r) {
                    return r.contains(probe, tol);
                });
                out.open.push_back({std::move(contour), z, walls});
            }
        }
    }
    return out;
}

/// Which side of a path on the part is air at the middle of its longest segment (`pts`, a
/// closed loop's points or an open path's, in the WCS): +1 its left, -1 its right, 0 when that
/// cannot be told. Points 0.05 mm to either side are tested against the part's solid, just below
/// its height first (a top edge: the part under one side), then just above (a floor's edge: a
/// wall rising on one side).
int airSide(const cad::Model& model, const Transform3& toWcs, const std::vector<Vec2>& pts,
            bool closed, double z) {
    const std::size_t segments = closed ? pts.size() : pts.size() - 1;
    std::size_t longest = 0;
    for (std::size_t k = 0; k < segments; ++k) {
        if ((pts[(k + 1) % pts.size()] - pts[k]).norm() >
            (pts[(longest + 1) % pts.size()] - pts[longest]).norm()) {
            longest = k;
        }
    }
    const Vec2 a = pts[longest];
    const Vec2 b = pts[(longest + 1) % pts.size()];
    const Vec2 mid = 0.5 * (a + b);
    const Vec2 t = (b - a).normalized();
    const Vec2 left(-t.y(), t.x());
    const Transform3 toModel = toWcs.inverse();
    constexpr double step = 0.05; // across the path and in height
    const auto solid = [&](const Vec2& xy, double h) {
        return cad::containsPoint(model, toModel * Vec3(xy.x(), xy.y(), h));
    };
    for (const double dz : {-step, step}) {
        const bool onLeft = solid(mid + step * left, z + dz);
        const bool onRight = solid(mid - step * left, z + dz);
        if (onLeft != onRight) {
            return onLeft ? -1 : 1;
        }
    }
    return 0;
}

/// The side a closed loop on the part opens to: where the part is not. Default when that cannot be
/// told.
GeometrySide closedLoopSide(const cad::Model& model, const Transform3& toWcs, geom2d::Polyline loop,
                            double z) {
    constexpr double tol = 0.01;
    // Counter-clockwise: its inside on the left.
    if (loop.signedArea() < 0.0) {
        loop.reverse();
    }
    const std::vector<Vec2> pts = loop.discretize(tol);
    if (pts.size() < 3) {
        return GeometrySide::Default;
    }
    const int air = airSide(model, toWcs, pts, true, z);
    return air < 0 ? GeometrySide::Outside : air > 0 ? GeometrySide::Inside : GeometrySide::Default;
}

/// Whether the operation's Bottom is each picked outline's own height and the offset. Any other
/// Bottom is one height the user set, for all of them (ADR-0013).
bool hasOwnBottoms(const Operation& op) {
    return effectiveHeights(op).bottom.from == HeightRef::Geometry;
}

/// Whether an outermost loop of one lies inside the area of the other, clear of its edges: each is
/// then an outline of its own, and uniting them would lose the inner one (#661).
bool nested(const geom2d::Regions& a, const geom2d::Regions& b, double tol) {
    const auto inside = [&](const geom2d::Polyline& loop, const geom2d::Region& region) {
        const std::vector<Vec2> pts = loop.discretize(tol);
        const auto clearOf = [&](const geom2d::Polyline& edge) {
            return std::none_of(pts.begin(), pts.end(), [&](const Vec2& p) {
                return geom2d::closestPoint(edge, p).distance <= 2.0 * tol;
            });
        };
        return std::all_of(pts.begin(), pts.end(),
                           [&](const Vec2& p) { return region.contains(p, tol); }) &&
               clearOf(region.outer) &&
               std::all_of(region.holes.begin(), region.holes.end(), clearOf);
    };
    return std::any_of(a.begin(), a.end(), [&](const geom2d::Region& p) {
        return std::any_of(b.begin(), b.end(), [&](const geom2d::Region& q) {
            return inside(p.outer, q) || inside(q.outer, p);
        });
    });
}

/// Loops of edges as regions, those inside one another apart.
std::vector<geom2d::Regions> unnested(const std::vector<geom2d::Polyline>& loops, double tol) {
    std::vector<std::vector<geom2d::Polyline>> layers;
    for (const geom2d::Polyline& loop : loops) {
        const geom2d::Regions one = geom2d::buildRegions({loop}, tol);
        const auto free = std::find_if(layers.begin(), layers.end(), [&](const auto& layer) {
            return std::none_of(layer.begin(), layer.end(), [&](const geom2d::Polyline& other) {
                return nested(one, geom2d::buildRegions({other}, tol), tol);
            });
        });
        if (free == layers.end()) {
            layers.push_back({loop});
        } else {
            free->push_back(loop);
        }
    }
    std::vector<geom2d::Regions> out;
    for (std::vector<geom2d::Polyline>& layer : layers) {
        out.push_back(geom2d::buildRegions(std::move(layer), tol));
    }
    return out;
}

ContourSelection contourOutlines(const Document& doc, const Setup& setup, const Operation& picked,
                                 double tol, bool byHeight) {
    if (picked.geometry.empty()) {
        throw userError("select the faces or the edges (closed loops) to follow");
    }
    const Operation op = wallsAsFeet(doc, setup, picked);
    ContourSelection selection;
    // Open contours run on their own; the closed ones join the loops below.
    std::vector<bool> open(op.geometry.size(), false);
    std::vector<std::vector<std::size_t>> closedItems;
    for (const NumberedContour& c : numberedContours(doc, setup, op, tol)) {
        if (c.chain.path.isClosed()) {
            closedItems.push_back(c.refs);
            continue;
        }
        const ShapeRef& first = op.geometry[c.refs.front()];
        std::vector<ShapeRef> item;
        for (const std::size_t k : c.refs) {
            open[k] = true;
            item.push_back(op.geometry[k]);
        }
        const GeometrySide side =
            first.side == GeometrySide::Left || first.side == GeometrySide::Right
                ? first.side
                : automaticContourSide(doc, setup, item);
        selection.open.push_back({{c.chain.path, side != GeometrySide::Right, first.reverse,
                                   first.extendStart, first.extendEnd},
                                  c.chain.z});
    }
    // Outlines without a side of their own (not flipped): the side each opens to.
    const auto sideOf = [&](const ShapeRef& ref) {
        return ref.side == GeometrySide::Default ? automaticSide(doc, setup, ref) : ref.side;
    };
    // With Bottom on the selected geometry a 2D contour takes each outline to its own height.
    const bool ownBottoms = !byHeight && hasOwnBottoms(op);
    // Whether one at `z` joins those from `low` to `high`.
    const auto sameBottom = [&](double low, double high, double z) {
        return !ownBottoms || std::max(high, z) - std::min(low, z) <= kSameBottom;
    };
    struct Group {
        long long level; ///< The height in um (chamfers), or 0.
        double high;     ///< The highest of its outlines; the lowest is the outline's own z.
        ContourOutline g;
    };
    std::vector<Group> groups;
    const auto add = [&](const cad::FaceOutline& outline, GeometrySide side) {
        const long long level = byHeight ? std::llround(outline.z * 1000.0) : 0;
        for (auto& [l, high, g] : groups) {
            if (l == level && g.side == side && sameBottom(g.outline.z, high, outline.z) &&
                (byHeight || !nested(g.outline.regions, outline.regions, tol))) {
                g.outline.regions = geom2d::unite(g.outline.regions, outline.regions, {tol});
                g.outline.z = std::min(g.outline.z, outline.z);
                high = std::max(high, outline.z);
                return;
            }
        }
        groups.push_back({level, outline.z, ContourOutline{outline, side}});
    };
    // The closed loops of a 2D contour's edges, each an outline of its own.
    const auto addLoops = [&](const Uuid& modelId, const std::vector<int>& indices,
                              GeometrySide side) {
        const cad::Model& model = requireModel(doc, modelId);
        const Transform3 toWcs = modelToWcs(*doc.project().findModel(modelId), setup);
        struct Loops {
            GeometrySide side;
            double z;    ///< The lowest.
            double high; ///< The highest.
            std::vector<geom2d::Polyline> paths;
        };
        std::vector<Loops> found;
        std::vector<cad::EdgeChain> chains = cad::edgeChains(model, indices, toWcs, tol);
        // An edge along the tool axis is a point seen from above: nothing to cut, unless it only
        // joins two others of an outline that goes up a step.
        for (const int index : indices) {
            if (!cad::edgeChains(model, {index}, toWcs, tol).empty()) {
                continue;
            }
            const Vec3 at =
                toWcs * cad::signatureOf(model, cad::SubShapeType::Edge, index).centroid;
            if (std::none_of(chains.begin(), chains.end(), [&](const cad::EdgeChain& c) {
                    return geom2d::closestPoint(c.path, at.head<2>()).distance <= 3.0 * tol;
                })) {
                throw userError(
                    "a selected edge runs along the tool axis: there is no outline to cut");
            }
        }
        if (std::any_of(chains.begin(), chains.end(),
                        [](const cad::EdgeChain& c) { return !c.path.isClosed(); })) {
            // Edges at several heights that close a loop seen from above, or none (refused). Each
            // loop's height is the lowest of its own edges.
            const cad::FaceOutline outline = cad::edgeLoops(model, indices, toWcs, tol);
            std::vector<cad::EdgeChain> single;
            for (const int index : indices) {
                for (cad::EdgeChain& edge : cad::edgeChains(model, {index}, toWcs, tol)) {
                    single.push_back(std::move(edge));
                }
            }
            chains.clear();
            const auto addLoop = [&](const geom2d::Polyline& loop) {
                double z = std::numeric_limits<double>::infinity();
                for (const cad::EdgeChain& edge : single) {
                    const std::vector<Vec2> pts = edge.path.discretize(tol);
                    if (std::all_of(pts.begin(), pts.end(), [&](const Vec2& p) {
                            return geom2d::closestPoint(loop, p).distance <= 3.0 * tol;
                        })) {
                        z = std::min(z, edge.z);
                    }
                }
                chains.push_back({loop, std::isfinite(z) ? z : outline.z});
            };
            for (const geom2d::Region& region : outline.regions) {
                addLoop(region.outer);
                std::for_each(region.holes.begin(), region.holes.end(), addLoop);
            }
        }
        for (cad::EdgeChain& chain : chains) {
            GeometrySide on = side;
            if (on == GeometrySide::Default) {
                // No flat face has the loop (the foot of a wall with a radius below it, #661).
                on = closedLoopSide(model, toWcs, chain.path, chain.z);
            }
            const auto same = std::find_if(found.begin(), found.end(), [&](const Loops& l) {
                return l.side == on && sameBottom(l.z, l.high, chain.z);
            });
            if (same == found.end()) {
                found.push_back({on, chain.z, chain.z, {std::move(chain.path)}});
            } else {
                same->z = std::min(same->z, chain.z);
                same->high = std::max(same->high, chain.z);
                same->paths.push_back(std::move(chain.path));
            }
        }
        for (const Loops& l : found) {
            for (geom2d::Regions& regions : unnested(l.paths, tol)) {
                cad::FaceOutline outline;
                outline.regions = std::move(regions);
                outline.z = l.z;
                add(outline, l.side);
            }
        }
    };
    // A 2D contour's picked floors: the walls that rise from them (a chamfer has edges only).
    std::vector<bool> taken(op.geometry.size(), false);
    if (!byHeight) {
        ContourSelection floors = floorWallContours(doc, setup, op, tol, taken);
        for (ContourOutline& o : floors.closed) {
            if (o.walls.empty()) {
                add(o.outline, o.side); // walled all round: joined to the others as its face was
            } else {
                selection.closed.push_back(std::move(o));
            }
        }
        std::move(floors.open.begin(), floors.open.end(), std::back_inserter(selection.open));
    }
    // Edges by model, side and (chamfers) height: each group chains into closed loops. Those of one
    // closed contour of a 2D contour are on the first side set on any of them, else on the first
    // automatic side found.
    std::vector<GeometrySide> contourSide(op.geometry.size(), GeometrySide::Default);
    if (!byHeight) {
        for (const std::vector<std::size_t>& refs : closedItems) {
            GeometrySide side = GeometrySide::Default;
            for (const std::size_t k : refs) {
                side = side == GeometrySide::Default ? op.geometry[k].side : side;
            }
            for (const std::size_t k : refs) {
                side = side == GeometrySide::Default ? sideOf(op.geometry[k]) : side;
            }
            for (const std::size_t k : refs) {
                contourSide[k] = side;
            }
        }
    }
    std::map<std::tuple<Uuid, GeometrySide, long long>, std::vector<int>> edges;
    for (std::size_t k = 0; k < op.geometry.size(); ++k) {
        const ShapeRef& ref = op.geometry[k];
        if (open[k] || taken[k]) {
            continue;
        }
        if (ref.type == cad::SubShapeType::Face) {
            Operation one = op;
            one.geometry = {ref};
            add(selectedFaces(doc, setup, one, tol), sideOf(ref));
            continue;
        }
        const ModelEntry* entry = doc.project().findModel(ref.modelId);
        if (!entry) {
            throw userError("the operation refers to a model that is no longer in the project");
        }
        const cad::Model& model = requireModel(doc, ref.modelId);
        const auto index = cad::matchSubShape(model, ref.type, ref.signature, ref.index);
        if (!index) {
            throw userError("a selected edge no longer exists in the model; select it again");
        }
        const double z = (modelToWcs(*entry, setup) * ref.signature.centroid).z();
        const GeometrySide side =
            contourSide[k] == GeometrySide::Default ? sideOf(ref) : contourSide[k];
        edges[{ref.modelId, side, byHeight ? std::llround(z * 1000.0) : 0}].push_back(*index);
    }
    for (const auto& [group, indices] : edges) {
        const Uuid& modelId = std::get<0>(group);
        const ModelEntry* entry = doc.project().findModel(modelId);
        try {
            if (!byHeight) {
                addLoops(modelId, indices, std::get<1>(group));
                continue;
            }
            add(cad::edgeLoops(requireModel(doc, modelId), indices, modelToWcs(*entry, setup), tol),
                std::get<1>(group));
        } catch (const Error& e) {
            throw userError(
                byHeight ? fmt::format("{} (the edges at each height must close a loop)", e.what())
                         : std::string(e.what()));
        }
    }
    std::vector<ContourOutline>& out = selection.closed;
    for (Group& group : groups) {
        out.push_back(std::move(group.g));
    }
    std::stable_sort(out.begin(), out.end(), [](const ContourOutline& a, const ContourOutline& b) {
        return a.outline.z > b.outline.z;
    });
    return selection;
}

/// The selected edges of a trace, chained open or closed per model, in the setup's WCS.
std::vector<strategies::TraceChain> traceChains(const Document& doc, const Setup& setup,
                                                const Operation& op, double tol) {
    std::map<Uuid, std::vector<int>> edges;
    for (const ShapeRef& ref : op.geometry) {
        if (ref.type != cad::SubShapeType::Edge) {
            throw userError("a trace follows edges: select edges, not faces");
        }
        if (!doc.project().findModel(ref.modelId)) {
            throw userError("the operation refers to a model that is no longer in the project");
        }
        const auto index =
            cad::matchSubShape(requireModel(doc, ref.modelId), ref.type, ref.signature, ref.index);
        if (!index) {
            throw userError("a selected edge no longer exists in the model; select it again");
        }
        edges[ref.modelId].push_back(*index);
    }
    if (edges.empty()) {
        throw userError("select the edges to trace");
    }
    std::vector<strategies::TraceChain> chains;
    for (const auto& [modelId, indices] : edges) {
        const ModelEntry* entry = doc.project().findModel(modelId);
        for (cad::EdgeChain& c :
             cad::edgeChains(requireModel(doc, modelId), indices, modelToWcs(*entry, setup), tol)) {
            chains.push_back({std::move(c.path), c.z});
        }
    }
    if (chains.empty()) {
        throw userError("the selected edges run along the tool axis: there is nothing to trace");
    }
    return chains;
}

} // namespace

GeometrySide automaticSide(const Document& doc, const Setup& setup, const ShapeRef& ref) {
    const ModelEntry* entry = doc.project().findModel(ref.modelId);
    const cad::Model* model = doc.model(ref.modelId);
    if (!entry || !model || ref.type == cad::SubShapeType::Vertex) {
        return GeometrySide::Default;
    }
    const auto index = cad::matchSubShape(*model, ref.type, ref.signature, ref.index);
    if (!index) {
        return GeometrySide::Default;
    }
    const Transform3 toWcs = modelToWcs(*entry, setup);
    constexpr double tol = 0.01;
    cad::FaceOutline outline;
    try {
        if (ref.type == cad::SubShapeType::Face) {
            outline = cad::faceOutline(*model, *index, toWcs, tol);
        } else {
            // The loop on the face across the tool axis (the WCS Z in model coordinates).
            const Vec3 axis = toWcs.linear().transpose() * Vec3::UnitZ();
            outline = cad::edgeLoops(*model, cad::edgeLoopOf(*model, *index, axis), toWcs, tol);
        }
    } catch (const Error&) {
        return GeometrySide::Default; // not horizontal, or no closed loop
    }
    if (outline.regions.empty()) {
        return GeometrySide::Default;
    }
    return closedLoopSide(*model, toWcs, outline.regions.front().outer, outline.z);
}

std::optional<ContourChain> contourChain(const Document& doc, const Setup& setup,
                                         const std::vector<ShapeRef>& item, double tolerance) {
    if (item.empty()) {
        return std::nullopt;
    }
    const ModelEntry* entry = doc.project().findModel(item.front().modelId);
    const cad::Model* model = doc.model(item.front().modelId);
    if (!entry || !model) {
        return std::nullopt;
    }
    std::vector<int> indices;
    for (const ShapeRef& ref : item) {
        if (ref.modelId != item.front().modelId || ref.type != cad::SubShapeType::Edge) {
            return std::nullopt;
        }
        const auto index = cad::matchSubShape(*model, ref.type, ref.signature, ref.index);
        if (!index) {
            return std::nullopt;
        }
        indices.push_back(*index);
    }
    std::vector<cad::EdgeChain> chains;
    try {
        chains = cad::edgeChains(*model, indices, modelToWcs(*entry, setup), tolerance);
    } catch (const Error&) {
        return std::nullopt;
    }
    if (chains.size() != 1) {
        return std::nullopt;
    }
    ContourChain out{std::move(chains.front().path), chains.front().z};
    if (!out.path.isClosed()) {
        // From its end with the lower X (then Y): the way Left and Right look along it.
        const Vec2 a = out.path.vertices().front().p;
        const Vec2 b = out.path.vertices().back().p;
        constexpr double eps = 1e-6;
        if (a.x() > b.x() + eps || (std::abs(a.x() - b.x()) <= eps && a.y() > b.y())) {
            out.path.reverse();
        }
    }
    return out;
}

OpenContourJoin joinOpenContour(const Document& doc, const Setup& setup,
                                const std::vector<ShapeRef>& chain, const ShapeRef& edge,
                                const std::vector<ShapeRef>& excluded, double tolerance) {
    OpenContourJoin out;
    const ModelEntry* entry = doc.project().findModel(edge.modelId);
    const cad::Model* model = doc.model(edge.modelId);
    if (!entry || !model || edge.type != cad::SubShapeType::Edge) {
        return out;
    }
    // Every edge looked up at once: the clicked one, the chain's, then the excluded ones of this
    // model. An edge of the chain on another model, or not found, makes no chain.
    std::vector<std::pair<cad::ShapeSignature, int>> wanted{{edge.signature, edge.index}};
    for (const ShapeRef& ref : chain) {
        if (ref.modelId != edge.modelId || ref.type != cad::SubShapeType::Edge) {
            return out;
        }
        wanted.emplace_back(ref.signature, ref.index);
    }
    for (const ShapeRef& ref : excluded) {
        if (ref.modelId == edge.modelId && ref.type == cad::SubShapeType::Edge) {
            wanted.emplace_back(ref.signature, ref.index);
        }
    }
    const std::vector<std::optional<int>> found =
        cad::matchSubShapes(*model, cad::SubShapeType::Edge, wanted);
    if (!found.front()) {
        return out;
    }
    const int clicked = *found.front();
    std::vector<int> indices;
    for (std::size_t k = 1; k <= chain.size(); ++k) {
        if (!found[k]) {
            return out;
        }
        indices.push_back(*found[k]);
    }
    std::vector<int> skipped;
    for (std::size_t k = chain.size() + 1; k < found.size(); ++k) {
        if (found[k]) {
            skipped.push_back(*found[k]);
        }
    }
    // The setup's Z in model coordinates; ends meet as contourChain's edges do.
    const Vec3 axis = modelToWcs(*entry, setup).linear().transpose() * Vec3::UnitZ();
    const cad::OpenChainJoin join = cad::openChainJoin(*model, indices, clicked, skipped, axis,
                                                       cad::chainJoinTolerance(tolerance));
    out.result = join.result;
    out.added = join.added;
    for (const int index : join.chain) {
        const auto was = std::find(indices.begin(), indices.end(), index);
        if (was != indices.end()) {
            out.chain.push_back(chain[static_cast<std::size_t>(was - indices.begin())]);
        } else if (index == clicked) {
            out.chain.push_back(edge);
        } else {
            out.chain.push_back({edge.modelId, cad::SubShapeType::Edge, index,
                                 cad::signatureOf(*model, cad::SubShapeType::Edge, index)});
        }
    }
    return out;
}

GeometrySide automaticContourSide(const Document& doc, const Setup& setup,
                                  const std::vector<ShapeRef>& item) {
    constexpr double tol = 0.01;
    const std::optional<ContourChain> chain = contourChain(doc, setup, item, tol);
    if (!chain) {
        return item.empty() ? GeometrySide::Default : automaticSide(doc, setup, item.front());
    }
    if (chain->path.isClosed()) {
        const GeometrySide side = automaticSide(doc, setup, item.front());
        const ModelEntry* of = doc.project().findModel(item.front().modelId);
        const cad::Model* loaded = doc.model(item.front().modelId);
        return side == GeometrySide::Default && of && loaded
                   ? closedLoopSide(*loaded, modelToWcs(*of, setup), chain->path, chain->z)
                   : side;
    }
    const std::vector<Vec2> pts = chain->path.discretize(tol);
    const ModelEntry* entry = doc.project().findModel(item.front().modelId);
    const cad::Model* model = doc.model(item.front().modelId);
    if (pts.size() < 2 || !entry || !model) {
        return GeometrySide::Left;
    }
    return airSide(*model, modelToWcs(*entry, setup), pts, false, chain->z) < 0
               ? GeometrySide::Right
               : GeometrySide::Left;
}

namespace {

/// The operation's side, or the outline's own.
strategies::ContourSide sideOf(GeometrySide side, strategies::ContourSide operationSide) {
    return side == GeometrySide::Outside  ? strategies::ContourSide::Outside
           : side == GeometrySide::Inside ? strategies::ContourSide::Inside
                                          : operationSide;
}

/// Appends a toolpath that starts and ends at the clearance height (the next pass of a contour
/// or chamfer on another side or height).
void appendPass(toolpath::Toolpath& tp, const toolpath::Toolpath& pass, bool first) {
    if (first) {
        tp = pass;
        return;
    }
    tp.moves.insert(tp.moves.end(), pass.moves.begin(), pass.moves.end());
    tp.warnings.insert(tp.warnings.end(), pass.warnings.begin(), pass.warnings.end());
}

/// Why a hole operation with nothing selected is refused: it machines only the holes picked (#19).
std::string noHolesSelected(bool bosses) {
    return bosses ? "No bosses selected: pick boss faces in the Geometry tab"
                  : "No holes selected: pick hole faces in the Geometry tab";
}

/// Holes drillable along the tool axis whose faces the operation selects (any hole operation, a
/// live tool on a lathe included). Without a selection the operation is refused
/// (noHolesSelected): nothing is taken that the user did not pick. With `bosses`, the bosses a
/// tool can go around from along its axis instead (DL-0081).
std::vector<strategies::HoleTarget> selectedHoles(const Document& doc, const Setup& setup,
                                                  const Operation& op,
                                                  std::vector<std::string>& warnings,
                                                  bool bosses = false) {
    if (op.geometry.empty()) {
        throw userError(noHolesSelected(bosses));
    }
    std::vector<strategies::HoleTarget> targets;
    const strategies::StrategyInfo* info = strategies::findStrategy(op.type);
    const bool segmented =
        !bosses && info && info->find(strategies::kIncludeHoleSegmentsKey) &&
        strategies::ParamReader(*info, op.parameters).flag(strategies::kIncludeHoleSegmentsKey);
    const Project& project = doc.project();
    std::vector<Uuid> modelIds;
    for (const auto& ref : op.geometry) {
        if (std::find(modelIds.begin(), modelIds.end(), ref.modelId) == modelIds.end()) {
            modelIds.push_back(ref.modelId);
        }
    }
    for (const Uuid& modelId : modelIds) {
        const ModelEntry* entry = project.findModel(modelId);
        if (!entry) {
            continue;
        }
        const cad::Model& model = requireModel(doc, modelId);
        const Transform3 toWcs = modelToWcs(*entry, setup);
        // Tool axis (WCS +Z) expressed in model coordinates.
        const Vec3 axisInModel = toWcs.linear().transpose() * Vec3::UnitZ();
        const std::vector<cad::RoundSegment> segments =
            segmented ? cad::roundSegments(model, axisInModel) : std::vector<cad::RoundSegment>{};
        std::set<int> selectedFaces;
        for (const auto& ref : op.geometry) {
            // Faces only: an edge's index is no face's (#406).
            if (ref.modelId == modelId && ref.type == cad::SubShapeType::Face) {
                if (auto idx = cad::matchSubShape(model, ref.type, ref.signature, ref.index)) {
                    selectedFaces.insert(*idx);
                }
            }
        }
        for (const cad::Hole& hole :
             selectedHolesAlongToolAxis(model, axisInModel, selectedFaces, bosses)) {
            const Vec3 entryWcs = toWcs * hole.entry;
            targets.push_back({entryWcs.head<2>(), entryWcs.z(), hole.depth,
                               hole.bottom == cad::HoleBottom::Through, hole.diameter,
                               cad::segmentsAbove(segments, hole, axisInModel)});
        }
    }
    if (targets.empty()) {
        warnings.push_back(bosses ? "none of the selected faces belongs to a boss the tool can go "
                                    "around from along its axis"
                                  : "none of the selected faces belongs to a hole drillable along "
                                    "the tool axis");
    }
    return targets;
}

/// The setup's model as a triangle mesh in the WCS (3D strategies).
geom3d::Mesh partMeshInWcs(const Document& doc, const Setup& setup, double deflection) {
    if (!setup.modelId || !doc.project().findModel(*setup.modelId)) {
        throw userError("3D operations need the setup's model");
    }
    const ModelEntry& entry = *doc.project().findModel(*setup.modelId);
    geom3d::Mesh mesh = cad::tessellate(requireModel(doc, entry.id), {deflection, 0.2});
    mesh.transform(modelToWcs(entry, setup));
    return mesh;
}

/// The setup's part and every other model the operation's geometry is on.
geom3d::Mesh pickedPartsInWcs(const Document& doc, const Setup& setup, const Operation& op) {
    std::vector<Uuid> ids;
    if (setup.modelId) {
        ids.push_back(*setup.modelId);
    }
    for (const ShapeRef& ref : op.geometry) {
        ids.push_back(ref.modelId);
    }
    geom3d::Mesh out;
    for (auto it = ids.begin(); it != ids.end(); ++it) {
        const ModelEntry* entry = doc.project().findModel(*it);
        if (entry && std::find(ids.begin(), it, *it) == it) {
            geom3d::Mesh mesh = cad::tessellate(requireModel(doc, entry->id), {0.01, 0.2});
            mesh.transform(modelToWcs(*entry, setup));
            out.append(mesh);
        }
    }
    return out;
}

/// The setup's fixtures and workholding as one triangle mesh in the WCS (empty without them),
/// or in `frame` (given in the WCS: an operation's own frame). They are placed on the setup
/// itself (the workholding closes on the stock as the setup's WCS has it), then moved.
geom3d::Mesh fixtureMeshInWcs(const Document& doc, const Setup& setup,
                              const Transform3& frame = Transform3::Identity()) {
    geom3d::Mesh out;
    for (const sim::FixtureBody& body : keepClearBodiesInWcs(doc, setup)) {
        out.append(body.mesh);
    }
    if (!frame.isApprox(Transform3::Identity(), 1e-12)) {
        out.transform(frame.inverse());
    }
    return out;
}

/// Stock radius about the WCS X axis (4th-axis setups): a cylinder or tube stock of fixed size
/// on that axis (a hex bar: the radius of its corners), or the part's largest radius grown by
/// the side offset. A bar of any size must lie on that axis, which is the one the table turns it
/// about (#479): sized from the part, it is on the part's axis, and the WCS may not be.
double rotaryStockRadius(const Document& doc, const Setup& setup, const geom3d::Mesh& partWcs) {
    const Stock& st = setup.stock;
    if (st.kind == StockKind::Cylinder || st.kind == StockKind::Tube || st.kind == StockKind::Hex) {
        const auto shape = doc.stockShape(setup.id);
        if (!shape) {
            throw userError("the setup's stock cannot be resolved");
        }
        const Transform3 toWcs = setup.wcs.toParent().inverse();
        const Vec3 base = toWcs * shape->base;
        const Vec3 axis = (toWcs.linear() * shape->axis).normalized();
        const std::string_view kind = st.kind == StockKind::Hex ? "hex" : "cylinder";
        if (std::abs(std::abs(axis.x()) - 1.0) > 1e-6) {
            throw userError(fmt::format("the {} stock must lie along the WCS X axis (the rotary "
                                        "axis): turn the setup's WCS so its X runs along the stock",
                                        kind));
        }
        if (base.tail<2>().norm() > 1e-6) {
            throw userError(fmt::format(
                "the setup's WCS origin is off the {} stock's axis (the rotary axis): move it on "
                "to the axis with Origin from in the setup's properties",
                kind));
        }
        if (st.size == StockSize::Fixed) {
            return shape->outerRadius();
        }
    }
    if (st.kind == StockKind::Model) {
        // A stock model: its largest radius about the axis.
        const std::optional<geom3d::Mesh> mesh = stockMeshInWcs(doc, setup);
        if (!mesh) {
            throw userError("the setup's stock cannot be resolved");
        }
        double r = 0.0;
        for (const Vec3& v : mesh->vertices) {
            r = std::max(r, std::hypot(v.y(), v.z()));
        }
        return r;
    }
    double r = 0.0;
    for (const Vec3& v : partWcs.vertices) {
        r = std::max(r, std::hypot(v.y(), v.z()));
    }
    return r + (st.size == StockSize::Part ? 0.0 : st.offsetSide);
}

/// The setup's stock along the WCS direction `axis` (unit): its lowest and highest coordinate.
std::pair<double, double> stockAlong(const Document& doc, const Setup& setup, const Vec3& axis) {
    const auto shape = doc.stockShape(setup.id);
    if (!shape) {
        throw userError("the setup's stock cannot be resolved");
    }
    const Transform3 toWcs = setup.wcs.toParent().inverse();
    double lo = std::numeric_limits<double>::infinity();
    double hi = -lo;
    auto add = [&](double v) {
        lo = std::min(lo, v);
        hi = std::max(hi, v);
    };
    switch (shape->kind) {
    case StockShape::Kind::Box:
        for (const Vec3& c : shape->corners()) {
            add((toWcs * c).dot(axis));
        }
        break;
    case StockShape::Kind::Cylinder:
    case StockShape::Kind::Hex: {
        const Vec3 u = (toWcs.linear() * shape->axis).normalized();
        const double across =
            shape->outerRadius() * std::sqrt(std::max(0.0, 1.0 - u.dot(axis) * u.dot(axis)));
        for (const Vec3& end :
             {Vec3(shape->base), Vec3(shape->base + shape->axis * shape->length)}) {
            const double v = (toWcs * end).dot(axis);
            add(v - across);
            add(v + across);
        }
        break;
    }
    case StockShape::Kind::Model: {
        const std::optional<geom3d::Mesh> mesh = stockMeshInWcs(doc, setup);
        if (!mesh) {
            throw userError("the setup's stock cannot be resolved");
        }
        for (const Vec3& v : mesh->vertices) {
            add(v.dot(axis));
        }
        break;
    }
    }
    return {lo, hi};
}

/// The setup's workholding's up in the WCS: it is given along the stock's axes (DL-0103).
Vec3 workholdingUpInWcs(const Setup& setup) {
    return (setup.wcs.toParent().linear().transpose() * stockAxesOf(setup) *
            setup.workholding->up.normalized())
        .normalized();
}

/// The coordinate along `axis` of the setup's workholding's face towards the part: as far as it
/// reaches along its up, jaws included.
double workholdingFace(const Document& doc, const Setup& setup, const Vec3& axis) {
    const auto pose = setup.workholding ? setupWorkholdingPose(doc, setup) : std::nullopt;
    if (!pose) {
        throw userError("the setup has no workholding to measure a limit from: choose one on the "
                        "setup's page, or measure the limit from the stock or the part");
    }
    const Vec3 up = workholdingUpInWcs(setup);
    if (std::abs(up.dot(axis)) < 0.99) {
        throw userError("the setup's workholding is not lined up with the rotary axis: measure the "
                        "limit from the stock or the part");
    }
    const cad::TessellationOptions coarse{0.05, 0.35};
    double reach = -std::numeric_limits<double>::infinity();
    for (const PosedPart& part : pose->parts) {
        if (!part.collides) {
            continue;
        }
        const cad::Model* model = posedPartModel(doc, part);
        if (!model) {
            throw userError("a part of the setup's workholding is not loaded");
        }
        geom3d::Mesh mesh = cad::tessellate(*model, coarse);
        mesh.transform(part.toWcs);
        for (const Vec3& v : mesh.vertices) {
            reach = std::max(reach, v.dot(up));
        }
    }
    if (!std::isfinite(reach)) {
        throw userError("the setup's workholding has no parts to measure a limit from");
    }
    return reach * up.dot(axis);
}

/// The axis limits are measured along on this setup's machine, and which way the Front is
/// (DL-0108): from the workholding along its up when it stands along the axis, else up the axis.
std::pair<Vec3, int> limitAxis(const Project& project, const Setup& setup) {
    const Vec3 axis = machineFor(project, setup).isLathe() ? Vec3::UnitZ() : Vec3::UnitX();
    int sign = 1;
    if (setup.workholding) {
        const double along = workholdingUpInWcs(setup).dot(axis);
        if (std::abs(along) > 0.99) {
            sign = along > 0.0 ? 1 : -1;
        }
    }
    return {axis, sign};
}

/// The operation's limits (DL-0108) with the part from `partLo` to `partHi` along the axis (the
/// strategy's own part mesh, so that the part's ends are exactly where it has them).
AxialLimitValues limitsIn(const Document& doc, const Setup& setup, const Operation& op,
                          double partLo, double partHi) {
    const Project& project = doc.project();
    AxialLimitValues out;
    std::tie(out.axis, out.frontSign) = limitAxis(project, setup);
    const int s = out.frontSign;
    auto value = [&](const LimitSetting& l, bool front) -> double {
        const char* name = front ? "Front" : "Back";
        double base = 0.0;
        switch (l.from) {
        case LimitRef::PartFront:
            base = s > 0 ? partHi : partLo;
            break;
        case LimitRef::PartBack:
            base = s > 0 ? partLo : partHi;
            break;
        case LimitRef::StockFront:
        case LimitRef::StockBack: {
            const auto [lo, hi] = stockAlong(doc, setup, out.axis);
            base = (l.from == LimitRef::StockFront) == (s > 0) ? hi : lo;
            break;
        }
        case LimitRef::Workholding:
            base = workholdingFace(doc, setup, out.axis);
            break;
        case LimitRef::Origin:
            base = 0.0;
            break;
        case LimitRef::Picked: {
            const ModelEntry* entry = l.shape ? project.findModel(l.shape->modelId) : nullptr;
            if (!entry) {
                throw userError(fmt::format("pick a face or edge for the {} limit", name));
            }
            base = (modelToWcs(*entry, setup) * l.shape->signature.centroid).dot(out.axis);
            break;
        }
        }
        // Offsets go into the range: the Front's towards the Back, the Back's towards the Front.
        return base + (front ? -s : s) * l.offset;
    };
    out.front = value(op.limits.front, true);
    out.back = value(op.limits.back, false);
    out.frontStops = op.limits.front.end == LimitEnd::Stop;
    out.backStops = op.limits.back.end == LimitEnd::Stop;
    if (s * (out.front - out.back) <= 0.0) {
        throw userError(fmt::format("the Front limit ({:.3f}) is not in front of the Back limit "
                                    "({:.3f}): change the limits on the operation's Heights tab",
                                    out.front, out.back));
    }
    return out;
}

/// Whether the operation's strategy weighs lifts against ways at depth on time, with the
/// machine's rapid rate: 3D roughing's constant-engagement clearing (DL-0093), and parallel
/// finishing's links (DL-0138).
bool plansTravelOnTime(const Operation& op) {
    return op.type == "zlevel_rough" || op.type == "parallel3d";
}

/// The operation's strategy declares that it uses the in-process stock before it (rest
/// machining on): strategies::usesStockBefore.
bool restRequested(const Operation& op) {
    const strategies::StrategyInfo* info = strategies::findStrategy(op.type);
    return info && strategies::usesStockBefore(*info, op.parameters);
}

/// The in-process stock before an operation that uses it (restRequested), as its strategy gets
/// it: built once for every such strategy (DL-0119), in the operation's frame at its
/// `rest_resolution`, going on from the last unchanged operation (#198).
struct RestStock {
    sim::Stock stock;
    double minThickness = 0.0; ///< The thinnest rest kept (`rest_min_thickness`).
    std::vector<std::string> warnings;
};

std::optional<RestStock> restStockFor(const Document& doc, const Setup& owner, const Operation& op,
                                      CancelToken& cancel, ProgressSink& progress) {
    const strategies::StrategyInfo* info = strategies::findStrategy(op.type);
    if (!info || !info->restMachining) {
        return std::nullopt;
    }
    // Read strictly here: usesStockBefore takes a malformed switch as off (for keys and order),
    // and generation must refuse it rather than cut without the stock.
    const strategies::ParamReader reader(*info, op.parameters);
    if (!reader.flag(strategies::kRestMachiningKey)) {
        return std::nullopt;
    }
    StockBefore before =
        stockBeforeOperation(doc, owner, op.id, reader.number(strategies::kRestResolutionKey),
                             cancel, progress, operationFrame(op));
    return RestStock{std::move(before.stock), reader.number(strategies::kRestMinThicknessKey),
                     std::move(before.warnings)};
}

} // namespace

std::vector<LatheSupport> latheSupports(const Document& doc, const Setup& setup) {
    std::vector<LatheSupport> out;
    // Shown with the setup: without a machine there is none to show them on.
    const machine::Machine* machine = findMachineFor(doc.project(), setup);
    if (!machine || !machine->isLathe()) {
        return out;
    }
    if (const auto& t = setup.tailstock) {
        const LatheFitting* centre = t->centre ? doc.project().findFitting(*t->centre) : nullptr;
        const cad::Model* model = centre ? doc.modelData(centre->sha256) : nullptr;
        if (t->centre && !model) {
            throw userError("the tailstock's centre is not in the project: choose another");
        }
        if (centre && model) {
            // Its own model, tip at the point; the quill from where it seats.
            const double seat = t->tipZ + centreLength(*centre);
            const double q = t->quillDiameter / 2.0;
            out.push_back({"Tailstock", *Uuid::parse("0a5e1e0d-7a11-4570-8c6b-000000000001"),
                           cad::revolvedAboutZ({{seat, 0.0},
                                                {seat, q},
                                                {seat + t->quillLength, q},
                                                {seat + t->quillLength, 0.0}})});
            out.push_back({"Tailstock centre", tailstockCentreSupportId(),
                           cad::transformed(*model, centreInWcs(*centre, t->tipZ))});
        } else {
            const double r = t->centreDiameter / 2.0;
            const double point = r / std::tan(t->centreAngle / 2.0);
            const double back = t->tipZ + point + t->quillLength;
            out.push_back({"Tailstock", *Uuid::parse("0a5e1e0d-7a11-4570-8c6b-000000000001"),
                           cad::revolvedAboutZ({{t->tipZ, 0.0},
                                                {t->tipZ + point, r},
                                                {t->tipZ + point, t->quillDiameter / 2.0},
                                                {back, t->quillDiameter / 2.0},
                                                {back, 0.0}})});
        }
    }
    if (const auto& s = setup.steadyRest) {
        double grip = s->gripDiameter / 2.0;
        if (grip <= 0.0) {
            CancelToken never;
            const geom2d::Regions there =
                geom2d::intersect(latheGeometry(doc, setup, never).stock,
                                  {{geom2d::Polyline::rectangle(Vec2(s->z - 0.5 * s->width, -1.0),
                                                                Vec2(s->z + 0.5 * s->width, 1e6)),
                                    {}}},
                                  {1e-3});
            for (const auto& r : there) {
                grip = std::max(grip, r.bounds().max.y());
            }
            if (grip <= 0.0) {
                throw userError(fmt::format(
                    "the steady rest at Z{:.3f} has no stock there to close on: set what it grips",
                    s->z));
            }
        }
        const double z0 = s->z - 0.5 * s->width;
        const double z1 = s->z + 0.5 * s->width;
        const double outer = std::max(s->outerDiameter / 2.0, grip + 1.0);
        out.push_back({"Steady rest", *Uuid::parse("0a5e1e0d-7a11-4570-8c6b-000000000002"),
                       cad::revolvedAboutZ({{z0, grip}, {z1, grip}, {z1, outer}, {z0, outer}})});
    }
    return out;
}

std::vector<sim::FixtureBody> fixtureBodiesInWcs(const Document& doc, const Setup& setup) {
    std::vector<sim::FixtureBody> out;
    // Coarse facets are enough: the clearance is far larger than the chord error.
    const cad::TessellationOptions coarse{0.05, 0.35};
    for (const LatheSupport& support : latheSupports(doc, setup)) {
        out.push_back({support.name, cad::tessellate(support.model, coarse)});
    }
    for (const Uuid& id : setup.fixtures) {
        const ModelEntry* entry = doc.project().findModel(id);
        if (!entry) {
            throw userError("a fixture of the setup is no longer in the project");
        }
        geom3d::Mesh mesh = cad::tessellate(requireModel(doc, id), coarse);
        mesh.transform(modelToWcs(*entry, setup));
        out.push_back({entry->name, std::move(mesh)});
    }
    if (const auto pose = setupWorkholdingPose(doc, setup)) {
        for (const PosedPart& body : pose->parts) {
            if (!body.collides) {
                continue; // kept out of the clearance and the checks on purpose
            }
            const cad::Model* model = posedPartModel(doc, body);
            if (!model) {
                throw userError("a part of the setup's workholding is not loaded");
            }
            geom3d::Mesh mesh = cad::tessellate(*model, coarse);
            mesh.transform(body.toWcs);
            out.push_back({body.name, std::move(mesh)});
        }
    }
    return out;
}

SoftJawBoring softJawBoring(const Document& doc, const Setup& setup) {
    // Jaws kept from the source setup (DL-0101) were bored there, where they closed.
    if (const Setup* source = workholdingSource(doc.project(), setup)) {
        throw userError(fmt::format("the jaws are setup '{}''s, which this setup keeps: bore them "
                                    "there",
                                    source->name));
    }
    const auto pose = setupWorkholdingPose(doc, setup);
    if (!pose || !pose->jaws || !pose->jaws->boreDiameter) {
        throw userError("the setup's jaws are not soft jaws bored to fit: choose a soft jaw set "
                        "and its bore in the setup's workholding");
    }
    const JawPlacement& j = *pose->jaws;
    SoftJawBoring out;
    out.bore = j.outside;
    out.diameter = *j.boreDiameter;
    out.depth = j.boreDepth;
    out.clampDiameter = j.clampDiameter;
    out.floor = j.stopZ;
    // Each jaw as it stands while bored: back from where it holds the work, radially.
    const double back = (j.boringTravel - j.travel) * j.radiusPerMm;
    const cad::TessellationOptions coarse{0.05, 0.35};
    for (const PosedPart& part : pose->parts) {
        if (!part.cut) {
            continue;
        }
        const cad::Model* model = doc.modelData(part.sha256);
        if (!model) {
            throw userError("a soft jaw of the setup is not loaded");
        }
        geom3d::Mesh mesh = cad::tessellate(*model, coarse);
        mesh.transform(part.toWcs);
        const geom3d::Aabb3 box = mesh.bounds();
        Vec3 out3 = 0.5 * (box.min + box.max);
        out3.z() = 0.0;
        if (out3.norm() > 1e-9) {
            Transform3 move = Transform3::Identity();
            move.translation() = out3.normalized() * back;
            mesh.transform(move);
        }
        out.before = geom2d::unite(out.before, sim::revolvedEnvelope(mesh, 0.5, 0.0));
    }
    if (out.before.empty()) {
        throw userError("the setup's soft jaws have no parts to bore");
    }
    geom2d::Aabb2 all;
    for (const auto& r : out.before) {
        all.extend(r.bounds());
    }
    const double r = 0.5 * out.diameter;
    const double far = all.max.y() + 10.0;
    const geom2d::Regions removed{
        {out.bore ? geom2d::Polyline::rectangle(Vec2(j.stopZ, -1.0), Vec2(all.max.x() + 10.0, r))
                  : geom2d::Polyline::rectangle(Vec2(j.stopZ, r), Vec2(all.max.x() + 10.0, far)),
         {}}};
    out.after = geom2d::subtract(out.before, removed, {1e-3});
    return out;
}

namespace {

std::vector<sim::LatheBody> revolvedBodies(const std::vector<sim::FixtureBody>& bodies,
                                           double grow) {
    std::vector<sim::LatheBody> out;
    for (const sim::FixtureBody& body : bodies) {
        geom2d::Regions area = sim::revolvedEnvelope(body.mesh, 0.5, grow);
        if (!area.empty()) {
            out.push_back({body.name, std::move(area)});
        }
    }
    return out;
}

/// The machine whose own chuck holds the setup's part on the main spindle, else null.
const machine::Machine* machineHolding(const Document& doc, const Setup& setup) {
    const machine::Machine* machine = findMachineFor(doc.project(), setup);
    if (!machine || !machine->lathe || !usesMachineChuck(setup)) {
        return nullptr;
    }
    const machine::LatheLayout& l = *machine->lathe;
    if ((onSubSpindle(setup) && l.subSpindle) || l.chuckDiameter <= 0.0 || l.chuckLength <= 0.0) {
        return nullptr;
    }
    return machine;
}

} // namespace

std::vector<sim::LatheBody> latheBodies(const Document& doc, const Setup& setup, double grow) {
    return revolvedBodies(fixtureBodiesInWcs(doc, setup), grow);
}

std::optional<sim::FixtureBody> machineChuckInWcs(const Document& doc, const Setup& setup) {
    const machine::Machine* machine = machineHolding(doc, setup);
    if (!machine) {
        return std::nullopt;
    }
    const machine::LatheLayout& l = *machine->lathe;
    // As the simulation stands the work in it: by its grip, from the back of the setup's stock.
    CancelToken never;
    const machine::WorkMount mount =
        latheWorkMount(doc, setup, *machine, latheGeometry(doc, setup, never).stock);
    const double z0 = l.workholdingMount;
    const double z1 = z0 + l.chuckLength;
    const double r = l.chuckDiameter / 2.0;
    geom3d::Mesh mesh = cad::tessellate(
        cad::revolvedAboutZ({{z0, 0.0}, {z1, 0.0}, {z1, r}, {z0, r}}), {0.05, 0.35});
    mesh.transform(mount.wcs.inverse());
    return sim::FixtureBody{std::string(machine::kLatheChuckPart), std::move(mesh)};
}

bool keepsClearOfChuck(const Document& doc, const Setup& setup) {
    return hasFixtures(setup) || machineHolding(doc, setup) != nullptr;
}

std::vector<sim::FixtureBody> keepClearBodiesInWcs(const Document& doc, const Setup& setup) {
    std::vector<sim::FixtureBody> out = fixtureBodiesInWcs(doc, setup);
    if (auto chuck = machineChuckInWcs(doc, setup)) {
        out.push_back(std::move(*chuck));
    }
    return out;
}

std::vector<sim::LatheBody> latheKeepClear(const Document& doc, const Setup& setup, double grow) {
    return revolvedBodies(keepClearBodiesInWcs(doc, setup), grow);
}

Transform3 modelToWcs(const ModelEntry& model, const Setup& setup) {
    return setup.wcs.toParent().inverse() * model.placement.toParent();
}

Transform3 sketchPlane(const Document& doc, const Sketch& sketch) {
    if (!sketch.faceModel) {
        return sketch.toProject();
    }
    const ModelEntry* entry = doc.project().findModel(*sketch.faceModel);
    if (!entry) {
        throw userError(fmt::format("sketch '{}' was made on a model that is no longer in the "
                                    "project",
                                    sketch.name));
    }
    const cad::Model& model = requireModel(doc, *sketch.faceModel);
    const auto index =
        cad::matchSubShape(model, cad::SubShapeType::Face, sketch.faceSignature, sketch.faceIndex);
    const auto plane = index ? cad::facePlane(model, *index) : std::nullopt;
    if (!plane) {
        throw userError(fmt::format("the face sketch '{}' was made on is no longer a planar face "
                                    "of its model; place the sketch again",
                                    sketch.name));
    }
    const Transform3 toProject = entry->placement.toParent();
    const Vec3 n = (toProject.linear() * plane->normal).normalized();
    const Vec3 at = toProject * plane->origin;
    Sketch moved = sketch;
    moved.normal = n;
    moved.origin = sketch.origin - (sketch.origin - at).dot(n) * n;
    return moved.toProject();
}

namespace {

/// Refuses turning when the stock, its `axis` and `base` in the WCS, is not on the spindle axis
/// (the WCS Z), naming what to change: the WCS axes, or its origin (issue #392). `checkBase`:
/// whether the base must be on the axis too.
void checkOnSpindleAxis(std::string_view kind, const Vec3& axis, const Vec3& base, bool checkBase) {
    if (std::abs(std::abs(axis.z()) - 1.0) > 1e-6) {
        throw userError(fmt::format("the {} stock must lie along the WCS Z axis (the spindle "
                                    "axis): turn the setup's WCS so its Z runs along the stock",
                                    kind));
    }
    if (checkBase && base.head<2>().norm() > 1e-6) {
        throw userError(fmt::format(
            "the setup's WCS origin is off the {} stock's axis (the spindle axis): move it on to "
            "the axis with Origin from in the setup's properties",
            kind));
    }
}

/// Refuses a setup that continues the stock of an earlier lathe setup `source` when its WCS Z is
/// not that setup's (the spindle axis), the same way round or flipped, naming what is off: the
/// axis, or the origin (#392).
void checkCarriedAxis(const Setup& setup, const Setup& source) {
    const Transform3 move = setup.wcs.toParent().inverse() * source.wcs.toParent();
    const Vec3 axis = move.linear() * Vec3::UnitZ();
    if (std::abs(std::abs(axis.z()) - 1.0) > 1e-6) {
        throw userError(fmt::format("the WCS Z axis must lie along the WCS Z axis of setup '{}', "
                                    "whose stock this setup continues: both are the spindle axis",
                                    source.name));
    }
    if ((move * Vec3::Zero()).head<2>().norm() > 1e-6) {
        throw userError(fmt::format(
            "the setup's WCS origin is off the spindle axis of setup '{}', whose stock this setup "
            "continues: move it on to the axis with Origin from in the setup's properties",
            source.name));
    }
}

/// Refuses a live tool operation on a lathe when the setup's WCS is off the stock's axis, as
/// turning is (checkOnSpindleAxis, latheGeometry): the post writes X as a diameter about the
/// WCS Z, so a hole would be drilled at the wrong radius (#392). The same stocks are checked:
/// a bar of typed size, and a stock continued from an earlier setup.
void checkLiveOnSpindleAxis(const Document& doc, const Setup& setup) {
    const Stock& st = setup.stock;
    if (st.kind == StockKind::FromSetup) {
        const std::vector<const Setup*> sources = stockSources(doc.project(), setup);
        if (!sources.empty() && machineFor(doc.project(), *sources.back()).isLathe()) {
            checkCarriedAxis(setup, *sources.back());
        }
        return;
    }
    const bool round = st.kind == StockKind::Cylinder || st.kind == StockKind::Tube;
    if ((!round && st.kind != StockKind::Hex) || st.size != StockSize::Fixed) {
        return;
    }
    const auto shape = doc.stockShape(setup.id);
    if (!shape) {
        return; // generating says what is wrong with the stock
    }
    const Transform3 toWcs = setup.wcs.toParent().inverse();
    checkOnSpindleAxis(round ? "cylinder" : "hex", (toWcs.linear() * shape->axis).normalized(),
                       toWcs * shape->base, true);
}

geom2d::Regions carriedLatheStock(const Document& doc, const Setup& setup,
                                  const geom2d::Regions& part, std::vector<std::string>& warnings,
                                  sim::LatheStock& cuts, CancelToken& cancel);

} // namespace

LatheGeometry latheGeometry(const Document& doc, const Setup& setup, CancelToken& cancel) {
    if (!setup.modelId || !doc.project().findModel(*setup.modelId)) {
        throw userError("turning needs the setup's model");
    }
    const ModelEntry& entry = *doc.project().findModel(*setup.modelId);
    LatheGeometry g;
    const cad::Model& model = requireModel(doc, entry.id);
    const Transform3 frame = modelToWcs(entry, setup);
    g.partIsRound = cad::turnsAboutZ(model, frame);
    g.part = g.partIsRound ? cad::axialProfile(model, frame, 1e-3)
                           : cad::axialEnvelope(model, frame, 1e-3);
    if (g.part.empty()) {
        throw userError("the model does not cross the spindle axis plane: align the setup's WCS Z "
                        "with the part's axis");
    }
    geom2d::Aabb2 pb;
    for (const auto& r : g.part) {
        pb.extend(r.bounds());
    }
    const Stock& st = setup.stock;
    if (st.kind == StockKind::FromSetup) {
        g.stock = carriedLatheStock(doc, setup, g.part, g.warnings, g.carriedCuts, cancel);
        return g;
    }
    if (st.kind == StockKind::Model) {
        // A stock model: what it sweeps turning about the spindle axis (DL-0096).
        const ModelEntry* stockEntry = st.model ? doc.project().findModel(*st.model) : nullptr;
        if (!stockEntry || st.model == setup.modelId) {
            throw userError("the setup's stock cannot be resolved: choose its stock model");
        }
        const cad::Model& stockModel = requireModel(doc, stockEntry->id);
        const Transform3 stockFrame = modelToWcs(*stockEntry, setup);
        if (cad::turnsAboutZ(stockModel, stockFrame)) {
            g.stock = cad::axialProfile(stockModel, stockFrame, 1e-3);
        } else {
            g.stock = cad::axialEnvelope(stockModel, stockFrame, 1e-3);
            g.warnings.push_back("the stock model is not round about the spindle axis: its "
                                 "outline is what it sweeps turning about the axis");
        }
        if (g.stock.empty()) {
            throw userError("the stock model does not cross the spindle axis plane: place it "
                            "on the WCS Z axis");
        }
        return g;
    }
    const bool round = st.kind == StockKind::Cylinder || st.kind == StockKind::Tube;
    const bool hex = st.kind == StockKind::Hex;
    double z0 = 0.0, z1 = 0.0, rIn = 0.0, rOut = 0.0;
    if (hex) {
        // A hex bar turns as the circle through its corners (DL-0098). Sized from the part, it
        // is sized across its flats as in the views, its axis on the part box's middle.
        const auto shape = doc.stockShape(setup.id);
        if (!shape) {
            throw userError("the setup's stock cannot be resolved");
        }
        const Transform3 toWcs = setup.wcs.toParent().inverse();
        const Vec3 base = toWcs * shape->base;
        const Vec3 axis = (toWcs.linear() * shape->axis).normalized();
        checkOnSpindleAxis("hex", axis, base, st.size == StockSize::Fixed);
        z0 = std::min(base.z(), base.z() + axis.z() * shape->length);
        z1 = std::max(base.z(), base.z() + axis.z() * shape->length);
        rOut = base.head<2>().norm() + shape->outerRadius();
    } else if (round && st.size == StockSize::Fixed) {
        const auto shape = doc.stockShape(setup.id);
        if (!shape) {
            throw userError("the setup's stock cannot be resolved");
        }
        const Transform3 toWcs = setup.wcs.toParent().inverse();
        const Vec3 base = toWcs * shape->base;
        const Vec3 axis = (toWcs.linear() * shape->axis).normalized();
        checkOnSpindleAxis("cylinder", axis, base, true);
        z0 = std::min(base.z(), base.z() + axis.z() * shape->length);
        z1 = std::max(base.z(), base.z() + axis.z() * shape->length);
        rIn = shape->innerDiameter / 2.0;
        rOut = shape->diameter / 2.0;
    } else {
        // A bar around the part: radius grown by the side offset, front by the top offset.
        const bool part = st.size == StockSize::Part;
        z0 = pb.min.x() - (part ? 0.0 : st.offsetBottom);
        z1 = pb.max.x() + (part ? 0.0 : st.offsetTop);
        rOut = pb.max.y() + (part ? 0.0 : st.offsetSide);
        if (round && st.size == StockSize::OffsetFromPart && st.roundTo > 0.0) {
            // As resolveStock: the diameter and the length rounded up, the extra at the front.
            auto up = [&](double v) {
                return std::max(v, std::ceil(v / st.roundTo - 1e-9) * st.roundTo);
            };
            rOut = up(2.0 * rOut) / 2.0;
            z1 = z0 + up(z1 - z0);
        }
        if (st.kind == StockKind::Tube) {
            rIn = st.innerDiameter / 2.0;
            if (!(rIn > 0.0 && rIn < rOut)) {
                throw userError("the tube stock's inner diameter must be between 0 and its outer "
                                "diameter");
            }
        }
    }
    g.stock = {{geom2d::Polyline::rectangle(Vec2(z0, rIn), Vec2(z1, rOut)), {}}};
    return g;
}

bool liveDrive(const Operation& op, const tooling::Tool* tool) {
    if (op.type != "drill" && op.type != "tap" && op.type != "bore") {
        return !op.type.starts_with("turn_") && op.type != "bar_pull" &&
               op.type != "spindle_transfer";
    }
    return tool && tooling::isLive(*tool);
}

bool liveDrive(const Project& project, const Operation& op) {
    return liveDrive(op, op.toolId ? project.tools.findTool(*op.toolId) : nullptr);
}

namespace {

/// A tool of type `t` is one an operation of `type` starts with: the operation's own kind of
/// tool (an end mill for milling, a drill for drilling, and so on).
bool toolSuitsType(std::string_view type, tooling::ToolType t) {
    using tooling::ToolType;
    if (type == "spindle_transfer" || isNcInsert(type)) { // no tool (ADR-0007, DL-0122)
        return false;
    }
    // Probing operations take probes, and nothing else does (DL-0090).
    const bool probing = type.rfind("probe_", 0) == 0;
    if (probing || t == ToolType::Probe) {
        return probing && t == ToolType::Probe;
    }
    if (type == "chamfer2d") {
        return t == ToolType::Chamfer || t == ToolType::Engraver || t == ToolType::SpotDrill;
    }
    if (type == "trace2d") {
        return t == ToolType::Engraver || t == ToolType::Chamfer || t == ToolType::SpotDrill ||
               t == ToolType::BallEndMill || t == ToolType::FlatEndMill;
    }
    if (type == "edgebreak3d") {
        return t == ToolType::Chamfer || t == ToolType::BallEndMill;
    }
    if (type == "backbore") {
        return t == ToolType::BoringBar;
    }
    if (type == "backbore_interpolated") {
        return t == ToolType::BoringBar || t == ToolType::Lollipop || t == ToolType::SlotCutter;
    }
    if (type == "tap") {
        return t == ToolType::Tap;
    }
    if (type == "threadmill") {
        return t == ToolType::ThreadMill;
    }
    if (type == "drill") {
        return t == ToolType::Drill || t == ToolType::SpotDrill || t == ToolType::CenterDrill;
    }
    if (type == "turn_face" || type == "turn_rough" || type == "turn_finish" ||
        type == "turn_soft_jaws") {
        return t == ToolType::TurningInsert;
    }
    if (type == "turn_groove") {
        return t == ToolType::GroovingInsert;
    }
    if (type == "turn_thread") {
        return t == ToolType::ThreadingInsert;
    }
    if (type == "turn_partoff") {
        return t == ToolType::PartingInsert;
    }
    if (type == "bar_pull") {
        return t == ToolType::BarPuller;
    }
    if (type == "parallel3d" || type == "waterline3d" || type == "contour3d" ||
        type == "steep_shallow3d" || type == "pencil3d") {
        return t == ToolType::BallEndMill || t == ToolType::BullNoseEndMill;
    }
    if (type == "flat3d") {
        return t == ToolType::FlatEndMill || t == ToolType::BullNoseEndMill;
    }
    if (type == "facing") {
        return t == ToolType::FaceMill || t == ToolType::FlatEndMill ||
               t == ToolType::BullNoseEndMill;
    }
    if (type == "multiaxis_finish") {
        return t == ToolType::BallEndMill;
    }
    if (type == "swarf5x") {
        return t == ToolType::FlatEndMill || t == ToolType::BullNoseEndMill ||
               t == ToolType::BallEndMill;
    }
    if (type == "bore") {
        return t == ToolType::BoringBar || t == ToolType::Reamer || t == ToolType::FlatEndMill;
    }
    return t == ToolType::FlatEndMill || t == ToolType::BullNoseEndMill;
}

} // namespace

const tooling::Tool* defaultToolFor(const Project& project, std::string_view type) {
    const auto& tools = project.tools.tools;
    const tooling::Tool* tool = nullptr;
    // A transfer has no tool (ADR-0007), nor has an NC insert (DL-0122).
    if (!tools.empty() && type != "spindle_transfer" && !isNcInsert(type)) {
        using tooling::ToolType;
        const bool probing = type.rfind("probe_", 0) == 0;
        // The first tool that suits the type, else the first of the right kind (turning or
        // milling), else none: a turning operation never starts with a mill, nor the reverse.
        const bool turning = type.rfind("turn_", 0) == 0;
        auto it = std::find_if(tools.begin(), tools.end(),
                               [&](const tooling::Tool& t) { return toolSuitsType(type, t.type); });
        if (it == tools.end() && type != "bar_pull") { // only a puller pulls a bar
            it = std::find_if(tools.begin(), tools.end(), [&](const tooling::Tool& t) {
                return tooling::isTurningTool(t.type) == turning &&
                       (t.type == ToolType::Probe) == probing;
            });
        }
        if (it != tools.end()) {
            tool = &*it;
        }
    }
    return tool;
}

Operation newOperation(const Project& project, std::string_view type, std::string name,
                       const Json& parameters, const Operation* previous) {
    Operation op;
    op.type = std::string(type);
    op.name = std::move(name);
    // The previous operation's tool when it suits the type, with the preset it runs if the tool
    // still has it; not its overrides (ADR-0004). Else the first suitable tool and its first
    // preset.
    const tooling::Tool* kept =
        previous && previous->toolId ? project.tools.findTool(*previous->toolId) : nullptr;
    if (kept && toolSuitsType(type, kept->type)) {
        assignTool(op, project.tools, *kept);
        if (previous->presetId && kept->findPreset(*previous->presetId)) {
            op.presetId = previous->presetId;
        }
    } else if (const tooling::Tool* tool = defaultToolFor(project, type)) {
        assignTool(op, project.tools, *tool);
    }
    for (const auto& [key, value] : parameters.items()) {
        op.parameters[key] = value;
    }
    // Its heights as they are measured, not "default" (0.2" above the stock, and so on).
    op.heights = defaultHeights(op);
    return op;
}

void setCycleForTool(Operation& op, const tooling::Tool* before, const tooling::Tool& tool) {
    using tooling::ToolType;
    if (op.type != "drill" || (before && before->type == tool.type)) {
        return;
    }
    if (tool.type == ToolType::Tap) {
        op.parameters["cycle"] = "tap";
    } else if (tool.type == ToolType::Reamer || tool.type == ToolType::BoringBar) {
        op.parameters["cycle"] = "bore";
    } else {
        op.parameters["cycle"] = "drill";
    }
}

void assignTool(Operation& op, const tooling::ToolLibrary& tools, const tooling::Tool& tool) {
    setCycleForTool(op, op.toolId ? tools.findTool(*op.toolId) : nullptr, tool);
    op.toolId = tool.id;
    op.presetId.reset();
    if (!tool.presets.empty()) {
        op.presetId = tool.presets.front().id;
    }
}

bool liveGoesAround(const Operation& op, const tooling::Tool& tool) {
    if (!liveDrive(op, &tool) || op.type == "drill" || op.type == "tap") {
        return false;
    }
    return op.type != "bore" ||
           (tool.type != tooling::ToolType::Reamer && tool.type != tooling::ToolType::BoringBar);
}

bool liveMills(const Project& project, const Operation& op) {
    const tooling::Tool* tool = op.toolId ? project.tools.findTool(*op.toolId) : nullptr;
    return op.enabled && tool && liveGoesAround(op, *tool);
}

bool stockIsMilled(const Project& project, const Setup& setup) {
    for (const Setup* source : stockSources(project, setup)) {
        if (machineFor(project, *source).isLathe() &&
            std::any_of(source->operations.begin(), source->operations.end(),
                        [&](const Operation& op) { return liveMills(project, op); })) {
            return true;
        }
    }
    return false;
}

geom2d::Polyline latheCutter(const tooling::Tool& tool, const toolpath::Toolpath& path) {
    if (!tooling::isTurningTool(tool.type)) {
        return tooling::holeToolOutline(tool);
    }
    const geom2d::Polyline outline =
        tooling::turningShape(tool, tooling::turningSideOf(path.tipQuadrant)).outline;
    return tooling::turningAwayFromChuck(path.tipQuadrant) ? tooling::mirroredInZ(outline)
                                                           : outline;
}

toolpath::Toolpath latheMoves(const toolpath::Toolpath& path, const tooling::Tool& tool) {
    toolpath::Toolpath out = toolpath::expandCycles(path);
    if (tool.type == tooling::ToolType::Tap) {
        for (toolpath::Move& m : out.moves) {
            if (m.kind == toolpath::MoveKind::Linear) {
                m.pitch = tool.mill.threadPitch;
            }
        }
    }
    return out;
}

namespace {

OperationHeightValues heightsIn(const Document& doc, const Setup& setup, const Operation& op);

/// Bounds of lathe-plane regions.
geom2d::Aabb2 latheBounds(const geom2d::Regions& regions) {
    geom2d::Aabb2 box;
    for (const auto& r : regions) {
        box.extend(r.bounds());
    }
    return box;
}

/// The stock an operation of `setup` finds on a lathe (DL-0043): `stock` (the setup's) less what
/// its earlier enabled operations cut, or only their holes; all of them without an `operationId`.
/// An operation that fails is left out: it shows its own error in its setup, and for another
/// setup `warnings` says so.
sim::LatheStock latheStockBefore(const Document& doc, const Setup& setup,
                                 const geom2d::Regions& stock,
                                 const std::optional<Uuid>& operationId, bool holesOnly,
                                 CancelToken& cancel,
                                 std::vector<std::string>* warnings = nullptr) {
    sim::LatheStock current(stock);
    NullProgress quiet;
    for (const Operation& other : setup.operations) {
        if (operationId && other.id == *operationId) {
            break;
        }
        if (!other.enabled ||
            (holesOnly && !isHoleOperation(other.type) && other.type != "bar_pull")) {
            continue;
        }
        if (other.type == "spindle_transfer") {
            continue; // the sub-spindle takes hold (ADR-0007): nothing is cut
        }
        if (other.type == "bar_pull") {
            // The bar comes out of the chuck (DL-0091): whatever is held moves, the rest came off.
            current = current.pulled(
                strategies::ParamReader(*strategies::findStrategy("bar_pull"), other.parameters)
                    .number("pull_length"));
            continue;
        }
        try {
            const tooling::Tool* tool =
                other.toolId ? doc.project().tools.findTool(*other.toolId) : nullptr;
            if (!tool) {
                throw userError("the operation has no tool");
            }
            // In the lathe plane a mill's cut leaves the envelope as it was: the setup going on
            // from here plans around that, and its simulation has the milling (DL-0073).
            if (liveGoesAround(other, *tool)) {
                continue;
            }
            const auto path = cachedToolpath(doc, setup, other, cancel, quiet);
            if (path->live && sim::offTheAxis(*path)) {
                // A tap cuts its thread into a bore already there: it adds nothing to the stock.
                if (tool->type != tooling::ToolType::Tap) {
                    sim::cutHoles(current, tooling::holeToolSide(*tool),
                                  toolpath::expandCycles(*path));
                }
                continue;
            }
            sim::simulateTurning(
                current, latheCutter(*tool, *path),
                latheMoves(latheCutPath(doc, setup, other, *path, cancel, quiet), *tool), 0,
                std::numeric_limits<std::size_t>::max(), &cancel);
        } catch (const OperationCancelled&) {
            throw;
        } catch (const Error& e) {
            if (warnings) {
                warnings->push_back(fmt::format("the stock from setup '{}' leaves out '{}', which "
                                                "failed: {}",
                                                setup.name, other.name, e.what()));
            }
        }
    }
    return current;
}

/// What the earlier setup `setup` takes its stock from left, in `setup`'s lathe plane (DL-0044):
/// the pieces holding some of `part`, since one parted off stays behind in the other chuck.
geom2d::Regions carriedLatheStock(const Document& doc, const Setup& setup,
                                  const geom2d::Regions& part, std::vector<std::string>& warnings,
                                  sim::LatheStock& cuts, CancelToken& cancel) {
    const Project& project = doc.project();
    const std::vector<const Setup*> sources = stockSources(project, setup);
    if (sources.empty()) {
        throw userError("the stock comes from an earlier setup: choose one before this setup");
    }
    // What a mill cut is not axisymmetric, and a bar in its place would send rapids through it.
    for (const Setup* s : sources) {
        if (!machineFor(project, *s).isLathe()) {
            throw userError(fmt::format(
                "the stock comes from setup '{}', which is not on a lathe: what it cut cannot be "
                "held as a turned profile. Turn this setup from a bar or tube",
                s->name));
        }
    }
    const Setup& source = *sources.back();
    // The same spindle axis, the same way round or flipped: lathe plane to lathe plane.
    checkCarriedAxis(setup, source);
    const Transform3 move = setup.wcs.toParent().inverse() * source.wcs.toParent();
    const Vec3 axis = move.linear() * Vec3::UnitZ();
    const Vec3 origin = move * Vec3::Zero();
    const bool flipped = axis.z() < 0.0;
    const auto moved = [&](const geom2d::Polyline& line) {
        std::vector<Vec2> points = line.discretize(1e-3);
        for (Vec2& q : points) {
            q.x() = (flipped ? -q.x() : q.x()) + origin.z();
        }
        if (flipped) {
            std::reverse(points.begin(), points.end()); // mirrored: keeps the orientation
        }
        return geom2d::Polyline::fromPoints(points, true);
    };
    LatheGeometry earlier = latheGeometry(doc, source, cancel);
    warnings = std::move(earlier.warnings);
    const sim::LatheStock left = latheStockBefore(
        doc, source, earlier.stock, trailingBarPull(source), false, cancel, &warnings);
    geom2d::Regions stock;
    for (const geom2d::Region& r : left.profile()) {
        geom2d::Region piece{moved(r.outer), {}};
        for (const geom2d::Polyline& hole : r.holes) {
            piece.holes.push_back(moved(hole));
        }
        double shared = 0.0;
        for (const auto& s : geom2d::intersect({piece}, part, {1e-3})) {
            shared += s.area();
        }
        if (shared > 1e-6) {
            stock.push_back(std::move(piece));
        }
    }
    if (stock.empty()) {
        throw userError(
            fmt::format("setup '{}' leaves no stock around this setup's part", source.name));
    }
    cuts.takeCuts(earlier.carriedCuts, move);
    cuts.takeCuts(left, move);
    if (setup.workholding && !linksWorkholding(setup)) { // kept: where it closed (DL-0101)
        warnings.push_back(fmt::format(
            "the workholding closes on the first stock of setup '{}', not on what it left: check "
            "the jaws against the stock by eye",
            source.name));
    }
    return stock;
}

/// What a turret can reach (DL-0063), the toolpath in its operation's frame: a tool along Z, or
/// across the part. Across it, a hole must cross the spindle's axis or have a Y axis to go by.
/// Where a turret's tool can point: along the spindle or square across it.
void checkLiveReach(const Operation& op) {
    const Transform3 frame =
        op.orientation ? operationFrame(op) : Transform3(Transform3::Identity());
    const Vec3 axis = frame.linear().col(2);
    if (axis.z() < -1.0 + 1e-6) {
        throw userError("a turret's tool comes from the front of the part: turn the part round in "
                        "another setup to drill its back");
    }
    if (axis.z() < 1.0 - 1e-6 && std::abs(axis.z()) > 1e-6) {
        throw userError(fmt::format("the tool's axis is {:.3f}° off the spindle's: a turret's tool "
                                    "goes along it or square across it, without a B axis",
                                    radToDeg(std::acos(std::clamp(axis.z(), -1.0, 1.0)))));
    }
}

/// A live tool going around what it cuts, by the operation's Live tool axes.
void checkLiveMilling(const toolpath::Toolpath& tp, const machine::Machine& machine,
                      const Operation& op) {
    checkLiveReach(op);
    if (tp.compensation != toolpath::Compensation::None) {
        throw userError("a live tool on a lathe does not use the control's cutter compensation: "
                        "set the operation's Compensation to the computer's");
    }
    const Transform3 frame =
        op.orientation ? operationFrame(op) : Transform3(Transform3::Identity());
    const Vec3 axis = frame.linear().col(2);
    const bool across = std::abs(axis.z()) < 1e-6;
    if (tp.liveAxes == toolpath::LiveAxes::Polar) {
        if (across) {
            throw userError("polar interpolation works on the part's face: for a tool across the "
                            "part, set the operation's Live tool axes to the Y axis");
        }
        return;
    }
    if (machine.hasYAxis()) {
        return;
    }
    const double c = across ? std::atan2(axis.y(), axis.x()) : tp.liveC;
    const Vec3 side(-std::sin(c), std::cos(c), 0.0);
    double furthest = 0.0;
    for (const toolpath::Move& m : tp.moves) {
        if (m.kind != toolpath::MoveKind::Dwell) {
            furthest = std::max(furthest, std::abs((frame * m.end).dot(side)));
        }
    }
    if (furthest > 1e-6) {
        throw userError(fmt::format(
            "this operation goes {:.3f} mm off the spindle's centre in Y with C held still, and "
            "machine '{}' has no Y axis: choose a machine with one in the setup{}",
            furthest, machine.name,
            across ? "" : ", or set the operation's Live tool axes to polar interpolation"));
    }
}

void checkLiveHoles(const toolpath::Toolpath& tp, const machine::Machine& machine,
                    const Operation& op) {
    checkLiveReach(op);
    const Transform3 frame =
        op.orientation ? operationFrame(op) : Transform3(Transform3::Identity());
    const Vec3 axis = frame.linear().col(2);
    if (std::abs(axis.z()) > 1e-6 || machine.hasYAxis()) {
        return;
    }
    const double c = std::atan2(axis.y(), axis.x());
    const Vec3 across(-std::sin(c), std::cos(c), 0.0);
    for (const toolpath::Move& m : tp.moves) {
        if (m.kind != toolpath::MoveKind::Cycle) {
            continue;
        }
        const double off = (frame * m.end).dot(across);
        if (std::abs(off) > 1e-6) {
            throw userError(fmt::format(
                "this hole lies {:.3f} mm off the spindle's centre, across the tool, and machine "
                "'{}' has no Y axis: choose a machine with one in the setup, or drill a hole "
                "that crosses the part's axis",
                std::abs(off), machine.name));
        }
    }
}

/// Whether what `setup` starts from, or its operations before `op`, has been milled: a hole may
/// have come that way, which only the simulation's dexels hold.
bool milledBefore(const Project& project, const Setup& setup, const Operation& op) {
    if (stockIsMilled(project, setup)) {
        return true;
    }
    for (const Operation& other : setup.operations) {
        if (other.id == op.id) {
            break;
        }
        if (liveMills(project, other)) {
            return true;
        }
    }
    return false;
}

/// A tap off the spindle's axis needs a hole, as one on it does (DL-0072): each of its strokes in
/// the stock before it, around the core at stations along it, finds nothing solid. Refused when
/// something does. After milling the profile and the holes do not tell: the simulation looks.
void checkTapHoles(const Document& doc, const Setup& setup, const Operation& op,
                   const tooling::Tool& tool, const toolpath::Toolpath& tp, CancelToken& cancel) {
    if (tp.cycles.empty() || milledBefore(doc.project(), setup, op)) {
        return;
    }
    const LatheGeometry lg = latheGeometry(doc, setup, cancel);
    sim::LatheStock before = latheStockBefore(doc, setup, lg.stock, op.id, false, cancel);
    before.takeCuts(lg.carriedCuts, Transform3::Identity());
    const double core = tooling::tapCoreRadius(tool.mill);
    const Transform3 frame =
        op.orientation ? operationFrame(op) : Transform3(Transform3::Identity());
    const Vec3 axis = frame.linear().col(2);
    const Vec3 u = frame.linear().col(0);
    const Vec3 v = frame.linear().col(1);
    const auto inHole = [&](const Vec3& p) {
        return std::any_of(
            before.holes().begin(), before.holes().end(), [&](const sim::LatheHoleCut& h) {
                const Vec3 from = p - h.tip;
                const double along = from.dot(h.axis);
                if (along < -1e-9 || along > h.length + 1e-9) {
                    return false;
                }
                return (from - along * h.axis).norm() <= sim::holeRadiusAt(h, along) + 1e-6;
            });
    };
    const auto solid = [&](const Vec3& p) {
        const Vec2 q(p.z(), p.head<2>().norm());
        return std::any_of(before.profile().begin(), before.profile().end(),
                           [&](const geom2d::Region& r) { return r.contains(q); }) &&
               !inHole(p);
    };
    for (const toolpath::Move& m : tp.moves) {
        if (m.kind != toolpath::MoveKind::Cycle) {
            continue;
        }
        const toolpath::DrillCycle& c = tp.cycles.at(static_cast<std::size_t>(m.cycle));
        const Vec3 top = frame * Vec3(m.end.x(), m.end.y(), c.retractZ);
        const Vec3 tip = frame * Vec3(m.end.x(), m.end.y(), c.bottomZ);
        const double allowance = tooling::tapPointAllowance(core);
        const double length = (top - tip).norm() - allowance;
        const int stations = std::max(2, static_cast<int>(std::ceil(length / 0.25)) + 1);
        for (int k = 0; k < stations; ++k) {
            const Vec3 centre = tip + axis * (allowance + length * k / (stations - 1));
            for (int a = 0; a < 9; ++a) {
                const double angle = 2.0 * kPi * a / 8.0;
                const Vec3 p =
                    a == 8 ? centre
                           : Vec3(centre + core * (std::cos(angle) * u + std::sin(angle) * v));
                if (solid(p)) {
                    throw userError(fmt::format(
                        "T{} would cut solid stock at X{:.3f} Y{:.3f} Z{:.3f}: drill the hole "
                        "first, in an earlier operation",
                        tool.number, p.x(), p.y(), p.z()));
                }
            }
        }
    }
}

/// Whether the operation selects the hole on the lathe's spindle axis, which the spindle drills
/// and finds without a selection, and nothing else: each selected face is a wall of a hole there,
/// or goes round the axis (the hole's bottom, the face it starts in).
bool onSpindleAxis(const Document& doc, const Setup& setup, const Operation& op) {
    constexpr double kOnAxis = 1e-3;
    bool hole = false;
    for (const ShapeRef& ref : op.geometry) {
        const ModelEntry* entry = doc.project().findModel(ref.modelId);
        const cad::Model* model = doc.model(ref.modelId);
        if (!entry || !model || ref.type != cad::SubShapeType::Face) {
            continue; // no face, as for selectedHoles
        }
        const auto face = cad::matchSubShape(*model, ref.type, ref.signature, ref.index);
        if (!face) {
            continue;
        }
        const Transform3 toWcs = modelToWcs(*entry, setup);
        const Vec3 axisInModel = toWcs.linear().transpose() * Vec3::UnitZ();
        const std::vector<cad::Hole> holes =
            selectedHolesAlongToolAxis(*model, axisInModel, {*face}, false);
        const auto offAxis = [&](const Vec3& p) {
            return (toWcs * p).head<2>().norm() >= kOnAxis;
        };
        if (!holes.empty()) {
            if (std::ranges::any_of(holes, [&](const cad::Hole& h) { return offAxis(h.entry); })) {
                return false;
            }
            hole = true;
            continue;
        }
        const cad::ShapeSignature s = cad::signatureOf(*model, ref.type, *face);
        if (offAxis(s.centroid) || std::abs(s.direction.dot(axisInModel)) < 1.0 - 1e-6) {
            return false;
        }
    }
    return hole;
}

/// A hole on a lathe's spindle axis (DL-0043): where it goes, and what is checked of its toolpath.
class LatheHole {
public:
    LatheHole(const Document& doc, const Setup& setup, const Operation& op,
              const tooling::Tool& tool, CancelToken& cancel)
        : doc_(doc), setup_(setup), tool_(tool), cancel_(cancel),
          checked_(strategies::collisionMode(op.type, op.parameters) !=
                   strategies::CollisionMode::Disabled) {
        using tooling::ToolType;
        const ToolType t = tool.type;
        if (!op.geometry.empty() && !onSpindleAxis(doc, setup, op)) {
            throw userError(fmt::format(
                "the spindle drills on its axis only, and T{} is not a live tool: to drill the "
                "selected faces, tick Live tool in the tool's settings in the tool library, or "
                "clear them",
                tool.number));
        }
        if (op.type == "tap" && t != ToolType::Tap) {
            throw userError("tapping needs a tap");
        }
        const bool sized = t == ToolType::Reamer || t == ToolType::BoringBar;
        if (op.type == "bore" && !sized) {
            throw userError("boring on a lathe needs a reamer or a boring bar: other tools bore by "
                            "turning around the hole, which needs live tooling");
        }
        if (op.type == "drill" && t != ToolType::Drill && t != ToolType::SpotDrill &&
            t != ToolType::CenterDrill) {
            throw userError("drilling on a lathe needs a drill, spot drill or centre drill: use "
                            "the Tapping operation for a tap, the Bore operation for a reamer or a "
                            "boring bar");
        }
        const double r = tool.mill.diameter / 2.0;
        const double pitch = tool.mill.threadPitch;
        if (t == ToolType::Tap && pitch <= 0.0) {
            throw userError("tapping needs the tap's thread pitch");
        }
        needsBore_ = t == ToolType::Tap || sized;
        // A tap cuts into the wall by design: what has to fit is its tap drill.
        fit_ = t == ToolType::Tap ? r - 0.75 * pitch : r - kFitAllowance;
        core_ = t == ToolType::Tap ? tooling::tapCoreRadius(tool.mill) : r / 2.0;

        const LatheGeometry lg = latheGeometry(doc, setup, cancel);
        part_ = lg.part;
        warnings_ = lg.warnings;
        before_ = latheStockBefore(doc, setup, lg.stock, op.id, false, cancel);
        pb_ = latheBounds(part_);
        const geom2d::Aabb2 sb = latheBounds(lg.stock);
        // Starts at the stock the tool finds in front of it; a tool following a drill, at the
        // wall of the hole it runs in.
        const double band = needsBore_ ? r + 0.5 : r;
        const geom2d::Regions ahead =
            geom2d::intersect(before_.profile(),
                              {{geom2d::Polyline::rectangle(Vec2(sb.min.x() - 1.0, -1.0),
                                                            Vec2(sb.max.x() + 1.0, band)),
                                {}}},
                              {1e-3});
        top_ = ahead.empty() ? pb_.max.x() : latheBounds(ahead).max.x();
        if (std::abs(top_ - pb_.max.x()) < kSnap) {
            top_ = pb_.max.x(); // faced to the part's front
        }
    }

    /// The hole: `depth` from the part's front, or (0) as deep as the part lets the tool go.
    strategies::HoleTarget target(double depth) {
        strategies::HoleTarget hole{Vec2::Zero(), top_, 0.0, false, tool_.mill.diameter};
        double bottom = pb_.max.x() - depth;
        if (depth <= 0.0) {
            const std::vector<Vec2> shape = silhouette(fit_);
            // How far back the tool reaches, and where from its tip it has its full radius.
            double reach = 0.0;
            double point = std::numeric_limits<double>::infinity();
            for (const Vec2& q : shape) {
                reach = std::max(reach, q.x());
                if (std::abs(q.y()) >= fit_ - 1e-9) {
                    point = std::min(point, q.x());
                }
            }
            double lo = pb_.min.x() - reach;
            if (!meets(swept(shape, lo, pb_.max.x()), part_)) {
                bottom = pb_.min.x();
                hole.through = true;
            } else {
                double hi = pb_.max.x();
                while (hi - lo > 1e-4) {
                    const double mid = 0.5 * (lo + hi);
                    (meets(swept(shape, mid, pb_.max.x()), part_) ? lo : hi) = mid;
                }
                // Stopped before its full diameter is in: a hole it does not fit.
                if (pb_.max.x() - hi < std::max(point, 0.1)) {
                    throw userError(fmt::format(
                        "the part has no hole on the spindle axis that T{} fits: set the "
                        "operation's Bottom height to drill one anyway",
                        tool_.number));
                }
                // Exactly on the bottom it found, not the search's last step.
                bottom = snapped(hi);
                tipAtBottom_ = true;
            }
        }
        hole.depth = top_ - bottom;
        return hole;
    }

    /// The part's front, where target()'s depth is measured from (WCS Z).
    double front() const noexcept { return pb_.max.x(); }

    /// True when the tip is what reaches target()'s bottom, whatever the depth mode.
    bool tipAtBottom() const noexcept { return tipAtBottom_; }

    /// Refuses what must not run; warns of a hole that cuts the part, which may be meant.
    void check(toolpath::Toolpath& tp) const {
        tp.warnings.insert(tp.warnings.begin(), warnings_.begin(), warnings_.end());
        if (tp.cycles.empty()) {
            return;
        }
        const double bottom = tp.cycles.front().bottomZ;
        if (needsBore_ && meets(swept(silhouette(core_), bottom, top_), before_.profile())) {
            throw userError(fmt::format("T{} would cut solid stock on its way to Z{:.3f}: drill "
                                        "the hole first, in an earlier operation",
                                        tool_.number, bottom));
        }
        if (meets(swept(silhouette(fit_), bottom, pb_.max.x()), part_)) {
            tp.warnings.push_back(fmt::format(
                "T{} cuts into the part: the hole's depth goes further than the part's hole, down "
                "to Z{:.3f}",
                tool_.number, bottom));
        }
        if (!keepsClearOfChuck(doc_, setup_) || !checked_) {
            return; // the chuck is not checked with Collision detection Disabled (DL-0114)
        }
        const toolpath::Toolpath moves = latheMoves(tp, tool_);
        const geom2d::Polyline outline = tooling::holeToolOutline(tool_);
        const auto hits = sim::checkTurningFixtures(
            moves, outline, latheKeepClear(doc_, setup_, setup_.fixtureClearance), 200, &cancel_);
        if (!hits.empty()) {
            const bool touches =
                !sim::checkTurningFixtures(moves, outline, latheKeepClear(doc_, setup_, 0.0), 1,
                                           &cancel_)
                     .empty();
            throw latheFixtureError(fmt::format("T{}", tool_.number), hits, touches, setup_,
                                    doc_.project().displayUnit,
                                    {"set the operation's Bottom height to stop short of {them}",
                                     "grip the bar shorter"});
        }
    }

private:
    /// Half the ±0.05 mm on a hole's diameter that hole matching allows.
    static constexpr double kFitAllowance = 0.025;
    /// Clipping and the search land this close to the height they are after.
    static constexpr double kSnap = 5e-3;

    /// `z`, or the height of the part's vertex it is next to.
    double snapped(double z) const {
        for (const auto& r : part_) {
            for (const Vec2& q : r.outer.discretize(1e-3)) {
                if (std::abs(q.x() - z) < kSnap) {
                    return q.x();
                }
            }
        }
        return z;
    }

    std::vector<Vec2> silhouette(double radius) const {
        std::vector<Vec2> points = tooling::holeToolOutline(tool_).discretize(1e-3);
        for (Vec2& q : points) {
            q.y() = std::clamp(q.y(), -radius, radius);
        }
        return points;
    }
    /// The area `shape` covers with its tip going from `zTop` down to `zTip`.
    static geom2d::Regions swept(const std::vector<Vec2>& shape, double zTip, double zTop) {
        std::vector<Vec2> points;
        for (const Vec2& q : shape) {
            points.emplace_back(q.x() + zTip, q.y());
            points.emplace_back(q.x() + zTop, q.y());
        }
        return {{geom2d::Polyline::fromPoints(sim::convexHull(std::move(points)), true), {}}};
    }
    static bool meets(const geom2d::Regions& a, const geom2d::Regions& b) {
        double area = 0.0;
        for (const auto& r : geom2d::intersect(a, b, {1e-3})) {
            area += r.area();
        }
        return area > 1e-6;
    }

    const Document& doc_;
    const Setup& setup_;
    const tooling::Tool& tool_;
    CancelToken& cancel_;
    bool checked_ = true; ///< Collision detection is not Disabled.
    geom2d::Regions part_;
    std::vector<std::string> warnings_;
    sim::LatheStock before_;
    geom2d::Aabb2 pb_;
    double top_ = 0.0;
    double fit_ = 0.0;  ///< The radius that has to fit the part's hole.
    double core_ = 0.0; ///< The radius that has to find no stock, when it needs a bore.
    bool needsBore_ = false;
    bool tipAtBottom_ = false;
};

/// The message when a hole's Bottom height is above its top.
Error bottomAboveTop(double bottom, double top, const Vec2& at) {
    return userError(fmt::format("the Bottom height (Z{:.3f}) is above the top of the hole at "
                                 "X{:.3f} Y{:.3f} (Z{:.3f}): set the Bottom height on the Heights "
                                 "tab below each hole's top",
                                 bottom, at.x(), at.y(), top));
}

/// The hole on a lathe's spindle axis down to the operation's Bottom height: from each hole's
/// bottom, as deep as the part lets the tool go; from its top, the part's front; or at a height.
strategies::HoleTarget latheHoleTarget(LatheHole& lathe, const OperationHeightValues& hv) {
    if (hv.holeBottomFrom == HeightRef::HoleBottom) {
        strategies::HoleTarget hole = lathe.target(0.0);
        const double bottom = hole.topZ - hole.depth + hv.holeBottomOffset;
        if (bottom > hole.topZ + 1e-9) {
            throw bottomAboveTop(bottom, hole.topZ, hole.position);
        }
        hole.depth = hole.topZ - bottom;
        hole.through = hole.through && hv.holeBottomOffset <= 1e-9;
        return hole;
    }
    const double bottom = hv.holeBottomFrom ? lathe.front() + hv.holeBottomOffset : *hv.bottom;
    if (bottom >= lathe.front() - 1e-9) {
        throw bottomAboveTop(bottom, lathe.front(), Vec2::Zero());
    }
    return lathe.target(lathe.front() - bottom);
}

/// Each hole down to the operation's Bottom height (OperationHeightValues::holeBottomFrom):
/// `holeBottomOffset` from its top or its bottom, or one height for all. Breakthrough applies
/// (HoleTarget::through) to a through hole while the Bottom height is measured from each
/// hole's bottom, at it or below it. `toHoleBottom`: the tool stops at a hole's bottom (a tap, a
/// thread mill), with a warning when the Bottom height is below it. Refuses a Bottom height above a
/// hole's top.
void applyHoleBottom(std::vector<strategies::HoleTarget>& holes, const OperationHeightValues& hv,
                     bool toHoleBottom, std::vector<std::string>& warnings) {
    bool stopped = false;
    for (strategies::HoleTarget& h : holes) {
        const double holeBottom = h.topZ - h.depth;
        double bottom = 0.0;
        bool through = false;
        if (hv.holeBottomFrom == HeightRef::HoleTop) {
            bottom = h.topZ + hv.holeBottomOffset;
        } else if (hv.holeBottomFrom == HeightRef::HoleBottom) {
            bottom = holeBottom + hv.holeBottomOffset;
            through = h.through && hv.holeBottomOffset <= 1e-9; // not when short of it
        } else if (hv.bottom) {
            bottom = *hv.bottom;
        } else {
            throw userError("internal: the hole operation has no Bottom height");
        }
        if (bottom > h.topZ + 1e-9) {
            throw bottomAboveTop(bottom, h.topZ, h.position);
        }
        if (toHoleBottom && bottom < holeBottom - 1e-9) {
            bottom = holeBottom;
            stopped = true;
        }
        h.depth = h.topZ - bottom;
        h.through = through;
    }
    if (stopped) {
        warnings.emplace_back("the Bottom height is below the bottom of a hole: the tool stops "
                              "at the hole's bottom");
    }
}

/// Refuses a canned cycle the setup's post does not take, for a cycle that plain moves cannot
/// make (peck tapping): it would be refused only when posting.
void requirePostCycle(const Project& project, const Setup& setup, toolpath::CycleType type) {
    const machine::Machine* onMachine = findMachineFor(project, setup);
    if (!onMachine) {
        throw userError(fmt::format("{} needs a post that takes it: choose the setup's machine",
                                    toolpath::isPeckTap(type) ? "peck tapping" : "this cycle"));
    }
    const post::PostScript post = postFor(project, setup, *onMachine);
    const auto& cycles = post.manifest().cycles;
    if (std::ranges::find(cycles, std::string(toolpath::toString(type))) == cycles.end()) {
        throw userError(fmt::format(
            "the post '{}' takes no {} cycle (\"{}\"): choose the rigid tapping cycle on the "
            "operation's Cutting tab, or a post that takes it",
            post.manifest().name,
            type == toolpath::CycleType::TapLeftPeck ? "left-hand peck tapping" : "peck tapping",
            toolpath::toString(type)));
    }
}

/// About a lathe's spindle, a wrapped operation works about the X axis (DL-0074): the part goes
/// there by a half turn that swaps the WCS's X and Z, and the toolpath comes back by it.
Transform3 swappedXZ() {
    Transform3 t = Transform3::Identity();
    t.linear() << 0.0, 0.0, 1.0, 0.0, -1.0, 0.0, 1.0, 0.0, 0.0;
    return t;
}

/// What a wrapped operation on a lathe works on: the stock as the earlier operations left it, by
/// its radius along the spindle, and heights that are radial, from the largest radius of that
/// stock by the offsets the operation's heights have from the stock's top.
struct LatheWrap {
    std::function<double(double)> radiusAt;
    strategies::Heights heights;
    std::vector<std::string> warnings;
};
LatheWrap latheWrap(const Document& doc, const Setup& setup, const Operation& op,
                    const StockInWcs& stock, const OperationHeightValues& hv, CancelToken& cancel) {
    const LatheGeometry lg = latheGeometry(doc, setup, cancel);
    const sim::LatheStock before = latheStockBefore(doc, setup, lg.stock, op.id, false, cancel);
    std::vector<std::vector<Vec2>> loops;
    for (const geom2d::Region& r : before.profile()) {
        loops.push_back(r.outer.discretize(1e-3));
    }
    LatheWrap out;
    out.radiusAt = [loops](double z) {
        double radius = 0.0;
        for (const std::vector<Vec2>& loop : loops) {
            for (std::size_t k = 0; k < loop.size(); ++k) {
                const Vec2& a = loop[k];
                const Vec2& b = loop[(k + 1) % loop.size()];
                if (z < std::min(a.x(), b.x()) || z > std::max(a.x(), b.x())) {
                    continue;
                }
                const double span = b.x() - a.x();
                radius = std::max(radius, std::abs(span) < 1e-12
                                              ? std::max(a.y(), b.y())
                                              : a.y() + (b.y() - a.y()) * (z - a.x()) / span);
            }
        }
        return radius;
    };
    const double outer = latheBounds(before.profile()).max.y();
    out.heights.clearance = outer + std::max(hv.clearance - stock.top, 0.0);
    out.heights.retract = outer + std::max(hv.retract - stock.top, 0.0);
    out.warnings = lg.warnings;
    return out;
}

/// The largest radius of the stock over the part's length.
double largestRadius(const std::function<double(double)>& radiusAt, const geom3d::Aabb3& part) {
    double radius = 0.0;
    const int samples = 200;
    for (int k = 0; k <= samples; ++k) {
        radius = std::max(radius, radiusAt(part.min.x() + part.size().x() * k / samples));
    }
    return radius;
}

/// A wrapped pocket about a lathe's spindle (DL-0074). The strategy works about the X axis: the
/// part goes there and the toolpath comes back by a half turn that swaps the WCS's X and Z. It
/// finds the stock as the earlier operations left it, so only what is above the part there gets
/// cut. Heights are radial here: from the largest radius of that stock.
toolpath::Toolpath wrappedOnLathe(const Document& doc, const Setup& setup, const Operation& op,
                                  const StockInWcs& stock, const OperationHeightValues& hv,
                                  strategies::RotaryPocketParams params,
                                  const strategies::Context& ctx, CancelToken& cancel) {
    const LatheWrap lw = latheWrap(doc, setup, op, stock, hv, cancel);
    const Transform3 swapped = swappedXZ();
    geom3d::Mesh part = partMeshInWcs(doc, setup, 0.005);
    part.transform(swapped);
    const geom3d::Aabb3 pb = part.bounds();
    const double stockRadius = largestRadius(lw.radiusAt, pb);
    if (stockRadius <= 0.0) {
        throw userError("the stock does not reach the part: nothing to wrap a pocket into");
    }
    params.stockRadiusAt = lw.radiusAt;
    const AxialLimitValues lim = limitsIn(doc, setup, op, pb.min.x(), pb.max.x());
    params.stopAtXMin = lim.lowerStops();
    params.stopAtXMax = lim.upperStops();
    const strategies::Context radial{ctx.tool,   ctx.feeds,    lw.heights,   ctx.chordTolerance,
                                     ctx.cancel, ctx.progress, ctx.rapidRate};
    toolpath::Toolpath tp =
        strategies::rotaryPocket(part, stockRadius, lim.lower(), lim.upper(), params, radial);
    tp = toolpath::transformed(tp, swapped);
    tp.warnings.insert(tp.warnings.begin(), lw.warnings.begin(), lw.warnings.end());
    return tp;
}

/// The edges and slot floors a wrapped contour follows (DL-0084), in the frame `wcsToFrame` maps
/// the WCS to, about its X axis. Edges of one model chain together.
void wrappedSelection(const Document& doc, const Setup& setup, const Operation& op,
                      const Transform3& wcsToFrame, double tol,
                      std::vector<strategies::WrappedCurve>& curves,
                      std::vector<strategies::WrappedSlot>& slots) {
    if (op.geometry.empty()) {
        throw userError("select the edges to follow, or a slot's floor, around the part");
    }
    // Edges by model and contour (DL-0109): each numbered contour chains on its own, the others
    // of a model together.
    std::vector<std::pair<std::pair<Uuid, int>, std::vector<int>>> edges;
    for (const ShapeRef& ref : op.geometry) {
        const ModelEntry* entry = doc.project().findModel(ref.modelId);
        if (!entry) {
            throw userError("the operation refers to a model that is no longer in the project");
        }
        const cad::Model& model = requireModel(doc, ref.modelId);
        if (ref.type == cad::SubShapeType::Vertex) {
            throw userError("a wrapped contour follows edges or a slot's floor: remove the "
                            "selected points");
        }
        const auto index = cad::matchSubShape(model, ref.type, ref.signature, ref.index);
        if (!index) {
            throw userError("a selected face or edge no longer exists in the model; select it "
                            "again");
        }
        if (ref.type == cad::SubShapeType::Face) {
            // Faces of one floor radius are one floor (a cylinder's face may come split).
            const Transform3 toFrame = wcsToFrame * modelToWcs(*entry, setup);
            std::vector<strategies::WrappedCurve> face;
            for (const cad::Chain3& c : cad::faceChains(model, *index, toFrame, tol)) {
                face.push_back({c.points, c.closed});
            }
            const double radius = cad::faceDistanceFromXAxis(model, *index, toFrame);
            auto slot = std::find_if(slots.begin(), slots.end(), [&](const auto& s) {
                return std::abs(s.floorRadius - radius) < 1e-6;
            });
            if (slot == slots.end()) {
                slots.push_back({{}, radius});
                slot = std::prev(slots.end());
            }
            slot->faces.push_back(std::move(face));
            continue;
        }
        const std::pair<Uuid, int> key{ref.modelId, std::max(0, ref.contour)};
        auto it =
            std::find_if(edges.begin(), edges.end(), [&](const auto& e) { return e.first == key; });
        if (it == edges.end()) {
            edges.push_back({key, {}});
            it = std::prev(edges.end());
        }
        it->second.push_back(*index);
    }
    for (const auto& [key, indices] : edges) {
        const Uuid& modelId = key.first;
        const Transform3 toFrame =
            wcsToFrame * modelToWcs(*doc.project().findModel(modelId), setup);
        for (const cad::Chain3& c :
             cad::edgeChains3d(requireModel(doc, modelId), indices, toFrame, tol)) {
            curves.push_back({c.points, c.closed});
        }
    }
}

/// A wrapped contour (DL-0084) on a 4th axis about the WCS X axis, or about a lathe's spindle as
/// a wrapped pocket is there.
toolpath::Toolpath wrappedContour(const Document& doc, const Setup& setup, const Operation& op,
                                  const StockInWcs& stock, const OperationHeightValues& hv,
                                  bool onLathe, strategies::RotaryContourParams params,
                                  const strategies::Context& ctx, CancelToken& cancel) {
    const Transform3 toFrame = onLathe ? swappedXZ() : Transform3::Identity();
    std::vector<strategies::WrappedCurve> curves;
    std::vector<strategies::WrappedSlot> slots;
    wrappedSelection(doc, setup, op, toFrame, ctx.chordTolerance / 2.0, curves, slots);
    geom3d::Mesh part = partMeshInWcs(doc, setup, 0.005);
    part.transform(toFrame);
    const geom3d::Aabb3 pb = part.bounds();
    double stockRadius = 0.0;
    strategies::Heights heights = ctx.heights;
    std::vector<std::string> warnings;
    if (onLathe) {
        LatheWrap lw = latheWrap(doc, setup, op, stock, hv, cancel);
        stockRadius = largestRadius(lw.radiusAt, pb);
        if (stockRadius <= 0.0) {
            throw userError("the stock does not reach the part: nothing to cut around it");
        }
        params.stockRadiusAt = lw.radiusAt;
        heights = lw.heights;
        warnings = std::move(lw.warnings);
    } else {
        stockRadius = rotaryStockRadius(doc, setup, part);
    }
    const AxialLimitValues lim = limitsIn(doc, setup, op, pb.min.x(), pb.max.x());
    params.xMin = lim.lower();
    params.xMax = lim.upper();
    params.stopAtXMin = lim.lowerStops();
    params.stopAtXMax = lim.upperStops();
    const strategies::Context radial{ctx.tool,   ctx.feeds,    heights,      ctx.chordTolerance,
                                     ctx.cancel, ctx.progress, ctx.rapidRate};
    toolpath::Toolpath tp = strategies::rotaryContour(curves, slots, stockRadius, pb.min.x(),
                                                      pb.max.x(), params, radial);
    if (onLathe) {
        tp = toolpath::transformed(tp, toFrame); // its own inverse
    }
    tp.warnings.insert(tp.warnings.begin(), warnings.begin(), warnings.end());
    return tp;
}

/// Wrapped around the part (DL-0024, DL-0074, DL-0084).
bool isWrapped(const std::string& type) {
    return type == "rotary_pocket" || type == "rotary_contour";
}

/// Swarf (DL-0085): the selected faces as ruled walls in the WCS, and the floor among them: a
/// flat face facing up, within 45 degrees of the tool axis.
std::pair<std::vector<strategies::RuledWall>, std::optional<strategies::SwarfFloor>>
swarfGeometry(const Document& doc, const Setup& setup, const Operation& op,
              const strategies::SwarfParams& sp, const tooling::Tool& tool, double chordTol) {
    if (op.geometry.empty()) {
        throw userError("select the wall faces to cut with the side of the tool (and a floor, "
                        "if the tool should stay above one)");
    }
    std::vector<strategies::RuledWall> walls;
    std::optional<strategies::SwarfFloor> floor;
    const double r = tool.mill.diameter / 2.0;
    for (const ShapeRef& ref : op.geometry) {
        if (ref.type != cad::SubShapeType::Face) {
            throw userError("swarf milling uses faces only; remove the selected edges");
        }
        const ModelEntry* entry = doc.project().findModel(ref.modelId);
        if (!entry) {
            throw userError("the operation refers to a model that is no longer in the project");
        }
        const cad::Model& model = requireModel(doc, ref.modelId);
        const auto index = cad::matchSubShape(model, ref.type, ref.signature, ref.index);
        if (!index) {
            throw userError("a selected face no longer exists in the model; select it again");
        }
        const Transform3 toWcs = modelToWcs(*entry, setup);
        if (const auto plane = cad::facePlane(model, *index)) {
            const Vec3 n = (toWcs.linear() * plane->normal).normalized();
            if (n.z() >= std::cos(kPi / 4.0)) {
                if (floor) {
                    throw userError("select one floor only: more than one selected flat face "
                                    "faces up");
                }
                floor = strategies::SwarfFloor{toWcs * plane->origin, n};
                continue;
            }
        }
        cad::RulingOptions ro;
        ro.tolerance = sp.tolerance;
        ro.offset = r + sp.stockToLeave;
        ro.chordTolerance = chordTol;
        ro.maxSpacing = std::max(0.5, r);
        cad::FaceRulings rulings = cad::faceRulings(model, *index, toWcs, ro);
        const std::string name = fmt::format("face {}", *index);
        if (!rulings.problem.empty()) {
            throw userError(fmt::format("{} cannot be cut with the side of the tool: {}", name,
                                        rulings.problem));
        }
        strategies::RuledWall wall;
        wall.name = name;
        for (cad::FaceRuling& fr : rulings.rulings) {
            wall.rulings.push_back({std::move(fr.points), std::move(fr.normals), fr.direction});
        }
        walls.push_back(std::move(wall));
    }
    if (walls.empty()) {
        throw userError("select the wall faces to cut with the side of the tool: the selected "
                        "face faces up, so it is taken as the floor");
    }
    return {std::move(walls), floor};
}

/// A bar pull (DL-0091): the puller on the spindle's axis, over the bar the chuck holds as the
/// earlier operations left it.
toolpath::Toolpath barPullToolpath(const Document& doc, const Setup& owner, const Setup& setup,
                                   const Operation& op, const tooling::Tool& tool,
                                   const tooling::CuttingPreset& preset, CancelToken& cancel,
                                   ProgressSink& progress) {
    if (!machineFor(doc.project(), setup).isLathe()) {
        throw userError("a bar pull is a lathe's: choose a lathe in the setup");
    }
    const LatheGeometry lg = latheGeometry(doc, setup, cancel);
    const sim::LatheStock before = latheStockBefore(doc, owner, lg.stock, op.id, false, cancel);
    const strategies::BarPullParams params = strategies::barPullParams(op.parameters, tool);
    const geom2d::Regions bar = before.heldBar();
    strategies::BarPullGeometry g;
    geom2d::Aabb2 box;
    for (const geom2d::Region& r : bar) {
        box.extend(r.bounds());
    }
    if (!bar.empty()) {
        g.front = box.max.x();
        // The bar where the jaws go over it.
        const geom2d::Regions gripped = geom2d::intersect(
            bar, {{geom2d::Polyline::rectangle(Vec2(g.front - params.grip, -1.0),
                                               Vec2(g.front + 1.0, box.max.y() + 1.0)),
                   {}}});
        for (const geom2d::Region& r : gripped) {
            g.radius = std::max(g.radius, r.bounds().max.y());
        }
    }
    const Context ctx{tool, strategies::feedsFor(tool, &preset), {}, 0.002, cancel, progress};
    toolpath::Toolpath tp = strategies::barPull(g, params, ctx);
    tp.warnings.insert(tp.warnings.begin(), lg.warnings.begin(), lg.warnings.end());
    tp.operationId = op.id;
    return tp;
}

/// A transfer to the sub-spindle (ADR-0007, DL-0092): Z2's moves and what the spindles do, every
/// value the user's and checked against the machine; no tool.
toolpath::Toolpath transferToolpath(const Document& doc, const Setup& owner, const Operation& op,
                                    CancelToken& cancel) {
    const Project& project = doc.project();
    const machine::Machine& machine = machineFor(project, owner);
    if (!machine.lathe || !machine.lathe->subSpindle) {
        throw userError(fmt::format("machine '{}' has no sub-spindle: choose a machine with one "
                                    "in the setup",
                                    machine.name));
    }
    if (onSubSpindle(owner)) {
        throw userError("the part is handed over from the main spindle: this setup is on the "
                        "sub-spindle");
    }
    const machine::LatheSubSpindle& sub = *machine.lathe->subSpindle;
    const Setup* target = transferTarget(project, owner);
    if (!target) {
        throw userError(fmt::format(
            "no setup on the sub-spindle takes its stock from this one: add a setup with its "
            "Spindle the sub-spindle and its stock From earlier setup '{}'",
            owner.name));
    }
    const strategies::ParamReader r(*strategies::findStrategy("spindle_transfer"), op.parameters);
    toolpath::SpindleTransfer t;
    t.feed = r.number("z2_feed");
    if (t.feed <= 0.0) {
        throw userError("the Z2 feed is 0: set the feed onto the part in the operation's Z2 feed");
    }
    const std::string spindles = r.choice("spindles");
    t.sync = spindles == "stopped"              ? toolpath::SpindleTransfer::Sync::Stopped
             : spindles == "synchronised_angle" ? toolpath::SpindleTransfer::Sync::Angle
                                                : toolpath::SpindleTransfer::Sync::Speed;
    if (t.sync != toolpath::SpindleTransfer::Sync::Stopped) {
        t.spindle = r.integer("rpm") / 60.0;
        if (t.spindle <= 0.0) {
            throw userError("the speed is 0: set the spindles' speed in the operation's Speed, or "
                            "choose both stopped");
        }
        const auto outside = [&](double lo, double hi) {
            return (hi > 0.0 && t.spindle > hi + 1e-9) || t.spindle < lo - 1e-9;
        };
        if (outside(machine.minSpindle, machine.maxSpindle)) {
            throw userError(fmt::format("the speed, {:.0f} rpm, is outside the main spindle's "
                                        "{:.0f} to {:.0f} rpm on machine '{}'",
                                        t.spindle * 60.0, machine.minSpindle * 60.0,
                                        machine.maxSpindle * 60.0, machine.name));
        }
        if (outside(sub.minSpindle, sub.maxSpindle)) {
            throw userError(fmt::format("the speed, {:.0f} rpm, is outside the sub-spindle's "
                                        "{:.0f} to {:.0f} rpm on machine '{}'",
                                        t.spindle * 60.0, sub.minSpindle * 60.0,
                                        sub.maxSpindle * 60.0, machine.name));
        }
    }
    t.angle = t.sync == toolpath::SpindleTransfer::Sync::Angle ? r.number("angle") : 0.0;
    t.partOff = r.choice("then") == "part_off";
    t.dwell = r.number("dwell");
    if (t.partOff) {
        bool after = false;
        bool partOff = false;
        for (const Operation& o : owner.operations) {
            if (o.id == op.id) {
                after = true;
            } else if (after && o.enabled && o.type == "turn_partoff") {
                partOff = true;
            }
        }
        if (!partOff) {
            throw userError("a part-off must follow the transfer in this setup: add one, or set "
                            "Then to open the main chuck");
        }
    }
    const double grip = transferGrip(op, machine);
    if (grip <= 0.0) {
        throw userError(fmt::format("the grip is 0, and machine '{}' does not say its "
                                    "sub-spindle's: set the operation's Grip",
                                    machine.name));
    }
    const auto pick = pickOffZ2(doc, owner, *target, machine, cancel);
    if (!pick) {
        throw userError(fmt::format(
            "the part on the sub-spindle does not line up with where this setup leaves it: set "
            "the WCS of setup '{}' on this one's Z axis, turned round",
            target->name));
    }
    t.pickZ2 = *pick;
    // Z2 grows away from the main spindle: the jaws stand off the part by the grip and clearance.
    t.approachZ2 = t.pickZ2 + grip + r.number("clearance");
    t.workZ2 = sub.workZ2;
    if (const machine::Axis* z2 = machine.axis("Z2")) {
        for (const auto& [what, value] :
             {std::pair{"takes the part", t.pickZ2}, std::pair{"comes up to it", t.approachZ2},
              std::pair{"cuts", t.workZ2}}) {
            if (value < z2->min - 1e-9 || value > z2->max + 1e-9) {
                throw userError(fmt::format("Z2 {:.3f}, where the sub-spindle {}, is outside "
                                            "its travel, {:.3f} to {:.3f}, on machine '{}'",
                                            value, what, z2->min, z2->max, machine.name));
            }
        }
    }
    toolpath::Toolpath tp;
    tp.strategy = "spindle_transfer";
    tp.operationId = op.id;
    tp.coolant = tooling::Coolant::Off;
    tp.spindleSpeed = t.spindle;
    tp.transfer = t;
    return tp;
}

/// The lowest height above the tip, less its clearance, of what of the tool assembly is above its
/// cutting part and can reach the part: a shank wider than the cutting part or the holder (at
/// `holderClearance`), and with `checkShank` the rest of the shank and the neck (from the flutes'
/// top: strategies::kShankTouch keeps them clear sideways only); infinity: none.
double aboveCutter(const sim::ToolShape& shape, double holderClearance, bool checkShank) {
    double above = std::numeric_limits<double>::infinity();
    for (const sim::SolidPiece& p : shape.shankPieces()) {
        if (std::max(p.r0, p.r1) > shape.cutRadius() + 1e-6) {
            above = std::min(above, p.h0 - holderClearance);
        } else if (checkShank) {
            above = std::min(above, p.h0);
        }
    }
    for (const sim::SolidPiece& p : shape.holderPieces()) {
        above = std::min(above, p.h0 - holderClearance);
    }
    return above;
}

/// The strategies that plan around obstacles level by level (DL-0034): under Avoid / trim they
/// get the places the tool may not go (levelKeepOuts), and avoidObstacles finds nothing to trim
/// on them. A chamfer cuts each edge around them, in and out by its own leads (#232).
bool plansAroundObstacles(const std::string& type) {
    return type == "zlevel_rough" || type == "pocket2d" || type == "flat3d" || type == "chamfer2d";
}

/// Under Collision detection's Avoid / trim, the places a level-based 3-axis operation's tool may
/// not go at each height (DL-0034, DL-0114): the fixtures and workholding at the setup's fixture
/// clearance, and the part for the shank and holder at the operation's holder clearance, within
/// `area` (WCS XY). Each level's passes are planned around them, entries, leads and links
/// included; `margin` [mm] keeps a path that follows their edge (smoothed after) clear.
std::vector<strategies::KeepOut> levelKeepOuts(const Document& doc, const Setup& owner,
                                               const Setup& setup, const Operation& op,
                                               const tooling::Tool& tool, const geom2d::Aabb2& area,
                                               double margin, CancelToken& cancel) {
    std::vector<strategies::KeepOut> out;
    if (!plansAroundObstacles(op.type) ||
        strategies::collisionMode(op.type, op.parameters) != strategies::CollisionMode::Avoid) {
        return out;
    }
    const Project& project = doc.project();
    const tooling::Holder* holder =
        tool.holderId ? project.tools.findHolder(*tool.holderId) : nullptr;
    const auto add = [&](std::shared_ptr<const strategies::ObstacleField> field) {
        if (field->isEmpty()) {
            return;
        }
        auto map = std::make_shared<const strategies::KeepOutMap>(*field, area, margin, cancel);
        out.push_back({[field, map](double z) {
            return map->at(z);
        }});
    };
    if (keepsClearOfChuck(doc, owner)) {
        // Placed on the setup, moved into the operation's frame.
        add(std::make_shared<const strategies::ObstacleField>(
            fixtureMeshInWcs(doc, owner, operationFrame(op)), tool, holder,
            setup.fixtureClearance));
    }
    const ModelEntry* model = setup.modelId ? project.findModel(*setup.modelId) : nullptr;
    // The holder and a shank wider than the cutting part. The neck and a shank no wider than it
    // (Shank / neck) would rub only beside the cutter's own reach, closer than the map's margin:
    // the trim keeps them off exactly.
    const double holderClearance =
        strategies::ParamReader(*strategies::findStrategy(op.type), op.parameters)
            .number(strategies::kHolderClearanceKey);
    if (model &&
        !std::isinf(aboveCutter(sim::ToolShape::fromTool(tool, holder), holderClearance, false))) {
        add(std::make_shared<const strategies::ObstacleField>(partMeshInWcs(doc, setup, 0.005),
                                                              tool, holder, holderClearance,
                                                              strategies::ToolReach::AboveCutter));
    }
    return out;
}

/// Parallel finishing (DL-0138): the lowest tip height near a tip position that Avoid / trim
/// leaves alone, so that a pass ends once where the shank, the holder or the workholding is in the
/// way instead of being trimmed there again and again; null without Avoid / trim.
std::function<double(const Vec3&)> lowestTip(const Document& doc, const Setup& owner,
                                             const Setup& setup, const Operation& op,
                                             const tooling::Tool& tool) {
    if (strategies::collisionMode(op.type, op.parameters) != strategies::CollisionMode::Avoid) {
        return nullptr;
    }
    const Project& project = doc.project();
    const tooling::Holder* holder =
        tool.holderId ? project.tools.findHolder(*tool.holderId) : nullptr;
    const strategies::ParamReader reader(*strategies::findStrategy(op.type), op.parameters);
    std::vector<std::shared_ptr<const strategies::ObstacleField>> fields;
    if (setup.modelId && project.findModel(*setup.modelId)) {
        fields.push_back(std::make_shared<const strategies::ObstacleField>(
            partMeshInWcs(doc, setup, 0.005), tool, holder,
            reader.number(strategies::kHolderClearanceKey),
            reader.flag(strategies::kCheckShankKey) ? strategies::ToolReach::AboveFlutes
                                                    : strategies::ToolReach::AboveCutter,
            strategies::kShankTouch));
    }
    if (keepsClearOfChuck(doc, owner)) {
        fields.push_back(std::make_shared<const strategies::ObstacleField>(
            fixtureMeshInWcs(doc, owner, operationFrame(op)), tool, holder,
            setup.fixtureClearance));
    }
    std::erase_if(fields, [](const auto& field) { return field->isEmpty(); });
    return [fields](const Vec3& tip) {
        double z = -std::numeric_limits<double>::infinity();
        for (const auto& field : fields) {
            if (tip.z() < field->ceiling()) {
                z = std::max(z, field->safeHeight(tip.head<2>()));
            }
        }
        return z;
    };
}

/// How avoidObstacles enters a trimmed cut again: by the operation's entry (its Entry, else a
/// ramp at the cutting preset's ramp angle), from its feed height (#174). A chamfer by a plunge:
/// it cuts a corner off an edge in the open, which a ramp would cross the part to reach (#232).
strategies::ReEntry reEntryOf(const Operation& op, const tooling::Tool& tool,
                              const tooling::CuttingPreset& preset, const OperationHeightValues& hv,
                              double entryTop) {
    const strategies::StrategyInfo& info = *strategies::findStrategy(op.type);
    const strategies::ParamReader reader(info, op.parameters);
    strategies::ReEntry re;
    re.entry = op.type == "chamfer2d" ? strategies::EntryKind::Plunge : strategies::EntryKind::Ramp;
    if (info.find("entry")) {
        const std::string entry = reader.choice("entry");
        re.entry = entry == "plunge"  ? strategies::EntryKind::Plunge
                   : entry == "helix" ? strategies::EntryKind::Helix
                                      : strategies::EntryKind::Ramp;
    }
    re.rampAngle = info.find("ramp_angle")
                       ? strategies::numberOrPreset(reader, "ramp_angle", &preset)
                       : preset.rampAngle;
    re.minRampLength = tool.mill.diameter / 2.0;
    re.feedHeight = hv.feed.value_or(hv.retract);
    re.materialTop = entryTop;
    return re;
}

/// Collision detection (DL-0114) on a finished milling toolpath `tp` (in the operation's frame,
/// `setup` that frame's setup, `owner` the setup itself): the fixtures and workholding
/// (DL-0034, DL-0035) against the tool, its shank and its holder at the setup's fixture
/// clearance, and the part against the shank and holder at the operation's holder clearance.
/// Avoid / trim keeps a 3-axis toolpath clear (strategies::avoidObstacles, without a warning;
/// refused when nothing is left to cut, #402, #403) and
/// keeps the places on a multi-axis or wrapped one, which cannot go around them
/// (Toolpath::fixtureHits, DL-0106). Fail refuses the toolpath at any place, naming it.
void checkCollisions(const Document& doc, const Setup& owner, const Setup& setup,
                     const Operation& op, const tooling::Tool& tool,
                     const tooling::CuttingPreset& preset, const OperationHeightValues& hv,
                     double entryTop, const strategies::Context& ctx, bool onLathe,
                     strategies::CollisionMode mode, toolpath::Toolpath& tp, CancelToken& cancel) {
    const Project& project = doc.project();
    if (tp.moves.empty()) {
        return;
    }
    const tooling::Holder* holder =
        tool.holderId ? project.tools.findHolder(*tool.holderId) : nullptr;
    const bool fixtures = keepsClearOfChuck(doc, owner);
    const strategies::ParamReader params(*strategies::findStrategy(op.type), op.parameters);
    const double holderClearance = params.number(strategies::kHolderClearanceKey);
    // The neck, and a shank no wider than the cutting part, must not rub the part.
    const bool checkShank = params.flag(strategies::kCheckShankKey);
    const Transform3 frame = operationFrame(op);
    // Compensated along the wall, the tool centre is a radius off the path.
    const double offset = tp.followsWall() ? tool.mill.diameter / 2.0 : 0.0;
    const bool flagged = toolpath::isMultiAxis(tp) || isWrapped(op.type);
    const sim::ToolShape shape = sim::ToolShape::fromTool(tool, holder);

    // The part, where anything above the cutting part can reach it: a shank wider than the
    // cutting part, or the holder, and with Shank / neck the rest of the shank and the neck; on
    // a 3-axis toolpath, only if it comes down low enough for that to reach the part's top.
    const ModelEntry* model = setup.modelId ? project.findModel(*setup.modelId) : nullptr;
    const double above = aboveCutter(shape, holderClearance, checkShank);
    if (model && std::isinf(above)) {
        model = nullptr;
    } else if (model && !flagged) {
        const geom3d::Aabb3 local = requireModel(doc, model->id).info().bounds;
        const Transform3 toFrame = modelToWcs(*model, setup);
        double top = -std::numeric_limits<double>::infinity();
        for (int i = 0; i < 8; ++i) {
            const Vec3 corner((i & 1) ? local.max.x() : local.min.x(),
                              (i & 2) ? local.max.y() : local.min.y(),
                              (i & 4) ? local.max.z() : local.min.z());
            top = std::max(top, (toFrame * corner).z());
        }
        if (toolpath::computeStats(tp).bounds.min.z() + above - offset > top) {
            model = nullptr;
        }
    }
    if (!fixtures && !model) {
        return;
    }

    if (flagged || mode == strategies::CollisionMode::Fail) {
        // The tool is checked at every pose, tilted as the rotary axes turn the work and what
        // holds it (a chuck on a 4th axis, DL-0100).
        std::vector<std::size_t> firstOf;
        const toolpath::Toolpath expanded = toolpath::expandCycles(tp, {}, &firstOf);
        std::vector<toolpath::FixtureHit> hits;
        const auto check = [&](const std::vector<sim::FixtureBody>& bodies, double clearance,
                               bool part) {
            sim::FixtureCheckOptions options;
            options.clearance = clearance + offset;
            options.cutter = !part;
            options.narrowShank = part && checkShank;
            options.narrowClearance = strategies::kShankTouch + offset;
            for (const sim::FixtureCollision& c :
                 sim::checkFixtures(expanded, bodies, shape, options, &cancel)) {
                toolpath::FixtureHit h;
                h.firstMove = toolpath::moveBeforeExpansion(firstOf, c.firstMove);
                h.lastMove =
                    std::max(h.firstMove, toolpath::moveBeforeExpansion(firstOf, c.lastMove));
                h.toolPart = c.toolPart;
                h.body = c.body;
                h.distance = std::max(0.0, c.distance - offset);
                h.clearance = c.clearance - offset;
                h.contact = c.contact || (offset > 0.0 && h.distance <= 0.0);
                h.part = part;
                h.position = c.position;
                const toolpath::Move& m =
                    expanded.moves.at(std::min(c.firstMove, expanded.moves.size() - 1));
                h.tip = m.end;
                if (flagged) {
                    // The rotary axis's angle there, as the setup's WCS reads it: a 4th axis
                    // turns the work about WCS X to bring the tool axis up (as
                    // machine::indexAngles does), a lathe's C turns it about the spindle to
                    // where the tool is.
                    const Vec3 axis = (frame.linear() * m.axis).normalized();
                    const Vec3 at = frame * m.end;
                    const auto degrees = [](double a) {
                        const double d = std::fmod(radToDeg(a) + 360.0, 360.0);
                        return d >= 359.9995 ? 0.0 : d;
                    };
                    if (onLathe) {
                        h.rotary = "C";
                        h.angle = degrees(std::atan2(at.y(), at.x()));
                    } else if (std::abs(axis.x()) < 1e-6) {
                        h.rotary = "A";
                        h.angle = degrees(std::atan2(axis.y(), axis.z()));
                    }
                }
                hits.push_back(std::move(h));
            }
        };
        if (fixtures) {
            std::vector<sim::FixtureBody> bodies = keepClearBodiesInWcs(doc, owner);
            if (!frame.isApprox(Transform3::Identity(), 1e-12)) {
                for (sim::FixtureBody& body : bodies) {
                    body.mesh.transform(frame.inverse());
                }
            }
            check(bodies, setup.fixtureClearance, false);
        }
        if (model) {
            check({{model->name, partMeshInWcs(doc, setup, 0.005)}}, holderClearance, true);
        }
        if (mode == strategies::CollisionMode::Fail && !hits.empty()) {
            // Said in the setup's WCS.
            for (toolpath::FixtureHit& h : hits) {
                h.position = frame * h.position;
                h.tip = frame * h.tip;
            }
            throw userError(collisionFailure(hits, firstOf));
        }
        if (flagged) {
            // They cannot go around: the toolpath keeps the places (DL-0106), the operation
            // shows them and posting refuses a contact.
            tp.fixtureHits = std::move(hits);
        }
        return;
    }

    // 3-axis, Avoid / trim: kept clear of the fixtures, then the shank and holder of the part.
    // A trimmed cut is entered again as the operation enters material (#174). (The level-based
    // strategies planned around them already: nothing is left to trim on them.)
    strategies::AvoidanceParams ap;
    ap.retract = hv.retract;
    ap.plungeFeed = ctx.feeds.plunge;
    ap.rampFeed = ctx.feeds.ramp;
    ap.reEntry = reEntryOf(op, tool, preset, hv, entryTop);
    ap.chordTolerance = ctx.chordTolerance;
    // Refused when nothing is left to cut (#402, #403, ADR-0013): what is trimmed, holes
    // included, is not said, but an operation that does nothing must not pass.
    const bool cuts = strategies::cutsMaterial(tp);
    if (fixtures) {
        // Placed on the setup, moved into the operation's frame.
        const strategies::ObstacleField field(fixtureMeshInWcs(doc, owner, frame), tool, holder,
                                              setup.fixtureClearance + offset);
        const strategies::AvoidanceResult r = strategies::avoidObstacles(tp, field, ap, cancel);
        if (const std::string why = strategies::trimRefusal(
                r, cuts && !strategies::cutsMaterial(tp), "the workholding");
            !why.empty()) {
            throw userError(why);
        }
    }
    if (model) {
        const strategies::ObstacleField field(
            partMeshInWcs(doc, setup, 0.005), tool, holder, holderClearance + offset,
            checkShank ? strategies::ToolReach::AboveFlutes : strategies::ToolReach::AboveCutter,
            strategies::kShankTouch + offset);
        const strategies::AvoidanceResult r = strategies::avoidObstacles(tp, field, ap, cancel);
        if (const std::string why =
                strategies::trimRefusal(r, cuts && !strategies::cutsMaterial(tp), "the part");
            !why.empty()) {
            throw userError(why);
        }
    }
}

/// The strategy of a turning operation, whose spindle turns up to its Spindle limit or at its
/// Spindle speed (#266), or null.
const strategies::StrategyInfo* spindleLimited(const Operation& op) {
    if (op.type.rfind("turn_", 0) != 0) {
        return nullptr;
    }
    const strategies::StrategyInfo* info = strategies::findStrategy(op.type);
    return info && info->find("spindle_rpm") ? info : nullptr;
}

/// Whether the part of `setup` turns in the sub-spindle of `machine`.
bool turnsInSubSpindle(const machine::Machine& machine, const Setup& setup) {
    return onSubSpindle(setup) && machine.lathe && machine.lathe->subSpindle;
}

/// The highest speed (rpm) of the spindle of `machine` that turns the part of `setup`; 0 when
/// the machine states none.
double highestSpindleRpm(const machine::Machine& machine, const Setup& setup) {
    return (turnsInSubSpindle(machine, setup) ? machine.lathe->subSpindle->maxSpindle
                                              : machine.maxSpindle) *
           60.0;
}

/// A turning operation's Spindle limit (constant surface speed) or Spindle speed (constant
/// rpm) above the highest speed of the spindle that turns the part (#266): refused, naming
/// both, never lowered to the machine's (ADR-0004). A machine that states no highest speed
/// limits nothing.
void checkSpindleLimit(const machine::Machine& machine, const Setup& setup, const Operation& op) {
    const strategies::StrategyInfo* info = spindleLimited(op);
    if (!info) {
        return;
    }
    const bool css = strategies::constantSurfaceSpeed(op.type, op.parameters);
    const bool sub = turnsInSubSpindle(machine, setup);
    const double highest = highestSpindleRpm(machine, setup);
    const int rpm =
        strategies::ParamReader(*info, op.parameters).integer(css ? "max_rpm" : "spindle_rpm");
    // At the limit within a relative 1e-6, as the machine checks speeds (#267).
    if (highest <= 0.0 || rpm <= highest * (1.0 + 1e-6)) {
        return;
    }
    const char* field = css ? "Spindle limit" : "Spindle speed";
    throw userError(fmt::format(
        "operation '{}' has a {} of {} rpm, but the {} of machine '{}' turns at most {:.0f} rpm: "
        "lower the {} on the operation's Cutting tab, or raise the machine's {} in the machine "
        "library",
        op.name, field, rpm, sub ? "sub-spindle" : "spindle", machine.name, highest, field,
        sub ? "Sub-spindle highest speed" : "Spindle max"));
}

/// An NC insert's toolpath (DL-0122): no tool and no motion; a dwell's time as a Dwell move, so
/// time estimates and the simulation's timeline count it. Throws the insert's problems
/// (resolveInsert), so the tree shows them as it shows an operation's.
toolpath::Toolpath insertToolpath(const Project& project, const Operation& op) {
    const ResolvedInsert insert = resolveInsert(project, op);
    toolpath::Toolpath tp;
    tp.operationId = op.id;
    tp.strategy = std::string(kNcInsertType);
    tp.coolant = tooling::Coolant::Off;
    if (insert.kind == InsertKind::Dwell) {
        toolpath::Move dwell;
        dwell.kind = toolpath::MoveKind::Dwell;
        dwell.feedClass = toolpath::FeedClass::Rapid;
        dwell.dwell = insert.seconds;
        tp.moves.push_back(dwell);
    }
    return tp;
}

/// The toolpath of `op` in its own frame. `setup` is the setup as the operation sees it
/// (operationSetup); `owner` the setup itself, whose earlier operations rest machining
/// simulates.
toolpath::Toolpath generateIn(const Document& doc, const Setup& owner, const Setup& setup,
                              const Operation& op, CancelToken& cancel, ProgressSink& progress) {
    const Project& project = doc.project();
    if (op.type == "spindle_transfer") {
        return transferToolpath(doc, owner, op, cancel);
    }
    if (!op.toolId) {
        throw userError("choose a tool for this operation");
    }
    const tooling::Tool* tool = project.tools.findTool(*op.toolId);
    if (!tool) {
        throw userError("the operation's tool is not in the project's tools");
    }
    if (const auto issues = tool->validate(); !issues.empty()) {
        throw userError(fmt::format("tool T{} is invalid: {}", tool->number, issues.front()));
    }
    if (strategies::isProbingStrategy(op.type)) {
        return generateProbing(doc, setup, op, *tool, cancel, progress); // no preset (DL-0090)
    }
    // On a lathe a milling operation needs a live tool, and whether a tool is one is its own
    // setting (DL-0097): nothing turns it on behind the user's back.
    if (const machine::Machine* m = findMachineFor(project, setup);
        m && m->isLathe() && liveDrive(op, nullptr) && !tooling::isLive(*tool)) {
        throw userError(
            tooling::liveIsChosen(tool->type)
                ? fmt::format("T{} '{}' is not a live tool, and milling on a lathe needs one: tick "
                              "Live tool in the tool's settings in the tool library",
                              tool->number, tool->name)
                : fmt::format("T{} '{}' does not turn, and milling on a lathe needs a live tool: "
                              "choose a milling tool",
                              tool->number, tool->name));
    }
    if (const machine::Machine* m = findMachineFor(project, setup);
        m && m->isLathe() && liveDrive(op, tool)) {
        checkLiveOnSpindleAxis(doc, owner); // the setup's WCS, not the tool's frame (radial tools)
    }
    const tooling::CuttingPreset* preset = op.presetId ? tool->findPreset(*op.presetId) : nullptr;
    // Speeds and feeds come only from the operation's cutting preset: nothing is guessed.
    if (!preset) {
        throw userError(op.presetId
                            ? fmt::format("the operation's cutting preset is not on tool T{}; "
                                          "choose one of its presets",
                                          tool->number)
                            : fmt::format("choose a cutting preset for T{}: speeds and feeds come "
                                          "only from the tool's presets",
                                          tool->number));
    }
    // The operation may change some of the preset's values for itself.
    const tooling::CuttingPreset effectivePreset = op.presetOverrides.appliedTo(*preset);
    preset = &effectivePreset;
    if (op.type == "bar_pull") {
        // A 0 the operation set for itself, named as its own (#368).
        if (op.presetOverrides.plungeFeed && *op.presetOverrides.plungeFeed <= 0.0) {
            throw userError("the operation's own plunge feed is 0: it is the feed onto and off the "
                            "bar; set it in its speeds and feeds");
        }
        if (op.presetOverrides.pullFeed && *op.presetOverrides.pullFeed <= 0.0) {
            throw userError("the operation's own pull feed is 0: set it in its speeds and feeds");
        }
        return barPullToolpath(doc, owner, setup, op, *tool, *preset, cancel, progress);
    }
    // Turning reads the cutting speed only at constant surface speed (turningFeeds). A 0 the
    // operation set for itself is named as its own (#368).
    const bool turning = op.type.rfind("turn_", 0) == 0;
    if (preset->surfaceSpeed <= 0.0 &&
        (!turning || strategies::constantSurfaceSpeed(op.type, op.parameters))) {
        if (op.presetOverrides.surfaceSpeed) {
            throw userError("the operation's own cutting speed is 0: set it in its speeds and "
                            "feeds");
        }
        if (!turning) {
            throw userError(fmt::format("the cutting speed of the cutting preset '{}' of T{} is "
                                        "0: set it in the preset or in the operation's speeds and "
                                        "feeds",
                                        preset->name, tool->number));
        }
    }
    // Taps and threading inserts feed by the pitch; everything else needs a feed.
    const bool pitchFeed = tool->type == tooling::ToolType::Tap || op.type == "turn_thread";
    if (preset->feedPerTooth <= 0.0 && !pitchFeed) {
        if (op.presetOverrides.feedPerTooth) {
            throw userError(
                fmt::format("the operation's own feed per {} is 0: set it in its "
                            "speeds and feeds",
                            tooling::isTurningTool(tool->type) ? "revolution" : "tooth"));
        }
        throw userError(fmt::format("the cutting preset '{}' of T{} has no feed per {}",
                                    preset->name, tool->number,
                                    tooling::isTurningTool(tool->type) ? "revolution" : "tooth"));
    }

    if (!doc.stockShape(setup.id)) {
        // A stock bounding box says why it needs the stock, before the stock's own refusal.
        const strategies::StrategyInfo* info = strategies::findStrategy(op.type);
        if (info && info->geometry == strategies::GeometryUse::Containment &&
            strategies::ParamReader(*info, op.parameters).choice(strategies::kBoundaryKey) ==
                "stock_box") {
            throw userError(kNoStockForBoundary);
        }
    }
    const StockInWcs stock = stockInWcs(doc, setup);
    const OperationHeightValues hv = heightsIn(doc, setup, op);
    strategies::Heights heights;
    heights.retract = hv.retract;
    heights.clearance = hv.clearance;
    // The strategies enter each level just above the material: the operation's Entry gap
    // where it has one (#263), else feedClearance. The feed height applies where the tool comes
    // down into the operation's top (feedFromFeedHeight below); an entry clearance above it
    // starts the entry higher, already at a feed. Above the retract height (at least the top plus
    // feedClearance in the strategies, so never at the default) it is lowered, with a warning, as
    // the feed height is.
    std::vector<std::string> entryWarnings;
    if (const strategies::StrategyInfo* info = strategies::findStrategy(op.type);
        info && info->find(strategies::kEntryClearanceKey)) {
        const double wanted =
            strategies::ParamReader(*info, op.parameters).number(strategies::kEntryClearanceKey);
        const double top = hv.top.value_or(stock.top);
        const double room = std::max(hv.retract, top + heights.feedClearance) - top;
        heights.entryClearance = wanted;
        // (The wrapped strategies measure theirs radially, and lower it themselves; a bore lowers
        // it to each hole's R plane, from each hole's top.)
        if (wanted > room + 1e-9 && !isWrapped(op.type) && op.type != "bore") {
            entryWarnings.push_back(fmt::format(
                "entry gap {} is above the retract height; lowered to {}",
                lengthText(wanted, project.displayUnit), lengthText(room, project.displayUnit)));
            heights.entryClearance = room;
        }
    }
    // (With the machine's rapid rate, for the strategies that weigh a lift against a way at
    // depth on time; toolpathInputKey has it for those.)
    const Context ctx{*tool,
                      strategies::feedsFor(*tool, preset),
                      heights,
                      0.002,
                      cancel,
                      progress,
                      machineFor(project, setup).rapidRate,
                      project.displayUnit};
    double entryTop = hv.top.value_or(stock.top); // where entries come down into the material
    const bool onLathe = machineFor(project, setup).isLathe();
    const bool liveAround = onLathe && liveGoesAround(op, *tool);
    if (liveAround && !machineFor(project, setup).liveTooling) {
        throw userError(fmt::format("machine '{}' has no live tooling, which milling on a lathe "
                                    "needs: choose a machine with it in the setup",
                                    machineFor(project, setup).name));
    }
    if (onLathe && (op.type == "multiaxis_finish" || op.type == "swarf5x")) {
        throw userError("multi-axis milling needs a milling machine");
    }
    if (isWrapped(op.type) && !onLathe && !machineFor(project, setup).hasRotary()) {
        throw userError(fmt::format("machine '{}' has no rotary axis, which a wrapped {} needs: "
                                    "choose a machine with one in the setup",
                                    machineFor(project, setup).name,
                                    op.type == "rotary_pocket" ? "pocket" : "contour"));
    }

    // Under Avoid / trim the level-based strategies plan each level around the fixtures and,
    // for the shank and holder, the part (DL-0034): within the stock and the tool's reach of
    // it, and with room for the smoothing after.
    std::vector<strategies::KeepOut> keepOut;
    if (plansAroundObstacles(op.type) && !stock.outline.empty()) {
        geom2d::Aabb2 area;
        for (const geom2d::Region& piece : stock.outline) {
            area.extend(piece.bounds());
        }
        area.min -= Vec2::Constant(2.0 * tool->mill.diameter + 10.0);
        area.max += Vec2::Constant(2.0 * tool->mill.diameter + 10.0);
        double margin = 0.05 + ctx.chordTolerance;
        if (const strategies::StrategyInfo* info = strategies::findStrategy(op.type);
            info && info->find("smoothing")) {
            const strategies::ParamReader reader(*info, op.parameters);
            if (reader.flag("smoothing")) {
                margin += reader.number("smoothing_tolerance");
            }
        }
        keepOut = levelKeepOuts(doc, owner, setup, op, *tool, area, margin, cancel);
    }

    // The in-process stock before the operation, for the strategies that use it: the first half
    // of the progress, the toolpath the rest.
    ProgressRange stockRange(progress, 0.0, 0.5);
    const std::optional<RestStock> restStock = restStockFor(doc, owner, op, cancel, stockRange);
    ProgressRange cutRange(progress, restStock ? 0.5 : 0.0, 1.0);
    const Context cutCtx{ctx.tool, ctx.feeds, ctx.heights,   ctx.chordTolerance,
                         cancel,   cutRange,  ctx.rapidRate, ctx.unit};

    toolpath::Toolpath tp;
    if (op.type == "facing") {
        if (!setup.modelId || !project.findModel(*setup.modelId)) {
            throw userError("facing needs the setup's model to know the finished top height");
        }
        const ModelEntry& entry = *project.findModel(*setup.modelId);
        const cad::Model& model = requireModel(doc, entry.id);
        const geom3d::Aabb3 local = model.info().bounds;
        const Transform3 toWcs = modelToWcs(entry, setup);
        double modelTop = -std::numeric_limits<double>::infinity();
        for (int i = 0; i < 8; ++i) {
            const Vec3 corner((i & 1) ? local.max.x() : local.min.x(),
                              (i & 2) ? local.max.y() : local.min.y(),
                              (i & 4) ? local.max.z() : local.min.z());
            modelTop = std::max(modelTop, (toWcs * corner).z());
        }
        tp = strategies::facing(stock.outline, hv.top.value_or(stock.top),
                                hv.bottom.value_or(modelTop),
                                strategies::facingParams(op.parameters, *tool, preset), ctx);
    } else if (op.type == "pocket2d") {
        // Bottom on the selected geometry: each floor's own height and the offset. Any other
        // Bottom is one height the user set, for every floor (ADR-0013).
        const HeightSetting bottom = effectiveHeights(op).bottom;
        const bool own = bottom.from == HeightRef::Geometry;
        std::vector<strategies::PocketFloor> floors =
            selectedFloors(doc, setup, op, own ? bottom.offset : 0.0, ctx.chordTolerance);
        strategies::PocketParams params = strategies::pocketParams(op.parameters, *tool, preset);
        if (addRims(floors, doc, setup, op, ctx.chordTolerance)) {
            params.stockOutline = stock.outline;
            params.part = std::make_shared<const geom3d::Mesh>(pickedPartsInWcs(doc, setup, op));
        }
        if (restStock) {
            const double minThickness = restStock->minThickness;
            const sim::Stock* s = &restStock->stock;
            params.restMaterial = [s, minThickness](double z, double zAbove) {
                return sim::materialRegions(*s, z + minThickness, zAbove, minThickness);
            };
            params.restOpening = 0.6 * s->resolution();
        }
        params.keepOut = keepOut;
        const auto [low, high] =
            std::ranges::minmax_element(floors, {}, &strategies::PocketFloor::z);
        const double top = hv.top.value_or(stock.top);
        if (own) {
            tp = strategies::pocket(floors, top, params, cutCtx);
        } else {
            // One height: every opening down to it.
            strategies::PocketFloor one{
                high->z - low->z <= kSameHeight
                    ? selectedFaces(doc, setup, op, ctx.chordTolerance, true).regions
                    : strategies::pocketOpening(floors, ctx.chordTolerance),
                hv.bottom.value_or(low->z)};
            for (strategies::PocketFloor& floor : floors) {
                std::ranges::move(floor.open, std::back_inserter(one.open));
                std::ranges::move(floor.feet, std::back_inserter(one.feet));
            }
            tp = strategies::pocket({std::move(one)}, top, params, cutCtx);
        }
    } else if (op.type == "plunge_rough") {
        const cad::FaceOutline floor = selectedFaces(doc, setup, op, ctx.chordTolerance, true);
        requireFloorFacesTool(floor, op);
        tp = strategies::plungeRough(floor.regions, hv.top.value_or(stock.top),
                                     hv.bottom.value_or(floor.z),
                                     strategies::plungeParams(op.parameters, *tool, preset), ctx);
    } else if (op.type == "contour2d") {
        const auto outlines = contourOutlines(doc, setup, op, ctx.chordTolerance, false);
        // Bottom on the selected geometry: each outline's own height and the offset, as a pocket's
        // floors (#661).
        double lowest = std::numeric_limits<double>::infinity();
        for (const ContourOutline& o : outlines.closed) {
            lowest = std::min(lowest, o.outline.z);
        }
        for (const OpenOutline& o : outlines.open) {
            lowest = std::min(lowest, o.z);
        }
        const auto bottomOf = [&](double z) {
            return hasOwnBottoms(op) && z > lowest + kSameHeight
                       ? z + effectiveHeights(op).bottom.offset
                       : hv.bottom.value_or(z);
        };
        strategies::ContourParams cp = strategies::contourParams(op.parameters, *tool, preset);
        if (op.startPoint) {
            // The lead-in goes in next to the picked vertex or vertical edge.
            const ModelEntry* entry = project.findModel(op.startPoint->modelId);
            if (!entry) {
                throw userError("the start point refers to a model that is no longer there");
            }
            cp.start = (modelToWcs(*entry, setup) * op.startPoint->signature.centroid).head<2>();
        }
        // The leads keep off the whole part, not only the outline followed (DL-0151).
        if (setup.modelId && project.findModel(*setup.modelId)) {
            const auto part = std::make_shared<strategies::DropCutter>(
                partMeshInWcs(doc, setup, 0.005),
                strategies::contourPartCutter(*tool, cp.stockToLeaveXY));
            const double under = part->bounds().min.z() - 1.0;
            cp.partTip = [part, under](const Vec2& q) {
                return part->drop(q, under);
            };
        }
        // One pass per side, each from the clearance height, then each open contour.
        const strategies::ContourSide operationSide = cp.side;
        const auto& closed = outlines.closed;
        for (std::size_t k = 0; k < closed.size(); ++k) {
            cp.side = sideOf(closed[k].side, operationSide);
            cp.geometryZ = closed[k].outline.z;
            cp.walls = closed[k].walls;
            appendPass(tp,
                       strategies::contour(closed[k].outline.regions, hv.top.value_or(stock.top),
                                           bottomOf(closed[k].outline.z), cp, ctx),
                       k == 0);
        }
        const std::vector<OpenOutline> open =
            joinedOpen(outlines.open, cp.direction, ctx.chordTolerance);
        for (std::size_t k = 0; k < open.size(); ++k) {
            const OpenOutline& o = open[k];
            cp.geometryZ = o.z;
            cp.walls = o.walls;
            appendPass(tp,
                       strategies::openContour(o.contour, hv.top.value_or(stock.top), bottomOf(o.z),
                                               cp, ctx),
                       closed.empty() && k == 0);
        }
    } else if (op.type.rfind("turn_", 0) == 0) {
        if (!tooling::isTurningTool(tool->type)) {
            throw userError("turning operations need a turning insert");
        }
        checkSpindleLimit(machineFor(project, setup), owner, op);
        const LatheGeometry lg = latheGeometry(doc, setup, cancel);
        geom2d::Aabb2 sb;
        for (const auto& r : lg.stock) {
            sb.extend(r.bounds());
        }
        const Context tctx{*tool,
                           strategies::turningFeeds(op.type, op.parameters, preset,
                                                    2.0 * sb.max.y(), op.type != "turn_thread"),
                           heights,
                           ctx.chordTolerance,
                           cancel,
                           progress};
        // What the operation starts from (its Stock, DL-0133): the setup's stock with the bores of
        // earlier hole operations, or what every earlier operation left. The heights are measured
        // from either.
        strategies::TurnGeometry tg{lg.part, {}};
        tg.whole = latheStockBefore(doc, owner, lg.stock, op.id, true, cancel).profile();
        if (strategies::turnReadsStockLeft(op.type, op.parameters)) {
            tg.left = latheStockBefore(doc, owner, lg.stock, op.id, false, cancel).profile();
        }
        tg.startsFromLeft = strategies::turnWorksOnStockLeft(op.type, op.parameters);
        tg.stock = tg.startsFromLeft ? tg.left : tg.whole;
        const strategies::TurnPlacedLimits limits =
            strategies::turnLimits(op.type, op.parameters, tg);
        // The chuck (fixtures and workholding turning with the spindle, else the machine's own
        // chuck holding the work, #327, grown by the clearance):
        // outside passes stop in front of what is behind the part's front, by the insert's
        // reach behind its programmed point; any move still reaching them refuses the toolpath.
        const std::vector<sim::LatheBody> bodies =
            keepsClearOfChuck(doc, owner) ? latheKeepClear(doc, owner, setup.fixtureClearance)
                                          : std::vector<sim::LatheBody>{};
        const geom2d::Aabb2 pb = [&] {
            geom2d::Aabb2 box;
            for (const auto& r : lg.part) {
                box.extend(r.bounds());
            }
            return box;
        }();
        if (!bodies.empty()) {
            double reach = 0.0;
            for (const Vec2& q : tooling::turningShape(*tool, tooling::TurningSide::Outside)
                                     .outline.discretize(1e-2)) {
                reach = std::max(reach, -q.x());
            }
            for (const sim::LatheBody& body : bodies) {
                geom2d::Aabb2 box;
                for (const auto& r : body.area) {
                    box.extend(r.bounds());
                }
                if (box.max.x() <= pb.max.x()) {
                    tg.backStop = std::max(tg.backStop, box.max.x() + reach);
                }
            }
        }
        if (op.type == "turn_soft_jaws") {
            // The jaws, not the work: where they stand while bored, and what the bore takes off.
            const SoftJawBoring b = softJawBoring(doc, owner);
            strategies::TurnGeometry jaws{b.after, b.before};
            strategies::TurnRoughParams params =
                strategies::turnSoftJawsParams(op.parameters, preset, b.bore);
            // Down to the bore's floor, not the jaws' back.
            geom2d::Aabb2 box;
            for (const auto& r : b.before) {
                box.extend(r.bounds());
            }
            params.zRange = strategies::TurnZRange{box.max.x(), b.floor};
            tp = strategies::turnRough(jaws, params, tctx);
            tp.warnings.insert(tp.warnings.begin(),
                               fmt::format("bores the soft jaws to {:.3f} mm, {:.3f} mm deep, "
                                           "clamping {:.3f} mm: load that first",
                                           b.diameter, b.depth, b.clampDiameter));
        } else if (op.type == "turn_face") {
            strategies::TurnFaceParams params = strategies::turnFaceParams(op.parameters, preset);
            if (limits.zRange) {
                params.front = limits.zRange->front;
                params.back = limits.zRange->back;
            }
            tp = strategies::turnFace(tg, params, tctx);
        } else if (op.type == "turn_rough") {
            strategies::TurnRoughParams params = strategies::turnRoughParams(op.parameters, preset);
            params.zRange = limits.zRange;
            params.limits = limits.radii;
            tp = strategies::turnRough(tg, params, tctx);
        } else if (op.type == "turn_finish") {
            strategies::TurnFinishParams params =
                strategies::turnFinishParams(op.parameters, preset);
            params.zRange = limits.zRange;
            params.limits = limits.radii;
            tp = strategies::turnFinish(tg, params, tctx);
        } else if (op.type == "turn_groove") {
            strategies::TurnGrooveParams params =
                strategies::turnGrooveParams(op.parameters, preset);
            params.zRange = limits.zRange;
            params.limits = limits.radii;
            tp = strategies::turnGroove(tg, params, tctx);
        } else if (op.type == "turn_thread") {
            tp = strategies::turnThread(tg, strategies::turnThreadParams(op.parameters, preset),
                                        tctx);
            // The insert is wider than its tip: at the end of a pass its side can reach a
            // shoulder the tip stops short of, and pulling out drags it across that (#493).
            sim::LatheStock held(tg.part);
            std::vector<sim::Collision> hits;
            sim::simulateTurning(held, latheCutter(*tool, tp), latheMoves(tp, *tool), 0,
                                 std::numeric_limits<std::size_t>::max(), &cancel, &hits);
            std::erase_if(hits, [&](const sim::Collision& c) {
                return c.lastMove + 1 < tp.moves.size() && tp.moves[c.lastMove + 1].pitch > 0.0;
            }); // a run-up through material warns on its own
            const auto deepest =
                std::ranges::max_element(hits, {}, [](const sim::Collision& c) { return c.depth; });
            if (deepest != hits.end() && deepest->depth > 1e-3) {
                tp.warnings.push_back(fmt::format(
                    "the insert's side runs {:.3f} mm into the part near Z{:.3f} as it leaves the "
                    "thread: end the thread further from the shoulder, or use a narrower insert",
                    deepest->depth, deepest->position.z()));
            }
        } else if (op.type == "turn_partoff") {
            tp = strategies::turnPartOff(tg, strategies::turnPartOffParams(op.parameters, preset),
                                         tctx);
        } else {
            throw userError(fmt::format("unknown operation type '{}'", op.type));
        }
        tp.warnings.insert(tp.warnings.begin(), lg.warnings.begin(), lg.warnings.end());
        // In the control, the compensation goes by the tip orientation on its offset page.
        if (tp.compensation != toolpath::Compensation::None &&
            tool->insert.orientation != tp.tipQuadrant) {
            throw userError(fmt::format(
                "nose compensation in the control needs tip orientation {} for this cut, and T{} "
                "has {}: set it in the tool, and on the machine's offset page",
                tp.tipQuadrant, tool->number, tool->insert.orientation));
        }
        if (const tooling::Holder* holder =
                tool->holderId ? project.tools.findHolder(*tool->holderId) : nullptr;
            holder && holder->iso) {
            if (holder->iso->boringBar !=
                (tooling::turningSideOf(tp.tipQuadrant) == tooling::TurningSide::Inside)) {
                throw userError(fmt::format(
                    "T{} sits in {}, {}: use another holder, or set the operation's Side",
                    tool->number, holder->name,
                    holder->iso->boringBar ? "a boring bar, which cuts inside"
                                           : "a shank holder, which cuts outside"));
            }
        }
        if (const tooling::Holder* holder =
                tool->holderId ? project.tools.findHolder(*tool->holderId) : nullptr;
            holder && holder->stick &&
            holder->stick->bar !=
                (tooling::turningSideOf(tp.tipQuadrant) == tooling::TurningSide::Inside)) {
            throw userError(fmt::format(
                "T{} sits in {}, {}: use another holder, or set the operation's Side", tool->number,
                holder->name,
                holder->stick->bar ? "a bar, which cuts inside" : "a shank, which cuts outside"));
        }
        // The hand says which way a tool cuts (DL-0050): passes the other way drag its back edge
        // through the work.
        if (tool->type == tooling::ToolType::TurningInsert) {
            const bool away = tooling::turningAwayFromChuck(tp.tipQuadrant);
            const tooling::Holder* fitted =
                tool->holderId ? project.tools.findHolder(*tool->holderId) : nullptr;
            const std::string hand =
                fitted && fitted->iso ? std::string(1, fitted->iso->hand) : tool->insert.hand;
            if (hand == "L" && !away) {
                throw userError(fmt::format(
                    "T{} is left-hand, which cuts away from the chuck: set the operation's "
                    "Direction, or use a right-hand or neutral tool",
                    tool->number));
            }
            if (hand == "R" && away) {
                throw userError(fmt::format(
                    "T{} is right-hand, which cuts towards the chuck: set the operation's "
                    "Direction, or use a left-hand or neutral tool",
                    tool->number));
            }
        }
        if (!bodies.empty() && op.type != "turn_soft_jaws") { // that one cuts the jaws
            const geom2d::Polyline cutter = latheCutter(*tool, tp);
            const auto hits = sim::checkTurningFixtures(tp, cutter, bodies, 200, &cancel);
            if (!hits.empty()) {
                const bool touches = !sim::checkTurningFixtures(
                                          tp, cutter, latheKeepClear(doc, owner, 0.0), 1, &cancel)
                                          .empty();
                throw latheFixtureError(
                    fmt::format("T{}'s insert", tool->number), hits, touches, setup,
                    project.displayUnit,
                    {"keep the operation clear of {them} (its back limit or geometry)",
                     "grip the bar shorter"});
            }
        }
        if (tool->solid) {
            // A solid bar's own limits (DL-0046): nothing is scaled down to fit them.
            if (tooling::turningSideOf(tp.tipQuadrant) != tooling::TurningSide::Inside) {
                throw userError(fmt::format("T{} is a solid boring bar, which cuts inside: set "
                                            "the operation's Side to Inside",
                                            tool->number));
            }
            if (op.type == "turn_rough" && tool->solid->maxDepth > 0.0) {
                const double depth = strategies::turnRoughParams(op.parameters, preset).depthOfCut;
                if (depth > tool->solid->maxDepth + 1e-9) {
                    throw userError(fmt::format(
                        "the depth of cut {:.3f} mm is more than T{}'s maximum {:.3f} mm: lower it "
                        "in the cutting preset or the operation's speeds and feeds",
                        depth, tool->number, tool->solid->maxDepth));
                }
            }
            const double reach = tool->solid->maxOverhang > 0.0 ? tool->solid->maxOverhang
                                                                : tool->solid->overallLength;
            double deepest = sb.max.x();
            for (const toolpath::Move& m : tp.moves) {
                deepest = std::min(deepest, m.end.z());
            }
            if (sb.max.x() - deepest > reach + 1e-9) {
                throw userError(fmt::format(
                    "T{} would reach {:.3f} mm in from the stock's front, more than its {:.3f} mm "
                    "overhang: use a longer bar, or machine from both sides",
                    tool->number, sb.max.x() - deepest, reach));
            }
        }
        // The holder beyond the insert keeps clear of the chuck and the part (DL-0045).
        const tooling::Holder* bodyHolder =
            tool->holderId ? project.tools.findHolder(*tool->holderId) : nullptr;
        const auto bodySide = tooling::turningSideOf(tp.tipQuadrant);
        std::vector<sim::LatheBody> keepClear = bodies;
        keepClear.push_back({"the part", lg.part});
        for (const geom2d::Polyline& piece : tooling::turningBody(
                 *tool, bodyHolder, bodySide, tooling::turningAwayFromChuck(tp.tipQuadrant))) {
            const auto hits = sim::checkTurningFixtures(tp, piece, keepClear, 1, &cancel, true);
            if (!hits.empty()) {
                const sim::FixtureCollision& hit = hits.front();
                throw userError(fmt::format(
                    "the holder of T{} ({}) reaches '{}' at Z{:.3f} X{:.3f} (diameter): use a "
                    "smaller holder or bar, or keep the operation clear of it",
                    tool->number, bodyHolder ? bodyHolder->name : tool->name, hit.body,
                    hit.position.z(), 2.0 * hit.position.x()));
            }
        }
    } else if (op.type == "zlevel_rough" || op.type == "parallel3d" || op.type == "waterline3d" ||
               op.type == "contour3d" || op.type == "flat3d" || op.type == "pencil3d" ||
               op.type == "steep_shallow3d") {
        const geom3d::Mesh part = partMeshInWcs(doc, setup, 0.005);
        const geom3d::Aabb3 pb = part.bounds();
        const strategies::StrategyInfo& info = *strategies::findStrategy(op.type);
        const strategies::ParamReader reader(info, op.parameters);
        const bool rest = restStock.has_value();
        const double r = tool->mill.diameter / 2.0;
        const geom2d::ClipOptions clip{ctx.chordTolerance};
        const bool flatBottom = op.type == "zlevel_rough" || op.type == "flat3d";
        const MachiningBoundary limit = machiningBoundary(
            doc, setup, op, reader, part, r,
            reader.flag(strategies::kBoundaryContactKey) ? strategies::Cutter(*tool).flatRadius()
                                                         : 0.0,
            flatBottom, ctx.chordTolerance);
        const geom2d::Regions contacts = limit.contacts.value_or(geom2d::Regions{});
        const bool onFaces = !limit.surface.mesh.isEmpty();
        // Rest: where the in-process stock stands above the part, reached by the tool.
        const auto remaining = [&](double reach) {
            const double minThickness = restStock->minThickness;
            const sim::Comparison cmp = sim::compareToPart(restStock->stock, part, {minThickness});
            return geom2d::offset(sim::excessRegions(restStock->stock, cmp, minThickness), reach,
                                  clip);
        };
        // (Selected faces whose plan view is empty, walls say, leave each finishing strategy to
        // its own way, as before boundaries: waterline finishing then goes everywhere. Not with
        // Use contact point: no contact is inside an empty region.)
        if (limit.centres && limit.centres->empty() &&
            (limit.kind != "faces" || op.type == "zlevel_rough" || limit.contact)) {
            tp = strategies::beginToolpath(cutCtx, op.type, pb.center().head<2>());
            tp.warnings.push_back(emptyBoundaryWarning(limit, false));
        } else if (op.type == "zlevel_rough") {
            strategies::ZLevelRoughParams zp =
                strategies::zLevelRoughParams(op.parameters, *tool, preset);
            if (restStock) {
                const double minThickness = restStock->minThickness;
                const sim::Stock* st = &restStock->stock;
                zp.material = [st, minThickness](double z, double zAbove) {
                    return sim::materialRegions(*st, z + minThickness, zAbove, minThickness);
                };
                // Within the stock's resolution plus the clearing's largest wall inset (a
                // cell and a half, 0.225 mm) of the allowance the stock is the earlier tool's
                // allowance, not rest: traced, it had the small tool run every wall again.
                zp.materialSlack = st->grid(2).spacing() + 0.225;
            }
            if (limit.centres) {
                zp.boundary = *limit.centres;
            }
            zp.keepOut = keepOut;
            const double bottom = hv.bottom.value_or(std::max(stock.bottom, pb.min.z()));
            try {
                tp = strategies::zLevelRough(part, stock.outline, hv.top.value_or(stock.top),
                                             bottom, zp, cutCtx);
            } catch (const strategies::ZeroLinkFeed&) {
                // Its first link at depth, the rest not computed (#412): as the check below says.
                throw zeroFeedError("links from one cut to the next at depth", "link feed",
                                    preset->name, tool->number,
                                    op.presetOverrides.linkFeed.has_value());
            }
        } else if (op.type == "parallel3d") {
            strategies::ParallelParams pp =
                strategies::parallelParams(op.parameters, *tool, preset);
            if (restStock) {
                // 3D rest: only where the in-process stock stands above the part.
                pp.boundary = remaining(r + std::max(0.1, 0.25 * r));
            }
            if (limit.centres) {
                pp.boundary =
                    rest ? geom2d::intersect(pp.boundary, *limit.centres, clip) : *limit.centres;
                pp.machiningBoundary = *limit.centres;
                pp.contactBoundary = contacts;
            }
            if ((rest || limit.centres) && pp.boundary.empty()) {
                tp = strategies::beginToolpath(cutCtx, "parallel3d", pb.center().head<2>());
                tp.warnings.push_back(emptyBoundaryWarning(limit, rest));
            } else {
                entryTop = pb.max.z();
                pp.endAtWalls = true;
                if (strategies::endsPassesAtWalls(*tool)) {
                    pp.lowest = lowestTip(doc, owner, setup, op, *tool);
                }
                tp = strategies::parallelFinish(part, pb.min.z(), pp, cutCtx);
                if (pp.lowest && !strategies::cutsMaterial(tp)) {
                    // All of it is in the way: left to Avoid / trim, which refuses and names what.
                    pp.lowest = nullptr;
                    tp = strategies::parallelFinish(part, pb.min.z(), pp, cutCtx);
                }
            }
        } else if (op.type == "flat3d") {
            strategies::FlatFinishParams fp =
                strategies::flatFinishParams(op.parameters, *tool, preset);
            fp.stockOutline = stock.outline;
            if (onFaces) {
                fp.only = limit.surface.plan;
            }
            if (limit.centres) {
                fp.boundary = *limit.centres;
            }
            if (restStock) {
                // Rest: where the in-process stock stands above a flat (plus its allowance) by
                // more than the thinnest rest kept.
                const double minThickness = restStock->minThickness;
                const sim::Stock* st = &restStock->stock;
                fp.restMaterial = [st, minThickness](double z) {
                    return sim::materialRegions(*st, z, std::numeric_limits<double>::infinity(),
                                                minThickness);
                };
                fp.restTop = [st, minThickness](const Vec2& centre, double radius, double z) {
                    return sim::materialTop(*st, centre, radius, z, minThickness);
                };
                fp.restOpening = 0.6 * st->resolution();
            }
            fp.keepOut = keepOut;
            tp = strategies::flatFinish(part, hv.top.value_or(pb.max.z()),
                                        hv.bottom.value_or(pb.min.z()), fp, cutCtx);
        } else if (op.type == "pencil3d" || op.type == "steep_shallow3d") {
            // Contained to the machining boundary (steep and shallow by default over the
            // selected faces' heights only) and, with rest machining, to where the in-process
            // stock stands above the part.
            double top = pb.max.z();
            double bottom = pb.min.z();
            std::optional<geom2d::Regions> boundary = limit.centres;
            if (onFaces) {
                top = limit.surface.mesh.bounds().max.z();
                bottom = limit.surface.mesh.bounds().min.z();
            }
            if (restStock) {
                const geom2d::Regions rest3d = remaining(r + std::max(0.1, 0.25 * r));
                boundary = boundary ? geom2d::intersect(*boundary, rest3d, clip) : rest3d;
            }
            entryTop = pb.max.z();
            if (boundary && boundary->empty()) {
                tp = strategies::beginToolpath(cutCtx, op.type, pb.center().head<2>());
                tp.warnings.push_back(emptyBoundaryWarning(limit, rest));
            } else if (op.type == "pencil3d") {
                strategies::PencilParams pp =
                    strategies::pencilParams(op.parameters, *tool, preset);
                if (boundary) {
                    pp.boundary = *boundary;
                }
                if (limit.centres) {
                    pp.machiningBoundary = *limit.centres;
                    pp.contactBoundary = contacts;
                }
                tp = strategies::pencilFinish(part, pp, cutCtx);
            } else {
                strategies::SteepShallowParams sp =
                    strategies::steepShallowParams(op.parameters, *tool, preset);
                sp.topZ = hv.top.value_or(top);
                sp.bottomZ = hv.bottom.value_or(bottom);
                if (boundary) {
                    sp.boundary = *boundary;
                }
                if (limit.centres) {
                    sp.machiningBoundary = *limit.centres;
                    sp.contactBoundary = contacts;
                }
                tp = strategies::steepShallowFinish(part, sp, cutCtx);
            }
        } else if (op.type == "contour3d") {
            strategies::ContourFinishParams cp = strategies::contourFinishParams(op.parameters);
            double top = pb.max.z();
            double bottom = pb.min.z();
            std::optional<geom2d::Regions> boundary = limit.centres;
            if (onFaces) {
                // Contained to the selected faces, and by default over their heights only.
                top = limit.surface.mesh.bounds().max.z();
                bottom = limit.surface.mesh.bounds().min.z();
            }
            if (restStock) {
                // Rest: only where the in-process stock stands above the part.
                const geom2d::Regions rest3d = remaining(r + std::max(0.1, 0.25 * r));
                boundary = boundary ? geom2d::intersect(*boundary, rest3d, clip) : rest3d;
            }
            cp.topZ = hv.top.value_or(top);
            cp.bottomZ = hv.bottom.value_or(bottom);
            if (boundary && boundary->empty()) {
                tp = strategies::beginToolpath(cutCtx, "contour3d", pb.center().head<2>());
                tp.warnings.push_back(emptyBoundaryWarning(limit, rest));
            } else {
                if (boundary) {
                    cp.boundary = *boundary;
                }
                if (limit.centres) {
                    cp.machiningBoundary = *limit.centres;
                    cp.contactBoundary = contacts;
                }
                tp = strategies::contourFinish(part, cp, cutCtx);
            }
        } else {
            strategies::WaterlineParams wp = strategies::waterlineParams(op.parameters, preset);
            wp.topZ = hv.top.value_or(pb.max.z());
            wp.bottomZ = hv.bottom.value_or(pb.min.z());
            if (limit.centres) {
                wp.boundary = *limit.centres;
                wp.machiningBoundary = *limit.centres;
                wp.contactBoundary = contacts;
            }
            if (onFaces) {
                wp.topZ = hv.top.value_or(limit.surface.mesh.bounds().max.z());
                wp.bottomZ = hv.bottom.value_or(limit.surface.mesh.bounds().min.z());
            }
            tp = strategies::waterline(part, wp, cutCtx);
        }
    } else if (op.type == "chamfer2d") {
        // One pass per height (highest first) and side, in one toolpath, each edge around where
        // collision detection keeps the tool out (#232).
        const auto outlines = contourOutlines(doc, setup, op, ctx.chordTolerance, true);
        strategies::ChamferParams cp = strategies::chamferParams(op.parameters);
        cp.keepOut = keepOut;
        const strategies::ContourSide operationSide = cp.side;
        const auto& closed = outlines.closed;
        // Open contours each at its own height, highest first, after the closed outlines.
        std::vector<OpenOutline> open = outlines.open;
        std::stable_sort(open.begin(), open.end(),
                         [](const OpenOutline& a, const OpenOutline& b) { return a.z > b.z; });
        // Every edge's way down is fed below the feed height, as a trace's (stock may still
        // stand above an edge): the lowest edge's entry sets where that applies (#232).
        entryTop = std::numeric_limits<double>::infinity();
        for (const ContourOutline& c : closed) {
            entryTop = std::min(entryTop, c.outline.z);
        }
        for (const OpenOutline& o : open) {
            entryTop = std::min(entryTop, o.z);
        }
        for (std::size_t k = 0; k < closed.size(); ++k) {
            cp.side = sideOf(closed[k].side, operationSide);
            appendPass(tp,
                       strategies::chamfer(closed[k].outline.regions, closed[k].outline.z, cp, ctx),
                       k == 0);
        }
        for (std::size_t k = 0; k < open.size(); ++k) {
            appendPass(tp, strategies::chamferOpen(open[k].contour, open[k].z, cp, ctx),
                       closed.empty() && k == 0);
        }
    } else if (op.type == "trace2d") {
        const auto chains = traceChains(doc, setup, op, ctx.chordTolerance);
        strategies::TraceParams tp2 = strategies::traceParams(op.parameters, preset);
        if (op.startPoint) {
            const ModelEntry* entry = project.findModel(op.startPoint->modelId);
            if (!entry) {
                throw userError("the start point refers to a model that is no longer there");
            }
            tp2.start = (modelToWcs(*entry, setup) * op.startPoint->signature.centroid).head<2>();
        }
        // Every chain's way down to its first level is fed below the feed height: stock may
        // still stand above the edges (the lowest chain's entry sets where that applies).
        entryTop = std::numeric_limits<double>::infinity();
        for (const auto& c : chains) {
            entryTop = std::min(entryTop, c.z);
        }
        if (strategies::traceFollowsSurface(op.parameters)) {
            // The depth below the part under the tool, by drop-cutter on its mesh.
            const geom3d::Mesh part = partMeshInWcs(doc, setup, 0.005);
            if (part.isEmpty()) {
                throw userError("following the surface needs the setup's model");
            }
            const strategies::DropCutter dc(part, strategies::Cutter(*tool));
            const double floor = part.bounds().min.z() - 1.0;
            tp = strategies::trace(chains, tp2, ctx,
                                   [&dc, floor](const Vec2& p) { return dc.drop(p, floor); });
            entryTop = part.bounds().min.z();
        } else {
            tp = strategies::trace(chains, tp2, ctx);
        }
    } else if (op.type == "drill" || op.type == "tap" || op.type == "threadmill" ||
               op.type == "bore") {
        // Only the holes the user picked: nothing selected is refused (#19), not every hole that
        // fits the tool. A lathe's spindle drills on its axis (nothing to pick); a live tool picks
        // its holes as a mill's does.
        strategies::ThreadMillParams threadParams;
        if (op.type == "threadmill") {
            threadParams = strategies::threadMillParams(op.parameters);
        }
        std::vector<std::string> warnings;
        std::optional<LatheHole> lathe;
        const bool live = onLathe && liveDrive(op, tool);
        std::vector<strategies::HoleTarget> holes;
        // Each hole down to the Bottom height. On a lathe the hole's top is the part's front.
        // A tap or a thread mill stops at a hole's bottom.
        const bool toHoleBottom = op.type == "tap" || op.type == "threadmill";
        const auto findHoles = [&] {
            if (lathe) {
                holes = {latheHoleTarget(*lathe, hv)};
                return;
            }
            // A live tool as a mill's: only the holes selected, none on the spindle's axis by
            // itself.
            std::vector<std::string> found;
            holes = selectedHoles(doc, setup, op, found,
                                  op.type == "threadmill" && threadParams.external);
            warnings.insert(warnings.end(), found.begin(), found.end());
            applyHoleBottom(holes, hv, toHoleBottom, warnings);
        };
        if (onLathe && !live) {
            if (op.orientation) {
                throw userError(fmt::format(
                    "the spindle drills along its own axis, and T{} is not a live tool: for a "
                    "tool orientation of its own, tick Live tool in the tool's settings in the "
                    "tool library",
                    tool->number));
            }
            lathe.emplace(doc, owner, op, *tool, cancel);
        }
        if (live) {
            const machine::Machine& onMachine = machineFor(project, setup);
            if (!onMachine.liveTooling) {
                throw userError(fmt::format(
                    "machine '{}' has no live tooling, and T{} is a live tool: untick Live tool in "
                    "the tool's settings in the tool library, or choose a machine with live "
                    "tooling in the setup",
                    onMachine.name, tool->number));
            }
        }
        // A feed height replaces the R plane above each hole.
        if (op.type == "drill") {
            strategies::DrillParams dp = strategies::drillParams(op.parameters);
            if (lathe && (dp.cycle == toolpath::CycleType::Tap ||
                          dp.cycle == toolpath::CycleType::TapPeck)) {
                throw userError("a tap cycle on a lathe needs the Tapping operation and a tap");
            }
            // Fine boring stops the tool's spindle at an angle, which a lathe's cannot do for it.
            if (onLathe && dp.cycle == toolpath::CycleType::FineBore) {
                throw userError("fine boring needs an oriented stop of the tool's spindle, which "
                                "a lathe has not: choose Boring (stop + rapid out) or Bore / ream "
                                "(feed out) on the operation's Cutting tab");
            }
            if (live && dp.cycle == toolpath::CycleType::BoreStop) {
                throw userError("Boring (stop + rapid out) stops the spindle, not a live tool: "
                                "choose Bore / ream (feed out) on the operation's Cutting tab");
            }
            if (dp.cycle == toolpath::CycleType::TapPeck) {
                requirePostCycle(project, setup,
                                 tool->mill.leftHand ? toolpath::CycleType::TapLeftPeck
                                                     : toolpath::CycleType::TapPeck);
            }
            findHoles();
            if (lathe && lathe->tipAtBottom()) {
                dp.depthMode = strategies::DepthMode::Tip;
            }
            dp.rPlaneZ = hv.feed;
            dp.retractClearance = hv.holeFeed.value_or(dp.retractClearance);
            tp = strategies::drill(holes, dp, ctx);
        } else if (op.type == "tap") {
            strategies::TapParams tpp = strategies::tapParams(op.parameters);
            if (tpp.peck) {
                requirePostCycle(project, setup,
                                 tool->mill.leftHand ? toolpath::CycleType::TapLeftPeck
                                                     : toolpath::CycleType::TapPeck);
            }
            findHoles();
            tpp.rPlaneZ = hv.feed;
            tpp.retractClearance = hv.holeFeed.value_or(tpp.retractClearance);
            tp = strategies::tap(holes, tpp, ctx);
        } else if (op.type == "threadmill") {
            findHoles();
            threadParams.rPlaneZ = hv.feed;
            threadParams.retractClearance = hv.holeFeed.value_or(threadParams.retractClearance);
            tp = strategies::threadMill(holes, threadParams, ctx);
        } else {
            strategies::BoreParams bp = strategies::boreParams(op.parameters);
            findHoles();
            bp.rPlaneZ = hv.feed;
            bp.retractClearance = hv.holeFeed.value_or(bp.retractClearance);
            tp = strategies::bore(holes, bp, ctx);
        }
        tp.warnings.insert(tp.warnings.begin(), warnings.begin(), warnings.end());
        if (lathe) {
            lathe->check(tp);
        }
        if (live && !liveAround) {
            checkLiveHoles(tp, machineFor(project, setup), op);
            tp.live = true;
            // From hole to hole C turns the part: the toolpath goes round as the tool does
            // (#388), in the WCS, where the machine's C is.
            if (!op.orientation) {
                tp = machine::followC(tp, ctx.chordTolerance);
            } else if (const Transform3 frame = operationFrame(op);
                       frame.linear().col(2).z() > 1.0 - 1e-9) {
                tp = toolpath::transformed(
                    machine::followC(toolpath::transformed(tp, frame), ctx.chordTolerance),
                    frame.inverse());
            }
            if (op.type == "tap") {
                checkTapHoles(doc, setup, op, *tool, tp, cancel);
            }
        }
    } else if (op.type == "backbore" || op.type == "backbore_interpolated" ||
               op.type == "edgebreak3d") {
        // The far side of through holes, and edges of any shape (DL-0083).
        const bool back = op.type != "edgebreak3d";
        if (onLathe) {
            throw userError(fmt::format("{} needs a milling machine",
                                        back ? "back boring" : "3D edge breaking"));
        }
        if (back) {
            strategies::BackBoreParams bp = strategies::backBoreParams(
                op.parameters, *tool, preset,
                op.type == "backbore" ? strategies::BackBoreMethod::Oriented
                                      : strategies::BackBoreMethod::Interpolated);
            std::vector<std::string> found;
            const auto holes = selectedHoles(doc, setup, op, found);
            bp.rPlaneZ = hv.feed;
            bp.retractClearance = hv.holeFeed.value_or(bp.retractClearance);
            tp = strategies::backBore(holes, bp, ctx);
            tp.warnings.insert(tp.warnings.begin(), found.begin(), found.end());
        } else {
            const strategies::ParamReader reader(*strategies::findStrategy(op.type), op.parameters);
            const BreakEdgesInput in =
                breakEdgesInput(doc, setup, op, reader.number("point_spacing"), 0.005);
            tp = strategies::edgeBreak(in.edges, in.faces,
                                       strategies::edgeBreakParams(op.parameters), ctx);
        }
    } else if (op.type == "rotary_pocket" && onLathe) {
        tp = wrappedOnLathe(doc, setup, op, stock, hv,
                            strategies::rotaryPocketParams(op.parameters, *tool, preset), ctx,
                            cancel);
    } else if (op.type == "rotary_pocket") {
        const geom3d::Mesh part = partMeshInWcs(doc, setup, 0.005);
        const geom3d::Aabb3 pb = part.bounds();
        const AxialLimitValues lim = limitsIn(doc, setup, op, pb.min.x(), pb.max.x());
        strategies::RotaryPocketParams params =
            strategies::rotaryPocketParams(op.parameters, *tool, preset);
        params.stopAtXMin = lim.lowerStops();
        params.stopAtXMax = lim.upperStops();
        tp = strategies::rotaryPocket(part, rotaryStockRadius(doc, setup, part), lim.lower(),
                                      lim.upper(), params, ctx);
    } else if (op.type == "rotary_contour") {
        tp = wrappedContour(doc, setup, op, stock, hv, onLathe,
                            strategies::rotaryContourParams(op.parameters, *tool, preset), ctx,
                            cancel);
    } else if (op.type == "multiaxis_finish") {
        const geom3d::Mesh part = partMeshInWcs(doc, setup, 0.005);
        const geom3d::Aabb3 pb = part.bounds();
        strategies::MultiAxisFinishParams params =
            strategies::multiAxisFinishParams(op.parameters, *tool, preset);
        // The ball's centre within the part's length (as without limits) and the limits: on an
        // open one, a radius inside a stop (DL-0108).
        const AxialLimitValues lim = limitsIn(doc, setup, op, pb.min.x(), pb.max.x());
        const double r = tool->mill.diameter / 2.0;
        const double lo = lim.lowerStops() ? lim.lower() + r : std::max(lim.lower(), pb.min.x());
        const double hi = lim.upperStops() ? lim.upper() - r : std::min(lim.upper(), pb.max.x());
        if (lo >= hi) {
            throw userError("the Front and Back limits leave no room for the tool");
        }
        if (lo != pb.min.x() || hi != pb.max.x()) {
            params.pattern.boundary = {
                {geom2d::Polyline::rectangle({lo, pb.min.y()}, {hi, pb.max.y()}), {}}};
        }
        tp = strategies::multiAxisFinish(part, pb.min.z(), params, ctx);
    } else if (op.type == "swarf5x") {
        const strategies::SwarfParams sp = strategies::swarfParams(op.parameters);
        const auto [walls, floor] = swarfGeometry(doc, setup, op, sp, *tool, ctx.chordTolerance);
        tp = strategies::swarf(partMeshInWcs(doc, setup, 0.005), walls, floor, sp, ctx);
    } else {
        throw userError(fmt::format("unknown operation type '{}'", op.type));
    }
    if (restStock) {
        tp.warnings.insert(tp.warnings.begin(), restStock->warnings.begin(),
                           restStock->warnings.end());
    }
    if (liveAround && isWrapped(op.type)) {
        tp.live = true;
        tp.liveAxes = toolpath::LiveAxes::Wrap;
    } else if (liveAround) {
        const strategies::ParamReader reader(*strategies::findStrategy(op.type), op.parameters);
        const bool polar = reader.choice("live_axes") == "polar";
        tp.live = true;
        tp.liveAxes = polar ? toolpath::LiveAxes::Polar : toolpath::LiveAxes::HeldC;
        tp.liveC = polar ? 0.0 : reader.number("live_c");
        checkLiveMilling(tp, machineFor(project, setup), op);
    }
    if (hv.feed && !tp.isTurning() && !isWrapped(op.type) && op.type != "multiaxis_finish" &&
        op.type != "swarf5x") {
        feedFromFeedHeight(tp, *hv.feed, entryTop, ctx.feeds.plunge);
    }
    // Smoothing (DL-0032): on, runs of short moves become arcs and lines within the tolerance;
    // off, the strategy's own arcs become short lines.
    if (const strategies::StrategyInfo* info = strategies::findStrategy(op.type);
        info && info->find("smoothing")) {
        const strategies::ParamReader reader(*info, op.parameters);
        if (reader.flag("smoothing")) {
            toolpath::fitArcs(tp, reader.number("smoothing_tolerance"));
        } else {
            toolpath::linearizeArcs(tp, ctx.chordTolerance);
        }
    }
    if (hasFixtures(setup)) {
        if (const auto pose = setupWorkholdingPose(doc, owner)) {
            tp.warnings.insert(tp.warnings.end(), pose->warnings.begin(), pose->warnings.end());
        }
    }
    // Collision detection (DL-0114): the fixtures and workholding (DL-0034, DL-0035), and the
    // part against the shank and holder. Turning and holes on a lathe's axis keep clear of the
    // chuck above, as the areas they sweep turning with the spindle.
    if (const strategies::CollisionMode collisions =
            strategies::collisionMode(op.type, op.parameters);
        collisions != strategies::CollisionMode::Disabled && !tp.isTurning() &&
        !(onLathe && isHoleOperation(op.type))) {
        checkCollisions(doc, owner, setup, op, *tool, *preset, hv, entryTop, ctx, onLathe,
                        collisions, tp, cancel);
    }
    // Feeds are output exactly as set: a feed move whose feed is zero would stop the machine
    // (or alarm), so the toolpath is refused and the value to set is named.
    for (const toolpath::Move& m : tp.moves) {
        const bool fed = m.kind == toolpath::MoveKind::Linear || m.isArc();
        const double rate = m.kind == toolpath::MoveKind::Cycle
                                ? tp.cycles.at(static_cast<std::size_t>(m.cycle)).feedRate
                                : m.feedRate;
        if ((fed || m.kind == toolpath::MoveKind::Cycle) && rate <= 0.0) {
            const bool cycle = m.kind == toolpath::MoveKind::Cycle;
            const bool plunge = m.feedClass == toolpath::FeedClass::Plunge && !cycle;
            const bool ramp = m.feedClass == toolpath::FeedClass::Ramp && !cycle;
            const bool lead = (m.feedClass == toolpath::FeedClass::LeadIn ||
                               m.feedClass == toolpath::FeedClass::LeadOut) &&
                              !cycle;
            // (3D roughing's links at depth that cut nothing run at the link feed, #331; the
            // others at the cutting feed.)
            const bool link = m.feedClass == toolpath::FeedClass::Link && !cycle &&
                              op.type == "zlevel_rough" && ctx.feeds.link <= 0.0;
            // (zLevelRough refuses a link at depth as soon as it makes one: this is the net.)
            throw zeroFeedError(plunge ? "plunges"
                                : ramp ? "ramps in"
                                : lead ? "leads on or off the cut"
                                : link ? "links from one cut to the next at depth"
                                       : "cuts",
                                plunge ? "plunge feed"
                                : ramp ? "ramp feed"
                                : lead ? "lead feed"
                                : link ? "link feed"
                                       : "feed rate",
                                preset->name, tool->number,
                                plunge ? op.presetOverrides.plungeFeed.has_value()
                                : ramp ? op.presetOverrides.rampFeed.has_value()
                                : lead ? op.presetOverrides.leadFeed.has_value()
                                : link ? op.presetOverrides.linkFeed.has_value()
                                       : op.presetOverrides.feedPerTooth.has_value());
        }
    }
    if (tp.spindleSpeed <= 0.0 && !tp.isTurning()) {
        throw userError(fmt::format("the spindle speed of T{} is 0: set the cutting preset's "
                                    "cutting speed",
                                    tool->number));
    }
    tp.warnings.insert(tp.warnings.begin(), entryWarnings.begin(), entryWarnings.end());
    tp.warnings.insert(tp.warnings.begin(), hv.warnings.begin(), hv.warnings.end());
    tp.operationId = op.id;
    return tp;
}

} // namespace

Setup operationSetup(const Setup& setup, const Operation& op) {
    if (!op.orientation) {
        return setup;
    }
    Setup local = setup;
    const Transform3 t = setup.wcs.toParent() * operationFrame(op);
    local.wcs.origin = t.translation();
    local.wcs.xAxis = t.linear().col(0);
    local.wcs.zAxis = t.linear().col(2);
    return local;
}

std::string collisionDetection(const Operation& op) {
    switch (strategies::collisionMode(op.type, op.parameters)) {
    case strategies::CollisionMode::Disabled:
        return "disabled";
    case strategies::CollisionMode::Fail:
        return "fail";
    case strategies::CollisionMode::Avoid:
        break;
    }
    return "avoid";
}

std::vector<std::string> dovetailCutterWarnings(const Project& project, const Setup& setup,
                                                const Operation& op) {
    std::vector<std::string> warnings;
    const tooling::Tool* tool = op.toolId ? project.tools.findTool(*op.toolId) : nullptr;
    if (!tool || tool->type != tooling::ToolType::Dovetail) {
        return warnings;
    }
    std::vector<Uuid> models;
    for (const ShapeRef& g : op.geometry) {
        if (std::find(models.begin(), models.end(), g.modelId) == models.end()) {
            models.push_back(g.modelId);
        }
    }
    if (models.empty() && setup.modelId) {
        models.push_back(*setup.modelId);
    }
    // The angle the cutter is named by: its edge's, from the plane across its axis.
    const double cutter = 90.0 - radToDeg(tool->mill.taperAngle);
    for (const Uuid& id : models) {
        const ModelEntry* model = project.findModel(id);
        if (!model || !model->blank) {
            continue;
        }
        const double a = radToDeg(model->blank->tenon.angleA);
        const double b = radToDeg(model->blank->tenon.angleB);
        if (std::abs(cutter - a) > 0.01 && std::abs(cutter - b) > 0.01) {
            warnings.push_back(fmt::format(
                "T{} is a {:.4g} degree dovetail cutter, and the flanks of the blank '{}' are at "
                "{:.4g} and {:.4g} degrees: it does not cut them to the fixture's angle",
                tool->number, cutter, model->name, a, b));
        }
    }
    return warnings;
}

std::optional<std::string> holderWarning(const Project& project, const Setup& setup,
                                         const Operation& op) {
    const machine::Machine* onMachine = findMachineFor(project, setup);
    if (!onMachine || !onMachine->isLathe()) {
        return std::nullopt;
    }
    return operationHolderMismatch(project, setup, op);
}

namespace {

/// A toolpath as handed out, with holderWarning added (#278). The blocks are not among the
/// toolpath's inputs (nothing generated depends on them), so the warning is said each time
/// it is handed out, never kept with it: it follows the blocks and the names as they are now.
std::shared_ptr<const toolpath::Toolpath>
withHolderWarning(const Document& doc, const Setup& setup, const Operation& op,
                  std::shared_ptr<const toolpath::Toolpath> path) {
    auto w = holderWarning(doc.project(), setup, op);
    if (!w) {
        return path;
    }
    auto copy = std::make_shared<toolpath::Toolpath>(*path);
    copy->warnings.push_back(std::move(*w));
    return copy;
}

/// The toolpath with what dovetailCutterWarnings says of its operation.
toolpath::Toolpath withCutterWarnings(const Document& doc, const Setup& setup, const Operation& op,
                                      toolpath::Toolpath tp) {
    for (std::string& w : dovetailCutterWarnings(doc.project(), setup, op)) {
        tp.warnings.push_back(std::move(w));
    }
    return tp;
}

} // namespace

namespace {

/// A stock-dependent operation in a pattern (DL-0121) is generated once, on the stock before
/// its instance 1: right only while no two instances reach into one another. Refuses, naming
/// two instances, when their cuts (feed moves, sampled) come within a tool diameter.
void checkCopiesApart(const Setup& setup, const toolpath::Toolpath& wcs,
                      const std::vector<MachiningStep>& copies) {
    const double reach = std::max(wcs.toolDiameter, 1e-3);
    std::vector<Vec3> cuts;
    for (const toolpath::PathRun& run : toolpath::sampleRuns(wcs, 0.05)) {
        if (run.feedClass == toolpath::FeedClass::Rapid ||
            run.feedClass == toolpath::FeedClass::Link) {
            continue;
        }
        for (std::size_t k = 0; k < run.points.size(); ++k) {
            // Spaced no more than half the reach apart, so that a cut between two is not missed.
            if (k > 0) {
                const Vec3 a = run.points[k - 1];
                const Vec3 b = run.points[k];
                const int n = static_cast<int>(std::ceil((b - a).norm() / (0.5 * reach)));
                for (int j = 1; j < n; ++j) {
                    cuts.push_back(a + (b - a) * (static_cast<double>(j) / n));
                }
            }
            cuts.push_back(run.points[k]);
        }
    }
    if (cuts.empty()) {
        return;
    }
    // Cells a reach wide: two points within the reach are in the same or neighbouring cells.
    using Cell = std::array<long long, 3>;
    std::map<Cell, std::vector<std::pair<std::size_t, Vec3>>> grid;
    const auto cellOf = [&](const Vec3& p) {
        return Cell{static_cast<long long>(std::floor(p.x() / reach)),
                    static_cast<long long>(std::floor(p.y() / reach)),
                    static_cast<long long>(std::floor(p.z() / reach))};
    };
    for (std::size_t c = 0; c < copies.size(); ++c) {
        for (const Vec3& q : cuts) {
            const Vec3 p = copies[c].transform * q;
            const Cell at = cellOf(p);
            for (long long dx = -1; dx <= 1; ++dx) {
                for (long long dy = -1; dy <= 1; ++dy) {
                    for (long long dz = -1; dz <= 1; ++dz) {
                        const auto it = grid.find(Cell{at[0] + dx, at[1] + dy, at[2] + dz});
                        if (it == grid.end()) {
                            continue;
                        }
                        for (const auto& [other, o] : it->second) {
                            if (other != c && (o - p).norm() < reach) {
                                const auto name = [&](std::size_t k) {
                                    const std::string l = instanceLabel(setup, copies[k]);
                                    return l.empty() ? std::string("instance 1") : l;
                                };
                                throw userError(fmt::format(
                                    "it works on the stock the operations before it leave, and "
                                    "is generated once for its pattern, but its {} and {} cut "
                                    "within a tool diameter of each other, so they do not start "
                                    "from the same stock: move it out of the pattern folder or "
                                    "space the instances further apart",
                                    name(other), name(c)));
                            }
                        }
                    }
                }
            }
        }
        for (const Vec3& q : cuts) {
            const Vec3 p = copies[c].transform * q;
            grid[cellOf(p)].emplace_back(c, p);
        }
    }
}

/// Checks the copies of an operation in pattern folders (DL-0121) against the setup's fixtures
/// and workholding and against the part, as multi-axis toolpaths are checked (DL-0106, DL-0114):
/// a copy is the same moves elsewhere and cannot be trimmed. What a copy reaches goes into the
/// toolpath's fixture hits, keyed by the copy and named by its instance; with Collision
/// detection Fail it refuses the operation. `inFrame` is the operation's toolpath in its frame.
void checkPatternCopies(const Document& doc, const Setup& setup, const Operation& op,
                        toolpath::Toolpath& inFrame, CancelToken& cancel) {
    const std::vector<MachiningStep> copies = patternCopies(doc, setup, op); // throws
    if (copies.size() < 2 || inFrame.moves.empty() || inFrame.transfer) {
        return;
    }
    const Transform3 frame = operationFrame(op);
    std::vector<std::size_t> toWcs;
    const toolpath::Toolpath wcs =
        op.orientation ? toolpath::transformed(inFrame, frame, 1e-3, &toWcs) : inFrame;
    if (dependsOnStockBefore(doc, setup, op)) {
        checkCopiesApart(setup, wcs, copies);
    }
    // A copy turned about the 4th axis (a Rotary circular pattern) repeats a feature of a part
    // that the turn lands on itself: one that does not (its middle off the axis, DL-0127) is
    // cut that far from where the feature is. Its centre of mass must land where it was.
    if (const ModelEntry* entry =
            setup.modelId ? doc.project().findModel(*setup.modelId) : nullptr) {
        const cad::Model* model = doc.model(entry->id);
        if (model && !model->isNull() && model->info().volume > 0.0) {
            const Vec3 centre = modelToWcs(*entry, setup) * model->info().centreOfMass;
            for (std::size_t c = 1; c < copies.size(); ++c) {
                const Transform3& t = copies[c].transform;
                // The turn alone: a linear pattern around the rotary one moves the copy as a
                // whole, which is not the part landing off itself.
                const bool aboutRotary = (t.linear().col(0) - Vec3::UnitX()).norm() < 1e-9 &&
                                         !t.linear().isIdentity(1e-12);
                const double off = (t.linear() * centre - centre).norm();
                if (aboutRotary && off > kOffCentreTolerance) {
                    inFrame.warnings.push_back(fmt::format("{} lands the part {:.3f} mm from the "
                                                           "first",
                                                           instanceLabel(setup, copies[c]), off));
                }
            }
        }
    }
    // A copy the pattern turns away from the setup's Z is indexed for (a circular pattern about
    // the 4th axis): refused here when the machine cannot reach it.
    if (!toolpath::isMultiAxis(inFrame) && !isWrapped(op.type)) {
        const machine::Machine& machine = machineFor(doc.project(), setup);
        for (std::size_t c = 1; c < copies.size(); ++c) {
            const bool tilts = (copies[c].transform.linear().col(2) - Vec3::UnitZ()).norm() > 1e-9;
            if (!tilts && !op.orientation) {
                continue;
            }
            if (tilts && !machine.hasRotary()) {
                throw userError(fmt::format(
                    "its pattern turns its {} away from the setup's Z axis, and the machine "
                    "'{}' has no rotary axis to index it: pattern it about the setup's Z or use a "
                    "4th-axis machine",
                    instanceLabel(setup, copies[c]), machine.name));
            }
            try {
                (void)operationIndex(setup, op, machine, copies[c].transform);
            } catch (const Error& e) {
                throw userError(
                    fmt::format("at its {}: {}", instanceLabel(setup, copies[c]), e.what()));
            }
        }
    }
    const strategies::CollisionMode mode = strategies::collisionMode(op.type, op.parameters);
    if (mode == strategies::CollisionMode::Disabled || inFrame.isTurning()) {
        return;
    }
    const Project& project = doc.project();
    const tooling::Tool* tool = op.toolId ? project.tools.findTool(*op.toolId) : nullptr;
    if (!tool) {
        return;
    }
    const tooling::Holder* holder =
        tool->holderId ? project.tools.findHolder(*tool->holderId) : nullptr;
    const strategies::ParamReader params(*strategies::findStrategy(op.type), op.parameters);
    const double holderClearance = params.number(strategies::kHolderClearanceKey);
    const bool checkShank = params.flag(strategies::kCheckShankKey);
    const double offset = inFrame.followsWall() ? tool->mill.diameter / 2.0 : 0.0;
    const sim::ToolShape shape = sim::ToolShape::fromTool(*tool, holder);
    std::vector<sim::FixtureBody> fixtures;
    if (keepsClearOfChuck(doc, setup)) {
        fixtures = keepClearBodiesInWcs(doc, setup);
    }
    std::vector<sim::FixtureBody> part;
    const ModelEntry* model = setup.modelId ? project.findModel(*setup.modelId) : nullptr;
    if (model && !std::isinf(aboveCutter(shape, holderClearance, checkShank))) {
        part.push_back({model->name, partMeshInWcs(doc, setup, 0.005)});
    }
    if (fixtures.empty() && part.empty()) {
        return;
    }
    std::vector<toolpath::FixtureHit> found;
    for (std::size_t c = 1; c < copies.size(); ++c) {
        cancel.throwIfCancelled();
        const MachiningStep& step = copies[c];
        std::vector<std::size_t> moved;
        const toolpath::Toolpath copy = toolpath::transformed(wcs, step.transform, 1e-3, &moved);
        std::vector<std::size_t> expandedOf;
        const toolpath::Toolpath expanded = toolpath::expandCycles(copy, {}, &expandedOf);
        // Back to a move of the toolpath as generated (in its frame).
        const auto original = [&](std::size_t e) {
            std::size_t m = toolpath::moveBeforeExpansion(expandedOf, e);
            m = toolpath::moveBeforeExpansion(moved, m);
            return op.orientation ? toolpath::moveBeforeExpansion(toWcs, m) : m;
        };
        const Transform3 back = (step.transform * frame).inverse();
        const auto check = [&](const std::vector<sim::FixtureBody>& bodies, double clearance,
                               bool onPart) {
            if (bodies.empty()) {
                return;
            }
            sim::FixtureCheckOptions options;
            options.clearance = clearance + offset;
            options.cutter = !onPart;
            options.narrowShank = onPart && checkShank;
            options.narrowClearance = strategies::kShankTouch + offset;
            for (const sim::FixtureCollision& col :
                 sim::checkFixtures(expanded, bodies, shape, options, &cancel)) {
                toolpath::FixtureHit h;
                h.firstMove = original(col.firstMove);
                h.lastMove = std::max(h.firstMove, original(col.lastMove));
                h.toolPart = col.toolPart;
                h.body = col.body;
                h.distance = std::max(0.0, col.distance - offset);
                h.clearance = col.clearance - offset;
                h.contact = col.contact || (offset > 0.0 && h.distance <= 0.0);
                h.part = onPart;
                const toolpath::Move& m =
                    expanded.moves.at(std::min(col.firstMove, expanded.moves.size() - 1));
                // Kept as at instance 1, in the toolpath's frame: they move with the copy.
                h.position = back * col.position;
                h.tip = back * m.end;
                const Vec3 axis = m.axis.normalized();
                if ((step.transform.linear().col(2) - Vec3::UnitZ()).norm() > 1e-9 &&
                    std::abs(axis.x()) < 1e-6) {
                    const double d =
                        std::fmod(radToDeg(std::atan2(axis.y(), axis.z())) + 360.0, 360.0);
                    h.rotary = "A";
                    h.angle = d >= 359.9995 ? 0.0 : d;
                }
                h.copy = c;
                h.instance = instanceLabel(setup, step);
                found.push_back(std::move(h));
            }
        };
        check(fixtures, setup.fixtureClearance, false);
        check(part, holderClearance, true);
    }
    if (found.empty()) {
        return;
    }
    if (mode == strategies::CollisionMode::Fail) {
        // The message names the instance.
        throw userError(fixtureHitMessages({found.front()}, project.displayUnit).front());
    }
    inFrame.fixtureHits.insert(inFrame.fixtureHits.end(), found.begin(), found.end());
}

/// Each warning once (#483): passes, levels and pattern copies each give theirs.
toolpath::Toolpath withWarningsOnce(toolpath::Toolpath tp) {
    std::vector<std::string> once;
    for (std::string& w : tp.warnings) {
        if (std::find(once.begin(), once.end(), w) == once.end()) {
            once.push_back(std::move(w));
        }
    }
    tp.warnings = std::move(once);
    return tp;
}

} // namespace

toolpath::Toolpath generateToolpathInFrame(const Document& doc, const Setup& setup,
                                           const Operation& op, CancelToken& cancel,
                                           ProgressSink& progress) {
    // A field whose formula cannot be evaluated has no value to cut with (ADR-0004, #191), and
    // a setup with one makes no output, an insert's included (DL-0126).
    checkFormulas(doc.project(), op, formulaGeometry(doc));
    if (isNcInsert(op.type)) {
        return insertToolpath(doc.project(), op);
    }
    workOutCarriedStock(doc, setup, cancel); // kept, for the vise it keeps clear of
    if (!op.orientation) {
        toolpath::Toolpath tp =
            withCutterWarnings(doc, setup, op, generateIn(doc, setup, setup, op, cancel, progress));
        checkPatternCopies(doc, setup, op, tp, cancel); // DL-0121
        return withWarningsOnce(std::move(tp));
    }
    if (op.type.rfind("turn_", 0) == 0 || op.type == "bar_pull" || op.type == "spindle_transfer") {
        throw userError("turning operations cannot have a tool orientation of their own");
    }
    try {
        (void)op.orientation->frame().normalized();
    } catch (const Error&) {
        throw userError("the operation's tool orientation is invalid: its X axis must cross "
                        "its Z axis");
    }
    if (op.type != "multiaxis_finish" && op.type != "swarf5x" && !isWrapped(op.type) &&
        !machineFor(doc.project(), setup).isLathe()) {
        // Refused here already when the machine cannot index to it (throws).
        (void)operationIndex(setup, op, machineFor(doc.project(), setup));
    }
    toolpath::Toolpath tp = withCutterWarnings(
        doc, setup, op, generateIn(doc, setup, operationSetup(setup, op), op, cancel, progress));
    checkPatternCopies(doc, setup, op, tp, cancel);
    return withWarningsOnce(std::move(tp));
}

toolpath::Toolpath toolpathInWcs(const toolpath::Toolpath& inFrame, const Operation& op) {
    if (!op.orientation) {
        return inFrame;
    }
    return toolpath::transformed(inFrame, operationFrame(op));
}

namespace {

/// `inComputer` with the start of its first pass, up to where the two run together, taken from
/// `inControl`, the control's own path.
toolpath::Toolpath startedAs(const toolpath::Toolpath& inControl, toolpath::Toolpath inComputer) {
    constexpr double kTogether = 5e-3; // the offset's and the chords' tolerances
    using toolpath::FeedClass;
    // Where the first pass starts: the end of its last lead-in move.
    const auto startOf = [](const toolpath::Toolpath& tp) {
        const auto cut = std::find_if(tp.moves.begin(), tp.moves.end(), [](const auto& m) {
            return m.kind == toolpath::MoveKind::Linear && m.feedClass == FeedClass::Cut;
        });
        return static_cast<std::size_t>(cut - tp.moves.begin());
    };
    const std::size_t a = startOf(inControl);
    const std::size_t b = startOf(inComputer);
    if (a == 0 || b == 0 || a == inControl.moves.size() || b == inComputer.moves.size()) {
        return inComputer;
    }
    const auto isCut = [](const toolpath::Move& m) {
        return m.feedClass == FeedClass::Cut;
    };
    for (std::size_t i = a - 1;
         i < inControl.moves.size() && (i == a - 1 || isCut(inControl.moves[i])); ++i) {
        const Vec3 at = inControl.moves[i].end;
        for (std::size_t k = b; k < inComputer.moves.size() && isCut(inComputer.moves[k]); ++k) {
            const Vec3 from = inComputer.moves[k - 1].end;
            const Vec3 along = inComputer.moves[k].end - from;
            const double length2 = along.squaredNorm();
            const double t =
                length2 > 0.0 ? std::clamp((at - from).dot(along) / length2, 0.0, 1.0) : 0.0;
            if ((from + t * along - at).norm() > kTogether) {
                continue;
            }
            std::vector<toolpath::Move> moves(inControl.moves.begin(),
                                              inControl.moves.begin() +
                                                  static_cast<std::ptrdiff_t>(i + 1));
            moves.insert(moves.end(), inComputer.moves.begin() + static_cast<std::ptrdiff_t>(k),
                         inComputer.moves.end());
            inComputer.moves = std::move(moves);
            return inComputer;
        }
    }
    return inComputer;
}

/// `cut`, the nose's path, with its last pass ended as `program` has the control end it at the back
/// end: the compensation is still on along the lead-out, straight across, and holds the nose off
/// it. The nose's centre so stops a radius short of where the pass is programmed to, which has the
/// tip at that very Z.
toolpath::Toolpath endedAs(const toolpath::Toolpath& program, double radius,
                           toolpath::Toolpath cut) {
    using toolpath::FeedClass;
    const auto lastCut = [](const toolpath::Toolpath& tp) {
        const auto it = std::find_if(tp.moves.rbegin(), tp.moves.rend(), [](const auto& m) {
            return m.kind == toolpath::MoveKind::Linear && m.feedClass == FeedClass::Cut;
        });
        return static_cast<std::size_t>(tp.moves.rend() - it); // the move after it
    };
    const std::size_t a = lastCut(program);
    const std::size_t b = lastCut(cut);
    if (a == 0 || b == 0 || a == program.moves.size() || b == cut.moves.size() ||
        program.moves[a].feedClass != FeedClass::LeadOut) {
        return cut;
    }
    const int q = cut.tipQuadrant;
    const double front = q == 1 || q == 4 ? -1.0 : 1.0; // from the tip to the nose's centre, in Z
    const double out = q == 1 || q == 2 ? -1.0 : 1.0;   // and across
    const double ended = cut.moves[b - 1].end.z();
    // Compensation that goes off along the lead-out leaves the tip straight under its end.
    const bool off = program.moves[a].endsCompensation;
    const double stop = off ? program.moves[a].end.z() : program.moves[a - 1].end.z();
    if (off && (front * (stop - ended) < 1e-3 ||
                (out < 0.0 && program.moves[a].end.x() < radius + 1e-6))) {
        return cut; // the two end alike, as at a limit on the way down or a blind bore's axis
    }
    // Only a pass that the computer runs on to the end of the program: to the back end, or a limit
    // on the diameter. At a Z back the two end alike.
    if (!off && (std::abs(program.moves[a].end.z() - stop) > 1e-6 ||
                 std::abs(ended + front * radius - stop) > 5e-3)) {
        return cut;
    }
    std::size_t k = b - 1;
    const auto beyond = [&](const Vec3& tip) {
        return front * (stop - tip.z()) > -1e-9;
    };
    while (k > 0 && cut.moves[k - 1].feedClass == FeedClass::Cut && beyond(cut.moves[k - 1].end)) {
        --k;
    }
    if (k == 0 || beyond(cut.moves[k - 1].end)) {
        return cut; // shorter than the radius: nothing of the pass is left
    }
    const Vec3 from = cut.moves[k - 1].end;
    const Vec3 to = cut.moves[k].end;
    cut.moves[k].end = from + (stop - from.z()) / (to.z() - from.z()) * (to - from);
    const double across = cut.moves[k].end.x();
    for (std::size_t j = b; j < cut.moves.size() && std::abs(cut.moves[j].end.z() - ended) < 1e-9;
         ++j) {
        Vec3& end = cut.moves[j].end;
        end = Vec3(out * std::max(out * end.x(), out * across), 0.0, stop);
    }
    cut.moves.erase(cut.moves.begin() + static_cast<std::ptrdiff_t>(k + 1),
                    cut.moves.begin() + static_cast<std::ptrdiff_t>(b));
    return cut;
}

} // namespace

toolpath::Toolpath latheCutPath(const Document& doc, const Setup& setup, const Operation& op,
                                const toolpath::Toolpath& path, CancelToken& cancel,
                                ProgressSink& progress) {
    if (path.compensation == toolpath::Compensation::None) {
        return path;
    }
    const strategies::ParamReader r(*strategies::findStrategy(op.type), op.parameters);
    if (op.type == "turn_finish" && r.flag("spring_pass")) {
        // Both passes go where the finish goes without it, with the same way back between them.
        Operation single = op;
        single.parameters["spring_pass"] = false;
        const toolpath::Toolpath once = generateToolpath(doc, setup, single, cancel, progress);
        toolpath::Toolpath cut = latheCutPath(doc, setup, single, once, cancel, progress);
        const std::vector<toolpath::Move> pass = cut.moves;
        const std::size_t back = once.moves.empty() ? 0 : once.moves.size() - 1;
        if (!pass.empty() && back < path.moves.size() &&
            (path.moves[back].end - path.start).norm() > 1e-9) {
            cut.moves.pop_back(); // not by the start point
        }
        const bool there =
            !cut.moves.empty() && (cut.moves.back().end - pass.front().end).norm() < 1e-9;
        cut.moves.insert(cut.moves.end(), pass.begin() + (there ? 1 : 0), pass.end());
        return cut;
    }
    Operation asCut = op;
    asCut.parameters["compensation"] = "computer";
    const auto inComputer = [&] {
        return generateToolpath(doc, setup, asCut, cancel, progress);
    };
    // A pass from a Z the user set starts as the program has it: the two may come on to an edge
    // there differently (DL-0051).
    const std::string start = r.choice("direction") == "away_from_chuck" ? "z_back" : "z_front";
    const tooling::Tool* tool = op.toolId ? doc.project().tools.findTool(*op.toolId) : nullptr;
    if (!tool) {
        return inComputer();
    }
    const double radius = tooling::turningShape(*tool).noseRadius;
    if (r.choice(start + "_from") == "part" && r.number(start + "_offset") == 0.0) {
        return endedAs(path, radius, inComputer());
    }
    toolpath::Toolpath inControl = toolpath::noseByControl(path, radius);
    try {
        return endedAs(path, radius, startedAs(inControl, inComputer()));
    } catch (const strategies::StockInFront&) {
        // The computer's path starts lower on a slope or an edge, where that is refused.
        return inControl;
    }
}

toolpath::Toolpath millCutPath(const toolpath::Toolpath& path, const tooling::Tool& tool) {
    return toolpath::compensatedByControl(path, tool.mill.diameter / 2.0);
}

toolpath::Toolpath generateToolpath(const Document& doc, const Setup& setup, const Operation& op,
                                    CancelToken& cancel, ProgressSink& progress) {
    toolpath::Toolpath tp =
        toolpathInWcs(generateToolpathInFrame(doc, setup, op, cancel, progress), op);
    if (auto w = holderWarning(doc.project(), setup, op)) {
        tp.warnings.push_back(std::move(*w));
    }
    return tp;
}

OperationHeightValues operationHeights(const Document& doc, const Setup& setup,
                                       const Operation& op) {
    return heightsIn(doc, operationSetup(setup, op), op);
}

AxialLimitValues operationLimits(const Document& doc, const Setup& setup, const Operation& op) {
    const Setup inFrame = operationSetup(setup, op);
    const Vec3 axis = limitAxis(doc.project(), inFrame).first;
    double lo = std::numeric_limits<double>::infinity();
    double hi = -lo;
    for (const Vec3& v : partMeshInWcs(doc, inFrame, 0.005).vertices) {
        lo = std::min(lo, v.dot(axis));
        hi = std::max(hi, v.dot(axis));
    }
    if (lo > hi) {
        throw userError("the setup has no part to measure the limits from");
    }
    return limitsIn(doc, inFrame, op, lo, hi);
}

namespace {

/// How far up a back-boring bar's head chamfers a hole of radius `rh` to `width` across its far
/// side: between the heights where the head's upper flank is at rh + width and at rh.
double backChamferDepth(const tooling::Tool& tool, double rh, double width) {
    const tooling::ToolProfile profile = tooling::toolProfile(tool);
    constexpr double kStep = 0.01;
    // From the head's widest point up its flank.
    double widest = 0.0;
    double rMax = 0.0;
    for (double z = 0.0; z <= profile.cuttingLength; z += kStep) {
        const double r = tooling::profileRadiusAt(profile, z);
        if (r > rMax + 1e-9) {
            rMax = r;
            widest = z;
        }
    }
    std::optional<double> outer;
    for (double z = widest; z <= profile.length; z += kStep) {
        const double r = tooling::profileRadiusAt(profile, z);
        if (!outer && r <= rh + width) {
            outer = z;
        }
        if (r <= rh) {
            return z - outer.value_or(widest);
        }
    }
    return width; // no flank: what the strategy refuses
}

} // namespace

std::vector<ChamferZone> chamferZones(const Document& doc, const Setup& setup,
                                      const Operation& op) {
    if ((op.type != "chamfer2d" && op.type != "trace2d" && op.type != "edgebreak3d" &&
         op.type != "backbore" && op.type != "backbore_interpolated" && op.type != "threadmill" &&
         op.type != "tap" && op.type != "drill") ||
        !op.toolId) {
        return {};
    }
    const tooling::Tool* tool = doc.project().tools.findTool(*op.toolId);
    if (!tool) {
        return {};
    }
    // Generated in the operation's frame (operationSetup), and so are its zones (#234).
    const Setup inFrame = operationSetup(setup, op);
    const Transform3 frame = operationFrame(op);
    const auto framed = [&](std::vector<ChamferZone> zones) {
        for (ChamferZone& z : zones) {
            z.frame = frame;
        }
        return zones;
    };
    if (op.type == "trace2d") {
        try {
            if (strategies::traceFollowsSurface(op.parameters) ||
                tooling::isTurningTool(tool->type)) {
                return {};
            }
            const strategies::ParamReader r(*strategies::findStrategy("trace2d"), op.parameters);
            const double radius = tool->mill.diameter / 2.0;
            // How far from its edges the tool reaches, either side (what the trace removes
            // elsewhere is still counted).
            double reach = radius;
            if (r.choice("side") != "on") {
                const int passes = r.integer("passes");
                reach = 2.0 * radius + std::max(0.0, r.number("offset")) +
                        (passes > 1 ? (passes - 1) * r.number("pass_spacing") : 0.0);
            }
            const double depth = r.number("depth");
            std::vector<ChamferZone> zones;
            for (const strategies::TraceChain& c : traceChains(doc, inFrame, op, 1e-3)) {
                std::vector<Vec2> pts = c.path.discretize(1e-3);
                if (c.path.isClosed() && !pts.empty()) {
                    pts.push_back(pts.front());
                }
                ChamferZone zone;
                zone.z = c.z;
                zone.depth = depth;
                zone.band = geom2d::sweep({pts}, reach, {1e-3});
                zones.push_back(std::move(zone));
            }
            return framed(std::move(zones));
        } catch (const Error&) {
            return {}; // not generated either: nothing it cut
        }
    }
    if (op.type == "edgebreak3d") {
        try {
            // Within the break's width of its edges, and the tool's reach past it.
            const strategies::ParamReader r(*strategies::findStrategy(op.type), op.parameters);
            const strategies::EdgeBreakParams ep = strategies::edgeBreakParams(op.parameters);
            ChamferZone zone;
            zone.width = ep.width + ep.gougeTolerance;
            for (const strategies::BreakEdge& e :
                 breakEdgesInput(doc, inFrame, op, r.number("point_spacing"), 0.005).edges) {
                std::vector<Vec3> line;
                for (const strategies::EdgeSample& sample : e.samples) {
                    line.push_back(sample.point);
                }
                if (e.closed && !line.empty()) {
                    line.push_back(line.front());
                }
                if (e.unusable.empty() && !line.empty()) {
                    zone.lines.push_back(std::move(line));
                }
            }
            return zone.lines.empty() ? std::vector<ChamferZone>{} : framed({zone});
        } catch (const Error&) {
            return {}; // not generated either: nothing it cut
        }
    }
    if (op.type == "threadmill") {
        try {
            // The thread of each hole or boss as threadMill cuts it (#243): the holes, their
            // Bottom height and the thread's geometry as the toolpath has them.
            const strategies::ThreadMillParams tp = strategies::threadMillParams(op.parameters);
            const double pitch = strategies::threadMillPitch(tp, *tool);
            const double r = tool->mill.diameter / 2.0;
            std::vector<std::string> warnings;
            std::vector<strategies::HoleTarget> holes =
                selectedHoles(doc, inFrame, op, warnings, tp.external);
            // The modelled holes: no zone goes past a blind hole's floor (or a boss's foot).
            const std::vector<strategies::HoleTarget> modelled = holes;
            applyHoleBottom(holes, heightsIn(doc, inFrame, op), true, warnings);
            std::vector<ChamferZone> zones;
            for (std::size_t k = 0; k < holes.size(); ++k) {
                const strategies::HoleTarget& h = holes[k];
                const strategies::ThreadMillGeometry g =
                    strategies::threadMillGeometry(tp, pitch, h.diameter, r);
                if (g.major <= 0.0 || h.depth <= 0.0) {
                    continue; // nothing threaded
                }
                // A cylinder about the axis, the thread's length down from the hole's top: out
                // to the major diameter in a hole, but no further than the thread depth from
                // the hole's modelled wall (a major diameter too large for the hole shows);
                // around a boss, from the minor diameter (the major less the thread depth) out
                // to the major.
                const double outer = !tp.external && h.diameter > 0.0
                                         ? std::min(g.major, h.diameter + 2.0 * g.threadDepth)
                                         : g.major;
                const geom2d::Regions major{
                    {geom2d::Polyline::circle(h.position, outer / 2.0), {}}};
                ChamferZone zone;
                zone.z = h.topZ;
                zone.depth = modelled[k].through ? h.depth : std::min(h.depth, modelled[k].depth);
                zone.band =
                    tp.external
                        ? geom2d::subtract(
                              major,
                              {{geom2d::Polyline::circle(h.position, g.major / 2.0 - g.threadDepth),
                                {}}})
                        : major;
                zones.push_back(std::move(zone));
            }
            return framed(std::move(zones));
        } catch (const Error&) {
            return {}; // not generated either: nothing it cut
        }
    }
    if (op.type == "tap" || op.type == "drill") {
        try {
            // A tap cuts its thread into the hole's wall: out to the tap's diameter, as deep as
            // it goes, but no deeper than a blind hole's floor.
            if (op.type == "drill") {
                const toolpath::CycleType cycle = strategies::drillParams(op.parameters).cycle;
                if (cycle != toolpath::CycleType::Tap && cycle != toolpath::CycleType::TapPeck) {
                    return {};
                }
            }
            if (machineFor(doc.project(), setup).isLathe() || tool->mill.diameter <= 0.0) {
                return {};
            }
            std::vector<std::string> warnings;
            std::vector<strategies::HoleTarget> holes = selectedHoles(doc, inFrame, op, warnings);
            const std::vector<strategies::HoleTarget> modelled = holes;
            applyHoleBottom(holes, heightsIn(doc, inFrame, op), op.type == "tap", warnings);
            std::vector<ChamferZone> zones;
            for (std::size_t k = 0; k < holes.size(); ++k) {
                const strategies::HoleTarget& h = holes[k];
                if (h.depth <= 0.0) {
                    continue;
                }
                ChamferZone zone;
                zone.z = h.topZ;
                zone.depth = modelled[k].through ? h.depth : std::min(h.depth, modelled[k].depth);
                zone.band = {{geom2d::Polyline::circle(h.position, tool->mill.diameter / 2.0), {}}};
                zones.push_back(std::move(zone));
            }
            return framed(std::move(zones));
        } catch (const Error&) {
            return {}; // not generated either: nothing it cut
        }
    }
    if (op.type == "backbore" || op.type == "backbore_interpolated") {
        try {
            const bool oriented = op.type == "backbore";
            const strategies::BackBoreParams bp =
                strategies::backBoreParams(op.parameters, *tool, nullptr,
                                           oriented ? strategies::BackBoreMethod::Oriented
                                                    : strategies::BackBoreMethod::Interpolated);
            if (bp.feature != strategies::BackFeature::Chamfer) {
                return {}; // a counterbore: modelled, all of it required
            }
            std::vector<std::string> warnings;
            std::vector<ChamferZone> zones;
            // A chamfer zone turned over (about X) at the far edge: up from it by its depth.
            const Transform3 over(Eigen::AngleAxisd(kPi, Vec3::UnitX()));
            for (const strategies::HoleTarget& h : selectedHoles(doc, inFrame, op, warnings)) {
                if (!h.through || h.depth <= 0.0 || h.diameter <= 0.0) {
                    continue; // skipped by the strategy too
                }
                const double rh = h.diameter / 2.0;
                const double depth = oriented ? backChamferDepth(*tool, rh, bp.chamferWidth)
                                              : bp.chamferWidth / std::tan(bp.chamferAngle);
                const Vec3 edge = over * Vec3(h.position.x(), h.position.y(), h.topZ - h.depth);
                ChamferZone zone;
                zone.outline = {{geom2d::Polyline::circle(edge.head<2>(), rh), {}}};
                zone.z = edge.z();
                zone.width = bp.chamferWidth;
                zone.depth = depth;
                zone.frame = frame * over;
                zones.push_back(std::move(zone));
            }
            return zones;
        } catch (const Error&) {
            return {}; // not generated either: nothing it cut
        }
    }
    try {
        const strategies::ChamferParams cp = strategies::chamferParams(op.parameters);
        const double depth = strategies::chamferGeometry(*tool, cp.width, cp.tipOffset).depth;
        std::vector<ChamferZone> zones;
        const ContourSelection selection = contourOutlines(doc, inFrame, op, 1e-3, true);
        for (const ContourOutline& o : selection.closed) {
            zones.push_back({o.outline.regions, o.outline.z, cp.width, depth});
        }
        for (const OpenOutline& o : selection.open) {
            // Open: the chamfer's width either side of its edge (DL-0109).
            ChamferZone zone{{}, o.z, cp.width, depth};
            zone.band =
                geom2d::sweep({strategies::extendedPath(o.contour, cp.direction).discretize(1e-3)},
                              cp.width, {1e-3});
            zones.push_back(std::move(zone));
        }
        return framed(std::move(zones));
    } catch (const Error&) {
        return {}; // not generated either: nothing it cut
    }
}

std::vector<int> outlineEdges(const Document& doc, const Setup& setup, const Operation& op,
                              const Uuid& modelId, int edgeIndex) {
    const ModelEntry* entry = doc.project().findModel(modelId);
    const cad::Model* model = doc.model(modelId);
    if (!entry || !model) {
        return {edgeIndex};
    }
    const Setup frame = operationSetup(setup, op);
    const Transform3 toWcs = modelToWcs(*entry, frame);
    // Without a known machine there is no rotary axis: pick as on a flat part (hover and click
    // must not throw).
    const machine::Machine* machine = findMachineFor(doc.project(), setup);
    if (isWrapped(op.type) && machine) {
        // The rotary axis, in the model's own coordinates.
        const Vec3 axis = machine->isLathe() ? Vec3::UnitZ() : Vec3::UnitX();
        const Transform3 toModel = toWcs.inverse();
        std::vector<int> loop =
            cad::edgeLoopAround(*model, edgeIndex, toModel * Vec3::Zero(), toModel.linear() * axis);
        if (!loop.empty()) {
            return loop;
        }
    }
    return cad::edgeLoopOf(*model, edgeIndex, toWcs.linear().transpose() * Vec3::UnitZ());
}

namespace {

/// A wrapped contour's runs (#274): each curve's and slot's last pass at the radius it is drawn
/// at, its tool axis radial at its start.
std::vector<ContourRun> wrappedContourRuns(const Document& doc, const Setup& setup,
                                           const Operation& op) {
    const Setup frame = operationSetup(setup, op);
    const tooling::Tool* tool = op.toolId ? doc.project().tools.findTool(*op.toolId) : nullptr;
    if (!tool || tooling::isTurningTool(tool->type) || tool->mill.diameter <= 0.0) {
        return {};
    }
    const tooling::CuttingPreset* preset = op.presetId ? tool->findPreset(*op.presetId) : nullptr;
    std::optional<tooling::CuttingPreset> effective;
    if (preset) {
        effective = op.presetOverrides.appliedTo(*preset);
    }
    const bool onLathe = machineFor(doc.project(), setup).isLathe();
    const Transform3 toFrame = onLathe ? swappedXZ() : Transform3::Identity();
    // Generation's tolerance: it decides what a selection is (a groove's walls, a slot's width).
    constexpr double tol = 0.002;
    std::vector<strategies::WrappedCurve> curves;
    std::vector<strategies::WrappedSlot> slots;
    wrappedSelection(doc, frame, op, toFrame, tol / 2.0, curves, slots);
    strategies::RotaryContourParams params =
        strategies::rotaryContourParams(op.parameters, *tool, effective ? &*effective : nullptr);
    // The part's ends along the axis, from its mesh as generation has them (a slot open at an
    // end runs out past it), and the operation's limits from them.
    constexpr double kInf = std::numeric_limits<double>::infinity();
    double x0 = -kInf; // no part: no open ends
    double x1 = kInf;
    geom3d::Mesh part = partMeshInWcs(doc, frame, 0.005);
    part.transform(toFrame);
    const geom3d::Aabb3 pb = part.bounds();
    if (!part.vertices.empty() && pb.min.x() <= pb.max.x()) {
        x0 = pb.min.x();
        x1 = pb.max.x();
        const AxialLimitValues lim = limitsIn(doc, frame, op, x0, x1);
        params.xMin = lim.lower();
        params.xMax = lim.upper();
        params.stopAtXMin = lim.lowerStops();
        params.stopAtXMax = lim.upperStops();
    }
    const Transform3 toProject = frame.wcs.toParent() * toFrame.inverse();
    std::vector<ContourRun> runs;
    for (const strategies::WrappedRun& w :
         strategies::rotaryContourRuns(curves, slots, x0, x1, params, *tool, tol)) {
        ContourRun run;
        run.closed = w.closed;
        run.toolRadius = tool->mill.diameter / 2.0;
        for (const Vec3& q : w.path) {
            run.path.push_back(toProject * q);
        }
        // Radial where it starts.
        const Vec3 start = w.path.front();
        const Vec3 radial(0.0, start.y(), start.z());
        run.axis = toProject.linear() *
                   (radial.norm() > 1e-9 ? Vec3(radial.normalized()) : Vec3(Vec3::UnitZ()));
        if (run.path.size() >= 2) {
            runs.push_back(std::move(run));
        }
    }
    return runs;
}

} // namespace

std::vector<ContourRun> contourRuns(const Document& doc, const Setup& setup, const Operation& op) {
    const bool chamfer = op.type == "chamfer2d";
    if (op.type == "rotary_contour") {
        try {
            return wrappedContourRuns(doc, setup, op);
        } catch (const Error&) {
            return {}; // not generated either: nothing to show
        }
    }
    if (op.type != "contour2d" && !chamfer) {
        return {};
    }
    try {
        const Setup frame = operationSetup(setup, op);
        constexpr double tol = 0.01;
        const tooling::Tool* tool = op.toolId ? doc.project().tools.findTool(*op.toolId) : nullptr;
        const bool milling = tool && !tooling::isTurningTool(tool->type);
        strategies::ContourParams cp;
        double radius = 0.0;
        if (chamfer) {
            const strategies::ChamferParams ch = strategies::chamferParams(op.parameters);
            cp.side = ch.side;
            cp.direction = ch.direction;
            cp.keepLines = false;
            if (milling) {
                try {
                    radius =
                        strategies::chamferGeometry(*tool, ch.width, ch.tipOffset).centreOffset;
                } catch (const Error&) {
                    radius = 0.0; // not a chamfer tool: drawn on the edges
                }
            }
        } else {
            cp = strategies::contourParams(op.parameters, tool ? *tool : tooling::Tool{}, nullptr);
            radius = milling ? tool->mill.diameter / 2.0 : 0.0;
        }
        if (op.startPoint) {
            if (const ModelEntry* entry = doc.project().findModel(op.startPoint->modelId)) {
                cp.start =
                    (modelToWcs(*entry, frame) * op.startPoint->signature.centroid).head<2>();
            }
        }
        const ContourSelection selection = contourOutlines(doc, frame, op, tol, chamfer);
        const Transform3 toProject = frame.wcs.toParent();
        const Vec3 axis = toProject.linear().col(2).normalized();
        std::vector<ContourRun> runs;
        const auto add = [&](const std::vector<geom2d::Polyline>& paths, double z) {
            for (const geom2d::Polyline& path : paths) {
                ContourRun run;
                run.closed = path.isClosed();
                run.toolRadius = radius;
                run.axis = axis;
                for (const Vec2& p : path.discretize(tol)) {
                    run.path.push_back(toProject * Vec3(p.x(), p.y(), z));
                }
                if (run.path.size() >= 2) {
                    runs.push_back(std::move(run));
                }
            }
        };
        const strategies::ContourSide operationSide = cp.side;
        for (const ContourOutline& o : selection.closed) {
            cp.side = sideOf(o.side, operationSide);
            cp.walls = o.walls;
            add(strategies::contourPreview(o.outline.regions, cp, radius, tol), o.outline.z);
        }
        // A contour cuts open contours in line as one (#151); a chamfer each on its own.
        const std::vector<OpenOutline> open =
            chamfer ? selection.open : joinedOpen(selection.open, cp.direction, tol);
        for (const OpenOutline& o : open) {
            cp.walls = o.walls;
            add(strategies::openContourPreview(o.contour, cp, radius, tol), o.z);
        }
        return runs;
    } catch (const Error&) {
        return {}; // not generated either: nothing to show
    }
}

HeightsArea heightsArea(const Document& doc, const Setup& setup, const Operation& op) {
    HeightsArea out;
    const Setup frame = operationSetup(setup, op);
    const Project& project = doc.project();
    // A model's sub-shapes and boxes in the frame, seen along its Z.
    const auto addShapes = [&](const std::vector<ShapeRef>& refs, geom2d::Aabb2& box) {
        for (const ShapeRef& ref : refs) {
            const ModelEntry* entry = project.findModel(ref.modelId);
            const cad::Model* model = entry ? doc.model(entry->id) : nullptr;
            if (!model) {
                continue;
            }
            try {
                const auto index = cad::matchSubShape(*model, ref.type, ref.signature, ref.index);
                if (!index) {
                    continue;
                }
                const Transform3 toFrame = modelToWcs(*entry, frame);
                const Mat3 r = toFrame.linear();
                const auto [x0, x1] =
                    cad::subShapeExtent(*model, ref.type, *index, r.transpose() * Vec3::UnitX());
                const auto [y0, y1] =
                    cad::subShapeExtent(*model, ref.type, *index, r.transpose() * Vec3::UnitY());
                const Vec2 t = toFrame.translation().head<2>();
                box.extend(Vec2(x0, y0) + t);
                box.extend(Vec2(x1, y1) + t);
            } catch (const Error&) {
            }
        }
    };
    const auto partBox = [&](geom2d::Aabb2& box) {
        const ModelEntry* entry = frame.modelId ? project.findModel(*frame.modelId) : nullptr;
        const cad::Model* model = entry ? doc.model(entry->id) : nullptr;
        if (!model) {
            return;
        }
        const geom3d::Aabb3 local = model->info().bounds;
        const Transform3 toFrame = modelToWcs(*entry, frame);
        for (int i = 0; i < 8; ++i) {
            const Vec3 corner((i & 1) ? local.max.x() : local.min.x(),
                              (i & 2) ? local.max.y() : local.min.y(),
                              (i & 4) ? local.max.z() : local.min.z());
            box.extend((toFrame * corner).head<2>());
        }
    };
    const auto stockBox = [&](geom2d::Aabb2& box) {
        try {
            for (const geom2d::Region& r : stockInWcs(doc, frame).outline) {
                box.extend(r.bounds());
            }
        } catch (const Error&) {
        }
    };

    const strategies::StrategyInfo* info = strategies::findStrategy(op.type);
    std::string boundary = "none";
    if (info && info->find(strategies::kBoundaryKey)) {
        try {
            boundary =
                strategies::ParamReader(*info, op.parameters).choice(strategies::kBoundaryKey);
        } catch (const Error&) {
        }
    }
    if (boundary == "sketch") {
        try {
            for (const geom2d::Region& r : sketchBoundary(doc, frame, op, 1e-2)) {
                out.area.extend(r.bounds());
            }
        } catch (const Error&) {
        }
    } else if (boundary == "stock_box") {
        stockBox(out.area);
    } else if (boundary == "box" || boundary == "silhouette") {
        partBox(out.area);
    }
    if (out.area.isEmpty()) {
        addShapes(op.geometry, out.area);
    }
    if (out.area.isEmpty()) {
        stockBox(out.area);
    }
    if (out.area.isEmpty()) {
        partBox(out.area);
    }

    // No machine to find (none chosen, or missing from the library): not a lathe's spindle here;
    // generation says what is wrong.
    const machine::Machine* onMachine = findMachineFor(project, setup);
    const bool spindle =
        isHoleOperation(op.type) && onMachine && onMachine->isLathe() && !liveDrive(project, op);
    if (spindle && op.geometry.empty()) {
        // The spindle drills on its axis, where generation finds the hole's top and bottom
        // from the stock its earlier operations leave (LatheHole): too much to work out here.
        out.spindleAxis = true;
    } else if (isHoleOperation(op.type) && !op.geometry.empty()) {
        try {
            const bool bosses =
                op.type == "threadmill" && strategies::threadMillParams(op.parameters).external;
            std::vector<std::string> warnings;
            for (const strategies::HoleTarget& h :
                 selectedHoles(doc, frame, op, warnings, bosses)) {
                out.holes.push_back(
                    {h.position, h.top(), h.topZ - h.depth, h.diameter, h.segments});
            }
        } catch (const Error&) {
        }
    }
    return out;
}

namespace {

OperationHeightValues heightsIn(const Document& doc, const Setup& setup, const Operation& op) {
    const Project& project = doc.project();
    const StockInWcs stock = stockInWcs(doc, setup);
    // The part's extent along the WCS Z (from its bounding box).
    auto partRange = [&]() -> std::pair<double, double> {
        const ModelEntry* entry = setup.modelId ? project.findModel(*setup.modelId) : nullptr;
        const cad::Model* model = entry ? doc.model(entry->id) : nullptr;
        if (!model) {
            throw userError("the setup has no model for a height measured from the part");
        }
        const geom3d::Aabb3 local = model->info().bounds;
        const Transform3 toWcs = modelToWcs(*entry, setup);
        double lo = std::numeric_limits<double>::infinity();
        double hi = -lo;
        for (int i = 0; i < 8; ++i) {
            const Vec3 corner((i & 1) ? local.max.x() : local.min.x(),
                              (i & 2) ? local.max.y() : local.min.y(),
                              (i & 4) ? local.max.z() : local.min.z());
            const double z = (toWcs * corner).z();
            lo = std::min(lo, z);
            hi = std::max(hi, z);
        }
        return {lo, hi};
    };
    // The selected faces' centres along the WCS Z; a 2D contour's walls by the edges along
    // their foot (#478).
    auto geometryRange = [&]() -> std::pair<double, double> {
        double lo = std::numeric_limits<double>::infinity();
        double hi = -lo;
        std::vector<ShapeRef> picked = op.geometry;
        try {
            picked = wallsAsFeet(doc, setup, op).geometry;
        } catch (const Error&) {
            // A face it refuses: generating says so.
        }
        for (const ShapeRef& ref : picked) {
            if (const ModelEntry* entry = project.findModel(ref.modelId)) {
                const double z = (modelToWcs(*entry, setup) * ref.signature.centroid).z();
                lo = std::min(lo, z);
                hi = std::max(hi, z);
            }
        }
        if (lo > hi) {
            throw userError("select the faces or edges to machine");
        }
        return {lo, hi};
    };

    OperationHeightValues out;
    const OperationHeights h = effectiveHeights(op);
    std::optional<double> highestHole; // the highest top of a hole operation's holes
    auto value = [&](const HeightSetting& s, bool top, const char* name) -> double {
        double base = 0.0;
        switch (s.from) {
        case HeightRef::StockTop:
            base = stock.top;
            break;
        case HeightRef::StockBottom:
            base = stock.bottom;
            break;
        case HeightRef::PartTop:
            base = partRange().second;
            break;
        case HeightRef::PartBottom:
            base = partRange().first;
            break;
        case HeightRef::Geometry:
            base = top ? geometryRange().second : geometryRange().first;
            break;
        case HeightRef::Origin:
            base = 0.0;
            break;
        case HeightRef::Clearance:
            base = out.clearance;
            break;
        case HeightRef::Retract:
            base = out.retract;
            break;
        case HeightRef::TopHeight:
            // Each hole's own: the highest of them (a lathe's spindle: the stock's top).
            base = out.top.value_or(highestHole ? *highestHole + h.top.offset : stock.top);
            break;
        case HeightRef::Picked: {
            const ModelEntry* entry = s.shape ? project.findModel(s.shape->modelId) : nullptr;
            if (!entry) {
                throw userError(fmt::format("pick a face or edge for the {} height", name));
            }
            base = (modelToWcs(*entry, setup) * s.shape->signature.centroid).z();
            break;
        }
        case HeightRef::HoleTop:
        case HeightRef::HoleBottom:
        case HeightRef::Default:
            throw userError(fmt::format("internal: the {} height has no single value", name));
        }
        return base + s.offset;
    };
    auto refUsable = [](const HeightSetting& s, std::initializer_list<HeightRef> allowed,
                        const char* name) {
        if (std::find(allowed.begin(), allowed.end(), s.from) == allowed.end()) {
            throw userError(fmt::format("the {} height cannot be measured from the {}", name,
                                        toString(s.from)));
        }
    };
    using R = HeightRef;
    const bool holes = isHoleOperation(op.type);
    refUsable(h.clearance, {R::Retract, R::StockTop, R::PartTop, R::Origin, R::Picked},
              "clearance");
    refUsable(h.retract,
              {R::Clearance, R::StockTop, R::PartTop, R::TopHeight, R::Origin, R::Picked},
              "retract");
    if (holes) {
        refUsable(
            h.feed,
            {R::HoleTop, R::Retract, R::TopHeight, R::StockTop, R::PartTop, R::Origin, R::Picked},
            "feed");
    } else {
        refUsable(h.feed, {R::Retract, R::TopHeight, R::StockTop, R::PartTop, R::Origin, R::Picked},
                  "feed");
    }
    if (h.clearance.from == R::Retract && h.retract.from == R::Clearance) {
        throw userError("the clearance and retract heights are measured from each other");
    }

    // Top and bottom first (the retract height stays above the top), then retract and
    // clearance in the order they refer to each other, then feed.
    if (usesTopAndBottom(op.type)) {
        refUsable(h.top, {R::StockTop, R::PartTop, R::Geometry, R::Origin, R::Picked}, "top");
        refUsable(h.bottom,
                  {R::Geometry, R::PartBottom, R::StockBottom, R::TopHeight, R::PartTop, R::Origin,
                   R::Picked},
                  "bottom");
        out.top = value(h.top, true, "top");
        out.bottom = value(h.bottom, false, "bottom");
        if (*out.bottom > *out.top) {
            throw userError("the bottom height is above the top height");
        }
    } else if (usesHoleBottom(op.type)) {
        // Per hole from its top or bottom, or one height for all (applyHoleBottom).
        refUsable(h.bottom,
                  {R::HoleTop, R::HoleBottom, R::PartBottom, R::StockBottom, R::PartTop,
                   R::StockTop, R::Origin, R::Picked},
                  "bottom");
        if (h.bottom.from == R::HoleTop || h.bottom.from == R::HoleBottom) {
            out.holeBottomFrom = h.bottom.from;
            out.holeBottomOffset = h.bottom.offset;
        } else {
            out.bottom = value(h.bottom, false, "bottom");
        }
    }
    if (usesHoleTop(op.type)) {
        refUsable(h.top, {R::HoleTop, R::Geometry, R::StockTop, R::PartTop, R::Origin, R::Picked},
                  "top");
        const bool perHole = h.top.from == R::HoleTop;
        if (!perHole && h.top.from != R::Geometry) {
            out.top = value(h.top, true, "top");
        } else if (!op.geometry.empty() && (!perHole || h.retract.from == R::TopHeight)) {
            // The highest of the selected holes' tops (#473). Holes that cannot be found are
            // generation's to report.
            try {
                const bool bosses =
                    op.type == "threadmill" && strategies::threadMillParams(op.parameters).external;
                std::vector<std::string> ignored;
                for (const strategies::HoleTarget& hole :
                     selectedHoles(doc, setup, op, ignored, bosses)) {
                    highestHole = std::max(highestHole.value_or(hole.top()), hole.top());
                }
                if (highestHole && !perHole) {
                    out.top = *highestHole + h.top.offset;
                }
            } catch (const Error&) {
            }
        }
    }
    // Hole operations keep their retract height above the stock, whatever their top.
    const double top = holes ? stock.top : out.top.value_or(stock.top);
    auto resolveRetract = [&] {
        out.retract = value(h.retract, true, "retract");
        if (out.retract < top + 0.5) {
            out.warnings.push_back(
                fmt::format("retract height {:.3f} is below the top {:.3f}; raised to {:.3f}",
                            out.retract, top, top + 1.0));
            out.retract = top + 1.0;
        }
    };
    if (h.retract.from == R::Clearance) {
        out.clearance = value(h.clearance, true, "clearance");
        resolveRetract();
    } else {
        resolveRetract();
        out.clearance = value(h.clearance, true, "clearance");
    }
    if (out.clearance < out.retract) {
        out.warnings.push_back(
            fmt::format("clearance height {:.3f} is below the retract height; raised to {:.3f}",
                        out.clearance, out.retract));
        out.clearance = out.retract;
    }
    // Measured from a Top height that has no single value (each hole's top, or a lathe's spindle
    // boring the hole on its axis, nothing selected): above each hole's own top.
    if (h.feed.from == R::HoleTop) {
        out.holeFeed = h.feed.offset;
    } else if (h.feed.from == R::TopHeight && usesHoleTop(op.type) && !out.top) {
        out.holeFeed = h.top.offset + h.feed.offset; // the Top's offset counts too
    } else {
        out.feed = value(h.feed, true, "feed");
        if (*out.feed > out.retract) {
            out.warnings.push_back(
                fmt::format("feed height {:.3f} is above the retract height; lowered to {:.3f}",
                            *out.feed, out.retract));
            out.feed = out.retract;
        }
    }
    return out;
}

} // namespace

std::vector<EarlierSpindleSpeed> earlierSpindleSpeeds(const Document& doc, CancelToken& cancel) {
    std::vector<EarlierSpindleSpeed> out;
    const Project& p = doc.project();
    const std::string rpmKey = "spindle_rpm";
    for (const Setup& setup : p.setups) {
        for (const Operation& op : setup.operations) {
            const strategies::StrategyInfo* info = spindleLimited(op);
            if (!info || (op.parameters.is_object() && op.parameters.contains(rpmKey)) ||
                strategies::constantSurfaceSpeed(op.type, op.parameters)) {
                continue;
            }
            // As earlier versions turned it: its cutting speed on the stock's diameter, at most
            // its Spindle limit (read through turn_face's, threading has none now). Without
            // what that needs the speed stays unset, and generating says so.
            try {
                const tooling::Tool* tool = op.toolId ? p.tools.findTool(*op.toolId) : nullptr;
                const tooling::CuttingPreset* preset =
                    tool && op.presetId ? tool->findPreset(*op.presetId) : nullptr;
                if (!preset) {
                    continue;
                }
                const double vc = op.presetOverrides.appliedTo(*preset).surfaceSpeed;
                const LatheGeometry lg = latheGeometry(doc, operationSetup(setup, op), cancel);
                geom2d::Aabb2 sb;
                for (const auto& r : lg.stock) {
                    sb.extend(r.bounds());
                }
                const double diameter = 2.0 * sb.max.y();
                if (vc <= 0.0 || diameter <= 1e-6) {
                    continue;
                }
                const int limit =
                    strategies::ParamReader(*strategies::findStrategy("turn_face"), op.parameters)
                        .integer("max_rpm");
                const double rpm = std::min(vc * 60.0 / (kPi * diameter), double(limit));
                out.push_back({op.id, std::max(1, static_cast<int>(std::lround(rpm))), diameter,
                               rpm >= limit});
            } catch (const OperationCancelled&) {
                throw;
            } catch (const Error&) {
            }
        }
    }
    return out;
}

std::optional<EarlierZEnd> earlierZEnd(const Document& doc, const Uuid& operationId,
                                       CancelToken& cancel) {
    const Setup* setup = nullptr;
    const Operation* op = doc.project().findOperation(operationId, &setup);
    if (!op || !setup) {
        return std::nullopt;
    }
    try {
        const strategies::ParamReader r(*strategies::findStrategy(op->type), op->parameters);
        const LatheGeometry lg = latheGeometry(doc, operationSetup(*setup, *op), cancel);
        geom2d::Aabb2 pb;
        for (const auto& region : lg.part) {
            pb.extend(region.bounds());
        }
        if (lg.part.empty()) {
            return std::nullopt;
        }
        EarlierZEnd end;
        end.front = r.choice("direction") == "away_from_chuck";
        const tooling::Tool* tool =
            op->toolId ? doc.project().tools.findTool(*op->toolId) : nullptr;
        if (tool && op->type == "turn_finish" && r.choice("compensation") != "control") {
            end.past = tooling::turningShape(*tool).noseRadius; // its centre ran to the end
        }
        const double past = r.number("back_limit") + end.past;
        end.z = end.front ? pb.max.x() + past : pb.min.x() - past;
        const double set = r.number(end.front ? "z_front_offset" : "z_back_offset");
        return (end.front ? set > end.z : set < end.z) ? std::optional(end) : std::nullopt;
    } catch (const OperationCancelled&) {
        throw;
    } catch (const Error&) {
        return std::nullopt; // generating it says why
    }
}

std::optional<std::string> earlierPocketOrder(const Document& doc, const Setup& owner,
                                              const Operation& op) {
    if (op.type != "pocket2d" || !op.parameters.is_object() ||
        op.parameters.value("order", Json()) != Json(kEarlierPocketOrder)) {
        return std::nullopt;
    }
    if (effectiveHeights(op).bottom.from != HeightRef::Geometry) {
        return "level";
    }
    const Setup setup = operationSetup(owner, op);
    double low = std::numeric_limits<double>::infinity();
    double high = -low;
    for (const ShapeRef& ref : op.geometry) {
        if (const ModelEntry* entry = doc.project().findModel(ref.modelId)) {
            // The face as it is now: a model replaced by one that is a little different keeps the
            // signature it was picked with. A floor is flat and square to the tool, so any of its
            // points is at its height.
            cad::ShapeSignature face = ref.signature;
            if (const cad::Model* model = doc.model(ref.modelId)) {
                if (const auto index =
                        cad::matchSubShape(*model, ref.type, ref.signature, ref.index)) {
                    face = cad::signatureOf(*model, ref.type, *index);
                }
            }
            const double z = (modelToWcs(*entry, setup) * face.centroid).z();
            low = std::min(low, z);
            high = std::max(high, z);
        }
    }
    return high - low > kSameHeight ? "pocket" : "level";
}

std::optional<EarlierDrillCycle> earlierDrillCycle(const Document& doc, const Setup& owner,
                                                   const Operation& op, CancelToken& cancel) {
    if (op.type != "drill" || !op.parameters.is_object() ||
        op.parameters.value("cycle", Json()) != Json(kEarlierAutomaticCycle)) {
        return std::nullopt;
    }
    using tooling::ToolType;
    const tooling::Tool* tool = op.toolId ? doc.project().tools.findTool(*op.toolId) : nullptr;
    if (!tool) {
        return EarlierDrillCycle{};
    }
    if (tool->type == ToolType::Tap) {
        return EarlierDrillCycle{"tap"};
    }
    if (tool->type == ToolType::Reamer || tool->type == ToolType::BoringBar) {
        return EarlierDrillCycle{"bore"};
    }
    const Json dwell = op.parameters.value("dwell", Json());
    if (dwell.is_number() && dwell.get<double>() > 0.0) {
        return EarlierDrillCycle{"dwell"};
    }
    try {
        const Setup setup = operationSetup(owner, op);
        const OperationHeightValues hv = heightsIn(doc, setup, op);
        const machine::Machine* m = findMachineFor(doc.project(), setup);
        std::vector<strategies::HoleTarget> holes;
        if (m && m->isLathe() && !liveDrive(op, tool)) {
            LatheHole lathe(doc, owner, op, *tool, cancel);
            holes = {latheHoleTarget(lathe, hv)};
        } else {
            std::vector<std::string> warnings;
            holes = selectedHoles(doc, setup, op, warnings, false);
            applyHoleBottom(holes, hv, false, warnings);
        }
        std::size_t drilled = 0;
        std::size_t pecked = 0;
        for (const strategies::HoleTarget& h : holes) {
            if (h.depth > 0.0) {
                ++(h.depth + h.segments > 3.0 * tool->mill.diameter ? pecked : drilled);
            }
        }
        return EarlierDrillCycle{pecked > 0 ? "peck" : "drill", pecked > 0 ? drilled : 0};
    } catch (const OperationCancelled&) {
        throw;
    } catch (const Error&) {
        return EarlierDrillCycle{}; // not generated before either: nothing it cut
    }
}

double constantRpmDiameter(const Document& doc, const Setup& setup, const Operation& op,
                           CancelToken& cancel) {
    const LatheGeometry lg = latheGeometry(doc, operationSetup(setup, op), cancel);
    if (op.type == "turn_thread") {
        const tooling::Tool* tool = op.toolId ? doc.project().tools.findTool(*op.toolId) : nullptr;
        return strategies::threadMajorDiameter(lg.part,
                                               strategies::turnThreadParams(op.parameters, nullptr),
                                               tool ? tool->insert.threadPitch : 0.0);
    }
    geom2d::Aabb2 sb;
    for (const auto& r : lg.stock) {
        sb.extend(r.bounds());
    }
    const double diameter = 2.0 * sb.max.y();
    if (lg.stock.empty() || !(diameter > 1e-6)) {
        throw userError("the stock has no diameter");
    }
    return diameter;
}

namespace {

/// The cycle generating the operation asks its setup's post for (requirePostCycle), if any:
/// peck tapping, which plain moves cannot make, left-hand with a left-hand tap.
std::optional<toolpath::CycleType> cycleAskedOfPost(const Project& project, const Operation& op) {
    bool peck = false;
    try {
        if (op.type == "drill") {
            peck = strategies::drillParams(op.parameters).cycle == toolpath::CycleType::TapPeck;
        } else if (op.type == "tap") {
            peck = strategies::tapParams(op.parameters).peck;
        }
    } catch (const Error&) {
        // generating refuses the parameters whatever the post
    }
    if (!peck) {
        return std::nullopt;
    }
    const tooling::Tool* tool = op.toolId ? project.tools.findTool(*op.toolId) : nullptr;
    return tool && tool->mill.leftHand ? toolpath::CycleType::TapLeftPeck
                                       : toolpath::CycleType::TapPeck;
}

} // namespace

bool dependsOnStockBefore(const Document& doc, const Setup& setup, const Operation& op) {
    if (restRequested(op)) {
        return true;
    }
    const machine::Machine* onMachine = findMachineFor(doc.project(), setup);
    return onMachine && onMachine->isLathe();
}

std::string toolpathInputKey(const Document& doc, const Setup& setup, const Operation& op) {
    Sha256 h;
    const Project& p = doc.project();
    if (softJawsOutOfDate(doc, setup)) {
        h.update("soft jaws out of date|"); // its warning; the setup that says so may be another
    }
    Project subset;
    subset.id = p.id;
    subset.tools.id = p.tools.id; // value types generate fresh ids by default: keep the key stable
    subset.models = p.models;
    subset.setups = {setup};
    subset.setups.front().operations = {op};
    // The workholding's bodies (by their files' hashes), datum and range, and its jaw set.
    if (setup.workholding) {
        if (const WorkholdingTemplate* w = p.findWorkholding(setup.workholding->templateId)) {
            subset.workholdings = {*w};
        }
        if (const auto& jaws = setup.workholding->jawSet) {
            if (const WorkholdingTemplate* j = p.findWorkholding(*jaws)) {
                subset.workholdings.push_back(*j);
            }
        }
    }
    if (setup.tailstock && setup.tailstock->centre) {
        if (const LatheFitting* centre = p.findFitting(*setup.tailstock->centre)) {
            subset.fittings = {*centre};
        }
    }
    // Rest machining depends on every earlier operation of the setup (and their tools). So do
    // holes, wrapped operations and turning that starts from the remaining stock or has a height or
    // a limit checked against it (turnReadsStockLeft); other turning depends on the earlier holes
    // (latheStockBefore).
    const bool rest = restRequested(op);
    // Asked for what is shown as well: without a machine, generating is what refuses.
    const machine::Machine* onMachine = findMachineFor(p, setup);
    const bool lathe = onMachine && onMachine->isLathe();
    if (rest || lathe) {
        std::vector<Operation> ops;
        for (const Operation& other : setup.operations) {
            if (other.id == op.id) {
                break;
            }
            if (rest || isHoleOperation(op.type) || isWrapped(op.type) ||
                isHoleOperation(other.type) ||
                strategies::turnReadsStockLeft(op.type, op.parameters) || op.type == "bar_pull" ||
                other.type == "bar_pull") {
                ops.push_back(other);
            }
        }
        ops.push_back(op);
        subset.setups.front().operations = std::move(ops);
    }
    for (const Operation& o : subset.setups.front().operations) {
        // An insert from a snippet: the snippet's text (DL-0122).
        if (isNcInsert(o.type) && o.parameters.contains("snippet") &&
            o.parameters.at("snippet").is_string()) {
            if (const Snippet* sn = p.findSnippet(o.parameters.at("snippet").get<std::string>());
                sn && !subset.findSnippet(sn->id)) {
                subset.snippets.push_back(*sn);
            }
        }
        if (o.boundarySketch) {
            if (const Sketch* sk = p.findSketch(*o.boundarySketch);
                sk && !subset.findSketch(sk->id)) {
                subset.sketches.push_back(*sk);
            }
        }
        if (o.toolId) {
            if (const auto* tool = p.tools.findTool(*o.toolId)) {
                if (!subset.tools.findTool(tool->id)) {
                    subset.tools.tools.push_back(*tool);
                }
                // Holders matter to the simulation (rest) and to collision detection: the
                // fixtures, and the part (DL-0114).
                if (tool->holderId) {
                    if (const auto* holder = p.tools.findHolder(*tool->holderId)) {
                        if (!subset.tools.findHolder(holder->id)) {
                            subset.tools.holders.push_back(*holder);
                        }
                    }
                }
            }
        }
    }
    // Stock from earlier setups depends on them too (the whole chain); rest machining and lathes
    // also on what their operations cut (their tools and holders).
    // So do those that keep clear of a vise closing on what the earlier setups left (DL-0150).
    const std::vector<const Setup*> sources = stockSources(p, setup);
    const bool heldOnCut = closesOnCarriedStock(p, setup);
    const bool cutEarlier = rest || lathe || heldOnCut;
    if (heldOnCut) {
        h.update("vise on what is left|");
    }
    subset.setups.insert(subset.setups.begin(), sources.size(), Setup{});
    for (std::size_t k = 0; k < sources.size(); ++k) {
        subset.setups[k] = *sources[k];
        // Stock prepared for a dovetail is cut to its setup's holding (DL-0113): the tenon and
        // the slots are part of the stock this setup starts from.
        if (sources[k]->stock.prepared && sources[k]->workholding) {
            const WorkholdingTemplate* held =
                p.findWorkholding(sources[k]->workholding->templateId);
            if (held && !subset.findWorkholding(held->id)) {
                subset.workholdings.push_back(*held);
            }
        }
        if (!cutEarlier) {
            continue;
        }
        // What its toolpaths depend on besides: what they keep clear of, and the sketches they stay
        // in.
        const auto addHolding = [&](const std::optional<Uuid>& id) {
            if (const WorkholdingTemplate* w = id ? p.findWorkholding(*id) : nullptr;
                w && !subset.findWorkholding(w->id)) {
                subset.workholdings.push_back(*w);
            }
        };
        if (sources[k]->workholding) {
            addHolding(sources[k]->workholding->templateId);
            addHolding(sources[k]->workholding->jawSet);
        }
        if (sources[k]->tailstock && sources[k]->tailstock->centre) {
            if (const LatheFitting* centre = p.findFitting(*sources[k]->tailstock->centre);
                centre && !subset.findFitting(centre->id)) {
                subset.fittings.push_back(*centre);
            }
        }
        // The rotary axes its tool orientations are checked against, as for the setup's own below.
        if (std::ranges::any_of(sources[k]->operations,
                                [](const Operation& o) { return o.orientation.has_value(); })) {
            if (const machine::Machine* m = p.findMachine(sources[k]->machine);
                m && !subset.findMachine(m->id)) {
                subset.machines.push_back(*m);
            }
        }
        for (const Operation& o : sources[k]->operations) {
            if (const Sketch* sk = o.boundarySketch ? p.findSketch(*o.boundarySketch) : nullptr;
                sk && !subset.findSketch(sk->id)) {
                subset.sketches.push_back(*sk);
            }
            const tooling::Tool* tool = o.toolId ? p.tools.findTool(*o.toolId) : nullptr;
            if (!tool) {
                continue;
            }
            if (!subset.tools.findTool(tool->id)) {
                subset.tools.tools.push_back(*tool);
            }
            if (tool->holderId) {
                if (const auto* holder = p.tools.findHolder(*tool->holderId);
                    holder && !subset.tools.findHolder(holder->id)) {
                    subset.tools.holders.push_back(*holder);
                }
            }
        }
    }
    // Tool orientations are checked against the machine's rotary axes (built-in machines change
    // only with the program version) with the work where it sits on the machine; other
    // toolpaths do not depend on the placement.
    const auto& ops = subset.setups.back().operations;
    if (std::any_of(ops.begin(), ops.end(), [](const Operation& o) { return o.orientation; })) {
        if (const machine::Machine* m = p.findMachine(setup.machine);
            m && !subset.findMachine(m->id)) {
            subset.machines.push_back(*m);
        }
    } else {
        subset.setups.back().placement.reset();
    }
    if (op.type == "spindle_transfer") {
        // Where it takes the part depends on both setups, their stock and the machine (ADR-0007).
        Setup& own = subset.setups.back();
        own.placement = setup.placement;
        own.operations = setup.operations; // a part-off must follow it
        if (const Setup* target = transferTarget(p, setup)) {
            subset.setups.push_back(*target);
        }
        if (const machine::Machine* m = findMachineFor(p, setup)) {
            subset.machines.push_back(*m);
        }
    }
    // The project variables the formulas use (#302): one added, changed or removed changes the
    // value, or makes the formula one that cannot be evaluated (and its cut is then left out of
    // the stock). Those of every operation in the key, and on a lathe of every earlier operation
    // of the setup, those the key leaves out included: each cuts the stock this one works on.
    std::vector<const Operation*> scanned;
    for (const Setup& in : subset.setups) {
        for (const Operation& o : in.operations) {
            scanned.push_back(&o);
        }
    }
    if (lathe) {
        for (const Operation& o : setup.operations) {
            if (o.id == op.id) {
                break;
            }
            scanned.push_back(&o);
        }
    }
    // And those of the setups' formulas (DL-0126), and the variables those variables' own
    // formulas use in turn.
    std::vector<const std::string*> texts;
    for (const Operation* o : scanned) {
        for (const auto& [key, text] : o->formulas) {
            texts.push_back(&text);
        }
    }
    for (const Setup& in : subset.setups) {
        for (const auto& [key, text] : in.formulas) {
            texts.push_back(&text);
        }
    }
    // And the models' placements' (#345).
    for (const ModelEntry& m : subset.models) {
        for (const auto& [key, text] : m.formulas) {
            texts.push_back(&text);
        }
    }
    std::set<std::string> others; // names no project variable has: a model's, or none's
    for (std::size_t next = 0; next < texts.size(); ++next) {
        std::vector<std::string> names;
        try {
            names = Formula(*texts[next]).variables();
        } catch (const FormulaError&) {
            continue; // generating refuses it whatever the variables
        }
        for (std::string& name : names) {
            std::ranges::transform(name, name.begin(), [](unsigned char c) {
                return static_cast<char>(std::tolower(c));
            });
            const auto has = [&](const ProjectVariable& v) {
                return v.name == name;
            };
            const auto it = std::ranges::find_if(p.variables, has);
            if (it == p.variables.end()) {
                if (!isBuiltinVariable(name)) {
                    others.insert(name);
                }
            } else if (std::ranges::none_of(subset.variables, has)) {
                subset.variables.push_back(*it);
                if (!it->formula.empty()) {
                    texts.push_back(&it->formula);
                }
            }
        }
    }
    h.update(fmt::format("opencam {} toolpaths r{}|", kVersionString, kToolpathRevision));
    // What each of the other names reads (DL-0126): the model whose variable it is (by its name,
    // which the key leaves out otherwise, and its file and placement), or nothing. A model
    // renamed, replaced or moved changes the value, or leaves the formula unable to be evaluated.
    if (!others.empty()) {
        const auto stems = modelVariableNames(p);
        for (const std::string& name : others) {
            std::string bound = "-";
            for (const auto& [id, stem] : stems) {
                for (const char* kind : {"_size_", "_min_", "_max_"}) {
                    for (const char* axis : {"x", "y", "z"}) {
                        if (name == stem + kind + axis) {
                            const ModelEntry* m = p.findModel(id);
                            const Frame& f = m ? m->placement : Frame{};
                            bound = m ? fmt::format("{} {} {:.9g} {:.9g} {:.9g} {:.9g} {:.9g} "
                                                    "{:.9g} {:.9g} {:.9g} {:.9g}",
                                                    id.toString(), m->sha256, f.origin.x(),
                                                    f.origin.y(), f.origin.z(), f.xAxis.x(),
                                                    f.xAxis.y(), f.xAxis.z(), f.zAxis.x(),
                                                    f.zAxis.y(), f.zAxis.z())
                                      : "-";
                        }
                    }
                }
            }
            h.update(fmt::format("name {}={}|", name, bound));
        }
    }
    // The machine's own chuck, where generation keeps clear of it (#327): its size, its grip and
    // the setup's offset along the spindle place it. Of this setup and of the setups whose cuts
    // make its stock.
    {
        std::vector<const Setup*> held = sources;
        held.push_back(&setup);
        for (const Setup* s : held) {
            if (const machine::Machine* m = machineHolding(doc, *s)) {
                const machine::LatheLayout& l = *m->lathe;
                h.update(fmt::format("chuck {} {:.9g} {:.9g} {:.9g} {:.9g} {:.9g}|",
                                     s->id.toString(), l.workholdingMount, l.chuckDiameter,
                                     l.chuckLength, l.chuckGrip,
                                     s->placement ? s->placement->offset.z() : 0.0));
            }
        }
    }
    // The highest speed of the spindle a turning operation's Spindle limit is checked against
    // (#266): a toolpath kept from before is refused once the machine turns slower than it, and
    // so are those that work on the stock it cuts (its cut is then left out of that stock).
    // On a lathe every operation works on the stock the earlier ones of its setup left, those the
    // key leaves out included (a wrapped operation's): their limits count with its own.
    const auto limited = [](auto first, auto last) {
        return std::any_of(first, last,
                           [](const Operation& o) { return spindleLimited(o) != nullptr; });
    };
    const auto ownEnd = std::find_if(setup.operations.begin(), setup.operations.end(),
                                     [&](const Operation& o) { return o.id == op.id; });
    for (const Setup& in : subset.setups) {
        const bool cutBefore =
            lathe && in.id == setup.id && limited(setup.operations.begin(), ownEnd);
        if (!cutBefore && !limited(in.operations.begin(), in.operations.end())) {
            continue;
        }
        // Its own placement (the key's copy may have none): it says which spindle turns it.
        const Setup* own = in.id == setup.id ? &setup : p.findSetup(in.id);
        const Setup& turned = own ? *own : in;
        const machine::Machine* m = findMachineFor(p, turned);
        h.update(fmt::format("spindle {} {:.6f}|", in.id.toString(),
                             m ? highestSpindleRpm(*m, turned) : 0.0));
    }
    // The rapid rates of the machines whose operations plan their travel with it (DL-0093): this
    // one, and those that cut the stock it works on, in this setup or an earlier one. No other
    // toolpath depends on it, so no other key changes with it.
    for (const Setup& in : subset.setups) {
        if (in.id != setup.id && !cutEarlier) {
            continue;
        }
        const bool cutBefore = lathe && in.id == setup.id &&
                               std::any_of(setup.operations.begin(), ownEnd, plansTravelOnTime);
        if (!cutBefore && std::ranges::none_of(in.operations, plansTravelOnTime)) {
            continue;
        }
        const Setup* own = in.id == setup.id ? &setup : p.findSetup(in.id);
        const machine::Machine* m = findMachineFor(p, own ? *own : in);
        h.update(fmt::format("rapid {} {:.6f}|", in.id.toString(), m ? m->rapidRate : 0.0));
    }
    // The coolants of the machines the earlier operations run on: a toolpath kept from before is
    // refused once its machine lacks its coolant (checkCoolant), and its cut is then left out of
    // the stock rest machining and the operations of a lathe work on.
    if (cutEarlier) {
        for (const Setup& in : subset.setups) {
            const Setup* own = in.id == setup.id ? &setup : p.findSetup(in.id);
            const machine::Machine* m = findMachineFor(p, own ? *own : in);
            std::string coolants = m ? "" : "none";
            if (m) {
                for (const tooling::CoolantSet& option : m->coolantOptions()) {
                    for (const tooling::Coolant c : option.members()) {
                        coolants += fmt::format("{}+", tooling::toString(c));
                    }
                    coolants += ',';
                }
            }
            h.update(fmt::format("coolants {} {}|", in.id.toString(), coolants));
        }
    }
    // The setup's post is left out of the key (#316), but peck tapping is refused when it takes
    // no such cycle (requirePostCycle): whether the post takes each cycle a setup's operations
    // ask of it is hashed, so only a post that takes one of them and another that does not
    // change those keys (and those that work on the stock they cut).
    for (const Setup& in : subset.setups) {
        std::set<std::string> asked;
        const auto ask = [&](const Operation& o) {
            if (const auto cycle = cycleAskedOfPost(p, o)) {
                asked.insert(std::string(toolpath::toString(*cycle)));
            }
        };
        std::for_each(in.operations.begin(), in.operations.end(), ask);
        if (lathe && in.id == setup.id) {
            std::for_each(setup.operations.begin(), ownEnd, ask);
        }
        if (asked.empty()) {
            continue;
        }
        const Setup* own = in.id == setup.id ? &setup : p.findSetup(in.id);
        const Setup& posted = own ? *own : in;
        std::string takes = "none"; // without a machine, generating refuses it
        if (const machine::Machine* m = findMachineFor(p, posted)) {
            try {
                const std::vector<std::string> cycles = postFor(p, posted, *m).manifest().cycles;
                takes.clear();
                for (const std::string& cycle : asked) {
                    takes += fmt::format("{}={} ", cycle,
                                         std::ranges::find(cycles, cycle) != cycles.end());
                }
            } catch (const Error&) {
                takes = "missing"; // generating refuses it, saying why
            }
        }
        h.update(fmt::format("post cycles {} {}|", in.id.toString(), takes));
    }
    // The warnings of 5-axis finishing and swarf give lengths in the display unit (DL-0106), and
    // so does an entry gap's that is lowered (#263): only one the operation sets can be (the
    // default never is), so the keys of the others stay. A 2D pocket names the floors it could
    // not cut by their heights (DL-0132). Fixture hits are kept in mm and said in it when shown,
    // so no other key changes with it.
    if (op.type == "multiaxis_finish" || op.type == "swarf5x" || op.type == "pocket2d" ||
        op.parameters.contains(std::string(strategies::kEntryClearanceKey))) {
        h.update(fmt::format("unit {}|", toString(p.displayUnit)));
    }
    // Toolpath patterns (DL-0121): the copies are checked with the toolpath, so the patterns of
    // the folders it is in are among its inputs; plain folders are not. The stock an operation
    // works on holds the copies of the operations before it, so their patterns count too.
    // An earlier setup whose stock it works on (rest machining, lathes) counts with the copies
    // its operations cut.
    for (const Setup& in : subset.setups) {
        const Setup* own = in.id == setup.id ? &setup : p.findSetup(in.id);
        if (!own || (own != &setup && !cutEarlier)) {
            continue;
        }
        for (const Operation& o : in.operations) {
            const auto at = std::find_if(own->operations.begin(), own->operations.end(),
                                         [&](const Operation& x) { return x.id == o.id; });
            if (at == own->operations.end()) {
                continue;
            }
            if (const std::string key = patternKey(*own, *at); !key.empty()) {
                h.update(fmt::format("{} {}", o.id.toString(), key));
            }
        }
    }
    // Names, comments and folders change nothing generated (#239); a pattern folder's pattern
    // is hashed above.
    leaveOutOfKey(subset);
    h.update(keyText(subset));
    return Sha256::toHex(h.finish());
}

std::shared_ptr<const toolpath::Toolpath> cachedToolpath(const Document& doc, const Setup& setup,
                                                         const Operation& op, CancelToken& cancel,
                                                         ProgressSink& progress) {
    auto inFrame = cachedToolpathInFrame(doc, setup, op, cancel, progress);
    if (!op.orientation) {
        return inFrame;
    }
    return std::make_shared<const toolpath::Toolpath>(toolpathInWcs(*inFrame, op));
}

std::shared_ptr<const toolpath::Toolpath>
cachedToolpathInFrame(const Document& doc, const Setup& setup, const Operation& op,
                      CancelToken& cancel, ProgressSink& progress) {
    // A toolpath kept from before is refused as well: without a machine, or with a coolant it
    // does not have (the machine is not part of the key).
    const machine::Machine& onMachine = machineFor(doc.project(), setup);
    checkFormulas(doc.project(), op,
                  formulaGeometry(doc));     // and one whose formulas cannot be evaluated
    checkSpindleLimit(onMachine, setup, op); // and one turning faster than the machine can
    const std::string key = toolpathInputKey(doc, setup, op);
    ToolpathCache& cache = doc.toolpathCache();
    // Generated once: another thread generating the same toolpath is waited for.
    if (auto path = cache.findOrBegin(op.id, key, cancel)) {
        progress.report(1.0, "Cached");
        checkCoolant(onMachine, op, path->coolant);
        return withHolderWarning(doc, setup, op, std::move(path));
    }
    std::shared_ptr<const toolpath::Toolpath> path;
    try {
        path = std::make_shared<const toolpath::Toolpath>(
            generateToolpathInFrame(doc, setup, op, cancel, progress));
    } catch (...) {
        cache.finish(op.id, key, nullptr);
        throw;
    }
    cache.finish(op.id, key, path);
    checkCoolant(onMachine, op, path->coolant);
    return withHolderWarning(doc, setup, op, std::move(path));
}

void checkCoolant(const machine::Machine& machine, const Operation& op,
                  tooling::CoolantSet coolant) {
    if (machine.hasCoolant(coolant)) {
        return;
    }
    // Nothing takes its place (ADR-0004): the program runs the coolant the user chose or none.
    throw userError(fmt::format(
        "operation '{}' uses coolant {}, which machine '{}' does not have{}: choose one of the "
        "machine's coolants in the operation's Cutting tab or in its cutting preset, or add it "
        "to the machine in the machine library",
        op.name, tooling::displayName(coolant), machine.name,
        coolant.size() > 1 && machine.coolants.includes(coolant)
            ? " as a coolant group (the machine runs a combination only as one of its groups)"
            : ""));
}

} // namespace ocam::document
