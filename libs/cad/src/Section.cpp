// SPDX-FileCopyrightText: OxCAM contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#include "ocam/cad/Section.hpp"

#include "ModelImpl.hpp"

#include <ocam/foundation/Error.hpp>
#include <ocam/geom2d/Clip.hpp>

#include <fmt/format.h>

#include <BRepAdaptor_Curve.hxx>
#include <BRepAdaptor_Surface.hxx>
#include <BRepAlgoAPI_Section.hxx>
#include <BRepBndLib.hxx>
#include <BRepBuilderAPI_Copy.hxx>
#include <BRepBuilderAPI_Transform.hxx>
#include <BRepMesh_IncrementalMesh.hxx>
#include <BRepTools.hxx>
#include <BRepTools_WireExplorer.hxx>
#include <BRep_Tool.hxx>
#include <Bnd_Box.hxx>
#include <GCPnts_QuasiUniformDeflection.hxx>
#include <NCollection_HSequence.hxx>
#include <NCollection_IndexedDataMap.hxx>
#include <NCollection_List.hxx>
#include <Poly_Triangulation.hxx>
#include <ShapeAnalysis_FreeBounds.hxx>
#include <TopExp.hxx>
#include <TopExp_Explorer.hxx>
#include <TopLoc_Location.hxx>
#include <TopTools_ShapeMapHasher.hxx>
#include <TopoDS.hxx>
#include <TopoDS_Edge.hxx>
#include <TopoDS_Face.hxx>
#include <TopoDS_Wire.hxx>
#include <algorithm>
#include <array>
#include <cmath>
#include <gp_Pln.hxx>
#include <gp_Trsf.hxx>
#include <limits>
#include <mutex>
#include <utility>

namespace ocam::cad {
namespace {

Vec2 xy(const gp_Pnt& p) {
    return {p.X(), p.Y()};
}

// Appends one edge, in traversal order, to `out`. Each appended vertex starts a segment; the
// edge's end point is not appended (it is the next edge's start).
void appendEdge(const TopoDS_Edge& edge, double tol, std::vector<geom2d::Vertex>& out) {
    BRepAdaptor_Curve curve(edge);
    const bool reversed = edge.Orientation() == TopAbs_REVERSED;
    const double first = curve.FirstParameter();
    const double last = curve.LastParameter();
    const double start = reversed ? last : first;
    const double end = reversed ? first : last;

    switch (curve.GetType()) {
    case GeomAbs_Line:
        out.push_back({xy(curve.Value(start)), 0.0});
        return;
    case GeomAbs_Circle: {
        const gp_Circ circ = curve.Circle();
        const gp_Dir axis = circ.Axis().Direction();
        if (std::abs(std::abs(axis.Z()) - 1.0) < 1e-9) {
            // Parameter increases counter-clockwise about the circle axis.
            const double sweep = (end - start) * (axis.Z() > 0.0 ? 1.0 : -1.0);
            // Split so every piece sweeps at most half a turn (bulge magnitude <= 1).
            const int pieces =
                std::max(1, static_cast<int>(std::ceil(std::abs(sweep) / kPi - 1e-9)));
            for (int k = 0; k < pieces; ++k) {
                const double t = start + (end - start) * k / pieces;
                out.push_back({xy(curve.Value(t)), geom2d::bulgeFromSweep(sweep / pieces)});
            }
            return;
        }
        break; // tilted circle: discretize
    }
    default:
        break;
    }

    GCPnts_QuasiUniformDeflection sampler(curve, tol, first, last);
    if (!sampler.IsDone() || sampler.NbPoints() < 2) {
        out.push_back({xy(curve.Value(start)), 0.0});
        return;
    }
    const int n = sampler.NbPoints();
    for (int i = 0; i < n - 1; ++i) {
        const int idx = reversed ? n - i : i + 1;
        out.push_back({xy(sampler.Value(idx)), 0.0});
    }
}

} // namespace

namespace {

geom2d::Regions sectionShapeAtZ(const TopoDS_Shape& shape, double z, double curveTolerance) {
    const gp_Pln plane(gp_Pnt(0.0, 0.0, z), gp_Dir(0.0, 0.0, 1.0));
    BRepAlgoAPI_Section section(shape, plane, false);
    section.ComputePCurveOn1(false);
    section.Approximation(false);
    section.Build();
    if (!section.IsDone()) {
        throw Error(ErrorCode::Internal, "planar section failed");
    }

    occ::handle<NCollection_HSequence<TopoDS_Shape>> edges =
        new NCollection_HSequence<TopoDS_Shape>();
    for (TopExp_Explorer ex(section.Shape(), TopAbs_EDGE); ex.More(); ex.Next()) {
        if (!BRep_Tool::Degenerated(TopoDS::Edge(ex.Current()))) {
            edges->Append(ex.Current());
        }
    }
    if (edges->IsEmpty()) {
        return {};
    }
    const occ::handle<NCollection_HSequence<TopoDS_Shape>> wires =
        ShapeAnalysis_FreeBounds::ConnectEdgesToWires(edges, 1e-5, false);

    std::vector<geom2d::Polyline> loops;
    for (int i = 1; i <= wires->Length(); ++i) {
        const TopoDS_Wire& wire = TopoDS::Wire(wires->Value(i));
        std::vector<geom2d::Vertex> vertices;
        for (BRepTools_WireExplorer wex(wire); wex.More(); wex.Next()) {
            appendEdge(wex.Current(), curveTolerance, vertices);
        }
        if (vertices.size() < 2) {
            continue;
        }
        loops.emplace_back(std::move(vertices), BRep_Tool::IsClosed(wire));
    }
    return geom2d::buildRegions(std::move(loops), curveTolerance);
}

} // namespace

geom2d::Regions sectionAtZ(const Model& model, double z, double curveTolerance) {
    return sectionShapeAtZ(model.impl().shape, z, curveTolerance);
}

geom2d::Regions axialProfile(const Model& model, const Transform3& toFrame, double curveTolerance) {
    // Map the frame's XZ plane onto the XY plane: (x, y, z) -> (z, x, y), so the section at
    // Z = 0 comes out directly in (axial, radial) coordinates.
    Transform3 cyclic = Transform3::Identity();
    cyclic.linear() << 0, 0, 1, 1, 0, 0, 0, 1, 0;
    const Transform3 t = cyclic * toFrame;
    const auto& m = t.matrix();
    gp_Trsf trsf;
    trsf.SetValues(m(0, 0), m(0, 1), m(0, 2), m(0, 3), m(1, 0), m(1, 1), m(1, 2), m(1, 3), m(2, 0),
                   m(2, 1), m(2, 2), m(2, 3));
    const TopoDS_Shape moved = BRepBuilderAPI_Transform(model.impl().shape, trsf, false).Shape();
    const geom2d::Regions full = sectionShapeAtZ(moved, 0.0, curveTolerance);
    if (full.empty()) {
        return {};
    }
    geom2d::Aabb2 box;
    for (const auto& r : full) {
        box.extend(r.bounds());
    }
    const double pad = 1.0 + box.size().norm();
    const geom2d::Regions upper{
        {geom2d::Polyline::rectangle(Vec2(box.min.x() - pad, 0.0),
                                     Vec2(box.max.x() + pad, box.max.y() + pad)),
         {}}};
    return geom2d::intersect(full, upper, {curveTolerance});
}

namespace {

gp_Trsf trsfOf(const Transform3& t) {
    const auto& m = t.matrix();
    gp_Trsf trsf;
    trsf.SetValues(m(0, 0), m(0, 1), m(0, 2), m(0, 3), m(1, 0), m(1, 1), m(1, 2), m(1, 3), m(2, 0),
                   m(2, 1), m(2, 2), m(2, 3));
    return trsf;
}

/// Whether a face (in the frame) is the same all round the frame's Z axis.
bool roundAboutZ(const BRepAdaptor_Surface& s) {
    const gp_Ax1 spindle(gp_Pnt(0, 0, 0), gp_Dir(0, 0, 1));
    const auto onAxis = [&](const gp_Ax1& axis) {
        return axis.Direction().IsParallel(spindle.Direction(), 1e-6) &&
               gp_Lin(spindle).Distance(axis.Location()) < 1e-6;
    };
    switch (s.GetType()) {
    case GeomAbs_Plane:
        return s.Plane().Axis().Direction().IsParallel(spindle.Direction(), 1e-6);
    case GeomAbs_Cylinder:
        return onAxis(s.Cylinder().Axis());
    case GeomAbs_Cone:
        return onAxis(s.Cone().Axis());
    case GeomAbs_Torus:
        return onAxis(s.Torus().Axis());
    case GeomAbs_Sphere:
        return gp_Lin(spindle).Distance(s.Sphere().Location()) <= 1e-6;
    case GeomAbs_SurfaceOfRevolution:
        return onAxis(s.AxeOfRevolution());
    default:
        return false;
    }
}

/// The area a facet (in the frame) sweeps turning about the frame's Z axis, in (z, radius): at
/// each Z its slice runs from its nearest point to the axis out to its farthest. Both are convex
/// along Z, so samples are added until the chords between them are within a quarter of
/// `tolerance`, and the nearest is taken that much lower: the facets next to it then overlap it,
/// with no crack between. A facet of a curved face lies within `grow` of the face: its area is
/// grown by that in Z and towards the axis (its farthest is that of its corners, which are on
/// the face). An edge whose corners are at one radius and that
/// comes no nearer the axis than `grow` is a chord of a circle about the axis (where a face
/// meets a bore or a diameter), and is taken on that circle, not lowered or grown: its sag
/// would leave the bore or the diameter wavy. `bore`: the radius of the bore the facet's face opens
/// into, or 0. What reaches into it by no more than the facets' errors ends at it (#626). Empty for
/// a facet square to the axis.
std::vector<Vec2> sweptTriangle(std::array<gp_Pnt, 3> p, double tolerance, double grow,
                                double bore) {
    std::sort(p.begin(), p.end(), [](const gp_Pnt& a, const gp_Pnt& b) { return a.Z() < b.Z(); });
    const double z0 = p[0].Z(), z1 = p[1].Z(), z2 = p[2].Z();
    if (z2 - z0 < 1e-9) {
        return {};
    }
    const auto xyOf = [](const gp_Pnt& q) {
        return Vec2(q.X(), q.Y());
    };
    // Each edge (i, j): its radius when it is a chord at one radius, else negative.
    const auto chordRadius = [&](int i, int j) {
        const Vec2 a = xyOf(p[i]), b = xyOf(p[j]);
        if (std::abs(a.norm() - b.norm()) > 1e-6) {
            return -1.0;
        }
        const Vec2 ab = b - a;
        const double len2 = ab.squaredNorm();
        const double t = len2 > 0.0 ? std::clamp(-a.dot(ab) / len2, 0.0, 1.0) : 0.0;
        return (a + t * ab).norm() >= a.norm() - std::max(grow, 2e-3) ? a.norm() : -1.0;
    };
    const double r02 = chordRadius(0, 2), r01 = chordRadius(0, 1), r12 = chordRadius(1, 2);
    // The point at z on edge (i, j), on the circle when the edge is a chord of one.
    const auto on = [&](int i, int j, double chord, double z) {
        const double dz = p[j].Z() - p[i].Z();
        const double t = dz > 1e-12 ? std::clamp((z - p[i].Z()) / dz, 0.0, 1.0) : 0.0;
        const Vec2 q = xyOf(p[i]) + t * (xyOf(p[j]) - xyOf(p[i]));
        return chord >= 0.0 && q.norm() > 0.0 ? Vec2(q * (chord / q.norm())) : q;
    };
    const double lower = 0.25 * tolerance;
    const double errors = lower + 4.0 * tolerance; // lowered, grown and an edge's sag
    // The slice at z, on the piece below (`low`) or above the middle corner.
    const auto slice = [&](double z, bool low) {
        const double rbc = low ? r01 : r12;
        const Vec2 a = on(0, 2, r02, z);
        const Vec2 b = low ? on(0, 1, r01, z) : on(1, 2, rbc, z);
        // Each end lowered and grown unless it is on a circle.
        const double da = r02 >= 0.0 ? 0.0 : lower + grow;
        const double db = rbc >= 0.0 ? 0.0 : lower + grow;
        double nearest = std::min(a.norm() - da, b.norm() - db);
        const Vec2 ab = b - a;
        const double len2 = ab.squaredNorm();
        if (len2 > 0.0) {
            const double t = -a.dot(ab) / len2;
            if (t > 0.0 && t < 1.0) {
                nearest = std::min(nearest, (a + t * ab).norm() - lower - grow);
            }
        }
        if (nearest > bore - errors) {
            nearest = std::max(nearest, bore);
        }
        return Vec2(std::max(0.0, nearest), std::max(a.norm(), b.norm()));
    };
    struct Sample {
        double z;
        Vec2 range; ///< (nearest, farthest)
    };
    std::vector<Sample> samples;
    const auto refine = [&](auto&& self, const Sample& a, const Sample& b, bool low,
                            int depth) -> void {
        const double zm = 0.5 * (a.z + b.z);
        const Sample m{zm, slice(zm, low)};
        const Vec2 chord = 0.5 * (a.range + b.range);
        if (depth < 12 && (std::abs(chord.x() - m.range.x()) > 0.25 * tolerance ||
                           std::abs(chord.y() - m.range.y()) > 0.25 * tolerance)) {
            self(self, a, m, low, depth + 1);
            self(self, m, b, low, depth + 1);
            return;
        }
        samples.push_back(b);
    };
    for (const bool low : {true, false}) {
        const double a = low ? z0 : z1;
        const double b = low ? z1 : z2;
        if (b - a < 1e-12) {
            continue;
        }
        const Sample first{a, slice(a, low)};
        if (samples.empty()) {
            samples.push_back(first);
        }
        refine(refine, first, {b, slice(b, low)}, low, 0);
    }
    if (grow > 0.0) {
        samples.insert(samples.begin(), {samples.front().z - grow, samples.front().range});
        samples.push_back({samples.back().z + grow, samples.back().range});
    }
    // Counter-clockwise in (z, radius): the nearest along +Z, the farthest back.
    std::vector<Vec2> out;
    out.reserve(2 * samples.size());
    for (const Sample& s : samples) {
        out.emplace_back(s.z, s.range.x());
    }
    for (auto it = samples.rbegin(); it != samples.rend(); ++it) {
        out.emplace_back(it->z, it->range.y());
    }
    return out;
}

} // namespace

bool turnsAboutZ(const Model& model, const Transform3& toFrame) {
    const TopoDS_Shape moved =
        BRepBuilderAPI_Transform(model.impl().shape, trsfOf(toFrame), false).Shape();
    for (TopExp_Explorer faces(moved, TopAbs_FACE); faces.More(); faces.Next()) {
        if (!roundAboutZ(BRepAdaptor_Surface(TopoDS::Face(faces.Current())))) {
            return false;
        }
    }
    return true;
}

namespace {

/// axialEnvelope(), made anew.
geom2d::Regions makeEnvelope(const Model& model, const Transform3& toFrame, double curveTolerance) {
    geom2d::Regions all = axialProfile(model, toFrame, curveTolerance);
    if (turnsAboutZ(model, toFrame)) {
        return all;
    }
    // The part's silhouette turning about the axis (#386): at each Z, every radius at which some
    // angle meets the part. A radius whose whole circle is inside it shows in any plane (the one
    // above). Any other meets the part's surface, so it is where a face sweeps: a face the same
    // all round exactly in a plane through it, any other by the area its triangles sweep.
    const TopoDS_Shape moved =
        BRepBuilderAPI_Transform(BRepBuilderAPI_Copy(model.impl().shape, true, false).Shape(),
                                 trsfOf(toFrame), false)
            .Shape();
    BRepMesh_IncrementalMesh mesher(moved, curveTolerance, false, 0.35, true);
    std::vector<double> angles;
    geom2d::Regions swept;
    // The part's extent along Z: grown facets stop there.
    double zLow = std::numeric_limits<double>::infinity(), zHigh = -zLow;
    std::vector<double> bores; // the radii of the cylinders about the axis that are bores
    for (TopExp_Explorer ex(moved, TopAbs_FACE); ex.More(); ex.Next()) {
        const TopoDS_Face& face = TopoDS::Face(ex.Current());
        const BRepAdaptor_Surface s(face);
        if (s.GetType() == GeomAbs_Cylinder && roundAboutZ(s) &&
            (face.Orientation() == TopAbs_REVERSED) == s.Cylinder().Direct()) {
            bores.push_back(s.Cylinder().Radius());
        }
    }
    for (TopExp_Explorer ex(moved, TopAbs_FACE); ex.More(); ex.Next()) {
        const TopoDS_Face& face = TopoDS::Face(ex.Current());
        const BRepAdaptor_Surface s(face);
        if (roundAboutZ(s)) {
            if (s.GetType() == GeomAbs_Plane) {
                continue; // square to the axis: no area of its own
            }
            double u0 = 0.0, u1 = 0.0, v0 = 0.0, v1 = 0.0;
            BRepTools::UVBounds(face, u0, u1, v0, v1);
            if (s.GetType() != GeomAbs_Sphere && u1 - u0 >= 2.0 * kPi - 1e-6) {
                continue; // all round: in the plane above
            }
            const gp_Pnt mid = s.Value(0.5 * (u0 + u1), 0.5 * (v0 + v1));
            angles.push_back(std::atan2(mid.Y(), mid.X()));
            continue;
        }
        TopLoc_Location loc;
        const occ::handle<Poly_Triangulation>& tri = BRep_Tool::Triangulation(face, loc);
        if (tri.IsNull()) {
            throw Error(ErrorCode::Internal, "a face of the part could not be meshed");
        }
        const gp_Trsf at = loc.Transformation();
        // Facets of a curved face lie within about the mesh's deflection of it: twice that.
        const double grow = s.GetType() == GeomAbs_Plane ? 0.0 : 2.0 * curveTolerance;
        // A hole's wall that opens into a bore has its nearest corners on the bore.
        double nearest = std::numeric_limits<double>::infinity();
        for (int i = 1; i <= tri->NbNodes(); ++i) {
            const gp_Pnt q = tri->Node(i).Transformed(at);
            zLow = std::min(zLow, q.Z());
            zHigh = std::max(zHigh, q.Z());
            nearest = std::min(nearest, std::hypot(q.X(), q.Y()));
        }
        const auto opensInto = std::find_if(bores.begin(), bores.end(), [&](double radius) {
            return std::abs(radius - nearest) < 1e-6;
        });
        const double bore = opensInto != bores.end() ? *opensInto : 0.0;
        for (int i = 1; i <= tri->NbTriangles(); ++i) {
            int n1 = 0, n2 = 0, n3 = 0;
            tri->Triangle(i).Get(n1, n2, n3);
            const std::vector<Vec2> pts =
                sweptTriangle({tri->Node(n1).Transformed(at), tri->Node(n2).Transformed(at),
                               tri->Node(n3).Transformed(at)},
                              curveTolerance, grow, bore);
            if (pts.size() >= 3) {
                swept.push_back({geom2d::Polyline::fromPoints(pts, true), {}});
            }
        }
    }
    // One plane per angle, within half a degree.
    std::sort(angles.begin(), angles.end());
    double last = -10.0;
    for (const double angle : angles) {
        if (angle - last < degToRad(0.5) || std::abs(angle) < degToRad(0.5)) {
            continue;
        }
        last = angle;
        const Transform3 turned =
            Transform3(Eigen::AngleAxisd(-angle, Vec3::UnitZ()).toRotationMatrix()) * toFrame;
        for (geom2d::Region& r : axialProfile(model, turned, curveTolerance)) {
            zLow = std::min(zLow, r.bounds().min.x());
            zHigh = std::max(zHigh, r.bounds().max.x());
            swept.push_back(std::move(r));
        }
    }
    for (const geom2d::Region& r : all) {
        zLow = std::min(zLow, r.bounds().min.x());
        zHigh = std::max(zHigh, r.bounds().max.x());
    }
    // Each piece counter-clockwise (holes clockwise): together in one union, cut to the part's
    // extent along Z.
    all = geom2d::unite(all, swept, {curveTolerance});
    geom2d::Aabb2 reach;
    for (const auto& r : all) {
        reach.extend(r.bounds());
    }
    if (!all.empty()) {
        all = geom2d::intersect(
            all,
            {{geom2d::Polyline::rectangle(Vec2(zLow, -1.0), Vec2(zHigh, reach.max.y() + 1.0)), {}}},
            {curveTolerance});
    }
    // A hole across the axis leaves a gap around it in every plane. Turning does not reach in
    // there, so what is closed off from outside (open only to the axis) is filled.
    geom2d::Aabb2 box;
    for (const auto& r : all) {
        box.extend(r.bounds());
    }
    const double pad = 1.0;
    const geom2d::Regions around{
        {geom2d::Polyline::rectangle(Vec2(box.min.x() - pad, 0.0),
                                     Vec2(box.max.x() + pad, box.max.y() + pad)),
         {}}};
    geom2d::Regions closed;
    for (const geom2d::Region& gap : geom2d::subtract(around, all, {curveTolerance})) {
        const geom2d::Aabb2 b = gap.bounds();
        if (b.min.x() > box.min.x() - 0.5 * pad && b.max.x() < box.max.x() + 0.5 * pad &&
            b.max.y() < box.max.y() + 0.5 * pad) {
            closed.push_back(gap);
        }
    }
    return closed.empty() ? all : geom2d::unite(all, closed, {curveTolerance});
}

/// Frames a model's outline is kept in.
constexpr std::size_t kMaxOutlines = 32;

} // namespace

geom2d::Regions axialEnvelope(const Model& model, const Transform3& toFrame,
                              double curveTolerance) {
    std::array<double, 13> key{};
    for (int i = 0; i < 12; ++i) {
        key[static_cast<std::size_t>(i)] = toFrame.matrix()(i / 4, i % 4);
    }
    key[12] = curveTolerance;
    TurnedOutlines& kept = *model.impl().outlines;
    // Held while making it: another thread asking for the same outline waits for it.
    const std::lock_guard lock(kept.mutex);
    if (const auto it = kept.byFrame.find(key); it != kept.byFrame.end()) {
        return it->second;
    }
    geom2d::Regions made = makeEnvelope(model, toFrame, curveTolerance);
    if (kept.byFrame.size() >= kMaxOutlines) {
        kept.byFrame.clear();
    }
    return kept.byFrame.emplace(key, std::move(made)).first->second;
}

FaceOutline edgeLoops(const Model& model, const std::vector<int>& edgeIndices,
                      const Transform3& toFrame, double curveTolerance) {
    ShapeIndexMap edges;
    TopExp::MapShapes(model.impl().shape, TopAbs_EDGE, edges);
    const auto& m = toFrame.matrix();
    gp_Trsf trsf;
    trsf.SetValues(m(0, 0), m(0, 1), m(0, 2), m(0, 3), m(1, 0), m(1, 1), m(1, 2), m(1, 3), m(2, 0),
                   m(2, 1), m(2, 2), m(2, 3));
    struct Piece {
        TopoDS_Edge edge;
        gp_Pnt start;
        gp_Pnt end;
    };
    std::vector<Piece> pieces;
    double z = std::numeric_limits<double>::infinity();
    for (const int index : edgeIndices) {
        if (index < 1 || index > edges.Extent()) {
            throw Error(ErrorCode::InvalidArgument, "edge index out of range");
        }
        const TopoDS_Edge edge =
            TopoDS::Edge(BRepBuilderAPI_Transform(edges(index), trsf, true).Shape());
        Piece piece{edge, BRep_Tool::Pnt(TopExp::FirstVertex(edge, true)),
                    BRep_Tool::Pnt(TopExp::LastVertex(edge, true))};
        z = std::min({z, piece.start.Z(), piece.end.Z()});
        pieces.push_back(piece);
    }
    if (pieces.empty()) {
        throw Error(ErrorCode::InvalidArgument, "no edges");
    }
    // Chain the edges end to start (reversing them as needed) into closed loops, in plan view.
    const double joinTol = chainJoinTolerance(curveTolerance);
    auto near = [&](const gp_Pnt& a, const gp_Pnt& b) {
        return std::hypot(a.X() - b.X(), a.Y() - b.Y()) <= joinTol;
    };
    std::vector<geom2d::Polyline> loops;
    std::vector<bool> used(pieces.size(), false);
    for (std::size_t first = 0; first < pieces.size(); ++first) {
        if (used[first]) {
            continue;
        }
        used[first] = true;
        std::vector<geom2d::Vertex> vertices;
        appendEdge(pieces[first].edge, curveTolerance, vertices);
        const gp_Pnt loopStart = pieces[first].start;
        gp_Pnt end = pieces[first].end;
        while (!near(end, loopStart)) {
            bool found = false;
            for (std::size_t k = 0; k < pieces.size() && !found; ++k) {
                if (used[k]) {
                    continue;
                }
                if (near(pieces[k].start, end)) {
                    appendEdge(pieces[k].edge, curveTolerance, vertices);
                    end = pieces[k].end;
                    found = true;
                } else if (near(pieces[k].end, end)) {
                    appendEdge(TopoDS::Edge(pieces[k].edge.Reversed()), curveTolerance, vertices);
                    end = pieces[k].start;
                    found = true;
                }
                if (found) {
                    used[k] = true;
                }
            }
            if (!found) {
                // Name the gap: from where the chain stops to where it began.
                throw Error(ErrorCode::InvalidArgument,
                            fmt::format("the selected edges do not form closed loops: a gap "
                                        "from X{:.3f} Y{:.3f} to X{:.3f} Y{:.3f}",
                                        end.X(), end.Y(), loopStart.X(), loopStart.Y()));
            }
        }
        if (vertices.size() >= 2) {
            loops.emplace_back(std::move(vertices), true);
        }
    }
    return {geom2d::buildRegions(std::move(loops), curveTolerance), z};
}

std::vector<EdgeChain> edgeChains(const Model& model, const std::vector<int>& edgeIndices,
                                  const Transform3& toFrame, double curveTolerance) {
    ShapeIndexMap edges;
    TopExp::MapShapes(model.impl().shape, TopAbs_EDGE, edges);
    const auto& m = toFrame.matrix();
    gp_Trsf trsf;
    trsf.SetValues(m(0, 0), m(0, 1), m(0, 2), m(0, 3), m(1, 0), m(1, 1), m(1, 2), m(1, 3), m(2, 0),
                   m(2, 1), m(2, 2), m(2, 3));
    struct Piece {
        TopoDS_Edge edge;
        gp_Pnt start;
        gp_Pnt end;
        double low = 0.0; ///< Its lowest point along the frame's Z.
    };
    std::vector<Piece> pieces;
    for (const int index : edgeIndices) {
        if (index < 1 || index > edges.Extent()) {
            throw Error(ErrorCode::InvalidArgument, "edge index out of range");
        }
        const TopoDS_Edge edge =
            TopoDS::Edge(BRepBuilderAPI_Transform(edges(index), trsf, true).Shape());
        Piece piece{edge, BRep_Tool::Pnt(TopExp::FirstVertex(edge, true)),
                    BRep_Tool::Pnt(TopExp::LastVertex(edge, true))};
        piece.low = std::min(piece.start.Z(), piece.end.Z());
        BRepAdaptor_Curve curve(edge);
        GCPnts_QuasiUniformDeflection sampler(curve, curveTolerance);
        if (sampler.IsDone()) {
            for (int i = 1; i <= sampler.NbPoints(); ++i) {
                piece.low = std::min(piece.low, sampler.Value(i).Z());
            }
        }
        pieces.push_back(piece);
    }
    // Chained end to end in space (edges above one another stay apart), each chain as far as it
    // goes both ways from the edge it starts with.
    const double joinTol = chainJoinTolerance(curveTolerance);
    const auto near = [&](const gp_Pnt& a, const gp_Pnt& b) {
        return a.Distance(b) <= joinTol;
    };
    std::vector<bool> used(pieces.size(), false);
    std::vector<EdgeChain> out;
    for (std::size_t first = 0; first < pieces.size(); ++first) {
        if (used[first]) {
            continue;
        }
        used[first] = true;
        std::vector<std::pair<std::size_t, bool>> chain{{first, false}}; // (piece, reversed)
        gp_Pnt head = pieces[first].start;
        gp_Pnt tail = pieces[first].end;
        // A piece that goes on from `at`, and its far end; reversed when it runs into `at`.
        const auto extend = [&](const gp_Pnt& at, bool forward) {
            for (std::size_t k = 0; k < pieces.size(); ++k) {
                if (used[k]) {
                    continue;
                }
                const bool fromStart = near(pieces[k].start, at);
                if (!fromStart && !near(pieces[k].end, at)) {
                    continue;
                }
                used[k] = true;
                // Forward, a piece starting at `at` keeps its direction; backward, one ending
                // there does.
                const bool reversed = forward ? !fromStart : fromStart;
                if (forward) {
                    chain.emplace_back(k, reversed);
                    tail = fromStart ? pieces[k].end : pieces[k].start;
                } else {
                    chain.emplace(chain.begin(), k, reversed);
                    head = fromStart ? pieces[k].end : pieces[k].start;
                }
                return true;
            }
            return false;
        };
        while (!near(tail, head) && extend(tail, true)) {
        }
        while (!near(tail, head) && extend(head, false)) {
        }
        const bool closed = near(tail, head);
        std::vector<geom2d::Vertex> vertices;
        double low = std::numeric_limits<double>::infinity();
        for (const auto& [k, reversed] : chain) {
            appendEdge(reversed ? TopoDS::Edge(pieces[k].edge.Reversed()) : pieces[k].edge,
                       curveTolerance, vertices);
            low = std::min(low, pieces[k].low);
        }
        if (!closed) {
            vertices.push_back({xy(tail), 0.0});
        }
        // Edges along the frame's Z leave points on top of one another: one is enough.
        std::vector<geom2d::Vertex> plan;
        for (const geom2d::Vertex& v : vertices) {
            if (!plan.empty() && (v.p - plan.back().p).norm() <= 1e-9) {
                plan.back().bulge = v.bulge;
                continue;
            }
            plan.push_back(v);
        }
        if (closed && plan.size() > 1 && (plan.back().p - plan.front().p).norm() <= 1e-9) {
            plan.pop_back();
        }
        if (plan.size() < 2) {
            continue; // nothing across the frame's Z
        }
        out.push_back({geom2d::Polyline(std::move(plan), closed), low});
    }
    return out;
}

FaceOutline faceOutline(const Model& model, int faceIndex, const Transform3& toFrame,
                        double curveTolerance, bool keepOpenHoles) {
    ShapeIndexMap faces;
    TopExp::MapShapes(model.impl().shape, TopAbs_FACE, faces);
    if (faceIndex < 1 || faceIndex > faces.Extent()) {
        throw Error(ErrorCode::InvalidArgument, "face index out of range");
    }
    const auto& m = toFrame.matrix();
    gp_Trsf trsf;
    trsf.SetValues(m(0, 0), m(0, 1), m(0, 2), m(0, 3), m(1, 0), m(1, 1), m(1, 2), m(1, 3), m(2, 0),
                   m(2, 1), m(2, 2), m(2, 3));
    const TopoDS_Face face =
        TopoDS::Face(BRepBuilderAPI_Transform(faces(faceIndex), trsf, true).Shape());

    BRepAdaptor_Surface surf(face, true);
    if (surf.GetType() != GeomAbs_Plane) {
        throw Error(ErrorCode::InvalidArgument, "the selected face is not planar");
    }
    const gp_Pln pln = surf.Plane();
    if (std::abs(std::abs(pln.Axis().Direction().Z()) - 1.0) > 1e-9) {
        throw Error(ErrorCode::InvalidArgument,
                    "the selected face is not perpendicular to the tool axis");
    }

    // The plane's normal is the face's outside unless the face is reversed.
    const bool reversed = face.Orientation() == TopAbs_REVERSED;
    const bool up = (pln.Axis().Direction().Z() > 0.0) != reversed;

    // The inner loops of the model's face that open into the material side: a hole or a step
    // going on down from a floor (every face next to them lies below it), not an island.
    std::vector<bool> openHole;
    if (!keepOpenHoles) {
        const TopoDS_Face& original = TopoDS::Face(faces(faceIndex));
        const TopoDS_Wire outer = BRepTools::OuterWire(original);
        NCollection_IndexedDataMap<TopoDS_Shape, NCollection_List<TopoDS_Shape>,
                                   TopTools_ShapeMapHasher>
            edgeFaces;
        TopExp::MapShapesAndAncestors(model.impl().shape, TopAbs_EDGE, TopAbs_FACE, edgeFaces);
        const TopLoc_Location moved(trsf);
        const double z = pln.Location().Z();
        constexpr double kAbove = 1e-4;
        for (TopExp_Explorer wx(original, TopAbs_WIRE); wx.More(); wx.Next()) {
            bool open = !wx.Current().IsSame(outer);
            for (TopExp_Explorer ex(wx.Current(), TopAbs_EDGE); open && ex.More(); ex.Next()) {
                const int k = edgeFaces.FindIndex(ex.Current());
                if (k == 0) {
                    open = false;
                    break;
                }
                for (const TopoDS_Shape& next : edgeFaces(k)) {
                    if (next.IsSame(original)) {
                        continue;
                    }
                    Bnd_Box box;
                    BRepBndLib::AddOptimal(next.Moved(moved), box, false, false);
                    if (box.IsVoid()) {
                        open = false;
                        break;
                    }
                    double x0 = 0.0, y0 = 0.0, z0 = 0.0, x1 = 0.0, y1 = 0.0, z1 = 0.0;
                    box.Get(x0, y0, z0, x1, y1, z1);
                    if (up ? z1 > z + kAbove : z0 < z - kAbove) {
                        open = false;
                        break;
                    }
                }
            }
            openHole.push_back(open);
        }
    }

    // What comes up through the face's height: a boss standing in an open hole, next to none of
    // the hole's edges, is still in the tool's way.
    geom2d::Regions standing;
    if (std::ranges::find(openHole, true) != openHole.end()) {
        constexpr double kPast = 1e-3;
        try {
            standing = sectionShapeAtZ(model.impl().shape.Moved(TopLoc_Location(trsf)),
                                       pln.Location().Z() + (up ? kPast : -kPast), curveTolerance);
        } catch (const Error&) {
            openHole.clear(); // not known: every inner loop is kept out of
        }
    }

    std::vector<geom2d::Polyline> loops;
    std::size_t wireIndex = 0;
    for (TopExp_Explorer wx(face, TopAbs_WIRE); wx.More(); wx.Next(), ++wireIndex) {
        const TopoDS_Wire& wire = TopoDS::Wire(wx.Current());
        std::vector<geom2d::Vertex> vertices;
        for (BRepTools_WireExplorer wex(wire, face); wex.More(); wex.Next()) {
            appendEdge(wex.Current(), curveTolerance, vertices);
        }
        if (vertices.size() < 2) {
            continue;
        }
        geom2d::Polyline loop(std::move(vertices), true);
        if (wireIndex >= openHole.size() || !openHole[wireIndex]) {
            loops.push_back(std::move(loop));
            continue;
        }
        for (const geom2d::Region& r : standing) {
            if (std::ranges::any_of(r.outer.vertices(),
                                    [&](const geom2d::Vertex& v) { return loop.contains(v.p); })) {
                loops.push_back(r.outer);
            }
        }
    }
    return {geom2d::buildRegions(std::move(loops), curveTolerance), pln.Location().Z(), up};
}

std::vector<FloorSide> sidesFromFloor(const Model& model, int faceIndex, const Transform3& toFrame,
                                      double topZ) {
    constexpr double kAbout = 1e-4;
    ShapeIndexMap faces;
    TopExp::MapShapes(model.impl().shape, TopAbs_FACE, faces);
    if (faceIndex < 1 || faceIndex > faces.Extent()) {
        throw Error(ErrorCode::InvalidArgument, "face index out of range");
    }
    NCollection_IndexedDataMap<TopoDS_Shape, NCollection_List<TopoDS_Shape>,
                               TopTools_ShapeMapHasher>
        edgeFaces;
    TopExp::MapShapesAndAncestors(model.impl().shape, TopAbs_EDGE, TopAbs_FACE, edgeFaces);
    const auto& m = toFrame.matrix();
    gp_Trsf trsf;
    trsf.SetValues(m(0, 0), m(0, 1), m(0, 2), m(0, 3), m(1, 0), m(1, 1), m(1, 2), m(1, 3), m(2, 0),
                   m(2, 1), m(2, 2), m(2, 3));
    const TopLoc_Location moved(trsf);
    // The lowest and the highest point of a face along the frame's Z.
    const auto extent = [&](int face) {
        Bnd_Box box;
        BRepBndLib::AddOptimal(faces(face).Moved(moved), box, false, false);
        if (box.IsVoid()) {
            return std::pair{-std::numeric_limits<double>::infinity(),
                             std::numeric_limits<double>::infinity()};
        }
        double x0 = 0.0, y0 = 0.0, z0 = 0.0, x1 = 0.0, y1 = 0.0, z1 = 0.0;
        box.Get(x0, y0, z0, x1, y1, z1);
        return std::pair{z0, z1};
    };
    const double floorZ = extent(faceIndex).first;

    std::vector<FloorSide> sides;
    std::vector<char> seen(static_cast<std::size_t>(faces.Extent()) + 1, 0);
    seen[static_cast<std::size_t>(faceIndex)] = 1;
    std::vector<int> open{faceIndex};
    while (!open.empty()) {
        const int from = open.back();
        open.pop_back();
        for (TopExp_Explorer ex(faces(from), TopAbs_EDGE); ex.More(); ex.Next()) {
            const int k = edgeFaces.FindIndex(ex.Current());
            if (k == 0) {
                continue;
            }
            for (const TopoDS_Shape& next : edgeFaces(k)) {
                const int face = faces.FindIndex(next);
                if (face == 0 || seen[static_cast<std::size_t>(face)]) {
                    continue;
                }
                seen[static_cast<std::size_t>(face)] = 1;
                const auto [lo, hi] = extent(face);
                if (lo < floorZ - kAbout || hi > topZ + kAbout || hi - lo < kAbout) {
                    continue;
                }
                sides.push_back({face, hi});
                open.push_back(face);
            }
        }
    }
    return sides;
}

} // namespace ocam::cad
