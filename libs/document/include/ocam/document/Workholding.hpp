// SPDX-FileCopyrightText: OxCAM contributors
// SPDX-License-Identifier: GPL-3.0-or-later
//
// Workholding templates (DL-0035): fixtures made of STEP parts on a fixed base or on moving
// members (jaws, clamps), datums picked on them or defined from each other, and stock holdings
// that say where the stock sits (between jaws, on a dovetail, on a seat). A setup chooses a
// template and a holding; the members close on the stock and the template is placed around it.
//
// A template file (.ocamhold) is a zip archive:
//   workholding.json          the WorkholdingTemplate (format "oxcam.workholding")
//   bodies/<sha256>.step      the parts' STEP files, named by content hash
// Other entries are ignored when reading. Projects embed the templates their setups use
// (Project::workholdings) and the part files among their models.

#pragma once

#include "ocam/document/MachineImport.hpp"
#include "ocam/document/Project.hpp"
#include "ocam/document/Stock.hpp"

#include <ocam/cad/Model.hpp>
#include <ocam/foundation/Cancel.hpp>
#include <ocam/geom3d/Bounds.hpp>

#include <array>
#include <filesystem>
#include <functional>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace ocam::sim {
class Stock;
}

namespace ocam::document {

class Document;

/// 2: parts on members, datums, stock holdings (version 1 had bodies with jaw roles and one
/// datum frame; it migrates to a template that holds the stock the same way). 3: chucks and
/// collets (HoldingKind::Chuck). 4: jaw mounts on chucks and jaw sets (DL-0069). 5: a dovetail's
/// fixed flank and centre (DL-0127). 6: a vise's bed and parallels (DL-0144).
/// 7: a vise's soft jaws (DL-0145).
inline constexpr int kWorkholdingVersion = 8;
const FormatSpec& workholdingFormat();
const SchemaValidator& workholdingSchema();

Json toJson(const WorkholdingTemplate& workholding);
/// Migrates, validates against the schema and converts. Throws ocam::Error (Parse /
/// Unsupported).
WorkholdingTemplate workholdingFromJson(Json doc, std::string_view sourceName);

/// A template with its part files: what a template file holds.
struct WorkholdingPackage {
    WorkholdingTemplate workholding;
    std::map<std::string, std::string> files; ///< sha256 -> STEP file bytes
};

/// Adds a part made of `model` (written as a STEP file of its own, kept in `package.files`),
/// carried by the base, and returns it. Datums are picked on the model read back from that file
/// (Document::modelData or cad::Model::importStepData of its bytes): its sub-shape indices are the
/// ones stored. Throws Error(Io) when the model cannot be written.
WorkholdingPart addWorkholdingPart(WorkholdingPackage& package, std::string name,
                                   const cad::Model& model, std::string sourcePath = {});

/// A part kept as solids, from a CAD import (MachineImport.hpp) grouped by the user.
struct SolidPart {
    std::string name;
    cad::Model model;
    std::optional<std::uint32_t> colour;
};

/// Merges the STEP parts of each group into one solid part named after the group, in the order
/// groups first appear, with the colour of its first part that has one. Parts whose group is
/// empty are left out. Throws Error(InvalidArgument) for STL parts: workholding parts are STEP
/// solids, picked on their exact geometry.
std::vector<SolidPart> solidPartsFrom(const std::vector<ImportedPart>& parts,
                                      const std::vector<std::string>& groups);

/// A datum picked on a part's face, edge or vertex (`model`: the part's model, read from its
/// file): a flat face gives its centre and outward normal, a round face or circular edge its
/// axis, a straight edge its middle and direction, a vertex its point. With `onFace`, the point
/// of the face nearest it and the normal there. Throws Error(InvalidArgument) for a bad index.
WorkholdingDatum pickedDatum(std::string name, const WorkholdingPart& part, const cad::Model& model,
                             cad::SubShapeType type, int index,
                             const std::optional<Vec3>& onFace = std::nullopt);

// -- Up: which axis of the parts' (STEP model's) coordinates points out of the fixture ----------

/// One of the six model axes (+X, -X, +Y, -Y, +Z, -Z) by number, and the number of the axis
/// `direction` lies along (within 1e-6 rad), or -1.
Vec3 modelAxis(int index);
int modelAxisIndex(const Vec3& direction);
/// "+Y" for the model's +Y; the components ("0.707, 0, 0.707") for another direction.
std::string modelDirectionText(const Vec3& direction);

/// The up direction a picked datum gives (DL-0035): a flat face its outward normal, a round face,
/// circular edge or straight edge along its axis or line (reversed with `flip`), a point on a face
/// the normal there. Nullopt for a vertex (no direction).
std::optional<Vec3> upFromDatum(const WorkholdingDatum& datum, bool flip = false);

/// A picked up direction against the model axes: the nearest axis, the angle to it, and whether
/// it is close enough (within `snapDegrees`) to be taken as that axis.
struct UpSnap {
    int axis = 4;         ///< The nearest model axis (modelAxis).
    double degrees = 0.0; ///< Between the direction and that axis.
    bool snapped = false; ///< degrees <= snapDegrees: use the axis.
};
inline constexpr double kUpSnapDegrees = 3.0;
UpSnap snapUp(const Vec3& direction, double snapDegrees = kUpSnapDegrees);

/// Where the template's up disagrees with a stock holding's seat (the jaw tops, a dovetail's or a
/// plate's seat, a chuck's jaw front), whose direction is out of the fixture: the first holding
/// whose seat is more than `toleranceDegrees` from up. Nullopt when they agree, or there is no
/// seat with a direction to compare.
struct UpMismatch {
    std::string holding;
    std::string seat;
    Vec3 seatDirection = Vec3::UnitZ(); ///< Unit length.
    double degrees = 0.0;
};
std::optional<UpMismatch> upMismatch(const WorkholdingTemplate& workholding,
                                     double toleranceDegrees = 1.0);

/// The archive bytes of a template file. Throws Error(InvalidArgument) when a part's file is
/// missing.
std::string writeWorkholdingArchive(const WorkholdingPackage& package);
/// Reads a template file's bytes; checks each part file against its hash. Throws Error(Parse).
WorkholdingPackage readWorkholdingArchive(std::string_view bytes, std::string_view sourceName);
/// Writes a template file atomically. Throws like writeWorkholdingArchive and Error(Io).
void saveWorkholdingFile(const std::filesystem::path& path, const WorkholdingPackage& package);
WorkholdingPackage loadWorkholdingFile(const std::filesystem::path& path);

/// A datum where its members have moved: template coordinates.
struct DatumValue {
    Vec3 point = Vec3::Zero();
    Vec3 direction = Vec3::Zero(); ///< Unit or zero.
};

/// Every member's travel, from the travel of those that move on their own (missing: 0); linked
/// members follow theirs.
std::map<std::string, double> memberTravels(const WorkholdingTemplate& workholding,
                                            const std::map<std::string, double>& own);

/// Where datum `name` is with the members at `travel` (memberTravels). Throws
/// Error(InvalidArgument) for unknown datums, cycles or an offset along a missing direction.
DatumValue datumAt(const WorkholdingTemplate& workholding, std::string_view name,
                   const std::map<std::string, double>& travel);

/// A jaw holding's opening (between its faces) or a dovetail's (between its flanks at the
/// seat) with the members at `travel`. Throws Error(InvalidArgument) for seats.
double holdingOpening(const WorkholdingTemplate& workholding, const StockHolding& holding,
                      const std::map<std::string, double>& travel);

/// The tenon of a dovetail holding: its slots as the holding has them (across the dovetail they
/// are from the middle of the tenon as this width closes the flanks: where only one flank moves,
/// or a fixed flank locates it, that is not the middle as modelled the holding measures its pins
/// from), the angles read from the flank datums' directions against the seat's plane (the
/// template's up), its width `width` when given (a setup's typed tenon width), else the holding's,
/// else (dovetailWidth) the one a fixed flank centres on the fixture's centre, else between the
/// flanks at the seat with the members at `travel` (a setup's typed travels; none = as modelled),
/// as the pose has it, and its depth: the holding's typed one, else its floor depth less its
/// floor clearance (StockHolding::tenonDepth). `rotaryMount`: the fixture stands on a rotary axis
/// (onRotaryMount), so without a centre datum its mount axis is its centre. Throws
/// Error(InvalidArgument) for a holding that is no dovetail, missing datums, a flank that does
/// not lean over the tenon (it would not hold it down), naming the flank, no depth (none typed,
/// the floor not known), a typed depth that leaves less than the floor clearance above the floor,
/// naming the values, and a centre on the far side of the fixed flank.
DovetailTenon dovetailTenon(const WorkholdingTemplate& workholding, const StockHolding& holding,
                            std::optional<double> width = std::nullopt,
                            const std::map<std::string, double>& travel = {},
                            bool rotaryMount = false);

/// The tenon width a dovetail holding holds when none is typed (DL-0127): with a fixed flank and
/// a centre (the holding's centre datum, else on a rotary mount the mount axis), the width whose
/// middle lands on the centre, twice the fixed flank's distance from it at the seat; otherwise
/// between the flanks at the seat with the members at `travel`. Throws Error(InvalidArgument) for
/// a centre on the far side of the fixed flank, and as datumAt does.
double dovetailWidth(const WorkholdingTemplate& workholding, const StockHolding& holding,
                     const std::map<std::string, double>& travel = {}, bool rotaryMount = false);

/// How far the middle of the tenon a dovetail holds is off its centre (DL-0127), the tenon as
/// dovetailTenon has it; nullopt when the holding has no centre. Throws as dovetailTenon does.
std::optional<double> dovetailOffCentre(const WorkholdingTemplate& workholding,
                                        const StockHolding& holding,
                                        std::optional<double> width = std::nullopt,
                                        const std::map<std::string, double>& travel = {},
                                        bool rotaryMount = false);

/// How far a stock's middle may be from a dovetail's centre, or from the rotary axis that turns
/// it, before the setup says so (DL-0127) [mm].
inline constexpr double kOffCentreTolerance = 0.01;

/// Whether the setup's workholding stands on a rotary axis: its up lies along the innermost
/// rotary axis carrying the setup's work, as its placement turns it onto the machine (a fixture
/// on a 4th axis's faceplate, DL-0100). False on lathes and without a machine.
bool onRotaryMount(const Project& project, const Setup& setup);

/// Stock prepared for a dovetail holding (DL-0113): a box `size` (across the dovetail, along it,
/// and its height, the tenon included) with the tenon and its locating slots machined on its
/// bottom, as an exact solid. A slot is `slotWidth` wide and as deep as the tenon, from below: a
/// half circle about its pin, and from it straight out through the nearer side of the stock. Its
/// coordinates are the holding's: X from flank A to flank B, Y along the dovetail, Z up, the origin
/// at the middle of the tenon's bottom (where the stock's bottom middle is: the point the holding
/// places). The tenon is centred across the stock. Throws Error(InvalidArgument), naming the value,
/// for a tenon wider at its bottom than the stock, stock no taller than the tenon, and a slot that
/// leaves the stock's length or its width, overlaps another or is as deep as the stock is tall.
cad::Model dovetailBlank(const DovetailTenon& tenon, const Vec3& size);

/// Throws what dovetailBlank refuses, without building the solid.
void checkDovetailBlank(const DovetailTenon& tenon, const Vec3& size);

/// Every member's travel for the holding at `opening`: its driving member (the one its face B
/// moves with) and the members linked to it set, the others at `own`. Throws
/// Error(InvalidArgument) when no member moves the faces and the opening differs. Ranges are not
/// checked (poseWorkholding does).
std::map<std::string, double> travelsForOpening(const WorkholdingTemplate& workholding,
                                                const StockHolding& holding, double opening,
                                                const std::map<std::string, double>& own = {});

/// The smallest and largest opening the holding's driving member and those linked to it allow
/// (each within its travel range); nullopt when no member moves its faces.
std::optional<std::pair<double, double>>
openingRange(const WorkholdingTemplate& workholding, const StockHolding& holding,
             const std::map<std::string, double>& own = {});

/// Sets the travel ranges of the holding's driving member and those linked to it so the holding
/// opens from `smallest` to `largest`. Throws Error(InvalidArgument) when no member moves its
/// faces.
void setOpeningRange(WorkholdingTemplate& workholding, const StockHolding& holding, double smallest,
                     double largest);

/// A vise saved before 0.6 whose jaw faces are not opposite each other: the wizard sent its moving
/// jaw along the line between the faces' middles. A direction that is still exactly that line
/// becomes square to the fixed jaw's face, and its travel range keeps the openings it had. Any
/// other direction was typed and stays, as does one whose jaw pairs do not agree on a straight one.
/// Doing it again changes nothing.
void straightenJawTravel(WorkholdingTemplate& workholding);

/// Whether a jaw holding's faces are not opposite each other at some opening: versions before 0.6
/// then held the stock turned from the jaws. The cache keys say so (keyText).
bool jawsHeldOffSquare(const WorkholdingTemplate& workholding);

/// What boring soft jaws to fit took off a jaw, in the jaw part's own coordinates (DL-0069):
/// about the line through `axisPoint` along `axisDirection` (the chuck's axis while it was
/// bored), from `from` along it onwards, everything nearer the line than `radius` (a bore, for an
/// outside grip) or farther from it (a step on their outside, for an inside grip).
struct JawCut {
    Vec3 axisPoint = Vec3::Zero();
    Vec3 axisDirection = Vec3::UnitZ();
    double radius = 0.0;
    double from = 0.0;
    bool bore = true;

    bool operator==(const JawCut&) const = default;
};

/// A part of a placed workholding.
struct PosedPart {
    Uuid id;
    std::string name;
    std::string sha256;
    std::string member;
    std::uint32_t colour = 0;
    bool collides = true;
    bool shown = true;
    Transform3 toWcs = Transform3::Identity(); ///< Part (template) coordinates -> WCS.
    std::optional<JawCut> cut;                 ///< A soft jaw, bored to fit.
    /// A parallel (DL-0144), of no file: a box of this size from its own origin.
    std::optional<Vec3> box;
    /// A finished soft jaw (DL-0145), a solid of the file `sha256`: the one at -X of its middle
    /// (-1) or at +X (1); 0: the whole file.
    int jawSide = 0;
    std::optional<Uuid> jawsModel; ///< The project's model it is a jaw of, with jawSide.
    /// The vise's body a soft jaw is bolted to (DL-0145): the file without this solid (1-based),
    /// the jaw; 0: the whole file.
    int withoutSolid = 0;
    /// Its member stopped at the end of its travel, short of the stock
    /// (WorkholdingPose::outOfReach): drawn in an error colour.
    bool outOfReach = false;
};

/// Stock beyond a workholding's reach: what it would hold and what it can, in one measure (a
/// diameter gripped, clamped or held by a collet, a width the jaws or flanks open to, or how far
/// the stock goes in past a jaw set's stop) [mm].
struct WorkholdingReach {
    enum class Kind {
        Grip,   ///< Jaws on a diameter (a chuck's, or a jaw set's step).
        Clamp,  ///< Soft jaws on the ring or plug they clamp while bored.
        Collet, ///< A collet's range of bars.
        Open,   ///< A vise's jaws on a width.
        Tenon,  ///< A dovetail's flanks on a tenon.
        /// A jaw set's stock in past its stop (a negative SetupWorkholding::stopOffset): `wanted`
        /// how far in, `from` and `to` how far in it can go before `by` is in its way.
        Depth,
    };
    Kind kind = Kind::Grip;
    double wanted = 0.0;
    double from = 0.0;
    double to = 0.0;
    std::string step; ///< A jaw set's step; empty for the rest.
    std::string by;   ///< Depth: the part in the stock's way.
    bool operator==(const WorkholdingReach&) const = default;
};

/// What a setup page says of it, in `unit`: "the jaws can't reach Ø3.163 in: on step 'Step 1'
/// they grip Ø0.996–1.343 in". Names no members or travel.
std::string reachMessage(const WorkholdingReach& reach, LengthUnit unit);

/// Where a jaw set went on a chuck's master jaws, and why (DL-0069): what the setup page shows.
struct JawPlacement {
    std::string jawSet; ///< Its name.
    std::string option; ///< The option it goes on by.
    std::string step;   ///< The step that grips (soft jaws: the one that clamped the ring).
    bool outside = true;
    double travel = 0.0;      ///< Master jaw 1's [mm].
    double radiusPerMm = 1.0; ///< How far a jaw moves out per mm of master jaw travel.
    /// The stop face (a soft jaw's bore floor), along the workholding's up from the WCS origin
    /// (WCS Z when up is +Z, as on a lathe).
    double stopZ = 0.0;
    /// The stock's held end on the chuck's axis, and the axis out of the chuck, in the chuck
    /// template's coordinates: where the stock goes in from (how deep it can go, DL-0069).
    Vec3 heldEnd = Vec3::Zero();
    Vec3 axis = Vec3::UnitZ();
    double minTravel = 0.0;
    double maxTravel = 0.0;
    double gripDiameter = 0.0; ///< What the jaws hold [mm].
    /// Soft jaws: what they are bored to and how deep, and the master jaws' travel then.
    std::optional<double> boreDiameter;
    double boreDepth = 0.0;
    double clampDiameter = 0.0;
    double boringTravel = 0.0;
};

struct WorkholdingPose {
    std::string holding;     ///< The stock holding used.
    double opening = 0.0;    ///< Jaws and dovetails: the opening the members closed to [mm].
    double stockWidth = 0.0; ///< The stock's size along the holding's X axis [mm].
    std::map<std::string, double> travel;              ///< Per member [mm].
    Transform3 templateToWcs = Transform3::Identity(); ///< Template coordinates -> WCS.
    std::vector<PosedPart> parts;
    Vec3 mount = Vec3::Zero(); ///< The mount datum (or the template origin), WCS.
    std::vector<std::string> warnings;
    std::optional<JawPlacement> jaws; ///< A jaw set on a chuck's master jaws.
    /// The stock beyond its reach: the members stand at the end of their travel nearest it, and
    /// the parts they carry are marked (poseWorkholding with `asFarAsItGoes`).
    std::optional<WorkholdingReach> outOfReach;
    /// Why the jaws cannot hold the stock at all this way (a jaw set with no step that grips the
    /// way asked): they are drawn where they stand, marked (with `asFarAsItGoes`; else thrown).
    std::string refusal;
    /// Where a dovetail holds the stock, template coordinates: the middle of the tenon's bottom.
    std::optional<Vec3> held;
    /// The warning (one of `warnings`) that the stock's middle is off the dovetail's centre
    /// (DL-0127); empty when it is not.
    std::string offCentre;
};

// -- Parallels in a vise (DL-0144) --------------------------------------------------------------

/// The holding a setup uses: the one it names, or the template's first; null when there is none.
const StockHolding* holdingUsed(const WorkholdingTemplate& workholding,
                                const SetupWorkholding& placement);
/// Whether setups choose parallels in this holding: the vise has an increment, and it a bed.
bool takesParallels(const WorkholdingTemplate& workholding, const StockHolding& holding);
/// How far the holding's bed is below its jaw tops [mm]. Throws when its datums are not there.
double bedDepth(const WorkholdingTemplate& workholding, const StockHolding& holding);
/// Why no parallels can stand on the holding's bed: it is not below the jaw tops, a member moves
/// it up or down against them, or the increment is too small to list. Empty when they can. Throws
/// when its datums are not there.
std::string bedProblem(const WorkholdingTemplate& workholding, const StockHolding& holding);
/// The heights a setup can choose, besides none: the increment's multiples below the jaw tops.
/// Throws when bedProblem has one.
std::vector<double> parallelHeights(const WorkholdingTemplate& workholding,
                                    const StockHolding& holding);
/// How far the stock reaches below the jaw tops (jaws) or into them (a chuck) as set up: from the
/// parallels when they are chosen, else the setup's grip depth, else the holding's. What reads a
/// grip depth reads this, not SetupWorkholding::gripDepth.
double gripDepthInUse(const WorkholdingTemplate& workholding, const StockHolding& holding,
                      const SetupWorkholding& placement);
/// Why the vise has no parallels of the height chosen, or of the thickness, naming those it has;
/// empty when it does, or none are chosen.
std::string parallelHeightProblem(const WorkholdingTemplate& workholding,
                                  const StockHolding& holding, const SetupWorkholding& placement,
                                  LengthUnit unit);
std::string parallelThicknessProblem(const WorkholdingTemplate& workholding,
                                     const StockHolding& holding, const SetupWorkholding& placement,
                                     LengthUnit unit);
/// After a setup's workholding or its holding was changed from `before` (null: it had none): one
/// that takes parallels starts without any, and one that takes none has none. A setup that stays
/// in its holding keeps what it has.
void startParallels(const Project& project, const SetupWorkholding* before,
                    SetupWorkholding& placement);
/// Works out the grip depth of every setup with parallels chosen (Document::modify). A formula on
/// that grip depth goes: it is not typed any more.
void settleParallels(Project& project);

// -- Soft jaws (DL-0145; what they are cut from: SoftJaws.hpp) ------------------------------------

/// The solid of its part's file a jaw face (a datum's name) is on: the jaw itself, where the file
/// has the vise's body and bolts as well (1-based); 0 when it is the file's only one. Throws
/// Error(InvalidArgument) when no single solid has the face.
int softJawSolid(const Document& doc, const WorkholdingTemplate& workholding,
                 const std::string& face);
/// The parts a jaw holding's faces A and B are picked on; null where one is not picked on a part.
std::array<const WorkholdingPart*, 2> softJawParts(const WorkholdingTemplate& workholding,
                                                   const StockHolding& holding);
/// Which of the two (0 or 1) stays where it is as the vise closes; unset when both move, or when
/// the vise does not close.
std::optional<int> fixedSoftJaw(const WorkholdingTemplate& workholding,
                                const StockHolding& holding);
/// A jaw holding open to `opening`, its `templateToWcs` and parts in the jaws' frame (SoftJawsSpec)
/// instead of a WCS. Beyond its reach it stands as far as it goes (WorkholdingPose::outOfReach).
WorkholdingPose poseInJaws(const WorkholdingTemplate& workholding, const StockHolding& holding,
                           const std::map<std::string, double>& own, double opening);

/// The holding frame of a workholding whose up lies along `up` in the WCS (DL-0100): its Z along
/// `up`, its X along WCS X (along WCS Y when `up` lies along X), as a rotation holding frame ->
/// WCS. A setup's `rotation` turns the stock about its Z from its X. Identity for +Z. Throws
/// Error(InvalidArgument) when `up` is not one of the WCS axes.
Mat3 holdingFrame(const Vec3& up);

/// The WCS axis a direction lies along within kUpSnapDegrees (a face a workholding sits on, turned
/// into the WCS), or nullopt.
std::optional<Vec3> snappedWcsAxis(const Vec3& direction);

/// Places a template around a stock with these bounds (WCS): the holding's members close on the
/// stock (or to the typed opening), the stock sits where the holding puts it, and the template
/// follows. The workholding's up lies along `placement.up` (DL-0100): what is said below of WCS Z
/// (the stock's bottom, the jaw tops, a chuck's axis) is along it; JawPlacement::stopZ is measured
/// along it. Throws Error(InvalidArgument) with a user-facing message when a member would travel
/// outside its range, the holding's datums do not make sense (jaw faces with no gap between
/// them, flanks along the jaws) or there is no stock.
/// With a chuck taking a jaw set (`placement.jawSet`, `jawSet` its template, DL-0069): the jaws go
/// on the master jaws as the placement says, gripping the stock's width or, for an inside grip,
/// `insideDiameter`; the stock's end against the step's stop face. The jaw set is copied onto each
/// master jaw, and the chuck's own top jaws are left out.
/// Stock beyond the members' reach is refused (reachMessage, in mm), or with `asFarAsItGoes`
/// posed with the members at the end of their travel and said in `outOfReach`.
/// A dovetail (DL-0127) holds the tenon's middle between its flanks, or with a fixed flank that
/// flank's distance from it, half the tenon's width; the other flank must open to the tenon. The
/// stock's middle more than kOffCentreTolerance off its centre (the centre datum, else with
/// `rotaryMount` the mount axis) is a warning (WorkholdingPose::offCentre).
WorkholdingPose poseWorkholding(const WorkholdingTemplate& workholding,
                                const SetupWorkholding& placement, const geom3d::Aabb3& stockWcs,
                                const WorkholdingTemplate* jawSet = nullptr,
                                std::optional<double> insideDiameter = std::nullopt,
                                bool asFarAsItGoes = false, bool rotaryMount = false);

/// The model of a placed part: the project's, with soft jaws' cut taken off, or a parallel's box
/// (made once and kept).
/// Nullptr when the part's file is not loaded.
const cad::Model* posedPartModel(const Document& doc, const PosedPart& part);

/// A jaw set's interface fits the chuck's jaw mount (names compared as mount names are).
bool jawSetFits(const WorkholdingTemplate& chuck, const WorkholdingTemplate& jawSet);

/// The setup's workholding placed around its stock; nullopt without one. Throws
/// Error(InvalidArgument) when it cannot be placed (missing template, stock that cannot be
/// resolved, stock beyond its reach: reachMessage in the project's display unit). A dovetail on a
/// rotary mount whose stock's middle is off the rotary axis that turns it is a warning
/// (DL-0127), in place of one that it is off the fixture's centre. Stock set in
/// past a jaw set's stop is beyond its reach where a part of the chuck or the jaws (the chuck's
/// body, unless the stock fits through its bore; a master jaw; a step) is in its way.
std::optional<WorkholdingPose> setupWorkholdingPose(const Document& doc, const Setup& setup);
/// The same for showing it: stock beyond its reach is posed as far as it goes, and said in
/// `outOfReach`, so the views draw what does not reach. Other problems still throw. With
/// `onlyIfKept` a vise that closes on what earlier setups left (closesOnCarriedStock) does not wait
/// for that to be worked out: it stands around the first setup's stock until it is.
std::optional<WorkholdingPose> shownWorkholdingPose(const Document& doc, const Setup& setup,
                                                    bool onlyIfKept = false);
/// The setup's vise closes on what earlier setups left of its stock (DL-0150): a jaw holding on a
/// mill, its stock from an earlier setup, or kept from such a setup. Not a vise with its generated
/// soft jaws, which stand where the part puts them.
bool closesOnCarriedStock(const Project& project, const Setup& setup);
/// The stock a setup starts with as the earlier setups left it, along axes `toProject` takes to the
/// project frame.
struct StockLeft {
    std::shared_ptr<const sim::Stock> stock;
    Transform3 toProject = Transform3::Identity();
};
/// It, for a setup whose vise closes on what earlier setups left: what views draw as its stock, in
/// place of the first setup's. `onlyIfKept` as in shownWorkholdingPose. None for other setups.
std::optional<StockLeft> shownStockLeft(const Document& doc, const Setup& setup,
                                        bool onlyIfKept = false);
/// Works out and keeps what the setup's vise closes on and shownStockLeft (nothing for other
/// setups), so that posing and showing it takes no time. Long: throws OperationCancelled.
void workOutCarriedStock(const Document& doc, const Setup& setup, CancelToken& cancel);
/// What it closes on, or shownStockLeft, is not worked out yet (`onlyIfKept`).
bool waitsForCarriedStock(const Document& doc, const Setup& setup);

/// Where a datum of the setup's workholding is (not one of the template's: one picked on its
/// parts, or offset from one of its datums), project frame, with the workholding placed around
/// the stock. Throws Error(InvalidArgument) when the setup has no workholding, it cannot be
/// placed or the datum's part or datum is not in it.
DatumValue workholdingPoint(const Document& doc, const Setup& setup, const WorkholdingDatum& datum);

Json toJson(const WorkholdingDatum& datum);
/// Throws Error(Parse) for an unknown kind, shape or axis.
WorkholdingDatum datumFromJson(const Json& j);

/// Drops the templates no setup uses.
void removeUnusedWorkholdings(Project& project);

/// Puts `workholding` into the project (replacing the project's copy of the same id) and places
/// it in the setup, keeping the setup's jaw and placement settings: a jaw set goes on the setup's
/// chuck (DL-0069), with no jaw option or step of another set. Templates no setup uses any more
/// are dropped. The setup must exist.
void useWorkholdingTemplate(Project& project, const WorkholdingTemplate& workholding,
                            const Uuid& setupId);

// -- Setting up common workholding by its type (the editor's setup wizard) ---------------------

/// A face, edge or vertex clicked on a part (or, with `onFace`, a point clicked on a face).
struct WorkholdingPick {
    Uuid part;
    cad::SubShapeType type = cad::SubShapeType::Face;
    int index = 0;
    std::optional<Vec3> onFace;
};

/// What the setup wizard asks.
struct WorkholdingAnswers {
    FixtureType type = FixtureType::Vise;
    std::string name;
    std::string description;
    /// Vise: the moving jaw's parts. Self-centring: the second jaw's. Dovetail: the moving
    /// flank's (none: both flanks fixed). Chuck: every jaw's parts (parts at the same angle about
    /// the axis move as one jaw).
    std::vector<Uuid> moving;
    std::vector<Uuid> opposite; ///< Self-centring: the first jaw's parts.
    /// Vise: the fixed jaw's clamping face; self-centring: the first jaw's; dovetail: the fixed
    /// flank. The stock's side rests on it. Chuck: a jaw's gripping face; collet: its bore.
    std::optional<WorkholdingPick> faceA;
    /// The moving (or second) jaw's clamping face; dovetail: the other flank.
    std::optional<WorkholdingPick> faceB;
    /// Vises: the jaw tops; dovetail: the seat the stock's shoulder sits on; seat: the face the
    /// stock sits on. Chuck and collet: the front of the jaws or collet (or the step the bar's end
    /// sits against).
    std::optional<WorkholdingPick> top;
    std::optional<WorkholdingPick> axis;  ///< Chuck and collet: a round face on their axis.
    std::optional<WorkholdingPick> xEdge; ///< Seat: the stock's X along this edge (else X).
    std::optional<WorkholdingPick> mount; ///< What it stands on; unset = its bottom centre.
    /// Dovetail: a round face it is centred on (StockHolding::centre); unset = none.
    std::optional<WorkholdingPick> centre;
    /// Vises: the jaws' range; dovetail: the tenon's; chuck and collet: the stock diameters
    /// gripped.
    double minOpening = 0.0;
    double maxOpening = 150.0;
    double gripDepth = 5.0; ///< Vises; chuck and collet: the grip length.
    /// Dovetail: the tenon's depth typed; 0 = down to the floor found under the flanks, less
    /// the floor clearance.
    double tenonDepth = 0.0;
    double floorClearance = 0.5; ///< Dovetail (StockHolding::floorClearance).
    /// Dovetail: the round side of each locating pin (none: the fixture locates no slot). The
    /// tenon gets a slot per pin (dovetailPins, setDovetailSlots).
    std::vector<WorkholdingPick> pins;
    double slotWidth = 0.0; ///< Dovetail: the slots' width typed; 0 = the thickest pin's diameter.
    /// Dovetail: the flank that locates the tenon (StockHolding::fixedFlank).
    FixedFlank fixedFlank = FixedFlank::None;
    std::array<int, 3> anchor{1, 1, 0}; ///< Seat: the stock's point on it (StockHolding::anchor).
};

/// What the answers still lack, as prompts for the user (empty = complete).
std::vector<std::string> missingAnswers(const WorkholdingAnswers& answers);

/// The parts' models (read from their files), for picking datums.
using PartModelFn = std::function<const cad::Model*(const WorkholdingPart&)>;

/// A dovetail holding's round locating pins as picked on the parts (DL-0113), in the holding's
/// own measures.
struct DovetailPins {
    std::vector<double> along;  ///< Each pin's axis along the dovetail (StockHolding::slotOffsets).
    std::vector<double> across; ///< And across it, towards flank B (StockHolding::slotAcross).
    double diameter = 0.0;      ///< The thickest pin's [mm].
    double top = 0.0;    ///< The highest pin's top, below the seat (negative: above it) [mm].
    double lowest = 0.0; ///< The lowest pin's top, below the seat likewise [mm].
};

/// Reads a dovetail holding's locating pins from the round faces picked on its parts: each one a
/// cylinder standing along the template's up. Two faces of one pin (a cylinder in halves) are
/// one pin. Throws Error(InvalidArgument) for a pick that is no such face, naming what to click,
/// and for a part whose model is not there.
DovetailPins dovetailPins(const WorkholdingTemplate& workholding, const StockHolding& holding,
                          const std::vector<WorkholdingPick>& picks, const PartModelFn& modelOf);

/// Gives a dovetail holding a slot per pin: their positions and the width `width` (0 = the
/// thickest pin's diameter). A slot is as deep as the tenon. Throws Error(InvalidArgument) for a
/// typed width less than the thickest pin, for a pin that stands above the seat, and for one
/// whose top does not reach the tenon's bottom (where a tenon depth is known).
void setDovetailSlots(StockHolding& holding, const DovetailPins& pins, double width);

/// How far below the seat a dovetail holding's flanks end: the fixture's floor between them, as
/// StockHolding::floorDepth keeps it (DL-0113). Each flank datum's face is measured along the
/// template's up; the flank that ends higher counts. 0 when the flanks do not reach below the
/// seat. nullopt when it cannot be measured: the holding is no dovetail, a flank is not a
/// picked flat face, or its part's model is not there.
std::optional<double> dovetailFloorDepth(const WorkholdingTemplate& workholding,
                                         const StockHolding& holding, const PartModelFn& modelOf);

/// Removes a part (a body the fixture does not need: an alternative jaw set, a riser), its file
/// when no other part uses it, and the datums picked on it. Throws Error(InvalidArgument) for an
/// unknown part.
void removeWorkholdingPart(WorkholdingPackage& package, const Uuid& part);

/// Merges parts into one part named `name` with all their solids, in the first one's place, on
/// its member and with its colour, and returns it. The merged parts and the datums picked on them
/// are removed (their sub-shape numbers change). Throws Error(InvalidArgument) for fewer than two
/// parts, an unknown part or one whose model is not loaded, Error(Io) when the merged model
/// cannot be written.
WorkholdingPart mergeWorkholdingParts(WorkholdingPackage& package, const std::vector<Uuid>& parts,
                                      std::string name, const PartModelFn& modelOf);

/// A template from the wizard's answers: the clicked parts on the members the type has (a
/// self-centring vise's second jaw linked to the first, moving the other way), picked datums on
/// the clicked faces, the type's holding, the opening range on the members, the mount (the
/// clicked face, else the bottom centre of all the parts). Up is the jaw tops' (or seat's)
/// normal; a chuck's is out of the chuck, its jaws (grouped by their angle about the axis) all
/// moving radially with the one carrying the gripping face. Throws Error(InvalidArgument) with a
/// message for the user when an answer is missing or does not work (the faces have no gap, the
/// moving jaw's face is on a fixed part).
WorkholdingTemplate buildWorkholding(const WorkholdingAnswers& answers,
                                     std::vector<WorkholdingPart> parts,
                                     const PartModelFn& modelOf);

} // namespace ocam::document
