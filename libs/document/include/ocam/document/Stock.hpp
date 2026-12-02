// SPDX-FileCopyrightText: OxCAM contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include "ocam/document/Project.hpp"

#include <ocam/geom3d/Bounds.hpp>

#include <array>
#include <functional>
#include <optional>

namespace ocam::document {

/// Initial stock as concrete geometry: a box or a cylinder (with a bore: a tube) in the project
/// frame, or a model of the project (its exact geometry is the model's B-rep where its
/// placement puts it).
struct StockShape {
    enum class Kind { Box, Cylinder, Model } kind = Kind::Box;
    /// Model: the model (Project::models) that is the stock. `box` holds its project-frame
    /// bounds (axes identity).
    std::optional<Uuid> model;
    /// Box stock, in the coordinates of `axes`: a project point p has box coordinates
    /// axes^T p.
    geom3d::Aabb3 box;
    /// Box: its edge directions (orthonormal columns) in the project frame. Identity for boxes
    /// given in project coordinates; the setup's WCS axes for stock offset from the model.
    Mat3 axes = Mat3::Identity();
    Vec3 base = Vec3::Zero();  ///< Cylinder: centre of the bottom face.
    Vec3 axis = Vec3::UnitZ(); ///< Cylinder: unit axis.
    double diameter = 0.0;
    double length = 0.0;
    double innerDiameter = 0.0; ///< Cylinder: the bore's diameter (a tube); 0 = solid.

    /// Project-frame bounds.
    geom3d::Aabb3 bounds() const;
    /// Box: rotation from box coordinates to the project frame.
    Transform3 boxToProject() const;
    /// Box: the eight corners in the project frame.
    std::array<Vec3, 8> corners() const;
    bool operator==(const StockShape&) const = default;
};

/// Returns the bounds of a model in the coordinates of `axes` (orthonormal columns in the
/// project frame; a project point p has coordinates axes^T p), or nullopt when the model is not
/// available.
using ModelBoundsFn =
    std::function<std::optional<geom3d::Aabb3>(const Uuid& modelId, const Mat3& axes)>;

/// Returns the largest distance of a model from the line through `point` along the unit
/// `direction` (project frame), or nullopt when the model is not available.
using ModelRadiusFn = std::function<std::optional<double>(const Uuid& modelId, const Vec3& point,
                                                          const Vec3& direction)>;

/// How a stock's `position` along one WCS axis places it (DL-0038).
enum class StockPositionUse {
    /// Not at all: the stock is placed otherwise (sized from the part, an earlier setup's, a
    /// bar across its axis, stock of earlier files kept in the project frame).
    None,
    /// Fixed stock along a box's axes or a cylinder's or tube's own axis: from its centre or a
    /// side, by the offset.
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
                const ModelRadiusFn& modelRadius = {});

/// Resolves a setup's stock definition (DL-0038): a box along the setup's WCS axes, or a
/// cylinder or tube along one of them, placed on the part's box by its position (fixed stock;
/// across a bar's axis centred) or by the offsets and rounding in WCS directions (stock sized
/// from the part), and moved by any shift of an earlier file. Stock sized from the part needs
/// `modelRadius` for a cylinder or tube. Model stock is the model where its placement puts it
/// (its bounds from `modelBounds` with identity axes). FromSetup resolves the source setup's
/// initial stock (the simulation carries what that setup cut). Returns nullopt when the
/// definition cannot be resolved (missing model, invalid reference, a bore not inside the stock,
/// a stock model that is the setup's part).
std::optional<StockShape> resolveStock(const Project& project, const Setup& setup,
                                       const ModelBoundsFn& modelBounds,
                                       const ModelRadiusFn& modelRadius = {});

} // namespace ocam::document
