// SPDX-FileCopyrightText: OxCAM contributors
// SPDX-License-Identifier: GPL-3.0-or-later
//
// Parameters of the generated STEP fixtures, shared by the generator and the tests so analytic
// expectations stay in sync with the geometry. All fixtures are original geometry built from
// OpenCASCADE primitives; no third-party models are used.

#pragma once

#include <cmath>
#include <numbers>

namespace ocam::fixtures {

/// block_pocket.step (and block_pocket_inch.step, the same part written in inches):
/// a block with a rectangular pocket whose vertical corners are filleted.
namespace block_pocket {
inline constexpr double kLength = 100, kWidth = 60, kHeight = 30;
inline constexpr double kPocketX = 30, kPocketY = 20; // pocket min corner
inline constexpr double kPocketLength = 40, kPocketWidth = 20, kPocketDepth = 10;
inline constexpr double kCornerRadius = 5;
inline constexpr double kPocketArea =
    kPocketLength * kPocketWidth - (4.0 - std::numbers::pi) * kCornerRadius * kCornerRadius;
inline constexpr double kVolume = kLength * kWidth * kHeight - kPocketArea * kPocketDepth;
} // namespace block_pocket

/// fillet_pocket.step: a block with a rectangular pocket whose vertical corners and floor edges
/// are filleted (pencil finishing: the floor fillet is tighter than the tools that finish it).
namespace fillet_pocket {
inline constexpr double kLength = 80, kWidth = 60, kHeight = 25;
inline constexpr double kPocketX = 15, kPocketY = 15; // pocket min corner
inline constexpr double kPocketLength = 50, kPocketWidth = 30, kPocketDepth = 12;
inline constexpr double kCornerRadius = 8; // vertical corners
inline constexpr double kFloorRadius = 3;  // floor edges
inline constexpr double kFloorZ = kHeight - kPocketDepth;
} // namespace fillet_pocket

/// hole_plate.step: a plate with one hole of each kind, drilled from the top (+Z face).
namespace hole_plate {
inline constexpr double kSize = 80, kThickness = 20;
// A: through hole
inline constexpr double kThroughX = 20, kThroughY = 20, kThroughDiameter = 10;
// B: blind, flat bottom
inline constexpr double kFlatX = 60, kFlatY = 20, kFlatDiameter = 8, kFlatDepth = 6;
// C: blind, drill point
inline constexpr double kDrillX = 20, kDrillY = 60, kDrillDiameter = 6, kDrillDepth = 8;
inline constexpr double kDrillTipAngle = 118.0 * std::numbers::pi / 180.0;
// D: counterbored through hole
inline constexpr double kCboreX = 60, kCboreY = 60, kCboreDiameter = 16, kCboreDepth = 4;
inline constexpr double kCboreHoleDiameter = 9;

inline double drillTipLength() {
    return 0.5 * kDrillDiameter / std::tan(0.5 * kDrillTipAngle);
}
} // namespace hole_plate

/// hole_levels.step: a plate stepped down along +X, with holes of the same size on both levels
/// (picking all holes of a size, on one Z level or any, #19). The high level (top kHigh) spans
/// x 0..kStepX, the low one (top kLow) the rest.
namespace hole_levels {
inline constexpr double kLength = 80, kWidth = 40, kHigh = 20, kLow = 10, kStepX = 40;
inline constexpr double kDiameter = 6;        // through holes, the size picked
inline constexpr double kNearDiameter = 6.04; // the same size, within 0.05 mm
inline constexpr double kOtherDiameter = 8;   // another size
inline constexpr double kBlindDepth = 5;
// On the high level: two of the size and one just over it, and one of the other size.
inline constexpr double kHighA[2] = {10, 10}, kHighB[2] = {30, 10};
inline constexpr double kHighNear[2] = {10, 30}, kHighOther[2] = {30, 30};
// On the low level: two through, one blind.
inline constexpr double kLowA[2] = {50, 10}, kLowB[2] = {70, 10}, kLowBlind[2] = {50, 30};
// A hole of the size across the low level, along Y at x kCrossX, z kCrossZ: not drillable from
// the top.
inline constexpr double kCrossX = 60, kCrossZ = 5;
} // namespace hole_levels

/// slot_plate.step: a plate with a wide slot across it (along Y, open at both sides), a through
/// hole in the slot's floor and one in the top beside the slot: edges to chamfer at two heights,
/// some at the bottom of the slot between its walls (#232).
namespace slot_plate {
inline constexpr double kLength = 120, kWidth = 40, kHeight = 30;
inline constexpr double kSlotX0 = 30, kSlotX1 = 90, kFloor = 10; // the slot, its floor at kFloor
inline constexpr double kHoleDiameter = 8;
inline constexpr double kTopHole[2] = {15, 20}, kSlotHole[2] = {60, 20};
} // namespace slot_plate

/// hole_segments.step: a block with holes that have other round faces on their axis above them
/// (DL-0135): a through slot with a wider slot above it, a countersunk hole, and one of each
/// without.
namespace hole_segments {
inline constexpr double kLength = 100, kWidth = 60, kHeight = 20;
// The slot, its ends about (kSlotX0, kSlotY) and (kSlotX1, kSlotY), and the wider one above it.
inline constexpr double kSlotX0 = 30, kSlotX1 = 60, kSlotY = 30, kSlotWidth = 8;
inline constexpr double kWideWidth = 14, kWideDepth = 6;
inline constexpr double kSinkX = 10, kSinkY = 10, kSinkHole = 8, kSinkDepth = 3; // 90 degrees
inline constexpr double kPlainX = 90, kPlainY = 10, kPlainHole = 8;
inline constexpr double kBlindX = 85, kBlindY0 = 30, kBlindY1 = 45, kBlindDepth = 9; // kSlotWidth
} // namespace hole_segments

/// hole_ends.step: a plate with hole ends that are hard to call blind or through (DL-0140), all of
/// kDiameter, at kY.
namespace hole_ends {
inline constexpr double kLength = 220, kWidth = 40, kHeight = 20, kDiameter = 8, kY = 20;
inline constexpr double kSlotX0 = 15, kSlotX1 = 35, kSlotFloor = 10; // a blind slot, its ends
inline constexpr double kWindow = 4; // its floor has a through hole this wide on the x1 end's axis
inline constexpr double kThroughX = 55;                // a plain through hole
inline constexpr double kUnderX = 80, kUnderTop = 12;  // opens into a slot in the underside
inline constexpr double kHalfX = 110, kHalfFloor = 10; // half on a pocket's floor, half open
inline constexpr double kLedgeX = 140, kLedgeZ = 12;   // through, half of it down from a step
inline constexpr double kSlopeX = 170;                 // blind, a sloped floor (45 degrees)
inline constexpr double kPointX = 200, kPointZ = 10;   // blind, a drill's point below kPointZ
} // namespace hole_ends

/// stacked_plates.step: a plate lying on another, two bodies: a hole through the upper one only and
/// one through both.
namespace stacked_plates {
inline constexpr double kLength = 80, kWidth = 40, kLower = 10, kHeight = 22, kDiameter = 8;
inline constexpr double kUpperX = 20, kBothX = 60, kY = 20;
} // namespace stacked_plates

/// recess_boss.step: a block with a pocket and two round recesses going down from its floor, a
/// boss in the middle of each: one stands to the block's top, one ends below the pocket's floor.
namespace recess_boss {
inline constexpr double kLength = 120, kWidth = 60, kHeight = 30;
inline constexpr double kPocketX = 10, kPocketY = 10; // pocket min corner
inline constexpr double kPocketLength = 100, kPocketWidth = 40, kFloor = 15;
inline constexpr double kRecessDiameter = 30, kRecessFloor = 5, kBossDiameter = 8;
inline constexpr double kTall[2] = {35, 30}, kLow[2] = {85, 30}, kLowTop = 12;
} // namespace recess_boss

/// Blocks for the walls a 2D contour cuts (DL-0151), all kLength x kWidth x kTop.
/// contour_island.step: a pocket with a round island, kGap between the island and the pocket's long
/// walls. contour_step.step: a step open at the front, the left and the right, in the shape of an
/// L. contour_bosses.step: two round bosses on a floor open all round. contour_rooms.step: a pocket
/// of two rooms joined by a passage kNarrow wide, its floor three faces.
namespace contour_walls {
inline constexpr double kLength = 120, kWidth = 80, kTop = 25;
inline constexpr double kFloor = 15;
inline constexpr double kPocketX0 = 10, kPocketY0 = 10, kPocketX1 = 110, kPocketY1 = 70;
inline constexpr double kCornerRadius = 8;
inline constexpr double kIsland[2] = {60, 40}, kIslandRadius = 14, kGap = 16;
inline constexpr double kStepX = 25, kStepY = 20; // the step's walls
inline constexpr double kBossA[2] = {35, 40}, kBossB[2] = {85, 40}, kBossRadius = 15;
inline constexpr double kRoomX1 = 52, kRoomX2 = 68; // the rooms' walls at the passage
inline constexpr double kNarrow = 9;
inline constexpr double kFeetBossRadius = 18, kFeetBoreRadius = 10, kFootRadius = 2; // at kIsland
} // namespace contour_walls

/// stepped_pockets.step: a block with pockets of several depths for one 2D pocket (#510), every
/// floor at its own height (kTop less its depth): a pocket with an island standing to the top; a
/// pocket whose floor steps down from wall to wall, the deep part's floor filleted all round; a
/// step inside a step, the innermost round; a slot open at the front; and a slot kNarrow wide.
namespace stepped_pockets {
inline constexpr double kLength = 170, kWidth = 110, kTop = 30;
inline constexpr double kCornerRadius = 5;
struct Box {
    double x0, y0, x1, y1, floor;
};
inline constexpr Box kIsland{10, 10, 55, 45, 25};
inline constexpr double kPost[2] = {32, 27}, kPostDiameter = 10;
inline constexpr Box kShallow{10, 60, 45, 100, 24}, kDeep{45, 60, 75, 100, 16};
inline constexpr double kFootRadius = 2; // round the foot of kDeep
inline constexpr Box kOuter{90, 50, 160, 100, 26}, kInner{100, 58, 145, 92, 20};
inline constexpr double kRound[2] = {122, 75}, kRoundDiameter = 16, kRoundFloor = 12;
inline constexpr Box kOpen{75, 0, 100, 30, 22}; // open at y = 0
inline constexpr double kNarrow = 4;
inline constexpr Box kSlot{130, 20, 150, 20 + kNarrow, 23};
} // namespace stepped_pockets

/// open_pockets.step: a block with pockets and steps that run out of its sides, and some with a
/// radius or a chamfer at the foot of their walls, each floor at its own height (#660).
namespace open_pockets {
inline constexpr double kLength = 240, kWidth = 120, kTop = 25;
using Box = stepped_pockets::Box;
inline constexpr Box kCorner{0, 0, 25, 30, 15};                  ///< At the corner x = 0, y = 0.
inline constexpr Box kChannel{40, 0, 56, 120, 16};               ///< Open at both ends.
inline constexpr Box kIsland{70, 0, 120, 50, 14};                ///< Open at y = 0.
inline constexpr double kPost[2] = {95, 27}, kPostDiameter = 12; ///< To the top.
inline constexpr Box kUpper{70, 75, 120, 120, 19};               ///< Open at y = 120,
inline constexpr Box kLower{84, 90, 106, 120, 12};               ///< and the deeper part in it too.
inline constexpr Box kFoot{135, 72, 175, 108, 13};   ///< Closed, kFootRadius round its foot.
inline constexpr Box kFootOpen{135, 0, 175, 34, 11}; ///< Open at y = 0, kFootRadius round its foot.
inline constexpr Box kChamfer{135, 44, 175, 62, 17}; ///< Closed, kChamferWidth x 45 at its foot.
inline constexpr double kFootRadius = 3, kChamferWidth = 2;
inline constexpr double kSplit =
    kFoot.floor + 1; ///< open_pockets_split.step: its faces split here.
inline constexpr Box kClosed{190, 30, 210, 90, 20};
inline constexpr Box kStep{222, 0, 240, 120, 18}; ///< A wall at x = 222 only.
} // namespace open_pockets

/// corner_holes.step: a block with its vertical outside edges rounded and a pocket with rounded
/// corners (the size of the blind hole), among real holes (#406): a blind hole, a through hole
/// whose wall is two half cylinders, and a half hole through the block's front side (y = 0).
/// The fillets are not holes or bosses; the holes are.
namespace corner_holes {
inline constexpr double kLength = 100, kWidth = 70, kHeight = 20;
inline constexpr double kOutsideRadius = 6;
inline constexpr double kPocketX = 20, kPocketY = 15; // pocket min corner
inline constexpr double kPocketLength = 60, kPocketWidth = 40, kPocketDepth = 8;
inline constexpr double kCornerRadius = 5;
inline constexpr double kBlindDiameter = 10, kBlindDepth = 12; // = the corners' 2 x radius
inline constexpr double kBlind[2] = {10, 35};
inline constexpr double kSplitDiameter = 6; // through, two half-cylinder faces
inline constexpr double kSplit[2] = {90, 35};
inline constexpr double kHalfDiameter = 8; // through, its axis on the front side
inline constexpr double kHalf[2] = {50, 0};
} // namespace corner_holes

/// notch_block.step: a block with a quarter-cylinder notch cut into two of its vertical edges
/// (#406): at (0, 0) from the underside up to kNotchDepth, closed above (no entry from the top),
/// and at (kSize, kSize) from the top down, open above (a picked one is drilled from the top).
namespace notch_block {
inline constexpr double kSize = 40, kHeight = 20, kRadius = 6, kNotchDepth = 10;
} // namespace notch_block

/// boss_plate.step: a plate with a cylindrical boss (must not be recognized as a hole) and one
/// small through hole.
namespace boss_plate {
inline constexpr double kSize = 60, kThickness = 10;
inline constexpr double kBossX = 30, kBossY = 30, kBossDiameter = 20, kBossHeight = 15;
inline constexpr double kHoleX = 10, kHoleY = 10, kHoleDiameter = 6;
} // namespace boss_plate

/// posts_pocket.step: a block with a pocket (its vertical corners rounded) and two round posts
/// standing to the block's top, the larger one close to a wall: the gap between them takes a
/// 3/8" tool and its allowance, not a 1/2" one (#427).
namespace posts_pocket {
inline constexpr double kLength = 150, kWidth = 80, kHeight = 25;
inline constexpr double kPocketX = 10, kPocketY = 10; // pocket min corner
inline constexpr double kPocketLength = 130, kPocketWidth = 60, kPocketDepth = 12;
inline constexpr double kCornerRadius = 6;
inline constexpr double kSmallX = 40, kSmallY = 40, kSmallDiameter = 20;
inline constexpr double kGap = 12; // from the large post to the pocket's far long wall
inline constexpr double kLargeDiameter = 30, kLargeX = 112;
inline constexpr double kLargeY = kPocketY + kPocketWidth - kGap - kLargeDiameter / 2;
inline constexpr double kFloorZ = kHeight - kPocketDepth;
} // namespace posts_pocket

/// shaft.step: a stepped turned shaft along +Z.
namespace shaft {
inline constexpr double kMajorDiameter = 30, kMajorLength = 50;
inline constexpr double kMinorDiameter = 20, kMinorLength = 30;
inline constexpr double kVolume =
    std::numbers::pi * (kMajorDiameter * kMajorDiameter / 4 * kMajorLength +
                        kMinorDiameter * kMinorDiameter / 4 * kMinorLength);
} // namespace shaft

/// bored.step: a turned part along +Z with a shoulder and a blind bore from its front (z =
/// kLength).
namespace bored {
inline constexpr double kOuterDiameter = 40, kShoulderDiameter = 30, kShoulderLength = 20;
inline constexpr double kLength = 60, kBoreDiameter = 20, kBoreDepth = 35;
inline constexpr double kVolume = std::numbers::pi / 4 *
                                  (kOuterDiameter * kOuterDiameter * (kLength - kShoulderLength) +
                                   kShoulderDiameter * kShoulderDiameter * kShoulderLength -
                                   kBoreDiameter * kBoreDiameter * kBoreDepth);
} // namespace bored

/// spool.step: a part along +Z with a flange between two ends, turned from both sides.
namespace spool {
inline constexpr double kEndDiameter = 20, kEndLength = 25, kFlangeDiameter = 40,
                        kFlangeLength = 10;
inline constexpr double kLength = 2 * kEndLength + kFlangeLength;
inline constexpr double kVolume = std::numbers::pi / 4 *
                                  (kEndDiameter * kEndDiameter * 2 * kEndLength +
                                   kFlangeDiameter * kFlangeDiameter * kFlangeLength);
} // namespace spool

/// grooved.step: a bored part along +Z with a groove outside, in the bore and in its front face.
namespace grooved {
inline constexpr double kOuterDiameter = 40, kBoreDiameter = 20, kLength = 30;
inline constexpr double kOutsideLow = 10, kOutsideHigh = 14, kOutsideFloor = 34;
inline constexpr double kInsideLow = 12, kInsideHigh = 16, kInsideRoof = 24;
inline constexpr double kFaceInner = 28, kFaceOuter = 34, kFaceDepth = 3; // diameters
} // namespace grooved

/// tapered.step: a shaft along +Z with a cone at its front, from Ø20 at z = kLength.
namespace tapered {
inline constexpr double kFrontDiameter = 20, kDiameter = 30, kTaperLength = 10, kLength = 40;
} // namespace tapered

/// bushing.step: a plain bushing along +Z with an M10 tap drill's through bore.
namespace bushing {
inline constexpr double kOuterDiameter = 30, kLength = 40, kBoreDiameter = 8.5;
} // namespace bushing

/// live.step: a shaft along +Z with holes a live tool drills: a bolt circle in its front face, a
/// hole across the diameter through its axis, and one across it off its axis.
namespace livetool {
inline constexpr double kDiameter = 40, kLength = 60;
inline constexpr double kBoltCircleRadius = 12, kBoltDiameter = 6, kBoltDepth = 15;
inline constexpr double kCrossDiameter = 8, kCrossZ = 30;
inline constexpr double kOffsetDiameter = 5, kOffsetZ = 15, kOffsetY = 8;
} // namespace livetool

/// flange.step: a flange along +Z with a body standing out of its front, and holes a live tool
/// drills: a bolt circle in the flange's face round the body, and a hole across the flange at
/// kCrossAngle from +X, through the axis (flange_project, #387 and #388).
namespace flange {
inline constexpr double kFlangeDiameter = 70, kFlangeLength = 15;
inline constexpr double kBodyDiameter = 42, kLength = 40; // the body in front of the flange
inline constexpr int kBolts = 6;
inline constexpr double kBoltCircleRadius = 26, kBoltDiameter = 6, kBoltDepth = 10;
inline constexpr double kCrossDiameter = 5, kCrossZ = 6, kCrossAngle = 210;
} // namespace flange

/// millturn.step: a bar turned, then milled by live tools: a pocket on the axis, a counterbore, a
/// threaded hole and a tapped one in the face, and a flat across the part (millturn_project.ocam).
namespace millturn {
inline constexpr double kDiameter = 40, kLength = 60;
inline constexpr double kPocketSide = 12, kPocketDepth = 3;
inline constexpr double kBoreDiameter = 10, kBoreDepth = 12, kBoreY = 13;
inline constexpr double kThreadDrill = 8.5, kThreadMajor = 10, kThreadPitch = 1.5;
inline constexpr double kThreadDepth = 12, kThreadX = -12;
inline constexpr double kTapDrill = 5, kTapMajor = 6, kTapPitch = 1, kTapDepth = 10, kTapY = -12;
inline constexpr double kFlatX = 17;
} // namespace millturn

/// stud_bar.step: a bar with a flat milled along its side and a stud standing out of the flat,
/// across the part, for an external thread a live tool mills with C held still.
namespace stud_bar {
inline constexpr double kDiameter = 40, kLength = 60;
inline constexpr double kFlatX = 15, kStudDiameter = 10, kStudLength = 8, kStudZ = 30;
} // namespace stud_bar

/// wrapped.step: a shaft on Z, with a neck turned down at its front, and a slot wrapped around the
/// big diameter over `kSlotAngle`, centred on +X, its front end open into the neck
/// (wrapped_project).
namespace wrapped {
inline constexpr double kDiameter = 40, kLength = 60, kNeckDiameter = 30, kNeckLength = 15;
inline constexpr double kSlotZ0 = 25, kSlotZ1 = 35, kSlotDepth = 3;
inline constexpr double kSlotAngle = 120.0 * std::numbers::pi / 180.0;
} // namespace wrapped

/// dome.step: a square base plate with a spherical cap on top (3D milling).
namespace dome {
inline constexpr double kBase = 80, kBaseHeight = 10;
inline constexpr double kSphereRadius = 35, kSphereCenterZ = -5; // centre above (40, 40)
inline constexpr double kTop = kSphereCenterZ + kSphereRadius;   // 30
inline constexpr double kCapHeight = kTop - kBaseHeight;         // 20
inline constexpr double kVolume =
    kBase * kBase * kBaseHeight +
    std::numbers::pi * kCapHeight * kCapHeight * (3 * kSphereRadius - kCapHeight) / 3;
} // namespace dome

/// angled_plate.step: a long plate with round ends and two holes, drawn at an angle to its origin
/// and away from it, so its box along its own axes is mostly empty (#554).
namespace angled_plate {
inline constexpr double kLength = 90, kWidth = 26, kThickness = 12; // the length over the ends
inline constexpr double kAngle = 32.0 * std::numbers::pi / 180.0;   // of its length from X
inline constexpr double kCenterX = 70, kCenterY = 45;
inline constexpr double kHoleSpacing = 60, kHoleDiameter = 9;
} // namespace angled_plate

/// bumpy_cap.step: a round bar's end with a freeform top of several bumps, whose highest point is
/// inside the face, away from its edge.
namespace bumpy_cap {
inline constexpr double kRadius = 24, kBottom = -20;
} // namespace bumpy_cap

/// ellipse_wall.step: an ellipse's one upright face, all the way round.
namespace ellipse_wall {
inline constexpr double kLong = 28, kShort = 20; // from its middle
inline constexpr double kBottom = -6, kTop = 10;
} // namespace ellipse_wall

/// bent_wall.step: a thin fin whose freeform upright face goes out from its foot, round its end and
/// back.
namespace bent_wall {
inline constexpr double kFoot = 40, kHalf = 2; // its length and half its thickness
inline constexpr double kBottom = -6, kTop = 10;
} // namespace bent_wall

/// wavy_wall.step: a block whose freeform upright face, towards -Y, is y = kBend (x - 0.5)^3 up to
/// x = 1 and goes straight on from there.
namespace wavy_wall {
inline constexpr double kLength = 32, kBend = 0.2;
inline constexpr double kBack = 20, kBottom = -6, kTop = 10;
} // namespace wavy_wall

/// wedge_hole.step: a block whose top slopes down along +X, with a vertical through hole in the
/// slope: edges that are not flat for 3D edge breaking (DL-0083).
namespace wedge_hole {
inline constexpr double kLength = 60, kWidth = 40;
inline constexpr double kHigh = 30, kLow = 15; // top height at x = 0 and at x = kLength
inline constexpr double kHoleX = 30, kHoleY = 20, kHoleDiameter = 10;
} // namespace wedge_hole

/// swarf.step: a base plate with two bosses whose walls are ruled (swarf milling, DL-0085): a
/// tapered round boss (a cone) and a twisted square boss, its top square turned about the boss's
/// axis against its bottom one, each side a ruled surface between the two edges.
namespace swarf {
inline constexpr double kBaseX = 120, kBaseY = 70, kBaseHeight = 10, kBossHeight = 20;
inline constexpr double kTop = kBaseHeight + kBossHeight; // 30
inline constexpr double kConeX = 30, kConeY = 35, kConeBottomRadius = 18, kConeTopRadius = 13;
inline constexpr double kTwistX = 88, kTwistY = 35, kTwistSide = 28;
inline constexpr double kTwistAngle = 10.0 * std::numbers::pi / 180.0;
} // namespace swarf

// A shaft for 4th-axis work (rotary_shaft.step): diameter 40 along X from x = 0 to 80, with a
// groove over 120 degrees (centred on +Z, radial walls, cylindrical floor) for x in [30, 50],
// 3 mm deep, and a ring groove for x in [8, 16], 2 mm deep.
namespace rotary {
inline constexpr double kDiameter = 40, kLength = 80;
inline constexpr double kGrooveX0 = 30, kGrooveX1 = 50, kGrooveDepth = 3;
inline constexpr double kGrooveAngle = 120.0 * std::numbers::pi / 180.0;
inline constexpr double kRingX0 = 8, kRingX1 = 16, kRingDepth = 2;
} // namespace rotary

// A barrel cam (barrel_cam.step, barrel_cam_project.ocam, #274): a shaft of radius 30 along X
// from x = 0 to 100 with an endless track cut by a 10 mm ball, its centre on the surface: the
// track's middle at x = 50 + 10 sin 2t at angle t (from +Z towards +Y). The shaft's seam is at
// t = 0, the track's swept face starts at t = 20 degrees, so each rim of the track is a long edge
// and a short one between the two seams.
namespace barrel_cam {
inline constexpr double kRadius = 30, kLength = 100;
inline constexpr double kTrackX = 50, kAmplitude = 10, kBallRadius = 5;
inline constexpr double kTrackStart = 20.0 * std::numbers::pi / 180.0;
} // namespace barrel_cam

/// vise_jaws.step: two vise jaws gripping block_pocket's stock (1 mm side offset) along its long
/// sides, shorter than the block so its ends stand free (fixture_project.ocam).
namespace vise_jaws {
inline constexpr double kX0 = 10, kX1 = 90; // along the block's length
inline constexpr double kThickness = 15;    // each jaw, outward from the stock
inline constexpr double kGap = 1;           // the stock's side offset
inline constexpr double kTop = 22;          // jaw tops; the block is 30 tall
} // namespace vise_jaws

/// vise_base.step, vise_fixed_jaw.step, vise_moving_jaw.step: a machine vise in three bodies
/// (the jaws open along +Y), its moving jaw modelled 50 mm from the fixed jaw; vise.ocamhold is
/// the workholding template made of them, and vise_project.ocam holds block_pocket's stock in
/// it, the jaws along the block's width.
namespace vise {
inline constexpr double kJawHalfWidth = 50;                     // the jaws span X -50..50
inline constexpr double kJawThickness = 20;                     // along Y
inline constexpr double kFixedFace = 20;                        // the fixed jaw spans Y 0..20
inline constexpr double kModelledOpening = 50;                  // the moving jaw spans Y 70..90
inline constexpr double kBaseTop = 40, kJawTop = 70;            // jaws from the base top up
inline constexpr double kBaseHalfWidth = 60, kBaseLength = 200; // base X -60..60, Y -10..190
inline constexpr double kMaxOpening = 150;
inline constexpr double kGripDepth = 8; // vise_project.ocam
} // namespace vise

/// trunnion_machine.step: a 5-axis trunnion machine (A tilts the cradle about X, C turns the
/// round table) as one STEP part of many bodies in inches, the way machine makers often ship a
/// machine: base, enclosure, column, saddle, x table, support left and right, cradle, rotary
/// table, spindle nose, spindle head (named) and kBolts bolts (unnamed): kBodies bodies placed at
/// machine zero, with the table centre (where A and C meet, on the table top) at the origin.
/// trunnion_assembly.step: the same machine (without the enclosure) as an assembly: below the top
/// assembly Frame (base, column, Bolts: kBolts bolts), Y saddle (saddle), X table (x table, two
/// instances of one support), Cradle, Rotary table, Head (spindle nose, spindle head):
/// kAssemblyParts parts. machines/trunnion-demo.json is the machine built from
/// trunnion_machine.step one part per body, and dome5_machine_project.ocam the 5-axis dome
/// project on it (DL-0037).
namespace trunnion_machine {
inline constexpr double kSpindleZ = 450;     // spindle gauge point at machine zero
inline constexpr double kTableRadius = 210;  // round table, top at z = 0
inline constexpr double kCradleInner = 262;  // cradle walls from |x| = 262 to 300
inline constexpr double kSupportInner = 330; // trunnion supports from |x| = 330 to 410
inline constexpr double kColumnFront = 620;  // fixed column behind the table
inline constexpr int kBolts = 8;
inline constexpr int kBodies = 11 + kBolts;                           // 19
inline constexpr int kAssemblyParts = 2 + kBolts + 1 + 3 + 1 + 1 + 2; // 18
inline constexpr int kSubassemblies = 6;
inline constexpr double kEnclosureX = 1000;    // side walls inside |x| = 990 .. 1000
inline constexpr double kEnclosureBack = 1100; // back wall y = 1090 .. 1100, open front and top
} // namespace trunnion_machine

/// vise_assembly.step: the same three vise bodies (base, fixed jaw, moving jaw) in one file.
/// selfcentring_assembly.step: a self-centring vise, its jaws modelled 50 mm apart about Y 0
/// (base, then the jaw on -Y, then the jaw on +Y), opening along +Y.
/// selfcentring_yup_assembly.step: the same vise drawn Y-up (turned -90 degrees about X: its Z is
/// the model's +Y, the first jaw on +Z, the second on -Z, opening along -Z).
namespace selfcentring {
inline constexpr double kJawHalfWidth = 40; // the jaws span X -40..40
inline constexpr double kJawThickness = 20;
inline constexpr double kModelledOpening = 50;
inline constexpr double kBaseTop = 30, kJawTop = 60;
inline constexpr double kMaxOpening = 120;
} // namespace selfcentring

/// dovetail_assembly.step: a dovetail fixture across Y (base, fixed jaw on -Y, moving jaw on +Y),
/// 80 mm long in X. The jaws' tops (the seat) are at Z 26, their flanks lean in at 30 degrees
/// from vertical, 30 mm apart at the seat as modelled; the tenon is 5 mm deep.
namespace dovetail {
inline constexpr double kLength = 80;
inline constexpr double kBaseTop = 20, kSeat = 26;
inline constexpr double kModelledWidth = 30; // between the flanks at the seat
inline constexpr double kFlankAngle = 30.0;  // degrees from vertical
inline constexpr double kDepth = 5;
inline constexpr double kOuter = 60; // the jaws reach Y -60 and 60
/// dovetail_pins_assembly.step: the same fixture with a locating pin on its floor, near the
/// +Y flank.
inline constexpr double kPinX = 25, kPinY = 10, kPinDiameter = 6, kPinHeight = 4;
} // namespace dovetail

/// plate_assembly.step: a fixture plate (X 0..200, Y 0..150, Z 0..15) with a locating pin
/// (Ø10 at X 20, Y 20, 10 tall); the stock's bottom centre goes to the plate's top centre.
namespace plate {
inline constexpr double kLength = 200, kWidth = 150, kThickness = 15;
inline constexpr double kPinX = 20, kPinY = 20, kPinDiameter = 10, kPinHeight = 10;
} // namespace plate

/// chuck_assembly.step: a 3-jaw lathe chuck on the Z axis, facing +Z: a body (Ø160, Z 0..60, bore
/// Ø40) and three jaws at 0, 120 and 240 degrees about Z (the first on +X), each 20 wide, from
/// radius 25 (the gripping face: Ø50 as modelled) out to 70, Z 60..100 (the jaw front).
/// chuck.ocamhold grips Ø4 to Ø130, the bar 15 mm into the jaws.
namespace chuck {
inline constexpr double kBodyDiameter = 160, kBodyLength = 60, kBore = 40;
inline constexpr double kGripRadius = 25, kJawOuter = 70, kJawWidth = 20, kJawFront = 100;
inline constexpr double kMinDiameter = 4, kMaxDiameter = 130;
inline constexpr double kGripLength = 15;
} // namespace chuck

/// collet_assembly.step: a collet chuck on the Z axis, facing +Z: its body (Ø60, Z 0..40, bore
/// Ø40) and a collet in it (Ø40, bore Ø20, Z 0..45: its front). collet.ocamhold grips bars from
/// Ø19.5 to Ø20, 20 mm deep.
namespace collet {
inline constexpr double kBodyDiameter = 60, kBodyLength = 40;
inline constexpr double kOuter = 40, kBore = 20, kFront = 45;
inline constexpr double kMinStock = 19.5, kMaxStock = 20, kGripLength = 20;
} // namespace collet

} // namespace ocam::fixtures
