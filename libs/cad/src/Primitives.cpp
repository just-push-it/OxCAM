// SPDX-FileCopyrightText: OxCAM contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#include "ocam/cad/Primitives.hpp"

#include "ocam/cad/occt/ShapeAccess.hpp"

#include <BRepAlgoAPI_Cut.hxx>
#include <BRepBuilderAPI_MakeFace.hxx>
#include <BRepBuilderAPI_MakePolygon.hxx>
#include <BRepPrimAPI_MakeBox.hxx>
#include <BRepPrimAPI_MakeCylinder.hxx>
#include <BRepPrimAPI_MakePrism.hxx>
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

} // namespace ocam::cad
