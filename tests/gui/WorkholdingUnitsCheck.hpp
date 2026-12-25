// SPDX-FileCopyrightText: OxCAM contributors
// SPDX-License-Identifier: GPL-3.0-or-later
//
// The workholding library's lengths in the default unit (#571).

#pragma once

#include <filesystem>

namespace ocam::gui {

/// --workholding-units-test (#571): with the default unit in inches and in mm, opens a vise and a
/// dovetail fixture whose sizes are no round number in either: no size changes, the lengths are
/// shown in the unit, and a value may be typed in either. The library `folder` holds copies of
/// vise.ocamhold and dovetail.ocamhold, the folder
/// it is in selfcentring_assembly.step and dovetail_pins_assembly.step: the wizard makes the same
/// workholding of them in either unit. Returns the exit code: 0 when every check passed.
int checkWorkholdingUnits(const std::filesystem::path& folder);

} // namespace ocam::gui
