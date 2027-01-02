// SPDX-FileCopyrightText: OxCAM contributors
// SPDX-License-Identifier: GPL-3.0-or-later
//
// Clearing one Z level of 3D roughing with the cutter's engagement kept within that of a
// straight cut one stepover wide (DL-0093, IP-0004): the tool follows the remaining material in
// arcs tangent to each other, and links between cuts the lowest way that is safe.

#pragma once

#include "ocam/strategies/Strategies.hpp"
#include "ocam/strategies/Surface.hpp"

#include <ocam/geom2d/Bounds.hpp>
#include <ocam/geom2d/Region.hpp>
#include <ocam/toolpath/PathBuilder.hpp>
#include <ocam/toolpath/Toolpath.hpp>

#include <cmath>
#include <cstdint>
#include <limits>
#include <optional>
#include <span>
#include <vector>

namespace ocam::strategies::detail {

/// A boolean grid over a rectangle (cell centres at origin + (i + 1/2, j + 1/2) * cell).
class CellGrid {
public:
    CellGrid(const geom2d::Aabb2& box, double cell);

    /// Sets every cell whose centre lies in the regions to `value`.
    void fill(const geom2d::Regions& regions, bool value, double chordTolerance);
    /// False outside the grid.
    bool at(const Vec2& p) const {
        const int i = static_cast<int>(std::floor((p.x() - origin_.x()) / cell_));
        const int j = static_cast<int>(std::floor((p.y() - origin_.y()) / cell_));
        if (i < 0 || j < 0 || i >= nx_ || j >= ny_) {
            return false;
        }
        return bits_[static_cast<std::size_t>(j) * nx_ + i] != 0;
    }
    double cell() const noexcept { return cell_; }

    /// The part of the circle of `radius` around `centre` ahead of the motion (the half facing
    /// `direction`, a unit vector) on set cells, as an angle [rad]: for remaining material, the
    /// cutter's engagement (contact) angle. Sampled half a cell outside the radius, so material
    /// the tool's own sweep cleared does not show at the sides.
    double contactAngle(const Vec2& centre, double radius, const Vec2& direction) const;
    /// True when the circle of `radius` around `centre` (sampled half a cell outside it), or
    /// the centre, is on a set cell: the tool there touches material.
    bool touches(const Vec2& centre, double radius) const;
    /// True when a set cell's centre lies within `radius` of `centre`: the disk holds material.
    bool anyWithin(const Vec2& centre, double radius) const;
    /// The set cells whose centres lie within `radius` of `centre`.
    int countWithin(const Vec2& centre, double radius) const;
    /// Clears the cells within `radius` of `centre`, appending their indices to `cleared` (an
    /// undo log) when given.
    void clearDisk(const Vec2& centre, double radius,
                   std::vector<std::uint32_t>* cleared = nullptr);
    /// The same, where the cells within `radius` of `from`, a step away, are cleared already.
    void clearOn(const Vec2& from, const Vec2& centre, double radius,
                 std::vector<std::uint32_t>* cleared = nullptr);
    /// Sets the cells listed in an undo log again.
    void restore(std::span<const std::uint32_t> cells);

private:
    Vec2 origin_;
    double cell_;
    int nx_ = 0;
    int ny_ = 0;
    std::vector<std::uint8_t> bits_;
};

/// The starts of a level's traces that took nothing (#381), each with the side it cut on and
/// the material on the grid within `near` of it when it failed. A start is not tried again on
/// its side while that material stands as it was; once a cut has taken some of it, the start is
/// free again. The material near a start only ever shrinks, so a start is retried at most once
/// per change there and the retries end.
class FailedStarts {
public:
    /// `near`: how far from a start the material counts; `toolRadius`: the cuts' reach.
    FailedStarts(double near, double toolRadius) : near_(near), toolRadius_(toolRadius) {}

    /// Records a start whose trace took nothing, with the material on `grid` near it now.
    void add(const Vec2& p, bool climb, const CellGrid& grid);
    /// Whether a start at `q` on side `climb` lies within `within` of a failed one on that side.
    bool blocked(const Vec2& q, bool climb, double within) const;
    /// After cuts along `paths` (tool centres) were made on `grid`: frees each start whose
    /// material they reached and changed. Returns how many it freed.
    std::size_t update(const std::vector<std::vector<Vec2>>& paths, const CellGrid& grid);
    std::size_t size() const noexcept { return starts_.size(); }

private:
    struct Start {
        Vec2 p;
        bool climb;
        int material; ///< Set cells within `near_` when it failed.
    };
    double near_;
    double toolRadius_;
    std::vector<Start> starts_;
};

/// The engagement angle of a straight cut `width` wide with a tool of `radius`.
double engagementAngle(double width, double radius);

/// The clearing grid's cell for a tool radius (the engagement clearing's is this or finer): the
/// tool's centre keeps a cell inside the area's edge, where the passes along the edge (walls)
/// run, so a wall keeps the allowance plus that (0.15 mm at most).
double clearingCell(double toolRadius);

/// The regions with each loop simplified to `eps` (Douglas-Peucker, arcs first discretized to
/// `tol`): for offsets whose precision does not matter, or loops crowded with points.
geom2d::Regions simplified(const geom2d::Regions& regions, double eps, double tol);

/// One connected piece of a level's allowed tool-centre area and what it needs to be cleared.
struct LevelClearing {
    geom2d::Region area;       ///< Allowed tool centres (clear of the part and its allowance).
    geom2d::Regions material;  ///< The level's material, in stock space.
    geom2d::Regions forbidden; ///< Tool centres that would touch the part or its allowance.
    geom2d::Regions air;       ///< Tool centres clear of all material at and above the level.
    geom2d::Regions overhead;  ///< Tool centres under material above the level (hops avoid).
    /// Tool centres outside the area that touch neither the part and its allowance nor any
    /// material at or above the level (around the part's outside): links may pass there.
    geom2d::Regions travel;
    /// Tool centres that touch material at or above the level that is not the clearing's to cut
    /// (left to a deeper level that runs later, say): not on its grid, so links keep out.
    geom2d::Regions standing;
    /// That material itself: the cuts do not go after it, but the tool meets it all the same.
    geom2d::Regions others;
    /// Tool centres that touch what the levels above could not take over this level's column (the
    /// plug in a gap hardly wider than the tool, say), which stands to the top of the stock: no
    /// hop at the approach height goes there, and a lift to one comes down at rapid only to
    /// `tallTop`, the approach height over the stock.
    geom2d::Regions tall;
    double tallTop = 0.0;
    double toolRadius = 0.0;
    double stepover = 0.0;
    double z = 0.0;
    double approachZ = 0.0; ///< Hops within the area and feeds down start here.
    double retract = 0.0;   ///< Hops that leave the area go over this height.
    /// Entries and hops within the feed clearance of the part's allowance come down from here
    /// when it is above `approachZ`: in rest roughing, material over the part (the stair an
    /// earlier operation left) may stand above the approach height there.
    double nearPartZ = -std::numeric_limits<double>::infinity();
    bool climb = true;
    /// Under the Direction Both: each trace on whichever side starts cheaper (DL-0127); `climb`
    /// then gives the helix's and the pass along the walls' side.
    bool both = false;
    /// Into a closed area (no air to start from). Plunge: the area is left (`noEntry`), since no
    /// cut would be within the limit after it.
    EntryKind entry = EntryKind::Helix;
    double rampAngle = 0.0;
    std::optional<double> helixRadius; ///< [mm]; unset: kHelixRadiusShare r.
    /// The smallest a helix or ramp into a closed area shrinks to [mm]; unset:
    /// kMinHelixRadiusShare r. A closed area it does not fit in is left (`noEntry`).
    std::optional<double> minHelixRadius;
    /// Radius of the arcs into and out of each cut [mm]; 0: none.
    double leadRadius = 0.0;
    /// The tightest turn of the tool's centre at depth [mm]; 0: no limit. The traces turn no
    /// tighter, the pass along the walls goes round inside corners on arcs of it and stops at a
    /// tighter outside one, leads and links are arcs of it or wider, and a way that would turn
    /// tighter (a straight with corners, a feed over at an angle) lifts instead.
    double minPathRadius = 0.0;
    /// The largest engagement angle [rad]; unset: that of a straight cut one stepover wide.
    std::optional<double> maxEngagement;
    /// The last pass along the walls (the edge of the area) after the traces.
    bool wallPass = true;
    /// Material in pieces smaller than this [mm²] is not entered, nor a start or a slice that
    /// takes less.
    double minPieceArea = kMinPieceArea;
    /// The longest way at depth from one cut to the next [mm]; a longer one lifts (0: every
    /// link lifts). The user's (ZLevelRoughParams::maxStayDown).
    double maxStayDown = 0.0;
    /// Every lift goes over the retract height (`LevelLinks` case 4 only), not the lowest
    /// height that is safe.
    bool fullRetract = false;
};

/// The ways a level's clearing moves the tool from where it is to a clear point of the area
/// (an entry, a circle's centre), the lowest that is safe first (DL-0018, links). A way is
/// clear when the tool on it stays in the area or `travel`, out of `overhead` and `standing`,
/// and cuts nothing
/// (no material within its radius less a cell); the shortest clear way is straight or, around
/// what stands in between, a lattice path straightened:
/// 1. at depth (`Link`, at the link feed), when the clear way is at most `maxLink` long;
/// 2. else the feed clearance above the level's floor (a rapid), when the straight way is clear
///    with the feed clearance to the side as well: no material within the tool's radius plus
///    that, and that far off the forbidden area, whose material (the stairs over a sloped part
///    left to finer levels) the tool may graze at depth but a rapid must not (a way around
///    walls is fed, never rapid);
/// 3. else the approach height (the feed clearance over the top of the level's material),
///    straight within the area and `travel`, out of `overhead`;
/// 4. else over the retract height; with `in.fullRetract`, any lift does (never 2 or 3).
/// From 2 to 4, a rapid down to the feed clearance and a plunge feed of the rest; where the tool
/// at the end point comes within the feed clearance of the level's material to the side (an
/// entry just off it), which stands from the top of its column, the plunge feed starts at the
/// approach height.
class LevelLinks {
public:
    /// `material`: the level's material left (updated by the caller as it cuts); `box`, `cell`:
    /// its grid's. The tool goes in `in.area` and `in.travel` grown by `edge` (the clearing's
    /// own margin at the area's edge; negative: inside it), less `in.overhead` and
    /// `in.standing`. `films`, when given: material the passes leave standing (films too thin
    /// to chase), on a grid of the same cells that cutting does not clear, which rapids keep
    /// clear of as of the material (a feed at depth may cross one: it cuts a film).
    LevelLinks(const LevelClearing& in, const CellGrid& material, const geom2d::Aabb2& box,
               double cell, double edge, double maxLink, const Context& ctx,
               const CellGrid* films = nullptr);

    /// Moves the tool to `e` as above. Returns the way at depth (empty when it lifted). Given
    /// the tool's heading (`from`) and the direction it leaves `e` in (`into`), a way at depth
    /// is a turn, a straight and a turn, tangent to both, when one is clear: the tool does not
    /// stop and turn on the spot at either end. With a smallest path radius only such a way
    /// stays at depth (its turns of that radius or wider); else the tool lifts.
    std::vector<Vec2> moveTo(toolpath::PathBuilder& b, const Vec2& e,
                             const std::optional<Vec2>& from = std::nullopt,
                             const std::optional<Vec2>& into = std::nullopt) const;
    /// The clear way at depth from `a` heading `from` to `c` heading `into` of a turn, a straight
    /// and a turn (see moveTo), at most the longest link long; empty when there is none.
    std::vector<Vec2> turningWay(const Vec2& a, const Vec2& from, const Vec2& c,
                                 const Vec2& into) const;
    /// Whether the tool can feed straight from `a` to `c` at depth cutting nothing; with
    /// `rapid`, whether it keeps the feed clearance from everything to the side as well.
    bool clearLine(const Vec2& a, const Vec2& c, bool rapid = false) const;
    /// The shortest way at depth from `a` to `c` cutting nothing, at most `budget` long, on a
    /// lattice a step apart, straightened; empty when there is none.
    std::vector<Vec2> clearWay(const Vec2& a, const Vec2& c, double budget) const;

private:
    bool clearAt(const Vec2& p) const;
    /// Material, or a film left standing, within `d` of `p`: what a rapid keeps clear of.
    bool standingWithin(const Vec2& p, double d) const;

    const LevelClearing& in_;
    const CellGrid& material_;
    const CellGrid* films_;
    CellGrid linkable_;
    CellGrid rapidable_; ///< As linkable_, the feed clearance off the forbidden area.
    geom2d::Regions hopArea_;
    double cell_;
    double step_;
    double maxLink_;
    const Context& ctx_;
};

struct ClearingReport {
    bool cutAnything = false;
    /// A closed area left uncut: neither a helix nor a ramp fits in it, or the entry is a plunge (a
    /// point inside).
    std::optional<Vec2> noEntry;
    /// The level's material left standing (pieces too small or thin to chase, material the
    /// passes could not take), in stock space: not cut, for the levels under it.
    geom2d::Regions uncut;
    /// What stands of other levels' stock (LevelClearing::others).
    geom2d::Regions others;
};

/// The pieces of a clearing's material worth an entry: less the films thinner than two cells of its
/// grid, and the pieces under the smallest the user set.
geom2d::Regions worthEntering(const LevelClearing& in, const Context& ctx);

/// Clears the area by following the remaining material: each step is an arc tangent to the last
/// one, turning as far into the material as it may with the engagement within that of a straight
/// cut one stepover wide. The tool spirals round what is left without leaving it; each trace ends
/// where the material does, and the next starts at the nearest front of the material still within
/// reach, until none is. A closed area starts with a helix at its point furthest from the edge.
/// At the end the tool passes along the walls once.
ClearingReport clearLevelEngagement(toolpath::PathBuilder& b, const LevelClearing& in,
                                    const Context& ctx);

} // namespace ocam::strategies::detail
