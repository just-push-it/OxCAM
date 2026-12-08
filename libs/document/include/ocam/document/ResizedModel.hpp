// SPDX-FileCopyrightText: OxCAM contributors
// SPDX-License-Identifier: GPL-3.0-or-later
//
// The faces, edges and corners of a generated model found again on the same model made from
// other values (DL-0113, step 4). A reference's signature (DL-0005) does not survive a change of
// size: every centroid and area moves. What survives is the order of the corners along each
// axis, so two flat-faced solids are matched by that.

#pragma once

#include <ocam/cad/Model.hpp>
#include <ocam/cad/SubShape.hpp>

#include <optional>
#include <vector>

namespace ocam::document {

/// Where each sub-shape of one model is on another: `faces[i - 1]` is the 1-based index on the
/// other model of the face with index `i`, and so on.
struct SubShapeMap {
    std::vector<int> faces;
    std::vector<int> edges;
    std::vector<int> vertices;

    /// The index on the other model of the sub-shape `index` (1-based); 0 when out of range.
    int of(cad::SubShapeType type, int index) const noexcept;
};

/// Matches two solids that differ by their sizes only. Along each axis the corners' coordinates
/// are ranked (the lowest is 0, equal ones share a rank); a corner of `before` is the corner of
/// `after` with the same three ranks, an edge the edge between the same two corners (straight or
/// not), a face the face with the same edges. When that is not one to one, it is tried again
/// with the rank along X, then Y, then Z taken among the corners on the same line only (the same
/// two other ranks): corners of different lines may then pass each other along that axis.
/// Returns nullopt when no try is one to one: another number of faces, edges or corners (a slot
/// more, a step that closed up), or two edges between the same corners.
std::optional<SubShapeMap> resizedSubShapes(const cad::Model& before, const cad::Model& after);

/// What can still be told apart when the solids do not have the same faces (resizedSubShapes
/// finds no match): a slot more or fewer. The index is 0 for
/// what is not found. A face is the face of the same kind and direction (a plane's outward
/// normal; a cylinder's axis and radius) whose middle is nearest, when each is the other's
/// nearest, both are a plane their solid ends at or neither is (the bottom is not a slot's floor)
/// and the solids have as many faces in that plane (a face cut in two, or two
/// grown into one, is not found, nor the others in its plane). An edge is the one edge between the
/// same two faces, a corner the one corner on the same faces, when all of those are found.
SubShapeMap sharedSubShapes(const cad::Model& before, const cad::Model& after);

} // namespace ocam::document
