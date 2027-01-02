// SPDX-FileCopyrightText: OxCAM contributors
// SPDX-License-Identifier: GPL-3.0-or-later
//
// What the tool meets at one level of 3D roughing while it is cleared, the stock and the walls
// (DL-0093).

#pragma once

#include "Clearing.hpp"
#include "DepthField.hpp"
#include "TangentPath.hpp"

#include <ocam/foundation/Math.hpp>
#include <ocam/geom2d/Bounds.hpp>

#include <cstddef>
#include <cstdint>
#include <optional>
#include <vector>

namespace ocam::strategies::detail {

/// The measures a level's clearing works with, from the tool and the operation's settings.
struct LevelScale {
    LevelScale(const LevelClearing& in, double chordTolerance);

    double tol; ///< The chord tolerance [mm].
    /// That of the outlines which only place the starts and tell what is left: coarser, so they
    /// do not grow with every trace.
    double coarse;
    double radius;    ///< The tool's.
    double minRadius; ///< The user's smallest path radius (#332); 0: none.
    /// The cell of the grids the stock is kept on: the tool's (DL-0018), and a twelfth of the
    /// width of a straight cut at the limit at most, so a thin cut is read as finely as a thick
    /// one.
    double cell;
    geom2d::Aabb2 box; ///< What the grids cover: all the tool can touch from the area.
    double step;       ///< A trace's.
    /// How far inside the area's edge the line runs that the pass along the walls follows: a
    /// cell, so every point of it lies in a cell the links' grid of the area holds.
    double inset;
    /// How much further inside the traces keep, so that pass is the last cut at every wall (0
    /// without it).
    double gap;
    /// The largest angle of contact a cut may have: that of a straight cut one stepover wide, or
    /// the largest engagement the user set (#336), less 1° (a quarter of it at most) for what
    /// the grid rounds.
    double load;
};

/// What stands at one level's height while it is cleared: the level's own material and that of
/// other levels (LevelClearing::others). The tool meets all of it, so the load is read on all
/// of it; only the level's own draws the tool on and counts as taken.
///
/// It is kept twice: as a depth, which the load is read on, and as cells, on which a place the
/// tool is brought to, a link and a start that failed are judged (Clearing.hpp).
class LevelStock {
public:
    /// What cuts changed, to undo them.
    struct Log {
        DepthField::Log depths;
        std::vector<std::uint32_t> cells;
        /// How far it was written at some point.
        struct Mark {
            std::size_t depths;
            std::size_t cells;
        };
        Mark mark() const { return {depths.size(), cells.size()}; }
    };

    LevelStock(const LevelClearing& in, const LevelScale& scale);

    /// Cuts with the tool at `c`. Here and below: whether it took any of the level's own
    /// material to speak of (more than a film).
    bool cutAt(const Vec2& c, Log* log = nullptr);
    /// On from `a`, where the tool has cut, straight to `b`.
    bool cutOn(const Vec2& a, const Vec2& b, Log* log = nullptr);
    /// On from `from` along an arc, `length` long and turning by `turn`, to its end at `to`.
    bool cutOn(const Pose& from, double turn, double length, const Vec2& to, Log* log = nullptr);
    /// Along the points of `way`.
    void cutAlong(const std::vector<Vec2>& way);
    /// Undoes what `log` holds after `from`, and drops it from the log.
    void undo(Log& log, const Log::Mark& from = {0, 0});

    /// Whether the tool coming down at `c` would meet stock, whichever level's it is.
    bool meets(const Vec2& c) const;
    /// How far round its front the tool at `c`, facing `d` (a unit vector), meets stock [rad]:
    /// 0 beside it on the side it cuts on (climbing, its right), 90° straight ahead, 180° the
    /// far side; 0 where it meets none. What a trace is held to: stock past the limit, ahead or
    /// on the far side, means the tool is crossing it.
    double farthest(const Vec2& c, const Vec2& d, bool climb) const;
    double farthest(const Pose& s, bool climb) const { return farthest(s.p, unit(s.h), climb); }
    /// The part of the tool's front half that lies in stock there [rad]: what the pass along a
    /// wall is held to, whose way is given (stock ahead of it past a bend is its to take).
    double contact(const Vec2& c, const Vec2& d, bool climb) const;
    double contact(const Pose& s, bool climb) const { return contact(s.p, unit(s.h), climb); }

    /// Whether the level's own material lies within the tool's radius of `c`, or deeper than
    /// `depth` at `p`.
    bool ownWithin(const Vec2& c) const;
    bool ownDeeperThan(const Vec2& p, double depth) const;
    /// Whether any of what stands is not the level's own.
    bool shared() const { return own_.has_value(); }

    /// The area the cuts in `log` took [mm²].
    double area(const Log& log) const;
    const CellGrid& cells() const { return cells_; }

private:
    /// The front half of the tool's edge, its points given along the side it cuts on and ahead.
    struct Edge {
        Vec2 c;
        Vec2 side;
        Vec2 ahead;
        Vec2 at(const Vec2& f) const { return c + f.x() * side + f.y() * ahead; }
    };
    static Edge edgeAt(const Vec2& c, const Vec2& d, bool climb);
    const DepthField* own() const { return own_ ? &*own_ : nullptr; }
    double crossing(const Edge& edge, double k0, double v0, double k1, double v1) const;

    double radius_;
    double cell_;
    CellGrid cells_;
    DepthField depth_;
    std::optional<DepthField> own_; ///< The level's own, where others' stands as well.
    std::vector<Vec2> front_;       ///< Samples of the edge's front half, 0 to 180°.
    double spacing_ = 0.0;          ///< Between two of them [mm].
};

/// The line the pass along the walls runs on, LevelScale::inset inside the area's edge.
class WallLine {
public:
    WallLine(const LevelClearing& in, const LevelScale& scale);

    /// How far inside the line `p` lies [mm]; negative past it. (Within five cells of it.)
    double inside(const Vec2& p) const { return depth_.at(p); }
    /// The way off the nearest wall at `p`, a unit vector; zero where none is near.
    Vec2 off(const Vec2& p) const;
    /// Its loops as poses a step apart, on the level's side. Under a smallest path radius (#332)
    /// they are rounded to it in the area's inside corners, and marked where they go round an
    /// outside one tighter than that (round the part's corners, on arcs of the tool's radius).
    const std::vector<WallLoop>& loops() const { return loops_; }

private:
    DepthField depth_;
    double cell_;
    std::vector<WallLoop> loops_;
};

} // namespace ocam::strategies::detail
