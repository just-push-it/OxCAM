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

#include <optional>

namespace ocam::document {

class Document;

/// The WCS axes of a part orientation, with `current`'s origin: the project's axes for the
/// part's own; else Z from its pick and X (or Y) from the other, made square to Z, each flipped
/// as asked. A pick not made yet keeps the current axis (the other made square to it). Throws
/// Error(InvalidArgument) with a message for the user when the two picks are parallel.
Frame orientedAxes(const WcsOrientation& orientation, const Frame& current);

/// Sets the setup's part orientation and its WCS axes (orientedAxes). The setup's stock,
/// workholding and placement are left as they are: Document::modify keeps them where they were
/// in the project (keepWorkInPlace). Throws like orientedAxes.
void setOrientation(Setup& setup, const WcsOrientation& orientation);

/// After a change from `before` to `next`, re-expresses in each setup's new WCS axes what is
/// given along them, so that a change of the WCS never moves anything physical (DL-0103): the
/// workholding's up and rotation, and the stock's axis, flats, sizes, positions and offsets. A
/// value the change set itself is taken as given. Stock sized from the part that the new axes
/// cannot size the same way becomes fixed stock where it was. A WCS not square to the old one
/// cannot hold a workholding or fixed stock where they are: throws Error(InvalidArgument) with a
/// message for the user. Stock sized from the part is fitted along such axes. On a lathe, whose
/// WCS Z is the spindle axis, a new Z re-chucks the part: nothing is re-expressed. `doc` is the
/// document as it is before the change (its models are `next`'s).
void keepWorkInPlace(const Document& doc, const Project& before, Project& next);

/// After a change of a setup's WCS (its axes, orientation or origin), keeps its placement on the
/// machine where it was (DL-0103): a placement by the WCS origin, when the origin moved, becomes
/// one by the point where the origin was; one by a box point follows the box's sides in the new
/// axes, or (axes not square to the old ones) becomes one by the point it was at. Run after the
/// WCS origins are kept (Document::modify). `doc` is the document as it is before the change.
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

/// The point an origin is measured from (its offset not added), project frame. Throws like
/// originBox, pointOfShape and workholdingPoint, or Error(InvalidArgument) when a Point origin has
/// no point.
Vec3 originReference(const Document& doc, const Setup& setup, const WcsOrigin& origin);

/// The setup's WCS origin from Setup::originFrom (the reference plus the offset along the WCS
/// axes), project frame; nullopt without one. Throws like originReference.
std::optional<Vec3> resolveWcsOrigin(const Document& doc, const Setup& setup);

} // namespace ocam::document
