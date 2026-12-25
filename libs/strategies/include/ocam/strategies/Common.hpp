// SPDX-FileCopyrightText: OxCAM contributors
// SPDX-License-Identifier: GPL-3.0-or-later
//
// Inputs shared by all toolpath strategies. Strategies are pure functions of neutral geometry
// (regions, heights, hole positions) in WCS coordinates; they never see B-rep or the document.

#pragma once

#include <ocam/foundation/Cancel.hpp>
#include <ocam/foundation/Error.hpp>
#include <ocam/foundation/Json.hpp>
#include <ocam/foundation/Progress.hpp>
#include <ocam/geom2d/Region.hpp>
#include <ocam/tooling/Tool.hpp>
#include <ocam/toolpath/Toolpath.hpp>

#include <functional>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace ocam::strategies {

/// Feed rates [mm/s] and spindle speed [rev/s] for one operation. Nothing is assumed: they
/// are zero until set.
struct Feeds {
    double cut = 0.0;
    double plunge = 0.0;
    double ramp = 0.0;
    double lead = 0.0;
    double link = 0.0;       ///< 3D roughing's links at depth that cut nothing (#331).
    double partOffEnd = 0.0; ///< The end of a part-off.
    double pull = 0.0;       ///< A bar pull, the chuck open (DL-0091).
    double spindle = 0.0;
    tooling::CoolantSet coolant = tooling::Coolant::Flood;
};

/// Thrown by 3D roughing (zLevelRough) as soon as it has linked at depth at a link feed of 0,
/// before it computes the rest of the toolpath (#412): such a toolpath is refused (#331).
/// Generating says which preset to set it in.
class ZeroLinkFeed : public Error {
public:
    ZeroLinkFeed()
        : Error(ErrorCode::InvalidArgument,
                "the toolpath links from one cut to the next at depth but the link feed is 0") {}
};

/// The feeds of a cutting preset for the given tool, exactly as the preset gives them: the
/// spindle speed from vc, the feed rate fz z n for cuts, the lead, ramp and plunge feeds as set
/// (for taps the plunge is the pitch times the spindle speed). A value the preset leaves at
/// zero stays zero; without a preset everything is zero.
Feeds feedsFor(const tooling::Tool& tool, const tooling::CuttingPreset* preset);

/// The feed of a tap [mm/s] at `spindle` [rev/s]: its thread pitch times the spindle speed, the
/// feed of a synchronized (rigid) tap. Zero when either is zero or missing: nothing replaces
/// them. Generation and the tapping cycles' F use this, and the editors show it.
double tappingFeed(const tooling::Tool& tool, double spindle);

/// Absolute WCS heights [mm].
struct Heights {
    double clearance = 15.0;    ///< Rapid level between regions and operations.
    double retract = 5.0;       ///< Rapid level within an operation.
    double feedClearance = 1.0; ///< Distance above uncut material where feed moves start.
    /// The operation's Entry gap (kEntryClearanceKey, #263): how far above the material a
    /// level's entry (its ramp, helix or plunge) and the hops between entries start. Not set:
    /// feedClearance. Links just off a cut floor and the retract floor keep feedClearance.
    std::optional<double> entryClearance;

    /// Where a level's entry starts above the material it comes down into.
    double entry() const { return entryClearance.value_or(feedClearance); }
};

struct Context {
    const tooling::Tool& tool;
    Feeds feeds;
    Heights heights;
    double chordTolerance = 0.002; ///< Geometry discretization / arc fitting tolerance [mm].
    CancelToken& cancel;
    ProgressSink& progress;
    /// The machine's rapid traverse [mm/s], where the setup has a machine that says it; 0: not
    /// known. Only for weighing one way of getting somewhere against another on time (a lift
    /// against a way at depth): no feed or speed in a toolpath comes from it (ADR-0004).
    double rapidRate = 0.0;
    /// The project's display unit, for the lengths that warnings give.
    LengthUnit unit = LengthUnit::Millimeter;
};

/// Places the tool may not go (collision avoidance, DL-0034): at a tool tip height z, the
/// tool-centre regions where the tool, its shank or its holder would come nearer an obstacle
/// than its clearance. They only grow downward (what is forbidden at z is at every lower z).
/// The level-based strategies (3D roughing, pockets, flat area finishing) plan each level's
/// passes, entries, leads and links around them, and leave the material that only the
/// forbidden places reach.
struct KeepOut {
    std::function<geom2d::Regions(double z)> at;
};

/// Starts a toolpath with the tool, spindle and coolant filled in and the tool at clearance
/// height above `startXY`.
toolpath::Toolpath beginToolpath(const Context& ctx, std::string_view strategy,
                                 const Vec2& startXY);

/// Evenly spaced depth levels from just below `top` down to `bottom` (inclusive), with at most
/// `stepDown` between levels. stepDown <= 0 gives a single level at `bottom`.
std::vector<double> depthLevels(double top, double bottom, double stepDown);

// -- Parameters ------------------------------------------------------------------------------

enum class ParamKind {
    Length, ///< mm
    Angle,  ///< degrees in the parameter object, radians in code
    Integer,
    Boolean,
    Choice,       ///< one of `choices`
    Time,         ///< seconds
    SurfaceSpeed, ///< m/min in the parameter object, mm/s in code
    Feed,         ///< mm/min in the parameter object, mm/s in code (no tool holds it, ADR-0007)
    Area,         ///< mm²
};

/// When a parameter matters: always, or only for some values of another parameter of the same
/// strategy (a ramp angle only with a ramp or helix entry, the rest resolution only with rest
/// machining on). The interface shows a parameter only when it matters.
struct ParamCondition {
    std::string key;                 ///< The parameter it depends on; empty: always.
    std::vector<std::string> values; ///< A choice's values, or "on"/"off" for a flag, that show it.
    double above = -1e300;           ///< For a number: shown when that parameter is above this.
};

/// Where an operation's editor shows a parameter: with the strategy's own settings, with the
/// tool, speeds and feeds (a hole cycle, its peck depth and dwell), with the heights (how far
/// past a hole's bottom the tool goes), or with the geometry (the machining boundary).
enum class ParamPlace { Settings, Cutting, Heights, Geometry };

class ParamReader;

struct ParamDef {
    std::string key;
    std::string label;
    ParamKind kind = ParamKind::Length;
    double defaultValue = 0.0;
    double min = 0.0;
    double max = 1e6;
    std::vector<std::pair<std::string, std::string>> choices; ///< (value, label)
    std::string defaultChoice;
    std::string help;
    ParamCondition onlyWhen;
    /// The value while the operation does not set it, from its tool (a helix radius from the
    /// tool radius, say); empty = `defaultValue`. The interface shows it as the value.
    std::function<double(const tooling::Tool&)> toolDefault;
    /// The largest value with the operation's tool (the smallest path radius, at most half the
    /// tool radius); empty = `max` only. ParamReader refuses a larger one, naming both.
    std::function<double(const tooling::Tool&)> toolMax;
    /// Where the interface shows it (ParamPlace).
    ParamPlace place = ParamPlace::Settings;
    /// The default where it follows the operation's other parameters (a choice's value or a
    /// number); empty = `defaultChoice` or `defaultValue`. Read it with StrategyInfo::withDefaults.
    std::function<Json(const ParamReader&)> defaultFrom = {};
    /// `toolDefault` where the operation's other parameters change it; empty = toolDefault.
    std::function<double(const tooling::Tool&, const Json& parameters)> toolDefaultWith;

    /// The value from the tool while not set, with the operation's `parameters`. Needs toolDefault.
    double valueFromTool(const tooling::Tool& tool, const Json& parameters) const {
        return toolDefaultWith ? toolDefaultWith(tool, parameters) : toolDefault(tool);
    }
};

/// What an operation's selected geometry is for (the interface offers a geometry selection only
/// when the strategy reads one).
enum class GeometryUse {
    None,         ///< Not used.
    Faces,        ///< Faces to machine (a pocket floor, a top face).
    FacesOrEdges, ///< Faces or closed loops of edges (contours).
    Edges,        ///< Closed loops of edges across the tool axis (chamfers).
    Chains,       ///< Edges chained open or closed, at any slope (traces).
    AnyEdges,     ///< Edges of any shape, one by one (3D edge breaking).
    Holes,        ///< Faces of holes (drilling, tapping, boring).
    /// Faces whose outline contains the tool (3D roughing and finishing), while the machining
    /// boundary is the selected faces (kBoundaryKey); none = everywhere.
    Containment,
    /// Closed chains of edges, or faces by their outer outline: a machining boundary of selected
    /// contours (geometryUseOf).
    Contours,
    Walls, ///< Ruled walls to cut with the side of the tool, and a floor (swarf).
};

struct StrategyInfo {
    std::string id;    ///< e.g. "pocket2d"
    std::string label; ///< e.g. "2D pocket"
    std::vector<ParamDef> params;
    GeometryUse geometry = GeometryUse::None;
    std::string description; ///< What the strategy is for, in a sentence or two.
    /// It offers rest machining (kRestMachiningKey and its group, the same on every strategy):
    /// with it on, its toolpath depends on the in-process stock before it (usesStockBefore).
    bool restMachining = false;

    const ParamDef* find(std::string_view key) const;
    /// Whether a parameter matters for these values (defaults where unset): its condition holds.
    bool applies(const ParamDef& def, const Json& values) const;
    /// `def` with the default it has with these values (ParamDef::defaultFrom).
    ParamDef withDefaults(const ParamDef& def, const Json& values) const;
};

/// The 2D operations (facing, 2D pocket, contour and trace) cut their depth at once unless this
/// flag is on; then in levels a step down apart (stepDownOf, presetStepDown).
inline constexpr std::string_view kMultipleStepDownsKey = "multiple_step_downs";

/// The Entry gap (#263), on the Heights tab of every operation that ramps, helixes or
/// plunges into the material level by level: how far above the material each entry starts
/// (Heights::entryClearance). Document generation reads it and lowers it to the retract height.
inline constexpr std::string_view kEntryClearanceKey = "entry_clearance";

/// Rest machining (DL-0013): cut only what the setup's earlier operations left, found on the
/// simulated in-process stock at `rest_resolution`, ignoring rest thinner than
/// `rest_min_thickness`.
inline constexpr std::string_view kRestMachiningKey = "rest_machining";
inline constexpr std::string_view kRestResolutionKey = "rest_resolution";
inline constexpr std::string_view kRestMinThicknessKey = "rest_min_thickness";

/// The machining boundary of the 3D roughing and finishing operations (DL-0103): what it is
/// ("none", "faces", "contours", "sketch", "silhouette", "box", "stock_box"), its containment:
/// where the tool stands to it ("inside", "center", "outside"; an empty value while the
/// operation must choose one, see document::kNoContainment), and how far it is offset. The
/// tool is always kept inside it (#373).
inline constexpr std::string_view kBoundaryKey = "boundary";
inline constexpr std::string_view kBoundaryToolKey = "boundary_tool";
inline constexpr std::string_view kBoundaryOffsetKey = "boundary_offset";
/// Use contact point (DL-0129): the boundary holds where the tool touches the part, not the
/// tool; the containment then does not apply.
inline constexpr std::string_view kBoundaryContactKey = "boundary_contact";

/// How a milling operation deals with collisions of the tool assembly with the fixtures and
/// workholding, and of its shank and holder with the part (DL-0114): "disabled", "avoid"
/// (avoid or trim, flag where it cannot) or "fail". The holder clearance is the closest the
/// shank and holder may come to the part. Check shank: the neck, and a shank no wider than the
/// cutting part, must not rub the part either (kShankTouch).
inline constexpr std::string_view kCollisionKey = "collision_detection";
inline constexpr std::string_view kHolderClearanceKey = "holder_clearance";
inline constexpr std::string_view kCheckShankKey = "check_shank";

enum class CollisionMode { Disabled, Avoid, Fail };

/// An operation's collision detection, read through ParamReader: its ParamDef's default
/// (Avoid) where the operation does not set it; Avoid for strategies without it (turning).
CollisionMode collisionMode(std::string_view strategy, const Json& parameters);

const std::vector<StrategyInfo>& strategies();
const StrategyInfo* findStrategy(std::string_view id);

/// Whether an operation of this strategy with these parameter values works on the in-process
/// stock its setup's earlier operations leave: it offers rest machining and has it on. (On a
/// lathe every operation does as well: document::dependsOnStockBefore.) Invalid values: false.
bool usesStockBefore(const StrategyInfo& info, const Json& values);

/// Whether an operation with these parameter values reads its selected geometry: the strategy
/// selects some, and a boundary strategy only while its boundary is selected faces or contours.
bool selectsGeometry(const StrategyInfo& info, const Json& values);
/// What an operation with these parameter values selects: the strategy's own use, but Contours
/// for a boundary strategy while its boundary is selected contours.
GeometryUse geometryUseOf(const StrategyInfo& info, const Json& values);

/// Reads typed parameter values from an operation's parameter object, applying defaults and
/// range checks. Throws Error(InvalidArgument) naming the offending key.
class ParamReader {
public:
    ParamReader(const StrategyInfo& info, const Json& values);

    double number(std::string_view key) const; ///< Lengths in mm, angles in radians.
    /// `number`, refused above the parameter's largest value with this tool (ParamDef::toolMax).
    double number(std::string_view key, const tooling::Tool& tool) const;
    int integer(std::string_view key) const;
    bool flag(std::string_view key) const;
    std::string choice(std::string_view key) const;
    /// True when the key is present in the parameter object (not just defaulted).
    bool isSet(std::string_view key) const;
    const StrategyInfo& info() const noexcept { return info_; }

private:
    const ParamDef& def(std::string_view key) const;
    const StrategyInfo& info_;
    const Json& values_;
};

/// The value a parameter takes from the operation's cutting preset while the operation does not
/// set it (the preset's ramp angle), in ParamReader's units; none when the preset gives none.
std::optional<double> presetValue(std::string_view key, const tooling::CuttingPreset* preset);

/// What generation reads for a number parameter the preset can give: the operation's value, else
/// the preset's (presetValue), else the ParamDef default.
double numberOrPreset(const ParamReader& r, std::string_view key,
                      const tooling::CuttingPreset* preset);

} // namespace ocam::strategies
