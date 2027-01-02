// SPDX-FileCopyrightText: OxCAM contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#include "ocam/cad/FloorRim.hpp"

#include "ModelImpl.hpp"

#include <ocam/foundation/Error.hpp>

#include <BRepAdaptor_Curve.hxx>
#include <BRepAdaptor_Surface.hxx>
#include <BRepTools.hxx>
#include <BRep_Tool.hxx>
#include <Geom2d_Curve.hxx>
#include <NCollection_IndexedDataMap.hxx>
#include <NCollection_List.hxx>
#include <TopExp.hxx>
#include <TopExp_Explorer.hxx>
#include <TopTools_ShapeMapHasher.hxx>
#include <TopoDS.hxx>
#include <TopoDS_Edge.hxx>
#include <TopoDS_Face.hxx>
#include <TopoDS_Wire.hxx>
#include <algorithm>
#include <cmath>
#include <limits>
#include <optional>

namespace ocam::cad {
namespace {

constexpr double kLevel = 1e-3;   ///< A slope this small is level: look at the whole face.
constexpr double kAbout = 1e-4;   ///< Heights nearer than this are the same [mm].
constexpr double kSteeper = 0.02; ///< Of a normal's Z: about a degree, off upright.

/// A face seen from one of its edges, at the edge's middle.
struct Look {
    double slope = 0.0;   ///< Of the way into the face, square to the edge (1 = straight up).
    double normalZ = 0.0; ///< Of the face's outside.
};

struct Extent {
    double low = std::numeric_limits<double>::infinity();
    double high = -std::numeric_limits<double>::infinity();
};

class Rim {
public:
    Rim(const Model& model, int faceIndex, const Transform3& toFrame) : toFrame_(toFrame) {
        TopExp::MapShapes(model.impl().shape, TopAbs_FACE, faces_);
        TopExp::MapShapes(model.impl().shape, TopAbs_EDGE, edges_);
        TopExp::MapShapesAndAncestors(model.impl().shape, TopAbs_EDGE, TopAbs_FACE, edgeFaces_);
        if (faceIndex < 1 || faceIndex > faces_.Extent()) {
            throw Error(ErrorCode::InvalidArgument, "face index out of range");
        }
        floor_ = faceIndex;
        floorZ_ = extentOf(floor_).low;
        seen_.assign(static_cast<std::size_t>(faces_.Extent()) + 1, 0);
        seen_[static_cast<std::size_t>(floor_)] = 1;
        in_ = seen_;
    }

    FloorRim find() {
        const TopoDS_Face& floor = face(floor_);
        const TopoDS_Wire outer = BRepTools::OuterWire(floor);
        for (TopExp_Explorer wx(floor, TopAbs_WIRE); wx.More(); wx.Next()) {
            const bool outline = wx.Current().IsSame(outer);
            for (TopExp_Explorer ex(wx.Current(), TopAbs_EDGE); ex.More(); ex.Next()) {
                const TopoDS_Edge& edge = TopoDS::Edge(ex.Current());
                const std::vector<int> beside = across(edge, floor_);
                bool wall = beside.empty(); // a surface's own border says nothing
                for (const int f : beside) {
                    if (rises(edge, f)) {
                        wall = true;
                        addFoot(f);
                    }
                }
                if (outline && !wall) {
                    addOpen(edge);
                }
            }
        }
        // The feet's own ends, where the next face goes down from them: an edge up their side, not
        // the one along their top.
        std::vector<int> leaning = out_.feet;
        leaning.insert(leaning.end(), out_.walls.begin(), out_.walls.end());
        for (const int f : leaning) {
            const Extent faceZ = extentOf(f);
            for (TopExp_Explorer ex(face(f), TopAbs_EDGE); ex.More(); ex.Next()) {
                const TopoDS_Edge& edge = TopoDS::Edge(ex.Current());
                const Extent z = extentOf(edge);
                if (z.low > faceZ.low + 10.0 * kAbout || z.high < z.low + 10.0 * kAbout) {
                    continue;
                }
                const std::vector<int> beside = across(edge, f);
                if (!beside.empty() && std::all_of(beside.begin(), beside.end(), [&](int g) {
                        return !in_[static_cast<std::size_t>(g)] && falls(edge, g);
                    })) {
                    addOpen(edge);
                }
            }
        }
        return std::move(out_);
    }

private:
    const TopoDS_Face& face(int f) const { return TopoDS::Face(faces_(f)); }

    double heightOf(const gp_Pnt& p) const { return (toFrame_ * Vec3(p.X(), p.Y(), p.Z())).z(); }

    Extent extentOf(const TopoDS_Edge& edge) const {
        Extent out;
        if (BRep_Tool::Degenerated(edge)) {
            return out;
        }
        const BRepAdaptor_Curve curve(edge);
        const double t0 = curve.FirstParameter();
        const double t1 = curve.LastParameter();
        for (int k = 0; k <= 16; ++k) {
            const double z = heightOf(curve.Value(t0 + (t1 - t0) * k / 16.0));
            out.low = std::min(out.low, z);
            out.high = std::max(out.high, z);
        }
        return out;
    }

    Extent extentOf(int f) const {
        Extent out;
        for (TopExp_Explorer ex(face(f), TopAbs_EDGE); ex.More(); ex.Next()) {
            const Extent z = extentOf(TopoDS::Edge(ex.Current()));
            out.low = std::min(out.low, z.low);
            out.high = std::max(out.high, z.high);
        }
        return out;
    }

    /// The faces on `edge` but `f`, each once.
    std::vector<int> across(const TopoDS_Edge& edge, int f) const {
        std::vector<int> out;
        if (const int k = edgeFaces_.FindIndex(edge); k > 0) {
            for (const TopoDS_Shape& next : edgeFaces_(k)) {
                const int g = faces_.FindIndex(next);
                if (g > 0 && g != f && std::find(out.begin(), out.end(), g) == out.end()) {
                    out.push_back(g);
                }
            }
        }
        return out;
    }

    std::optional<Look> look(const TopoDS_Edge& edge, int f) const {
        for (TopExp_Explorer ex(face(f), TopAbs_EDGE); ex.More(); ex.Next()) {
            const TopoDS_Edge& own = TopoDS::Edge(ex.Current()); // as the face runs it
            if (!own.IsSame(edge) || BRep_Tool::Degenerated(own)) {
                continue;
            }
            double t0 = 0.0;
            double t1 = 0.0;
            const occ::handle<Geom2d_Curve> pcurve =
                BRep_Tool::CurveOnSurface(own, face(f), t0, t1);
            if (pcurve.IsNull()) {
                continue;
            }
            const double t = 0.5 * (t0 + t1);
            gp_Pnt at;
            gp_Vec tangent;
            BRepAdaptor_Curve(own).D1(t, at, tangent);
            const gp_Pnt2d uv = pcurve->Value(t);
            gp_Vec du;
            gp_Vec dv;
            BRepAdaptor_Surface(face(f), false).D1(uv.X(), uv.Y(), at, du, dv);
            gp_Vec normal = du.Crossed(dv);
            if (normal.Magnitude() < 1e-12 || tangent.Magnitude() < 1e-12) {
                continue;
            }
            // The explorer gives an edge as the face's outside has it, the face on its left.
            if (face(f).Orientation() == TopAbs_REVERSED) {
                normal.Reverse();
            }
            if (own.Orientation() == TopAbs_REVERSED) {
                tangent.Reverse();
            }
            const auto up = [&](const gp_Vec& v) {
                return (toFrame_.linear() * Vec3(v.X(), v.Y(), v.Z())).normalized().z();
            };
            return Look{up(normal.Crossed(tangent)), up(normal)};
        }
        return std::nullopt;
    }

    bool rises(const TopoDS_Edge& edge, int f) const {
        const auto l = look(edge, f);
        if (!l) {
            return true; // not known: a wall, as before open sides were looked for
        }
        if (std::abs(l->slope) > kLevel) {
            return l->slope > 0.0;
        }
        // Level where it starts (a fillet): where the face goes from there.
        const Extent at = extentOf(edge);
        const Extent whole = extentOf(f);
        return whole.high - at.high > kAbout && whole.high - at.high > at.low - whole.low;
    }

    bool falls(const TopoDS_Edge& edge, int f) const {
        const auto l = look(edge, f);
        if (!l) {
            return false;
        }
        if (std::abs(l->slope) > kLevel) {
            return l->slope < 0.0;
        }
        const Extent at = extentOf(edge);
        const Extent whole = extentOf(f);
        return at.low - whole.low > kAbout && at.low - whole.low > whole.high - at.high;
    }

    /// The Z of the face's outside at its lowest and at its highest edge.
    std::pair<double, double> leaning(int f) const {
        double lowest = std::numeric_limits<double>::infinity();
        double highest = -lowest;
        std::pair<double, double> out{0.0, 0.0};
        for (TopExp_Explorer ex(face(f), TopAbs_EDGE); ex.More(); ex.Next()) {
            const TopoDS_Edge& edge = TopoDS::Edge(ex.Current());
            const Extent z = extentOf(edge);
            const auto l = look(edge, f);
            if (!l) {
                continue;
            }
            const double middle = 0.5 * (z.low + z.high);
            if (middle < lowest - kAbout) {
                lowest = middle;
                out.first = l->normalZ;
            }
            if (middle > highest + kAbout) {
                highest = middle;
                out.second = l->normalZ;
            }
        }
        return out;
    }

    /// Takes `f`, a face that goes up from the floor or meets a foot at its height, when it is the
    /// foot of a wall: with the other feet beside it and the drafted wall over it.
    void addFoot(int f) {
        std::vector<int> open{f};
        while (!open.empty()) {
            const int g = open.back();
            open.pop_back();
            if (seen_[static_cast<std::size_t>(g)]) {
                continue;
            }
            if (std::abs(extentOf(g).low - floorZ_) > kAbout) {
                continue; // no foot, but a wall over another one perhaps
            }
            seen_[static_cast<std::size_t>(g)] = 1;
            const auto [low, high] = leaning(g);
            if (low < kSteeper || high < -kSteeper) {
                continue; // upright, or leaning over the floor
            }
            bool foot = high < low - kSteeper; // a radius: steeper on the way up
            std::vector<int> next;
            for (TopExp_Explorer ex(face(g), TopAbs_EDGE); ex.More(); ex.Next()) {
                const TopoDS_Edge& edge = TopoDS::Edge(ex.Current());
                const bool above = extentOf(edge).low > floorZ_ + kAbout;
                const auto own = look(edge, g);
                for (const int h : across(edge, g)) {
                    next.push_back(h);
                    const auto l = look(edge, h);
                    foot = foot || (above && l && own && rises(edge, h) &&
                                    l->normalZ < own->normalZ - kSteeper &&
                                    l->normalZ > -kSteeper); // a chamfer with a wall over it
                }
            }
            if (!foot) {
                continue;
            }
            take(g, out_.feet);
            // What goes on over it, which can be several faces one over the other: the rest of a
            // radius that is split, as long as it gets steeper, then the wall.
            std::vector<std::pair<int, bool>> under{{g, true}};
            while (!under.empty()) {
                const auto [u, isFoot] = under.back();
                under.pop_back();
                for (TopExp_Explorer ex(face(u), TopAbs_EDGE); ex.More(); ex.Next()) {
                    const TopoDS_Edge& edge = TopoDS::Edge(ex.Current());
                    for (const int h : across(edge, u)) {
                        if (!seen_[static_cast<std::size_t>(h)] && isWallOver(edge, u, h)) {
                            seen_[static_cast<std::size_t>(h)] = 1;
                            const auto [from, to] = leaning(h);
                            const bool more = isFoot && to < from - kSteeper;
                            take(h, more ? out_.feet : out_.walls);
                            under.emplace_back(h, more);
                        }
                    }
                }
            }
            open.insert(open.end(), next.begin(), next.end());
        }
    }

    /// Whether `h` goes up from the edge along the top of the foot `g`, with draft, no less steep
    /// than it and not rounding over.
    bool isWallOver(const TopoDS_Edge& edge, int g, int h) const {
        if (extentOf(edge).low < floorZ_ + kAbout || !rises(edge, h)) {
            return false;
        }
        const auto own = look(edge, g);
        const auto l = look(edge, h);
        const auto [low, high] = leaning(h);
        return own && l && l->normalZ > 1e-4 && l->normalZ <= own->normalZ + kSteeper &&
               high <= low + kSteeper && high > -1e-4;
    }

    void take(int f, std::vector<int>& as) {
        in_[static_cast<std::size_t>(f)] = 1;
        as.push_back(f);
    }

    void addOpen(const TopoDS_Edge& edge) {
        const int e = edges_.FindIndex(edge);
        if (e > 0 && std::find(out_.open.begin(), out_.open.end(), e) == out_.open.end()) {
            out_.open.push_back(e);
        }
    }

    Transform3 toFrame_;
    ShapeIndexMap faces_;
    ShapeIndexMap edges_;
    NCollection_IndexedDataMap<TopoDS_Shape, NCollection_List<TopoDS_Shape>,
                               TopTools_ShapeMapHasher>
        edgeFaces_;
    int floor_ = 0;
    double floorZ_ = 0.0;
    std::vector<char> seen_; ///< Per face: looked at.
    std::vector<char> in_;   ///< Per face: the floor, one of the feet or a wall over one.
    FloorRim out_;
};

} // namespace

FloorRim floorRim(const Model& model, int faceIndex, const Transform3& toFrame) {
    return Rim(model, faceIndex, toFrame).find();
}

} // namespace ocam::cad
