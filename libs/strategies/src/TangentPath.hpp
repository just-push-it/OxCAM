// SPDX-FileCopyrightText: OxCAM contributors
// SPDX-License-Identifier: GPL-3.0-or-later
//
// Paths whose every arc and straight leaves the last one tangent to it (DL-0093): the poses a
// tool goes through, the arcs between two of them, a path written as such arcs, and the loops of
// a region as poses.

#pragma once

#include <ocam/foundation/Math.hpp>
#include <ocam/geom2d/Polyline.hpp>
#include <ocam/geom2d/Region.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <span>
#include <vector>

namespace ocam::strategies::detail {

inline Vec2 unit(double angle) {
    return {std::cos(angle), std::sin(angle)};
}

/// Where the tool stands and the way it faces [rad]. Along a path each heading is the nearest
/// turn from the last (they are not wrapped).
struct Pose {
    Vec2 p = Vec2::Zero();
    double h = 0.0;
};

/// From `s`, `length` along an arc that turns by `turn` over it (left positive; 0: a straight).
Pose onArc(const Pose& s, double turn, double length);

/// An arc of a path, or a straight.
struct PathArc {
    Pose start;
    double turn = 0.0;      ///< [rad], left positive.
    double length = 0.0;    ///< [mm]
    double curvature = 0.0; ///< [1/mm], left positive.

    /// The pose a share `u` (0 to 1) of the way along it.
    Pose at(double u) const { return onArc(start, u * turn, u * length); }
};

/// The two arcs, tangent to each other, from `a` to `b` along both headings (a biarc of equal
/// tangent lengths). Not numbers where there are none: for a turn on the spot, or to a place
/// straight behind.
std::array<PathArc, 2> arcPair(const Pose& a, const Pose& b);

/// The curvature of the tighter of two arcs, without its sign.
inline double tightest(const std::array<PathArc, 2>& arcs) {
    return std::max(std::abs(arcs[0].curvature), std::abs(arcs[1].curvature));
}

/// The path through the poses of `way`: pairs of arcs, tangent to each other and to the headings
/// at the pair's ends, each pair as long as the poses between its ends stay within `tol` of it
/// and their headings within `angle`. No arc is tighter than `radius` (0: no limit): between two
/// poses a pair would have to be, it is the one arc through both, and the heading steps there.
geom2d::Polyline tangentArcs(std::span<const Pose> way, double tol, double angle, double radius);

/// The regions with the arcs of their loops found again: an offset comes back as a polygon, and a
/// path that follows one turns at its corners.
geom2d::Regions rounded(const geom2d::Regions& regions, double tol);

/// A loop along the walls, as poses (the last repeats the first).
struct WallLoop {
    std::vector<Pose> way;
    /// The poses between which it turns tighter than the smallest path radius.
    std::vector<char> tight;
};

/// The loops of `line` as poses at most `step` apart, in the direction of the cut: region loops
/// keep the region on their left, so the wall on their right, as climbing does; the other way
/// round for `climb` false. Marked where they turn tighter than `radius` (0: no limit).
std::vector<WallLoop> wallLoops(const geom2d::Regions& line, double step, bool climb, double radius,
                                double tol);

} // namespace ocam::strategies::detail
