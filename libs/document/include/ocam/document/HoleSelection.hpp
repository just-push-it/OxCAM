// SPDX-FileCopyrightText: OxCAM contributors
// SPDX-License-Identifier: GPL-3.0-or-later
//
// The holes a hole operation (drill, tap, thread mill, bore, back bore) can go into, and picking
// them in the Geometry tab: a hole operation machines only the holes whose faces are selected
// (#19), and picking one hole can add every hole of its size.

#pragma once

#include "ocam/document/Document.hpp"

#include <ocam/cad/Features.hpp>

#include <set>
#include <vector>

namespace ocam::document {

/// How far two holes' diameters may differ and still be the same size [mm].
inline constexpr double kHoleSizeTolerance = 0.05;

/// The holes of `model` drillable along `axisInModel` (the tool axis, in model coordinates):
/// entered from its + side. With `bosses`, the bosses a tool can go around from along it instead,
/// as holes (their free end the entry, their length the depth, a flat bottom).
std::vector<cad::Hole> holesAlongToolAxis(const cad::Model& model, const Vec3& axisInModel,
                                          bool bosses = false);

/// The holes a hole operation with the faces `selected` (1-based indices of `model`) goes into:
/// those of holesAlongToolAxis with a selected wall, and each selected face of a cylinder too
/// little of which is there to be a hole (a pocket's rounded corner, cad::partialHole), drilled
/// to its own bottom from along the tool axis (#406). In model coordinates.
std::vector<cad::Hole> selectedHolesAlongToolAxis(const cad::Model& model, const Vec3& axisInModel,
                                                  const std::set<int>& selected,
                                                  bool bosses = false);

/// Whether a hole operation goes around bosses rather than into holes (an external thread mill).
bool picksBosses(const Operation& op);

/// "Select all holes of the same size" in the Geometry tab: the holes of `picked`'s model
/// drillable along the tool axis of `setup` (the operation's frame, operationSetup) whose diameter
/// is within kHoleSizeTolerance of the hole `picked` is a wall face of. With `sameZ`, only those
/// whose top is at the same Z as its top, to modelling precision. One face for each hole: `picked`
/// for its own hole, the first wall face for the others. Holes with a face in `selected` are left
/// out (they are selected already), `picked`'s own excepted. With `bosses`, bosses instead of
/// holes. Empty when `picked` is not a wall face of such a hole.
std::vector<ShapeRef> sameSizeHoles(const Document& doc, const Setup& setup, const ShapeRef& picked,
                                    bool bosses, bool sameZ,
                                    const std::vector<ShapeRef>& selected = {});

} // namespace ocam::document
