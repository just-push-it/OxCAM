// SPDX-FileCopyrightText: OxCAM contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include "ocam/document/Project.hpp"

#include <ocam/geom3d/Bounds.hpp>

#include <array>
#include <functional>
#include <optional>
#include <string>
#include <vector>

namespace ocam::document {

/// Returns the bounds of a model in the coordinates of `axes` (orthonormal columns in the
/// project frame; a project point p has coordinates axes^T p), or nullopt when the model is not
/// available.
using ModelBoundsFn =
    std::function<std::optional<geom3d::Aabb3>(const Uuid& modelId, const Mat3& axes)>;

/// Returns the largest distance of a model from the line through `point` along the unit
/// `direction` (project frame), or nullopt when the model is not available.
using ModelRadiusFn = std::function<std::optional<double>(const Uuid& modelId, const Vec3& point,
                                                          const Vec3& direction)>;

/// Returns how far a model reaches from `point` along the unit `direction` (project frame): the
/// largest direction·(v − point) over the model, never less than the exact value, or nullopt when
/// the model is not available.
using ModelReachFn = std::function<std::optional<double>(const Uuid& modelId, const Vec3& point,
                                                         const Vec3& direction)>;

/// How a stock's `position` along one WCS axis places it (DL-0038).
enum class StockPositionUse {
    /// Not at all: the stock is placed otherwise (sized from the part, an earlier setup's, a
    /// bar across its axis, stock of earlier files kept in the project frame).
    None,
    /// Fixed stock along a box's axes or a bar's (cylinder, tube, hex) own axis: from its centre
    /// or a side, by the offset.
    Side,
    /// Stock moved from where it is placed by a centre offset that is not 0, as files of earlier
    /// versions moved any stock ("Base X/Y/Z"), where the position takes no side.
    Shift,
};

/// How `stock.position[axis]` places the stock. Side and Shift are the positions the setup
/// page shows; the others are not used.
StockPositionUse stockPositionUse(const Stock& stock, int axis) noexcept;

/// Along one WCS axis: the low and high ends of stock `size` long placed by `at` on the part's
/// box `part` (a point at the origin without a model), WCS coordinates.
std::array<double, 2> stockExtent(const StockPosition& at, double size, const geom3d::Aabb3& part,
                                  int axis);

/// The position from `side` that keeps stock from `lo` to `hi` along WCS `axis` where it is.
StockPosition stockPositionFrom(StockSide side, double lo, double hi, const geom3d::Aabb3& part,
                                int axis);

/// The stock beyond the part's box along each WCS axis, at its − and + sides [mm] (negative:
/// the part sticks out), from the stock's bounds along the WCS axes. Nullopt without a model, for
/// stock from an earlier setup, or when either cannot be resolved.
std::optional<std::array<std::array<double, 2>, 3>>
stockAroundPart(const Project& project, const Setup& setup, const ModelBoundsFn& modelBounds,
                const ModelRadiusFn& modelRadius = {}, const ModelReachFn& modelReach = {});

/// The WCS axis a pair of a hex stock's flats faces: `stock.flats`, or the axis after the bar's
/// own (X, Y, Z, X) when that is the bar's axis (DL-0098).
int hexFlatsAxis(const Stock& stock) noexcept;

/// Whether the axes (columns, in a model's frame) all run along the model's own, either way: as
/// near as STEP files write directions.
bool alongModelAxes(const Mat3& inModel);

/// Whether a setup's part or stock model is turned from its stock's or its WCS's axes: what a
/// project from before 0.6 measured too large (#554).
bool isMeasuredTurned(const Project& project, const Setup& setup);

/// The box a project from before 0.6 measured `model` by along `axes`, while the setup's stock is
/// still the one it had (WorkedOutStock::earlier), or null.
const geom3d::Aabb3* earlierBox(const Setup& setup, const Uuid& model, const Mat3& axes);

/// The middle of the box of a lathe setup's part, in the coordinates of `axes`, where the part is
/// only turned about the spindle (the WCS Z) from the WCS's axes: the middle of the part's own
/// box, so that turning it does not change the line it is turned about. Nullopt otherwise.
std::optional<Vec3> middleTurnedAboutSpindle(const Project& project, const Setup& setup,
                                             const ModelBoundsFn& modelBounds, const Mat3& axes);

/// The part's box along `axes` as stock is placed on it: its bounds, on a lathe grown to be even
/// about the spindle axis (middleTurnedAboutSpindle).
std::optional<geom3d::Aabb3> stockPartBox(const Project& project, const Setup& setup,
                                          const ModelBoundsFn& modelBounds, const Mat3& axes);

/// Works out a setup's stock from its definition (DL-0038): a box along the setup's WCS axes, or a
/// cylinder, tube or hex bar along one of them, placed on the part's box by its position (fixed
/// stock; across a bar's axis centred) or by the offsets and rounding in WCS directions (stock
/// sized from the part), and moved by any shift of an earlier file. Stock sized from the part
/// needs `modelRadius` for a cylinder or tube; a hex bar is sized from the part's reach towards
/// each of its six flats (`modelReach`; without it, from the part's bounds along the flats'
/// normals, `modelBounds`; DL-0098). Box stock with Stock::prepared carries the tenon and slots of
/// the setup's dovetail holding (`prepared`; a problem there does not fail the box). Model stock is
/// the model where its placement puts it (its bounds from `modelBounds` with identity axes).
/// FromSetup resolves the source setup's initial stock (the simulation carries what that setup
/// cut). Returns nullopt when the definition cannot be resolved (missing model, invalid reference,
/// a bore not inside the stock, a stock model that is the setup's part).
std::optional<StockShape> workOutStock(const Project& project, const Setup& setup,
                                       const ModelBoundsFn& modelBounds,
                                       const ModelRadiusFn& modelRadius = {},
                                       const ModelReachFn& modelReach = {});

/// A setup's stock: as it was last worked out (Setup::workedOut), or worked out now where it was
/// not.
std::optional<StockShape> resolveStock(const Project& project, const Setup& setup,
                                       const ModelBoundsFn& modelBounds,
                                       const ModelRadiusFn& modelRadius = {},
                                       const ModelReachFn& modelReach = {});

} // namespace ocam::document
