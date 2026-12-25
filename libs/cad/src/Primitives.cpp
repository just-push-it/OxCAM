// SPDX-FileCopyrightText: OxCAM contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#include "ocam/cad/Primitives.hpp"

#include "ocam/cad/occt/ShapeAccess.hpp"

#include <ocam/foundation/Error.hpp>

#include <BRepAlgoAPI_Cut.hxx>
#include <BRepBuilderAPI_MakeEdge.hxx>
#include <BRepBuilderAPI_MakeFace.hxx>
#include <BRepBuilderAPI_MakePolygon.hxx>
#include <BRepBuilderAPI_MakeWire.hxx>
#include <BRepPrimAPI_MakeBox.hxx>
#include <BRepPrimAPI_MakeCylinder.hxx>
#include <BRepPrimAPI_MakePrism.hxx>
#include <GC_MakeArcOfCircle.hxx>
#include <gp_Ax2.hxx>

namespace ocam::cad {

Model boxSolid(const Vec3& min, const Vec3& size) {
    return modelFromShape(
        BRepPrimAPI_MakeBox(gp_Pnt(min.x(), min.y(), min.z()), size.x(), size.y(), size.z())
            .Shape());
}

Model cylinderSolid(const Vec3& base, const Vec3& axis, double radius, double length,
                    double innerRadius) {
    const gp_Ax2 at(gp_Pnt(base.x(), base.y(), base.z()), gp_Dir(axis.x(), axis.y(), axis.z()));
    TopoDS_Shape shape = BRepPrimAPI_MakeCylinder(at, radius, length).Shape();
    if (innerRadius > 0.0) {
        // A tube: the bore cut through, a little past both ends.
        gp_Ax2 through = at;
        through.Translate(gp_Vec(at.Direction()) * -1.0);
        shape = BRepAlgoAPI_Cut(
                    shape, BRepPrimAPI_MakeCylinder(through, innerRadius, length + 2.0).Shape())
                    .Shape();
    }
    return modelFromShape(shape);
}

Model prismSolid(std::span<const Vec3> outline, const Vec3& along) {
    BRepBuilderAPI_MakePolygon polygon;
    for (const Vec3& p : outline) {
        polygon.Add(gp_Pnt(p.x(), p.y(), p.z()));
    }
    polygon.Close();
    return modelFromShape(BRepPrimAPI_MakePrism(BRepBuilderAPI_MakeFace(polygon.Wire()).Face(),
                                                gp_Vec(along.x(), along.y(), along.z()))
                              .Shape());
}

Model slotSolid(const Vec3& centre, const Vec3& toward, double width, double length,
                const Vec3& along) {
    if (!(width > 0.0) || !(length > 0.0) || along.norm() < 1e-9) {
        throw Error(ErrorCode::InvalidArgument, "a slot needs a width, a length and a depth");
    }
    const Vec3 t = toward.normalized();
    const Vec3 side = along.normalized().cross(t);
    if (side.norm() < 1e-9) {
        throw Error(ErrorCode::InvalidArgument, "a slot runs across the way it is swept");
    }
    const double r = width / 2.0;
    const auto point = [](const Vec3& p) {
        return gp_Pnt(p.x(), p.y(), p.z());
    };
    const Vec3 a = centre + side * r;
    const Vec3 b = centre - side * r;
    const Vec3 apex = centre - t * r;
    BRepBuilderAPI_MakeWire wire;
    wire.Add(BRepBuilderAPI_MakeEdge(GC_MakeArcOfCircle(point(a), point(apex), point(b)).Value())
                 .Edge());
    wire.Add(BRepBuilderAPI_MakeEdge(point(b), point(b + t * length)).Edge());
    wire.Add(BRepBuilderAPI_MakeEdge(point(b + t * length), point(a + t * length)).Edge());
    wire.Add(BRepBuilderAPI_MakeEdge(point(a + t * length), point(a)).Edge());
    return modelFromShape(BRepPrimAPI_MakePrism(BRepBuilderAPI_MakeFace(wire.Wire()).Face(),
                                                gp_Vec(along.x(), along.y(), along.z()))
                              .Shape());
}

Model regionSolid(const geom2d::Region& region, double from, double to) {
    const auto point = [from](const Vec2& p) {
        return gp_Pnt(p.x(), p.y(), from);
    };
    const auto wire = [&](const geom2d::Polyline& loop) {
        BRepBuilderAPI_MakeWire w;
        const auto& v = loop.vertices();
        for (std::size_t i = 0; i < v.size(); ++i) {
            const Vec2& a = v[i].p;
            const Vec2& b = v[(i + 1) % v.size()].p;
            if ((a - b).norm() < 1e-7) {
                continue;
            }
            if (const auto arc = geom2d::arcFromBulge(a, b, v[i].bulge)) {
                w.Add(BRepBuilderAPI_MakeEdge(
                          GC_MakeArcOfCircle(point(a), point(arc->pointAt(0.5)), point(b)).Value())
                          .Edge());
            } else {
                w.Add(BRepBuilderAPI_MakeEdge(point(a), point(b)).Edge());
            }
        }
        if (!w.IsDone()) {
            throw Error(ErrorCode::Internal, "an outline does not close");
        }
        return w.Wire();
    };
    BRepBuilderAPI_MakeFace face(wire(region.outer));
    for (const geom2d::Polyline& hole : region.holes) {
        geom2d::Polyline inside = hole;
        if (inside.isCounterClockwise()) {
            inside.reverse();
        }
        face.Add(wire(inside));
    }
    if (!face.IsDone()) {
        throw Error(ErrorCode::Internal, "an outline makes no flat face");
    }
    return modelFromShape(BRepPrimAPI_MakePrism(face.Face(), gp_Vec(0.0, 0.0, to - from)).Shape());
}

} // namespace ocam::cad
