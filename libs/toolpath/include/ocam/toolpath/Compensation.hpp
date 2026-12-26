// SPDX-FileCopyrightText: OxCAM contributors
// SPDX-License-Identifier: GPL-3.0-or-later
//
// Where the control's cutter compensation (G41/G42) takes the tool. See
// docs/design-log/0136-simulating-cutter-compensation.md.

#pragma once

#include "ocam/toolpath/Toolpath.hpp"

namespace ocam::toolpath {

/// Whether the control can turn compensation on along a straight feed move, the tool along +Z: one
/// that moves in plan. Not the chords of a vertical lead-in arc, which come down on to the lead
/// line, nor a lead-out (DL-0142).
bool compensationStarts(const Vec3& from, const Vec3& to, FeedClass feedClass);
/// Whether the compensation goes off along a straight feed move, the tool along +Z: the lead-out
/// line, level.
bool compensationEnds(const Vec3& from, const Vec3& to, FeedClass feedClass);

/// The path the tool's centre runs when the control compensates `path` by `radius` [mm]: what the
/// machine does with the program, for the simulation. Compensation comes on along the first
/// straight feed move across the tool's axis and goes off along the lead-out line, or without one
/// at the next rapid, as post::lower writes G41/G42 and G40; what comes before and after (vertical
/// lead arcs, a lead-in arc without a line) runs as programmed. Outside corners are rolled round;
/// inside corners stop at both offset walls. An arc tighter than the radius cuts into its wall, as
/// nothing keeps the tool out there. Fixture hits move with their moves. A path that is the tool's
/// centre already (Toolpath::wearOnly) stays where it is: no wear. The result has no compensation
/// left. A path without any, and a turning one (the nose's compensation is
/// document::latheCutPath's), comes back as it is.
Toolpath compensatedByControl(const Toolpath& path, double radius);

/// The same of a turning program and its nose radius: the tip's path. Compensation comes on along
/// the first feed move, square to the next one, and stays on through the lead-out up to the rapid,
/// or goes off along it (Move::endsCompensation),
/// as post::lower writes a lathe's G41/G42 and G40 (DL-0051).
Toolpath noseByControl(const Toolpath& path, double radius);

} // namespace ocam::toolpath
