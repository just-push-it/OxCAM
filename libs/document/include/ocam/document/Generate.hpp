// SPDX-FileCopyrightText: OxCAM contributors
// SPDX-License-Identifier: GPL-3.0-or-later
//
// Turns a project operation into a toolpath: resolves its tool, cutting preset, stock and
// geometry references into the setup's WCS, then runs the strategy.

#pragma once

#include "ocam/document/Document.hpp"

#include <ocam/cad/EdgePath.hpp>
#include <ocam/geom2d/Region.hpp>
#include <ocam/sim/FixtureCheck.hpp>
#include <ocam/sim/Lathe.hpp>
#include <ocam/toolpath/Toolpath.hpp>

#include <memory>
#include <string>

namespace ocam::document {

/// Generates the toolpath of `op` (in `setup`), in the setup's WCS. Throws ocam::Error with a
/// user-facing message when the operation cannot be generated (no tool, no geometry, unsuitable
/// faces, a tool orientation the setup's machine cannot reach, ...), and OperationCancelled
/// when cancelled. Thread-safe as long as the Document is not modified.
toolpath::Toolpath generateToolpath(const Document& doc, const Setup& setup, const Operation& op,
                                    CancelToken& cancel, ProgressSink& progress);

/// The setup as an operation sees it: with a tool orientation of its own (Operation::
/// orientation) its WCS is the operation's frame, else the setup itself. The operation's
/// geometry, stock, heights and toolpath are measured in this frame.
Setup operationSetup(const Setup& setup, const Operation& op);

/// The toolpath of `op` as generated, in its own frame (operationSetup's WCS; with the tool
/// along its Z axis, arcs and canned cycles as the post needs them for 3+2). Equals
/// generateToolpath without a tool orientation.
toolpath::Toolpath generateToolpathInFrame(const Document& doc, const Setup& setup,
                                           const Operation& op, CancelToken& cancel,
                                           ProgressSink& progress);

/// A toolpath in the operation's frame mapped into the setup's WCS (tilted tool axis; arcs out
/// of the WCS planes become lines and canned cycles are expanded).
toolpath::Toolpath toolpathInWcs(const toolpath::Toolpath& inFrame, const Operation& op);

/// The heights an operation uses, in the setup's WCS [mm] (see OperationHeights). Unset
/// feed, top and bottom mean the strategy's own: feed moves starting 1 mm above the uncut
/// material (an R plane above each hole), the stock top, the selected floor and so on.
struct OperationHeightValues {
    double clearance = 0.0;
    double retract = 0.0;
    /// Where feed moves into the operation's top start; unset for hole operations whose feed
    /// height is measured from each hole (holeFeed).
    std::optional<double> feed;
    /// Hole operations: the feed height (R plane) above each hole's top [mm].
    std::optional<double> holeFeed;
    /// Unset where the operation type uses no top height, or takes each hole's
    /// (HeightRef::HoleTop).
    std::optional<double> top;
    /// Unset where the operation type uses no bottom height, and for hole operations whose
    /// Bottom height is measured from each hole (holeBottomFrom).
    std::optional<double> bottom;
    /// Hole operations (usesHoleBottom): the Bottom height is `holeBottomOffset` from each
    /// hole's top (HeightRef::HoleTop) or bottom (HeightRef::HoleBottom).
    std::optional<HeightRef> holeBottomFrom;
    double holeBottomOffset = 0.0;
    std::vector<std::string> warnings; ///< Heights that were raised to stay safe.
};

/// Resolves the operation's height settings, in the operation's frame (operationSetup). Throws
/// ocam::Error with a user-facing message when a reference is not available (no model for "top of
/// part", no selected faces, ...).
OperationHeightValues operationHeights(const Document& doc, const Setup& setup,
                                       const Operation& op);

/// The Front and Back limits of an operation along the rotary axis (DL-0108), in the setup's
/// WCS [mm]: along WCS X on a mill (its 4th axis), along the spindle (WCS Z) on a lathe.
struct AxialLimitValues {
    Vec3 axis = Vec3::UnitX(); ///< The WCS axis the values are measured along.
    /// +1: the Front is at the higher coordinate (the workholding, at the Back, below it); -1: the
    /// other way (a workholding facing down the axis).
    int frontSign = 1;
    double front = 0.0;
    double back = 0.0;
    bool frontStops = false; ///< LimitEnd::Stop: the tool's edge stays inside.
    bool backStops = false;

    double lower() const noexcept { return frontSign > 0 ? back : front; }
    double upper() const noexcept { return frontSign > 0 ? front : back; }
    bool lowerStops() const noexcept { return frontSign > 0 ? backStops : frontStops; }
    bool upperStops() const noexcept { return frontSign > 0 ? frontStops : backStops; }
};

/// Resolves the operation's Front and Back limits (operationSetup's WCS). Throws ocam::Error with
/// a user-facing message when a reference is not available or the Front is not in front of the
/// Back.
AxialLimitValues operationLimits(const Document& doc, const Setup& setup, const Operation& op);

/// Where a chamfer operation is meant to cut the part (DL-0014): within its width of the
/// selected edges, from their height down by the chamfer's depth. The part comparison does not
/// count the part material a chamfer removes there as a gouge: chamfers are seldom modelled.
/// A trace (DL-0088) is the same: an engraving's groove within the tool's reach of its edges,
/// down by its depth. So are a back chamfer (DL-0083: on a hole's far edge, the zone turned over)
/// and a 3D edge break (DL-0083: within the break's width of its edges, `lines`).
/// A thread mill's thread (#243) is one too: a hole's taken out of a hole modelled at its tap
/// drill, out to the major diameter, or a boss's in to its minor diameter, down the thread's
/// length. An operation with a tool orientation of its own (3+2) has its zones in its frame (#234).
struct ChamferZone {
    geom2d::Regions outline; ///< The selected edges at one height (in `frame`).
    double z = 0.0;          ///< Their height (in `frame`).
    double width = 0.0;      ///< Horizontal chamfer width [mm]; with `lines`, the reach.
    double depth = 0.0;      ///< Vertical chamfer size [mm].
    /// When set, the area itself (a trace's reach about its edges), not `outline` +- `width`.
    geom2d::Regions band;
    /// When set, the material within `width` of these lines (in `frame`), whatever its height,
    /// in place of `outline`, `band` and the heights: the edges of a 3D edge break.
    std::vector<std::vector<Vec3>> lines;
    /// Where the zone is in the setup's WCS: the operation's frame (operationFrame), identity
    /// for an operation without a tool orientation of its own.
    Transform3 frame = Transform3::Identity();
};
/// The zones of a chamfer, trace, back chamfer, 3D edge break, thread mill or tapping operation
/// (a Tap, or a Drill in a tapping cycle, on a mill: its holes out to the tap's diameter); empty
/// for other operations (a back counterbore included: it cuts a modelled feature), for a trace
/// following the surface, and for one that cannot be generated.
std::vector<ChamferZone> chamferZones(const Document& doc, const Setup& setup, const Operation& op);

/// How a 2D contour or chamfer runs along one of its selected contours (#117): the side the tool
/// is on and the way it goes, to draw in the view.
struct ContourRun {
    /// The tool centre's path of the final pass, beside the contour on its side, at the
    /// contour's height, as it runs: it starts at the first point. Project frame.
    std::vector<Vec3> path;
    bool closed = false;
    double toolRadius = 0.0;   ///< The cutter's radius there (a chamfer tool's where it cuts).
    Vec3 axis = Vec3::UnitZ(); ///< The tool axis (the operation's Z), project frame.
};
/// The runs of a 2D contour or chamfer, one per loop of its final pass; empty for other
/// operations and for one whose geometry cannot be followed. Without a tool the paths are on the
/// contours themselves. A wrapped contour's (#274): each curve's and slot's last pass at the
/// radius the selection is drawn at, closed once around the part, its axis radial at its start.
std::vector<ContourRun> contourRuns(const Document& doc, const Setup& setup, const Operation& op);

/// Where an operation's heights are drawn in the view while they are edited (#195), in the
/// operation's frame (operationSetup), seen along its Z.
struct HeightsArea {
    /// The operation's area: its machining boundary's extent, else its geometry's, else the
    /// stock's, else the part's. Empty when there is none of them.
    geom2d::Aabb2 area;
    struct Hole {
        Vec2 position = Vec2::Zero();
        double top = 0.0;      ///< Its top (where it opens).
        double bottom = 0.0;   ///< As deep as it goes.
        double diameter = 0.0; ///< 0: unknown.
        double segments = 0.0; ///< How far `top` is above the picked hole's own top.
    };
    /// Hole operations: the holes (bosses for an outside thread mill) they machine.
    std::vector<Hole> holes;
    /// A hole operation on a lathe's spindle (no live tool): its hole is on the axis, where only
    /// its generated toolpath says (its cycles' top, R plane and bottom); `holes` is empty.
    bool spindleAxis = false;
};
/// The area and holes of `op`; never throws (what cannot be had is left out).
HeightsArea heightsArea(const Document& doc, const Setup& setup, const Operation& op);

/// Bumped whenever the strategies generate different toolpaths from the same inputs (fixes,
/// new defaults): toolpaths cached by an earlier revision are then generated again.
// 2: default heights, feed height on entry only; 3: chamfer outlines on the side they open to;
// 4: contour outlines too; 5: turning keeps clear of the chuck; 6: rest machining on stock
// carried from earlier setups; 7: 3D roughing links stay down where the way is clear; 8: 3D
// roughing fine levels take each column at the deepest level reaching it, rest sees its own cuts;
// 9: 3D roughing circles cross straight where they would cut only air; 10: 3D roughing passes
// along a wall flow on round the part where it bulges into their way; 11: turning roughs only
// the material its side reaches, sees earlier holes and ends a blind bore on the axis; 12: lathe
// setups start from what an earlier setup left, and rough passes end where the material does;
// 17: 3D roughing entries just off the material are fed down from the approach height; 18: 3D
// roughing cuts open areas on loops parallel to the part and partial levels only over flats;
// 19: facing, 2D pockets, contours and traces cut in one pass unless multiple step downs are on;
// 20: 3D roughing's experimental constant-engagement clearing (DL-0093) reports what it leaves
// standing, links tangent and ends a trace where no material worth cutting is left; 21: it keeps
// the material on the cutting side and links at depth up to eight stepovers; 22: it leads in and
// out of each cut (lead radius), links tangent, and ends a level with a pass along its walls;
// 23: it chooses between a way at depth and a lift on time, comes down at rapid beside an entry,
// and takes a level's pieces nearest first; 24: it tries a start before moving to it, enters
// webs standing between two cuts, slices off what stops the wall pass, and reads the engagement
// on finer cells at small stepovers; 25: its short and cutting links stay in the area and out
// of other levels' stock, a ramp entry ends with a lap at depth, a closed entry near the part
// comes down from the near-part height; 26: it weighs a lift against a way at depth with the
// machine's rapid rate; 27: 2D contours and chamfers lead down on to the lead-in and up off the
// lead-out, 3D finishing leads on to and off its passes (DL-0094); 28: 3D roughing always clears
// at constant engagement (DL-0093): the traced passes and medial circles are gone, and area by
// area takes a level's nearest piece within the area; 29: hole operations (back boring and live
// tools included) machine only the holes selected, and refuse with none (no longer every hole
// that fits, nor a live tool on the spindle's axis); 30: drilling, tapping, boring and thread
// milling go down to their Bottom height, per hole (their depths of earlier versions migrate to
// it); a tap's breakthrough applies only with the Bottom at each hole's bottom; 31: a chuck or
// collet (on a mill as on a lathe) closes on the stock's width over its grip length, not its
// largest, and toolpaths keep clear of it where it then stands; 32: in soft jaws, a lathe's stock
// carried over from an earlier setup is gripped over the depth bored, not the grip length; 33:
// multi-axis and wrapped toolpaths that reach the fixtures or workholding are refused, no longer
// passed with a warning (DL-0100); 34: 3D roughing leaves every level's wall a cell past the
// allowance (its moves keep to the line of the pass along the walls), goes on along a wall and
// leads out where a trace ends against it, and cuts the film over a pocket's edge at the flat
// above it (#72); 35: it stays down up to the operation's maximum stay-down distance (20 mm unless
// set), not a limit weighed on the time of a lift, a tangent link included, and lifts over the
// retract height with a full retract type (#74); 36: its engagement is read on material that errs
// toward too much at the edges of earlier cuts, held 1° under the stepover's angle (was 2°); 37:
// hex bar stock sized from the part measures the part's reach towards each flat, not its rotated
// bounding box (smaller for round and hex parts), and the Haas mill post takes peck tapping; 38:
// an operation's orientation turns the setup's WCS about its origin, an older file's orientation
// origin dropped (#90); 39: flat area finishing on selected faces enters from the side only within
// the tool's reach of them (the machining boundary, DL-0103); 40: a 2D contour whose top is at or
// below its floor cuts one level at the floor (was nothing), and open contours run past their
// ends by their Extend start and Extend end (#117); 41: open contours in line whose extensions
// reach across the gap between them are cut as one, with one lead-in and one lead-out (#151); 42:
// flat area finishing enters from above over the top height, or over the in-process stock with
// rest machining, and ramps down the whole depth (was just above the flat) (#157); 43: collision
// detection (DL-0114, #159): the shank and holder keep the operation's holder clearance from the
// part (3-axis toolpaths trimmed where they cannot, multi-axis and wrapped ones flagged), and the
// operation's Collision detection can fail or skip the checks; 44: pockets and flat area
// finishing enter uncut material only by the chosen entry: an area a ramp or helix does not fit
// is left (was a plunge), a helix no longer falls back to a ramp, and an area with an island
// takes the helix too (#169); 45: with the operation's Shank / neck (on by default) the neck, and
// a shank no wider than the cutting part, keep off the part too: 3-axis toolpaths are trimmed
// where they would rub it, multi-axis and wrapped ones flagged (DL-0114); 46: under Avoid / trim,
// 3D roughing, pockets and flat area finishing plan each level around the fixtures and the part's
// reach of the shank and holder, and a trimmed cut is entered again from the feed height by the
// operation's entry (was a plunge from the retract height), or left out where the entry does not
// fit (#174); 47: under Avoid / trim, a 2D chamfer plans each edge around the fixtures and the
// part's reach of the shank and holder: an edge that runs into them is cut in the stretches
// around them, each in and out by the chamfer's own leads, linked at the retract height; a
// chamfer trimmed after is entered again by a plunge from the feed height (was a ramp across the
// part), and every edge's way down is fed below the feed height (was the highest edge's only)
// (#232); 48: drilling, tapping and boring on a lathe are live or static as their tool's Live
// tool says, not by a setting of the operation's (an operation that chose otherwise now cuts as
// its tool is, DL-0097, #278); 49: a wrapped contour unrolls each selection at the radius it is
// drawn at (a curve's nearest point, a slot's rims) and keeps the angles down to the floor, a
// wall's offset is the tool's widest radius up to the wall's top (a ball groove is cut on its
// middle), a slot within 0.02 mm of the tool's width is cut on its middle line whole, and the arc
// offset warning is gone; at a Stop a slot keeps the tool's whole radius inside it (#274); 50:
// turning at a constant rpm (Constant surface speed off, and threading) turns at the
// operation's Spindle speed exactly, its feeds per revolution at it (was the cutting speed on
// the stock's diameter, at most the Spindle limit), and the Spindle limit is in the toolpath
// only with constant surface speed (#266 follow-up); 51: under Avoid / trim, the level-based
// strategies' keep-outs follow round obstacles on the field to 0.01 mm, not the sampling grid's
// staircase, and grow by twice that instead of a grid cell's diagonal (#317); 52: 3D finishing
// leads, and the way down to them, keep within the machining boundary (shrunk, or left out with a
// warning, where they would leave it), and a parallel pass's link along the surface is made only
// where it stays inside the boundary (#373); 53: under
// Avoid / trim, the level-based strategies' keep-outs also hold an obstacle's corners down to 30
// degrees off the middle of an edge's chord (was up to half a grid cell's diagonal short), and
// grow by 4.73 times the tolerance instead of twice it (#340); 54: a lathe setup holding its part
// in the machine's own chuck keeps turning and holes on the spindle's axis clear of that chuck as
// of a chuck of its own, and live-tool milling under its Collision detection (#327); 55: Z-level
// roughing thins each level's outline of the part and its pieces of tool centres to the chord
// tolerance, so its paths move by up to twice that (#371); 56: a machining boundary's selected
// contours and sketch profiles nest even-odd, faces' outlines and loops of different models
// included (they were united), and loops that touch or cross are refused; 3D contour and pencil
// finishing link along the surface only where the link stays inside the machining boundary, and
// no lead or link crosses a gap between two of its regions (#373); 57: an offset or a boolean
// whose result Clipper2 nests wrongly is nested by its loops' orientation: 3D roughing no longer
// enters the keep-out round a post as an area of its own and cuts into it (#370); 58: 3D adaptive
// roughing tries a start whose trace took nothing again once a later cut has taken material within
// two tool radii of it (was never again in that level), and the pass along the walls comes in
// facing the way it goes on (was the way to the line's next point, which at a vertex could be a
// hundredth of a millimetre off) (#381); 59: under Avoid / trim, a lead-out whose cut was left out
// is not entered again (#403), and an operation with nothing left to cut is refused (#402, #403); a
// 2D pocket or plunge rough refuses a selected floor that faces away from the tool (#404); a
// wrapped pocket's region outlines no longer split straight edges and stops into 64 points a map
// cell (#411); a pocket's rounded corner (a cylinder under half way round) is no longer a hole for
// recognition or "same size"; picked in a hole operation it is a blind hole to the floor around it
// (no breakthrough), drilled to the operation's Depth, but not when it is closed on the tool's
// side, and only a picked face (not an edge of the same index) selects it (#406); 60, the lathe
// fixes for 0.5:
// - a part that is not round turns to its whole silhouette about the spindle axis (was the
//   union of 9 sections, #386), and a turned thread that runs past the diameter it is cut on
//   warns (#390);
// - a live tool's holes on a lathe that turns the part by C go from hole to hole round the part
//   as C turns it, not straight across (#388);
// - finish turning leaves a bore along Z and feeds up the face of the stock behind its end
//   before the rapid out (as does the rough profile pass), and runs down a hole drilled past the
//   stock it finishes only as far as that stock (#385); roughing and finishing warn of stock
//   they leave or cut too thick (#393); grooving feeds from just off the stock earlier
//   operations left, and finishing and grooving work on that stock (#394); with a limited Z
//   range, finishing and the rough profile pass run to its back Z (#385);
// 61: 3D rest roughing judges the rest near a level by the tool's width at each height: the fillet
// an earlier tool's corner radius left at the foot of the walls is no longer rest to a tool with as
// large a corner, which ran the wall passes again where its cells stood past the part zone (#427)
// 62: under Shank / neck, a shank or neck no wider than the cutting part starts at the flutes'
// top: the 0.05 mm it is kept clear of the part is sideways only. Flutes exactly as long as a hole
// is deep reach its bottom again (the perf suite's tap was refused)
// 65: 3D roughing's engagement limit comes from its Load limit, a width: a Largest engagement
// angle set on the operation is read as its width, and the passes can differ by rounding (#440)
// 67: 3D flat finishes one area before the next, the nearest first, and the loops round a post one
// after another; specks the clipping left in its tool-centre area are dropped, which made passes
// that cut nothing (#435)
// 68: a live tool's link between holes on a lathe that crosses C 0 turns the part the short way
// round, as the control does, not back through 180 degrees (#432)
// 69: 3D flat area finishing refuses a tool without a flat bottom, where it gave an empty
// toolpath with a warning (#464)
// 70: a live tool operation on a lathe is refused while the setup's WCS is off the bar's axis;
// a toolpath an earlier version saved there is made again, and refused (#494)
// 71: a new Bore feeds from above its Top height, the highest of its selected holes, so it no
// longer rapids into a step of a stepped hole it has not cut yet (#473)
// 72: a 2D pocket or plunge rough clears over a hole going down from its floor, which it kept out
// of as an island (#475); a chamfer takes a width of 0, its flank on the picked edge (#477)
// 73: projects save their toolpaths' numbers exactly, so a reopened project posts what a fresh
// generate does (#507); a 2D contour takes picked walls, along their foot (#478)
// 74: the loops of 2D pocket, 3D flat and rotary flats are shrunk from the first loop, thinned to
// half the tolerance, instead of from the outline: the same loops within the tolerance, and 3D
// flat on a ragged flat no longer takes minutes (#491)
// 75: lathe roughing with Past back end above 0 makes the passes it makes at 0, longer; it went on
// down to the axis, or out through the part (#531)
// 76: rest machining after a 2D contour compensated in the control starts from the stock the
// control leaves, not one with the wall cut away by the tool's radius (#528, DL-0136)
// 77: every hole operation goes up to the retract height between two holes, where it stayed at the
// R plane between holes at the same height and went through a rib between two pockets, and went up
// to the clearance height between holes at different heights (#530)
// 78: a slot's end over the slot's floor is a blind hole: no breakthrough goes into the floor
// there. New drilling and boring operations stop at each hole's bottom, the drill by its point
// (#539)
// 79: Drilling uses the cycle set in it: Automatic, which chose one by the tool, the Dwell and each
// hole's depth, is gone, and an operation saved with it pecks all its holes if it pecked any (#541)
// 80: 3D parallel finishing ends its passes at vertical walls, where it cut down them and into
// them; not with a conical tool (#542)
// 81: a 2D contour compensated at the control has the vertical lead arcs and keeps its lead line
// with Lead radius 0 (Wear, Inverse wear), and the control takes In control's offset off along the
// lead-out line where the tool has room, which the next operations' stock shows (#538, DL-0142)
// 82: a vertical lead arc within a micron of the G18 or G19 plane lies in it, so it is output as
// one arc instead of short lines (DL-0094)
// 83: a 2D contour's In control lead lines are shortened, or refused, where the whole tool would
// cut the part, and In computer checks its vertical lead arcs all along (#545, DL-0142)
// 84: a 2D pocket takes floors at different heights and cuts each to its own, which it refused; its
// toolpaths on floors at one height are the same (#510)
// 85: turning's heights, limits and Stock are the operation's own; grooving starts from the whole
// stock again unless its Stock is the remaining stock; roughing across Z no longer rapids through
// the part's shoulders; the stock after a finish compensated in the control has its nose start at
// a limited Z front as the control does (#449)
// 86: a turning finish compensated in the control starts a nose radius in front of the Z front
// (behind the Z back away from the chuck) it is limited to, clear of a shoulder there (#577,
// DL-0051)
// 87: the stock after a turning finish compensated in the control has the ramp the nose leaves at
// the part's back end, where the control holds it off the lead-out (#576, DL-0051)
// 88: a turning finish compensated in the control leaves out the corners and grooves its nose does
// not fit, and cuts under the profile with a negative Stock to leave (#585, DL-0051)
// 90: a turning finish compensated in the computer cuts under the profile by all of a negative
// Stock to leave larger than its nose radius (#600, DL-0051)
// 91: a turning finish compensated in the control whose last move or lead-out is too short for the
// nose takes the compensation off along the lead-out (#586, DL-0051)
// 92: turning moves the whole profile by Stock to leave on the diameter and along Z, whatever its
// angle (#605, DL-0149)
// 93: a turning finish In control goes round every corner its nose does not fit (#606, DL-0051)
// 94: a turning finish, and roughing's pass along the profile, down a drill point to the axis end
// with the nose against both sides of it (#611, DL-0051)
// 95: a vise on a mill closes on what the earlier setups left between its jaws, not on the block
// they started from, and toolpaths keep clear of it there (#615, DL-0150)
// 96: a face groove keeps the tip of a ring in its floor (#623, DL-0048)
// 97: the turned outline of a bore with a cross hole is the bore's, without steps at the hole
// (#626, DL-0128)
// 98: a turning finish In control starts against the front edge and the taper, chamfer or round
// behind it where the straight stretch between them is too short for the nose (#625, DL-0051)
// 99: turning with a Stock to leave (Z) under 0 no longer takes the front edge for a bigger
// diameter (#625, DL-0149)
// 100: roughing's last pass on a lathe no longer stops short, along the surface it leaves (#622,
// DL-0020)
// 101: a turning finish, and roughing's profile pass, go straight on behind the part's back end
// (#621, DL-0134)
// 102: a bore's finish, and roughing's profile pass, feed in across the bar behind the part
// before the rapid out (#629, DL-0020)
// 103: a turning finish under size along Z runs in from the part's own front (#619, DL-0149)
// 104: an inside finish feeds along a blind bore's flat bottom to the center however little is left
// there (#633, DL-0020)
// 105: a finish In control ends within Past back end on a part with a pointed end (#636, DL-0051)
// 106: roughing a bore backs out along Z where its last pass ends inside the Clearance (#642,
// DL-0020)
// 107: 2D contours keep their leads off the whole part and start where they fit, cut the walls that
// rise from a picked floor, start In control with a lead line, go down beside a square tab at the
// plunge feed and cut straight walls exactly straight (#656, DL-0151)
// 109: a 2D contour cuts each outline to its own bottom with Bottom on the selected geometry, cuts
// outlines inside one another each on its own side, and pocket walls with a radius at the foot from
// inside (#661, DL-0153)
// 110: 3D roughing's passes are smooth: arcs tangent to one another, at the load limit (#653,
// DL-0093)
// 111: 3D roughing no longer loses track of uncut stock when rounding reversed the outline of a
// hairline sliver (#653, DL-0018)
// 112: a 2D pocket cuts out through its open sides and comes in there, goes over a face beside them
// that was not picked only as far as the picked floor takes, and cuts up to walls with a radius or
// chamfer at the foot; a bull nose leaves no ridge on its floor (#660, DL-0152)
inline constexpr int kToolpathRevision = 112;

/// The containment (strategies::kBoundaryToolKey) of an operation that machined outside its
/// machining boundary, which is no longer offered (#373): none chosen yet. Generation refuses it.
inline constexpr const char* kNoContainment = "";

/// A key that changes whenever anything affecting the operation's toolpath changes (operation,
/// setup, tool, models, program version and kToolpathRevision). Used to cache generated
/// toolpaths.
std::string toolpathInputKey(const Document& doc, const Setup& setup, const Operation& op);

/// A turning operation at a constant rpm (Constant surface speed off, or threading) in a
/// project of an earlier version, which had no Spindle speed: it turned at the cutting speed
/// on the stock's diameter, at most its Spindle limit (#266 follow-up).
struct EarlierSpindleSpeed {
    Uuid operationId;
    int rpm = 0;           ///< That speed, rounded to a whole rpm.
    double diameter = 0.0; ///< The stock's diameter it was taken on [mm].
    bool atLimit = false;  ///< The Spindle limit capped it.
};

/// The speeds earlier versions turned the operations at that turn at a constant rpm and have
/// no Spindle speed ("spindle_rpm") saved: what Document::open sets, and says it set. An operation
/// without what that needs (a preset with a cutting speed, the setup's lathe geometry) is left
/// out: its Spindle speed stays 0, and generating it is refused, naming the field.
std::vector<EarlierSpindleSpeed> earlierSpindleSpeeds(const Document& doc, CancelToken& cancel);

/// Where the passes of an earlier version's rough or finish turning operation ended.
struct EarlierZEnd {
    bool front = false; ///< At its Z front: it runs away from the chuck. Else at its Z back.
    double z = 0.0;
    double past = 0.0; ///< How far that is past the part's end without Past back end [mm].
};
/// Set when the Z range of that operation goes further: its passes went no further than Past back
/// end past the part, a finish's nose centre (DL-0133). Document::open sets it, so the operation
/// cuts what it did.
std::optional<EarlierZEnd> earlierZEnd(const Document& doc, const Uuid& operationId,
                                       CancelToken& cancel);
/// What a drilling operation of an earlier version has for "cycle" from reading its project until
/// Document::open: it was Automatic, stored or by default. No operation of an open document has it.
inline constexpr const char* kEarlierAutomaticCycle = "auto";

/// The cycle an earlier version's Automatic chose for a drilling operation (DL-0141).
struct EarlierDrillCycle {
    std::string cycle = "drill"; ///< The "cycle" parameter's value.
    std::size_t nowPecked = 0; ///< Holes that were drilled without pecks, among others that pecked.
};

/// That cycle, from the operation's tool, its Dwell and its holes' depths; none for an operation
/// that was not Automatic. One whose holes cannot be told, which was refused anyway, drills.
std::optional<EarlierDrillCycle> earlierDrillCycle(const Document& doc, const Setup& owner,
                                                   const Operation& op, CancelToken& cancel);

/// What a 2D pocket of an earlier version has for "order" from reading its project until
/// Document::open: it had no such choice. No operation of an open document has it.
inline constexpr const char* kEarlierPocketOrder = "earlier";

/// The order an earlier version cut a 2D pocket in (DL-0152), as "order" has it: by level where
/// its floors are at one height, or cut to one; by pocket otherwise. None for an operation that has
/// an order.
std::optional<std::string> earlierPocketOrder(const Document& doc, const Setup& owner,
                                              const Operation& op);

/// The diameter a turning operation at a constant rpm (Constant surface speed off, or threading)
/// shows its cutting speed at, next to its Spindle speed (#291): a thread's major diameter
/// (strategies::threadMajorDiameter), otherwise the stock's diameter, as earlierSpindleSpeeds
/// takes it [mm]. Only shown: the output turns at the Spindle speed (ADR-0004). Throws
/// ocam::Error saying why when there is none (no model, no stock, a thread without a diameter).
double constantRpmDiameter(const Document& doc, const Setup& setup, const Operation& op,
                           CancelToken& cancel);

/// Whether the operation's toolpath depends on the in-process stock its setup's earlier
/// operations leave (DL-0119), so it is generated after them, on their toolpaths: its strategy
/// uses that stock (strategies::usesStockBefore: rest machining on), or the setup is on a lathe,
/// where operations find what earlier holes and turning left (DL-0043).
bool dependsOnStockBefore(const Document& doc, const Setup& setup, const Operation& op);

/// The toolpath of `op` (in the setup's WCS) from the document's toolpath cache when it holds
/// one for the current inputs, else generated and stored there. Throws like generateToolpath
/// (failures are not cached).
std::shared_ptr<const toolpath::Toolpath> cachedToolpath(const Document& doc, const Setup& setup,
                                                         const Operation& op, CancelToken& cancel,
                                                         ProgressSink& progress);

/// Like cachedToolpath, in the operation's own frame (generateToolpathInFrame); the cache keeps
/// toolpaths this way.
std::shared_ptr<const toolpath::Toolpath>
cachedToolpathInFrame(const Document& doc, const Setup& setup, const Operation& op,
                      CancelToken& cancel, ProgressSink& progress);

/// Refuses (ocam::Error, UserInput) an operation whose toolpath's coolant is not one of the
/// machine's coolant options (machine::Machine::hasCoolant, DL-0116), naming the operation, the
/// coolant and the machine. cachedToolpath and cachedToolpathInFrame check it, so generating,
/// simulating and posting refuse it.
void checkCoolant(const machine::Machine& machine, const Operation& op,
                  tooling::CoolantSet coolant);

/// The side a contour or chamfer along a selected face's outline, or along the closed loop a
/// selected edge belongs to, runs on: the side the outline opens to, where the part is not (just
/// inside and just outside the outline, a little below and above its height). Default when that
/// cannot be told (the edge closes no loop, or the part is on both sides or neither).
GeometrySide automaticSide(const Document& doc, const Setup& setup, const ShapeRef& ref);

/// The edges (1-based) of the outline that a click on an edge takes for an operation (Contour
/// picking, `loop_of`): for a wrapped operation, its outline on a cylinder about the rotary axis
/// (the WCS X; on a lathe the spindle) when it lies on one (cad::edgeLoopAround); otherwise its
/// outline on a face across the operation's tool axis (cad::edgeLoopOf). Just {edgeIndex} when
/// neither holds it, or the model is not in the project.
std::vector<int> outlineEdges(const Document& doc, const Setup& setup, const Operation& op,
                              const Uuid& modelId, int edgeIndex);

/// A contour of an operation's geometry (edges with one ShapeRef::contour number, DL-0109)
/// chained in the setup's WCS and flattened along its Z.
struct ContourChain {
    /// Open from its end with the lower X (then Y), the way its Left and Right look along it;
    /// closed when its edges close a loop.
    geom2d::Polyline path;
    double z = 0.0; ///< Its lowest point.
};
/// The edges `item` (one model's) chained into one contour; nullopt when they do not make one
/// (they do not join end to end, or run along the tool axis), or are not edges of one model in
/// the project.
std::optional<ContourChain> contourChain(const Document& doc, const Setup& setup,
                                         const std::vector<ShapeRef>& item, double tolerance);
/// An edge joined to an open contour being picked (#212): cad::openChainJoin on the setup's
/// model, its axis the setup's Z.
struct OpenContourJoin {
    cad::OpenChainJoin::Result result = cad::OpenChainJoin::Result::Invalid;
    /// Joined: the contour's edges end to end, those of `chain` as they were and the edges added,
    /// the one clicked among them.
    std::vector<ShapeRef> chain;
    int added = 0; ///< Joined: how many edges were added.
};
/// `edge` joined to an end of the open contour `chain` (edges of one model, end to end), by the
/// shortest run of the model's edges between them when it does not touch one; never through
/// `excluded` (the operation's geometry), and never closing the contour (cad::openChainJoin);
/// ends meet as contourChain's do with this `tolerance` (cad::chainJoinTolerance).
/// Invalid when the edges are not of one model in the project or are not found in it.
OpenContourJoin joinOpenContour(const Document& doc, const Setup& setup,
                                const std::vector<ShapeRef>& chain, const ShapeRef& edge,
                                const std::vector<ShapeRef>& excluded, double tolerance);
/// The side an open contour of these edges opens to, where the part is not (as automaticSide,
/// at the middle of its longest segment): Left or Right, looking along ContourChain::path. Left
/// when that cannot be told. When they close a loop: automaticSide of the first edge, else the side
/// the loop opens to (the foot of a wall with a radius below it).
GeometrySide automaticContourSide(const Document& doc, const Setup& setup,
                                  const std::vector<ShapeRef>& item);

/// The setup's fixtures and its placed workholding bodies (DL-0034, DL-0035) as coarse meshes in
/// the WCS, named after their models and bodies. Throws Error(InvalidArgument) with a user-facing
/// message when a fixture is missing or the workholding cannot be placed.
std::vector<sim::FixtureBody> fixtureBodiesInWcs(const Document& doc, const Setup& setup);

/// A lathe setup's tailstock and steady rest as solids, in its WCS (DL-0052).
struct LatheSupport {
    std::string name;
    Uuid id; ///< Stable, for the view.
    cad::Model model;
};
std::vector<LatheSupport> latheSupports(const Document& doc, const Setup& setup);

/// The setup's fixtures and workholding bodies as the areas they sweep turning with the spindle
/// (sim::revolvedEnvelope), grown by `grow` [mm]. Throws like fixtureBodiesInWcs.
std::vector<sim::LatheBody> latheBodies(const Document& doc, const Setup& setup, double grow);

/// The machine's own chuck, when a lathe setup holds its part in it on the main spindle
/// (usesMachineChuck), as a coarse mesh in the setup's WCS: where the simulation has it
/// (machine::latheSolids on latheWorkMount). None for any other setup, or when the machine gives
/// its chuck no size. Throws like latheGeometry.
std::optional<sim::FixtureBody> machineChuckInWcs(const Document& doc, const Setup& setup);

/// Whether generation has anything to keep the setup's tools clear of (DL-0114): its fixtures and
/// workholding (hasFixtures), or the machine's own chuck (machineChuckInWcs, #327).
bool keepsClearOfChuck(const Document& doc, const Setup& setup);

/// What generation keeps the setup's tools clear of: fixtureBodiesInWcs, then machineChuckInWcs.
std::vector<sim::FixtureBody> keepClearBodiesInWcs(const Document& doc, const Setup& setup);

/// keepClearBodiesInWcs as the areas they sweep turning with the spindle, as latheBodies.
std::vector<sim::LatheBody> latheKeepClear(const Document& doc, const Setup& setup, double grow);

/// Soft jaws bored to fit (DL-0069), in the setup's lathe plane (WCS Z, radius): the jaws where
/// they stand while bored (clamping the ring or plug), before and after the bore, and the bore.
/// Throws Error(InvalidArgument) when the setup's jaws are not soft jaws bored to fit.
struct SoftJawBoring {
    geom2d::Regions before;
    geom2d::Regions after;
    bool bore = true; ///< A bore into the jaws (an outside grip); else a step on their outside.
    double diameter = 0.0;
    double depth = 0.0;
    double clampDiameter = 0.0;
    double floor = 0.0; ///< The bore's floor (where the work stops), WCS Z.
};
SoftJawBoring softJawBoring(const Document& doc, const Setup& setup);

/// Transform from model coordinates to the setup WCS.
Transform3 modelToWcs(const ModelEntry& model, const Setup& setup);

/// An operation's Collision detection (DL-0114): "disabled", "avoid" or "fail"; its ParamDef's
/// default where the operation does not set it, "avoid" for operations without it (turning).
std::string collisionDetection(const Operation& op);

/// A dovetail cutter working on a generated dovetail blank (DL-0113) whose flanks it does not
/// match: one sentence per blank, naming the cutter's angle (DL-0111) and the flanks'. The blanks
/// are the models the operation's geometry is picked on, the setup's part when it has none.
/// Empty for any other tool or model. Every toolpath of such an operation carries them as
/// warnings.
std::vector<std::string> dovetailCutterWarnings(const Project& project, const Setup& setup,
                                                const Operation& op);

/// A sketch's plane in the project frame (sketch coordinates (x, y, 0) to the project frame,
/// DL-0105). A sketch made on a planar face follows it: its normal is the face's, its origin and
/// X are the stored ones projected on to the face's plane. Throws Error(InvalidArgument) when
/// that face is no longer a planar face of its model.
Transform3 sketchPlane(const Document& doc, const Sketch& sketch);

/// Turning geometry of a lathe setup in the lathe plane (u = WCS Z = spindle axis, v = radius):
/// the part's half profile (cad::axialProfile) and the stock: a bar (cylinder stock along the WCS
/// Z axis, or the part's envelope grown by the stock offsets), or what the earlier lathe setup it
/// comes from left (DL-0044). Throws Error(InvalidArgument) when the setup has no model, the stock
/// is not a bar on the spindle axis, or an earlier setup's stock cannot be carried over.
/// On a lathe, does this operation cut with a live tool? Drilling, tapping and boring: as their
/// tool is (tooling::isLive, its Live tool setting; none without a tool); the other milling
/// operations always do, turning never (DL-0097). (Elsewhere it means nothing.)
bool liveDrive(const Operation& op, const tooling::Tool* tool);
/// On a lathe, the operation's tool in the other kind of block (operationHolderMismatch, #278):
/// the warning its toolpath carries when handed out. None elsewhere, or when they agree.
std::optional<std::string> holderWarning(const Project& project, const Setup& setup,
                                         const Operation& op);
/// liveDrive with the operation's tool in `project`.
bool liveDrive(const Project& project, const Operation& op);
/// `op` takes `tool`, with its first cutting preset (none without one). A new operation and a
/// change of tool both go through here. `tools`: the project's, with the one `op` had
/// (setCycleForTool).
void assignTool(Operation& op, const tooling::ToolLibrary& tools, const tooling::Tool& tool);
/// A drilling operation's Cycle as `tool` is picked for it: a tap taps, a reamer or a boring bar
/// bores, any other drills. It stays as it is when the tool it had, `before` (null: none), is of
/// the same type. Only picking a tool does this; generating never does (DL-0141).
void setCycleForTool(Operation& op, const tooling::Tool* before, const tooling::Tool& tool);

/// The tool a new operation of `type` starts with: the first of the project's tools that suits
/// the type, else the first of the right kind (turning or milling, probe or not), else none.
const tooling::Tool* defaultToolFor(const Project& project, std::string_view type);

/// A new operation as "Add operation" makes it: `parameters` (the user's starting values for
/// the type) set, a tool assigned (assignTool), and its heights as they are measured
/// (defaultHeights). The tool is `previous`'s (the operation it follows), with the same cutting
/// preset if the tool still has it, when that tool is the type's own kind of tool; otherwise,
/// and without `previous`, the one defaultToolFor gives. `previous`'s preset overrides are not
/// copied.
Operation newOperation(const Project& project, std::string_view type, std::string name,
                       const Json& parameters = Json::object(),
                       const Operation* previous = nullptr);
/// On a lathe: a live tool going around what it cuts rather than straight into a hole (milling,
/// thread milling, helical boring), on the stock as dexels (DL-0066).
bool liveGoesAround(const Operation& op, const tooling::Tool& tool);
/// `op` is enabled, and is a live tool going around what it cuts.
bool liveMills(const Project& project, const Operation& op);
/// The stock `setup` starts from has been milled by a live tool, in a lathe setup on the way.
bool stockIsMilled(const Project& project, const Setup& setup);

struct LatheGeometry {
    geom2d::Regions part;
    bool partIsRound = true; ///< The part is the same all round the spindle (cad::turnsAboutZ).
    geom2d::Regions stock;
    /// What an earlier setup this stock comes from cut beside its profile: threads and holes.
    sim::LatheStock carriedCuts;
    std::vector<std::string> warnings; ///< What the stock from an earlier setup leaves out.
};
LatheGeometry latheGeometry(const Document& doc, const Setup& setup, CancelToken& cancel);

/// The outline that cuts in a lathe simulation: a turning tool's insert on the toolpath's side, or
/// a hole tool's silhouette (tooling::holeToolOutline).
geom2d::Polyline latheCutter(const tooling::Tool& tool, const toolpath::Toolpath& path);

/// What a lathe operation's tool really does: its toolpath, or with nose compensation in the
/// control (whose program is the profile) the same operation with it in the computer, which is the
/// path the control makes of it. A pass from a Z the user set starts as the program has it
/// (toolpath::noseByControl), and one to the back end stops a nose radius short of it, held off the
/// lead-out.
toolpath::Toolpath latheCutPath(const Document& doc, const Setup& setup, const Operation& op,
                                const toolpath::Toolpath& path, CancelToken& cancel,
                                ProgressSink& progress);

/// What a milling operation's tool really does: its toolpath, or with the control's cutter
/// compensation (whose program is the wall) the path the control makes of it with the radius of
/// the tool as entered on its offset page (toolpath::compensatedByControl, DL-0136).
toolpath::Toolpath millCutPath(const toolpath::Toolpath& path, const tooling::Tool& tool);

/// A lathe toolpath as the simulation sweeps it: cycles as plain moves, and a tap's moves with its
/// pitch (threads remove nothing, sim::simulateTurning).
toolpath::Toolpath latheMoves(const toolpath::Toolpath& path, const tooling::Tool& tool);

} // namespace ocam::document
