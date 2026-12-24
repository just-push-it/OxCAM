// SPDX-FileCopyrightText: OxCAM contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#include "ModelImpl.hpp"

#include <BRepAdaptor_Surface.hxx>
#include <BRepBndLib.hxx>
#include <BRepBuilderAPI_Copy.hxx>
#include <BRepMesh_IncrementalMesh.hxx>
#include <BRepTopAdaptor_FClass2d.hxx>
#include <BRep_Tool.hxx>
#include <Bnd_Box.hxx>
#include <ElSLib.hxx>
#include <Poly_Triangulation.hxx>
#include <Precision.hxx>
#include <Standard_Failure.hxx>
#include <TopExp_Explorer.hxx>
#include <TopLoc_Location.hxx>
#include <TopoDS.hxx>
#include <algorithm>
#include <array>
#include <cmath>
#include <functional>
#include <limits>
#include <mutex>
#include <utility>
#include <vector>

namespace ocam::cad {
namespace {

/// The mesh the measuring starts from [mm]: its points are on the faces, which reach at most about
/// this much further.
constexpr double kDeflection = 0.01;
/// Faces whose points end this far inside the part's furthest point are not what gives its size:
/// well past the deflection, which the mesher keeps only about.
constexpr double kReach = 10.0 * kDeflection;
/// No point of a face is further out than this past the furthest of its mesh's points.
constexpr double kPast = 3.0 * kDeflection;
/// Turned axes kept per model.
constexpr std::size_t kMaxTurned = 256;

Vec3 vec(const gp_XYZ& p) {
    return {p.X(), p.Y(), p.Z()};
}

/// The faces of a meshed copy of `shape` (meshing writes on the shape), with their mesh's points.
std::vector<MeasuredFace> meshedFaces(const TopoDS_Shape& shape) {
    const TopoDS_Shape copy = BRepBuilderAPI_Copy(shape, true, false).Shape();
    const BRepMesh_IncrementalMesh mesher(copy, kDeflection, false, 0.35, true);
    std::vector<MeasuredFace> out;
    for (TopExp_Explorer ex(copy, TopAbs_FACE); ex.More(); ex.Next()) {
        MeasuredFace& f = out.emplace_back();
        f.face = TopoDS::Face(ex.Current());
        TopLoc_Location loc;
        const occ::handle<Poly_Triangulation>& mesh = BRep_Tool::Triangulation(f.face, loc);
        if (mesh.IsNull()) {
            continue;
        }
        const gp_Trsf placed = loc.Transformation();
        for (int i = 1; i <= mesh->NbNodes(); ++i) {
            f.points.push_back(vec(mesh->Node(i).Transformed(placed).XYZ()));
            if (mesh->HasUVNodes()) {
                const gp_Pnt2d uv = mesh->UVNode(i);
                f.uv.emplace_back(uv.X(), uv.Y());
            }
        }
    }
    return out;
}

/// The box of `shape` turned by `turn`, from OpenCASCADE. For edges and vertices: of a trimmed
/// curved face it can miss a high spot, or take one the trimming left out.
geom3d::Aabb3 kernelBounds(const TopoDS_Shape& shape, const gp_Trsf& turn) {
    geom3d::Aabb3 out;
    try {
        Bnd_Box box;
        BRepBndLib::AddOptimal(shape.Moved(TopLoc_Location(turn)), box, false, false);
        if (!box.IsVoid()) {
            double x0 = 0, y0 = 0, z0 = 0, x1 = 0, y1 = 0, z1 = 0;
            box.Get(x0, y0, z0, x1, y1, z1);
            out.extend(Vec3(x0, y0, z0));
            out.extend(Vec3(x1, y1, z1));
        }
    } catch (const Standard_Failure&) {
        // not measured: the points of its face are
    }
    return out;
}

/// Whether the furthest point of any part of the surface is on that part's edges: it is made of
/// straight lines.
bool ruled(const BRepAdaptor_Surface& surface) {
    const GeomAbs_SurfaceType type = surface.GetType();
    return type == GeomAbs_Plane || type == GeomAbs_Cylinder || type == GeomAbs_Cone ||
           type == GeomAbs_SurfaceOfExtrusion;
}

/// From `at` uphill along `direction` to where the surface is level, by Levenberg's method,
/// or along the end of the surface's own range where that stops it. Changes `at`. False when it
/// gets nowhere level, as where the surface comes to a point.
bool climb(const BRepAdaptor_Surface& surface, const Vec3& direction, Vec2& at) {
    const auto inRange = [&](Vec2 p) {
        if (!surface.IsUPeriodic()) {
            p.x() = std::clamp(p.x(), surface.FirstUParameter(), surface.LastUParameter());
        }
        if (!surface.IsVPeriodic()) {
            p.y() = std::clamp(p.y(), surface.FirstVParameter(), surface.LastVParameter());
        }
        return p;
    };
    double damping = 1e-3;
    for (int step = 0; step < 60 && damping < 1e12; ++step) {
        gp_Pnt p;
        gp_Vec du, dv, duu, dvv, duv;
        surface.D2(at.x(), at.y(), p, du, dv, duu, dvv, duv);
        Vec2 slope(direction.dot(vec(du.XYZ())), direction.dot(vec(dv.XYZ())));
        const Vec2 metric(std::max(du.SquareMagnitude(), 1e-12),
                          std::max(dv.SquareMagnitude(), 1e-12));
        Eigen::Matrix2d bend;
        bend << -direction.dot(vec(duu.XYZ())), -direction.dot(vec(duv.XYZ())),
            -direction.dot(vec(duv.XYZ())), -direction.dot(vec(dvv.XYZ()));
        // Uphill is past the end of the range: along it only.
        for (int k = 0; k < 2; ++k) {
            Vec2 on = at;
            on[k] += slope[k];
            if (slope[k] != 0.0 && inRange(on)[k] == at[k]) {
                slope[k] = 0.0;
                bend(0, 1) = bend(1, 0) = 0.0;
                bend(k, k) = metric[k];
            }
        }
        // Level to the last digits: |slope| is a sine.
        if ((slope.array() / metric.array().sqrt()).abs().maxCoeff() < 1e-8) {
            return true;
        }
        bend.diagonal() += damping * metric;
        const double height = direction.dot(vec(p.XYZ()));
        const bool peak = bend(0, 0) > 0.0 && bend.determinant() > 0.0;
        const Vec2 next = peak ? inRange(at + bend.inverse() * slope) : at;
        const double there = direction.dot(vec(surface.Value(next.x(), next.y()).XYZ()));
        if (peak && there > height) {
            at = next;
            damping = std::max(damping * 0.1, 1e-15);
        } else if (peak && there >= height - 1e-13 * (1.0 + std::abs(height))) {
            at = next;
            return true; // no higher than rounding can tell
        } else {
            damping *= 10.0;
        }
    }
    return false;
}

/// How far the inside of a curved face reaches along `direction`: the high points of its surface
/// near the highest of its mesh's points, `top`, that are on the face. -inf when there are none:
/// its furthest point is on an edge. Where the search gets nowhere, past `top` by the deflection.
double insideReach(const MeasuredFace& f, const BRepAdaptor_Surface& surface,
                   const BRepTopAdaptor_FClass2d& onFace, const Vec3& direction, double top) {
    double out = -std::numeric_limits<double>::infinity();
    const auto inside = [&](const Vec2& at) {
        return onFace.Perform(gp_Pnt2d(at.x(), at.y())) != TopAbs_OUT;
    };
    if (surface.GetType() == GeomAbs_Sphere) {
        const gp_Sphere sphere = surface.Sphere();
        const Vec3 highest = vec(sphere.Location().XYZ()) + sphere.Radius() * direction;
        Vec2 at;
        ElSLib::Parameters(sphere, gp_Pnt(highest.x(), highest.y(), highest.z()), at.x(), at.y());
        return inside(at) ? direction.dot(highest) : out;
    }
    if (f.uv.size() != f.points.size()) {
        return top + kDeflection;
    }
    std::vector<std::pair<double, std::size_t>> starts;
    geom3d::Aabb3 box;
    for (std::size_t i = 0; i < f.points.size(); ++i) {
        box.extend(f.points[i]);
        if (const double h = direction.dot(f.points[i]); h > top - 2.0 * kDeflection) {
            starts.emplace_back(h, i);
        }
    }
    std::ranges::sort(starts, std::greater<>());
    // One start for each high spot: a twentieth of the face apart, a dozen at most.
    const double apart = 0.05 * box.size().norm();
    std::vector<Vec3> used;
    for (const auto& [height, i] : starts) {
        const Vec3& from = f.points[i];
        if (std::ranges::any_of(used, [&](const Vec3& u) { return (u - from).norm() < apart; })) {
            continue;
        }
        if (used.size() == 12) {
            break;
        }
        used.push_back(from);
        Vec2 at = f.uv[i];
        const bool level = climb(surface, direction, at);
        const double reach = direction.dot(vec(surface.Value(at.x(), at.y()).XYZ()));
        if (inside(at)) {
            out = std::max(out, level ? reach : top + kDeflection);
        } else if (!level && reach <= top + kPast) {
            out = std::max(out, top + kDeflection);
        }
        // Else off the face, and higher than it goes where not level: over its edge and up the rest
        // of its surface, which can rise without end. The face's furthest point is on that edge.
    }
    return out;
}

/// The box of the outermost face `f`, whose points have the box `points`, along `axes`.
geom3d::Aabb3 faceBounds(const MeasuredFace& f, const geom3d::Aabb3& points, const Mat3& axes,
                         const gp_Trsf& turn) {
    geom3d::Aabb3 out;
    if (points.isEmpty()) {
        return kernelBounds(f.face, turn); // a face without a mesh
    }
    for (TopExp_Explorer ex(f.face, TopAbs_EDGE); ex.More(); ex.Next()) {
        out.extend(kernelBounds(ex.Current(), turn));
    }
    try {
        const BRepAdaptor_Surface surface(f.face, false);
        if (!ruled(surface)) {
            const BRepTopAdaptor_FClass2d onFace(f.face, Precision::PConfusion());
            for (int k = 0; k < 3; ++k) {
                const Vec3 up = axes.col(k);
                out.max[k] =
                    std::max(out.max[k], insideReach(f, surface, onFace, up, points.max[k]));
                out.min[k] =
                    std::min(out.min[k], -insideReach(f, surface, onFace, -up, -points.min[k]));
            }
        }
    } catch (const Standard_Failure&) {
        // its points decide, below
    }
    // Checked against its points: short of them something was missed, and further past them than
    // the mesh allows something was measured that is not the face. Then it is taken to reach the
    // deflection past them.
    const auto checked = [](double measured, double point) {
        return measured > point - 1e-6 && measured < point + kPast ? std::max(measured, point)
                                                                   : point + kDeflection;
    };
    for (int k = 0; k < 3; ++k) {
        out.max[k] = checked(out.max[k], points.max[k]);
        out.min[k] = -checked(-out.min[k], -points.min[k]);
    }
    return out;
}

geom3d::Aabb3 measure(const TopoDS_Shape& shape, const std::vector<MeasuredFace>& faces,
                      const Mat3& axes) {
    const Mat3 toAxes = axes.transpose();
    std::vector<geom3d::Aabb3> points(faces.size());
    geom3d::Aabb3 meshed;
    for (std::size_t i = 0; i < faces.size(); ++i) {
        for (const Vec3& p : faces[i].points) {
            points[i].extend(toAxes * p);
        }
        meshed.extend(points[i]);
    }
    gp_Trsf turn;
    turn.SetValues(toAxes(0, 0), toAxes(0, 1), toAxes(0, 2), 0.0, toAxes(1, 0), toAxes(1, 1),
                   toAxes(1, 2), 0.0, toAxes(2, 0), toAxes(2, 1), toAxes(2, 2), 0.0);
    geom3d::Aabb3 out;
    for (std::size_t i = 0; i < faces.size(); ++i) {
        const geom3d::Aabb3& own = points[i];
        if (own.isEmpty() || (own.min.array() < meshed.min.array() + kReach).any() ||
            (own.max.array() > meshed.max.array() - kReach).any()) {
            out.extend(faceBounds(faces[i], own, axes, turn));
        }
    }
    // Edges on no face (wires), and vertices on no edge.
    for (TopExp_Explorer ex(shape, TopAbs_EDGE, TopAbs_FACE); ex.More(); ex.Next()) {
        out.extend(kernelBounds(ex.Current(), turn));
    }
    for (TopExp_Explorer ex(shape, TopAbs_VERTEX, TopAbs_EDGE); ex.More(); ex.Next()) {
        out.extend(kernelBounds(ex.Current(), turn));
    }
    return out;
}

} // namespace

geom3d::Aabb3 Model::bounds(const Mat3& axes) const {
    std::array<double, 9> key{};
    std::copy_n(axes.data(), 9, key.begin());
    TurnedBounds& cache = *impl_->turned;
    // Held while measuring: another thread asking for the same axes waits for them.
    const std::lock_guard lock(cache.mutex);
    if (const auto it = cache.byAxes.find(key); it != cache.byAxes.end()) {
        return it->second;
    }
    if (cache.faces.empty()) {
        cache.faces = meshedFaces(impl_->shape);
    }
    const geom3d::Aabb3 made = measure(impl_->shape, cache.faces, axes);
    if (cache.byAxes.size() >= kMaxTurned) {
        cache.byAxes.clear();
    }
    cache.byAxes.emplace(key, made);
    return made;
}

} // namespace ocam::cad
