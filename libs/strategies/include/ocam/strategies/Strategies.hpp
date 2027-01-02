// SPDX-FileCopyrightText: OxCAM contributors
// SPDX-License-Identifier: GPL-3.0-or-later
//
// 2.5D milling and drilling strategies (phase 3). All geometry is in WCS coordinates; the tool
// axis is +Z. Each function validates its inputs (Error(InvalidArgument)), honours the cancel
// token (OperationCancelled) and reports non-fatal issues in Toolpath::warnings.
//
// Design notes and sources: docs/design-log/0006 to 0009.

#pragma once

#include "ocam/strategies/Common.hpp"

#include <ocam/geom2d/Region.hpp>
#include <ocam/geom3d/Mesh.hpp>

#include <functional>
#include <memory>
#include <vector>

namespace ocam::strategies {

// -- Facing --------------------------------------------------------------------------------

enum class FacingPattern { ZigZag, OneWay };

struct FacingParams {
    double stepoverRatio = 0.7; ///< Fraction of the tool diameter.
    double stepDown = 0.0;      ///< 0 = single pass.
    double stockToLeave = 0.0;  ///< Axial.
    double angle = 0.0;         ///< Pass direction from +X [rad].
    FacingPattern pattern = FacingPattern::ZigZag;
    double overrun = 2.0; ///< Tool edge travel beyond the stock outline [mm].
};

/// Faces the stock outline (`area`) from `topZ` down to `finalZ` (+ stock to leave).
toolpath::Toolpath facing(const geom2d::Regions& area, double topZ, double finalZ,
                          const FacingParams& params, const Context& ctx);

// -- Pocket ---------------------------------------------------------------------------------

enum class EntryKind { Helix, Ramp, Plunge };
/// Both: 3D roughing's clearing only, each trace on either side (DL-0127).
enum class CutDirection { Climb, Conventional, Both };
/// What goes first where a pocketing operation cuts several pockets in several levels.
enum class PocketOrder {
    ByPocket, ///< Each pocket down to its floor before the next.
    ByLevel   ///< Every pocket at one height before any goes deeper.
};

struct PocketParams {
    double stepoverRatio = 0.45;
    double stepDown = 0.0; ///< 0 = single level.
    double stockToLeaveXY = 0.0;
    double stockToLeaveZ = 0.0;
    EntryKind entry = EntryKind::Helix;
    double rampAngle = 2.0 * kPi / 180.0;
    std::optional<double> helixRadius; ///< Helix path radius [mm]; unset: kHelixRadiusShare r.
    /// Where the helix does not fit it shrinks as little as it has to, down to this [mm]; unset: it
    /// does not shrink.
    std::optional<double> minHelixRadius;
    CutDirection direction = CutDirection::Climb;
    PocketOrder order = PocketOrder::ByPocket;
    /// From one level of a pocket to the next, across at the height the next is entered from where
    /// the way is cut, instead of over the retract height.
    bool stayDown = false;
    /// After a pocket's last level, back up over the `feet` of its walls in steps of this size,
    /// each out to where the tool then reaches, up to their top [mm]; 0: no.
    double fineStepDown = 0.0;
    /// On a floor, also a pass where two are so far apart that a tool with a corner radius leaves a
    /// ridge between them (wider apart than its flat and than the stepover).
    bool clearRidges = false;
    /// Rest machining (DL-0013): the XY regions where material remains between a level `z` and
    /// the level above it (`zAbove`, +infinity for the first level). When set, each level clears
    /// only around remaining material; levels without any are skipped.
    std::function<geom2d::Regions(double z, double zAbove)> restMaterial;
    /// Remaining material narrower than about twice this is ignored (raster slivers) [mm].
    double restOpening = 0.0;
    /// The places the tool may not go at each level (collision avoidance, DL-0034): each level
    /// is cleared around them, its entries, leads and links too.
    std::vector<KeepOut> keepOut;
    /// For floors with open sides, and for what stands over the foot of their walls (DL-0152): the
    /// stock seen from above, and the part.
    geom2d::Regions stockOutline;
    std::shared_ptr<const geom3d::Mesh> part;
};

/// Clears `pocket` (outer boundary plus islands as holes, in XY) from `topZ` down to `bottomZ`
/// with contour-parallel offset loops, innermost first.
toolpath::Toolpath pocket(const geom2d::Regions& pocket, double topZ, double bottomZ,
                          const PocketParams& params, const Context& ctx);

/// One floor of a pocket() with floors at different heights.
struct PocketFloor {
    /// A sloped face going up from the floor (a draft, a fillet at its foot), seen from above.
    struct Side {
        double top = 0.0; ///< Its highest point.
        geom2d::Regions plan;
    };
    geom2d::Regions area; ///< Outer boundary plus islands as holes, in XY.
    double z = 0.0;       ///< The height it is cut to (+ stock to leave).
    std::vector<Side> sides{};
    /// A face at the foot of the floor's walls that gets steeper on the way up (a radius, a
    /// chamfer), or the drafted wall over one.
    struct Foot {
        double top = 0.0; ///< Its highest point.
        geom3d::Mesh mesh;
        bool wall = false; ///< The drafted wall.
        /// A place on the floor it belongs to, which tells the pockets of one PocketFloor apart.
        std::optional<Vec2> floor{};
    };
    /// Its open sides (DL-0152), seen from above: the edges no wall rises from. The tool comes in
    /// and goes out there.
    std::vector<std::vector<Vec2>> open{};
    std::vector<Foot> feet{};
};

/// Clears each floor's area from `topZ` down to its own height (DL-0132), one connected pocket
/// after another. In a stepped pocket (floors that meet or lie one inside another) the whole
/// opening is cleared down to the highest floor, then what goes deeper from there; the `sides`
/// between two floors belong to the opening above them. Floors all at one height are cleared as
/// the pocket() above clears them. A pocket left uncut because the entry chosen has no room in it
/// gets a warning with its floor's height, which the pocket() above, whose heights can be
/// relative to a cylinder, does not give.
///
/// Through the `open` sides the tool cuts out to the edge of the stock, straight on from the walls,
/// and comes in from beside the stock. Over a face of the part there, level with the floor or lower
/// and as wide as the tool's radius, it goes only as far as it takes to cut the floor up to it.
/// Over the `feet` each level goes as near the wall as the tool's own shape lets it (DL-0152).
toolpath::Toolpath pocket(const std::vector<PocketFloor>& floors, double topZ,
                          const PocketParams& params, const Context& ctx);

/// What is open above the highest of `floors`: their areas and the `sides` between two of them,
/// as one area to clear to a single height.
geom2d::Regions pocketOpening(const std::vector<PocketFloor>& floors, double chordTolerance);

// -- Contour --------------------------------------------------------------------------------

enum class ContourSide { Outside, Inside };

// Values taken from the tool when an operation does not set them (the interface shows them as
// lengths for the chosen tool): shares of the tool radius r or diameter D.
inline constexpr double kHelixRadiusShare = 0.8;    ///< Helix entry radius, of r.
inline constexpr double kMinHelixRadiusShare = 0.3; ///< 3D roughing's smallest helix, of r.
/// 3D roughing's largest smallest path radius, of r (#332): above it a trace cannot spiral out of
/// the helix into a closed area.
inline constexpr double kMaxPathRadiusShare = 0.5;
inline constexpr double kContourLeadShare = 0.5; ///< Contour lead arc radius, of D.
/// In control: the default contour lead arc radius, of D. The tool follows its inside, so it has to
/// be larger than the tool's radius.
inline constexpr double kControlLeadShare = 0.55;
inline constexpr double kChamferLeadShare = 0.25; ///< Chamfer lead arc radius, of D.
inline constexpr double kThreadLeadShare = 0.5;   ///< External thread milling lead arc, of D.
inline constexpr double kPeckShare = 1.0;         ///< Peck depth, of D.
inline constexpr double kMinPeckShare = 0.25;     ///< Minimum peck depth (with a reduction), of D.
inline constexpr double kPlungePitchShare = 0.5;  ///< Plunge spacing along a row, of D.
inline constexpr double kVerticalLeadShare = 0.5; ///< Vertical lead arc radius, of D (DL-0094).

/// The leads of a 3D finishing operation's passes (DL-0094) [mm], each 0 = none; unset: from the
/// tool, kVerticalLeadShare D for the vertical arcs and kContourLeadShare D for the horizontal
/// ones. Each is fitted to the surface: shrunk where it would cut into it, left out (with a
/// warning) where it still would.
struct FinishLeads {
    /// Arc on to the start of a constant-Z loop from its air side, at its height (waterline and
    /// contour finishing only: a pass across the surface has no air side).
    std::optional<double> horizontalIn;
    std::optional<double> verticalIn;    ///< Arc sweeping down on to the pass or the arc above.
    std::optional<double> horizontalOut; ///< Arc turning off the end of a pass at its height.
    std::optional<double> verticalOut;   ///< Arc rising off it, before the retract.
};
/// Who keeps the tool its radius off the wall (DL-0137).
enum class CompensationMode {
    Computer,    ///< The program is the tool's centre, without G41/G42.
    Wear,        ///< The same, with G41/G42 on the tool's side: the offset page holds its wear.
    InverseWear, ///< The same, on the other side: wear entered with the opposite sign.
    Control,     ///< The program is the wall: the offset page holds the tool.
};

enum class TabShape {
    Square,  ///< Straight up at one end, across at the top, straight down at the other.
    Triangle ///< Ramps up and down, leaving a triangle of material (DL-0080).
};

/// Holding tabs: bridges left uncut along each closed outline, so the part stays attached to the
/// stock (DL-0080). The tool lifts over them on the levels below their top; every move over a tab
/// is at the cut feed, but the one straight down beside a square tab at the plunge feed. The values
/// are the operation's (contour2d's ParamDefs hold the defaults).
struct ContourTabs {
    bool enabled = false;
    int count = 0;        ///< Tabs per closed outline, when `spacing` is 0.
    double spacing = 0.0; ///< > 0: about one tab per this length of outline (at least one) [mm].
    /// Along the outline at its narrowest, where the tool's edge passes [mm]: the tool centre
    /// stays lifted over the width plus the tool diameter.
    double width = 0.0;
    double height = 0.0; ///< Above the contour's lowest level [mm].
    TabShape shape = TabShape::Square;
};

/// Where the tabs go along a closed loop of the tool path: the arc lengths (from its first
/// vertex) of their centres, for a tab whose lifted stretch is `halfSpan` either side. Evenly
/// spaced, each moved by up to 40% of the spacing off corners, short segments and the loop's
/// start (where the leads are) when it can be.
std::vector<double> tabCentres(const geom2d::Polyline& loop, const ContourTabs& tabs,
                               double halfSpan, double seamMargin);

struct ContourParams {
    ContourSide side = ContourSide::Outside;
    double stockToLeaveXY = 0.0;
    double stockToLeaveZ = 0.0;
    double stepDown = 0.0;     ///< 0 = single level.
    double bottomOffset = 0.0; ///< Extra depth below the floor (e.g. break-through).
    int passes = 1;            ///< Radial passes.
    double passSpacing = 0.5;  ///< Between radial passes [mm].
    /// Repeat the final pass once more at full depth (removes what tool deflection left).
    bool springPass = false;
    /// Start each loop at its point nearest to this (WCS XY) instead of the automatic one.
    std::optional<Vec2> start;
    /// Lead-in/out arc radius [mm], 0 = straight on; unset: kContourLeadShare D. In control:
    /// kControlLeadShare D; one no larger than the tool's radius is refused.
    std::optional<double> leadRadius;
    double leadLength = 0.0; ///< Straight approach before the lead arc [mm].
    /// Vertical arcs before the lead-in, down on to it from above, and after the lead-out, up
    /// off it (DL-0094) [mm], 0 = straight down or up; unset: kVerticalLeadShare D. None with
    /// G41/G42, which must start on a straight move in the plane.
    std::optional<double> verticalLeadIn;
    std::optional<double> verticalLeadOut;
    CutDirection direction = CutDirection::Climb;
    CompensationMode compensation = CompensationMode::Computer;
    ContourTabs tabs;
    /// Where collision detection keeps the tool out (DL-0034). A pass that runs into it is cut in
    /// the stretches around it, each entered and left by its own leads, the links at the retract
    /// height (#232); its holding tabs are not kept there. Chamfers set it, 2D contours do not.
    std::vector<KeepOut> keepOut;
    /// Warn of leads made smaller where the size set would gouge the part. Chamfers do not.
    bool warnSmallerLeads = true;
    /// Check vertical lead arcs all along, and In control's lead lines with the whole tool, which
    /// shortens or refuses them where they would cut the part (DL-0142), and without `start` begin
    /// each closed loop where its full leads fit (DL-0151). Chamfers do not.
    bool checkWholeLeads = true;
    /// Straight walls are cut exactly straight (geom2d::fitArcsKeepingLines, DL-0151). Chamfers
    /// keep the lines fitted within the tolerance.
    bool keepLines = true;
    /// The whole part (DL-0151): the lowest height the tip of the tool of contourPartCutter goes to
    /// at a position without cutting the part. The leads keep above it. Empty: they are checked
    /// against the outline alone.
    std::function<double(const Vec2&)> partTip = {};
    /// The height of the edges followed. Where the Bottom is under them on purpose, in a floor, the
    /// leads may cut that floor as the cut does.
    double geometryZ = -std::numeric_limits<double>::infinity();
    /// The walls of a picked floor that is open on some side (DL-0151), this contour's own among
    /// them: each pass is cut in the stretches where it keeps its distance from all of them, and
    /// off the rest of the part (`partTip`).
    std::vector<geom2d::Polyline> walls = {};
};

/// Profiles the boundary of `shape` (outside: around it; inside: within it, including islands).
/// With its top at or below its floor it cuts one level at the floor.
toolpath::Toolpath contour(const geom2d::Regions& shape, double topZ, double bottomZ,
                           const ContourParams& params, const Context& ctx);

/// What `contour` cuts along `shape`, to show it: each loop of the final pass (the tool centre at
/// `toolRadius` from the wall, with the stock to leave) as it runs, from where it starts when its
/// leads fit there.
std::vector<geom2d::Polyline> contourPreview(const geom2d::Regions& shape,
                                             const ContourParams& params, double toolRadius,
                                             double chordTolerance);

/// A contour that does not close (a line, or a run of edges), flattened onto XY (DL-0109).
struct OpenContour {
    geom2d::Polyline path; ///< Open.
    bool left = true;      ///< The tool runs on its left, looking along `path`; else on its right.
    /// Run it from its other end: the other way from the one the cut direction gives. Kept from
    /// files that set it; nothing sets it now.
    bool reverse = false;
    /// How far it runs on past the end it starts from and the end it stops at, along its tangent
    /// there [mm].
    double extendStart = 0.0;
    double extendEnd = 0.0;
};

/// Whether the tool runs along `open.path` from its first point (else from its last): climb
/// milling has the material on the right of travel.
bool runsForward(const OpenContour& open, CutDirection direction);

/// `open.path` (same orientation) run on past its ends by its extensions: extendStart where the
/// tool starts (runsForward), extendEnd where it stops.
geom2d::Polyline extendedPath(const OpenContour& open, CutDirection direction);

/// Open contours cut as one (#151), and which of the given ones it is made of, in cutting order.
struct JoinedOpenContour {
    OpenContour contour;
    std::vector<std::size_t> members;
};

/// The open contours `open` (at heights `z`, as many) as they are cut: those in line joined into
/// one where an extension reaches across the gap between them (#151). In line: at the same height
/// (within `tolerance`), the tool on the same side and running the same way, the end of one and
/// the start of the next pointing the same way, the gap along that line; how far they are off it
/// within `tolerance`. Reaching: the extension past the end of the first and before the start of
/// the next are together at least the gap. The joined contour runs along the first, straight across
/// the gap at the cut feed and along the next (A, B, C: all three), with the first's extension at
/// its start and the last's at its end. The others stay as they are. In the order of each one's
/// member given first.
std::vector<JoinedOpenContour> joinInLine(const std::vector<OpenContour>& open,
                                          const std::vector<double>& z, CutDirection direction,
                                          double tolerance);

/// Profiles beside an open contour on its side, from `topZ` down to `bottomZ`: each pass runs from
/// one end to the other, on at its start and off at its end by the leads, from and back to the
/// clearance height, past its ends by its extensions. Stock to leave, passes, levels, leads,
/// direction and compensation are as `contour`'s (`side` is the open contour's own); holding tabs
/// hold closed outlines only and are left out (with a warning while on). With its top at or below
/// its floor it cuts one level at the floor.
toolpath::Toolpath openContour(const OpenContour& open, double topZ, double bottomZ,
                               const ContourParams& params, const Context& ctx);

/// What `openContour` cuts, to show it: its final pass (as contourPreview) as it runs.
std::vector<geom2d::Polyline> openContourPreview(const OpenContour& open,
                                                 const ContourParams& params, double toolRadius,
                                                 double chordTolerance);

// -- Drilling -------------------------------------------------------------------------------

/// A hole to make, down to where the operation's Bottom height puts it.
struct HoleTarget {
    Vec2 position = Vec2::Zero();
    double topZ = 0.0;
    double depth = 0.0;    ///< How deep the operation goes below topZ (the Bottom height).
    bool through = false;  ///< Breakthrough applies: a through hole, to its bottom.
    double diameter = 0.0; ///< Hole diameter (0 = unknown); used by boring and thread milling.
    /// How far the round faces on the hole's axis go up above topZ (kIncludeHoleSegmentsKey) [mm]:
    /// the cut below topZ is the same, but the tool comes to the hole from above them.
    double segments = 0.0;

    /// The hole's top with its segments: what its R plane is measured from.
    double top() const { return topZ + segments; }
};

/// The parameter of every hole operation that counts the round faces on a hole's axis above it as
/// part of it (HoleTarget::segments, DL-0135).
inline constexpr const char* kIncludeHoleSegmentsKey = "include_hole_segments";

enum class DepthMode { Tip, FullDiameter };

struct DrillParams {
    toolpath::CycleType cycle = toolpath::CycleType::Drill;
    std::optional<double> peckDepth; ///< [mm]; unset: kPeckShare D.
    double peckReduction = 0.0;      ///< [mm] each peck shallower than the last
    std::optional<double> minPeck;   ///< [mm] with a reduction; unset: kMinPeckShare D.
    double cumulativeDepth = 0.0;    ///< [mm] chip break: full retract after (0 never)
    /// [mm] chip break: back off after each peck (drillParams reads the operation's).
    double chipBreakRetract = toolpath::kControlChipBreakRetract;
    double dwell = 0.0;            ///< [s]
    double shift = 0.0;            ///< [mm] fine boring: off the wall before the tool comes out
    double shiftAngle = 0.0;       ///< [rad] its direction in the program's X and Y
    double orient = 0.0;           ///< [rad] fine boring: the spindle's orientation angle
    double retractClearance = 2.0; ///< R plane above each hole top [mm].
    /// An absolute R plane (the operation's feed height) instead; never below a hole's top.
    std::optional<double> rPlaneZ;
    DepthMode depthMode = DepthMode::Tip;
    double breakthrough = 0.0; ///< Extra depth for through holes [mm].
};

toolpath::Toolpath drill(const std::vector<HoleTarget>& holes, const DrillParams& params,
                         const Context& ctx);

// -- Chamfer --------------------------------------------------------------------------------

struct ChamferParams {
    ContourSide side = ContourSide::Outside;
    double width = 0.5;               ///< Horizontal chamfer width [mm]; the angle is the tool's.
    double tipOffset = 0.5;           ///< Tool tip below the chamfer's lower edge [mm].
    std::optional<double> leadRadius; ///< [mm], 0 = straight on; unset: kChamferLeadShare D.
    /// As ContourParams' [mm], 0 = straight down or up; unset: kVerticalLeadShare D.
    std::optional<double> verticalLeadIn;
    std::optional<double> verticalLeadOut;
    CutDirection direction = CutDirection::Climb;
    /// Where collision detection keeps the tool out: as ContourParams' (#232).
    std::vector<KeepOut> keepOut;
};

/// Where a pointed tool must run to cut a chamfer of `width` (see DL-0014).
struct ChamferGeometry {
    double halfAngle = 0.0;    ///< Half the tool's point angle [rad] = chamfer angle from vertical.
    double depth = 0.0;        ///< Vertical size of the chamfer [mm].
    double centreOffset = 0.0; ///< Tool axis distance from the edge [mm].
    double tipBelowEdge = 0.0; ///< Tool tip depth below the edge [mm].
};
ChamferGeometry chamferGeometry(const tooling::Tool& tool, double width, double tipOffset);

/// Chamfers the boundary of `shape` (outside or inside edges) lying at height `edgeZ`.
toolpath::Toolpath chamfer(const geom2d::Regions& shape, double edgeZ, const ChamferParams& params,
                           const Context& ctx);
/// Chamfers an open contour's edge lying at height `edgeZ`, on its side (DL-0109): as `chamfer`,
/// from one end to the other (`params.side` does not apply).
toolpath::Toolpath chamferOpen(const OpenContour& open, double edgeZ, const ChamferParams& params,
                               const Context& ctx);

// -- Trace ----------------------------------------------------------------------------------

/// Where the tool centre runs from a traced line, looking along the way the tool travels.
enum class TraceSide { On, Left, Right };

/// A chain of edges to trace, flattened onto XY: open, or closed (it ends where it starts).
struct TraceChain {
    geom2d::Polyline path;
    double z = 0.0; ///< Its height: the depth is measured from here (unless on a surface).
};

struct TraceParams {
    double depth = 0.0;    ///< Below the chain (or the surface) [mm]; 0 = on it.
    double stepDown = 0.0; ///< Per level [mm]; 0 = the full depth at once.
    TraceSide side = TraceSide::On;
    double offset = 0.0;      ///< Left/Right: gap between the tool's side and the line [mm].
    int passes = 1;           ///< Left/Right: side-by-side passes, the farthest first.
    double passSpacing = 0.5; ///< Between the passes [mm].
    EntryKind entry = EntryKind::Plunge;  ///< Plunge or Ramp (Helix is refused).
    double rampAngle = 2.0 * kPi / 180.0; ///< [rad], for Ramp.
    bool reverse = false;                 ///< Run each chain from its other end.
    /// An open chain starts from its end nearer this, a closed one at its point nearest it;
    /// unset: an open chain from its end with the lower X (then Y), a closed one at
    /// preferredStart. Closed chains run counter-clockwise before `reverse`.
    std::optional<Vec2> start;
    /// Spacing of the surface samples along the path [mm] when following a surface.
    double sampleStep = 0.5;
};

/// The tool tip's height on the surface for a tool centre at a point (drop-cutter).
using TraceSurface = std::function<double(const Vec2&)>;

/// The tool centre along each chain, offset to a side if asked, level by level down to the
/// depth below the chain's height or, with `surface`, below the surface under the tool
/// (DL-0088). Plunges and ramps are fed at the plunge and ramp feeds.
toolpath::Toolpath trace(const std::vector<TraceChain>& chains, const TraceParams& params,
                         const Context& ctx, const TraceSurface& surface = {});

/// The tool-centre paths a trace runs along `chain` for one pass at `distance` from it (signed:
/// positive to the left of its direction, 0 on it), in the chain's direction: one path on it,
/// several or none when the offset splits or the tool does not fit. Open chains are offset
/// segment by segment, joined round at outside corners, and trimmed where they come nearer the
/// chain than `distance`. With `keepLines` straight edges give exactly straight paths
/// (geom2d::fitArcsKeepingLines), as 2D contours run.
std::vector<geom2d::Polyline> traceOffset(const geom2d::Polyline& chain, double distance,
                                          double tolerance, bool keepLines = false);

// -- Tapping, thread milling, boring ----------------------------------------------------------

struct TapParams {
    bool peck = false;               ///< Peck tapping (G84 with a peck depth), else rigid tapping.
    std::optional<double> peckDepth; ///< Peck tapping [mm]; unset: kPeckShare D.
    double retractClearance = 2.0;
    std::optional<double> rPlaneZ; ///< See DrillParams.
    double breakthrough = 0.0;     ///< Extra depth for through holes [mm].
};

/// Rigid or peck tapping (G84, G74 for a left-hand tap) with a tap; feed = pitch × spindle
/// speed. Each hole to its depth (HoleTarget).
toolpath::Toolpath tap(const std::vector<HoleTarget>& holes, const TapParams& params,
                       const Context& ctx);

struct ThreadMillParams {
    /// Internal: in holes. External: around bosses and studs (HoleTarget is then the boss: its
    /// top, its length below it and its diameter).
    bool external = false;
    double pitch = 0.0; ///< 0 = a multi-form thread mill's pitch; a single-point one needs it.
    /// 0 = internal: hole diameter + 1.0825 × pitch (ISO tap drill size); external: the boss's.
    double majorDiameter = 0.0;
    /// Radial depth of the thread form; 0 = 0.6134 × pitch external, 0.5413 × pitch internal.
    double threadDepth = 0.0;
    bool rightHand = true;
    CutDirection direction = CutDirection::Climb;
    int radialPasses = 1;    ///< Equal radial steps to the full thread depth.
    bool springPass = false; ///< The last pass again, at full depth.
    bool multiForm = false;  ///< One turn with a multi-form tool, or one per pitch (single point).
    /// External: the tangent arc onto the helix, from outside [mm]; unset: kThreadLeadShare D.
    std::optional<double> leadRadius;
    double retractClearance = 2.0;
    std::optional<double> rPlaneZ; ///< See DrillParams.
};

/// Where a thread mill's centre runs (DL-0081).
struct ThreadMillGeometry {
    double major = 0.0;       ///< Major diameter [mm].
    double threadDepth = 0.0; ///< Radial depth of the form [mm].
    /// Helix radius of each radial pass, the last one at full depth: internal major / 2 − r,
    /// external major / 2 − thread depth + r.
    std::vector<double> passRadii;
    bool counterClockwise = true; ///< Seen from the tool's side, as the tool goes around.
    bool upward = true;           ///< The helix climbs towards the tool (out of the hole).
};
/// The geometry for a hole or boss of diameter `diameter` (0 = unknown) and a tool of radius
/// `toolRadius`; throws when the thread cannot be found (no major diameter for an unknown size).
ThreadMillGeometry threadMillGeometry(const ThreadMillParams& params, double pitch, double diameter,
                                      double toolRadius);

/// The pitch a thread mill cuts: the operation's, or a multi-form tool's own when it is 0. Throws
/// what threadMill refuses (a single-point tool without a pitch in its range, no pitch at all).
double threadMillPitch(const ThreadMillParams& params, const tooling::Tool& tool);

/// Threads by helical interpolation. Internal: leads from the hole's axis on a semicircle.
/// External: from outside the major diameter on a tangent arc of `leadRadius`. The hand and
/// the cut direction set which way the helix turns and whether it climbs or descends.
toolpath::Toolpath threadMill(const std::vector<HoleTarget>& holes, const ThreadMillParams& params,
                              const Context& ctx);

struct BoreParams {
    double helixPitch = 1.0;   ///< Depth per revolution for helical boring [mm].
    double stockToLeave = 0.0; ///< Radial [mm].
    double retractClearance = 2.0;
    std::optional<double> rPlaneZ; ///< See DrillParams.
    double breakthrough = 0.0;     ///< Extra depth for through holes [mm].
    CutDirection direction = CutDirection::Climb;
};

/// Reamers and boring bars: boring cycle (G85). Other milling tools: helical interpolation
/// down the hole wall and a full circle at the bottom.
toolpath::Toolpath bore(const std::vector<HoleTarget>& holes, const BoreParams& params,
                        const Context& ctx);

// -- Plunge roughing ---------------------------------------------------------------------------

struct PlungeParams {
    double stepoverRatio = 0.5;  ///< Row spacing as a fraction of the tool diameter.
    std::optional<double> pitch; ///< Plunge spacing along a row [mm]; unset: kPlungePitchShare D.
    bool stagger = true;         ///< Alternate rows shifted by half a pitch.
    bool wall = true;            ///< Plunges along the area's boundary, last.
    double stockToLeaveXY = 0.0;
    double stockToLeaveZ = 0.0;
};

/// Roughs `area` from `topZ` down to `bottomZ` by plunges along the tool axis at overlapping
/// positions (DL-0027). Between plunges the tool hops to the feed clearance above `topZ`.
toolpath::Toolpath plungeRough(const geom2d::Regions& area, double topZ, double bottomZ,
                               const PlungeParams& params, const Context& ctx);

// -- Parameter objects ------------------------------------------------------------------------

/// The step down and stepover of every strategy are the cutting preset's axial depth (ap) and
/// radial depth (ae), which an operation may change for itself (document::PresetOverrides);
/// an error names the preset when it has none.
double presetStepDown(const tooling::CuttingPreset* preset);
/// The step down of a strategy with kMultipleStepDownsKey: presetStepDown when it is on and
/// applies, else 0 (one level).
double stepDownOf(const StrategyInfo& info, const Json& values,
                  const tooling::CuttingPreset* preset);
double presetStepover(const tooling::CuttingPreset* preset);
/// ae as a fraction of the tool's diameter, at most 1.
double presetStepoverRatio(const tooling::CuttingPreset* preset, const tooling::Tool& tool);

/// 3D roughing's Load limit (#440): the width r (1 - cos a) of a straight cut whose engagement
/// angle is `angle` [rad] on the tool, and back. The width is what is stored; the angle is shown
/// with it.
double loadLimitOf(double angle, const tooling::Tool& tool);
double engagementOf(double loadLimit, const tooling::Tool& tool);
/// The Load limit an operation of 3D roughing cuts at: its own, or the angle's width when only
/// that is set, or the (effective) preset's radial depth, at most the tool's diameter. 0 when
/// none of these is set.
double effectiveLoadLimit(const Json& values, const tooling::Tool& tool,
                          const tooling::CuttingPreset* preset);

/// Converts an operation's parameter object to typed parameters (defaults for missing keys, the
/// step down and stepover from the preset, and its ramp angle where unset).
FacingParams facingParams(const Json& values, const tooling::Tool& tool,
                          const tooling::CuttingPreset* preset);
PocketParams pocketParams(const Json& values, const tooling::Tool& tool,
                          const tooling::CuttingPreset* preset);
ContourParams contourParams(const Json& values, const tooling::Tool& tool,
                            const tooling::CuttingPreset* preset);
PlungeParams plungeParams(const Json& values, const tooling::Tool& tool,
                          const tooling::CuttingPreset* preset);
DrillParams drillParams(const Json& values);
ChamferParams chamferParams(const Json& values);
/// A 3D finishing operation's leads (lead_in_radius where `horizontalIn`, vertical_lead_in,
/// lead_out_radius, vertical_lead_out): the ones set; the others stay unset (from the tool).
FinishLeads finishLeads(const ParamReader& reader, bool horizontalIn);
/// The step down (stepDownOf) only applies with a depth to step down.
TraceParams traceParams(const Json& values, const tooling::CuttingPreset* preset);
/// Whether a trace keeps its depth below the part's surface (its "follow_surface").
bool traceFollowsSurface(const Json& values);
TapParams tapParams(const Json& values);
ThreadMillParams threadMillParams(const Json& values);
BoreParams boreParams(const Json& values);

} // namespace ocam::strategies
