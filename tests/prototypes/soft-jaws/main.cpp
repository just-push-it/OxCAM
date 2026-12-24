// SPDX-FileCopyrightText: OxCAM contributors
// SPDX-License-Identifier: GPL-3.0-or-later
//
// Prototype of #558: soft jaws for a vise cut to a part. No product code uses it. It makes a few
// parts, cuts a pair of blanks to each, checks the fit on the solids and writes STL files for
// pictures and a report.
//
// Coordinates: X is the way the vise closes (the fixed jaw on -X), Y along the jaws, Z up, Z 0 at
// the jaw tops, X 0 the middle of the gap between the jaws while they are cut.

#include <ocam/cad/Features.hpp>
#include <ocam/cad/Model.hpp>
#include <ocam/cad/Primitives.hpp>
#include <ocam/cad/Section.hpp>
#include <ocam/cad/Tessellation.hpp>
#include <ocam/cad/occt/ShapeAccess.hpp>
#include <ocam/geom2d/Clip.hpp>
#include <ocam/geom2d/PathOps.hpp>

#include <BRepAlgoAPI_Common.hxx>
#include <BRepAlgoAPI_Cut.hxx>
#include <BRepAlgoAPI_Fuse.hxx>
#include <BRepBuilderAPI_MakeEdge.hxx>
#include <BRepBuilderAPI_MakeFace.hxx>
#include <BRepBuilderAPI_MakeWire.hxx>
#include <BRepFilletAPI_MakeFillet.hxx>
#include <BRepOffsetAPI_ThruSections.hxx>
#include <BRepPrimAPI_MakePrism.hxx>
#include <BRep_Tool.hxx>
#include <GC_MakeArcOfCircle.hxx>
#include <NCollection_IndexedMap.hxx>
#include <TopExp.hxx>
#include <TopTools_ShapeMapHasher.hxx>
#include <TopoDS.hxx>
#include <TopoDS_Edge.hxx>
#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <functional>
#include <gp_Pnt.hxx>
#include <gp_Vec.hxx>
#include <numbers>
#include <optional>
#include <stdexcept>
#include <string>
#include <vector>

using namespace ocam;
using geom2d::Polyline;
using geom2d::Region;
using geom2d::Regions;

namespace {

constexpr double kChord = 2e-4; // arcs cut into chords for the 2D work [mm]
constexpr double kFit = 1e-3;   // arcs found again in the result [mm]
constexpr double kSame = 5e-3;  // outlines nearer than this are one [mm]
const geom2d::ClipOptions kClip{kChord, geom2d::JoinStyle::Round, 2.0};

struct Settings {
    double grip = 6.0;      // the part's lowest point below the jaw tops
    double gap = 3.0;       // between the jaws while they are cut
    double clearance = 0.0; // all round the part, in the jaws
    double relief = 0.0;    // the cutter's radius; 0 = no corner relief
    bool pullBack = true;   // false (a control): the outline as it is, hooks and all
};

struct Blank {
    double thickness = 35.0, width = 100.0, height = 30.0;
};

struct Refused : std::runtime_error {
    using std::runtime_error::runtime_error;
};

bool more(const Regions& a, const Regions& b, double by = kSame) {
    // Whether `a` reaches more than `by` outside `b`.
    return geom2d::totalArea(geom2d::subtract(a, geom2d::offset(b, by, kClip), kClip)) > 1e-4;
}

/// Everything of the part below `top`, seen from above.
Regions shadowBelow(const cad::Model& part, const geom3d::Mesh& mesh, double bottom, double top) {
    // Level sections first: their arcs are exact. One is added only where it reaches further.
    std::vector<double> heights;
    for (const Vec3& v : mesh.vertices) {
        for (const double z : {v.z() - 1e-4, v.z() + 1e-4}) {
            if (z > bottom && z < top) {
                heights.push_back(z);
            }
        }
    }
    std::sort(heights.begin(), heights.end(), std::greater<>());
    std::vector<double> some;
    for (const double z : heights) {
        if (some.empty() || some.back() - z > 0.05 || some.back() - z < 3e-4) {
            some.push_back(z);
        }
    }
    Regions out = cad::sectionAtZ(part, top - 1e-4, kChord);
    for (const double z : some) {
        const Regions s = cad::sectionAtZ(part, z, kChord);
        if (more(s, out)) {
            out = geom2d::unite(out, s, kClip);
        }
    }
    // What leans or bulges out between them: the triangles that look down, cut off at `top`.
    Regions down;
    for (std::size_t t = 0; t < mesh.triangles.size(); ++t) {
        if (mesh.triangleNormal(t).z() > -1e-6) {
            continue;
        }
        std::vector<Vec2> poly;
        for (int i = 0; i < 3; ++i) {
            const Vec3& a = mesh.vertices[mesh.triangles[t][static_cast<std::size_t>(i)]];
            const Vec3& b = mesh.vertices[mesh.triangles[t][static_cast<std::size_t>((i + 1) % 3)]];
            if (a.z() <= top) {
                poly.emplace_back(a.x(), a.y());
            }
            if ((a.z() <= top) != (b.z() <= top)) {
                const Vec3 p = a + (b - a) * ((top - a.z()) / (b.z() - a.z()));
                poly.emplace_back(p.x(), p.y());
            }
        }
        if (poly.size() < 3) {
            continue;
        }
        Polyline loop = Polyline::fromPoints(poly, true);
        if (std::abs(loop.signedArea()) < 1e-9) {
            continue;
        }
        if (!loop.isCounterClockwise()) {
            loop.reverse();
        }
        down.push_back({loop, {}});
    }
    down = geom2d::unite(down, {}, kClip);
    if (more(down, out)) {
        out = geom2d::unite(out, down, kClip);
    }
    return out;
}

/// The region swept along `dir` (+1 or -1) X as far as `to`: what a jaw must leave clear to pull
/// straight back from the part.
Regions sweptX(const Regions& r, double to, double dir) {
    Regions quads = r;
    for (const Region& region : r) {
        std::vector<Polyline> loops = region.holes;
        loops.push_back(region.outer);
        for (const Polyline& loop : loops) {
            const std::vector<Vec2> p = loop.discretize(kChord);
            for (std::size_t i = 0; i < p.size(); ++i) {
                const Vec2& a = p[i];
                const Vec2& b = p[(i + 1) % p.size()];
                if (std::abs(a.y() - b.y()) < 1e-9 || dir * (to - a.x()) <= 0.0 ||
                    dir * (to - b.x()) <= 0.0) {
                    continue;
                }
                Polyline q = Polyline::fromPoints({a, b, {to, b.y()}, {to, a.y()}}, true);
                if (!q.isCounterClockwise()) {
                    q.reverse();
                }
                quads.push_back({q, {}});
            }
        }
    }
    return geom2d::unite(quads, {}, kClip);
}

Regions fitted(const Regions& r) {
    Regions out;
    for (const Region& region : r) {
        Region f{geom2d::fitArcs(region.outer.discretize(kChord), true, kFit), {}};
        for (const Polyline& h : region.holes) {
            f.holes.push_back(geom2d::fitArcs(h.discretize(kChord), true, kFit));
        }
        out.push_back(std::move(f));
    }
    return out;
}

/// What a cutter of radius `r` cannot reach of the pocket's upright corners, taken off by moving
/// it on into each corner until its edge is at the corner's tip.
Regions relieved(const Regions& pocket, double r, double openX, double side) {
    const Regions reach = geom2d::offset(geom2d::offset(pocket, -r, kClip), r, kClip);
    const Regions left = geom2d::subtract(pocket, geom2d::offset(reach, kSame, kClip), kClip);
    Regions circles;
    for (const Region& corner : left) {
        // The tip: the point of the pocket's corner furthest from where the cutter reaches.
        const Regions core = geom2d::offset(pocket, -r, kClip); // the cutter's centre
        Vec2 tip = Vec2::Zero(), from = Vec2::Zero();
        double far = -1.0;
        for (const Vec2& p : corner.outer.discretize(kChord)) {
            double best = 1e9;
            Vec2 at = p;
            for (const Region& c : core) {
                const auto n = geom2d::closestPoint(c.outer, p);
                if (n.distance < best) {
                    best = n.distance;
                    at = n.point;
                }
            }
            if (best > far) {
                far = best;
                tip = p;
                from = at;
            }
        }
        if (far < 0.0 || side * (tip.x() - openX) < 1e-3) {
            continue; // at the gap: open
        }
        const Vec2 centre = tip + (from - tip).normalized() * r;
        circles = geom2d::unite(circles, geom2d::sweep({{from, centre}}, r, kClip), kClip);
    }
    const Regions out = geom2d::unite(pocket, circles, kClip);
    return out;
}

cad::Model prism(const Region& region, double from, double to) {
    const auto pnt = [&](const Vec2& p) {
        return gp_Pnt(p.x(), p.y(), from);
    };
    const auto wire = [&](const Polyline& loop) {
        BRepBuilderAPI_MakeWire w;
        const auto& v = loop.vertices();
        for (std::size_t i = 0; i < v.size(); ++i) {
            const Vec2 a = v[i].p, b = v[(i + 1) % v.size()].p;
            if ((a - b).norm() < 1e-7) {
                continue;
            }
            if (const auto arc = geom2d::arcFromBulge(a, b, v[i].bulge)) {
                w.Add(BRepBuilderAPI_MakeEdge(
                          GC_MakeArcOfCircle(pnt(a), pnt(arc->pointAt(0.5)), pnt(b)).Value())
                          .Edge());
            } else {
                w.Add(BRepBuilderAPI_MakeEdge(pnt(a), pnt(b)).Edge());
            }
        }
        return w.Wire();
    };
    BRepBuilderAPI_MakeFace face(wire(region.outer));
    return cad::modelFromShape(BRepPrimAPI_MakePrism(face.Face(), gp_Vec(0, 0, to - from)).Shape());
}

double overlap(const cad::Model& a, const cad::Model& b) {
    return cad::modelFromShape(BRepAlgoAPI_Common(cad::occtShape(a), cad::occtShape(b)).Shape())
        .info()
        .volume;
}

cad::Model moved(const cad::Model& m, const Vec3& by) {
    Transform3 t = Transform3::Identity();
    t.translation() = by;
    return cad::transformed(m, t);
}

cad::Model blankJaw(const Blank& b, double gap, double side) {
    const double x0 = side > 0 ? gap / 2 : -gap / 2 - b.thickness;
    cad::Model jaw = cad::boxSolid({x0, -b.width / 2, -b.height}, {b.thickness, b.width, b.height});
    for (const double y : {-32.0, 32.0}) { // its two bolts, from the clamping side, low down
        const double z = -b.height + 11.0;
        jaw = cad::subtracted(
            jaw, cad::cylinderSolid({x0 - 1, y, z}, Vec3::UnitX(), 4.5, b.thickness + 2));
        const double bx = side > 0 ? x0 - 1 : x0 + b.thickness - 12;
        jaw = cad::subtracted(jaw, cad::cylinderSolid({bx, y, z}, Vec3::UnitX(), 7.5, 13));
    }
    return jaw;
}

struct Pocket {
    double floor;
    Regions area;
};

struct Jaw {
    double side;
    cad::Model blank, cut;
    std::vector<Pocket> pockets;
    double contactArea = 0.0, contactHeight = 0.0;
    double unreached = 0.0; // of the pockets, by the relief's cutter: the widest leftover's area
};

struct Result {
    std::vector<Jaw> jaws;
    std::vector<double> floors;
    double held = 0.0; // the jaws' gap when they hold the part
};

/// Where a jaw's upright walls touch the part: the area facing the way the vise closes and the
/// tallest stretch.
void measureContact(Jaw& jaw, const cad::Model& part, const Settings& s, double bottom) {
    const cad::Model at = moved(part, {jaw.side * s.clearance, 0, 0});
    const double dz = 0.2;
    std::vector<Regions> sections;
    std::vector<double> zs;
    for (double z = bottom + dz / 2; z < 0.0; z += dz) {
        sections.push_back(cad::sectionAtZ(at, z, kChord));
        zs.push_back(z);
    }
    for (std::size_t k = 0; k < jaw.pockets.size(); ++k) {
        const double from = jaw.pockets[k].floor;
        const double to = k + 1 < jaw.pockets.size() ? jaw.pockets[k + 1].floor : 0.0;
        for (const Region& r : jaw.pockets[k].area) {
            const std::vector<Vec2> pts = r.outer.discretize(0.002);
            for (std::size_t i = 0; i < pts.size(); ++i) {
                const Vec2 a = pts[i], b = pts[(i + 1) % pts.size()];
                const double len = (b - a).norm();
                const int n = std::max(1, static_cast<int>(len / 0.5));
                for (int j = 0; j < n; ++j) {
                    const Vec2 p = a + (b - a) * ((j + 0.5) / n);
                    if (jaw.side * p.x() < s.gap / 2 + 1e-6) {
                        continue;
                    }
                    double run = 0.0;
                    for (std::size_t q = 0; q < zs.size(); ++q) {
                        if (zs[q] < from || zs[q] > to) {
                            continue;
                        }
                        double d = 1e9;
                        for (const Region& sec : sections[q]) {
                            d = std::min(d, geom2d::closestPoint(sec.outer, p).distance);
                        }
                        run = d < 0.01 ? run + dz : 0.0;
                        if (run >= 2 * dz - 1e-9) { // two in a row: upright, not an edge
                            if (std::abs(b.y() - a.y()) > 0.1 * len) { // facing the other jaw
                                jaw.contactHeight = std::max(jaw.contactHeight, run);
                            }
                            jaw.contactArea += dz * std::abs(b.y() - a.y()) / n;
                        }
                    }
                }
            }
        }
    }
}

double measuring = 0.0; // [s]

Result softJaws(cad::Model& part, const Settings& s, const Blank& blank) {
    if (s.gap <= 2 * s.clearance) {
        throw Refused("the gap leaves the jaws no way to close on the part");
    }
    measuring = 0.0;
    const geom3d::Mesh whole = cad::tessellate(part, {0.002, 0.1});
    const double bottom = part.info().bounds.min.z();
    if (-bottom >= blank.height) {
        throw Refused("the grip depth goes through the blanks");
    }
    // The middle of what is below the jaw tops goes to the middle of the gap.
    Regions all = shadowBelow(part, whole, bottom, 0.0);
    geom2d::Aabb2 box;
    for (const Region& r : all) {
        box.extend(r.bounds().min);
        box.extend(r.bounds().max);
    }
    const Vec3 shift(-(box.min.x() + box.max.x()) / 2, 0, 0);
    part = moved(part, shift);
    geom3d::Mesh mesh = whole;
    for (Vec3& v : mesh.vertices) {
        v += shift;
    }
    // Every flat that looks down is a floor.
    std::vector<double> floors{bottom};
    for (const cad::PlanarFace& f : cad::findPlanarFaces(part)) {
        if (!f.facingUp && f.height < -1e-6 && f.height > bottom + 1e-6) {
            floors.push_back(f.height);
        }
    }
    std::sort(floors.begin(), floors.end());
    floors.erase(
        std::unique(floors.begin(), floors.end(), [](double a, double b) { return b - a < 1e-6; }),
        floors.end());
    std::vector<Regions> shadows;
    for (std::size_t i = 0; i < floors.size(); ++i) {
        shadows.push_back(
            shadowBelow(part, mesh, bottom, i + 1 < floors.size() ? floors[i + 1] - 1e-4 : 0.0));
    }
    Result out;
    out.held = s.gap - 2 * s.clearance;
    const double over = 1.0;
    for (const double side : {-1.0, 1.0}) {
        Jaw jaw{side, blankJaw(blank, s.gap, side), {}, {}};
        const double open = side * s.gap / 2;
        for (std::size_t i = 0; i < floors.size(); ++i) {
            Regions r =
                s.clearance > 0 ? geom2d::offset(shadows[i], s.clearance, kClip) : shadows[i];
            if (s.pullBack) {
                r = sweptX(r, open - side * over, -side);
            }
            const double xa = std::min(open - side * over, side * 1e3);
            const double xb = std::max(open - side * over, side * 1e3);
            r = geom2d::intersect(r, {{Polyline::rectangle({xa, -1e3}, {xb, 1e3}), {}}}, kClip);
            if (s.relief > 0) {
                r = relieved(r, s.relief, open, side);
            }
            if (!jaw.pockets.empty()) {
                r = geom2d::unite(r, jaw.pockets.back().area, kClip);
            }
            if (r.empty() || geom2d::totalArea(r) < 1e-3 ||
                (!jaw.pockets.empty() && !more(r, jaw.pockets.back().area))) {
                continue; // nothing new at this height
            }
            jaw.pockets.push_back({floors[i], r});
        }
        jaw.cut = jaw.blank;
        for (Pocket& p : jaw.pockets) {
            p.area = fitted(p.area);
            if (s.relief > 0) {
                const double rr = s.relief - 0.002;
                const Regions reach =
                    geom2d::offset(geom2d::offset(p.area, -rr, kClip), rr + kSame, kClip);
                for (const Region& left : geom2d::subtract(p.area, reach, kClip)) {
                    const bool atGap = side < 0 ? left.bounds().max.x() > open + over - 1e-3
                                                : left.bounds().min.x() < open - over + 1e-3;
                    jaw.unreached = std::max(jaw.unreached, atGap ? 0.0 : left.area());
                }
            }
            for (const Region& r : p.area) {
                jaw.cut = cad::subtracted(jaw.cut, prism(r, p.floor, over));
            }
        }
        const auto areaBox = jaw.pockets.empty() ? geom2d::Aabb2{} : [&] {
            geom2d::Aabb2 b;
            for (const Region& r : jaw.pockets.back().area) {
                b.extend(r.bounds().min);
                b.extend(r.bounds().max);
            }
            return b;
        }();
        if (jaw.pockets.empty()) {
            throw Refused("the part does not reach into both jaws");
        }
        if (std::max(-areaBox.min.y(), areaBox.max.y()) >= blank.width / 2) {
            throw Refused("the part is wider than the jaws");
        }
        if (std::max(-side * areaBox.min.x() * -1, side * areaBox.max.x()) >=
                s.gap / 2 + blank.thickness ||
            side * (side > 0 ? areaBox.max.x() : areaBox.min.x()) >= s.gap / 2 + blank.thickness) {
            throw Refused("the pocket goes through the back of a blank");
        }
        if (jaw.cut.info().solids != 1) {
            throw Refused("the pocket cuts a blank in pieces");
        }
        const auto t0 = std::chrono::steady_clock::now();
        measureContact(jaw, part, s, bottom);
        measuring += std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count();
        if (jaw.contactArea <= 0.0) {
            throw Refused(side < 0 ? "no upright side below the jaw tops for the fixed jaw"
                                   : "no upright side below the jaw tops for the moving jaw");
        }
        out.jaws.push_back(std::move(jaw));
    }
    out.floors = floors;
    return out;
}

void writeStl(const std::filesystem::path& path, const cad::Model& m) {
    const geom3d::Mesh mesh = cad::tessellate(m, {0.02, 0.15});
    std::ofstream f(path);
    f << "solid m\n";
    for (const auto& t : mesh.triangles) {
        f << "facet normal 0 0 0\nouter loop\n";
        for (const auto i : t) {
            const Vec3& v = mesh.vertices[i];
            f << "vertex " << v.x() << ' ' << v.y() << ' ' << v.z() << '\n';
        }
        f << "endloop\nendfacet\n";
    }
    f << "endsolid m\n";
}

// -- The made-up parts ------------------------------------------------------------------------

TopoDS_Shape filletEdges(const TopoDS_Shape& s, double r,
                         const std::function<bool(const gp_Pnt&, const gp_Pnt&)>& pick) {
    BRepFilletAPI_MakeFillet f(s);
    NCollection_IndexedMap<TopoDS_Shape, TopTools_ShapeMapHasher> edges;
    TopExp::MapShapes(s, TopAbs_EDGE, edges);
    for (int i = 1; i <= edges.Extent(); ++i) {
        const TopoDS_Edge e = TopoDS::Edge(edges(i));
        if (pick(BRep_Tool::Pnt(TopExp::FirstVertex(e)), BRep_Tool::Pnt(TopExp::LastVertex(e)))) {
            f.Add(r, e);
        }
    }
    return f.Shape();
}

cad::Model fuse(const cad::Model& a, const cad::Model& b) {
    return cad::modelFromShape(BRepAlgoAPI_Fuse(cad::occtShape(a), cad::occtShape(b)).Shape());
}

cad::Model polygonPrism(const std::vector<Vec2>& pts, double z0, double z1) {
    std::vector<Vec3> p;
    for (const Vec2& v : pts) {
        p.emplace_back(v.x(), v.y(), z0);
    }
    return cad::prismSolid(p, {0, 0, z1 - z0});
}

/// A block with a rounded edge on the held side, a pocket and two holes in it.
cad::Model filletedBlock(double g) {
    cad::Model m = cad::boxSolid({-20, -30, -g}, {40, 60, 20});
    m = cad::modelFromShape(
        filletEdges(cad::occtShape(m), 2.0, [&](const gp_Pnt& a, const gp_Pnt& b) {
            return std::abs(a.Z() + g) < 1e-6 && std::abs(b.Z() + g) < 1e-6;
        }));
    m = cad::subtracted(m, cad::boxSolid({-8, -10, -g - 1}, {16, 20, 4}));
    for (const double y : {-20.0, 20.0}) {
        m = cad::subtracted(m, cad::cylinderSolid({0, y, -g - 1}, Vec3::UnitZ(), 3.3, 30));
    }
    return m;
}

/// One side at an angle to the jaws (as seen from above).
cad::Model angledPlate(double g) {
    return polygonPrism({{-20, -35}, {20, -35}, {20, 5}, {2, 35}, {-20, 35}}, -g, 12 - g);
}

/// A round flange with a hub under it and a bore: two floors.
cad::Model hubbedFlange(double g) {
    cad::Model m = fuse(cad::cylinderSolid({0, 0, -g}, Vec3::UnitZ(), 13, 5),
                        cad::cylinderSolid({0, 0, 4 - g}, Vec3::UnitZ(), 26, 10));
    return cad::subtracted(m, cad::cylinderSolid({0, 0, -g - 1}, Vec3::UnitZ(), 7, 30));
}

/// Slots in its ends and sides, one leaving a thin wall in the jaw, and a step.
cad::Model notchedPlate(double g) {
    cad::Model m = cad::boxSolid({-24, -32, -g}, {48, 64, 14});
    m = cad::subtracted(m, cad::boxSolid({-14, 22, -g - 1}, {9, 20, 20}));       // open to +Y
    m = cad::subtracted(m, cad::boxSolid({-30, -12, -g - 1}, {14, 2, 20}));      // thin, open to -X
    m = cad::subtracted(m, cad::boxSolid({14, -8, -g - 1}, {20, 16, 20}));       // open to +X
    return cad::subtracted(m, cad::boxSolid({-30, -40, -g - 1}, {60, 18, 4.0})); // a step at -Y
}

/// A T seen from above: its head in the fixed jaw, its stem in the moving one.
cad::Model tee(double g) {
    return polygonPrism(
        {{-22, -30}, {-10, -30}, {-10, -9}, {22, -9}, {22, 9}, {-10, 9}, {-10, 30}, {-22, 30}}, -g,
        12 - g);
}

/// Grooves along both sides, below the jaw tops.
cad::Model groovedBlock(double g) {
    cad::Model m = cad::boxSolid({-20, -28, -g}, {40, 56, 18});
    m = cad::subtracted(m, cad::boxSolid({-30, -40, 2.5 - g}, {13, 80, 2}));
    return cad::subtracted(m, cad::boxSolid({17, -40, 2.5 - g}, {13, 80, 2}));
}

/// Every side leans out 5 degrees going up.
cad::Model leaningBlock(double g) {
    const double k = std::tan(5 * std::numbers::pi / 180) * 16;
    BRepOffsetAPI_ThruSections loft(true, true);
    const auto ring = [&](double x, double y, double z) {
        BRepBuilderAPI_MakeWire w;
        const gp_Pnt p[4] = {{-x, -y, z}, {x, -y, z}, {x, y, z}, {-x, y, z}};
        for (int i = 0; i < 4; ++i) {
            w.Add(BRepBuilderAPI_MakeEdge(p[i], p[(i + 1) % 4]).Edge());
        }
        return w.Wire();
    };
    loft.AddWire(ring(20, 28, -g));
    loft.AddWire(ring(20 + k, 28 + k, 16 - g));
    loft.Build();
    return cad::modelFromShape(loft.Shape());
}

/// A round bar lying along the jaws.
cad::Model lyingBar(double g) {
    return cad::cylinderSolid({0, -30, 10 - g}, Vec3::UnitY(), 10, 60);
}

} // namespace

int main(int argc, char** argv) {
    const std::filesystem::path dir = argc > 1 ? argv[1] : ".";
    std::ofstream report(dir / "report.txt");
    const auto say = [&](const std::string& line) {
        report << line << '\n';
        std::puts(line.c_str());
    };
    struct Case {
        const char* name;
        std::function<cad::Model(double)> make;
        Settings s;
        Blank b;
        bool refused = false;
    };
    const Blank b;
    const std::vector<Case> cases{
        {"fillet", filletedBlock, {6, 3, 0, 0}, b},
        {"fillet_relief", filletedBlock, {6, 3, 0, 3}, b},
        {"fillet_clear", filletedBlock, {6, 3, 0.05, 3}, b},
        {"angled", angledPlate, {5, 3, 0, 3}, b},
        {"flange", hubbedFlange, {8, 3, 0, 0}, b},
        {"flange_clear", hubbedFlange, {8, 3, 0.05, 0}, b},
        {"notched", notchedPlate, {7, 3, 0, 0}, b},
        {"notched_relief", notchedPlate, {7, 3, 0, 3}, b},
        {"tee", tee, {6, 3, 0, 0}, b},
        {"grooved", groovedBlock, {7, 3, 0, 0}, b},
        {"bar_deep", lyingBar, {13, 3, 0, 0}, b},
        {"bar_shallow", lyingBar, {6, 3, 0, 0}, b, true},
        {"leaning", leaningBlock, {6, 3, 0, 0}, b, true},
        {"too_wide", filletedBlock, {6, 3, 0, 0}, {35, 55, 30}, true},
        {"through_back", filletedBlock, {6, 3, 0, 0}, {15, 100, 30}, true},
        {"through_floor", filletedBlock, {6, 3, 0, 0}, {35, 100, 6}, true},
        {"no_gap", filletedBlock, {6, 0, 0, 0}, b, true},
    };
    int bad = 0;
    for (const Case& c : cases) {
        char line[400];
        try {
            cad::Model part = c.make(c.s.grip);
            const auto t0 = std::chrono::steady_clock::now();
            Result r = softJaws(part, c.s, c.b);
            const double seconds =
                std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count();
            say(std::string("== ") + c.name + (c.refused ? "  SHOULD HAVE BEEN REFUSED" : ""));
            bad += c.refused ? 1 : 0;
            writeStl(dir / (std::string(c.name) + "_part.stl"), part);
            for (const Jaw& j : r.jaws) {
                const char* n = j.side < 0 ? "fixed" : "moving";
                writeStl(dir / (std::string(c.name) + "_" + n + ".stl"), j.cut);
                // Held: each jaw is in by the clearance. In the jaw, lifted out with the jaws as
                // cut, and the jaw pulled straight back.
                const cad::Model held = moved(j.cut, {-j.side * c.s.clearance, 0, 0});
                const double in = overlap(held, part);
                double lift = 0.0, back = 0.0;
                for (const double z : {0.05, 1.0, 3.0, c.s.grip - 0.5}) {
                    lift = std::max(lift, overlap(j.cut, moved(part, {0, 0, z})));
                }
                for (const double x : {0.05, 1.0, 5.0, 20.0}) {
                    back = std::max(back, overlap(moved(j.cut, {j.side * x, 0, 0}), part));
                }
                std::snprintf(line, sizeof line,
                              "  %-6s floors %zu  touches %.1f mm2 (tallest %.1f mm)  overlap held "
                              "%.4f, lifting %.4f, opening %.4f mm3  faces %zu",
                              n, j.pockets.size(), j.contactArea, j.contactHeight, in, lift, back,
                              j.cut.info().faces);
                say(line);
                for (const Pocket& p : j.pockets) {
                    std::size_t segs = 0, arcs = 0;
                    for (const Region& q : p.area) {
                        for (const auto& v : q.outer.vertices()) {
                            ++segs;
                            arcs += std::abs(v.bulge) > 1e-9 ? 1 : 0;
                        }
                    }
                    std::snprintf(line, sizeof line,
                                  "         floor %.3f  %zu area(s) %zu segments (%zu arcs)",
                                  p.floor, p.area.size(), segs, arcs);
                    say(line);
                }
                if (in > 0.05 || lift > 0.05 || back > 0.05) {
                    say("         DOES NOT FIT");
                    ++bad;
                }
            }
            std::snprintf(
                line, sizeof line,
                "  gap cut %.3f, holding %.3f; corners the cutter can't reach %.4f mm2; %.1f s "
                "(%.1f s of it measuring)",
                c.s.gap, r.held, std::max(r.jaws[0].unreached, r.jaws[1].unreached), seconds,
                measuring);
            say(line);
        } catch (const Refused& e) {
            say(std::string("== ") + c.name + "  refused: " + e.what() +
                (c.refused ? "" : "  UNEXPECTED"));
            bad += c.refused ? 0 : 1;
        } catch (const std::exception& e) {
            say(std::string("== ") + c.name + "  ERROR " + e.what());
            ++bad;
        }
    }
    // Controls: the checks above do see a part that does not fit.
    {
        Settings s{6, 3, 0, 0, false};
        cad::Model part = tee(6);
        const Result r = softJaws(part, s, b);
        const double hook = overlap(moved(r.jaws[0].cut, {-1, 0, 0}), part);
        const double push = overlap(r.jaws[0].cut, moved(part, {-0.1, 0, 0}));
        char line[200];
        std::snprintf(line, sizeof line,
                      "control: outline as it is, fixed jaw opened 1 mm hits the T by %.2f mm3; "
                      "T moved 0.1 mm into the jaw by %.2f mm3",
                      hook, push);
        say(line);
        bad += hook > 1.0 && push > 1.0 ? 0 : 1;
    }
    say(bad ? "FAILED" : "ok");
    return bad ? 1 : 0;
}
