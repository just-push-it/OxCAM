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
    std::vector<Ranks> ranks;
    std::array<int, 3> levels{}; ///< Distinct coordinates along each axis.
    std::vector<std::pair<int, int>> edges;
    std::vector<std::vector<int>> faces;
};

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
        std::sort(values.begin(), values.end());
        std::vector<double> levels;
        for (const double v : values) {
            if (levels.empty() || v - levels.back() > kTol) {
                levels.push_back(v);
            }
        }
        s.levels[static_cast<std::size_t>(axis)] = static_cast<int>(levels.size());
        for (std::size_t i = 0; i < s.points.size(); ++i) {
            // The last level not above the coordinate (levels are more than kTol apart).
            const auto at =
                std::upper_bound(levels.begin(), levels.end(), s.points[i][axis] + kTol);
            s.ranks[i][static_cast<std::size_t>(axis)] = static_cast<int>(at - levels.begin()) - 1;
        }
    }
    const auto vertexAt = [&](const Vec3& p) {
        for (std::size_t i = 0; i < s.points.size(); ++i) {
            if ((s.points[i] - p).norm() <= 1e-5) {
                return static_cast<int>(i) + 1;
            }
        }
        return 0;
    };
    const int edges = cad::subShapeCount(model, T::Edge);
    for (int i = 1; i <= edges; ++i) {
        const cad::SubShapeGeometry g = cad::subShapeGeometry(model, T::Edge, i);
        if (g.kind != cad::SubShapeGeometry::Kind::Line) {
            return std::nullopt;
        }
        const Vec3 half = g.direction * (cad::signatureOf(model, T::Edge, i).measure / 2.0);
        const int a = vertexAt(g.point - half);
        const int b = vertexAt(g.point + half);
        if (a == 0 || b == 0 || a == b) {
            return std::nullopt;
        }
        s.edges.emplace_back(std::min(a, b), std::max(a, b));
    }
    const int faces = cad::subShapeCount(model, T::Face);
    for (int i = 1; i <= faces; ++i) {
        std::vector<int> around = cad::faceEdges(model, i);
        std::sort(around.begin(), around.end());
        s.faces.push_back(std::move(around));
    }
    return s;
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
    if (!a || !b || a->levels != b->levels || a->points.size() != b->points.size() ||
        a->edges.size() != b->edges.size() || a->faces.size() != b->faces.size()) {
        return std::nullopt;
    }
    SubShapeMap map;
    // Corners by their ranks.
    std::map<Ranks, int> cornerAt;
    for (std::size_t i = 0; i < b->ranks.size(); ++i) {
        if (!cornerAt.emplace(b->ranks[i], static_cast<int>(i) + 1).second) {
            return std::nullopt;
        }
    }
    for (const Ranks& r : a->ranks) {
        const auto at = cornerAt.find(r);
        if (at == cornerAt.end()) {
            return std::nullopt;
        }
        map.vertices.push_back(at->second);
    }
    // Edges by their two corners.
    std::map<std::pair<int, int>, int> edgeAt;
    for (std::size_t i = 0; i < b->edges.size(); ++i) {
        if (!edgeAt.emplace(b->edges[i], static_cast<int>(i) + 1).second) {
            return std::nullopt;
        }
    }
    for (const auto& [from, to] : a->edges) {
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
    for (std::size_t i = 0; i < b->faces.size(); ++i) {
        if (!faceAt.emplace(b->faces[i], static_cast<int>(i) + 1).second) {
            return std::nullopt;
        }
    }
    for (const std::vector<int>& around : a->faces) {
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

} // namespace ocam::document
