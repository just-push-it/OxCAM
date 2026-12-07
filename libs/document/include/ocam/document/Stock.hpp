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

/// The tenon a dovetail holding holds (DL-0113): what the stock's bottom must be machined to.
/// Seen along the dovetail, flank A on the left: the tenon is `width` wide where it meets the
/// stock's shoulder and widens going down to its bottom, `depth` below.
struct DovetailTenon {
    double width = 0.0; ///< At the shoulder [mm].
    double depth = 0.0; ///< From the shoulder down to the tenon's bottom [mm].
    /// The dovetail angle of each flank, between the seat's plane and the flank [rad]: 60° for a
    /// 60° dovetail, the figure a dovetail cutter is named by (DL-0111); 90°: a straight side.
    double angleA = 0.0;
    double angleB = 0.0;
    /// The locating slots (StockHolding): each one's middle from the stock's middle along the
    /// dovetail [mm]; empty = none.
    std::vector<double> slotOffsets;
    double slotWidth = 0.0; ///< Along the dovetail [mm].
    double slotDepth = 0.0; ///< Up from the tenon's bottom [mm].

    /// The tenon's width at its bottom, its widest.
    double bottomWidth() const;
    bool operator==(const DovetailTenon&) const = default;
};

/// Box stock prepared for the setup's dovetail holding (Stock::prepared, DL-0113): the box with
/// the holding's tenon and locating slots on the side the workholding is on. `tenon` and `size`
/// are what dovetailBlank (Workholding.hpp) takes.
struct PreparedStock {
    /// The holding's tenon as the setup has it (a typed tenon width), its slots where the pins
    /// are in this stock: the holding's positions less the setup's shift along the dovetail.
    DovetailTenon tenon;
    /// The blank's axes in the project frame (orthonormal columns): X across the dovetail from
    /// flank A to flank B, Y along it, Z the workholding's up.
    Mat3 frame = Mat3::Identity();
    Vec3 origin = Vec3::Zero(); ///< The middle of the tenon's bottom, project frame.
    Vec3 size = Vec3::Zero();   ///< The stock's box across, along and up [mm].
    /// Why the blank cannot be made (no dovetail holding, a tenon wider than the stock, a slot
    /// off its length): the stock then has no solid. Empty: it can.
    std::string problem;

    /// From the blank's coordinates to the project frame.
    Transform3 toProject() const;
    bool operator==(const PreparedStock&) const = default;
};

/// Initial stock as concrete geometry: a box, a cylinder (with a bore: a tube) or a hexagonal
/// bar in the project frame, or a model of the project (its exact geometry is the model's B-rep
/// where its placement puts it).
struct StockShape {
    enum class Kind { Box, Cylinder, Hex, Model } kind = Kind::Box;
    /// Model: the model (Project::models) that is the stock. `box` holds its project-frame
    /// bounds (axes identity).
    std::optional<Uuid> model;
    /// Box stock, in the coordinates of `axes`: a project point p has box coordinates
    /// axes^T p.
    geom3d::Aabb3 box;
    /// Box: its edge directions (orthonormal columns) in the project frame. Identity for boxes
    /// given in project coordinates; the setup's WCS axes for stock offset from the model.
    Mat3 axes = Mat3::Identity();
    Vec3 base = Vec3::Zero();  ///< Cylinder, hex: centre of the bottom face.
    Vec3 axis = Vec3::UnitZ(); ///< Cylinder, hex: unit axis.
    /// Hex: the unit normal of one of its flats, across the axis (the flats are 60° apart).
    Vec3 flatNormal = Vec3::UnitY();
    double diameter = 0.0;      ///< Cylinder: the diameter. Hex: the size across flats.
    double length = 0.0;        ///< Cylinder, hex: along the axis.
    double innerDiameter = 0.0; ///< Cylinder: the bore's diameter (a tube); 0 = solid.
    /// Box: prepared for the setup's dovetail holding. The box is the stock's extent (what it
    /// was before the tenon was cut); the solid is dovetailBlank of this, where it puts it.
    std::optional<PreparedStock> prepared;

    /// Cylinder: the radius. Hex: the radius of its corners (across corners / 2), the circle
    /// that holds it.
    double outerRadius() const;
    /// Hex: the six corners of its bottom face, then the six of its top face, in the project
    /// frame, counter-clockwise about the axis.
    std::array<Vec3, 12> hexCorners() const;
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

/// Resolves a setup's stock definition (DL-0038): a box along the setup's WCS axes, or a
/// cylinder, tube or hex bar along one of them, placed on the part's box by its position (fixed
/// stock; across a bar's axis centred) or by the offsets and rounding in WCS directions (stock
/// sized from the part), and moved by any shift of an earlier file. Stock sized from the part
/// needs `modelRadius` for a cylinder or tube; a hex bar is sized from the part's reach towards
/// each of its six flats (`modelReach`; without it, from the part's bounds along the flats'
/// normals (`modelBounds`), which are larger than the part unless its own axes line up with them;
/// DL-0098). Box stock with Stock::prepared carries the tenon and slots of the setup's dovetail
/// holding (`prepared`; a problem there does not fail the box). Model stock is the model where its
/// placement puts it (its bounds from `modelBounds` with identity axes). FromSetup resolves the
/// source setup's initial stock (the simulation carries what that setup cut). Returns nullopt when
/// the definition cannot be resolved (missing model, invalid reference, a bore not inside the
/// stock, a stock model that is the setup's part).
std::optional<StockShape> resolveStock(const Project& project, const Setup& setup,
                                       const ModelBoundsFn& modelBounds,
                                       const ModelRadiusFn& modelRadius = {},
                                       const ModelReachFn& modelReach = {});

} // namespace ocam::document
