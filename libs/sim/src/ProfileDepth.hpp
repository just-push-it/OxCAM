// SPDX-FileCopyrightText: OxCAM contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <ocam/geom2d/Region.hpp>

namespace ocam::sim {

/// How far the farthest place in `area` lies from the surface of a turned part, both in the lathe
/// plane (u = z, v = radius): anywhere in the area, not only at its corners (#652). Never more
/// than the true distance, and less by 1e-4 mm at most. The part's outline along the spindle axis
/// is no surface. 0 without an area or a part.
double farthestFromPart(const geom2d::Regions& area, const geom2d::Regions& part,
                        double chordTolerance);

} // namespace ocam::sim
