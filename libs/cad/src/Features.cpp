// SPDX-FileCopyrightText: OxCAM contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#include "ocam/cad/Features.hpp"

#include "ModelImpl.hpp"

#include <BRepAdaptor_Surface.hxx>
#include <BRepBuilderAPI_MakeVertex.hxx>
#include <BRepExtrema_DistShapeShape.hxx>
#include <BRepGProp.hxx>
#include <BRepLProp_SLProps.hxx>
#include <BRepTools.hxx>
#include <GProp_GProps.hxx>
#include <TopExp.hxx>
#include <TopoDS.hxx>
#include <TopoDS_Face.hxx>
#include <algorithm>
#include <cmath>
#include <numbers>
#include <optional>
#include <utility>

namespace ocam::cad {
namespace {

Vec3 toVec(const gp_Pnt& p) {
    return {p.X(), p.Y(), p.Z()};
}
Vec3 toVec(const gp_Dir& d) {
    return {d.X(), d.Y(), d.Z()};
}

// Outward (material-side-out) unit normal of a face at the middle of its UV bounds.
std::optional<std::pair<Vec3, Vec3>> midPointAndNormal(const TopoDS_Face& face,
                                                       const BRepAdaptor_Surface& surf) {
    double u0 = 0, u1 = 0, v0 = 0, v1 = 0;
    BRepTools::UVBounds(face, u0, u1, v0, v1);
    BRepLProp_SLProps props(surf, 0.5 * (u0 + u1), 0.5 * (v0 + v1), 1, 1e-9);
    if (!props.IsNormalDefined()) {
        return std::nullopt;
    }
    gp_Dir n = props.Normal();
    if (face.Orientation() == TopAbs_REVERSED) {
        n.Reverse();
    }
    return std::make_pair(toVec(props.Value()), toVec(n));
}

// Extent of a face along `axis`, and its radial distances from the line (center, axis) at the
// extreme positions, sampled on the UV-bounds grid.
struct AxialExtent {
    double lo = 0, hi = 0;
    double radiusAtLo = 0, radiusAtHi = 0;
};

AxialExtent axialExtent(const TopoDS_Face& face, const BRepAdaptor_Surface& surf,
                        const Vec3& center, const Vec3& axis) {
    double u0 = 0, u1 = 0, v0 = 0, v1 = 0;
    BRepTools::UVBounds(face, u0, u1, v0, v1);
    AxialExtent e{std::numeric_limits<double>::infinity(),
                  -std::numeric_limits<double>::infinity()};
    constexpr int kSteps = 4;
    for (int i = 0; i <= kSteps; ++i) {
        for (int j = 0; j <= kSteps; ++j) {
            const Vec3 p =
                toVec(surf.Value(u0 + (u1 - u0) * i / kSteps, v0 + (v1 - v0) * j / kSteps));
            const double t = (p - center).dot(axis);
            const double r = ((p - center) - t * axis).norm();
            if (t < e.lo) {
                e.lo = t;
                e.radiusAtLo = r;
            }
            if (t > e.hi) {
                e.hi = t;
                e.radiusAtHi = r;
            }
        }
    }
    return e;
}

struct CylinderGroup {
    Vec3 center;   // axis line point in the plane through the origin perpendicular to `axis`
    double radius; // [mm]
    double lo, hi; // extent along axis
    std::vector<int> faces;
    // Angles the faces cover around the axis: [start, start + length] [rad], from a reference
    // direction common to the group (counter-clockwise about `axis`).
    std::vector<std::pair<double, double>> arcs;
};

// How far round the axis a group's faces go [rad], overlaps counted once.
double coveredAngle(const std::vector<std::pair<double, double>>& arcs) {
    constexpr double kTwoPi = 2.0 * std::numbers::pi;
    std::vector<std::pair<double, double>> spans; // [from, to] within [0, 2 pi]
    for (const auto& [start, length] : arcs) {
        const double from = start - kTwoPi * std::floor(start / kTwoPi);
        const double to = from + std::min(length, kTwoPi);
        if (to <= kTwoPi) {
            spans.emplace_back(from, to);
        } else {
            spans.emplace_back(from, kTwoPi);
            spans.emplace_back(0.0, to - kTwoPi);
        }
    }
    std::sort(spans.begin(), spans.end());
    double covered = 0.0;
    double reached = 0.0;
    for (const auto& [from, to] : spans) {
        if (to > reached) {
            covered += to - std::max(from, reached);
            reached = to;
        }
    }
    return covered;
}

// The arc a cylindrical face covers around `axis`, from its U bounds (U is the angle round the
// cylinder), as [start, length] measured from `ref1` towards `ref2` (= axis x ref1).
std::pair<double, double> faceArc(const TopoDS_Face& face, const gp_Cylinder& cyl, const Vec3& axis,
                                  const Vec3& ref1, const Vec3& ref2) {
    double u0 = 0, u1 = 0, v0 = 0, v1 = 0;
    BRepTools::UVBounds(face, u0, u1, v0, v1);
    const Vec3 x = toVec(cyl.Position().XDirection());
    const Vec3 y = toVec(cyl.Position().YDirection());
    const auto angleAt = [&](double u) {
        const Vec3 d = std::cos(u) * x + std::sin(u) * y;
        return std::atan2(d.dot(ref2), d.dot(ref1));
    };
    // U runs counter-clockwise about `axis` when x, y and `axis` are right-handed.
    const bool forward = x.cross(y).dot(axis) > 0.0;
    return {forward ? angleAt(u0) : angleAt(u1), u1 - u0};
}

// Half way round, less a margin for the faces' bounds.
constexpr double kMinCovered = std::numbers::pi - 1e-3;

/// Cylinders parallel to `axis`, grouped by axis line and radius: concave ones (holes) or convex
/// ones (bosses). With `whole`, a group must go at least half way round its axis: a fillet in a
/// corner (a pocket's, or a part's outside edge) covers 180 degrees less the corner's angle,
/// never half, so it is not a hole or a boss. A half cylinder (a slot's end, a half hole at a
/// part's edge) still is one.
std::vector<CylinderGroup> cylinderGroups(const ShapeIndexMap& faces, const Vec3& axis, bool convex,
                                          double cosTol, double lin, bool whole = true) {
    auto projectLine = [&](const Vec3& p) {
        return Vec3(p - p.dot(axis) * axis);
    };
    const Vec3 seed = std::abs(axis.x()) < 0.9 ? Vec3(Vec3::UnitX()) : Vec3(Vec3::UnitY());
    const Vec3 ref1 = projectLine(seed).normalized();
    const Vec3 ref2 = axis.cross(ref1);
    std::vector<CylinderGroup> groups;
    for (int i = 1; i <= faces.Extent(); ++i) {
        const TopoDS_Face& face = TopoDS::Face(faces(i));
        BRepAdaptor_Surface surf(face, true);
        if (surf.GetType() != GeomAbs_Cylinder) {
            continue;
        }
        const gp_Cylinder cyl = surf.Cylinder();
        const Vec3 dir = toVec(cyl.Axis().Direction());
        if (std::abs(dir.dot(axis)) < cosTol) {
            continue;
        }
        const Vec3 loc = toVec(cyl.Axis().Location());
        const auto pn = midPointAndNormal(face, surf);
        if (!pn) {
            continue;
        }
        const auto& [p, n] = *pn;
        const Vec3 radial = projectLine(p) - projectLine(loc);
        // A normal pointing away from the axis is a boss's; towards it, a hole's.
        if ((n.dot(radial) >= 0.0) != convex) {
            continue;
        }
        const Vec3 center = projectLine(loc);
        const AxialExtent ext = axialExtent(face, surf, center, axis);
        const double radius = cyl.Radius();
        const std::pair<double, double> arc = faceArc(face, cyl, axis, ref1, ref2);

        auto it = std::find_if(groups.begin(), groups.end(), [&](const CylinderGroup& g) {
            return (g.center - center).norm() <= lin && std::abs(g.radius - radius) <= lin;
        });
        if (it == groups.end()) {
            groups.push_back({center, radius, ext.lo, ext.hi, {i}, {arc}});
        } else {
            it->lo = std::min(it->lo, ext.lo);
            it->hi = std::max(it->hi, ext.hi);
            it->faces.push_back(i);
            it->arcs.push_back(arc);
        }
    }
    if (whole) {
        std::erase_if(groups,
                      [](const CylinderGroup& g) { return coveredAngle(g.arcs) < kMinCovered; });
    }
    return groups;
}

// How far a floor has to reach into a hole's circle to be under it [mm]: one that only touches the
// circle, within a STEP file's rounding, is beside it.
constexpr double kFloorOverlap = 1e-3;

struct Closure {
    HoleBottom kind = HoleBottom::Through;
    double tipAngle = 0;
};

/// What closes a group of cylinders at one end (`endT` along `axis`): a coaxial cone ending in a
/// point (a drill point), a planar face across it inside its circle, or nothing (Through). With
/// `anyFloor`, a planar face across it under any part of its circle, however far it runs on.
Closure closureAt(const ShapeIndexMap& faces, const Vec3& axis, double cosTol, double lin,
                  const CylinderGroup& g, double endT, bool atHighEnd, bool anyFloor = false) {
    auto projectLine = [&](const Vec3& p) {
        return Vec3(p - p.dot(axis) * axis);
    };
    // Direction pointing from this end back into the hole.
    const Vec3 intoHole = atHighEnd ? Vec3(-axis) : axis;
    for (int i = 1; i <= faces.Extent(); ++i) {
        const TopoDS_Face& face = TopoDS::Face(faces(i));
        BRepAdaptor_Surface surf(face, true);
        if (surf.GetType() == GeomAbs_Cone) {
            const gp_Cone cone = surf.Cone();
            const Vec3 dir = toVec(cone.Axis().Direction());
            if (std::abs(dir.dot(axis)) < cosTol ||
                (projectLine(toVec(cone.Axis().Location())) - g.center).norm() > lin) {
                continue;
            }
            const AxialExtent e = axialExtent(face, surf, g.center, axis);
            // Wide end meets the cylinder at endT; narrow end is a point beyond it.
            const bool meetsLow = !atHighEnd && std::abs(e.hi - endT) <= lin &&
                                  std::abs(e.radiusAtHi - g.radius) <= lin && e.radiusAtLo <= lin;
            const bool meetsHigh = atHighEnd && std::abs(e.lo - endT) <= lin &&
                                   std::abs(e.radiusAtLo - g.radius) <= lin && e.radiusAtHi <= lin;
            if (meetsLow || meetsHigh) {
                return {HoleBottom::Cone, 2.0 * std::abs(cone.SemiAngle())};
            }
        } else if (surf.GetType() == GeomAbs_Plane) {
            const auto pn = midPointAndNormal(face, surf);
            if (!pn || pn->second.dot(intoHole) < cosTol) {
                continue;
            }
            const AxialExtent e = axialExtent(face, surf, g.center, axis);
            if (std::abs(e.lo - endT) > lin || std::abs(e.hi - endT) > lin) {
                continue;
            }
            // The face must fit inside the hole's circle, which rules out faces that continue
            // outward (such as the top face around a hole). The UV bounds of a face are its
            // bounding square in the plane, whose corners reach r*sqrt(2) for a disc of
            // radius r centred on the axis.
            double maxR = 0;
            double u0 = 0, u1 = 0, v0 = 0, v1 = 0;
            BRepTools::UVBounds(face, u0, u1, v0, v1);
            for (double u : {u0, u1}) {
                for (double v : {v0, v1}) {
                    maxR = std::max(maxR, (projectLine(toVec(surf.Value(u, v))) - g.center).norm());
                }
            }
            if (maxR <= g.radius * std::sqrt(2.0) + lin) {
                return {HoleBottom::Flat, 0.0};
            }
            // A floor that runs on past the circle (a slot's, from its end) closes it too.
            if (anyFloor) {
                const Vec3 middle = g.center + endT * axis;
                BRepExtrema_DistShapeShape apart(
                    BRepBuilderAPI_MakeVertex(gp_Pnt(middle.x(), middle.y(), middle.z())).Vertex(),
                    face);
                if (apart.IsDone() && apart.Value() < g.radius - kFloorOverlap) {
                    return {HoleBottom::Flat, 0.0};
                }
            }
        }
    }
    return {};
}

} // namespace

std::vector<Hole> findHoles(const Model& model, const Vec3& axisIn, const Tolerance& tol) {
    const Vec3 axis = axisIn.normalized();
    const double cosTol = std::cos(tol.angular);
    const double lin = std::max(tol.linear, 1e-5);

    ShapeIndexMap faces;
    TopExp::MapShapes(model.impl().shape, TopAbs_FACE, faces);

    // 1. Concave cylinders parallel to the axis, grouped by axis line and radius.
    const std::vector<CylinderGroup> groups = cylinderGroups(faces, axis, false, cosTol, lin);

    // 2. For each group, look for a bottom closing either end.
    std::vector<Hole> holes;
    for (const auto& g : groups) {
        Closure low = closureAt(faces, axis, cosTol, lin, g, g.lo, false);
        const Closure high = closureAt(faces, axis, cosTol, lin, g, g.hi, true);
        // Open above, it is entered from there: any floor below it is its bottom (DL-0136).
        if (low.kind == HoleBottom::Through && high.kind == HoleBottom::Through) {
            low = closureAt(faces, axis, cosTol, lin, g, g.lo, false, true);
        }
        if (low.kind != HoleBottom::Through && high.kind != HoleBottom::Through) {
            continue; // closed at both ends: an internal void, not a machinable hole
        }
        Hole h;
        h.diameter = 2.0 * g.radius;
        h.depth = g.hi - g.lo;
        h.faces = g.faces;
        if (high.kind != HoleBottom::Through) {
            h.entry = g.center + g.lo * axis;
            h.direction = axis;
            h.bottom = high.kind;
            h.tipAngle = high.tipAngle;
        } else {
            h.entry = g.center + g.hi * axis;
            h.direction = -axis;
            h.bottom = low.kind;
            h.tipAngle = low.tipAngle;
        }
        holes.push_back(std::move(h));
    }

    std::sort(holes.begin(), holes.end(), [](const Hole& a, const Hole& b) {
        return std::tie(a.entry.x(), a.entry.y(), a.entry.z()) <
               std::tie(b.entry.x(), b.entry.y(), b.entry.z());
    });
    return holes;
}

std::optional<Hole> partialHole(const Model& model, int faceIndex, const Vec3& axisIn,
                                const Tolerance& tol) {
    const Vec3 axis = axisIn.normalized();
    ShapeIndexMap faces;
    TopExp::MapShapes(model.impl().shape, TopAbs_FACE, faces);
    const double cosTol = std::cos(tol.angular);
    const double lin = std::max(tol.linear, 1e-5);
    for (const CylinderGroup& g : cylinderGroups(faces, axis, false, cosTol, lin, false)) {
        if (std::find(g.faces.begin(), g.faces.end(), faceIndex) == g.faces.end()) {
            continue;
        }
        if (coveredAngle(g.arcs) >= kMinCovered) {
            return std::nullopt; // a hole of findHoles
        }
        // Entered from its end along +axis: not when something closes that end (a notch open
        // underneath, or a void closed at both ends).
        if (closureAt(faces, axis, cosTol, lin, g, g.hi, true).kind != HoleBottom::Through) {
            return std::nullopt;
        }
        Hole h;
        h.entry = g.center + g.hi * axis;
        h.direction = -axis;
        h.diameter = 2.0 * g.radius;
        h.depth = g.hi - g.lo;
        h.bottom = HoleBottom::Flat;
        h.faces = g.faces;
        h.partial = true;
        return h;
    }
    return std::nullopt;
}

std::vector<RoundSegment> roundSegments(const Model& model, const Vec3& axisIn,
                                        const Tolerance& tol) {
    const Vec3 axis = axisIn.normalized();
    const double cosTol = std::cos(tol.angular);
    ShapeIndexMap faces;
    TopExp::MapShapes(model.impl().shape, TopAbs_FACE, faces);
    std::vector<RoundSegment> out;
    for (int i = 1; i <= faces.Extent(); ++i) {
        const TopoDS_Face& face = TopoDS::Face(faces(i));
        const BRepAdaptor_Surface surf(face, true);
        gp_Ax1 about;
        if (surf.GetType() == GeomAbs_Cylinder) {
            about = surf.Cylinder().Axis();
        } else if (surf.GetType() == GeomAbs_Cone) {
            about = surf.Cone().Axis();
        } else if (surf.GetType() == GeomAbs_Torus) {
            about = surf.Torus().Axis();
        } else {
            continue;
        }
        const auto pn = midPointAndNormal(face, surf);
        if (!pn || std::abs(toVec(about.Direction()).dot(axis)) < cosTol) {
            continue;
        }
        const Vec3 loc = toVec(about.Location());
        const Vec3 center = loc - loc.dot(axis) * axis;
        const Vec3 radial = pn->first - pn->first.dot(axis) * axis - center;
        if (pn->second.dot(radial) >= 0.0) {
            continue; // an outside: a boss's, a turned part's
        }
        out.push_back({center, axialExtent(face, surf, center, axis).hi});
    }
    return out;
}

double segmentsAbove(const std::vector<RoundSegment>& segments, const Hole& hole,
                     const Vec3& axisIn, const Tolerance& tol) {
    const Vec3 axis = axisIn.normalized();
    const double lin = std::max(tol.linear, 1e-5);
    const double entry = hole.entry.dot(axis);
    const Vec3 center = hole.entry - entry * axis;
    double above = 0.0;
    for (const RoundSegment& s : segments) {
        if ((s.center - center).norm() <= lin && s.top - entry > above + lin) {
            above = s.top - entry;
        }
    }
    return above;
}

std::vector<Boss> findBosses(const Model& model, const Vec3& axisIn, const Tolerance& tol) {
    const Vec3 axis = axisIn.normalized();
    const double cosTol = std::cos(tol.angular);
    const double lin = std::max(tol.linear, 1e-5);

    ShapeIndexMap faces;
    TopExp::MapShapes(model.impl().shape, TopAbs_FACE, faces);
    auto projectLine = [&](const Vec3& p) {
        return Vec3(p - p.dot(axis) * axis);
    };

    // A shoulder facing -axis at the high end: the part goes on outward above the cylinder, so
    // the boss hangs from it and its free end is the low one.
    auto hangsAt = [&](const CylinderGroup& g) {
        for (int i = 1; i <= faces.Extent(); ++i) {
            const TopoDS_Face& face = TopoDS::Face(faces(i));
            BRepAdaptor_Surface surf(face, true);
            if (surf.GetType() != GeomAbs_Plane) {
                continue;
            }
            const auto pn = midPointAndNormal(face, surf);
            if (!pn || pn->second.dot(-axis) < cosTol) {
                continue;
            }
            const AxialExtent e = axialExtent(face, surf, g.center, axis);
            if (std::abs(e.lo - g.hi) > lin || std::abs(e.hi - g.hi) > lin) {
                continue;
            }
            // Reaching past the circle's bounding square: not a cap on the cylinder's end.
            double u0 = 0, u1 = 0, v0 = 0, v1 = 0;
            BRepTools::UVBounds(face, u0, u1, v0, v1);
            for (double u : {u0, u1}) {
                for (double v : {v0, v1}) {
                    if ((projectLine(toVec(surf.Value(u, v))) - g.center).norm() >
                        g.radius * std::sqrt(2.0) + lin) {
                        return true;
                    }
                }
            }
        }
        return false;
    };

    std::vector<Boss> bosses;
    for (const CylinderGroup& g : cylinderGroups(faces, axis, true, cosTol, lin)) {
        Boss b;
        b.diameter = 2.0 * g.radius;
        b.length = g.hi - g.lo;
        b.faces = g.faces;
        if (hangsAt(g)) {
            b.entry = g.center + g.lo * axis;
            b.direction = axis;
        } else {
            b.entry = g.center + g.hi * axis;
            b.direction = -axis;
        }
        bosses.push_back(std::move(b));
    }
    std::sort(bosses.begin(), bosses.end(), [](const Boss& a, const Boss& b) {
        return std::tie(a.entry.x(), a.entry.y(), a.entry.z()) <
               std::tie(b.entry.x(), b.entry.y(), b.entry.z());
    });
    return bosses;
}

std::optional<FacePlane> facePlane(const Model& model, int faceIndex) {
    ShapeIndexMap faces;
    TopExp::MapShapes(model.impl().shape, TopAbs_FACE, faces);
    if (faceIndex < 1 || faceIndex > faces.Extent()) {
        return std::nullopt;
    }
    const TopoDS_Face& face = TopoDS::Face(faces(faceIndex));
    BRepAdaptor_Surface surf(face, true);
    if (surf.GetType() != GeomAbs_Plane) {
        return std::nullopt;
    }
    Vec3 n = toVec(surf.Plane().Axis().Direction());
    if (face.Orientation() == TopAbs_REVERSED) {
        n = -n;
    }
    GProp_GProps props;
    BRepGProp::SurfaceProperties(face, props);
    return FacePlane{toVec(props.CentreOfMass()), n.normalized()};
}

std::vector<PlanarFace> findPlanarFaces(const Model& model, const Vec3& axisIn,
                                        const Tolerance& tol) {
    const Vec3 axis = axisIn.normalized();
    const double cosTol = std::cos(tol.angular);

    ShapeIndexMap faces;
    TopExp::MapShapes(model.impl().shape, TopAbs_FACE, faces);

    std::vector<PlanarFace> result;
    for (int i = 1; i <= faces.Extent(); ++i) {
        const TopoDS_Face& face = TopoDS::Face(faces(i));
        BRepAdaptor_Surface surf(face, true);
        if (surf.GetType() != GeomAbs_Plane) {
            continue;
        }
        const gp_Pln pln = surf.Plane();
        Vec3 n = toVec(pln.Axis().Direction());
        if (face.Orientation() == TopAbs_REVERSED) {
            n = -n;
        }
        const double c = n.dot(axis);
        if (std::abs(c) < cosTol) {
            continue;
        }
        GProp_GProps props;
        BRepGProp::SurfaceProperties(face, props);
        result.push_back({i, toVec(pln.Location()).dot(axis), props.Mass(), c > 0.0});
    }
    std::sort(result.begin(), result.end(), [](const PlanarFace& a, const PlanarFace& b) {
        return a.height != b.height ? a.height > b.height : a.face < b.face;
    });
    return result;
}

} // namespace ocam::cad
