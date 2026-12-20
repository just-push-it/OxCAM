// SPDX-FileCopyrightText: OxCAM contributors
// SPDX-License-Identifier: GPL-3.0-or-later
//
// Cutting tools, holders and cutting-data presets. All values use internal units: mm, rad,
// seconds (so surface speed is mm/s and feed rates are mm/s). File formats convert at the
// boundary; see LibraryIo.hpp.

#pragma once

#include <ocam/foundation/Math.hpp>
#include <ocam/foundation/Units.hpp>
#include <ocam/foundation/Uuid.hpp>
#include <ocam/geom2d/Polyline.hpp>

#include <cmath>
#include <initializer_list>
#include <map>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace ocam::tooling {

enum class ToolType {
    // Milling and drilling (rotating tools)
    FlatEndMill,
    BallEndMill,
    BullNoseEndMill,
    /// A face mill or shoulder mill: a flat bottom and an edge that stands square or leans
    /// outwards going up (DL-0111).
    FaceMill,
    Chamfer,
    Engraver,
    Drill,
    SpotDrill,
    CenterDrill,
    Reamer,
    BoringBar,
    Tap,
    ThreadMill,
    SlotCutter,
    /// A dovetail cutter: widest at its bottom, its edge leaning inwards going up (DL-0111).
    Dovetail,
    Lollipop,
    Form,
    /// A spindle probe: a touch-trigger probe in the spindle, which measures and does not cut.
    Probe,
    // Turning (stationary tools)
    TurningInsert,
    GroovingInsert,
    ThreadingInsert,
    PartingInsert,
    // Bar work (DL-0091): no cutting
    BarPuller,
};

/// Stable identifier used in files, e.g. "flat_end_mill".
std::string_view toString(ToolType type) noexcept;
std::optional<ToolType> parseToolType(std::string_view text) noexcept;
/// Human-readable name, e.g. "Flat end mill".
std::string_view displayName(ToolType type) noexcept;
bool isTurningTool(ToolType type) noexcept;
/// Whether a tool of this type is live or static as the user chooses (`Tool::live`): a hole
/// tool (a drill, spot or centre drill, reamer, boring bar or tap), which on a lathe can cut
/// turning itself or standing still on the spindle's axis. Other tools are one or the other
/// (isLive).
bool liveIsChosen(ToolType type) noexcept;
const std::vector<ToolType>& allToolTypes();

/// Groups of tool types, for filtering tool lists: milling cutters, hole-making tools (drills,
/// reamers, taps, boring bars), turning inserts and probes.
enum class ToolFamily { Milling, HoleMaking, Turning, Probing };
ToolFamily toolFamily(ToolType type) noexcept;
/// The types of `family`, in allToolTypes() order.
std::vector<ToolType> toolTypesOf(ToolFamily family);

/// What a holder holds: rotating tools in the milling spindle (collet, shrink-fit, end mill and
/// drill chucks, tapping holders), or turning tools on the lathe.
enum class HolderKind { Milling, Turning };
/// Stable identifier used in files: "milling" or "turning".
std::string_view toString(HolderKind kind) noexcept;
std::optional<HolderKind> parseHolderKind(std::string_view text) noexcept;
/// The kind of holder a tool of `type` sits in.
HolderKind holderKindFor(ToolType type) noexcept;

/// A basic coolant (DL-0116). Names in files: "off", "flood", "mist", "air" (air blast),
/// "through_tool" (coolant through the spindle), "air_through_spindle", "mql" (minimum quantity
/// lubrication), "vacuum" (chip or dust extraction).
enum class Coolant { Off, Flood, Mist, Air, ThroughTool, AirThroughSpindle, Mql, Vacuum };
std::string_view toString(Coolant c) noexcept;
std::optional<Coolant> parseCoolant(std::string_view text) noexcept;
/// "Off", "Flood", "Mist", "Air blast", "Through spindle", "Air through spindle", "MQL",
/// "Vacuum".
std::string_view displayName(Coolant c) noexcept;
/// The basic coolants but Off, in the fixed order posts turn them on (DL-0116).
const std::vector<Coolant>& basicCoolants();

/// A coolant setting: a set of basic coolants, none for off (DL-0116). One basic coolant
/// converts to it.
class CoolantSet {
public:
    constexpr CoolantSet() noexcept = default;
    // NOLINTNEXTLINE(google-explicit-constructor): a basic coolant is a set of one
    constexpr CoolantSet(Coolant c) noexcept : bits_(bit(c)) {}
    CoolantSet(std::initializer_list<Coolant> coolants) noexcept {
        for (const Coolant c : coolants) {
            insert(c);
        }
    }

    bool off() const noexcept { return bits_ == 0; }
    bool contains(Coolant c) const noexcept { return c != Coolant::Off && (bits_ & bit(c)) != 0; }
    void insert(Coolant c) noexcept { bits_ |= bit(c); }
    void erase(Coolant c) noexcept { bits_ &= static_cast<unsigned>(~bit(c)); }
    /// How many basic coolants it has.
    int size() const noexcept;
    /// Whether every coolant of `other` is one of these.
    bool includes(CoolantSet other) const noexcept { return (other.bits_ & ~bits_) == 0; }
    /// Its coolants in basicCoolants() order (none when off).
    std::vector<Coolant> members() const;
    bool operator==(const CoolantSet&) const = default;

private:
    static constexpr unsigned bit(Coolant c) noexcept {
        return c == Coolant::Off ? 0U : 1U << static_cast<unsigned>(c);
    }
    unsigned bits_ = 0;
};

/// "off", one name ("flood"), or the names in basicCoolants() order joined with "+"
/// ("flood+through_tool").
std::string toString(CoolantSet c);
/// toString()'s form ("+" between names, spaces around them ignored); nullopt for an unknown
/// name. "off" alone is off; "off" with other names is refused.
std::optional<CoolantSet> parseCoolantSet(std::string_view text);
/// "Off", "Flood", "Flood + Through spindle".
std::string displayName(CoolantSet c);

/// Cutting data for one tool in one workpiece material.
struct CuttingPreset {
    Uuid id = Uuid::generate();
    std::string name;
    std::string materialGroup; ///< e.g. ISO 513 group "P", "M", "K", "N", "S", "H".
    double surfaceSpeed = 0.0; ///< vc [mm/s]
    double feedPerTooth = 0.0; ///< fz [mm]
    double axialDepth = 0.0;   ///< ap [mm]; 0 = unspecified
    double radialDepth = 0.0;  ///< ae [mm]; 0 = unspecified
    double rampAngle = degToRad(2.0);
    double plungeFeed = 0.0; ///< Feed rate of plunges into material [mm/s].
    double rampFeed = 0.0;   ///< Feed rate of ramps and helical entries into material [mm/s].
    double leadFeed = 0.0;   ///< Feed rate of lead-in and lead-out moves [mm/s].
    /// Feed rate of 3D roughing's links at depth that cut nothing, from one cut to the next
    /// [mm/s] (#331).
    double linkFeed = 0.0;
    double partOffEndFeed = 0.0; ///< Feed per revolution over the end of a part-off [mm].
    double leadFeedPerRev = 0.0; ///< Feed per revolution of turning's lead moves [mm].
    double pullFeed = 0.0;       ///< Bar pullers: feed rate of the pull, the chuck open [mm/s].
    CoolantSet coolant = Coolant::Flood;
    /// Formulas of its fields (issue #191), by field key (presetFormulaFields in Formulas.hpp):
    /// the user's rules for those values, evaluated in the tool's unit (applyPresetFormulas). The
    /// values above stay what everything reads: a formula only sets them.
    std::map<std::string, std::string> formulas;

    /// Spindle speed n = vc / (pi D) [rev/s]. 0 for a non-positive diameter.
    double spindleSpeed(double toolDiameter) const noexcept;
    /// Feed rate vf = fz * z * n [mm/s].
    double feedRate(double toolDiameter, int flutes) const noexcept;

    bool operator==(const CuttingPreset&) const = default;
};

/// Geometry of rotating tools. Field meaning per type:
///  - diameter: largest cutting diameter.
///  - cornerRadius: bull-nose radius (BullNoseEndMill). It may be larger than the flute length,
///    as on a high-feed mill: the profile draws the whole corner (DL-0112).
///  - fluteLength: cutting length; for SlotCutter the cutting width. A ball end mill's may be
///    shorter than its radius (an indexable ball mill).
///  - tipAngle: included point angle (Drill, SpotDrill, CenterDrill, Chamfer, Engraver); a
///    Drill or SpotDrill may have 180 degrees, a flat bottom (an indexable drill). A
///    BoringBar with a neck: the included angle of the cone that narrows its head's top to the
///    neck (a back-chamfer cutter, DL-0083); 0 = a flat top (a back-boring bar or back-spotface
///    cutter).
///  - tipDiameter: flat at the tip (Chamfer, Engraver) or pilot diameter (CenterDrill).
///  - tipLength: pilot length (CenterDrill).
///  - threadPitch: Tap, multi-form ThreadMill: the one pitch it is made for.
///  - singlePoint, minPitch, maxPitch: ThreadMill (DL-0112). A single-point thread mill has one
///    tooth form and cuts any pitch from minPitch to maxPitch, one turn per pitch: the operation
///    gives the pitch, and its threadPitch is not used. A multi-form one (singlePoint false) is
///    made for threadPitch.
///  - neckDiameter / neckLength: relieved neck above the head, measured from the tip
///    (SlotCutter, Lollipop; optional for end mills and boring bars). 0 = no neck.
///  - formProfile: Form tools only; (radius, height) points from the tip, starting on the axis.
///  - Probe: diameter is the stylus ball's, fluteLength the stylus length (from the ball's tip to
///    the probe body), neckDiameter the stylus stem's, shankDiameter the probe body's, and
///    triggerOffset the effective trigger offset.
///  - BarPuller (DL-0091): diameter is its body's, tipDiameter the largest bar it grips,
///    fluteLength how deep the bar goes into its jaws (its grip), from its front.
///  - FlatEndMill: cornerChamfer is the size of a 45 degree chamfer at its corner; 0 = none.
///  - FaceMill (DL-0111): diameter is the cutting diameter at its bottom (what its speeds are
///    for), fluteLength the height of its cutting edge, taperAngle its lead angle: the edge's lean
///    outwards from the axis (0 = a square shoulder), cornerRadius the radius between bottom and
///    edge, and bodyLength the height of the cutter body from the bottom (0 = the edge's height).
///  - Dovetail (DL-0111): diameter is its widest, at the bottom; taperAngle the edge's lean
///    inwards from the axis (90 degrees less the angle it is named by); fluteLength the cutting
///    height; cornerRadius its bottom corner's.
struct MillGeometry {
    double diameter = 0.0;
    double cornerRadius = 0.0;
    double fluteLength = 0.0;
    double overallLength = 0.0;
    double shankDiameter = 0.0; ///< 0 = same as diameter.
    int flutes = 2;
    double tipAngle = 0.0;
    double tipDiameter = 0.0;
    double tipLength = 0.0;
    double threadPitch = 0.0;
    bool leftHand = false; ///< Tap: cuts a left-hand thread, turning the other way.
    double neckDiameter = 0.0;
    double neckLength = 0.0;
    std::vector<Vec2> formProfile;
    /// Probe: how far the stylus ball travels past first contact before the probe triggers, as
    /// its calibration finds it [mm]. The ball's effective radius is its radius less this.
    double triggerOffset = 0.0;
    double cornerChamfer = 0.0; ///< Flat end mill: its corner's 45 degree chamfer; 0 = none.
    /// Face mill, dovetail cutter: the cutting edge's angle from the tool's axis [rad].
    double taperAngle = 0.0;
    double bodyLength = 0.0;  ///< Face mill: the cutter body's height from the bottom.
    bool singlePoint = false; ///< Thread mill: one tooth form, for a range of pitches.
    double minPitch = 0.0;    ///< Single-point thread mill: the finest pitch it cuts [mm].
    double maxPitch = 0.0;    ///< Single-point thread mill: the coarsest pitch it cuts [mm].

    bool operator==(const MillGeometry&) const = default;
};

/// A face mill's widest diameter, at the top of its leaning edge: more than its diameter by
/// what the edge leans out over its height.
inline double faceMillWidestDiameter(const MillGeometry& g) {
    return g.diameter + 2.0 * g.fluteLength * std::tan(g.taperAngle);
}

/// A dovetail cutter's radius at the top of its cutting height.
inline double dovetailTopRadius(const MillGeometry& g) {
    const double rc = g.cornerRadius;
    const double a = g.taperAngle;
    // The corner's arc ends where the edge starts, at height rc (1 + sin a).
    return g.diameter / 2.0 - rc + rc * std::cos(a) -
           (g.fluteLength - rc * (1.0 + std::sin(a))) * std::tan(a);
}

/// A probe's effective stylus radius: the ball's radius less the trigger offset. Measured surfaces
/// are this far from where the stylus centre stops.
inline double effectiveStylusRadius(const MillGeometry& probe) {
    return probe.diameter / 2.0 - probe.triggerOffset;
}

/// A tap's core, which has to find no material: what is left of it inside its tap drill's hole.
inline double tapCoreRadius(const MillGeometry& tap) {
    return tap.diameter / 2.0 - 0.75 * tap.threadPitch;
}

/// How far from a tap's tip a blind hole's drill point may still be in its way, for a core of
/// that radius: a 118° point's height. A tap is chamfered there, and a drill to the same depth
/// leaves it no less than this.
inline double tapPointAllowance(double coreRadius) {
    return 0.6 * coreRadius;
}

/// Turning insert description (ISO 1832-style fields). Profiles for turning arrive in phase 8.
/// How a turning insert is held, by the hole it has. NotSet (older libraries) fits any clamping.
enum class InsertLocking { NotSet, CylindricalHole, NoHole, CountersunkHole };
std::string_view toString(InsertLocking locking) noexcept;
std::optional<InsertLocking> parseInsertLocking(std::string_view text) noexcept;

struct TurningInsert {
    std::string shape = "C"; ///< ISO shape letter: C, D, R, S, T, V, W, ...
    double inscribedCircle = 0.0;
    double noseRadius = 0.0;
    double thickness = 0.0;
    double reliefAngle = 0.0;
    std::string hand = "N";   ///< "L", "R" or "N"
    int orientation = 3;      ///< Tip quadrant 1-9 (nose-radius compensation convention).
    double width = 0.0;       ///< Grooving and parting width.
    double threadPitch = 0.0; ///< Threading inserts.
    /// Turning inserts: the leading edge's angle to a feed towards -Z [rad], which places the
    /// insert (an ISO holder gives it, fitToHolder). 0 = as on a 93-95 degree holder.
    double cuttingEdgeAngle = 0.0;
    InsertLocking locking = InsertLocking::NotSet; ///< Turning inserts: the holders that take it.

    bool operator==(const TurningInsert&) const = default;
};

/// A solid turning tool: one piece of carbide with no insert or holder, such as a micro boring
/// bar, sold by these dimensions. Its tip is described by the tool's `insert` (fitSolidBar).
struct SolidBar {
    double minBore = 0.0;       ///< Smallest bore it machines (ØD).
    double shankDiameter = 0.0; ///< ØDMM.
    double headLength = 0.0;    ///< Reduced head, from the tip to the shank (LH).
    double overallLength = 0.0; ///< OAL.
    double maxOverhang = 0.0;   ///< Deepest it may reach out of its sleeve (OHX); 0 = OAL.
    double centreToTip = 0.0;   ///< From the shank's axis to the tip (S).
    double maxDepth = 0.0;      ///< Largest depth of cut (T-MAX); 0 = not stated.

    bool operator==(const SolidBar&) const = default;
};

struct Tool {
    Uuid id = Uuid::generate();
    /// Pocket / T number. 0 = none yet: a library's tools may have none, or share one, and get
    /// theirs in the project that uses them (ToolLibrary::validate, DL-0110).
    int number = 1;
    std::string name;
    std::string comment;
    /// The folder of its library it is in: names joined by '/' ("Drills/Carbide"); empty = the
    /// library's top level (ToolLibrary::folders).
    std::string folder;
    ToolType type = ToolType::FlatEndMill;
    std::string material = "carbide";
    std::string coating;
    std::string vendor;
    std::string partNumber;
    std::string productUrl;
    std::string insertPartNumber; ///< Indexable tools: the insert's part number.
    std::string insertUrl;
    MillGeometry mill;
    TurningInsert insert;
    std::optional<SolidBar> solid; ///< Turning tools made in one piece: no holder.
    std::optional<Uuid> holderId;
    /// Rotating tools: from the holder's face to the tool tip [mm]; 0 = the overall length.
    /// With the holder it gives the assembly's gauge length (gaugeLength()).
    double stickout = 0.0;
    /// Lathes: a driven tool in the turret, turning itself while the part stands still, for every
    /// operation that uses it (DL-0097). The user's choice for a hole tool only (liveIsChosen);
    /// what counts is isLive.
    bool live = false;
    /// Unit the tool is described in (display and entry only; values are stored in mm).
    LengthUnit unit = LengthUnit::Millimeter;
    std::vector<CuttingPreset> presets;

    /// Problems that make the tool unusable, as human-readable sentences (empty = valid).
    std::vector<std::string> validate() const;

    const CuttingPreset* findPreset(const Uuid& presetId) const;

    bool operator==(const Tool&) const = default;
};

/// The designation of an ISO turning holder for indexable inserts: a rectangular shank (ISO 5608)
/// or a boring bar (ISO 5609-1). See TurningHolder.hpp.
struct TurningHolderCode {
    bool boringBar = false;
    char barType = 'S';  ///< Boring bars: what the shank is made of.
    char clamping = 'P'; ///< How the insert is held.
    char insertShape = 'C';
    char style = 'L';     ///< Tool style: the cutting edge angle and the shank's offset.
    char clearance = 'N'; ///< Insert normal clearance.
    char hand = 'R';      ///< 'R', 'L' or 'N'.
    double height = 25.0; ///< Shank height, or the boring bar's diameter [mm].
    double width = 25.0;  ///< Shank width; boring bars: the diameter again [mm].
    char length = 'M';    ///< Tool length symbol.
    int insertSize = 12;  ///< Insert size symbol: a side's length in whole millimetres.
    double f = 32.0; ///< From the tip to the shank's back, or to the bar's axis [mm]. The holder's
                     ///< value: the designation does not give it (ISO 5610, ISO 6261).
    /// Values outside the standard's lists, with the letter that says so: style 'X' (the cutting
    /// edge's angle to a feed towards -Z [deg]), clearance 'O' [deg], length 'X' [mm].
    std::optional<double> customStyle;
    std::optional<double> customClearance;
    std::optional<double> customLength;

    bool operator==(const TurningHolderCode&) const = default;
};

/// A plain turning holder with no designation, for grooving, threading and parting tools (their
/// holders are the makers' own) or any insert: a rectangular shank, or a round bar.
struct TurningStick {
    bool bar = false;      ///< A bar along +Z, for inside cuts; else a shank along +X.
    double width = 20.0;   ///< Shank width, or the bar's diameter [mm].
    double f = 25.0;       ///< From the tip to the shank's back, or to the bar's axis [mm].
    double length = 125.0; ///< From the tip along the holder [mm].

    bool operator==(const TurningStick&) const = default;
};

/// Tool holder as a revolved outline in the (radius, height) half-plane. Height 0 is the face
/// that the tool protrudes from; heights increase towards the spindle. The gauge line (where the
/// holder seats against the spindle face) is the top of the outline, or `gaugeLine` when the
/// outline goes on into the spindle (a modelled taper).
struct Holder {
    Uuid id = Uuid::generate();
    HolderKind kind = HolderKind::Milling;
    std::string name;
    std::string comment;
    std::string vendor;
    std::string partNumber;
    geom2d::Polyline profile; ///< Open polyline from the axis at height 0 to the axis at the top.
    /// ISO turning holders: the designation, which the profile (the shank's outline) follows.
    std::optional<TurningHolderCode> iso;
    /// Plain turning holders: their shape, which the profile follows.
    std::optional<TurningStick> stick;
    /// Unit the holder is described in (display and entry only; values are stored in mm).
    LengthUnit unit = LengthUnit::Millimeter;
    /// Height of the gauge line above the tool face [mm], when the outline goes on above it into
    /// the spindle (a modelled taper). Unset: the top of the outline.
    std::optional<double> gaugeLine;

    std::vector<std::string> validate() const;
    /// Largest radius of the outline (0 when empty).
    double maxRadius() const;
    /// Height of the whole outline, a taper above the gauge line included (0 when empty).
    double length() const;
    /// From the tool face to the gauge line: gaugeLine, or the top of the outline.
    double gaugeHeight() const;
    /// The outline up to the gauge line, back to the axis there: the part of the holder outside
    /// the spindle, which collision checks and the simulation use. Points along the outline, its
    /// arcs within `tolerance` [mm].
    std::vector<Vec2> outsideSpindle(double tolerance) const;
    bool operator==(const Holder&) const = default;
};

/// True when a tool of `type` sits in holders of `holder`'s kind. ISO holders take turning inserts
/// only: their designation describes an indexable insert's seat.
bool holds(const Holder& holder, ToolType type) noexcept;

/// A single-point thread mill (DL-0112): one tooth form, which cuts any pitch from its minPitch to
/// its maxPitch.
bool isSinglePointThreadMill(const Tool& tool) noexcept;
/// The one pitch a tap or a multi-form thread mill is made for (its threadPitch); 0 for every
/// other tool, a single-point thread mill too: its operation gives the pitch.
double madePitch(const Tool& tool) noexcept;
/// Whether a single-point thread mill's range holds `pitch` (to within a micrometre).
bool pitchInRange(const Tool& tool, double pitch) noexcept;

/// Length of a rotating tool out of its holder: the stickout, or the overall length when the
/// stickout is 0.
double visibleLength(const Tool& tool) noexcept;
/// From the spindle gauge line to the tool tip: the visible length plus the holder's
/// gaugeHeight() (from its tool face to its gauge line). The machine's tool length (G43), the
/// simulation's tool assembly and the post's tool table all use it.
double gaugeLength(const Tool& tool, const Holder* holder) noexcept;
/// Length of a Drill's or SpotDrill's point, from its tip to its full diameter:
/// radius / tan(point angle / 2). 0 for a flat bottom (180 degrees), for no point angle and for
/// other tool types.
double drillPointLength(const Tool& tool) noexcept;
/// The stickout that gives the assembly gauge length `gauge` in `holder` (or without one). Not
/// positive when the holder alone is that long.
double stickoutForGauge(double gauge, const Holder* holder) noexcept;

/// Dimensions of a stepped holder: a nose (optionally tapered, like shrink-fit and collet
/// chucks), a body and the flange up to the gauge line. A step with a zero diameter or length is
/// left out.
struct HolderDimensions {
    double noseDiameter = 32.0;   ///< At the tool face.
    double noseTopDiameter = 0.0; ///< At the top of the nose; 0 = the same as noseDiameter.
    double noseLength = 40.0;
    double bodyDiameter = 44.0;
    double bodyLength = 20.0;
    double flangeDiameter = 63.0;
    double flangeLength = 16.0; ///< Up to the gauge line.
};

/// A holder with the outline of `dimensions`. Throws Error(InvalidArgument) when no step has a
/// positive diameter and length.
Holder makeHolder(std::string name, const HolderDimensions& dimensions);

/// Convenience constructors with sensible defaults (used by tests, samples and the GUI's
/// "new tool" action).
Tool makeFlatEndMill(int number, double diameter, double fluteLength, double overallLength);
Tool makeBallEndMill(int number, double diameter, double fluteLength, double overallLength);
Tool makeBullNoseEndMill(int number, double diameter, double cornerRadius, double fluteLength,
                         double overallLength);
Tool makeDrill(int number, double diameter, double tipAngle, double fluteLength,
               double overallLength);
Tool makeChamferMill(int number, double diameter, double tipDiameter, double includedAngle,
                     double overallLength);
/// The cutting diameter a new tool of `type` has when none is given, in mm: 50 for a face mill,
/// 30 for a slot cutter, 20 for a dovetail cutter, 10 for the others.
double typicalDiameter(ToolType type);

/// A tool of `type` with typical proportions and one cutting preset, defaultPreset(); a probe
/// (which does not cut) has no preset, and `diameter` is its stylus ball's. `diameter` is the
/// tool's cutting diameter (typicalDiameter() when not given); its neck, shank, body and lengths
/// follow from it.
Tool makeDefaultTool(ToolType type, int number, std::optional<double> diameter = std::nullopt);

/// `tool` changed to `type`, as the tool library's Type field does: that type's defaults at the
/// same cutting diameter (the type's typical one when it has none), keeping its id, number, unit,
/// presets and stickout (none for a turning tool). A stickout the user set is kept as set: the
/// new overall length is at least as long (ADR-0013).
Tool retypedTool(const Tool& tool, ToolType type);

/// A generic starting preset for a new tool (named "Default"): typical carbide values for the
/// tool type and size, the plunge feed half the cutting feed (all of it for drills and other
/// hole tools), the ramp and lead feeds the cutting feed. Toolpaths only ever use presets, so a
/// new tool is
/// usable at once; check the values against the tool vendor's data.
CuttingPreset defaultPreset(const Tool& tool);

/// Whether `tool` is a live tool on a lathe, turning itself in its block: a hole tool as its
/// Live tool setting says (liveIsChosen), a milling cutter always, a turning tool, a bar puller
/// or a probe never.
bool isLive(const Tool& tool) noexcept;

} // namespace ocam::tooling
