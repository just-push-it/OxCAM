// SPDX-FileCopyrightText: OxCAM contributors
// SPDX-License-Identifier: GPL-3.0-or-later
//
// Placing a model of the project relative to another one (DL-0096): aligning a picked face, edge
// or vertex with one on the other model, turning it about the project axes, and putting one of
// its sides at an offset from the other model's. Each gives a new ModelEntry::placement, which
// stays an ordinary origin and orientation the model page shows and edits as numbers.

#pragma once

#include "ocam/document/Project.hpp"

#include <ocam/geom3d/Bounds.hpp>

namespace ocam::document {

class Document;

/// A picked face, edge or vertex of a model as alignment sees it, project frame.
struct AlignFeature {
    enum class Kind {
        Plane,  ///< A flat face: `point` on it, `direction` its outward normal.
        Line,   ///< A straight edge or a round face's axis: `point` on it, `direction` along it.
        Circle, ///< A circular edge: `point` its centre, `direction` its axis.
        Point,  ///< A vertex (or another face or edge): `point`; `direction` a face's outward
                ///< normal there, else zero.
    };
    Kind kind = Kind::Point;
    Vec3 point = Vec3::Zero();
    Vec3 direction = Vec3::Zero();
};

/// The placement that brings `moving` (a feature of the model placed at `placement`) onto
/// `target` (a feature of another model). First the model turns about `moving`'s point, by the
/// smallest turn:
/// - a face onto a face: their normals opposed, the faces against each other (`flip`: the same
///   way, flush);
/// - an edge or axis onto an edge or axis (straight or circular): parallel, whichever way is
///   nearer (`flip`: the other way);
/// - anything else does not turn.
/// Then it moves the least that makes them coincide: onto a face, `moving`'s point onto its
/// plane; onto a straight edge or a round face's axis, onto that line; onto a circle or a point,
/// onto its centre or the point. `offset` then moves it on along the target face's normal (away
/// from the face), or onto another target, along a circle's axis, a point's face normal or
/// `moving`'s own face's inward normal (away from where that face points); a line target with
/// no face moving onto it takes no offset. Throws Error(InvalidArgument) for zero directions
/// where a direction is needed.
Frame alignedPlacement(const Frame& placement, const AlignFeature& moving,
                       const AlignFeature& target, double offset = 0.0, bool flip = false);

/// The placement turned by `angle` [rad] about the line through `pivot` along `axis` (project
/// frame). Throws Error(InvalidArgument) for a zero axis.
Frame rotatedPlacement(const Frame& placement, const Vec3& axis, double angle, const Vec3& pivot);

/// A side of a box along one axis.
enum class BoxSide {
    Min,    ///< Its lowest coordinate.
    Middle, ///< Its middle.
    Max,    ///< Its highest coordinate.
};

/// The placement moved along project axis `axis` (0 = X, 1 = Y, 2 = Z) only, so that side `side`
/// of `moving` (the model's project-frame box now) is at side `side` of `target` (the other
/// model's box) plus `offset`: outwards for Min and Max (Max: +offset, Min: -offset), along +axis
/// for Middle. For example, a stock model's top 2 mm above the part's: Max, offset 2.
Frame offsetFromSide(const Frame& placement, const geom3d::Aabb3& moving,
                     const geom3d::Aabb3& target, int axis, BoxSide side, double offset);

/// The placement's orientation as turns [rad] about the project X, then Y, then Z axis (fixed
/// axes: R = Rz(z) Ry(y) Rx(x)), Y within [-pi/2, pi/2].
Vec3 placementAngles(const Frame& placement);

/// The placement with its orientation set from turns about the project X, then Y, then Z axis
/// (placementAngles); its origin stays.
Frame withPlacementAngles(const Frame& placement, const Vec3& angles);

/// The alignment feature of a picked face, edge or vertex of a project model, from its exact
/// B-rep geometry where the model is placed. Throws Error(InvalidArgument) with a message for the
/// user when the model is not loaded or the shape is no longer found.
AlignFeature alignFeatureOf(const Document& doc, const ShapeRef& shape);

/// The placement of model `moving.modelId` that aligns `moving` (on it) with `target` (on another
/// model): alignedPlacement on their exact geometry. Throws Error(InvalidArgument) with a message
/// for the user when both are on the same model, or as alignFeatureOf and alignedPlacement.
Frame alignModel(const Document& doc, const ShapeRef& moving, const ShapeRef& target,
                 double offset = 0.0, bool flip = false);

} // namespace ocam::document
