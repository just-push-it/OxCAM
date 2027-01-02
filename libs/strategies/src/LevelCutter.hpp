// SPDX-FileCopyrightText: OxCAM contributors
// SPDX-License-Identifier: GPL-3.0-or-later
//
// The moves that clear a level of 3D roughing (DL-0093): the way to a cut, the arc into it, the
// cut and the arc out of it.

#pragma once

#include "Clearing.hpp"
#include "LevelStock.hpp"
#include "MaterialTracer.hpp"
#include "TangentPath.hpp"

#include <ocam/foundation/Math.hpp>
#include <ocam/toolpath/PathBuilder.hpp>

#include <optional>
#include <utility>
#include <vector>

namespace ocam::strategies::detail {

/// Writes a level's moves, keeps them off what they must not touch, and takes what they cut out
/// of its stock.
class LevelCutter {
public:
    LevelCutter(toolpath::PathBuilder& b, const LevelClearing& in, const Context& ctx,
                const LevelScale& scale, LevelStock& stock, const WallLine& walls);

    /// The way into a cut: a quarter arc onto its start from the side it has cleared, tangent to
    /// it, so the tool arrives moving along the cut and is rolled into it.
    struct Entry {
        std::vector<Vec2> arc;     ///< Its points, or the cut's start alone: no arc fits.
        Vec2 along = Vec2::Zero(); ///< The cut's direction at its start.
        bool climb = true;
        /// The way the tool goes at its first point.
        Vec2 into() const;
    };
    /// The entry to a trace from `p` along a front running along `t`: it cuts nothing.
    Entry entryToTrace(const Vec2& p, const Vec2& t, bool climb) const;
    /// The entry to a cut along a wall: past its first point it may cut, within the limit (it
    /// comes in on the film and the scallops the traces left there).
    Entry entryToWall(const Vec2& p, const Vec2& t, bool climb) const;

    /// Whether the tool may stand at `p` to start a trace: inside the traces' line.
    bool allows(const Vec2& p) const { return walls_.inside(p) >= traceRoom_; }
    /// Whether the tool gets to the trace from `p` along `t` at depth, cutting nothing.
    bool linksTo(const Vec2& p, const Vec2& t, bool climb) const;
    /// Whether `enter` takes the tool to `entry` without a lift.
    bool staysDownTo(const Entry& entry);

    /// Takes the tool to `entry`, at depth where it may, else by a lift, and along its arc.
    /// Returns the way it faces at the cut's start.
    Vec2 enter(const Entry& entry);
    /// Into a closed area, at its point furthest from the edge, by the operation's helix or ramp.
    /// `stock`, where given: only where at least a quarter of the circle round its lap lies in
    /// that. Returns where the cut goes on from; none where nothing went in.
    std::optional<Pose> enterClosed(const geom2d::Regions* stock);
    /// Along a trace (out of the stock already), and off the material at its end.
    void cutTrace(const Trace& trace);
    /// Along a stretch of a wall (out of the stock already) and, with `leave`, off it at its end.
    void cutWall(const Trace& stretch, bool leave);

    /// Whether the tool is at the level's depth.
    bool atDepth() const;
    Vec2 position() const { return b_.position().head<2>(); }
    bool cutAnything() const { return cutAnything_; }
    /// A closed area left uncut: neither a helix nor a ramp fits in it, or the entry is a plunge.
    const std::optional<Vec2>& noEntry() const { return noEntry_; }
    /// The ways the tool went at depth since the last call.
    std::vector<std::vector<Vec2>> takeWays() { return std::exchange(ways_, {}); }

private:
    /// How the tool gets to an entry.
    enum class Way {
        Over, ///< A step or two at depth.
        Link, ///< At depth, cutting nothing.
        Cut,  ///< Straight at depth, cutting within the limit.
        Lift,
    };
    Way wayTo(const Entry& entry);
    void liftTo(const Entry& entry);
    Entry entry(const Vec2& p, const Vec2& t, bool climb, bool atWall) const;
    bool leadOut(const Pose& end, bool climb, double room);
    Trace alongWall(const Trace& trace) const;
    std::optional<std::pair<Vec2, double>> middle() const;

    bool open(const Vec2& p) const;
    bool openLine(const Vec2& a, const Vec2& b) const;
    bool turnsGently(const std::optional<Vec2>& from, const Vec2& to, double length) const;
    bool straightOn(const Entry& entry) const;
    bool cutsWithin(const Vec2& a, const Vec2& b, bool climb, bool keep);

    void write(const Trace& trace, std::size_t from, std::size_t to, toolpath::FeedClass kind,
               double feed, double angle);
    void sweep(const std::vector<Vec2>& way);

    toolpath::PathBuilder& b_;
    const LevelClearing& in_;
    const Context& ctx_;
    const LevelScale& scale_;
    LevelStock& stock_;
    const WallLine& walls_;
    LevelLinks links_;
    LevelLinks lifter_; ///< Never at depth.
    /// How far inside the walls' line a trace's tool positions lie at least, and a wall's.
    double traceRoom_;
    double wallRoom_;
    /// The way the tool faces at the end of its last cut: a link turns tangent out of it.
    std::optional<Vec2> heading_;
    std::vector<std::vector<Vec2>> ways_;
    bool cutAnything_ = false;
    std::optional<Vec2> noEntry_;
};

} // namespace ocam::strategies::detail
