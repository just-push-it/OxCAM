// SPDX-FileCopyrightText: OxCAM contributors
// SPDX-License-Identifier: GPL-3.0-or-later
//
// The project data model: plain values, cheap to copy (undo keeps snapshots), Qt-free and
// OpenCASCADE-free. Runtime state such as loaded B-rep models lives in Document.
//
// Project -> models (embedded STEP files: parts and fixtures)
//         -> tools (snapshot of the tools and holders the project uses)
//         -> machines (custom machine definitions the setups use; built-ins are not stored)
//         -> workholdings (copies of the workholding templates the setups use; their bodies are
//            embedded STEP files like the models)
//         -> setups -> operations
//
// All coordinates are in the project frame, in millimetres.

#pragma once

#include <ocam/cad/SubShape.hpp>
#include <ocam/document/Sketch.hpp>
#include <ocam/foundation/Json.hpp>
#include <ocam/foundation/Math.hpp>
#include <ocam/foundation/Units.hpp>
#include <ocam/foundation/Uuid.hpp>
#include <ocam/geom3d/Bounds.hpp>
#include <ocam/machine/Machine.hpp>
#include <ocam/tooling/ToolLibrary.hpp>

#include <algorithm>
#include <array>
#include <cstdint>
#include <map>
#include <optional>
#include <string>
#include <vector>

namespace ocam::document {

/// Right-handed coordinate frame: origin plus X and Z axes (Y = Z x X).
struct Frame {
    Vec3 origin = Vec3::Zero();
    Vec3 xAxis = Vec3::UnitX();
    Vec3 zAxis = Vec3::UnitZ();

    Vec3 yAxis() const { return zAxis.cross(xAxis); }
    /// Maps frame-local coordinates to the parent frame.
    Transform3 toParent() const;
    /// Re-orthonormalizes the axes (Gram-Schmidt on X against Z). Throws Error(InvalidArgument)
    /// for zero or parallel axes.
    Frame normalized() const;

    bool operator==(const Frame&) const = default;
};

/// The tenon a dovetail holding holds (DL-0113): what the stock's bottom must be machined to.
/// Seen along the dovetail, flank A on the left: the tenon is `width` wide where it meets the
/// stock's shoulder and widens going down to its bottom, `depth` below.
struct DovetailTenon {
    double width = 0.0; ///< At the shoulder [mm].
    double depth = 0.0; ///< From the shoulder down to the tenon's bottom [mm].
    /// The dovetail angle of each flank, between the seat's plane and the flank [rad]: 60° for a
    /// 60° dovetail, the figure a dovetail cutter is named by (DL-0111); 90°: a straight side.
    double angleA = 0.0;
    double angleB = 0.0;
    /// The locating slots (StockHolding), one per round pin: each pin's centre from the stock's
    /// middle along the dovetail [mm]; empty = none.
    std::vector<double> slotOffsets;
    /// Each pin's centre across the dovetail, from the tenon's middle towards flank B [mm]; as
    /// long as `slotOffsets`, or empty = all on the middle. A slot runs from a half circle about
    /// its pin out through the tenon's nearer side (flank B's for a pin on the middle), so an end
    /// mill runs in from that side and out again.
    std::vector<double> slotAcross;
    /// Along the dovetail, the half circle's diameter [mm]. A slot is as deep as the tenon: from
    /// its bottom up to the shoulder.
    double slotWidth = 0.0;

    /// Slot `i`'s pin centre across the dovetail.
    double slotAcrossAt(std::size_t i) const noexcept {
        return i < slotAcross.size() ? slotAcross[i] : 0.0;
    }

    /// The tenon's width at its bottom, its widest.
    double bottomWidth() const;
    bool operator==(const DovetailTenon&) const = default;
};

/// A blank prepared for a dovetail holding, as the values a model is generated from (DL-0113):
/// `dovetailBlank(tenon, size)` (Workholding.hpp), in its coordinates (X across the dovetail, Y
/// along it, Z up, the origin at the middle of the tenon's bottom).
struct DovetailBlankSpec {
    DovetailTenon tenon;
    Vec3 size = Vec3::Zero(); ///< The stock's box: across, along, and its height with the tenon.

    bool operator==(const DovetailBlankSpec&) const = default;
};

/// What a vise's two soft jaws are cut from (DL-0145): the model generated is what these give. In
/// the jaws' frame: X the way the vise closes (the first jaw at -X), Y along the jaws, Z up, the
/// origin level with the jaw tops in the middle of the gap they are cut at.
struct SoftJawsSpec {
    struct Blank {
        std::string sha256; ///< The jaw's file, a part of the vise.
        int solid = 0;      ///< The jaw's solid in the file (1-based); 0: the whole file.
        Frame at;           ///< The file's own coordinates in the jaws' frame.
        bool operator==(const Blank&) const = default;
    };
    std::string part; ///< The part's file (ModelEntry::sha256).
    Frame partAt;     ///< The part's own coordinates in the jaws' frame.
    std::array<Blank, 2> blanks;
    double gap = 0.0;       ///< Between the jaws while they are cut [mm].
    double clearance = 0.0; ///< All round the part [mm].
    double relief = 0.0;    ///< The cutter diameter inside corners are relieved for [mm]; 0: sharp.
    /// The faces of the part (1-based) the fixed jaw sets it by along the jaws, lowest first.
    std::vector<int> stops;
    /// The ones of them where the jaw stays solid behind an overhang (SoftJawStop::keepSolid).
    /// The others among them are faces without a stop (SoftJaws::solid).
    std::vector<int> solidStops;
    /// A corner relieved otherwise (SoftJawRelief), by the part's edge or face there (1-based).
    struct Relief {
        cad::SubShapeType type = cad::SubShapeType::Edge;
        int index = 0;
        double size = 0.0;
        int into = 0; ///< The face whose wall alone is cut into; 0: both.
        bool operator==(const Relief&) const = default;
    };
    std::vector<Relief> reliefs;
    /// A wall cut deeper (SoftJawWall), by the part's face there (1-based).
    struct Wall {
        int face = 0;
        double depth = 0.0;
        double from = 0.0;
        std::optional<double> to;
        Vec3 start = Vec3::Zero();
        bool operator==(const Wall&) const = default;
    };
    std::vector<Wall> walls;
    bool flat = false; ///< The moving jaw is cut straight across, not to the part's shape.
    int fixed = 0; ///< With stops, solid faces or flat: the blank that is the fixed jaw's (0 or 1).
    std::optional<Uuid> blanksModel; ///< The model of the two blanks, the stock.
    Frame setupWcs;                  ///< The WCS the setup that cuts them was given.

    bool operator==(const SoftJawsSpec&) const = default;
};

/// A STEP model embedded in the project, identified by the SHA-256 of its file content.
struct ModelEntry {
    Uuid id = Uuid::generate();
    std::string name;
    std::string sourcePath; ///< Where it was imported from (informational).
    std::string sha256;     ///< Key of the embedded file: models/<sha256>.step
    Frame placement;        ///< Model frame within the project.
    /// Generated, not imported: the blank this model is made from (DL-0113). Its file is the
    /// blank written as STEP; Document::setDovetailBlank makes it again from other values.
    std::optional<DovetailBlankSpec> blank;
    /// Generated, not imported: the soft jaws this model is (DL-0145), as they were cut.
    /// Document::generateSoftJaws makes it again.
    std::optional<SoftJawsSpec> softJaws;
    /// The numbered name its formula variables were given ("plate_2", DL-0126), kept so another
    /// model renamed never takes it over; empty: its name made a variable name.
    std::string variableName;
    /// Formulas of its placement's fields (DL-0126, #345), by field key (origin_x, origin_y,
    /// origin_z, rotation_x, rotation_y, rotation_z): `placement` is what they computed.
    std::map<std::string, std::string> formulas;

    bool operator==(const ModelEntry&) const = default;
};

/// The shape of a setup's stock (DL-0038).
enum class StockKind {
    Box,       ///< A block along the WCS axes.
    Cylinder,  ///< A round bar along a WCS axis.
    Tube,      ///< A round bar with a bore along a WCS axis.
    Hex,       ///< A hexagonal bar along a WCS axis (DL-0098).
    FromSetup, ///< The stock another, earlier setup left.
    Model,     ///< A model of the project, where its placement puts it (DL-0096).
};

/// How a box, cylinder, tube or hex stock gets its size (DL-0038).
enum class StockSize {
    Fixed,          ///< Typed dimensions.
    OffsetFromPart, ///< The part's extent grown by the offsets, rounded up.
    Part,           ///< The part's extent, nothing added ("No additional stock").
};

/// What fixed stock is placed from along a WCS axis: its middle, or one of its sides (a
/// cylinder's or tube's ends along its axis).
enum class StockSide {
    Centre, ///< The stock's middle from the part box's middle.
    Min,    ///< The stock's side at WCS −axis (left, front, bottom) from the part's.
    Max,    ///< The stock's side at WCS +axis (right, back, top) from the part's.
};

/// Where stock sits along one WCS axis, from the part's box (the project origin without a model).
struct StockPosition {
    StockSide side = StockSide::Centre;
    /// Centre: the stock's middle moved along +axis from the part box's middle. Min, Max: the
    /// distance from the part box's side out to the stock's same side (0 = flush; more = more
    /// stock beyond the part) [mm].
    double offset = 0.0;

    bool operator==(const StockPosition&) const = default;
};

std::string_view toString(StockKind kind) noexcept;
std::optional<StockKind> parseStockKind(std::string_view text) noexcept;
std::string_view toString(StockSize size) noexcept;
std::optional<StockSize> parseStockSize(std::string_view text) noexcept;
std::string_view toString(StockSide side) noexcept;
std::optional<StockSide> parseStockSide(std::string_view text) noexcept;

/// The stock of a setup. Box, cylinder, tube and hex stock is placed on the part's box along the
/// setup's stock axes (Setup::stockAxes, DL-0103; what is said of the WCS axes below is of them:
/// files of earlier versions and lathes have the stock along the WCS), on the project origin
/// without a model: fixed stock by `position`, stock sized from the part where its offsets put it.
/// `stockPositionUse` (Stock.hpp) says which positions apply.
struct Stock {
    StockKind kind = StockKind::Box;
    StockSize size = StockSize::OffsetFromPart;
    /// Cylinder, tube, hex: the WCS axis it runs along (0 = X, 1 = Y, 2 = Z).
    int axis = 2;
    /// Hex: the WCS axis across the bar that a pair of its flats faces (0 = X, 1 = Y, 2 = Z);
    /// the axis after `axis` (X, Y, Z, X) when it is `axis` itself.
    int flats = 1;
    /// Box, Fixed: its width, length and height along the WCS X, Y and Z axes [mm].
    Vec3 boxSize = Vec3::Zero();
    /// Cylinder, tube, Fixed: the outer diameter; hex, Fixed: the size across flats [mm].
    double diameter = 0.0;
    double length = 0.0;        ///< Cylinder, tube, hex, Fixed: the length along the axis [mm].
    double innerDiameter = 0.0; ///< Tube, every size: the bore's diameter [mm].
    /// OffsetFromPart: added on every side across the stock (box: in WCS X and Y; cylinder and
    /// tube: to the radius; hex: to each flat).
    double offsetSide = 1.0;
    /// OffsetFromPart: added at the top (box, and along Z: WCS +Z) or at the + end (along X or
    /// Y) of the part.
    double offsetTop = 1.0;
    double offsetBottom = 0.0; ///< OffsetFromPart: added at the bottom or the - end.
    /// OffsetFromPart: sizes (a cylinder's diameter, a hex's size across flats, the length) are
    /// rounded up to a multiple of this [mm] (0 = exact). Across the stock the extra goes equally
    /// to both sides, along WCS Z to the top, along X or Y equally to both ends.
    double roundTo = 0.0;
    /// Box, cylinder, tube, hex: where the stock sits along the WCS X, Y and Z axes. Files of
    /// earlier versions moved it from centred ("Base X/Y/Z"): read as Centre with that offset.
    std::array<StockPosition, 3> position{};
    /// Box, Fixed, from files of earlier versions: its corners min and max in the project frame,
    /// kept until the setup page edits the stock (which sizes it where it is).
    std::optional<std::array<Vec3, 2>> boxCorners;
    /// Cylinder, Fixed, from files of earlier versions: its base centre and axis in the project
    /// frame, kept until the setup page edits the stock (which puts it on the nearest WCS axis).
    std::optional<std::array<Vec3, 2>> cylinderPlacement;
    std::optional<Uuid> sourceSetup; ///< FromSetup.
    /// FromSetup: the setup keeps the source setup's workholding and fixtures as they closed there
    /// (DL-0101): one clamped unit with the stock and the part. Its placement and machine stay
    /// its own. The source's are copied into the setup (keepLinkedWorkholdings), never edited
    /// there.
    bool workholdingFromSource = false;
    /// Box: prepared for the setup's dovetail holding (DL-0113): the tenon and the locating slots
    /// the holding asks for are already machined on the side the workholding is on. The box's
    /// size includes the tenon.
    bool prepared = false;
    /// Model: the model of Project::models that is the stock (a casting, a forging, a blank
    /// machined elsewhere). It is not machined itself; its placement puts it in the project.
    std::optional<Uuid> model;

    bool operator==(const Stock&) const = default;
};

/// Box stock prepared for the setup's dovetail holding (Stock::prepared, DL-0113): the box with
/// the holding's tenon and locating slots on the side the workholding is on. `tenon` and `size`
/// are what dovetailBlank (Workholding.hpp) takes.
struct PreparedStock {
    /// The holding's tenon as the setup has it (a typed tenon width), its slots where the pins
    /// are in this stock: the holding's positions less the setup's shift along the dovetail.
    DovetailTenon tenon;
    /// The blank's axes in the project frame (orthonormal columns): X across the dovetail from
    /// flank A to flank B, Y along it, Z the workholding's up.
    Mat3 frame = Mat3::Identity();
    Vec3 origin = Vec3::Zero(); ///< The middle of the tenon's bottom, project frame.
    Vec3 size = Vec3::Zero();   ///< The stock's box across, along and up [mm].
    /// Why the blank cannot be made (no dovetail holding, a tenon wider than the stock, a slot
    /// off its length): the stock then has no solid. Empty: it can.
    std::string problem;

    /// From the blank's coordinates to the project frame.
    Transform3 toProject() const;
    bool operator==(const PreparedStock&) const = default;
};

/// Initial stock as concrete geometry: a box, a cylinder (with a bore: a tube) or a hexagonal
/// bar in the project frame, or a model of the project (its exact geometry is the model's B-rep
/// where its placement puts it).
struct StockShape {
    enum class Kind { Box, Cylinder, Hex, Model } kind = Kind::Box;
    /// Model: the model (Project::models) that is the stock. `box` holds its project-frame
    /// bounds (axes identity).
    std::optional<Uuid> model;
    /// Box stock, in the coordinates of `axes`: a project point p has box coordinates
    /// axes^T p.
    geom3d::Aabb3 box;
    /// Box: its edge directions (orthonormal columns) in the project frame. Identity for boxes
    /// given in project coordinates; the setup's WCS axes for stock offset from the model.
    Mat3 axes = Mat3::Identity();
    Vec3 base = Vec3::Zero();  ///< Cylinder, hex: centre of the bottom face.
    Vec3 axis = Vec3::UnitZ(); ///< Cylinder, hex: unit axis.
    /// Hex: the unit normal of one of its flats, across the axis (the flats are 60° apart).
    Vec3 flatNormal = Vec3::UnitY();
    double diameter = 0.0;      ///< Cylinder: the diameter. Hex: the size across flats.
    double length = 0.0;        ///< Cylinder, hex: along the axis.
    double innerDiameter = 0.0; ///< Cylinder: the bore's diameter (a tube); 0 = solid.
    /// Box: prepared for the setup's dovetail holding. The box is the stock's extent (what it
    /// was before the tenon was cut); the solid is dovetailBlank of this, where it puts it.
    std::optional<PreparedStock> prepared;

    /// Cylinder: the radius. Hex: the radius of its corners (across corners / 2), the circle
    /// that holds it.
    double outerRadius() const;
    /// Hex: the six corners of its bottom face, then the six of its top face, in the project
    /// frame, counter-clockwise about the axis.
    std::array<Vec3, 12> hexCorners() const;
    /// Project-frame bounds.
    geom3d::Aabb3 bounds() const;
    /// Box: rotation from box coordinates to the project frame.
    Transform3 boxToProject() const;
    /// Box: the eight corners in the project frame.
    std::array<Vec3, 8> corners() const;
    bool operator==(const StockShape&) const = default;
};

/// The box of one of a setup's models (its part, its stock model) along `axes` as versions before
/// 0.6 measured it when the model is turned from them: round the model's own box, larger than the
/// model (#554).
struct EarlierBox {
    Uuid model;
    Mat3 axes = Mat3::Identity(); ///< Orthonormal columns in the project frame.
    geom3d::Aabb3 box;            ///< In the coordinates of `axes`.

    bool operator==(const EarlierBox&) const = default;
};

/// A setup's stock as its settings and its part gave it (DL-0143). Document works it out when an
/// edit changes what it is worked out from, and at no other time.
struct WorkedOutStock {
    /// The stock, without StockShape::prepared (the workholding's, always as it now is). Unset:
    /// none of its own (stock from an earlier setup).
    std::optional<StockShape> shape;
    /// Only while the stock is still the one of a project from before 0.6: the boxes it, the WCS
    /// origin and the setup's formulas were measured on.
    std::vector<EarlierBox> earlier;

    bool operator==(const WorkedOutStock&) const = default;
};

/// The side of a selected outline a contour or chamfer runs on.
enum class GeometrySide {
    Default, ///< The side it opens to (away from the part), else the operation's.
    Outside, ///< A closed outline: outside it.
    Inside,  ///< A closed outline: inside it.
    /// An open contour: on its left or right, looking along it from its end with the lower X
    /// (then Y).
    Left,
    Right,
};

/// Reference to a face or edge of a model, robust to re-import (see cad/SubShape.hpp).
struct ShapeRef {
    Uuid modelId;
    cad::SubShapeType type = cad::SubShapeType::Face;
    int index = 0; ///< 1-based hint.
    cad::ShapeSignature signature;
    /// Contours and chamfers: the side of this face's outline, or of the contour this edge
    /// belongs to (all edges of a contour carry the same side).
    GeometrySide side = GeometrySide::Default;
    /// The contour this edge belongs to in an operation's geometry (1, 2, ...): the edges with
    /// the same number make one contour, open or closed, in the order they were picked (DL-0109).
    /// 0: none of its own (a face, or an edge of a file before version 3, whose edges make closed
    /// loops with the others).
    int contour = 0;
    /// An open contour (all its edges carry it): run from its other end, the other way from the
    /// one the operation's cut direction gives. Kept from files that set it; the side and the cut
    /// direction decide where a contour starts now (#117).
    bool reverse = false;
    /// An open contour (all its edges carry them): how far the cut runs on past the end it starts
    /// from and the end it stops at, along the contour's tangent there [mm] (#117).
    double extendStart = 0.0;
    double extendEnd = 0.0;

    bool operator==(const ShapeRef&) const = default;
    /// The same face, edge or vertex (whatever its side).
    bool sameShape(const ShapeRef& o) const noexcept {
        return modelId == o.modelId && type == o.type && index == o.index;
    }
};

/// A body of a workholding template (DL-0035): an embedded STEP file in the template's
/// coordinates (every part of a template shares them, as one assembly file places its bodies),
/// carried by the base or by a moving member.
struct WorkholdingPart {
    Uuid id = Uuid::generate();
    std::string name;
    std::string sha256;     ///< Key of the embedded file (models/<sha256>.step in a project).
    std::string sourcePath; ///< Where it was imported from (informational).
    std::string member;     ///< The member that moves it; empty = the fixed base.
    std::uint32_t colour = 0x6B809E; ///< 0xRRGGBB
    bool collides = true;            ///< Toolpaths keep clear of it; checked in the simulation.
    bool shown = true;               ///< Drawn in the views.
    /// A chuck's own top jaw: left out when a setup puts a jaw set on its master jaws (DL-0069).
    bool topJaw = false;

    bool operator==(const WorkholdingPart&) const = default;
};

/// A moving member of a workholding (a jaw, a clamp): its parts and datums move along a line.
struct WorkholdingMember {
    std::string name;
    Vec3 direction = Vec3::UnitX(); ///< Positive travel, template coordinates (unit).
    double minTravel = 0.0;         ///< From where its parts are modelled [mm].
    double maxTravel = 100.0;
    /// Moves with another member (a self-centring vise's second jaw): its travel is `ratio`
    /// times that member's, along its own direction. Empty = moved on its own.
    std::string linkedTo;
    double ratio = 1.0;

    bool operator==(const WorkholdingMember&) const = default;
};

enum class DatumKind {
    Picked,   ///< A face, edge or vertex of a part, or a point clicked on a face.
    Typed,    ///< A point and direction typed in template coordinates.
    Offset,   ///< Another datum moved along an axis or its own direction.
    Midpoint, ///< Halfway between two datums.
};
/// What a picked or typed datum is.
enum class DatumShape {
    Plane, ///< A flat face: its centre and normal.
    Axis,  ///< A round face or circular edge: a point of its axis and the axis.
    Line,  ///< A straight edge: its middle and direction.
    Point, ///< A vertex or a point on a face (the face's normal, when on one).
};
/// The direction an offset datum moves along.
enum class DatumAxis { X, Y, Z, Direction };
std::string_view toString(DatumKind kind) noexcept;
std::optional<DatumKind> parseDatumKind(std::string_view text) noexcept;
std::string_view toString(DatumShape shape) noexcept;
std::optional<DatumShape> parseDatumShape(std::string_view text) noexcept;
std::string_view toString(DatumAxis axis) noexcept;
std::optional<DatumAxis> parseDatumAxis(std::string_view text) noexcept;

/// A named point with a direction (DL-0035), defined on the geometry or relative to other datums.
/// Picked and typed datums move with a member: a picked one with its part's, a typed one with
/// `member`; offsets and midpoints follow the datums they come from.
struct WorkholdingDatum {
    std::string name;
    DatumKind kind = DatumKind::Typed;
    DatumShape shape = DatumShape::Point;
    /// Picked: the part and its face, edge or vertex (persistent reference, cad/SubShape.hpp).
    std::optional<Uuid> part;
    cad::SubShapeType type = cad::SubShapeType::Face;
    int index = 0;
    cad::ShapeSignature signature;
    std::string member; ///< Typed: the member it moves with; empty = the base.
    /// Picked and typed: template coordinates with the parts as modelled.
    Vec3 point = Vec3::Zero();
    Vec3 direction = Vec3::UnitZ(); ///< Unit, or zero for a point without one.
    std::string from;               ///< Offset and midpoint: the datum it starts from.
    std::string to;                 ///< Midpoint: the other datum.
    DatumAxis along = DatumAxis::Z; ///< Offset: template X, Y, Z or `from`'s direction.
    double distance = 0.0;          ///< Offset [mm].

    bool operator==(const WorkholdingDatum&) const = default;
};

/// How a stock holding holds the stock.
enum class HoldingKind {
    Jaws,     ///< Two faces clamp the stock's width.
    Dovetail, ///< Flanks hold a dovetail tenon machined on the stock's bottom.
    Seat,     ///< A frame the stock's chosen point goes to (custom fixtures).
    Chuck,    ///< Jaws (or a collet) gripping a bar on its diameter, centred on an axis.
};
std::string_view toString(HoldingKind kind) noexcept;
std::optional<HoldingKind> parseHoldingKind(std::string_view text) noexcept;

/// Which flank of a dovetail locates the tenon across it (DL-0127).
enum class FixedFlank {
    None,   ///< Self-centring: both flanks move, the middle between them locates.
    FlankA, ///< Flank A stays: the tenon's side rests on it, flank B closes onto the tenon.
    FlankB, ///< Flank B stays, flank A closes.
};

/// The first two of a dovetail's locating slots that cut into each other (DL-0113), by their
/// places in `offsets`; nullopt when none do. A slot is `width` wide about its position along
/// the dovetail, and runs from a half circle about its pin (`across` from the tenon's middle;
/// empty = all 0) out through the nearer side, +X from the middle. Two slots nearer than
/// `width` along the dovetail overlap when they open to the same side, or when their pins are
/// nearer than `width` (their round ends reach each other).
std::optional<std::pair<std::size_t, std::size_t>>
overlappingDovetailSlots(double width, const std::vector<double>& offsets,
                         const std::vector<double>& across);

/// Where and how a workholding holds the stock (DL-0035); a template may have several (two vise
/// stations, step jaws).
struct StockHolding {
    std::string name;
    HoldingKind kind = HoldingKind::Jaws;
    /// Jaws: the clamping faces; the stock's side rests on `faceA` (and is centred when both
    /// move). Dovetail: the two flanks. Chuck: `faceA` is a jaw's gripping face (or a collet's
    /// bore), its distance from the axis the radius gripped.
    std::string faceA;
    std::string faceB;
    /// Jaws: the jaw tops (the grip depth is measured down from them). Dovetail: the face the
    /// stock's shoulder sits on. Seat: the frame's origin, its Z along the datum's direction.
    /// Chuck: the front of the jaws (or the step the bar's end sits against), facing out of the
    /// chuck; the grip length is measured back from its plane.
    std::string seat;
    std::string xDatum; ///< Seat: the frame's X along this datum's direction (else X).
    std::string axis;   ///< Chuck: the spindle axis (a datum on it, along it).
    /// Jaws: the face parallels stand on, below the jaw tops (DL-0144). Empty: this holding takes
    /// none, and its grip depth is typed.
    std::string bed;
    double gripDepth = 5.0; ///< Jaws: how far the stock reaches below the jaw tops; chuck: into
                            ///< the jaws behind the seat [mm].
    /// Chuck whose faces no member moves (a collet chuck): the smallest and largest stock
    /// diameters it grips, with any of its collets [mm]. The collet as modelled is not resized.
    double minDiameter = 0.0;
    double maxDiameter = 0.0;
    /// Dovetail: the tenon's height below the shoulder, typed [mm]; 0 = `floorDepth` less
    /// `floorClearance` (tenonDepth()).
    double depth = 5.0;
    /// Dovetail: from the seat down to where the flanks end, the fixture's floor between them,
    /// read from the flank faces (dovetailFloorDepth, DL-0113) [mm]; 0 = not known.
    double floorDepth = 0.0;
    /// Dovetail: what the tenon's bottom stays above the floor, so the stock sits on its
    /// shoulder and never on the floor [mm].
    double floorClearance = 0.5;
    /// Dovetail: the tenon's width at the shoulder it is made for [mm]; 0 = the flanks as
    /// modelled.
    double tenonWidth = 0.0;
    /// Dovetail: the slots across the tenon's bottom that the fixture's locating pins or keys
    /// sit in, so the stock cannot slide along the flanks (DL-0113): one per pin (several
    /// dovetail vises on one block have one each), all of one size. Each slot's middle from the
    /// stock's middle along the dovetail (the holding's Y: up × the direction from flank A to
    /// flank B) [mm]; empty = the fixture locates no slot.
    std::vector<double> slotOffsets;
    /// Dovetail: each pin's centre across the dovetail, from the middle between the flanks
    /// towards flank B [mm]; as long as `slotOffsets`, or empty = all on the middle
    /// (DovetailTenon::slotAcross).
    std::vector<double> slotAcross;
    /// Dovetail: a slot's width along the dovetail [mm]. A slot is as deep as the tenon.
    double slotWidth = 0.0;
    /// Dovetail: the flank that locates the tenon (DL-0127); None = the middle between the flanks
    /// as they close, as fixtures without it always had.
    FixedFlank fixedFlank = FixedFlank::None;
    /// Dovetail: the datum (a round face's axis) the fixture is centred on, which a tenon's width
    /// is made to centre the stock on (DL-0127); empty = the mount axis on a rotary mount, else
    /// none.
    std::string centre;
    /// Dovetail: the tenon's height below the shoulder: `depth` when typed, else the floor's
    /// depth less the clearance (0 when neither is known).
    double tenonDepth() const noexcept {
        return depth > 0.0 ? depth : std::max(floorDepth - floorClearance, 0.0);
    }
    /// Seat: the point of the stock's box at the frame's origin, per stock axis 0 = min,
    /// 1 = middle, 2 = max.
    std::array<int, 3> anchor{1, 1, 0};

    bool operator==(const StockHolding&) const = default;
};

/// How jaws go on a chuck's master jaws (DL-0069): `interface` names them, a label compared as
/// mount names are (a setup offers the jaw sets whose interface the chuck takes); `seat` is a datum
/// on master jaw 1 (member "Jaw 1"), its direction out of the chuck, where a jaw's seat goes. The
/// other master jaws have theirs turned about the chuck's axis.
struct JawMount {
    std::string interfaceName; ///< "interface" in the file.
    std::string seat;

    bool operator==(const JawMount&) const = default;
};

/// A step of a jaw (DL-0069): the face that grips (a datum: its normal facing the axis grips an
/// outside diameter, facing away an inside one) and the face the work's end stops against.
struct JawStep {
    std::string name;
    std::string grip;
    std::string stop;

    bool operator==(const JawStep&) const = default;
};

/// One way a jaw set goes on a master jaw (DL-0069), as a vise's holdings are its ways of holding
/// (DL-0035): a jaw that goes on either way round is two options ("OD", "Reversed, ID"), each with
/// its own seat and steps. `seat` is the datum that sits on the chuck's seat, its direction out of
/// the chuck; `inward` (the set's coordinates) is towards the chuck's axis.
struct JawOption {
    std::string name;
    std::string seat;
    Vec3 inward = Vec3::UnitX();
    std::vector<JawStep> steps;

    bool operator==(const JawOption&) const = default;
};

/// A set of top jaws for chucks with a jaw mount (DL-0069): one jaw's parts (a template with no
/// members or holdings), copied onto each master jaw, and the ways it goes on.
struct JawSet {
    enum class Kind {
        Hard, ///< Steps to grip with, as made.
        Soft, ///< A blank, bored to fit in the setup; its steps are what it clamps a ring by.
    };
    std::string interfaceName; ///< "interface" in the file.
    Kind kind = Kind::Hard;
    std::string front; ///< The face towards the work: soft jaws are bored back from it.
    std::vector<JawOption> options;

    /// The option by name; empty: the first. Null when there is none.
    const JawOption* findOption(std::string_view name) const;
    bool operator==(const JawSet&) const = default;
};

/// The common kinds of workholding: what the setup wizard asks for, and which settings the
/// editor shows. Others are set up by hand (members, datums and holdings).
enum class FixtureType {
    Vise,             ///< A fixed jaw and a moving jaw.
    SelfCentringVise, ///< Two jaws moving apart symmetrically.
    Dovetail,         ///< Flanks holding a tenon; one may move.
    Seat,             ///< A face the stock sits on (a plate, a custom fixture).
    Chuck,            ///< Jaws (3, 4, 6 or any number) moving together on round stock.
    Collet,           ///< A bore gripping round stock a little smaller than itself.
    Custom,           ///< Set up by hand: none of the above, or several holdings.
};
/// The type's name in files ("self_centring_vise").
std::string_view toString(FixtureType type) noexcept;
/// The type of that name; nullopt for a name that is none.
std::optional<FixtureType> fixtureTypeFrom(std::string_view name) noexcept;

/// The parallels a vise's setups choose from (DL-0144): two of one size stand on the holding's bed,
/// one flat against each jaw, under the stock.
struct Parallels {
    double increment =
        0.0; ///< Their heights are its multiples [mm]; 0 = off, grip depths are typed.
    std::vector<double> thicknesses; ///< Those there are [mm].
    double length = 0.0;             ///< Along the jaws [mm].

    bool operator==(const Parallels&) const = default;
};

/// A reusable fixture (DL-0035): STEP parts on a fixed base or on moving members, datums on
/// them, and the stock holdings that say where the stock goes. `mount` is the datum the
/// workholding sits on the machine by (its base's bottom, a zero-point pin); empty = the
/// template origin.
struct WorkholdingTemplate {
    Uuid id = Uuid::generate();
    std::string name;
    std::string description;
    std::vector<WorkholdingPart> parts;
    std::vector<WorkholdingMember> members;
    std::vector<WorkholdingDatum> datums;
    std::vector<StockHolding> holdings;
    std::string mount;
    /// What kind of workholding it is: which settings the editor shows. It changes nothing a
    /// setup computes (the holdings do that). Unset in files written before it was kept: the
    /// editor asks.
    std::optional<FixtureType> type;
    Vec3 up = Vec3::UnitZ();          ///< Up, out of the fixture, template coordinates.
    std::optional<JawMount> jawMount; ///< A chuck that takes jaw sets.
    std::optional<JawSet> jawSet;     ///< A jaw set, not a fixture of its own.
    Parallels parallels;              ///< A vise: the parallels its setups choose from.
    /// A vise: its jaws, the parts the jaw faces are picked on, are blanks to cut to the part
    /// (DL-0145). Not together with parallels.
    bool softJaws = false;
    /// What its soft jaws start with in a setup (#578) [mm]: the gap (unset: startingSoftJaws'
    /// own), the clearance and the corner relief.
    std::optional<double> softJawGap;
    double softJawClearance = 0.0;
    double softJawRelief = 0.0;

    const WorkholdingPart* findPart(const Uuid& id) const;
    const WorkholdingMember* findMember(std::string_view name) const;
    const WorkholdingDatum* findDatum(std::string_view name) const;
    const StockHolding* findHolding(std::string_view name) const;
    /// Problems as human-readable sentences (empty = usable).
    std::vector<std::string> validate() const;
    bool operator==(const WorkholdingTemplate&) const = default;
};

/// How a setup's jaws (or dovetail flanks) are positioned.
enum class JawSetting {
    OnStock, ///< Closed onto the stock's width (a dovetail: onto the holding's tenon width).
    Opening, ///< Opened to a typed value (a dovetail: the tenon width).
};

/// Which diameter a chuck's jaws grip (DL-0069).
enum class GripSide {
    Outside, ///< OD: the jaws close on it.
    Inside,  ///< ID: the jaws open into a bore.
};

/// Soft jaws bored to fit (DL-0069). The jaws clamp a ring or plug of `clampDiameter` on the jaw
/// set's step while they are bored to `diameter` (an outside grip) or turned to it (an inside one),
/// `depth` back from their front. One definition for the setup's jaws and the operation that bores
/// them (turn_soft_jaws).
struct SoftBore {
    /// Unset: the held diameter of the stock, plus `clearance` for an outside grip, minus it for an
    /// inside one.
    std::optional<double> diameter;
    double clearance = 0.0;
    double depth = 0.0;
    double clampDiameter = 0.0;

    bool operator==(const SoftBore&) const = default;
};

/// An upright face of the part that sets it along the jaws (#578).
struct SoftJawStop : ShapeRef {
    /// Where the part overhangs the jaw at this face, the jaw is not cleared to pull straight back:
    /// the part goes in and out from above.
    bool keepSolid = false;

    bool operator==(const SoftJawStop&) const = default;
};

/// A corner of the soft jaws relieved otherwise than SoftJaws::relief says (#578): the part's
/// upright edge in it, or the round face the part has there.
struct SoftJawRelief : ShapeRef {
    /// The cutter diameter it is relieved for [mm]; 0: sharp. Where the part goes in and the jaw
    /// has a point: how far along each wall the point is cut off, straight.
    double size = 0.0;
    /// The upright face of the part beside it whose wall alone is cut into. Unset: both walls.
    std::optional<ShapeRef> into;

    bool operator==(const SoftJawRelief&) const = default;
};

/// A wall of the soft jaws cut deeper than the part's upright face there (#578).
struct SoftJawWall : ShapeRef {
    double depth = 0.0; ///< [mm]
    /// Along the face from its end nearest `start` (the part's own coordinates) [mm]; a face that
    /// goes all the way round starts there. `to` unset: to its other end.
    double from = 0.0;
    std::optional<double> to;
    Vec3 start = Vec3::Zero();

    bool operator==(const SoftJawWall&) const = default;
};

/// How a setup's vise with soft jaws has them cut to the part (DL-0145).
struct SoftJaws {
    double gap = 0.0;       ///< Between the jaws while they are cut [mm].
    double clearance = 0.0; ///< All round the part [mm].
    double relief = 0.0;    ///< The cutter diameter inside corners are relieved for [mm]; 0: sharp.
    /// The fixed jaw's wall has the part's own size at these, whatever the clearance (#578).
    std::vector<SoftJawStop> stops;
    /// The corners the user changed; the others follow `relief` (#578).
    std::vector<SoftJawRelief> reliefs;
    std::vector<SoftJawWall> walls; ///< The walls the user relieved (#578).
    /// Faces of the part that are no stops, where the fixed jaw stays solid behind an overhang as
    /// at a stop with SoftJawStop::keepSolid (#578).
    std::vector<ShapeRef> solid;
    bool flat = false; ///< The moving jaw is cut straight across, not to the part's shape (#578).
    /// The finished jaws (a model with ModelEntry::softJaws). Unset: not generated, and the vise
    /// closes on the stock as any other.
    std::optional<Uuid> model;
    /// Their blanks' model and the setup that cuts them, for generating again, also when the
    /// finished jaws were deleted. Unset: none (deleted too).
    std::optional<Uuid> blanks;
    std::optional<Uuid> cutIn;

    bool operator==(const SoftJaws&) const = default;
};

/// A workholding template holding a setup's stock (DL-0035). The workholding's up (out of it,
/// towards the stock) lies along `up`, one of the stock's axes (Setup::stockAxes, DL-0103; "WCS"
/// below reads as them: they were the WCS axes before, DL-0100); the stock's axes are the holding
/// frame's (holdingFrame, Workholding.hpp) turned by `rotation` about `up` onto the holding's
/// (jaws: their closing direction); the moving members close on it and the workholding is placed
/// around it.
struct SetupWorkholding {
    Uuid templateId;     ///< In Project::workholdings.
    std::string holding; ///< A stock holding of the template; empty = its first.
    JawSetting jaws = JawSetting::OnStock;
    double opening = 0.0; ///< JawSetting::Opening [mm].
    /// How far the stock reaches below the jaw tops [mm]; unset = the holding's. With parallels
    /// chosen it is worked out and kept here (settleParallels): read it by gripDepthInUse.
    std::optional<double> gripDepth;
    /// A vise that takes parallels (DL-0144): the height of the two under the stock [mm], 0 = none,
    /// the stock sits on the bed. Unset: not chosen (a setup from before the vise took them), the
    /// grip depth holds.
    std::optional<double> parallelHeight;
    double parallelThickness = 0.0;   ///< Their thickness [mm]; 0 = not chosen.
    std::optional<SoftJaws> softJaws; ///< A vise with soft jaws; Document keeps it set for one.
    /// The setup cuts this vise's own soft jaws (this model): its stock is their blanks, and the
    /// vise stands where they are, open to their gap.
    std::optional<Uuid> cutsJaws;
    /// The workholding's up in the WCS: one of its axes (+X, -X, +Y, -Y, +Z, -Z). +Z: standing
    /// on a table under the spindle; along X: on a 4th axis's faceplate turning about WCS X
    /// (DL-0100). Lathes keep +Z (their spindle axis).
    Vec3 up = Vec3::UnitZ();
    int rotation = 0;   ///< Degrees about `up`: 0, 90, 180 or 270.
    double shift = 0.0; ///< The stock moved along the jaws (Y of the holding) [mm].
    /// Travel of members the holding does not close [mm]; missing ones stay as modelled.
    std::map<std::string, double> travel;
    /// A chuck with a jaw mount (DL-0069): the jaw set on its master jaws (in
    /// Project::workholdings); unset: the chuck's own jaws.
    std::optional<Uuid> jawSet;
    std::string jawOption; ///< The set's option by name; empty: its first.
    GripSide grip = GripSide::Outside;
    std::string step; ///< The step that grips; empty: the first that grips the way `grip` says.
    /// A jaw set: how far the stock's held end stands out from the step's stop face (soft jaws:
    /// from the bore's floor) [mm]; 0: against it. Negative (hard jaws): that far in past the
    /// stop, deeper into the jaws and the chuck, as far as their shape lets it (DL-0069).
    double stopOffset = 0.0;
    std::optional<SoftBore> softBore; ///< A soft jaw set: bored to fit.

    bool operator==(const SetupWorkholding&) const = default;
};

/// The point of a setup's work that its placement puts on the machine (DL-0102).
enum class MountPoint {
    WcsOrigin,        ///< The setup's WCS origin.
    WorkholdingDatum, ///< The workholding's mount datum, posed around the stock (DL-0035).
    Picked,           ///< SetupPlacement::workPoint, a point picked on the work.
    WorkholdingBox,   ///< A point of the box of the workholding and fixtures (WCS axes).
    StockBox,         ///< A point of the stock's box (WCS axes).
    PartBox,          ///< A point of the part's box (WCS axes).
};
std::string_view toString(MountPoint point) noexcept;
std::optional<MountPoint> parseMountPoint(std::string_view text) noexcept;

/// Where a setup's work (its WCS with the stock, part, fixtures and workholding) sits on its
/// machine (DL-0037, DL-0102): carried by a machine axis, with a point of the work (`mountPoint`)
/// at a point of the machine, both at machine zero. The work's axes are the project frame's
/// turned by `rotation`, then seated by `seat` (the work's up onto the face it was put on) onto
/// the machine's (both 0 = the part upright, as modelled). Setups without one use
/// defaultPlacement (PostSetup.hpp).
struct SetupPlacement {
    std::string carrier;        ///< The machine axis that carries the work; empty = the base.
    Vec3 target = Vec3::Zero(); ///< Machine point, model frame at machine zero [mm].
    std::string targetOn;       ///< What it was put on, as shown; empty = typed.
    MountPoint mountPoint = MountPoint::WcsOrigin;
    /// MountPoint::Picked (and WcsOrigin, as set before mount points): the point of the work
    /// placed there, project frame; unset = the WCS origin.
    std::optional<Vec3> workPoint;
    std::string workPointOn; ///< What it was picked on, as shown.
    /// The box mount points: per stock axis (Setup::stockAxes, DL-0103), the box's min (0), centre
    /// (1) or max (2).
    std::array<int, 3> mountBox{1, 1, 0};
    Vec3 offset = Vec3::Zero(); ///< Moves the work from the target, model frame [mm].
    /// Turns the work about the project's X, then Y, then Z, before it is seated [deg].
    Vec3 rotation = Vec3::Zero();
    /// Seats the work on the face it was put on: turns about machine X, then Y, then Z that take
    /// the work's up (its workholding's, else the WCS Z) out of that face [deg].
    Vec3 seat = Vec3::Zero();

    /// The mount point is worked out from the setup's workholding, stock or part
    /// (withPlacedWorkholding).
    bool resolvedFromWork() const noexcept {
        return mountPoint != MountPoint::WcsOrigin && mountPoint != MountPoint::Picked;
    }
    bool operator==(const SetupPlacement&) const = default;
};

/// Where an operation height is measured from (WCS Z).
enum class HeightRef {
    Default, ///< The operation type's default (defaultHeights); files of earlier versions.
    StockTop,
    StockBottom,
    PartTop,
    PartBottom,
    Geometry,  ///< The operation's selected faces: the highest (top) or lowest (bottom).
    Origin,    ///< WCS Z0.
    Clearance, ///< The operation's clearance height.
    Retract,   ///< The operation's retract height.
    TopHeight, ///< The operation's top height.
    Picked,    ///< A face or edge picked for this height: the Z of its centre.
    HoleTop,   ///< Each hole's own top (the Top height of hole operations, their R plane).
    /// Each hole's own bottom, as deep as the hole goes (a boss's foot): the Bottom height of
    /// hole operations, per hole.
    HoleBottom,
};
std::string_view toString(HeightRef ref) noexcept;
std::optional<HeightRef> parseHeightRef(std::string_view text) noexcept;

/// An operation height: a reference plus an offset along WCS Z [mm].
struct HeightSetting {
    HeightRef from = HeightRef::Default;
    double offset = 0.0;
    std::optional<ShapeRef> shape; ///< With HeightRef::Picked.

    bool isDefault() const noexcept { return from == HeightRef::Default; }
    bool operator==(const HeightSetting&) const = default;
};

/// The heights of an operation. New operations start with defaultHeights(); a Default setting
/// (files of earlier versions) means that value.
struct OperationHeights {
    HeightSetting clearance; ///< Rapid level between regions and operations.
    HeightSetting retract;   ///< Rapid level within the operation.
    HeightSetting feed;      ///< Where feed moves start (the R plane of hole cycles).
    HeightSetting top;       ///< Top of the material the operation cuts.
    HeightSetting bottom;    ///< Final depth.

    bool isDefault() const noexcept {
        return clearance.isDefault() && retract.isDefault() && feed.isDefault() &&
               top.isDefault() && bottom.isDefault();
    }
    bool operator==(const OperationHeights&) const = default;
};

/// Where a limit along the rotary axis is measured from (DL-0108). The Back is the end at the
/// workholding (a 4th axis's chuck or faceplate, a lathe's chuck), the Front the free end, towards
/// a tailstock (axialDirection).
enum class LimitRef {
    PartFront,
    PartBack,
    StockFront,
    StockBack,
    Workholding, ///< The setup's workholding: its face towards the part (jaws included).
    Origin,      ///< WCS zero along the axis.
    Picked,      ///< A face or edge picked for this limit: its centre along the axis.
};
std::string_view toString(LimitRef ref) noexcept;
std::optional<LimitRef> parseLimitRef(std::string_view text) noexcept;

/// What the tool does at a limit along the rotary axis (DL-0108).
enum class LimitEnd {
    Open, ///< What reaches the limit is open there: the tool runs out past it.
    Stop, ///< The tool's edge stays inside the limit.
};
std::string_view toString(LimitEnd end) noexcept;
std::optional<LimitEnd> parseLimitEnd(std::string_view text) noexcept;

/// A limit along the rotary axis: a reference plus an offset [mm], positive into the range
/// (towards the other limit), negative out past the reference.
struct LimitSetting {
    LimitRef from = LimitRef::PartFront;
    double offset = 0.0;
    std::optional<ShapeRef> shape; ///< With LimitRef::Picked.
    LimitEnd end = LimitEnd::Open;

    bool operator==(const LimitSetting&) const = default;
};

/// Front and Back limits of an operation along the rotary axis (DL-0108; usesAxialLimits). A
/// default-constructed one is the part's ends, open: the whole part, as operations of files
/// without limits had it. New operations start with newOperationLimits().
struct OperationLimits {
    LimitSetting front{LimitRef::PartFront};
    LimitSetting back{LimitRef::PartBack};

    bool isDefault() const noexcept { return *this == OperationLimits{}; }
    bool operator==(const OperationLimits&) const = default;
};

/// Values of the operation's cutting preset changed for this operation only (unset = the
/// preset's value). The preset stays the source of everything else.
struct PresetOverrides {
    std::optional<double> surfaceSpeed;   ///< vc [mm/s]
    std::optional<double> feedPerTooth;   ///< fz [mm] (feed per revolution for inserts)
    std::optional<double> axialDepth;     ///< ap [mm]
    std::optional<double> radialDepth;    ///< ae [mm]
    std::optional<double> plungeFeed;     ///< Plunge feed rate [mm/s].
    std::optional<double> rampFeed;       ///< Ramp and helix feed rate [mm/s].
    std::optional<double> leadFeed;       ///< Lead-in and lead-out feed rate [mm/s].
    std::optional<double> linkFeed;       ///< 3D roughing's links at depth [mm/s] (#331).
    std::optional<double> partOffEndFeed; ///< Feed per revolution over a part-off's end [mm].
    std::optional<double> leadFeedPerRev; ///< Feed per revolution of turning's lead moves [mm].
    std::optional<double> pullFeed;       ///< A bar pull's feed rate [mm/s].
    /// The operation's coolant (DL-0116): a basic coolant or a set of them, one of its setup's
    /// machine's options.
    std::optional<tooling::CoolantSet> coolant;

    bool empty() const noexcept {
        return !surfaceSpeed && !feedPerTooth && !axialDepth && !radialDepth && !plungeFeed &&
               !rampFeed && !leadFeed && !linkFeed && !partOffEndFeed && !leadFeedPerRev &&
               !pullFeed && !coolant;
    }
    /// The preset with these values applied.
    tooling::CuttingPreset appliedTo(const tooling::CuttingPreset& preset) const;
    bool operator==(const PresetOverrides&) const = default;
};

/// An operation's orientation as three turns [rad] of the setup's WCS (DL-0105): Tilt about
/// the WCS X, then Lean about the tilted Y, then Spin about the new tool axis (R = Rx(tilt)
/// Ry(lean) Rz(spin)). Read from a rotation, Lean is within [-pi/2, pi/2] and Tilt and Spin
/// within (-pi, pi]; a tool axis in the WCS's YZ plane (a 4th axis about X) is a Tilt alone.
struct OrientationAngles {
    double tilt = 0.0;
    double lean = 0.0;
    double spin = 0.0;

    bool operator==(const OrientationAngles&) const = default;
};

/// A tool orientation of an operation's own (positional, 3+2 machining within a setup): a
/// rotation of the setup's WCS about its origin, never a move of it (DL-0105). The operation is
/// generated in the turned WCS, whose Z axis is the tool axis and whose X and Y are the
/// operation's X and Y; its heights are measured along it. When posted, the machine's rotary
/// axes index to it before the operation (docs/design-log/0036).
struct ToolOrientation {
    Vec3 xAxis = Vec3::UnitX(); ///< The operation's X, in the setup's WCS.
    Vec3 zAxis = Vec3::UnitZ(); ///< The tool axis, in the setup's WCS.
    /// 0: positions are relative to the setup's work offset, measured at the setup's WCS origin
    /// with the table at the setup's index, through the table centre (where the setup's
    /// placement puts the work relative to it, where the rotary axes meet). 1..: a work offset of
    /// its own (as Setup::workOffset), measured at the setup's WCS origin with the rotary axes at
    /// this orientation.
    int workOffset = 0;

    /// The turned WCS as a frame in the setup's WCS: these axes, at the WCS origin.
    Frame frame() const { return Frame{Vec3::Zero(), xAxis, zAxis}; }
    /// The orientation of the given turns (and work offset).
    static ToolOrientation fromAngles(const OrientationAngles& angles, int workOffset = 0);
    /// Its turns. Throws Error(InvalidArgument) for zero or parallel axes.
    OrientationAngles angles() const;

    bool operator==(const ToolOrientation&) const = default;
};

struct Operation {
    Uuid id = Uuid::generate();
    std::string name;
    std::string type; ///< Strategy id, e.g. "facing", "pocket2d", "contour2d", "drill".
    bool enabled = true;
    std::optional<Uuid> toolId;   ///< Tool in Project::tools.
    std::optional<Uuid> presetId; ///< Cutting preset of that tool.
    std::vector<ShapeRef> geometry;
    Json parameters = Json::object(); ///< Strategy parameters; schema owned by the strategy.
    OperationHeights heights;
    OperationLimits limits; ///< Along the rotary axis (usesAxialLimits types).
    PresetOverrides presetOverrides;
    /// Where the toolpath should start (2D contour: the lead-in goes in at the loop point
    /// nearest to this vertex or vertical edge, seen from above).
    std::optional<ShapeRef> startPoint;
    /// Unset: the setup's WCS is the operation's frame (its Z the tool axis), as before.
    std::optional<ToolOrientation> orientation;
    /// The sketch in Project::sketches whose closed profiles are the machining boundary while the
    /// boundary parameter is "sketch" (DL-0105).
    std::optional<Uuid> boundarySketch;
    std::string comment;
    /// The folder of Setup::folders it is in (#194); unset: the setup's top level.
    std::optional<Uuid> folder;
    /// Formulas of its numeric fields (issue #191), by field key (OperationField in Formulas.hpp:
    /// a parameter's key, "preset_overrides.<field>", "heights.<height>", "limits.<limit>"). The
    /// values stay where they are and are what everything reads; the document sets them from
    /// these (applyFormulas).
    std::map<std::string, std::string> formulas;

    bool operator==(const Operation&) const = default;
};

/// The frame an operation is generated in, in the setup's WCS (identity without an
/// orientation of its own).
Transform3 operationFrame(const Operation& op);

/// The allowance of the default clearance and retract heights: 0.2" [mm].
inline constexpr double kDefaultHeightAllowance = 5.08;

/// Whether an operation type cuts between a top and a bottom height (the hole operations take
/// their depths from the holes, turning and multi-axis operations from the part).
bool usesTopAndBottom(std::string_view type) noexcept;
/// Whether an operation type drills, taps, threads or bores holes.
bool isHoleOperation(std::string_view type) noexcept;
/// Whether a hole operation type goes down to a Bottom height measured per hole, from each
/// hole's top or bottom or at one height for all (drilling, tapping, boring, thread milling).
bool usesHoleBottom(std::string_view type) noexcept;
/// Whether an operation type has a Top height of its holes (every hole operation, DL-0135): by
/// default each hole's own, for boring the highest of its selected holes (#473).
bool usesHoleTop(std::string_view type) noexcept;
/// Whether an operation type cuts between Front and Back limits along the rotary axis
/// (OperationLimits): the wrapped pocket and contour, and multi-axis finishing.
bool usesAxialLimits(std::string_view type) noexcept;
/// The operation type of an NC insert (issue #247, DL-0122): an optional stop, a program stop, a
/// dwell, a comment or raw G-code put into the program between operations. It has no tool, no
/// geometry and no motion.
inline constexpr std::string_view kNcInsertType = "nc_insert";
/// Whether an operation type is an NC insert (kNcInsertType).
inline bool isNcInsert(std::string_view type) noexcept {
    return type == kNcInsertType;
}

/// The heights an operation of `op.type` starts with: clearance 0.2" above the retract height,
/// retract 0.2" above the stock top, feed at the retract height (hole operations: 2 mm above
/// their top), top at the stock top for roughing, the part top for finishing and each hole's top
/// for hole operations (boring: the highest of them), bottom at the
/// part bottom (the selected geometry where the operation cuts down to it, the part top for
/// facing, each hole's bottom for hole operations).
OperationHeights defaultHeights(const Operation& op);
/// The operation's heights with every Default setting replaced by its defaultHeights() value.
OperationHeights effectiveHeights(const Operation& op);

struct Setup;
/// The limits a new operation of `type` starts with (DL-0108): the Front at the front of the part,
/// open; the Back the setup's fixture clearance in from its workholding's face, else at the back
/// of the stock, stopping at the tool's edge. Default limits for types without them.
OperationLimits newOperationLimits(const Setup& setup, std::string_view type);

/// A face or edge picked to give a WCS axis (WcsOrientation), or the axis as it was when it was
/// flipped without a pick (`current`, flipAxis).
struct AxisPick {
    std::string label;              ///< What was picked, as shown.
    std::optional<ShapeRef> shape;  ///< On the part or a fixture model (shown selected).
    Vec3 direction = Vec3::UnitZ(); ///< The direction it gave, project frame (unit).
    bool flip = false;              ///< The axis runs the other way.
    /// Nothing was picked: `direction` is the axis as it was when Flip was set (flipAxis), kept so
    /// that working the axes out again does not flip it again. Not a workholding pick, which has
    /// no `shape` either.
    bool current = false;

    bool operator==(const AxisPick&) const = default;
};

enum class OrientationMode {
    Default, ///< The part's own axes (the project frame's).
    XZ,      ///< Z from a picked face or edge, X from another, square to it.
    YZ,      ///< Z from a picked face or edge, Y from another, square to it.
};

/// How the setup's WCS axes were chosen (the setup page's Part orientation). The axes are in
/// Setup::wcs; picks are worked out when made (a direction on the workholding depends on how the
/// WCS turns it, so it is not followed).
struct WcsOrientation {
    OrientationMode mode = OrientationMode::Default;
    std::optional<AxisPick> first; ///< X (XZ) or Y (YZ).
    std::optional<AxisPick> z;

    bool operator==(const WcsOrientation&) const = default;
};

/// What the setup's WCS origin is measured from.
enum class OriginFrom {
    StockBox,
    PartBox,
    FixtureBox, ///< The setup's fixture models and its workholding, together.
    Point,      ///< A picked circle's centre, face's centre or vertex.
};

/// Where the setup's WCS origin is (the setup page's Origin from): a point of the stock's, the
/// part's or the fixtures' box along the WCS axes, or a picked point of the part, a fixture
/// model or the workholding, moved by an offset along the WCS axes. Document::modify keeps
/// Setup::wcs.origin there after every change, so it follows the stock, the part and the
/// workholding.
struct WcsOrigin {
    OriginFrom from = OriginFrom::StockBox;
    std::array<int, 3> box{1, 1, 2}; ///< Boxes: per WCS axis 0 = min, 1 = middle, 2 = max.
    std::optional<ShapeRef> point;   ///< Point: on the part or a fixture model.
    /// Point: picked on the workholding (moves with its member).
    std::optional<WorkholdingDatum> workholdingPoint;
    std::string label;          ///< Point: what was picked, as shown.
    Vec3 offset = Vec3::Zero(); ///< From the reference, along the WCS axes [mm].

    bool operator==(const WcsOrigin&) const = default;
};

/// The axes of a setup's stock in the project frame (DL-0103): what the stock is placed on the
/// part along (Stock), the workholding around the stock (SetupWorkholding::up) and the box points
/// of the placement on the machine (SetupPlacement::mountBox). The WCS is not in this chain:
/// turning it moves none of them.
struct StockAxes {
    Vec3 x = Vec3::UnitX(); ///< Unit, square to `z`.
    Vec3 z = Vec3::UnitZ(); ///< Unit.
    /// How they were chosen (the setup page's Stock axes): the part's own, or from picks on the
    /// part or a fixture model. Unset: as set (the WCS axes of a file of an earlier version).
    std::optional<WcsOrientation> from;

    Vec3 y() const { return z.cross(x); }
    /// The axes as columns (x, y, z): stock coordinates -> project frame.
    Mat3 matrix() const;
    bool operator==(const StockAxes&) const = default;
};

/// The post processor a setup is posted with (DL-0039): a built-in post or one the project
/// carries (Project::posts), by its manifest id.
struct PostChoice {
    std::string id;
    bool inProject = false; ///< One of Project::posts rather than a built-in post.

    bool operator==(const PostChoice&) const = default;
};

/// A post processor the project carries: a copy of a user's post file, so the project posts the
/// same anywhere (as Project::machines do for machines).
struct ProjectPost {
    std::string file;   ///< The name of the file it was copied from ("my-vmc.js").
    std::string source; ///< The JavaScript module.

    bool operator==(const ProjectPost&) const = default;
};

/// A placeholder of a snippet (DL-0122): written `{key}` in its text and filled in per insert.
struct SnippetParameter {
    std::string key;          ///< [A-Za-z_][A-Za-z0-9_]*
    std::string label;        ///< Shown on the insert's page.
    bool number = false;      ///< A number (checked as one), else any text.
    std::string defaultValue; ///< As typed; what an insert that does not set it writes.

    bool operator==(const SnippetParameter&) const = default;
};

/// A piece of G-code kept for NC inserts "from template" (DL-0122): in the user's snippet library
/// (a folder of files, one per snippet), and copied into the project when an insert uses it, so
/// the project posts the same anywhere (as Project::posts do).
struct Snippet {
    /// Its file name in the library without ".json": lower-case letters, digits, '-' and '_'.
    std::string id;
    std::string name;
    std::string description;
    std::string text; ///< The G-code, one block per line, with its placeholders.
    std::vector<SnippetParameter> parameters;
    /// When it was last saved in the library (ISO 8601 UTC): a project's copy is out of date
    /// when the library's is later.
    std::string modified;

    bool operator==(const Snippet&) const = default;
};

/// A point of a fitting's model with a direction there, picked on its B-rep or typed.
struct FittingPoint {
    Vec3 point = Vec3::Zero();
    Vec3 direction = Vec3::UnitZ();
    std::string on; ///< What it was picked on, as shown; empty = typed.

    bool operator==(const FittingPoint&) const = default;
};

/// What is fitted to a lathe for a job, from the user's library (DL-0068; LatheFitting.hpp). A STEP
/// model and how it goes on.
struct LatheFitting {
    enum class Kind {
        Block,  ///< A tooling block on a turret's station.
        Centre, ///< A centre in the tailstock's quill.
    };
    Uuid id = Uuid::generate();
    std::string name;
    std::string description;
    Kind kind = Kind::Block;
    std::string sha256; ///< Its STEP file, its exact geometry.
    std::uint32_t colour = 0x7C8690;
    /// Block: where it seats on the station, the direction out of the turret. Centre: where it sits
    /// in the quill, the direction towards the tip.
    FittingPoint seat;
    double seatTurn = 0.0; ///< Block: turned about the seat, when the points do not say [deg].
    /// Block: on the tool's centre line at its mouth, the direction towards the tool's tip, at the
    /// height of the tip. Centre: its tip.
    FittingPoint mount;
    double overhang = 30.0; ///< Block: how far the tip stands beyond `mount`, unless a setup says.
    /// Block: what it holds, a square shank (a turning tool's), a round one (a boring bar's, a
    /// drill's) or both.
    enum class Takes { Square, Round, Both };
    Takes takes = Takes::Square;
    /// Block: the sizes it says it takes [mm]; one it does not say is not compared. A square slot
    /// takes its own size; a bore is the largest round shank it takes, a smaller one going in
    /// through a collet or sleeve (a milling unit's, a boring holder's).
    std::optional<double> squareShank;
    std::optional<double> roundBar;
    /// Block: a driven (live) tool holder, a milling unit that turns its tool; else a static
    /// holder, whose tool stands still. A tool in the other kind of holder is reported.
    bool driven = false;
    /// How it goes on, by name: a block's kind of mount ("VDI 40", "BMT 55"), a centre's interface
    /// with the quill ("MT 4"). Matched against the machine's (machine::sameMountName); empty: it
    /// does not say.
    std::string mountType;

    bool takesSquare() const noexcept { return takes != Takes::Round; }
    bool takesRound() const noexcept { return takes != Takes::Square; }

    /// Problems as sentences (empty = usable).
    std::vector<std::string> validate() const;
    bool operator==(const LatheFitting&) const = default;
};

/// A lathe's tailstock centre on the spindle axis, in the setup's WCS (DL-0052).
struct LatheTailstock {
    double tipZ = 0.0; ///< Where its point is: in the part's centre hole.
    double centreDiameter = 20.0;
    double centreAngle = 60.0 * kPi / 180.0; ///< Included angle of the centre [rad].
    double quillDiameter = 45.0;
    double quillLength = 80.0;
    /// The model of the centre fitted, in Project::fittings; unset: a plain cone of the sizes
    /// above. Its tip goes at tipZ, and the quill starts where it seats.
    std::optional<Uuid> centre;

    bool operator==(const LatheTailstock&) const = default;
};

/// A lathe's steady rest around the work, in the setup's WCS (DL-0052).
struct LatheSteadyRest {
    double z = 0.0;            ///< The middle of its jaws.
    double width = 25.0;       ///< Along Z.
    double gripDiameter = 0.0; ///< What its jaws close on; 0 = the stock there.
    double outerDiameter = 150.0;

    bool operator==(const LatheSteadyRest&) const = default;
};

/// A tool in a lathe's turret beyond what the operations say (DL-0067): one that rides along
/// without being used, or how one sits there. A tool's station is its number.
struct TurretEntry {
    Uuid tool;
    std::optional<bool> across; ///< Across the spindle or along it; unset: by the kind of tool.
    /// Its tip from the turret's centre: (towards the spindle, along Z) [mm]; unset: where the
    /// machine's turret has such a tool.
    std::optional<Vec2> tip;
    /// How far its tip stands beyond the block's tool mount; unset: as the block says.
    std::optional<double> overhang;

    bool operator==(const TurretEntry&) const = default;
};

/// The tooling block on a turret's station, in Project::fittings (DL-0068).
struct StationBlock {
    int station = 1;
    Uuid block;

    bool operator==(const StationBlock&) const = default;
};

/// Toolpath patterns (#220, DL-0121): a pattern folder machines its operations at every
/// instance of a linear or circular pattern.
enum class PatternKind { Linear, Circular };
std::string_view toString(PatternKind kind) noexcept;
std::optional<PatternKind> parsePatternKind(std::string_view text) noexcept;

/// What a direction's spacing is: between neighbouring instances, or from the first instance to
/// the last (CAD patterns' "spacing" and "extent").
enum class PatternSpacing { Between, Total };
std::string_view toString(PatternSpacing spacing) noexcept;
std::optional<PatternSpacing> parsePatternSpacing(std::string_view text) noexcept;

/// The order the instances are machined in: each operation at every instance, then the next
/// operation (fewer tool changes); or every operation at an instance, then the next instance.
enum class PatternOrder { ByOperation, ByInstance };
std::string_view toString(PatternOrder order) noexcept;
std::optional<PatternOrder> parsePatternOrder(std::string_view text) noexcept;

/// Where a linear pattern's direction comes from: a WCS axis or a picked edge or face.
enum class PatternAxis { X, Y, Z, Picked };
std::string_view toString(PatternAxis axis) noexcept;
std::optional<PatternAxis> parsePatternAxis(std::string_view text) noexcept;

/// The axis a circular pattern turns about: the setup's WCS Z through a centre point, the
/// rotary axis of a 4th-axis mill (the WCS X axis through the WCS origin), or the axis of a
/// picked cylindrical face or circular edge.
enum class CircularAxis { SetupZ, Rotary, Picked };
std::string_view toString(CircularAxis axis) noexcept;
std::optional<CircularAxis> parseCircularAxis(std::string_view text) noexcept;

/// One direction of a linear pattern.
struct PatternDirection {
    PatternAxis axis = PatternAxis::X;
    /// With PatternAxis::Picked: a straight edge (its direction) or a planar face (its normal).
    std::optional<ShapeRef> shape;
    bool flip = false;     ///< The other way along the axis or the picked edge or face.
    int count = 2;         ///< Instances along it, the first included (1: none but the first).
    double spacing = 10.0; ///< [mm] Between neighbours, or first to last (`spacingIs`).
    PatternSpacing spacingIs = PatternSpacing::Between;

    bool operator==(const PatternDirection&) const = default;
};

/// A pattern folder's pattern (DL-0121). Instance 1 is the operations as they are and is always
/// machined; the others are copies of their toolpaths, moved. Linear instances are numbered
/// along direction 1 first: instance i + j * count1 + 1 is i steps along direction 1 and j along
/// direction 2 (from 0). Circular instance k + 1 is turned k steps.
struct OperationPattern {
    PatternKind kind = PatternKind::Linear;
    // Linear.
    PatternDirection first;
    std::optional<PatternDirection> second; ///< Unset: one direction.
    // Circular.
    CircularAxis axis = CircularAxis::SetupZ;
    Vec3 centre = Vec3::Zero();        ///< SetupZ: the point the axis goes through (WCS) [mm].
    std::optional<ShapeRef> axisShape; ///< Picked: a cylindrical face or a circular edge.
    int count = 4;
    /// [deg] With equalSpacing the total angle (360: all round, count steps of 360 / count;
    /// less: first to last), else the angle between neighbouring instances.
    double angle = 360.0;
    bool equalSpacing = true;
    /// Seen from the axis's positive end looking back along it (from above for the setup's Z).
    bool clockwise = false;
    // Both.
    std::vector<int> skip; ///< Instances (2, 3, ...) not machined.
    PatternOrder order = PatternOrder::ByOperation;

    bool operator==(const OperationPattern&) const = default;
};

/// A folder of a setup's operations in the project tree (#194). Folders only group the setup's
/// operations: Setup::operations stays the order they are machined, generated, simulated and
/// posted in, and the operations of a folder (with those of the folders in it) follow one
/// another there (normalizeFolders, Folders.hpp). A pattern folder (#220) machines them at
/// every instance of its pattern (Patterns.hpp).
struct OperationFolder {
    Uuid id = Uuid::generate();
    std::string name;
    std::optional<Uuid> parent; ///< The folder it is in; unset: the setup's top level.
    /// While it holds no operation: the operation or folder of its parent it is shown in front
    /// of; unset (or not there): at the end of its parent. A folder with operations is where
    /// its first operation is.
    std::optional<Uuid> before;
    std::optional<OperationPattern> pattern; ///< Unset: a plain folder.

    bool operator==(const OperationFolder&) const = default;
};

struct Setup {
    Uuid id = Uuid::generate();
    std::string name;
    std::optional<Uuid> modelId;
    Frame wcs; ///< Work coordinate system in the project frame.
    /// How the WCS axes were chosen; unset: as set (files of earlier versions).
    std::optional<WcsOrientation> orientation;
    /// Where the WCS origin is kept; unset: wcs.origin as set (files of earlier versions).
    std::optional<WcsOrigin> originFrom;
    int workOffset = 1; ///< 1 = G54 ... 6 = G59; higher values are extended offsets.
    Stock stock;
    /// `stock` worked out. Unset: not yet (a project not made through a Document), or it cannot be.
    std::optional<WorkedOutStock> workedOut;
    /// The stock's axes (DL-0103). Unset: the WCS axes, as before them (lathes, whose stock lies
    /// on the spindle axis, the WCS Z; projects not made through a Document). Document keeps a
    /// mill setup's set (keepStockAxes, Wcs.hpp).
    std::optional<StockAxes> stockAxes;
    /// Kept for files of earlier versions; operations now set their own heights.
    double clearanceHeight = 10.0; ///< Above WCS Z0 [mm].
    double retractHeight = 5.0;    ///< Above WCS Z0 [mm].
    /// Models (in Project::models, placed like the part) that hold the part in this setup: vises,
    /// clamps, plates. Milling toolpaths keep the tool and its holder clear of them.
    std::vector<Uuid> fixtures;
    double fixtureClearance = 1.0; ///< Closest approach of the tool and holder to them [mm].
    /// A vise from Project::workholdings placed around the stock; kept clear of like a fixture.
    std::optional<SetupWorkholding> workholding;
    std::optional<LatheTailstock> tailstock;   ///< Lathes: kept clear of like a fixture.
    std::optional<LatheSteadyRest> steadyRest; ///< Lathes: kept clear of like a fixture.
    std::vector<TurretEntry> turret;           ///< Lathes with a layout: see TurretEntry.
    /// Lathes with a layout: the blocks on its stations. Others hold their tools as the machine's
    /// turret has it.
    std::vector<StationBlock> turretBlocks;
    std::string machine; ///< Machine id: a project machine or a built-in (empty = 3-axis VMC).
    /// Where the work sits on the machine; unset = defaultPlacement (PostSetup.hpp).
    std::optional<SetupPlacement> placement;
    /// The post it is posted with; unset: the machine's (document::postFor).
    std::optional<PostChoice> post;
    /// Values of the post's options: {"program": {id: value}, "operations": {operation id:
    /// {id: value}}}. Options left out take the post's defaults, which the editors show.
    Json postOptions = Json::object();
    std::vector<Operation> operations;
    /// Folders of its operations in the project tree (Operation::folder), in no particular order.
    std::vector<OperationFolder> folders;
    /// Formulas of its numeric fields (DL-0126), by field key (setupFormulaFields, Formulas.hpp).
    /// A field's value is what its formula computed, kept where the value always is.
    std::map<std::string, std::string> formulas;

    bool operator==(const Setup&) const = default;
};

/// What a characteristic of an inspection plan measures (DL-0124).
enum class MeasurementType { Diameter, Radius, Distance, Angle, Note };

/// How a characteristic's tolerance is given (DL-0124).
enum class ToleranceForm {
    Symmetric,  ///< nominal ± plus.
    Deviations, ///< nominal + upper and nominal + lower (signed deviations).
    Limits,     ///< lower and upper are the limits themselves.
};

struct CharacteristicTolerance {
    ToleranceForm form = ToleranceForm::Symmetric;
    double plus = 0.0;  ///< Symmetric: the deviation either way.
    double upper = 0.0; ///< Deviations: the upper deviation; Limits: the upper limit.
    double lower = 0.0; ///< Deviations: the lower deviation; Limits: the lower limit.

    bool operator==(const CharacteristicTolerance&) const = default;
};

/// One line of an inspection plan (DL-0124): a size or check on features of the model.
struct Characteristic {
    Uuid id = Uuid::generate();
    int number = 1; ///< Its balloon number (from 1); several may share one.
    MeasurementType type = MeasurementType::Diameter;
    std::vector<ShapeRef> features; ///< At most two (DL-0005 references).
    /// [mm], degrees for an angle: from the model when the features are picked, then as typed.
    double nominal = 0.0;
    CharacteristicTolerance tolerance;
    std::string method; ///< How it is measured: a gauge, what to look at.

    bool operator==(const Characteristic&) const = default;
};

/// A part's value for one characteristic: a number, or for a note accepted or not.
struct MeasuredValue {
    Uuid characteristic;
    std::optional<double> value; ///< [mm], degrees for an angle.
    std::optional<bool> accepted;

    bool operator==(const MeasuredValue&) const = default;
};

/// A part measured against the plan (DL-0124).
struct InspectedPart {
    Uuid id = Uuid::generate();
    std::string serial;    ///< The part or serial number.
    std::string date;      ///< yyyy-mm-dd
    std::string inspector; ///< Who measured it.
    std::vector<MeasuredValue> values;

    bool operator==(const InspectedPart&) const = default;
};

/// The project's inspection plan and the parts measured against it (DL-0124).
struct Inspection {
    std::vector<Characteristic> characteristics;
    std::vector<InspectedPart> parts;

    bool empty() const noexcept { return characteristics.empty() && parts.empty(); }
    const Characteristic* findCharacteristic(const Uuid& id) const;
    bool operator==(const Inspection&) const = default;
};

/// A project variable (issue #302): a name the formulas use after '#', and its value as typed,
/// read like a constant in a formula: a number in the project's display unit, or with a length
/// unit right after it ("0.2mm", "0.01in").
struct ProjectVariable {
    std::string name; ///< Without '#', lower case.
    std::string value;
    /// Its formula (DL-0126); empty: none. With one, `value` is what it computed, a plain number.
    std::string formula;

    bool operator==(const ProjectVariable&) const = default;
};

struct Project {
    Uuid id = Uuid::generate();
    std::string name = "Untitled";
    LengthUnit displayUnit = LengthUnit::Millimeter;
    std::string notes;
    /// The part, its material and who programmed it, as setup sheets show them (ADR-0012).
    std::string part;
    std::string material;
    std::string programmer;
    std::vector<ModelEntry> models;
    tooling::ToolLibrary tools;
    /// Custom machines (copies from the user's machine library), so the project opens anywhere.
    std::vector<machine::Machine> machines;
    /// Workholding templates the setups use (copies from the user's library).
    std::vector<WorkholdingTemplate> workholdings;
    /// Tooling blocks and tailstock centres the setups use (copies from the user's library).
    std::vector<LatheFitting> fittings;
    /// Post processors the setups use (copies of the user's post files, DL-0039).
    std::vector<ProjectPost> posts;
    /// Snippets the NC inserts use (copies from the user's snippet library, DL-0122).
    std::vector<Snippet> snippets;
    std::vector<Setup> setups;
    /// Boundary sketches (DL-0105), in the project frame.
    std::vector<Sketch> sketches;
    /// The inspection plan and the parts measured (DL-0124).
    Inspection inspection;
    /// Variables of the operations' formulas (issue #302), in the order they were made.
    std::vector<ProjectVariable> variables;

    const ModelEntry* findModel(const Uuid& id) const;
    const Sketch* findSketch(const Uuid& id) const;
    Sketch* findSketch(const Uuid& id);
    const Setup* findSetup(const Uuid& id) const;
    /// A project machine by id, or nullptr (built-ins are looked up with machine::builtinMachine).
    const machine::Machine* findMachine(std::string_view machineId) const;
    const WorkholdingTemplate* findWorkholding(const Uuid& id) const;
    const LatheFitting* findFitting(const Uuid& id) const;
    const Snippet* findSnippet(std::string_view id) const;
    Setup* findSetup(const Uuid& id);
    /// Finds an operation in any setup; also reports its setup.
    const Operation* findOperation(const Uuid& id, const Setup** setup = nullptr) const;
    Operation* findOperation(const Uuid& id, Setup** setup = nullptr);
    /// Moves an operation in front of position `index` of a setup's operations (counted before
    /// the move; past the end appends), possibly to another setup. False when the operation
    /// or the setup does not exist, or the order would not change.
    bool moveOperation(const Uuid& operationId, const Uuid& setupId, std::size_t index);

    /// Consistency problems as human-readable sentences (empty = consistent): duplicate ids,
    /// references to missing models, setups, tools or presets, invalid stock, FromSetup chains
    /// that are cyclic or refer to a later setup, plus tool library issues.
    std::vector<std::string> validate() const;

    bool operator==(const Project&) const = default;
};

/// Whether a setup holds the part with fixtures or a workholding (toolpaths keep clear of them).
bool hasFixtures(const Setup& setup) noexcept;

/// Whether a setup keeps the workholding of the setup its stock comes from (DL-0101).
bool linksWorkholding(const Setup& setup) noexcept;

/// The earlier setup whose workholding, jaws and fixtures a setup keeps (DL-0101): its stock's
/// source, which may keep its own source's in turn. Nullptr when it keeps none or the source is
/// not an earlier setup.
const Setup* workholdingSource(const Project& project, const Setup& setup);

/// Brings the linked setups (linksWorkholding) in step with their sources, earlier setups first:
/// their workholding and fixtures become the source's. A setup whose stock no longer comes from
/// an earlier setup keeps what it has, unlinked. A setup of `before` that did not link to the same
/// source (newly linked, or to another source) also takes the source's machine and placement,
/// placed by the same point of the work, so the clamped unit starts where the source has it; a
/// setup new since `before` keeps the machine and placement it was given.
void keepLinkedWorkholdings(Project& project, const Project* before = nullptr);

/// The setup's stock axes as columns (x, y, z) in the project frame: Setup::stockAxes, else the
/// WCS axes. Throws Error(InvalidArgument) when the frame they come from is degenerate.
Mat3 stockAxesOf(const Setup& setup);

/// Human-readable work offset, e.g. 1 -> "G54", 7 -> "G54.1 P1".
std::string workOffsetName(int workOffset);

/// The first of the bar pulls that end a setup's enabled operations (DL-0091), if it ends with
/// any: the part is as it comes off before it, and after it the bar is the next cycle's.
std::optional<Uuid> trailingBarPull(const Setup& setup);

/// Whether a setup of the project has the model as its stock (StockKind::Model, DL-0096).
bool isStockModel(const Project& project, const Uuid& modelId) noexcept;

} // namespace ocam::document
