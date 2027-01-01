// SPDX-FileCopyrightText: OxCAM contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#include "ocam/cad/SubShape.hpp"

#include "ModelImpl.hpp"
#include "ocam/cad/occt/ShapeAccess.hpp"

#include <ocam/foundation/Error.hpp>

#include <BRepAdaptor_Curve.hxx>
#include <BRepAdaptor_Surface.hxx>
#include <BRepClass3d_SolidClassifier.hxx>
#include <BRepGProp.hxx>
#include <BRepTools.hxx>
#include <BRepTools_WireExplorer.hxx>
#include <BRep_Builder.hxx>
#include <BRep_Tool.hxx>
#include <GProp_GProps.hxx>
#include <Geom2d_Curve.hxx>
#include <NCollection_Array1.hxx>
#include <NCollection_IndexedDataMap.hxx>
#include <NCollection_List.hxx>
#include <TopExp.hxx>
#include <TopExp_Explorer.hxx>
#include <TopTools_ShapeMapHasher.hxx>
#include <TopoDS.hxx>
#include <TopoDS_Compound.hxx>
#include <TopoDS_Edge.hxx>
#include <TopoDS_Face.hxx>
#include <TopoDS_Vertex.hxx>
#include <TopoDS_Wire.hxx>
#include <algorithm>
#include <array>
#include <cmath>
#include <functional>
#include <gp_Pnt.hxx>
#include <gp_Vec.hxx>
#include <limits>
#include <string>

namespace ocam::cad {
namespace {

ShapeIndexMap mapOf(const Model& model, SubShapeType type) {
    ShapeIndexMap map;
    TopExp::MapShapes(model.impl().shape,
                      type == SubShapeType::Face   ? TopAbs_FACE
                      : type == SubShapeType::Edge ? TopAbs_EDGE
                                                   : TopAbs_VERTEX,
                      map);
    return map;
}

Vec3 toVec(const gp_Dir& d) {
    return {d.X(), d.Y(), d.Z()};
}

// Direction vectors are compared up to sign (an axis has no preferred sense).
bool directionsMatch(const Vec3& a, const Vec3& b, double tol) {
    if (a.isZero() || b.isZero()) {
        return a.isZero() && b.isZero();
    }
    return std::abs(std::abs(a.dot(b)) - 1.0) <= tol;
}

ShapeSignature signatureOfShape(const TopoDS_Shape& shape, SubShapeType type) {
    ShapeSignature sig;
    if (type == SubShapeType::Vertex) {
        const gp_Pnt p = BRep_Tool::Pnt(TopoDS::Vertex(shape));
        sig.centroid = {p.X(), p.Y(), p.Z()};
        return sig;
    }
    GProp_GProps props;
    if (type == SubShapeType::Face) {
        const TopoDS_Face& face = TopoDS::Face(shape);
        BRepGProp::SurfaceProperties(face, props);
        BRepAdaptor_Surface surf(face, true);
        switch (surf.GetType()) {
        case GeomAbs_Plane:
            sig.direction = toVec(surf.Plane().Axis().Direction());
            break;
        case GeomAbs_Cylinder:
            sig.direction = toVec(surf.Cylinder().Axis().Direction());
            break;
        case GeomAbs_Cone:
            sig.direction = toVec(surf.Cone().Axis().Direction());
            break;
        default:
            break;
        }
    } else {
        const TopoDS_Edge& edge = TopoDS::Edge(shape);
        BRepGProp::LinearProperties(edge, props);
        BRepAdaptor_Curve curve(edge);
        if (curve.GetType() == GeomAbs_Line) {
            sig.direction = toVec(curve.Line().Direction());
        } else if (curve.GetType() == GeomAbs_Circle) {
            sig.direction = toVec(curve.Circle().Axis().Direction());
        }
    }
    const gp_Pnt c = props.CentreOfMass();
    sig.centroid = {c.X(), c.Y(), c.Z()};
    sig.measure = props.Mass();
    return sig;
}

// Lower is better; infinity when outside tolerance.
double mismatch(const ShapeSignature& a, const ShapeSignature& b, double tol) {
    const double distance = (a.centroid - b.centroid).norm();
    const double scale = std::max({std::abs(a.measure), std::abs(b.measure), 1.0});
    const double measureDiff = std::abs(a.measure - b.measure) / scale;
    if (distance > tol * std::max(1.0, std::sqrt(scale)) || measureDiff > tol ||
        !directionsMatch(a.direction, b.direction, tol)) {
        return std::numeric_limits<double>::infinity();
    }
    return distance + measureDiff;
}

} // namespace

SubShapeGeometry subShapeGeometry(const Model& model, SubShapeType type, int index) {
    const ShapeIndexMap map = mapOf(model, type);
    if (index < 1 || index > map.Extent()) {
        throw Error(ErrorCode::InvalidArgument, "sub-shape index out of range");
    }
    using Kind = SubShapeGeometry::Kind;
    SubShapeGeometry g;
    const TopoDS_Shape& shape = map(index);
    auto pt = [](const gp_Pnt& p) {
        return Vec3(p.X(), p.Y(), p.Z());
    };
    if (type == SubShapeType::Vertex) {
        g.point = pt(BRep_Tool::Pnt(TopoDS::Vertex(shape)));
        return g;
    }
    GProp_GProps props;
    if (type == SubShapeType::Face) {
        const TopoDS_Face& face = TopoDS::Face(shape);
        BRepGProp::SurfaceProperties(face, props);
        const Vec3 centroid = pt(props.CentreOfMass());
        g.point = centroid;
        BRepAdaptor_Surface surf(face, true);
        auto onAxis = [&](const gp_Ax1& axis) {
            const Vec3 o = pt(axis.Location());
            const Vec3 d = toVec(axis.Direction());
            g.direction = d;
            g.point = o + d.dot(centroid - o) * d;
        };
        switch (surf.GetType()) {
        case GeomAbs_Plane: {
            g.kind = Kind::Plane;
            Vec3 n = toVec(surf.Plane().Axis().Direction());
            g.direction = face.Orientation() == TopAbs_REVERSED ? Vec3(-n) : n;
            break;
        }
        case GeomAbs_Cylinder: {
            g.kind = Kind::Cylinder;
            const gp_Ax1 axis = surf.Cylinder().Axis();
            onAxis(axis);
            g.radius = surf.Cylinder().Radius();
            // V runs along the axis from its location.
            double u0 = 0.0, u1 = 0.0, v0 = 0.0, v1 = 0.0;
            BRepTools::UVBounds(face, u0, u1, v0, v1);
            const Vec3 o = pt(axis.Location());
            g.axisStart = o + g.direction * std::min(v0, v1);
            g.axisEnd = o + g.direction * std::max(v0, v1);
            g.startRadius = g.endRadius = g.radius;
            break;
        }
        case GeomAbs_Cone: {
            g.kind = Kind::Cone;
            const gp_Cone cone = surf.Cone();
            onAxis(cone.Axis());
            // The radius where the axis point lies along the cone.
            const Vec3 apex = pt(cone.Apex());
            g.radius = (g.point - apex).norm() * std::tan(std::abs(cone.SemiAngle()));
            // V runs along a generatrix: cos(semi-angle) of it along the axis.
            double u0 = 0.0, u1 = 0.0, v0 = 0.0, v1 = 0.0;
            BRepTools::UVBounds(face, u0, u1, v0, v1);
            const Vec3 o = pt(cone.Axis().Location());
            const double c = std::cos(cone.SemiAngle());
            g.axisStart = o + g.direction * std::min(v0 * c, v1 * c);
            g.axisEnd = o + g.direction * std::max(v0 * c, v1 * c);
            // Along a generatrix the radius grows by sin(semi-angle) from the reference radius.
            const double s = std::sin(cone.SemiAngle());
            g.startRadius = std::abs(cone.RefRadius() + std::min(v0, v1) * s);
            g.endRadius = std::abs(cone.RefRadius() + std::max(v0, v1) * s);
            break;
        }
        case GeomAbs_Sphere:
            g.kind = Kind::Sphere;
            g.point = pt(surf.Sphere().Location());
            g.radius = surf.Sphere().Radius();
            break;
        default:
            g.kind = Kind::Surface;
            break;
        }
        if (g.kind != Kind::Cylinder && g.kind != Kind::Cone) {
            g.axisStart = g.axisEnd = g.point;
        }
        return g;
    }
    const TopoDS_Edge& edge = TopoDS::Edge(shape);
    BRepGProp::LinearProperties(edge, props);
    g.point = pt(props.CentreOfMass());
    g.kind = Kind::Curve;
    if (BRep_Tool::Degenerated(edge)) {
        return g;
    }
    BRepAdaptor_Curve curve(edge);
    if (curve.GetType() == GeomAbs_Line) {
        g.kind = Kind::Line;
        g.direction = toVec(curve.Line().Direction());
        g.point = pt(curve.Value(0.5 * (curve.FirstParameter() + curve.LastParameter())));
    } else if (curve.GetType() == GeomAbs_Circle) {
        g.kind = Kind::Circle;
        g.point = pt(curve.Circle().Location());
        g.direction = toVec(curve.Circle().Axis().Direction());
        g.radius = curve.Circle().Radius();
    }
    return g;
}

int subShapeIndex(const Model& model, const TopoDS_Shape& subShape) {
    if (subShape.IsNull()) {
        return 0;
    }
    const TopAbs_ShapeEnum kind = subShape.ShapeType();
    if (kind != TopAbs_FACE && kind != TopAbs_EDGE && kind != TopAbs_VERTEX) {
        return 0;
    }
    ShapeIndexMap map;
    TopExp::MapShapes(model.impl().shape, kind, map);
    for (int i = 1; i <= map.Extent(); ++i) {
        if (map(i).TShape() == subShape.TShape()) {
            return i;
        }
    }
    return 0;
}

TopoDS_Shape subShapesCompound(const Model& model,
                               std::span<const std::pair<SubShapeType, int>> subShapes) {
    ShapeIndexMap faces;
    ShapeIndexMap edges;
    TopExp::MapShapes(model.impl().shape, TopAbs_FACE, faces);
    TopExp::MapShapes(model.impl().shape, TopAbs_EDGE, edges);
    TopoDS_Compound compound;
    BRep_Builder builder;
    builder.MakeCompound(compound);
    bool any = false;
    for (const auto& [type, index] : subShapes) {
        const ShapeIndexMap& map = type == SubShapeType::Face ? faces : edges;
        if (type == SubShapeType::Vertex || index < 1 || index > map.Extent()) {
            continue;
        }
        builder.Add(compound, map(index));
        any = true;
    }
    return any ? TopoDS_Shape(compound) : TopoDS_Shape();
}

int subShapeIn(const Model& from, SubShapeType type, int index, const Model& to) {
    const ShapeIndexMap map = mapOf(from, type);
    return index < 1 || index > map.Extent() ? 0 : mapOf(to, type).FindIndex(map(index));
}

int solidOf(const Model& model, SubShapeType type, int index) {
    const ShapeIndexMap map = mapOf(model, type);
    if (index < 1 || index > map.Extent()) {
        return 0;
    }
    ShapeIndexMap solids;
    TopExp::MapShapes(model.impl().shape, TopAbs_SOLID, solids);
    int found = 0;
    for (int i = 1; i <= solids.Extent(); ++i) {
        ShapeIndexMap own;
        TopExp::MapShapes(solids(i), map(index).ShapeType(), own);
        if (own.Contains(map(index))) {
            if (found != 0) {
                return 0;
            }
            found = i;
        }
    }
    return found;
}

int subShapeCount(const Model& model, SubShapeType type) {
    return mapOf(model, type).Extent();
}

ShapeSignature signatureOf(const Model& model, SubShapeType type, int index) {
    const ShapeIndexMap map = mapOf(model, type);
    if (index < 1 || index > map.Extent()) {
        throw Error(ErrorCode::InvalidArgument, "sub-shape index out of range");
    }
    return signatureOfShape(map(index), type);
}

namespace {

std::optional<int> matchIn(const ShapeIndexMap& map, SubShapeType type,
                           const ShapeSignature& signature, int hintIndex, double tolerance) {
    if (hintIndex >= 1 && hintIndex <= map.Extent() &&
        std::isfinite(mismatch(signatureOfShape(map(hintIndex), type), signature, tolerance))) {
        return hintIndex;
    }
    std::optional<int> best;
    double bestScore = std::numeric_limits<double>::infinity();
    for (int i = 1; i <= map.Extent(); ++i) {
        const double score = mismatch(signatureOfShape(map(i), type), signature, tolerance);
        if (score < bestScore) {
            bestScore = score;
            best = i;
        }
    }
    return best;
}

} // namespace

std::optional<int> matchSubShape(const Model& model, SubShapeType type,
                                 const ShapeSignature& signature, int hintIndex, double tolerance) {
    return matchIn(mapOf(model, type), type, signature, hintIndex, tolerance);
}

std::vector<std::optional<int>>
matchSubShapes(const Model& model, SubShapeType type,
               const std::vector<std::pair<ShapeSignature, int>>& wanted, double tolerance) {
    std::vector<std::optional<int>> out;
    if (wanted.empty()) {
        return out;
    }
    const ShapeIndexMap map = mapOf(model, type);
    out.reserve(wanted.size());
    for (const auto& [signature, hint] : wanted) {
        out.push_back(matchIn(map, type, signature, hint, tolerance));
    }
    return out;
}

std::vector<int> edgeLoopOf(const Model& model, int edgeIndex, const Vec3& axis) {
    const ShapeIndexMap edges = mapOf(model, SubShapeType::Edge);
    if (edgeIndex < 1 || edgeIndex > edges.Extent() || axis.isZero()) {
        return {edgeIndex};
    }
    const TopoDS_Shape& target = edges(edgeIndex);
    const Vec3 a = axis.normalized();
    for (TopExp_Explorer fx(model.impl().shape, TopAbs_FACE); fx.More(); fx.Next()) {
        const TopoDS_Face& face = TopoDS::Face(fx.Current());
        BRepAdaptor_Surface surf(face, true);
        if (surf.GetType() != GeomAbs_Plane ||
            std::abs(std::abs(toVec(surf.Plane().Axis().Direction()).dot(a)) - 1.0) > 1e-6) {
            continue;
        }
        for (TopExp_Explorer wx(face, TopAbs_WIRE); wx.More(); wx.Next()) {
            std::vector<int> loop;
            bool contains = false;
            for (TopExp_Explorer ex(wx.Current(), TopAbs_EDGE); ex.More(); ex.Next()) {
                const int index = edges.FindIndex(ex.Current());
                if (index > 0 && std::find(loop.begin(), loop.end(), index) == loop.end()) {
                    loop.push_back(index);
                }
                contains = contains || ex.Current().IsSame(target);
            }
            if (contains) {
                return loop;
            }
        }
    }
    return {edgeIndex};
}

bool isWallFace(const Model& model, int faceIndex, const Vec3& axis) {
    const ShapeIndexMap faces = mapOf(model, SubShapeType::Face);
    if (faceIndex < 1 || faceIndex > faces.Extent() || axis.isZero()) {
        return false;
    }
    const Vec3 a = axis.normalized();
    BRepAdaptor_Surface surf(TopoDS::Face(faces(faceIndex)), true);
    switch (surf.GetType()) {
    case GeomAbs_Plane:
        return std::abs(toVec(surf.Plane().Axis().Direction()).dot(a)) < 1e-6;
    case GeomAbs_Cylinder:
        return directionsMatch(toVec(surf.Cylinder().Axis().Direction()), a, 1e-6);
    case GeomAbs_SurfaceOfExtrusion:
        return directionsMatch(toVec(surf.Direction()), a, 1e-6);
    default:
        return false;
    }
}

std::vector<std::pair<Vec3, Vec3>> wallCourse(const Model& model, int faceIndex, const Vec3& axis) {
    const ShapeIndexMap faces = mapOf(model, SubShapeType::Face);
    if (faceIndex < 1 || faceIndex > faces.Extent() || axis.isZero()) {
        return {};
    }
    const Vec3 a = axis.normalized();
    const TopoDS_Face& face = TopoDS::Face(faces(faceIndex));
    const BRepAdaptor_Surface surf(face, true);
    double uMin = 0.0;
    double uMax = 0.0;
    double vMin = 0.0;
    double vMax = 0.0;
    BRepTools::UVBounds(face, uMin, uMax, vMin, vMax);
    const auto tangents = [&](double u, double v) {
        gp_Pnt p;
        gp_Vec du;
        gp_Vec dv;
        surf.D1(u, v, p, du, dv);
        return std::array<Vec3, 3>{Vec3(p.X(), p.Y(), p.Z()), Vec3(du.X(), du.Y(), du.Z()),
                                   Vec3(dv.X(), dv.Y(), dv.Z())};
    };
    // The parameter that goes up it.
    std::array<bool, 2> goesUp{true, true};
    for (const double i : {0.1, 0.5, 0.9}) {
        for (const double j : {0.1, 0.5, 0.9}) {
            const auto t = tangents(uMin + i * (uMax - uMin), vMin + j * (vMax - vMin));
            for (std::size_t k = 0; k < 2; ++k) {
                goesUp[k] = goesUp[k] && t[k + 1].cross(a).norm() < 1e-5 * t[k + 1].norm();
            }
        }
    }
    if (goesUp[0] == goesUp[1]) {
        return {};
    }
    using Point = std::pair<Vec3, Vec3>;
    const double from = goesUp[1] ? uMin : vMin;
    const double to = goesUp[1] ? uMax : vMax;
    const auto at = [&](double w) {
        const auto t =
            goesUp[1] ? tangents(w, 0.5 * (vMin + vMax)) : tangents(0.5 * (uMin + uMax), w);
        const Vec3 n = t[1].cross(t[2]);
        return Point{t[0], (face.Orientation() == TopAbs_REVERSED ? -1.0 : 1.0) * n.normalized()};
    };
    std::vector<Point> out{at(from)};
    const std::function<void(double, const Point&, double, const Point&, int)> add =
        [&](double w0, const Point& p0, double w1, const Point& p1, int depth) {
            const double w = 0.5 * (w0 + w1);
            const Point middle = at(w);
            double off = (middle.first - 0.5 * (p0.first + p1.first)).norm();
            bool bends =
                p0.second.dot(p1.second) < 1.0 - 1e-9 || middle.second.dot(p0.second) < 1.0 - 1e-9;
            // One that bends both ways can have its middle on the line.
            const Vec3 line = p1.first - p0.first;
            for (const double t : {0.25, 0.75}) {
                const Point q = at(w0 + t * (w1 - w0));
                const Vec3 fromStart = q.first - p0.first;
                const double along =
                    line.isZero() ? 0.0
                                  : std::clamp(fromStart.dot(line) / line.squaredNorm(), 0.0, 1.0);
                off = std::max(off, (fromStart - along * line).norm());
                bends = bends || q.second.dot(p0.second) < 1.0 - 1e-9;
            }
            if (depth < 12 && off > 1e-4 && bends) {
                add(w0, p0, w, middle, depth + 1);
                add(w, middle, w1, p1, depth + 1);
            } else if ((p1.first - out.back().first).norm() > 1e-6) {
                out.push_back(p1);
            }
        };
    constexpr int kParts = 32;
    std::vector<double> parts;
    for (int i = 0; i <= kParts; ++i) {
        parts.push_back(from + (to - from) * i / kParts);
    }
    // Between a spline's knots it is one smooth curve.
    NCollection_Array1<double> knots(
        1, (goesUp[1] ? surf.NbUIntervals(GeomAbs_CN) : surf.NbVIntervals(GeomAbs_CN)) + 1);
    goesUp[1] ? surf.UIntervals(knots, GeomAbs_CN) : surf.VIntervals(knots, GeomAbs_CN);
    const double same = 1e-9 * (to - from);
    for (const double k : knots) {
        if (std::ranges::none_of(parts, [&](double w) { return std::abs(w - k) < same; }) &&
            k > from && k < to) {
            parts.push_back(k);
        }
    }
    std::ranges::sort(parts);
    Point last = out.front();
    for (std::size_t i = 1; i < parts.size(); ++i) {
        const Point next = at(parts[i]);
        add(parts[i - 1], last, parts[i], next, 0);
        last = next;
    }
    return out;
}

bool isFloorFace(const Model& model, int faceIndex, const Vec3& axis) {
    const ShapeIndexMap faces = mapOf(model, SubShapeType::Face);
    if (faceIndex < 1 || faceIndex > faces.Extent() || axis.isZero()) {
        return false;
    }
    BRepAdaptor_Surface surf(TopoDS::Face(faces(faceIndex)), true);
    return surf.GetType() == GeomAbs_Plane &&
           directionsMatch(toVec(surf.Plane().Axis().Direction()), axis.normalized(), 1e-9);
}

std::vector<FloorWalls> floorWalls(const Model& model, const std::vector<int>& faceIndices,
                                   const Vec3& axis) {
    const ShapeIndexMap faces = mapOf(model, SubShapeType::Face);
    const ShapeIndexMap edges = mapOf(model, SubShapeType::Edge);
    NCollection_IndexedDataMap<TopoDS_Shape, NCollection_List<TopoDS_Shape>,
                               TopTools_ShapeMapHasher>
        edgeFaces;
    TopExp::MapShapesAndAncestors(model.impl().shape, TopAbs_EDGE, TopAbs_FACE, edgeFaces);
    const Vec3 up = axis.normalized();
    for (const int f : faceIndices) {
        if (!isFloorFace(model, f, axis)) {
            throw Error(ErrorCode::InvalidArgument, "the face is not flat across the tool axis");
        }
    }
    const auto facesUp = [&](int f) {
        const TopoDS_Face& face = TopoDS::Face(faces(f));
        gp_Pnt at;
        gp_Vec du, dv;
        BRepAdaptor_Surface(face, false).D1(0.0, 0.0, at, du, dv);
        const gp_Vec normal = du.Crossed(dv);
        const bool along = Vec3(normal.X(), normal.Y(), normal.Z()).dot(up) > 0.0;
        return along != (face.Orientation() == TopAbs_REVERSED);
    };
    // The faces on an edge, each once.
    const auto facesOn = [&](const TopoDS_Shape& edge) {
        std::vector<int> out;
        if (const int k = edgeFaces.FindIndex(edge); k > 0) {
            for (const TopoDS_Shape& face : edgeFaces(k)) {
                const int f = faces.FindIndex(face);
                if (f > 0 && std::find(out.begin(), out.end(), f) == out.end()) {
                    out.push_back(f);
                }
            }
        }
        return out;
    };
    // Whether `face` goes up from `edge`: the way into it there, square to the edge.
    const auto rises = [&](const TopoDS_Edge& edge, int f) {
        const TopoDS_Face& face = TopoDS::Face(faces(f));
        for (TopExp_Explorer ex(face, TopAbs_EDGE); ex.More(); ex.Next()) {
            if (!ex.Current().IsSame(edge)) {
                continue;
            }
            const TopoDS_Edge own = TopoDS::Edge(ex.Current()); // as the face runs it
            double t0 = 0.0, t1 = 0.0;
            const occ::handle<Geom2d_Curve> pcurve = BRep_Tool::CurveOnSurface(own, face, t0, t1);
            if (pcurve.IsNull()) {
                continue;
            }
            const double t = t0 + 0.5 * (t1 - t0);
            gp_Pnt at;
            gp_Vec tangent;
            BRepAdaptor_Curve(own).D1(t, at, tangent);
            const gp_Pnt2d uv = pcurve->Value(t);
            gp_Pnt on;
            gp_Vec du, dv;
            BRepAdaptor_Surface(face, false).D1(uv.X(), uv.Y(), on, du, dv);
            const gp_Vec normal = du.Crossed(dv);
            if (normal.Magnitude() < 1e-12 || tangent.Magnitude() < 1e-12) {
                continue;
            }
            // Seen along the surface's own normal the face lies on the left of an edge as its wire
            // runs in the face taken forward.
            gp_Vec into = normal.Crossed(tangent);
            const bool edgeBack = own.Orientation() == TopAbs_REVERSED;
            const bool faceBack = face.Orientation() == TopAbs_REVERSED;
            if (edgeBack != faceBack) {
                into.Reverse();
            }
            const double slope = Vec3(into.X(), into.Y(), into.Z()).normalized().dot(up);
            if (std::abs(slope) > 1e-3) {
                return slope > 0.0;
            }
            // Level where it starts (a fillet): where it goes from there.
            const double z = up.dot(Vec3(at.X(), at.Y(), at.Z()));
            double low = z, high = z;
            for (TopExp_Explorer all(face, TopAbs_EDGE); all.More(); all.Next()) {
                const TopoDS_Edge& e = TopoDS::Edge(all.Current());
                if (BRep_Tool::Degenerated(e)) {
                    continue;
                }
                const BRepAdaptor_Curve curve(e);
                for (int k = 0; k <= 8; ++k) {
                    const gp_Pnt p =
                        curve.Value(curve.FirstParameter() +
                                    (curve.LastParameter() - curve.FirstParameter()) * k / 8.0);
                    const double h = up.dot(Vec3(p.X(), p.Y(), p.Z()));
                    low = std::min(low, h);
                    high = std::max(high, h);
                }
            }
            return high - z > 1e-4 && high - z > z - low;
        }
        return false;
    };

    std::vector<FloorWalls> out;
    std::vector<char> taken(static_cast<std::size_t>(faces.Extent()) + 1, 0);
    std::vector<char> picked(static_cast<std::size_t>(faces.Extent()) + 1, 0);
    for (const int f : faceIndices) {
        picked[static_cast<std::size_t>(f)] = 1;
    }
    for (const int first : faceIndices) {
        if (taken[static_cast<std::size_t>(first)]) {
            continue;
        }
        taken[static_cast<std::size_t>(first)] = 1;
        const bool upward = facesUp(first);
        FloorWalls floor;
        floor.faces.push_back(first);
        std::vector<TopoDS_Edge> outline;
        for (std::size_t k = 0; k < floor.faces.size(); ++k) {
            for (TopExp_Explorer ex(faces(floor.faces[k]), TopAbs_EDGE); ex.More(); ex.Next()) {
                const TopoDS_Edge& edge = TopoDS::Edge(ex.Current());
                if (BRep_Tool::Degenerated(edge)) {
                    continue;
                }
                bool inside = false;
                for (const int f : facesOn(edge)) {
                    if (f == floor.faces[k] || !picked[static_cast<std::size_t>(f)] ||
                        facesUp(f) != upward) {
                        continue;
                    }
                    inside = true;
                    if (!taken[static_cast<std::size_t>(f)]) {
                        taken[static_cast<std::size_t>(f)] = 1;
                        floor.faces.push_back(f);
                    }
                }
                if (!inside) {
                    outline.push_back(edge);
                }
            }
        }
        // The outline's edges with a wall, joined at a vertex only these two of the outline meet
        // at.
        std::vector<std::size_t> wall;
        for (std::size_t i = 0; i < outline.size(); ++i) {
            const std::vector<int> on = facesOn(outline[i]);
            const bool rising = upward && std::any_of(on.begin(), on.end(), [&](int f) {
                                    return std::find(floor.faces.begin(), floor.faces.end(), f) ==
                                               floor.faces.end() &&
                                           rises(outline[i], f);
                                });
            if (rising) {
                wall.push_back(i);
            } else {
                floor.open = true;
            }
        }
        const auto ends = [&](std::size_t i) {
            TopoDS_Vertex v0, v1;
            TopExp::Vertices(outline[i], v0, v1);
            return std::array<TopoDS_Vertex, 2>{v0, v1};
        };
        const auto meetingAt = [&](const TopoDS_Vertex& v) {
            int n = 0;
            for (std::size_t i = 0; i < outline.size(); ++i) {
                for (const TopoDS_Vertex& e : ends(i)) {
                    n += e.IsSame(v) ? 1 : 0;
                }
            }
            return n;
        };
        std::vector<char> done(wall.size(), 0);
        for (std::size_t s = 0; s < wall.size(); ++s) {
            if (done[s]) {
                continue;
            }
            done[s] = 1;
            std::vector<std::size_t> run{s};
            for (std::size_t k = 0; k < run.size(); ++k) {
                for (const TopoDS_Vertex& v : ends(wall[run[k]])) {
                    if (meetingAt(v) != 2) {
                        continue;
                    }
                    for (std::size_t j = 0; j < wall.size(); ++j) {
                        const auto e = ends(wall[j]);
                        if (!done[j] && (e[0].IsSame(v) || e[1].IsSame(v))) {
                            done[j] = 1;
                            run.push_back(j);
                        }
                    }
                }
            }
            std::vector<int> indices;
            for (const std::size_t k : run) {
                indices.push_back(edges.FindIndex(outline[wall[k]]));
            }
            floor.runs.push_back(std::move(indices));
        }
        out.push_back(std::move(floor));
    }
    return out;
}

std::vector<std::vector<int>> wallFootEdges(const Model& model, const std::vector<int>& faceIndices,
                                            const Vec3& axis) {
    const ShapeIndexMap faces = mapOf(model, SubShapeType::Face);
    const ShapeIndexMap edges = mapOf(model, SubShapeType::Edge);
    const Vec3 a = axis.normalized();
    const auto along = [&](const gp_Pnt& p) {
        return a.dot(Vec3(p.X(), p.Y(), p.Z()));
    };
    constexpr double kTol = 1e-4;
    std::vector<int> foot;
    for (const int faceIndex : faceIndices) {
        if (!isWallFace(model, faceIndex, axis)) {
            throw Error(ErrorCode::InvalidArgument, "the face is not a wall along the tool axis");
        }
        const TopoDS_Shape& face = faces(faceIndex);
        double lowest = std::numeric_limits<double>::infinity();
        for (TopExp_Explorer vx(face, TopAbs_VERTEX); vx.More(); vx.Next()) {
            lowest = std::min(lowest, along(BRep_Tool::Pnt(TopoDS::Vertex(vx.Current()))));
        }
        for (TopExp_Explorer ex(face, TopAbs_EDGE); ex.More(); ex.Next()) {
            const TopoDS_Edge& edge = TopoDS::Edge(ex.Current());
            if (BRep_Tool::Degenerated(edge)) {
                continue;
            }
            const BRepAdaptor_Curve curve(edge);
            const double t0 = curve.FirstParameter(), t1 = curve.LastParameter();
            bool low = true;
            for (const double t : {t0, 0.5 * (t0 + t1), t1}) {
                low = low && std::abs(along(curve.Value(t)) - lowest) <= kTol;
            }
            const int index = edges.FindIndex(edge);
            if (low && index > 0 && std::find(foot.begin(), foot.end(), index) == foot.end()) {
                foot.push_back(index);
            }
        }
    }
    // Joined where they share a vertex.
    std::vector<int> group(foot.size());
    for (std::size_t i = 0; i < foot.size(); ++i) {
        group[i] = static_cast<int>(i);
    }
    const auto root = [&](int i) {
        while (group[i] != i) {
            i = group[i];
        }
        return i;
    };
    const auto ends = [&](int index) {
        TopoDS_Vertex v0, v1;
        TopExp::Vertices(TopoDS::Edge(edges(index)), v0, v1);
        return std::pair{v0, v1};
    };
    for (std::size_t i = 0; i < foot.size(); ++i) {
        const auto [a0, a1] = ends(foot[i]);
        for (std::size_t j = i + 1; j < foot.size(); ++j) {
            const auto [b0, b1] = ends(foot[j]);
            if (a0.IsSame(b0) || a0.IsSame(b1) || a1.IsSame(b0) || a1.IsSame(b1)) {
                group[root(static_cast<int>(j))] = root(static_cast<int>(i));
            }
        }
    }
    std::vector<std::vector<int>> out;
    std::vector<int> slot(foot.size(), -1);
    for (std::size_t i = 0; i < foot.size(); ++i) {
        const int r = root(static_cast<int>(i));
        if (slot[r] < 0) {
            slot[r] = static_cast<int>(out.size());
            out.emplace_back();
        }
        out[slot[r]].push_back(foot[i]);
    }
    return out;
}

std::vector<int> edgeLoopAround(const Model& model, int edgeIndex, const Vec3& axisPoint,
                                const Vec3& axisDirection, double tolerance) {
    const ShapeIndexMap edges = mapOf(model, SubShapeType::Edge);
    if (edgeIndex < 1 || edgeIndex > edges.Extent() || axisDirection.isZero()) {
        return {};
    }
    const TopoDS_Shape& target = edges(edgeIndex);
    const Vec3 a = axisDirection.normalized();
    NCollection_IndexedDataMap<TopoDS_Shape, NCollection_List<TopoDS_Shape>,
                               TopTools_ShapeMapHasher>
        around;
    TopExp::MapShapesAndAncestors(model.impl().shape, TopAbs_EDGE, TopAbs_FACE, around);
    const int at = around.FindIndex(target);
    if (at == 0) {
        return {};
    }
    for (const TopoDS_Shape& f : around(at)) {
        const TopoDS_Face& face = TopoDS::Face(f);
        BRepAdaptor_Surface surf(face, true);
        if (surf.GetType() != GeomAbs_Cylinder) {
            continue;
        }
        const gp_Ax1 ax = surf.Cylinder().Axis();
        const Vec3 loc(ax.Location().X(), ax.Location().Y(), ax.Location().Z());
        const Vec3 off = loc - axisPoint;
        if (!directionsMatch(toVec(ax.Direction()), a, 1e-6) ||
            (off - off.dot(a) * a).norm() > tolerance) {
            continue;
        }
        for (TopExp_Explorer wx(face, TopAbs_WIRE); wx.More(); wx.Next()) {
            // The wire's edges in order, without its seam (on the face twice) and poles.
            std::vector<TopoDS_Edge> wire;
            const auto add = [&](const TopoDS_Edge& e) {
                if (BRep_Tool::Degenerated(e) || BRep_Tool::IsClosed(e, face)) {
                    return;
                }
                if (std::none_of(wire.begin(), wire.end(),
                                 [&](const TopoDS_Edge& w) { return w.IsSame(e); })) {
                    wire.push_back(e);
                }
            };
            for (BRepTools_WireExplorer ex(TopoDS::Wire(wx.Current()), face); ex.More();
                 ex.Next()) {
                add(ex.Current());
            }
            for (TopExp_Explorer ex(wx.Current(), TopAbs_EDGE); ex.More(); ex.Next()) {
                add(TopoDS::Edge(ex.Current()));
            }
            const auto self = std::find_if(wire.begin(), wire.end(),
                                           [&](const TopoDS_Edge& w) { return w.IsSame(target); });
            if (self == wire.end()) {
                continue;
            }
            // Without the seam a wire may fall apart (a face cut all round by an endless groove
            // holds the end of the part and the groove's rim): the edges joined to the one
            // clicked, end to end.
            const std::size_t n = wire.size();
            std::vector<std::pair<TopoDS_Vertex, TopoDS_Vertex>> ends(n);
            for (std::size_t k = 0; k < n; ++k) {
                TopExp::Vertices(wire[k], ends[k].first, ends[k].second);
            }
            const auto meet = [&](std::size_t i, std::size_t j) {
                for (const TopoDS_Vertex* u : {&ends[i].first, &ends[i].second}) {
                    for (const TopoDS_Vertex* v : {&ends[j].first, &ends[j].second}) {
                        if (!u->IsNull() && !v->IsNull() && u->IsSame(*v)) {
                            return true;
                        }
                    }
                }
                return false;
            };
            std::vector<char> joined(n, 0);
            joined[static_cast<std::size_t>(self - wire.begin())] = 1;
            for (bool grew = true; grew;) {
                grew = false;
                for (std::size_t i = 0; i < n; ++i) {
                    for (std::size_t j = 0; j < n && !joined[i]; ++j) {
                        if (joined[j] && meet(i, j)) {
                            joined[i] = 1;
                            grew = true;
                        }
                    }
                }
            }
            std::vector<int> loop;
            for (std::size_t k = 0; k < n; ++k) {
                const int index = edges.FindIndex(wire[k]);
                if (joined[k] && index > 0) {
                    loop.push_back(index);
                }
            }
            return loop;
        }
    }
    return {};
}

std::vector<std::vector<int>> faceEdgeLoops(const Model& model, int faceIndex) {
    const ShapeIndexMap faces = mapOf(model, SubShapeType::Face);
    if (faceIndex < 1 || faceIndex > faces.Extent()) {
        throw Error(ErrorCode::InvalidArgument,
                    "face " + std::to_string(faceIndex) + " is out of range");
    }
    const ShapeIndexMap edges = mapOf(model, SubShapeType::Edge);
    const TopoDS_Face& face = TopoDS::Face(faces(faceIndex));
    std::vector<std::vector<int>> loops;
    const TopoDS_Wire outer = BRepTools::OuterWire(face);
    const auto addWire = [&](const TopoDS_Shape& wire) {
        std::vector<int> loop;
        const auto add = [&](const TopoDS_Edge& edge) {
            if (BRep_Tool::Degenerated(edge)) {
                return; // a pole: no edge one can see or pick
            }
            const int index = edges.FindIndex(edge);
            if (index > 0 && std::find(loop.begin(), loop.end(), index) == loop.end()) {
                loop.push_back(index);
            }
        };
        // In the wire's order, one edge after the next; then any the walk did not reach (a wire
        // that does not close).
        for (BRepTools_WireExplorer ex(TopoDS::Wire(wire), face); ex.More(); ex.Next()) {
            add(ex.Current());
        }
        for (TopExp_Explorer ex(wire, TopAbs_EDGE); ex.More(); ex.Next()) {
            add(TopoDS::Edge(ex.Current()));
        }
        if (!loop.empty()) {
            loops.push_back(std::move(loop));
        }
    };
    if (!outer.IsNull()) {
        addWire(outer);
    }
    for (TopExp_Explorer wx(face, TopAbs_WIRE); wx.More(); wx.Next()) {
        if (outer.IsNull() || !wx.Current().IsSame(outer)) {
            addWire(wx.Current());
        }
    }
    return loops;
}

std::vector<int> faceEdges(const Model& model, int faceIndex) {
    std::vector<int> out;
    for (const std::vector<int>& loop : faceEdgeLoops(model, faceIndex)) {
        for (const int e : loop) {
            if (std::find(out.begin(), out.end(), e) == out.end()) {
                out.push_back(e);
            }
        }
    }
    return out;
}

std::pair<int, int> edgeVertices(const Model& model, int edgeIndex) {
    const ShapeIndexMap edges = mapOf(model, SubShapeType::Edge);
    if (edgeIndex < 1 || edgeIndex > edges.Extent()) {
        return {0, 0};
    }
    const ShapeIndexMap vertices = mapOf(model, SubShapeType::Vertex);
    TopoDS_Vertex first;
    TopoDS_Vertex last;
    TopExp::Vertices(TopoDS::Edge(edges(edgeIndex)), first, last);
    if (first.IsNull() || last.IsNull()) {
        return {0, 0};
    }
    const int a = vertices.FindIndex(first);
    const int b = vertices.FindIndex(last);
    return {std::min(a, b), std::max(a, b)};
}

std::pair<double, double> subShapeExtent(const Model& model, SubShapeType type, int index,
                                         const Vec3& direction) {
    const ShapeIndexMap map = mapOf(model, type);
    if (index < 1 || index > map.Extent()) {
        throw Error(ErrorCode::InvalidArgument, "sub-shape index out of range");
    }
    const TopoDS_Shape& shape = map(index);
    // A face is measured by its boundary, which holds its extremes only when it is flat.
    if (type == SubShapeType::Face &&
        BRepAdaptor_Surface(TopoDS::Face(shape)).GetType() != GeomAbs_Plane) {
        throw Error(ErrorCode::InvalidArgument, "the extent of a face that is not flat is not "
                                                "measured");
    }
    double lo = std::numeric_limits<double>::infinity();
    double hi = -lo;
    const auto take = [&](const gp_Pnt& p) {
        const double at = p.X() * direction.x() + p.Y() * direction.y() + p.Z() * direction.z();
        lo = std::min(lo, at);
        hi = std::max(hi, at);
    };
    for (TopExp_Explorer v(shape, TopAbs_VERTEX); v.More(); v.Next()) {
        take(BRep_Tool::Pnt(TopoDS::Vertex(v.Current())));
    }
    for (TopExp_Explorer e(shape, TopAbs_EDGE); e.More(); e.Next()) {
        const TopoDS_Edge& edge = TopoDS::Edge(e.Current());
        if (BRep_Tool::Degenerated(edge)) {
            continue;
        }
        const BRepAdaptor_Curve curve(edge);
        if (curve.GetType() == GeomAbs_Line) {
            continue; // its ends are vertices
        }
        constexpr int kSamples = 64;
        for (int i = 0; i <= kSamples; ++i) {
            take(curve.Value(curve.FirstParameter() +
                             (curve.LastParameter() - curve.FirstParameter()) * i / kSamples));
        }
    }
    if (lo > hi) {
        throw Error(ErrorCode::InvalidArgument, "the sub-shape has no points");
    }
    return {lo, hi};
}

std::vector<int> facesAround(const Model& model, SubShapeType type, int index) {
    if (type == SubShapeType::Face) {
        return index >= 1 && index <= subShapeCount(model, type) ? std::vector<int>{index}
                                                                 : std::vector<int>{};
    }
    const ShapeIndexMap shapes = mapOf(model, type);
    if (index < 1 || index > shapes.Extent()) {
        return {};
    }
    const ShapeIndexMap faces = mapOf(model, SubShapeType::Face);
    NCollection_IndexedDataMap<TopoDS_Shape, NCollection_List<TopoDS_Shape>,
                               TopTools_ShapeMapHasher>
        around;
    TopExp::MapShapesAndAncestors(model.impl().shape,
                                  type == SubShapeType::Edge ? TopAbs_EDGE : TopAbs_VERTEX,
                                  TopAbs_FACE, around);
    std::vector<int> out;
    const int at = around.FindIndex(shapes(index));
    if (at == 0) {
        return out;
    }
    for (const TopoDS_Shape& face : around(at)) {
        const int f = faces.FindIndex(face);
        if (f > 0 && std::find(out.begin(), out.end(), f) == out.end()) {
            out.push_back(f);
        }
    }
    return out;
}

bool edgeAcross(const Model& model, int edgeIndex, const Vec3& axisIn, double tolerance) {
    const ShapeIndexMap edges = mapOf(model, SubShapeType::Edge);
    if (edgeIndex < 1 || edgeIndex > edges.Extent()) {
        return false;
    }
    const TopoDS_Edge& edge = TopoDS::Edge(edges(edgeIndex));
    if (BRep_Tool::Degenerated(edge)) {
        return false;
    }
    const Vec3 axis = axisIn.normalized();
    const BRepAdaptor_Curve curve(edge);
    const double t0 = curve.FirstParameter();
    const double t1 = curve.LastParameter();
    double lo = std::numeric_limits<double>::infinity();
    double hi = -lo;
    constexpr int kSamples = 16;
    for (int k = 0; k <= kSamples; ++k) {
        const gp_Pnt p = curve.Value(t0 + (t1 - t0) * k / kSamples);
        const double h = axis.dot(Vec3(p.X(), p.Y(), p.Z()));
        lo = std::min(lo, h);
        hi = std::max(hi, h);
    }
    return hi - lo <= tolerance;
}

bool containsPoint(const Model& model, const Vec3& point, double tolerance) {
    const gp_Pnt p(point.x(), point.y(), point.z());
    for (TopExp_Explorer ex(model.impl().shape, TopAbs_SOLID); ex.More(); ex.Next()) {
        BRepClass3d_SolidClassifier classifier(ex.Current(), p, tolerance);
        if (classifier.State() == TopAbs_IN) {
            return true;
        }
    }
    return false;
}

} // namespace ocam::cad
