// SPDX-FileCopyrightText: OxCAM contributors
// SPDX-License-Identifier: GPL-3.0-or-later
//
// Simple solids: the shapes of box and bar stock, for the 3D view.

#pragma once

#include "ocam/cad/Model.hpp"

#include <ocam/foundation/Math.hpp>

namespace ocam::cad {

/// A box with its lowest corner at `min` and edges `size` along the axes (all positive).
Model boxSolid(const Vec3& min, const Vec3& size);

/// A cylinder standing on the circle about `base` with the unit `axis`, `length` long; with an
/// `innerRadius` above 0, a tube (the bore cut through).
Model cylinderSolid(const Vec3& base, const Vec3& axis, double radius, double length,
                    double innerRadius = 0.0);

} // namespace ocam::cad
