// SPDX-FileCopyrightText: OxCAM contributors
// SPDX-License-Identifier: GPL-3.0-or-later
//
// Inspections (issue #438): one Pick takes a measurement's features one after the other, and the
// measurement being edited is drawn in the 3D view as a dimension.

#pragma once

#include <QString>

namespace ocam::gui {

class MainWindow;

/// --inspection-pick-test, on hole_plate.step:
/// - a distance: one press of Pick, then the plate's top and its bottom clicked in the view,
///   fills in both features and the plate's thickness as the nominal; the pick then stops;
/// - the distance is drawn in the view as a length dimension with its nominal;
/// - an angle: Pick, the top clicked, Esc: the top is kept and nothing more waits; no dimension
///   for one feature; Pick on its second feature and a side clicked gives 90 and an angle
///   dimension;
/// - a diameter on the through hole's wall (one feature: the pick stops after it) is drawn as a
///   diameter dimension;
/// - a distance on the through hole's wall alone (Esc after one click) is the hole's depth, drawn
///   as a length dimension (#452);
/// - another page shows no dimension, and the inspection page shown again draws it again.
/// Returns the exit code: 0 when every check passed; each check is printed.
int checkInspectionPicks(MainWindow& window);

/// --inspection-dimension-screenshots <prefix>, on hole_plate.step: a distance between the
/// plate's sides, the through hole's diameter, the angle between the top and a side and the
/// through hole's depth (a distance on its wall), each selected on the inspection page in turn,
/// the window saved as <prefix>_distance.png, <prefix>_diameter.png, <prefix>_angle.png and
/// <prefix>_hole.png; then the open type list as <prefix>_types.png. Returns 0 when all are
/// saved.
int screenshotInspectionDimensions(MainWindow& window, const QString& prefix);

} // namespace ocam::gui
