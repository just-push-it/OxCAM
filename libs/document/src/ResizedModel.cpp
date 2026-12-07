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
