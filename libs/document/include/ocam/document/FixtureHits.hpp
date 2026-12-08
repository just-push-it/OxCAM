// SPDX-FileCopyrightText: OxCAM contributors
// SPDX-License-Identifier: GPL-3.0-or-later
//
// What a toolpath's fixture hits (DL-0106) say to the user: where the tool, its shank or its
// holder comes within the setup's fixture clearance of the fixtures or workholding, or touches
// them, or its shank or holder comes within the operation's holder clearance of the part
// (DL-0114), in the project's display unit, by the rotary angle and the position along the axis.
// And what collision detection (DL-0114) says when it refuses a toolpath or checks nothing.

#pragma once

#include <ocam/foundation/Units.hpp>
#include <ocam/toolpath/Toolpath.hpp>

#include <string>
#include <vector>

namespace ocam::document {

/// Where a hit is, as the user finds it: "A 112°, X -3.012 in" on a 4th axis, "C 40°, Z -1.200
/// in" on a lathe, else the tool tip's "X 1.000 Y 2.000 Z 3.000 mm".
std::string fixtureHitPlace(const toolpath::FixtureHit& hit, LengthUnit unit);

/// One hit in a line of a list: "Holder 0.026 in from 'SC96-ER40' at A 112°, X -3.012 in", or
/// "Holder into 'SC96-ER40' at ...".
std::string fixtureHitLine(const toolpath::FixtureHit& hit, LengthUnit unit);

/// The hits in a sentence or two, the contacts first, then the places only within the clearance:
/// which tool parts reach which bodies, how close, in how many places (overlapping stretches of
/// moves as one) and where the first or the closest is, and only the fixes that apply. For
/// example "The holder comes within 0.026 in of 'SC96-ER40' (the setup's fixture clearance is
/// 0.039 in) in 3 places, the closest at A 112°, X -3.012 in. To fix it: use a longer stick-out
/// or a slimmer holder; keep the operation's selection or its range along the rotary axis clear
/// of it; or lower the setup's fixture clearance." Hits on the part are said apart, against
/// "the part '<name>'" and the operation's holder clearance. With `firstOf` (the first move of
/// each of the toolpath's moves with its cycles expanded, toolpath::expandCycles), the place
/// shown also names its move as the simulation counts them: "..., move 12".
std::vector<std::string> fixtureHitMessages(const std::vector<toolpath::FixtureHit>& hits,
                                            LengthUnit unit,
                                            const std::vector<std::size_t>* firstOf = nullptr);

/// What the hits (all of them, or the contacts only) reach: "the workholding", "the part" or
/// "the part and the workholding".
std::string fixtureHitBodies(const std::vector<toolpath::FixtureHit>& hits, bool contactsOnly);

/// Why a toolpath with a fixture contact is not posted, naming the operation; empty without one.
std::string fixtureContactRefusal(const std::string& operationName,
                                  const std::vector<toolpath::FixtureHit>& hits, LengthUnit unit);

/// Why an operation whose collision detection is Fail gets no toolpath: the places, each with
/// its move (`firstOf` as for fixtureHitMessages).
std::string collisionFailure(const std::vector<toolpath::FixtureHit>& hits,
                             const std::vector<std::size_t>& firstOf, LengthUnit unit);

/// What an operation whose collision detection is Disabled says (on its page, in the generate
/// report, with the post's warnings): its collisions are not checked.
std::string collisionsNotChecked();

} // namespace ocam::document
