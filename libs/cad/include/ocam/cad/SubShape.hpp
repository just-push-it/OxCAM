// SPDX-FileCopyrightText: OxCAM contributors
// SPDX-License-Identifier: GPL-3.0-or-later
//
// Persistent references to faces and edges. Index-based references break when a model is
// re-imported or edited upstream, so each reference also stores a geometric signature that is
// used to find the same sub-shape again.

#pragma once

#include "ocam/cad/Model.hpp"

#include <ocam/foundation/Math.hpp>

#include <optional>
#include <utility>
#include <vector>

namespace ocam::cad {

enum class SubShapeType { Face, Edge, Vertex };

struct ShapeSignature {
    Vec3 centroid = Vec3::Zero(); ///< Centre of mass of the face or edge [mm].
    Vec3 direction =
        Vec3::Zero();     ///< Plane normal, cylinder/cone axis or line direction; zero otherwise.
    double measure = 0.0; ///< Area (faces) or length (edges).

    bool operator==(const ShapeSignature&) const = default;
};

/// The exact geometry of a face, edge or vertex, for picking on the B-rep (DL-0037).
struct SubShapeGeometry {
    enum class Kind { Plane, Cylinder, Cone, Sphere, Surface, Line, Circle, Curve, Point };
    Kind kind = Kind::Point;
    /// Plane and other surfaces: the face's area centroid. Cylinder, cone: the point of the axis
    /// nearest the face's centroid. Sphere: its centre. Line: the edge's middle. Circle (or arc):
    /// its centre. Other curves: the edge's centre of mass. Point: the vertex.
    Vec3 point = Vec3::Zero();
    /// Plane: the outward normal. Cylinder, cone: the axis (unit, either sense). Line: its
    /// direction. Circle: the normal of its plane (its axis). Zero otherwise.
    Vec3 direction = Vec3::Zero();
    double radius = 0.0; ///< Cylinder, sphere, circle (arc); cone: at `point`.
    /// Cylinder, cone: the axis's points level with the face's two ends (a bore's mouth and its
    /// bottom), lowest along `direction` first. Other faces: `point`; edges and vertices: zero.
    Vec3 axisStart = Vec3::Zero();
    Vec3 axisEnd = Vec3::Zero();
    /// Cylinder, cone: the radius at `axisStart` and at `axisEnd` (a cylinder's both `radius`).
    double startRadius = 0.0;
    double endRadius = 0.0;
    /// Cylinders, cones and circles have an axis (`point`, `direction`).
    bool hasAxis() const noexcept {
        return kind == Kind::Cylinder || kind == Kind::Cone || kind == Kind::Circle;
    }
};

/// The geometry of the sub-shape at a 1-based index (model coordinates). Throws
/// Error(InvalidArgument) if out of range.
SubShapeGeometry subShapeGeometry(const Model& model, SubShapeType type, int index);

/// The solid a face, edge or vertex belongs to (1-based, in solidsOf's order); 0 when it is in none
/// or in more than one.
int solidOf(const Model& model, SubShapeType type, int index);

/// The index in `to` of the sub-shape at a 1-based index of `from`, when the two share solids
/// (solidsOf, compound); 0 when `to` does not have it.
int subShapeIn(const Model& from, SubShapeType type, int index, const Model& to);

/// Number of distinct faces or edges (indices are 1-based, in TopExp map order).
int subShapeCount(const Model& model, SubShapeType type);

/// Signature of the sub-shape at a 1-based index. Throws Error(InvalidArgument) if out of range.
ShapeSignature signatureOf(const Model& model, SubShapeType type, int index);

/// Finds the sub-shape matching `signature`: `hintIndex` if it still matches, otherwise the best
/// match within tolerance (centroid distance plus relative measure difference). Returns nullopt
/// when nothing matches.
std::optional<int> matchSubShape(const Model& model, SubShapeType type,
                                 const ShapeSignature& signature, int hintIndex,
                                 double tolerance = 1e-4);

/// matchSubShape for many sub-shapes of one type at once (the model's sub-shapes listed once):
/// for each (signature, hint index), its index or nullopt.
std::vector<std::optional<int>>
matchSubShapes(const Model& model, SubShapeType type,
               const std::vector<std::pair<ShapeSignature, int>>& wanted, double tolerance = 1e-4);

/// The edges (1-based) of the outline containing edge `edgeIndex` on a planar face
/// perpendicular to `axis` (model coordinates): one click on a pocket's or a part's outline
/// gives all of it. Just {edgeIndex} when no such face has the edge.
std::vector<int> edgeLoopOf(const Model& model, int edgeIndex, const Vec3& axis);

/// Whether face `faceIndex` (1-based) is a wall along `axis` (model coordinates): a plane the
/// axis lies in, or a cylinder or an extrusion along the axis.
bool isWallFace(const Model& model, int faceIndex, const Vec3& axis);

/// Points along the wall face `faceIndex` (1-based) across `axis`, half way up it, from one end to
/// the other, each with the face's normal out of the part there: near enough that the lines between
/// them are within 1e-4 mm of it. The last is the first where it goes all the way round. Empty when
/// neither of the surface's parameters runs along the axis.
std::vector<std::pair<Vec3, Vec3>> wallCourse(const Model& model, int faceIndex, const Vec3& axis);

/// Whether face `faceIndex` (1-based) is a plane across `axis` (model coordinates): a floor.
bool isFloorFace(const Model& model, int faceIndex, const Vec3& axis);

/// The edges (1-based) along the foot of the walls `faceIndices` (isWallFace), each the face's
/// edges at its lowest point along `axis` across that axis, joined where they meet: one list per
/// run of joined edges, closed (a pocket's or a part's outline all round) or open. Throws
/// Error(InvalidArgument) for a face that is no wall.
std::vector<std::vector<int>> wallFootEdges(const Model& model, const std::vector<int>& faceIndices,
                                            const Vec3& axis);

/// Floor faces that touch (share an edge), as the one floor they are, and the walls that rise from
/// it.
struct FloorWalls {
    std::vector<int> faces; ///< The floor's faces (1-based).
    /// The edges (1-based) of its outline a wall rises from, joined where they meet: one list per
    /// run, closed (a pocket's wall all round, a boss) or open.
    std::vector<std::vector<int>> runs;
    bool open = false; ///< Part of its outline has no wall: the floor ends there, or goes down.
};
/// The floors the flat faces `faceIndices` (isFloorFace) make, in the order of the first face of
/// each. A wall rises from an edge where the next face goes up along `axis` from it: a wall, a
/// draft or a fillet at its foot. A face of the floor's own height beside it is none, nor is
/// anything around a face that faces down along `axis`.
std::vector<FloorWalls> floorWalls(const Model& model, const std::vector<int>& faceIndices,
                                   const Vec3& axis);

/// The edges (1-based) of the outline containing edge `edgeIndex` on a cylindrical face about
/// the axis through `axisPoint` along `axisDirection` (model coordinates; the axis within
/// `tolerance` of the cylinder's): one click on a groove or a pad wrapped around a part gives
/// all of it, the short edges that close it and the edges across the cylinder's seam included.
/// The seam itself is no part of an outline: an outline going around the part (an endless
/// groove's rim) is its edges once round. In the order they run; empty when no such face has
/// the edge.
std::vector<int> edgeLoopAround(const Model& model, int edgeIndex, const Vec3& axisPoint,
                                const Vec3& axisDirection, double tolerance = 0.01);

/// The edges (1-based) bounding a face (1-based), loop by loop: each of the face's wires in its
/// order (edge after edge), its outer one first, an edge once in each (a seam is one edge),
/// degenerate edges (poles) left out. Throws
/// Error(InvalidArgument) for a face index out of range.
std::vector<std::vector<int>> faceEdgeLoops(const Model& model, int faceIndex);

/// The edges (1-based) of a face (1-based), its loops one after another (faceEdgeLoops).
std::vector<int> faceEdges(const Model& model, int faceIndex);

/// The faces (1-based) an edge or a vertex (1-based) lies on; a face's own index for a face.
/// Empty for an index out of range.
std::vector<int> facesAround(const Model& model, SubShapeType type, int index);

/// The two vertices (1-based) an edge (1-based) runs between, the lower index first; the same
/// vertex twice for a closed edge. {0, 0} for an index out of range or an edge without vertices.
std::pair<int, int> edgeVertices(const Model& model, int edgeIndex);

/// How far the sub-shape at a 1-based index reaches along the unit `direction` (model
/// coordinates): the lowest and the highest `point · direction` over it. Exact for flat faces
/// with straight edges; curved edges are sampled. Throws Error(InvalidArgument) if out of range.
std::pair<double, double> subShapeExtent(const Model& model, SubShapeType type, int index,
                                         const Vec3& direction);

/// True when the edge (1-based) lies across `axis` (model coordinates): all of it at one height
/// along the axis, within `tolerance` (a horizontal line, circle or curve for a vertical axis).
bool edgeAcross(const Model& model, int edgeIndex, const Vec3& axis, double tolerance = 1e-4);

/// True when the point (model coordinates) lies inside one of the model's solids, by more than
/// `tolerance` from its boundary.
bool containsPoint(const Model& model, const Vec3& point, double tolerance = 1e-6);

} // namespace ocam::cad
