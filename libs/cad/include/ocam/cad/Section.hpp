// SPDX-FileCopyrightText: OxCAM contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include "ocam/cad/Model.hpp"

#include <ocam/foundation/Math.hpp>
#include <ocam/geom2d/Region.hpp>

#include <algorithm>

namespace ocam::cad {

/// Cross-section of the model's solids with the plane Z = z, as regions in XY.
///
/// Lines and circular arcs whose axis is parallel to Z are kept exact (arcs become bulge
/// segments). Other curves are discretized within `curveTolerance` [mm]. Sectioning exactly at
/// the height of a horizontal face is ill-defined; callers should offset z slightly.
geom2d::Regions sectionAtZ(const Model& model, double z, double curveTolerance = 1e-3);

/// Half profile for turning: the section of the model (placed by `toFrame`) with the frame's XZ
/// plane, restricted to x >= 0, as regions in (u = frame z, v = frame x = radius). For a solid of
/// revolution about the frame's Z axis this is its generating profile. Straight segments only.
geom2d::Regions axialProfile(const Model& model, const Transform3& toFrame,
                             double curveTolerance = 1e-3);
/// True when every face of the model is the same all round the frame's Z axis.
bool turnsAboutZ(const Model& model, const Transform3& toFrame);
/// What turning leaves of the model: its axialProfile when it is the same all round (turnsAboutZ),
/// otherwise its silhouette turning about the axis (#386): at each Z every radius at which some
/// angle meets the model (faces that are not the same all round are taken from their triangles,
/// within the tolerance). A cross hole, a flat or a keyway does not make turning leave a gap for
/// it; a gap closed off from outside (a hole across the axis) is filled. Of a part that is not
/// round it can take seconds, so the model keeps it for the frames it was asked for.
geom2d::Regions axialEnvelope(const Model& model, const Transform3& toFrame, double curveTolerance);

struct FaceOutline {
    geom2d::Regions regions; ///< Outer boundary and inner loops (holes) in frame XY.
    double z = 0.0;          ///< Height of the face plane in the frame.
    /// Whether the face's outside (away from the material) faces the frame's +Z: a floor a tool
    /// along that Z comes down onto. False for a face looking down, away from such a tool.
    bool facesUp = true;
};

/// Outline of a planar face (1-based index) expressed in another frame: `toFrame` maps model
/// coordinates to that frame (for example model -> project -> setup WCS). The face must be
/// perpendicular to the frame's Z axis, otherwise Error(InvalidArgument). Arcs stay exact.
/// Without `keepOpenHoles` an inner loop is left out when every face next to it lies on the
/// face's material side (below a floor facing up): a hole or a deeper step going on down, which
/// a pocket clears over, unlike an island standing up from it. What stands inside such a hole and
/// comes up past the face (a boss in a recess) stays an island, by its outline at the face.
FaceOutline faceOutline(const Model& model, int faceIndex, const Transform3& toFrame,
                        double curveTolerance = 1e-3, bool keepOpenHoles = true);

/// A face going up from a floor (sidesFromFloor).
struct FloorSide {
    int face = 0;     ///< 1-based index.
    double top = 0.0; ///< Its highest point along the frame's Z.
};

/// The faces that lead up from a flat face (1-based index, perpendicular to the frame's Z) by
/// shared edges, through faces that lie between its height and `topZ` and are not flat across Z
/// themselves: the fillet at its foot, a drafted or straight wall, the round over it. Upright
/// ones are among them.
std::vector<FloorSide> sidesFromFloor(const Model& model, int faceIndex, const Transform3& toFrame,
                                      double topZ);

/// Closed loops chained from edges (1-based indices, any order and direction) in another frame,
/// flattened onto the frame's XY plane; `z` is their lowest point. Throws
/// Error(InvalidArgument) when the edges do not chain into closed loops, naming the gap (in the
/// frame's coordinates).
FaceOutline edgeLoops(const Model& model, const std::vector<int>& edgeIndices,
                      const Transform3& toFrame, double curveTolerance = 1e-3);

/// How near the ends of two edges are when edgeChains, discretizing within `curveTolerance`,
/// chains them: one rule for every chain of edges (openChainJoin too).
constexpr double chainJoinTolerance(double curveTolerance) {
    return std::max(1e-4, 10.0 * curveTolerance);
}

/// A chain of edges flattened onto a frame's XY plane.
struct EdgeChain {
    geom2d::Polyline path; ///< Closed when the chain ends where it starts.
    double z = 0.0;        ///< Its lowest point along the frame's Z.
};

/// The edges (1-based indices, any order and direction) chained end to end in space, open or
/// closed, in another frame and flattened onto its XY plane: one chain per run of edges that
/// meet (where three meet, a chain goes on along one of them). Lines and arcs about the frame's
/// Z stay exact; other curves are discretized within `curveTolerance`. Edges along the frame's
/// Z alone give no chain.
std::vector<EdgeChain> edgeChains(const Model& model, const std::vector<int>& edgeIndices,
                                  const Transform3& toFrame, double curveTolerance = 1e-3);

} // namespace ocam::cad
