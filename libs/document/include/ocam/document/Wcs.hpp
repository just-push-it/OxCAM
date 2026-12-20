// SPDX-FileCopyrightText: OxCAM contributors
// SPDX-License-Identifier: GPL-3.0-or-later
//
// A setup's work coordinate system from what the setup page chooses (DL-0038): its axes from the
// part's own or from picked faces and edges (WcsOrientation), its origin at a point of the
// stock's, the part's or the fixtures' box, or at a picked point, moved by an offset along the
// axes (WcsOrigin). Document::modify keeps the origin there after every change.

#pragma once

#include "ocam/document/Project.hpp"

#include <ocam/geom3d/Bounds.hpp>

#include <array>
#include <optional>

namespace ocam::document {

class Document;

/// The WCS axes of a part orientation, with `current`'s origin: the project's axes for the
/// part's own; else Z from its pick and X (or Y) from the other, made square to Z, each flipped
/// as asked. A pick not made yet keeps the current axis (the other made square to it). Throws
/// Error(InvalidArgument) with a message for the user when the two picks are parallel.
Frame orientedAxes(const WcsOrientation& orientation, const Frame& current);

/// An axis of a WcsOrientation.
enum class OrientationAxis {
    First, ///< X (XZ) or Y (YZ).
    Z,
};

/// `orientation` (XZ or YZ) with `axis` running the other way or not (the setup page's Flip),
/// `current` the frame the axes are worked out from (orientedAxes). A picked axis takes
/// AxisPick::flip. An axis without a pick keeps its line: flipping stores it as orientedAxes gives
/// it now, as an AxisPick::current flipped, so that working the axes out again does not flip it
/// again. Unflipping that leaves it unflipped, the axis it was flipped from: setOrientation and
/// setStockOrientation turn the axes back with it and then drop it (no pick again). A pick made
/// on the axis later keeps the flip. Returns `orientation` as it is for OrientationMode::Default or
/// when nothing changes.
WcsOrientation flipAxis(const WcsOrientation& orientation, OrientationAxis axis, bool on,
                        const Frame& current);

/// Sets how the setup's WCS axes are chosen and the axes (orientedAxes; the stock's axes for
/// OrientationMode::Default on a setup that has them, DL-0103). Only the WCS turns: the stock, the
/// workholding and the placement on the machine do not hang on it. The WCS origin's reference
/// stays where it is: a picked point's offset is taken into the new axes, and a box point is named
/// again along them when they are the old ones reversed or in another order (a flip, a quarter
/// turn). Throws like orientedAxes.
void setOrientation(Setup& setup, const WcsOrientation& orientation);

/// Sets the setup's stock axes (Setup::stockAxes, DL-0103) from the part's own axes or picks, as
/// orientedAxes makes WCS axes. The stock is placed on the part along them and the workholding
/// around the stock: they turn on the part together. Throws like orientedAxes, and
/// Error(InvalidArgument) for a pick on the workholding (it stands along these axes). An axis
/// flipped without a pick (AxisPick::current) is accepted.
void setStockOrientation(Setup& setup, const WcsOrientation& orientation);

/// Where a new setup's WCS origin is kept (Setup::originFrom) on its machine in `project`: on a
/// lathe, on the spindle axis at the front, the part box's top centre (the stock box's without a
/// part), as turning needs it (issue #392); on a mill, the stock box's top front left corner.
WcsOrigin defaultWcsOrigin(const Project& project, const Setup& setup);

/// Keeps the default WCS origin of the project's setups with their machine, with `before` the
/// project as it was (Document::modify): a setup moved between a mill and a lathe whose Origin
/// from is still the default of the machine it was on, and was not set in the same change, gets
/// the new machine's default (defaultWcsOrigin). An origin the user set stays as it is.
void keepDefaultWcsOrigins(Project& project, const Project& before);

/// Keeps the stock axes of the project's setups (DL-0103), with `before` the project as it was
/// (Document::modify) or none (a project just read):
/// - a mill setup without them gets the WCS axes it had, so the stock stays as it lay; a lathe
///   setup has none (its stock lies along the WCS Z, the spindle axis);
/// - when the stock axes turned on the part: a WCS that follows the stock
///   (OrientationMode::Default) and was not set in the same change turns with them, and a
///   placement left as it was is turned back by as much (SetupPlacement::rotation), so the stock
///   and its workholding stay as they are on the machine.
void keepStockAxes(Project& project, const Project* before = nullptr);

/// Keeps the work on the machine through a change of the WCS (issue #70), with `before` the
/// project as it was, `next` with its WCS origins kept (Document::modify), and `doc` measuring on
/// `next` (its models, stock and workholding): a mill setup placed by its WCS origin
/// (MountPoint::WcsOrigin, or Picked without a point), whose placement and stock axes the change
/// left as they were and whose WCS settings (axes, orientation, Origin from, a typed origin) it
/// changed, is placed by the point where the WCS as it was puts the origin on `next`
/// (MountPoint::Picked), so the work does not move. An origin that only followed the part, the
/// stock or the workholding carries the work with it, as before, also when the same change sets
/// the WCS.
void keepPlacementsInPlace(const Document& doc, const Project& before, Project& next);

/// The direction a face or edge of the part or a fixture model gives an axis, project frame:
/// a flat face's outward normal, a round face's or a circular edge's axis, a straight edge's
/// direction. Throws Error(InvalidArgument) for other faces and edges, vertices, or a model
/// that is not loaded.
Vec3 axisOfShape(const Document& doc, const ShapeRef& shape);

/// The point a face, edge or vertex of the part or a fixture model gives an origin, project
/// frame: a flat face's centre, a round face's axis (nearest its centre), a circle's centre, a
/// straight edge's middle, a vertex. Throws Error(InvalidArgument) when the model is not loaded
/// or the face or edge is no longer found.
Vec3 pointOfShape(const Document& doc, const ShapeRef& shape);

/// A reference box of the setup along its WCS axes (Origin from): per axis, the extent of the
/// stock, the part, or the fixtures (fixture models and the placed workholding together),
/// measured along the axis from the project origin. Throws Error(InvalidArgument) with a message
/// for the user when there is no such box (no model, no fixture, a stock that cannot be
/// resolved) or `from` is Point.
geom3d::Aabb3 originBox(const Document& doc, const Setup& setup, OriginFrom from);

/// The same box along `axes` (orthonormal columns, project frame): the stock's axes for the box
/// points of a placement (SetupPlacement::mountBox).
geom3d::Aabb3 workBox(const Document& doc, const Setup& setup, OriginFrom from, const Mat3& axes);

/// The point of workBox at `at` (per axis 0 = min, 1 = middle, 2 = max), project frame.
Vec3 workBoxPoint(const Document& doc, const Setup& setup, OriginFrom from,
                  const std::array<int, 3>& at, const Mat3& axes);

/// The point an origin is measured from (its offset not added), project frame. Throws like
/// originBox, pointOfShape and workholdingPoint, or Error(InvalidArgument) when a Point origin has
/// no point.
Vec3 originReference(const Document& doc, const Setup& setup, const WcsOrigin& origin);

/// The setup's WCS origin from Setup::originFrom (the reference plus the offset along the WCS
/// axes), project frame; nullopt without one. Throws like originReference.
std::optional<Vec3> resolveWcsOrigin(const Document& doc, const Setup& setup);

} // namespace ocam::document
