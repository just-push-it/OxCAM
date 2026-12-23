// SPDX-FileCopyrightText: OxCAM contributors
// SPDX-License-Identifier: GPL-3.0-or-later
//
// Where the control's cutter compensation (G41/G42) takes the tool. See
// docs/design-log/0136-simulating-cutter-compensation.md.

#pragma once

#include "ocam/toolpath/Toolpath.hpp"

namespace ocam::toolpath {

/// The path the tool's centre runs when the control compensates `path` by `radius` [mm]: what the
/// machine does with the program, for the simulation. Compensation comes on along the first
/// straight feed move across the tool's axis and goes off at the next rapid, as post::lower writes
/// G41/G42 and G40; whatever comes before it (a lead-in arc) runs as programmed. Outside corners
/// are rolled round; inside corners stop at both offset walls. An arc tighter than the radius cuts
/// into its wall, as nothing keeps the tool out there. Fixture hits move with their moves.
/// A path that is the tool's centre already (Toolpath::wearOnly) stays where it is: no wear.
/// The result has no compensation left. A path without any, and a turning one (the nose's
/// compensation is document::latheCutPath's), comes back as it is.
Toolpath compensatedByControl(const Toolpath& path, double radius);

} // namespace ocam::toolpath
