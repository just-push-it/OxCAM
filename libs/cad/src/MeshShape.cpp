// SPDX-FileCopyrightText: OxCAM contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#include "ocam/cad/occt/ShapeAccess.hpp"

#include <BRep_Builder.hxx>
#include <NCollection_Array1.hxx>
#include <Poly_Polygon3D.hxx>
#include <Poly_Triangulation.hxx>
#include <TopoDS_Compound.hxx>
#include <TopoDS_Edge.hxx>
#include <TopoDS_Face.hxx>
#include <algorithm>
#include <gp_Dir.hxx>
#include <gp_Pnt.hxx>
#include <map>
#include <vector>

namespace ocam::cad {

TopoDS_Shape meshShape(std::span<const std::array<float, 3>> points,
                       std::span<const std::array<float, 3>> normals,
                       std::span<const std::uint32_t> triangles) {
    if (triangles.empty()) {
        return {};
    }
    const std::size_t count = triangles.size() / 3;
    const occ::handle<Poly_Triangulation> tris = new Poly_Triangulation(
        static_cast<int>(points.size()), static_cast<int>(count), false, true);
    const auto vec = [](const std::array<float, 3>& a) {
        return Vec3(static_cast<double>(a[0]), static_cast<double>(a[1]),
                    static_cast<double>(a[2]));
    };
    const auto pnt = [&](std::uint32_t i) {
        const Vec3 p = vec(points[i]);
        return gp_Pnt(p.x(), p.y(), p.z());
    };
    std::map<std::array<float, 3>, std::uint32_t> places; // corners share a place, not a normal
    std::vector<std::uint32_t> place;
    place.reserve(points.size());
    for (std::uint32_t i = 0; i < points.size(); ++i) {
        const Vec3 n = vec(normals[i]);
        tris->SetNode(static_cast<int>(i) + 1, pnt(i));
        tris->SetNormal(static_cast<int>(i) + 1,
                        n.norm() > 1e-9 ? gp_Dir(n.x(), n.y(), n.z()) : gp_Dir(0, 0, 1));
        place.push_back(places.try_emplace(points[i], i).first->second);
    }
    std::map<std::pair<std::uint32_t, std::uint32_t>, Vec3> sides; // the normal on its one side
    BRep_Builder builder;
    TopoDS_Compound out;
    builder.MakeCompound(out);
    for (std::size_t t = 0; t < count; ++t) {
        const auto v = triangles.subspan(3 * t, 3);
        tris->SetTriangle(static_cast<int>(t) + 1,
                          Poly_Triangle(static_cast<int>(v[0]) + 1, static_cast<int>(v[1]) + 1,
                                        static_cast<int>(v[2]) + 1));
        const Vec3 a = vec(points[v[0]]);
        const Vec3 across = (vec(points[v[1]]) - a).cross(vec(points[v[2]]) - a);
        if (across.norm() < 1e-12) {
            continue;
        }
        const Vec3 normal = across.normalized();
        for (std::size_t e = 0; e < 3; ++e) {
            const std::pair<std::uint32_t, std::uint32_t> side =
                std::minmax({place[v[e]], place[v[(e + 1) % 3]]});
            const auto [other, first] = sides.try_emplace(side, normal);
            if (first || other->second.dot(normal) > 0.8) {
                continue;
            }
            NCollection_Array1<gp_Pnt> ends(1, 2);
            ends(1) = pnt(side.first);
            ends(2) = pnt(side.second);
            TopoDS_Edge edge;
            builder.MakeEdge(edge, new Poly_Polygon3D(ends));
            builder.Add(out, edge);
        }
    }
    TopoDS_Face face;
    builder.MakeFace(face, tris);
    builder.Add(out, face);
    return out;
}

} // namespace ocam::cad
