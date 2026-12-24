// SPDX-FileCopyrightText: OxCAM contributors
// SPDX-License-Identifier: GPL-3.0-or-later
//
// Simple solids: the shapes of box, bar and hex bar stock, for the 3D view.

#pragma once

#include "ocam/cad/Model.hpp"

#include <ocam/foundation/Math.hpp>
#include <ocam/geom2d/Region.hpp>

#include <span>

namespace ocam::cad {

/// A box with its lowest corner at `min` and edges `size` along the axes (all positive).
Model boxSolid(const Vec3& min, const Vec3& size);

/// A cylinder standing on the circle about `base` with the unit `axis`, `length` long; with an
/// `innerRadius` above 0, a tube (the bore cut through).
Model cylinderSolid(const Vec3& base, const Vec3& axis, double radius, double length,
                    double innerRadius = 0.0);

/// The flat polygon through `outline` (in order, closed back to its first point) swept along
/// `along`: a prism, such as hex bar stock.
Model prismSolid(std::span<const Vec3> outline, const Vec3& along);

/// A slot with one round end, as an end mill leaves it running in from the side: the half
/// circle of `width` across about `centre`, and from it straight sides running `length` along the
/// unit `toward` (square to `along`), all swept along `along`. `centre` is on the face the sweep
/// starts from. Throws ocam::Error (InvalidArgument) for a width or length that is not positive
/// or a `toward` along the sweep.
Model slotSolid(const Vec3& centre, const Vec3& toward, double width, double length,
                const Vec3& along);

/// A flat region (its arcs exact) standing upright from Z `from` to Z `to`, its holes left open.
/// Throws ocam::Error (Internal) when its outline makes no face.
Model regionSolid(const geom2d::Region& region, double from, double to);

} // namespace ocam::cad
