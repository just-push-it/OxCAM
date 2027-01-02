// SPDX-FileCopyrightText: OxCAM contributors
// SPDX-License-Identifier: GPL-3.0-or-later
//
// The traces that clear a level of 3D roughing: the tool follows the material at the engagement
// limit, in arcs tangent to each other (DL-0093).

#pragma once

#include "LevelStock.hpp"
#include "TangentPath.hpp"

#include <ocam/foundation/Cancel.hpp>
#include <ocam/foundation/Math.hpp>

#include <cstddef>
#include <optional>
#include <vector>

namespace ocam::strategies::detail {

/// A way the tool takes at depth, a step from pose to pose, and what it cut of the stock.
struct Trace {
    std::vector<Pose> way;
    /// The poses it turned to on the spot: each stands where the one before it does.
    std::vector<std::size_t> corners;
    bool climb = true;        ///< The side it cut on: the material on its right (DL-0127).
    double turnRadius = 0.0;  ///< The tightest it could turn [mm].
    bool cut = false;         ///< Whether it took any of the level's own material.
    std::size_t firstCut = 0; ///< The pose before the first step that did.
    LevelStock::Log log;      ///< To undo it.
};

/// Follows a level's material: each step is an arc, tangent to the last one, turning as far into
/// the material as it may. A step may be taken where the tool keeps inside the walls' line and
/// within the engagement limit, and where from its end it can still turn out of the material, as
/// tightly as it may turn at all, keeping within both. So it never comes to a place it would have
/// to turn on the spot in, and it runs onto a wall tangent to it and along it.
class MaterialTracer {
public:
    /// How a trace goes.
    struct Rule {
        bool climb = true;       ///< The material on its right, else on its left.
        double turnRadius = 0.0; ///< The tightest it turns, either way [mm].
        double line = 0.0;       ///< How far inside the walls' line it keeps [mm].
    };
    MaterialTracer(LevelStock& stock, const WallLine& walls, const LevelScale& scale,
                   const Rule& rule, const CancelToken& cancel);

    /// Cuts from `start`, at depth and just clear of the material or in the cut already, to where
    /// the material ends or no further step may be taken. What follows its last step that took
    /// any is dropped, and is not cut.
    Trace trace(const Pose& start);

    /// The way to face at `p` for a trace along a front of the material that runs along `front`:
    /// that way, or turned out of the material as far as it takes for the tool to get out again.
    Vec2 facing(const Vec2& p, const Vec2& front) const;

private:
    struct Step {
        Pose end;
        double turn = 0.0;
        double length = 0.0;
    };
    std::optional<Step> next(const Pose& at) const;
    std::optional<Step> byWall(const Pose& at) const;
    std::optional<Pose> turnedOnTheSpot(const Pose& at) const;

    double load(const Pose& s) const { return stock_.farthest(s, rule_.climb); }
    double room(const Vec2& p) const { return walls_.inside(p) - rule_.line; }
    bool keepsInside(const Pose& from, double turn, double length) const;
    bool keepsToLimit(const Pose& from, double turn, double length) const;
    bool mayStep(const Pose& from, double turn) const;
    bool getsOut(Pose s) const;
    double into(const Pose& s, const Vec2& off) const;
    Pose onLine(Pose s) const;
    /// The turn from `most` into the material down to the tightest out of it that is the deepest
    /// `may` allows.
    template <typename May> std::optional<double> deepest(double most, const May& may) const;

    LevelStock& stock_;
    const WallLine& walls_;
    const LevelScale& scale_;
    Rule rule_;
    const CancelToken& cancel_;
    double sense_;              ///< The way it turns into the material: +1 left, -1 right.
    double most_;               ///< The most it turns in one step [rad].
    double leastLandingRadius_; ///< The tightest it turns onto a wall [mm].
    // Turning out of the material is looked ahead at a little wider than it may, so it can
    // always be made.
    double outRadius_;
    double outTurn_; ///< In one step [rad].
    int outSteps_;   ///< To turn square to where it faced.
};

} // namespace ocam::strategies::detail
