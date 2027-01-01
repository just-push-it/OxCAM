// SPDX-FileCopyrightText: OxCAM contributors
// SPDX-License-Identifier: GPL-3.0-or-later
//
// A region read as a depth on a grid of nodes: what a clearing reads the cutter's load and the
// room left at the walls on (DL-0093).

#pragma once

#include <ocam/foundation/Math.hpp>
#include <ocam/geom2d/Bounds.hpp>
#include <ocam/geom2d/Region.hpp>

#include <cstddef>
#include <cstdint>
#include <utility>
#include <vector>

namespace ocam::strategies::detail {

/// How deep in a region a point lies: its distance to the region's edge, negative outside it,
/// kept on a grid of nodes (to `band` cells either side of the edge, no further) and read
/// between them by bilinear interpolation. So the edge lies where it is, not where a cell's
/// centre puts it: a straight one exactly, one of radius R to cell² / 8R; a sharp corner is
/// rounded by a fraction of a cell.
class DepthField {
public:
    using Log = std::vector<std::pair<std::uint32_t, float>>; ///< Nodes changed, as they were.

    DepthField(const geom2d::Aabb2& box, double cell, double band);

    /// Puts the regions into the (empty) field, their arcs to `tol`.
    void fill(const geom2d::Regions& regions, double tol);

    /// The depth at `p`; outside the grid, that of the region's outside.
    double at(const Vec2& p) const {
        const double x = (p.x() - origin_.x()) * inverse_;
        const double y = (p.y() - origin_.y()) * inverse_;
        if (!(x >= 0.0 && y >= 0.0 && x < nx_ - 1 && y < ny_ - 1)) {
            return -band_;
        }
        const int i = static_cast<int>(x);
        const int j = static_cast<int>(y);
        const double u = x - i;
        const double w = y - j;
        const auto between = [u](float a, float b) {
            return static_cast<double>(a) + u * static_cast<double>(b - a);
        };
        const float* row = &depth_[index(i, j)];
        const double lower = between(row[0], row[1]);
        const double upper = between(row[nx_], row[nx_ + 1]);
        return lower + w * (upper - lower);
    }

    /// What counts as cut: deeper than `film` before, no deeper after; where `of` is given (a
    /// field of the same grid), only what lies in its region.
    struct Counted {
        double film = 0.0;
        const DepthField* of = nullptr;
    };
    /// Takes out what a disk of `radius` at `c` covers. Returns whether anything counted.
    bool cutAt(const Vec2& c, double radius, const Counted& counted, Log* log = nullptr);
    /// The same, of the disk going straight on from `a`, where it has cut already, to `b`.
    bool cutOn(const Vec2& a, const Vec2& b, double radius, const Counted& counted,
               Log* log = nullptr);
    /// Undoes what `log` holds from its `first` entry on.
    void restore(const Log& log, std::size_t first = 0);

    /// Whether anything that counts lies within `radius` of `c` (at the nodes).
    bool anyWithin(const Vec2& c, double radius, const Counted& counted) const;

private:
    std::size_t index(int i, int j) const {
        return static_cast<std::size_t>(j) * static_cast<std::size_t>(nx_) +
               static_cast<std::size_t>(i);
    }
    bool counts(std::size_t node, const Counted& counted) const {
        return static_cast<double>(depth_[node]) > counted.film &&
               (counted.of == nullptr || counted.of->depth_[node] > 0.0F);
    }
    bool sweep(const Vec2& a, const Vec2& b, double radius, bool on, const Counted& counted,
               Log* log);
    /// Calls f(point, node) for the nodes of the box round `a` and `b` grown by `margin`.
    template <typename F> void nodesNear(const Vec2& a, const Vec2& b, double margin, F f) const;

    Vec2 origin_;
    double cell_;
    double inverse_;
    double band_; ///< How far either side of an edge the depths are kept [mm].
    float clear_; ///< The depth kept further outside than that.
    int nx_ = 0;
    int ny_ = 0;
    std::vector<float> depth_;
};

} // namespace ocam::strategies::detail
