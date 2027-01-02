// SPDX-FileCopyrightText: OxCAM contributors
// SPDX-License-Identifier: GPL-3.0-or-later
//
// Test support (ocam_test_support): what a flat end mill meets along a toolpath, worked out from
// its moves alone. It shares no code with the planners, and nothing in it is read off a grid: a
// point of the stock is gone once the tool's centre has passed within its radius of it, on the
// straights and arcs as they are written.

#pragma once

#include <ocam/foundation/Math.hpp>
#include <ocam/geom2d/Bounds.hpp>
#include <ocam/toolpath/Toolpath.hpp>

#include <cstddef>
#include <cstdint>
#include <limits>
#include <optional>
#include <vector>

namespace ocam::toolpath {

/// A block of stock, cut by a flat end mill.
class CutStock {
public:
    CutStock(const geom2d::Aabb2& outline, double top, double toolRadius);

    /// Takes out what the tool sweeps on `move` from `start`. A sloped move is taken in steps,
    /// each at its higher end.
    void cut(const Vec3& start, const Move& move);
    /// The same of the first part of a level move, up to its share `u` (0 to 1): while the move is
    /// followed, until the next call of this or of cut().
    void cutSoFar(const Vec3& start, const Move& move, double u);
    /// Whether stock stands just above height `z` at `p`.
    bool stands(const Vec2& p, double z) const;

    /// How much of the front half of the tool at `c`, facing `heading`, lies in stock [rad]. Stock
    /// thinner than `film` beside the tool is not counted: it touches it, but is no cut.
    double contact(const Vec3& c, double heading, double film = 0.02) const;
    /// Whether the tool standing at `c` lies in stock, by more than `film` at its edge.
    bool meets(const Vec3& c, double film) const;

private:
    /// A way of the tool's centre at height `z`: an arc round `centre` (from `start`, over
    /// `sweep`, both as angles) or, with no radius, the straight from `a` to `b`.
    struct Pass {
        Vec2 a = Vec2::Zero();
        Vec2 b = Vec2::Zero();
        Vec2 centre = Vec2::Zero();
        double radius = 0.0;
        double start = 0.0;
        double sweep = 0.0;
        double z = 0.0;
        double distance(const Vec2& p) const;
        geom2d::Aabb2 bounds() const;
    };
    static Pass passOf(const Vec3& start, const Move& move, double from, double to);
    void add(const Pass& pass);

    geom2d::Aabb2 outline_;
    double top_;
    double radius_;
    // The passes by where they cut, so a point is checked only against those near it.
    Vec2 origin_;
    double cell_;
    int nx_;
    int ny_;
    std::vector<Pass> passes_;
    std::vector<std::vector<std::uint32_t>> near_; ///< Those that cut part of a cell.
    std::vector<double> clear_;                    ///< Down to where one cut all of it.
    std::optional<Pass> now_;                      ///< cutSoFar()'s.
};

/// The way the tool faces along a feed move from `start`, at its share `u` (0 to 1) [rad].
double headingOn(const Vec3& start, const Move& move, double u);

/// The tool at one place along a feed move that stays at its height. (Not on the entry into solid
/// stock, which cuts on all of the tool's front whatever its path: a ramp or a helix, with the flat
/// turn that ends it.)
struct CutterStep {
    Vec3 at = Vec3::Zero();
    std::size_t move = 0;
    double heading = 0.0; ///< [rad]
    double length = 0.0;  ///< Of the step that ends here [mm].
    double contact = 0.0; ///< How much of its front half lies in stock there [rad].
};

struct CutterReplay {
    CutStock stock; ///< As the toolpath leaves it.
    std::vector<CutterStep> steps;
    /// Rapids that go through stock, and feeds straight down that end in it.
    std::vector<std::size_t> rapidsInStock;
    std::vector<std::size_t> plungesInStock;
};

/// Runs `path` in a block of stock. The contact is read every `step` [mm] of the level feed moves
/// at height `z` (at every height unless given). Rapids and plunges count as in stock where it
/// reaches further in than `film` at the tool's edge [mm].
CutterReplay replayCutter(const Toolpath& path, const geom2d::Aabb2& outline, double top,
                          double toolRadius, double step = 0.1,
                          double z = std::numeric_limits<double>::quiet_NaN(), double film = 0.2);

/// The feed moves of `path` that cut deeper than `stepDown` [mm]: they meet stock that stands
/// further than that above the tool's tip, by more than `film` at the tool's edge.
std::vector<std::size_t> cutsDeeperThan(double stepDown, const Toolpath& path,
                                        const geom2d::Aabb2& outline, double top, double toolRadius,
                                        double film = 0.2);

} // namespace ocam::toolpath
