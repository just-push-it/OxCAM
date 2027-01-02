// SPDX-FileCopyrightText: OxCAM contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include "ocam/strategies/Strategies.hpp"

#include <ocam/geom2d/Clip.hpp>

#include <map>
#include <optional>
#include <vector>

namespace ocam::strategies::detail {

/// `a` and `b` as one area: united, with the hairline between edges they share (each outline is
/// traced on its own, within `slack` of the edge) filled. An offset would keep the tool a radius
/// off that hairline. Filled only within `slack` of both, so no outer wall moves.
geom2d::Regions uniteAcrossSharedEdges(const geom2d::Regions& a, const geom2d::Regions& b,
                                       double slack, const geom2d::ClipOptions& clip);

/// Where the tool centre may go at one level of a pocket.
struct LevelRoom {
    geom2d::Regions centres; ///< To clear the pocket, and the stock across its open sides.
    geom2d::Regions wide;    ///< On out through the open sides, past the stock.
    geom2d::Regions air;     ///< The places in `wide` where the whole tool is beside the stock.
};

/// The room in a pocket with open sides, or with a radius or chamfer at the foot of its walls
/// (DL-0152).
class PocketRoom {
public:
    /// The pocket over `floors`, whose areas make `opening`. `p` and `ctx` must outlive it.
    PocketRoom(const std::vector<const PocketFloor*>& floors, const geom2d::Regions& opening,
               const PocketParams& p, const Context& ctx);

    /// Neither: upright walls all round, and the room is the opening less the tool's radius and the
    /// stock to leave at every height.
    bool plain() const { return open_.empty() && feet_.empty(); }

    /// The levels of one pocket are asked for from the lowest up: each takes in where the tool goes
    /// below it.
    const LevelRoom& at(double z) const;
    /// The `centres` there as if nothing was in the way: whether the tool fits in the pocket. An
    /// obstacle at the floor does not keep it out of the levels above.
    geom2d::Regions centresWithoutObstacles(double z) const;

    /// The top of the highest radius or chamfer at the foot of the walls (-infinity: none), and
    /// all of them seen from above. Drafted walls over them are not among them.
    double footTop() const { return footTop_; }
    geom2d::Regions footPlan() const;

private:
    /// Everything the tool may cut at `z`, seen from above, and how far that reaches in the pocket
    /// itself.
    struct Area {
        geom2d::Regions inside;
        geom2d::Regions all;
    };
    LevelRoom roomAt(double z, bool aroundObstacles) const;
    Area areaAt(double z, double floorZ) const;
    /// Everything beside `inside` across the `open` runs of its outlines.
    geom2d::Regions outside(const geom2d::Regions& inside,
                            const std::vector<std::vector<Vec2>>& open) const;

    /// The pocket at the height of one ring of the tool's bottom, and how far that keeps the centre
    /// from its walls.
    struct Walls {
        geom2d::Regions inside;
        double reach = 0.0;
    };
    /// Takes off `room.wide` what goes over faces beside the pocket that were not picked, but for
    /// what it takes to cut the picked floor up to their edge.
    void keepToPicked(LevelRoom& room, const std::vector<Walls>& rings, double z) const;
    /// Finds `othersFeet_`.
    void findOthersFeet();
    /// The faces of the part beside `inside`, level with it or lower, seen from above: those as
    /// wide as the tool's radius.
    geom2d::Regions facesBeside(const geom2d::Regions& inside, double floorZ) const;
    /// Along `sides`, where the tool following the wall across from one goes over the edge: from
    /// the edge to that wall.
    geom2d::Regions coveredFromWall(const geom2d::Regions& wide, const Walls& ring,
                                    const std::vector<std::vector<Vec2>>& sides) const;
    const geom2d::Regions& partAbove(double z) const;

    const PocketParams& p_;
    const Context& ctx_;
    geom2d::ClipOptions clip_;
    double r_ = 0.0;
    double flat_ = 0.0; ///< The radius of the flat under the tool.
    geom2d::Regions opening_;
    std::vector<std::vector<Vec2>> open_;
    std::vector<PocketFloor::Foot> feet_; ///< Their plan under an overhang taken off.
    std::vector<geom2d::Regions> overhang_;
    /// What of the feet rises from a face level with the floor that was not picked, seen from
    /// above, and the open sides of the pocket without it.
    geom2d::Regions othersFeet_;
    std::vector<std::vector<Vec2>> pickedOpen_;
    double feetTop_ = 0.0;
    double footTop_ = 0.0;
    geom2d::Regions around_; ///< The stock, and the room for the tool beside it.
    mutable std::map<double, geom2d::Regions> partAbove_;
    mutable std::map<double, LevelRoom> levels_;
};

/// The way in from beside the stock to `loop`: from a place in `room.air` to the point of the loop
/// it ends at, inside `room.wide`, the shortest. None where there is none.
std::optional<std::vector<Vec2>> wayIn(const LevelRoom& room, const geom2d::Polyline& loop,
                                       double toolRadius, double tol);

} // namespace ocam::strategies::detail
