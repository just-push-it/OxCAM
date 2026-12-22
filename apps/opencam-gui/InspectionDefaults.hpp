// SPDX-FileCopyrightText: OxCAM contributors
// SPDX-License-Identifier: GPL-3.0-or-later
//
// The tolerances new inspection measurements start with (Edit > Preferences > Inspection
// Tolerances, #436).

#pragma once

#include <ocam/document/Inspection.hpp>

#include <map>

namespace ocam::gui {

using ToleranceDefaults = std::map<document::MeasurementType, document::CharacteristicTolerance>;

/// By type, as kept (settings "inspectionTolerances/<type>", a tolerance in the project file's
/// form, in mm or degrees). A type the user set none for, or whose setting cannot be read, is
/// not in it: it starts at ±0.
ToleranceDefaults inspectionDefaults();
void setInspectionDefaults(const ToleranceDefaults& defaults);

/// The tolerance a new measurement of `type` starts with: the user's default, else ±0 (a note
/// has none).
document::CharacteristicTolerance startingTolerance(document::MeasurementType type);

} // namespace ocam::gui
