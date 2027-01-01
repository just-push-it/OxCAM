// SPDX-FileCopyrightText: OxCAM contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include "ocam/cad/Model.hpp"

#include <ocam/foundation/Math.hpp>

#include <vector>

namespace ocam::cad {

/// What the part does beside a flat floor (DL-0152).
struct FloorRim {
    /// Edges (1-based) of the floor's outer outline that no wall rises from, and the ends there of
    /// the faces in `feet`.
    std::vector<int> open;
    /// Faces (1-based) that lean outwards at the foot of the floor's walls and get steeper on the
    /// way up: a radius, a chamfer with the wall over it. Upright walls and walls with draft right
    /// down to the floor are not among them.
    std::vector<int> feet;
    std::vector<int> walls; ///< The drafted walls over the `feet`.
};

/// The rim of the flat face `faceIndex` (1-based), which faces up along the Z of the frame
/// `toFrame` maps to. A wall rises from an edge where the next face goes up from it there, whatever
/// the rest of that face does. An inner loop is never open: it is an island, or a hole the pocket
/// goes over (faceOutline).
FloorRim floorRim(const Model& model, int faceIndex, const Transform3& toFrame);

} // namespace ocam::cad
