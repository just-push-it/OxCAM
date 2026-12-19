// SPDX-FileCopyrightText: OxCAM contributors
// SPDX-License-Identifier: GPL-3.0-or-later
//
// Obstacle avoidance for 3-axis toolpaths (fixtures: vises, clamps, plates). The tool, its shank
// and its holder keep a clearance from a triangle mesh. The level-based strategies plan around
// the places the tool cannot go (KeepOutMap); on a finished toolpath, feed moves that would come
// closer are left out, the tool lifts over the obstacle and enters again by the operation's
// entry where the cut can go on, and rapids that would pass through it are raised over it. See
// docs/design-log/0034.

#pragma once

#include "ocam/strategies/Common.hpp"
#include "ocam/strategies/Strategies.hpp"

#include <ocam/geom3d/Mesh.hpp>

#include <limits>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace ocam::strategies {

/// What of the tool assembly an ObstacleField keeps clear of its obstacles.
enum class ToolReach {
    /// The cutting part, the shank and the holder: fixtures and workholding (DL-0034).
    Whole,
    /// Only what is above the cutting part: the shank where it is wider than the cutting part,
    /// and the holder. The part model (DL-0114): the cutting part is meant to touch it, and a
    /// shank no wider than it follows where it cut.
    AboveCutter,
    /// Everything above the cutting part: AboveCutter, and the neck or shank where it is no
    /// wider than the cutting part, kept kShankTouch clear (it must not rub the part, DL-0114).
    AboveFlutes,
};

/// How close a neck or shank no wider than the cutting part may come to the part before it
/// counts as rubbing [mm]. Not 0: the part is a tessellation, and a shank as wide as the cutter
/// beside a wall the cutter finished is exactly at it.
inline constexpr double kShankTouch = 0.05;

/// The lowest tool tip height at an XY position that keeps a rotating tool and its holder a
/// clearance away from an obstacle mesh (tool axis +Z). The tool assembly is a stack of solids
/// that each reach upward without end: the cutting part (the exact lower surface of flat, ball
/// and bull-nose end mills; a cylinder of the largest cutting radius otherwise), then a cylinder
/// wherever the shank or the holder grows wider, all grown by the clearance. Thread-safe.
class ObstacleField {
public:
    /// `holder` may be null (the tool's own length only). `touch` is how clear a neck or shank
    /// no wider than the cutting part is kept under ToolReach::AboveFlutes. Throws
    /// Error(InvalidArgument) for turning tools and tools whose geometry is invalid.
    ObstacleField(const geom3d::Mesh& obstacles, const tooling::Tool& tool,
                  const tooling::Holder* holder, double clearance,
                  ToolReach reach = ToolReach::Whole, double touch = kShankTouch);
    ~ObstacleField();
    ObstacleField(ObstacleField&&) noexcept;
    ObstacleField& operator=(ObstacleField&&) noexcept;

    /// Lowest safe tip height at `xy`; -infinity where nothing is within reach. `piece`, when
    /// given, is set to the solid that sets it (pieceName), where something is within reach.
    double safeHeight(const Vec2& xy, std::size_t* piece = nullptr) const;
    /// No tip position above this height comes near the obstacles.
    double ceiling() const noexcept;
    /// Largest radius of the assembly with the clearance: obstacles farther away in XY than
    /// this never matter.
    double reach() const noexcept;
    /// Bounds of the obstacle mesh.
    const geom3d::Aabb3& bounds() const noexcept;
    /// Radius of the narrowest solid plus the clearance: the cutting part's, when it is one.
    double cutterReach() const noexcept;
    /// Number of solids the assembly is modelled with.
    std::size_t pieceCount() const noexcept;
    /// What a solid is: "tool", "tool shank" or "tool holder" (as sim::FixtureCollision names
    /// the tool's parts).
    const std::string& pieceName(std::size_t piece) const;
    bool isEmpty() const noexcept;

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

/// The places a field's tool cannot be at each tip height, as tool-centre regions (a KeepOut for
/// the level-based strategies): the safe height is sampled once on a grid over the obstacles'
/// reach within an area, and its regions above a height are located on the field itself, then
/// grown by a margin. Thread-safe; the field must outlive it.
class KeepOutMap {
public:
    /// Samples `field` over `area` (cut down to the obstacles' reach). `margin` [mm] is added
    /// round every region (with what the sampling may miss between samples), so a path that
    /// follows a region's edge within that of it stays clear of the field.
    KeepOutMap(const ObstacleField& field, const geom2d::Aabb2& area, double margin,
               CancelToken& cancel);
    ~KeepOutMap();
    KeepOutMap(KeepOutMap&&) noexcept;
    KeepOutMap& operator=(KeepOutMap&&) noexcept;

    /// Tool centres where the tip at height `z` would come nearer the obstacles than the
    /// field's clearance (outside the area: none).
    geom2d::Regions at(double z) const;

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

/// How a trimmed feed move is entered again (avoidObstacles): as the operation enters material.
struct ReEntry {
    /// Plunge: straight down from the feed height at the plunge feed. Ramp: down along the rest of
    /// the pass at the ramp angle (back and forth over it where it is shorter than the ramp) at
    /// the ramp feed. Helix: not tried (the strategies with a helix entry plan around the
    /// obstacles themselves): the stretch is left uncut.
    EntryKind entry = EntryKind::Plunge;
    double rampAngle = 0.0; ///< [rad]; 0: no ramp fits.
    /// A ramp needs at least this much of the pass ahead free [mm] (the tool radius, as a
    /// pocket's ramp needs of its loop).
    double minRampLength = 0.0;
    /// Where the tool comes down to at a rapid before it feeds into material (WCS Z): the
    /// operation's feed height.
    double feedHeight = 0.0;
    /// The top of the material (WCS Z): a cut at or above it is entered straight down from the
    /// feed height, whatever the entry, as it lies in air.
    double materialTop = 0.0;
};

struct AvoidanceParams {
    double retract = 5.0;    ///< Lowest level of the links over the obstacles (WCS Z).
    double plungeFeed = 5.0; ///< Feed of a plunge entry [mm/s].
    double rampFeed = 5.0;   ///< Feed of a ramp entry [mm/s].
    /// The way back into a trimmed cut. Unset: down from the retract height at the plunge feed
    /// (callers with no material, as in the tests of the safe heights).
    std::optional<ReEntry> reEntry;
    double chordTolerance = 0.002;
};

struct AvoidanceResult {
    std::size_t trimmedSections = 0; ///< Stretches of feed moves left out.
    double trimmedLength = 0.0;      ///< Their length [mm].
    std::size_t raisedRapids = 0;    ///< Rapids routed over the obstacles.
    std::size_t skippedHoles = 0;    ///< Drilling cycles left out.
    /// Where each of them is (the cycle's position: X and Y of the hole).
    std::vector<Vec3> skippedHolesAt;
    /// The solid of the tool that keeps each of them out (ObstacleField::pieceName).
    std::vector<std::string> skippedHolePieces;
    /// The highest tool tip height of what was left out (feed moves and holes): below it the
    /// tool did not reach; -infinity when nothing was.
    double topLeftOut = -std::numeric_limits<double>::infinity();
    /// The solids that set the heights where something was left out (ObstacleField::pieceName),
    /// from the tip up.
    std::vector<std::string> parts;

    bool changed() const noexcept {
        return trimmedSections > 0 || raisedRapids > 0 || skippedHoles > 0;
    }
};

/// Keeps a 3-axis toolpath (WCS, tool axis +Z) clear of the field's obstacles:
///  - feed moves (lines and arcs; arcs that need trimming become lines) are cut where the tool
///    would come too close; the tool rapids up to max(retract, what the obstacle needs), across
///    and down to the feed height over where the cut can go on, and enters there by the
///    `reEntry` (a plunge only with a plunge entry or into air). Where the entry does not fit,
///    the cut is left out up to the next rapid, or the next place it comes free again;
///  - rapids that would come too close go up, across and down over the obstacle instead;
///  - drilling cycles whose hole the tool cannot reach are left out;
///  - a lead-out whose cut was left out is left out too: nothing is entered again to lead off
///    a cut that is not there (#403).
/// Adds no warnings: under Avoid / trim, what it changes is what was asked for. Throws
/// Error(InvalidArgument) for multi-axis toolpaths and OperationCancelled when cancelled.
AvoidanceResult avoidObstacles(toolpath::Toolpath& path, const ObstacleField& field,
                               const AvoidanceParams& params, CancelToken& cancel);

/// Whether `path` cuts: a feed move at the cutting feed (FeedClass::Cut) of some length, or a
/// drilling cycle. Entries, leads and links alone cut nothing the operation is for.
bool cutsMaterial(const toolpath::Toolpath& path);

/// Why Avoid / trim must refuse a toolpath it trimmed (#402, #403), or empty: `emptied` when
/// the toolpath cut before the trim and cuts nothing after it (cutsMaterial), `holes` when a
/// drilling cycle left out is to refuse it too (the part: a hole deeper than the tool reaches,
/// not one under a clamp). `obstacle` names what the field holds ("the part", "the
/// workholding"); `toSetup` takes the toolpath's frame to the setup's WCS, for the hole named.
std::string trimRefusal(const AvoidanceResult& result, bool emptied, bool holes,
                        std::string_view obstacle, const Transform3& toSetup);

} // namespace ocam::strategies
