// SPDX-FileCopyrightText: OxCAM contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#include "ocam/document/ResizedModel.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <map>
#include <utility>

namespace ocam::document {
namespace {

constexpr double kTol = 1e-6;

using Ranks = std::array<int, 3>;

/// A solid as its corners' ranks along the axes, its edges as corner pairs and its faces as
/// edge sets (all by 1-based index, in the model's order).
struct Skeleton {
    std::vector<Vec3> points;
    std::vector<Ranks> ranks; ///< Among all corners, per axis.
    std::vector<std::pair<int, int>> edges;
    std::vector<std::vector<int>> faces;
};

/// Each value's rank among the distinct ones (equal within kTol share one).
std::vector<int> ranked(const std::vector<double>& values) {
    std::vector<double> levels = values;
    std::sort(levels.begin(), levels.end());
    std::vector<double> distinct;
    for (const double v : levels) {
        if (distinct.empty() || v - distinct.back() > kTol) {
            distinct.push_back(v);
        }
    }
    std::vector<int> out;
    for (const double v : values) {
        // The last level not above the value (levels are more than kTol apart).
        const auto at = std::upper_bound(distinct.begin(), distinct.end(), v + kTol);
        out.push_back(static_cast<int>(at - distinct.begin()) - 1);
    }
    return out;
}

std::optional<Skeleton> skeletonOf(const cad::Model& model) {
    using T = cad::SubShapeType;
    Skeleton s;
    const int vertices = cad::subShapeCount(model, T::Vertex);
    for (int i = 1; i <= vertices; ++i) {
        s.points.push_back(cad::subShapeGeometry(model, T::Vertex, i).point);
    }
    s.ranks.assign(s.points.size(), Ranks{});
    for (int axis = 0; axis < 3; ++axis) {
        std::vector<double> values;
        for (const Vec3& p : s.points) {
            values.push_back(p[axis]);
        }
        const std::vector<int> rank = ranked(values);
        for (std::size_t i = 0; i < s.points.size(); ++i) {
            s.ranks[i][static_cast<std::size_t>(axis)] = rank[i];
        }
    }
    const int edges = cad::subShapeCount(model, T::Edge);
    for (int i = 1; i <= edges; ++i) {
        const std::pair<int, int> ends = cad::edgeVertices(model, i);
        if (ends.first == 0 || ends.second == 0) {
            return std::nullopt;
        }
        s.edges.push_back(ends);
    }
    const int faces = cad::subShapeCount(model, T::Face);
    for (int i = 1; i <= faces; ++i) {
        std::vector<int> around = cad::faceEdges(model, i);
        std::sort(around.begin(), around.end());
        s.faces.push_back(std::move(around));
    }
    return s;
}

/// The corners' keys: their ranks along the axes, but along `relative` (0, 1, 2; none: -1) the
/// rank among the corners on the same line only (those with the same two other ranks).
std::vector<Ranks> keysOf(const Skeleton& s, int relative) {
    std::vector<Ranks> keys = s.ranks;
    if (relative < 0) {
        return keys;
    }
    const std::size_t axis = static_cast<std::size_t>(relative);
    std::map<Ranks, std::vector<std::size_t>> lines;
    for (std::size_t i = 0; i < keys.size(); ++i) {
        Ranks line = keys[i];
        line[axis] = 0;
        lines[line].push_back(i);
    }
    for (const auto& [line, on] : lines) {
        std::vector<double> values;
        for (const std::size_t i : on) {
            values.push_back(s.points[i][relative]);
        }
        const std::vector<int> rank = ranked(values);
        for (std::size_t k = 0; k < on.size(); ++k) {
            keys[on[k]][axis] = rank[k];
        }
    }
    return keys;
}

/// The match of `a` on `b` with these corner keys, when it is one to one.
std::optional<SubShapeMap> matched(const Skeleton& a, const Skeleton& b,
                                   const std::vector<Ranks>& keysA,
                                   const std::vector<Ranks>& keysB) {
    SubShapeMap map;
    // Corners by their keys.
    std::map<Ranks, int> cornerAt;
    for (std::size_t i = 0; i < keysB.size(); ++i) {
        if (!cornerAt.emplace(keysB[i], static_cast<int>(i) + 1).second) {
            return std::nullopt;
        }
    }
    for (const Ranks& r : keysA) {
        const auto at = cornerAt.find(r);
        if (at == cornerAt.end()) {
            return std::nullopt;
        }
        map.vertices.push_back(at->second);
    }
    // Edges by their two corners.
    std::map<std::pair<int, int>, int> edgeAt;
    for (std::size_t i = 0; i < b.edges.size(); ++i) {
        if (!edgeAt.emplace(b.edges[i], static_cast<int>(i) + 1).second) {
            return std::nullopt;
        }
    }
    for (const auto& [from, to] : a.edges) {
        const int p = map.vertices[static_cast<std::size_t>(from) - 1];
        const int q = map.vertices[static_cast<std::size_t>(to) - 1];
        const auto at = edgeAt.find({std::min(p, q), std::max(p, q)});
        if (at == edgeAt.end()) {
            return std::nullopt;
        }
        map.edges.push_back(at->second);
    }
    // Faces by their edges.
    std::map<std::vector<int>, int> faceAt;
    for (std::size_t i = 0; i < b.faces.size(); ++i) {
        if (!faceAt.emplace(b.faces[i], static_cast<int>(i) + 1).second) {
            return std::nullopt;
        }
    }
    for (const std::vector<int>& around : a.faces) {
        std::vector<int> moved;
        for (const int e : around) {
            if (e < 1 || e > static_cast<int>(map.edges.size())) {
                return std::nullopt;
            }
            moved.push_back(map.edges[static_cast<std::size_t>(e) - 1]);
        }
        std::sort(moved.begin(), moved.end());
        const auto at = faceAt.find(moved);
        if (at == faceAt.end()) {
            return std::nullopt;
        }
        map.faces.push_back(at->second);
    }
    return map;
}

} // namespace

int SubShapeMap::of(cad::SubShapeType type, int index) const noexcept {
    const std::vector<int>& map = type == cad::SubShapeType::Face   ? faces
                                  : type == cad::SubShapeType::Edge ? edges
                                                                    : vertices;
    return index >= 1 && index <= static_cast<int>(map.size())
               ? map[static_cast<std::size_t>(index) - 1]
               : 0;
}

namespace {

/// A face as sharedSubShapes compares it, and the faces at each edge and corner.
struct Surfaces {
    std::vector<cad::SubShapeGeometry> faces;
    std::vector<std::vector<int>> edgeFaces;   ///< Per edge, the 1-based faces at it, sorted.
    std::vector<std::vector<int>> cornerFaces; ///< Per corner, likewise.
};

Surfaces surfacesOf(const cad::Model& model) {
    using T = cad::SubShapeType;
    Surfaces s;
    const int faces = cad::subShapeCount(model, T::Face);
    const int edges = cad::subShapeCount(model, T::Edge);
    s.edgeFaces.assign(static_cast<std::size_t>(edges), {});
    s.cornerFaces.assign(static_cast<std::size_t>(cad::subShapeCount(model, T::Vertex)), {});
    std::vector<std::pair<int, int>> ends;
    for (int e = 1; e <= edges; ++e) {
        ends.push_back(cad::edgeVertices(model, e));
    }
    const auto add = [](std::vector<int>& to, int face) {
        if (std::find(to.begin(), to.end(), face) == to.end()) {
            to.push_back(face);
        }
    };
    for (int f = 1; f <= faces; ++f) {
        s.faces.push_back(cad::subShapeGeometry(model, T::Face, f));
        for (const int e : cad::faceEdges(model, f)) {
            if (e < 1 || e > edges) {
                continue;
            }
            add(s.edgeFaces[static_cast<std::size_t>(e) - 1], f);
            for (const int v : {ends[static_cast<std::size_t>(e) - 1].first,
                                ends[static_cast<std::size_t>(e) - 1].second}) {
                if (v >= 1 && v <= static_cast<int>(s.cornerFaces.size())) {
                    add(s.cornerFaces[static_cast<std::size_t>(v) - 1], f);
                }
            }
        }
    }
    return s;
}

/// Faces that may be one another: the same kind, and the same direction.
bool alike(const cad::SubShapeGeometry& a, const cad::SubShapeGeometry& b) {
    using Kind = cad::SubShapeGeometry::Kind;
    if (a.kind != b.kind) {
        return false;
    }
    switch (a.kind) {
    case Kind::Plane:
        return (a.direction - b.direction).norm() < kTol;
    case Kind::Cylinder:
        return std::abs(std::abs(a.direction.dot(b.direction)) - 1.0) < kTol &&
               std::abs(a.radius - b.radius) < kTol;
    default:
        return false; // nothing else is on a blank
    }
}

/// Whether the plane face `g` is the outermost of the faces that face its way: one the solid
/// ends at (its bottom, an end), not one inside it (a slot's floor, a shoulder).
bool outermost(const Surfaces& s, const cad::SubShapeGeometry& g) {
    const double own = g.point.dot(g.direction);
    for (const cad::SubShapeGeometry& o : s.faces) {
        if (alike(g, o) && o.point.dot(g.direction) > own + kTol) {
            return false;
        }
    }
    return true;
}

/// How many faces lie in the plane of the plane face `g` (itself included).
int inPlane(const Surfaces& s, const cad::SubShapeGeometry& g) {
    int n = 0;
    for (const cad::SubShapeGeometry& o : s.faces) {
        n += alike(g, o) && std::abs((o.point - g.point).dot(g.direction)) < kTol ? 1 : 0;
    }
    return n;
}

/// Per item of `from` (its faces, sorted), the one item of `to` with the same faces once
/// mapped; 0 when a face is not mapped or either side has more than one such item.
std::vector<int> byFaces(const std::vector<std::vector<int>>& from,
                         const std::vector<std::vector<int>>& to, const std::vector<int>& faces,
                         std::size_t least) {
    std::map<std::vector<int>, std::vector<int>> at;
    for (std::size_t i = 0; i < to.size(); ++i) {
        std::vector<int> key = to[i];
        std::sort(key.begin(), key.end());
        at[key].push_back(static_cast<int>(i) + 1);
    }
    std::map<std::vector<int>, int> count;
    std::vector<std::vector<int>> keys;
    for (const std::vector<int>& around : from) {
        std::vector<int> key;
        for (const int f : around) {
            const int moved = faces[static_cast<std::size_t>(f) - 1];
            if (moved == 0) {
                key.clear();
                break;
            }
            key.push_back(moved);
        }
        std::sort(key.begin(), key.end());
        if (key.size() < least || key.size() != around.size()) {
            key.clear();
        }
        ++count[key];
        keys.push_back(std::move(key));
    }
    std::vector<int> out;
    for (const std::vector<int>& key : keys) {
        const auto found = at.find(key);
        out.push_back(!key.empty() && count[key] == 1 && found != at.end() &&
                              found->second.size() == 1
                          ? found->second.front()
                          : 0);
    }
    return out;
}

} // namespace

SubShapeMap sharedSubShapes(const cad::Model& before, const cad::Model& after) {
    SubShapeMap map;
    if (before.isNull() || after.isNull()) {
        return map;
    }
    const Surfaces a = surfacesOf(before);
    const Surfaces b = surfacesOf(after);
    // A plane the solid ends at is one it ends at still (the bottom is not a slot's floor,
    // however near their middles), with as many faces in it: what a plane is compared by.
    const auto planes = [](const Surfaces& s) {
        std::vector<std::pair<bool, int>> out;
        for (const cad::SubShapeGeometry& g : s.faces) {
            const bool plane = g.kind == cad::SubShapeGeometry::Kind::Plane;
            out.emplace_back(plane && outermost(s, g), plane ? inPlane(s, g) : 0);
        }
        return out;
    };
    const std::vector<std::pair<bool, int>> planesA = planes(a);
    const std::vector<std::pair<bool, int>> planesB = planes(b);
    // The nearest face alike that may be this one, each way; 0: none.
    const auto nearest = [](const cad::SubShapeGeometry& g, const std::pair<bool, int>& as,
                            const Surfaces& in, const std::vector<std::pair<bool, int>>& inAs) {
        int best = 0;
        double bestDistance = 0.0;
        for (std::size_t i = 0; i < in.faces.size(); ++i) {
            const double d = (in.faces[i].point - g.point).norm();
            if (alike(g, in.faces[i]) && as == inAs[i] && (best == 0 || d < bestDistance)) {
                best = static_cast<int>(i) + 1;
                bestDistance = d;
            }
        }
        return best;
    };
    for (std::size_t i = 0; i < a.faces.size(); ++i) {
        const cad::SubShapeGeometry& g = a.faces[i];
        int to = nearest(g, planesA[i], b, planesB);
        if (to > 0) {
            const std::size_t j = static_cast<std::size_t>(to) - 1;
            if (nearest(b.faces[j], planesB[j], a, planesA) != static_cast<int>(i) + 1) {
                to = 0; // each is the other's nearest, or neither is the other
            }
        }
        map.faces.push_back(to);
    }
    map.edges = byFaces(a.edgeFaces, b.edgeFaces, map.faces, 2);
    map.vertices = byFaces(a.cornerFaces, b.cornerFaces, map.faces, 3);
    return map;
}

std::optional<SubShapeMap> resizedSubShapes(const cad::Model& before, const cad::Model& after) {
    if (before.isNull() || after.isNull()) {
        return std::nullopt;
    }
    const auto a = skeletonOf(before);
    const auto b = skeletonOf(after);
    if (!a || !b || a->points.size() != b->points.size() || a->edges.size() != b->edges.size() ||
        a->faces.size() != b->faces.size()) {
        return std::nullopt;
    }
    // The corners' ranks along every axis first; then with the rank along one axis taken on each
    // line only, which does not mind corners of different lines passing each other along it.
    for (const int relative : {-1, 0, 1, 2}) {
        if (auto map = matched(*a, *b, keysOf(*a, relative), keysOf(*b, relative))) {
            return map;
        }
    }
    return std::nullopt;
}

} // namespace ocam::document
