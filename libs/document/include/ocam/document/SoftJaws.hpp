// SPDX-FileCopyrightText: OxCAM contributors
// SPDX-License-Identifier: GPL-3.0-or-later
//
// Soft jaws for a vise, cut to the part they hold (DL-0145): what a pair of jaws is made from
// (SoftJawsSpec), the solids that gives, and what a setup's jaws would be made from now.

#pragma once

#include "ocam/document/Document.hpp"
#include "ocam/document/Project.hpp"
#include "ocam/document/Workholding.hpp"

#include <ocam/cad/Model.hpp>
#include <ocam/foundation/Cancel.hpp>
#include <ocam/foundation/Error.hpp>
#include <ocam/foundation/Progress.hpp>
#include <ocam/foundation/Units.hpp>

#include <array>
#include <functional>
#include <optional>
#include <string>
#include <vector>

namespace ocam::document {

/// A pair of blanks and the part between them, all in the jaws' frame: X the way the vise closes
/// (the first jaw at -X), Y along the jaws, Z up; the origin level with the jaw tops, in the
/// middle of the gap the jaws are cut at.
struct SoftJawBlanks {
    cad::Model part;
    std::array<cad::Model, 2> blanks;
    std::array<std::string, 2> names; ///< Of the blanks, for messages: "'Fixed jaw'".
    /// The vise's other solids: its body, its bolts.
    std::vector<cad::Model> others;
    /// The part as it is held at another grip depth, to say which one keeps clear of a bolt.
    std::function<cad::Model(double grip)> partHeldAt;
    /// Which jaw the vise does not move (0 or 1). Its wall has the part's own size at `stops`,
    /// upright faces of the part (1-based); the other one is cut straight across when `flat`.
    std::size_t fixed = 0;
    std::vector<int> stops;
    /// The stops where the fixed jaw stays solid behind an overhang of the part. Without them, and
    /// on the other jaw, it is cleared there to pull straight back.
    std::vector<int> solidStops;               ///< Also faces that are no stops.
    std::vector<SoftJawsSpec::Relief> reliefs; ///< The corners relieved otherwise.
    /// SoftJawsSpec::Wall in this frame.
    struct Wall {
        int face = 0;
        double depth = 0.0;
        double from = 0.0;
        std::optional<double> to;
        Vec2 start = Vec2::Zero(); ///< From the face's centroid.
    };
    std::vector<Wall> walls;
    bool bothMove = false; ///< Neither jaw is still as the vise closes: none can stay solid.
    bool flat = false;
};

/// A stop that cannot set the part along the jaws.
class SoftJawStopError : public Error {
public:
    SoftJawStopError(const std::string& message, int face, bool overhang = false)
        : Error(ErrorCode::InvalidArgument, message), face_(face), overhang_(overhang) {}

    /// The face of the part it is on (1-based).
    int face() const noexcept { return face_; }
    /// The only reason is that the jaw is cleared there to pull straight back past the part:
    /// SoftJawStop::keepSolid makes it a stop.
    bool overhang() const noexcept { return overhang_; }

private:
    int face_;
    bool overhang_;
};

/// The two jaws cut to the part, the first one first, where the blanks are. The pocket is the
/// outline of everything of the part below the jaw tops, seen from above, `clearance` larger all
/// round, with a flat floor under each face of the part that looks down; walls are upright, and
/// each jaw pulls straight back from the part. A pocket that one of `others` stands in is refused,
/// with the deepest grip depth that keeps clear of it. `relief` is the diameter of the cutter its
/// inside corners are relieved for (0: sharp). At `solidStops` the fixed jaw is not cleared behind
/// the part's overhang, but leaves the part room to move in by the clearance. A flat jaw has one
/// upright wall across at each floor, where the part is widest up to the next, and runs out at both
/// ends. Throws Error(InvalidArgument) when such jaws cannot hold the part, saying why, and
/// OperationCancelled. Where the jaw has a point at a corner of `reliefs`, the point is cut off
/// straight, the size along each wall. `walls` are cut deeper; their inside corners have the radius
/// of the cutter `relief` is, or the largest that goes in. Reliefs that leave a jaw nothing to hold
/// the part by are cut, and said in `warnings`, as are those neither jaw has a place for.
std::array<cad::Model, 2> cutSoftJaws(const SoftJawBlanks& blanks, double gap, double clearance,
                                      double relief, LengthUnit unit, const CancelToken& cancel,
                                      ProgressSink& progress,
                                      std::vector<std::string>* warnings = nullptr);

/// A place where the soft jaws are cut further than the part's outline (#578).
struct SoftJawReliefRow {
    enum class Kind { Corner, Overhang, Wall };
    Kind kind = Kind::Corner;
    std::optional<std::size_t> jaw; ///< 0 or 1; none for one set that neither jaw has now.
    /// The part's upright faces (1-based) that meet at the corner, or that are behind the overhang,
    /// the longest first.
    std::vector<int> faces;
    /// A corner's edge of the part, or its round face (1-based); 0 where the part has none: two
    /// walls that only cross seen from above, whose relief has the size of all. A
    /// wall's face.
    cad::SubShapeType type = cad::SubShapeType::Edge;
    int index = 0;
    double size = 0.0;  ///< As in SoftJawsSpec::Relief; a wall's depth [mm].
    int into = 0;       ///< As in SoftJawsSpec::Relief.
    bool point = false; ///< The jaw has a point at this corner, cut off straight.
    /// softJawReliefAt: where a corner is seen from above, the same for those above each other.
    Vec2 at = Vec2::Zero();
    /// As in SoftJawsSpec::Wall, `start` in the part's own coordinates; and all of the wall [mm].
    double from = 0.0;
    std::optional<double> to;
    Vec3 start = Vec3::Zero();
    Vec3 end = Vec3::Zero(); ///< softJawReliefAt: a wall's other end, or `start` all the way round.
    double length = 0.0;
    bool changed = false; ///< It has its own SoftJawRelief.
    bool canKeep = false; ///< An overhang the jaw can stay solid behind.
    bool solid = false;   ///< It does.
    /// A saved corner, or a face the jaw stays solid behind, that is no longer on the part: `index`
    /// or `faces` is where it was.
    bool missing = false;

    bool operator==(const SoftJawReliefRow&) const = default;
};
/// Those of the jaws cutSoftJaws would cut, the first jaw's first: also where it would refuse a
/// stop.
std::vector<SoftJawReliefRow> softJawReliefs(const SoftJawBlanks& blanks, double gap,
                                             double clearance, double relief, LengthUnit unit,
                                             const CancelToken& cancel);
/// A corner or a wall of the part to relieve the jaws at: its faces, `point`, `length`, `start`
/// (its end nearest `start`) and `end`. `part` is turned as it is held. Throws
/// Error(InvalidArgument) when the edge or face cannot have one.
SoftJawReliefRow softJawReliefAt(const cad::Model& part, SoftJawReliefRow::Kind kind,
                                 cad::SubShapeType type, int index, const Vec3& start);

/// The bounds of what a model has below `top` (its own coordinates), from its mesh.
geom3d::Aabb3 boundsBelow(const cad::Model& model, double top);

// -- A setup's soft jaws ------------------------------------------------------------------------

/// Whether the holding's jaws are blanks to cut to the part.
bool hasSoftJaws(const WorkholdingTemplate& workholding, const StockHolding& holding);
/// What a setup starts with in such a vise: the vise's own gap, clearance and corner relief, or
/// where it has none a gap of 3 mm, or 1/8 in in an inch project.
SoftJaws startingSoftJaws(const WorkholdingTemplate& workholding, LengthUnit unit);
/// After a setup's workholding was changed from `before` (null: it had none): jaws cut for another
/// vise are not this one's.
void startSoftJaws(const SetupWorkholding* before, SetupWorkholding& placement);
/// Keeps SetupWorkholding::softJaws set for the setups in a vise with soft jaws and for no others,
/// and drops references to jaws that are gone (Document::modify).
void settleSoftJaws(Project& project);

/// What the setup's soft jaws would be cut from now: the part held at the grip depth in use, what
/// is below the jaw tops in the middle of the gap. Throws Error(InvalidArgument), saying what is
/// missing.
SoftJawsSpec softJawsWanted(const Document& doc, const Setup& setup);
/// Whether both give the same jaws in the same place.
bool sameSoftJaws(const SoftJawsSpec& a, const SoftJawsSpec& b);
/// Whether the setup has soft jaws (it holds the part in them, or cuts them) that were cut from
/// something else than softJawsWanted: the part, the grip depth, the blanks or a setting changed.
bool softJawsOutOfDate(const Document& doc, const Setup& setup);
/// The same of the model of the jaws, or of their blanks.
bool softJawsModelOutOfDate(const Document& doc, const Uuid& model);

struct SoftJawFiles {
    SoftJawsSpec spec;
    ImportedModel jaws;   ///< Both finished jaws.
    ImportedModel blanks; ///< Both blanks, where they stand while cut.
    std::vector<std::string> warnings;
};
/// Cuts the setup's soft jaws. Throws as softJawsWanted and cutSoftJaws do.
SoftJawFiles makeSoftJaws(const Document& doc, const Setup& setup, CancelToken& cancel,
                          ProgressSink& progress);
/// The reliefs of the setup's soft jaws (softJawReliefs above), then the changed corners and the
/// faces kept solid that are not in the jaws now, or that no jaws can be cut with.
std::vector<SoftJawReliefRow> softJawReliefs(const Document& doc, const Setup& setup,
                                             const CancelToken& cancel);
/// softJawReliefAt of the setup's part; `start` in the part's own coordinates.
SoftJawReliefRow softJawReliefAt(const Document& doc, const Setup& setup,
                                 SoftJawReliefRow::Kind kind, cad::SubShapeType type, int index,
                                 const Vec3& start);
/// Where the jaws' frame is in the project while they are cut: the vise's body where the setup
/// that holds the part has it.
Frame softJawsPlacement(const Document& doc, const Setup& setup, const SoftJawsSpec& spec);

} // namespace ocam::document
