// SPDX-FileCopyrightText: OxCAM contributors
// SPDX-License-Identifier: GPL-3.0-or-later
//
// Test support (ocam_test_support): compares toolpaths for the unit tests and golden files. It
// lives here, not in ocam_toolpath, so it is not built into the programs.

#pragma once

#include <ocam/toolpath/Toolpath.hpp>

#include <optional>
#include <string>

namespace ocam::toolpath {

/// Compares two toolpaths move by move with a numeric tolerance. Returns a description of the
/// first difference, or nullopt when equivalent.
std::optional<std::string> compareToolpaths(const Toolpath& expected, const Toolpath& actual,
                                            double tolerance = 1e-5);

} // namespace ocam::toolpath
