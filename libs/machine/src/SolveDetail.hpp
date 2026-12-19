// SPDX-FileCopyrightText: OxCAM contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include "ocam/machine/Machine.hpp"

#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace ocam::machine::detail {

/// Checks the motion span of `result.path` against the linear axis travel, and its spindle speed
/// and feed rates against the machine limits, adding errors to `result`. It never changes a
/// speed or feed (ADR-0004). A rotary track (`result.rotary`) that fits a limited axis by whole
/// turns is turned there; one that does not is refused (rotaryLimitErrors).
void applyLimits(const Machine& machine, SolveResult& result);

/// How far past a rotary axis's limit a position may stand and still be within it [deg].
inline constexpr double kRotaryLimitTolerance = 1e-9;

/// The numbers of whole turns, least to most, that bring a rotary axis's positions from `lo` to
/// `hi` [rad] within its limits `min` to `max` [rad], within kRotaryLimitTolerance (#328); nullopt
/// when no number of turns does. Whole numbers held as doubles: a limit may be of any size.
std::optional<std::pair<double, double>> wholeTurns(double lo, double hi, double min, double max);

/// The positions of the rotary axes `axes` ("A", "AC", ...) from `start` through `angles` [rad]
/// beyond the limits of an axis that is not continuous, as one error per axis naming the move,
/// the furthest angle and the limit (#328). Empty when they stay within them.
std::vector<std::string> rotaryLimitErrors(const Machine& machine, std::string_view axes,
                                           const IndexAngles& start,
                                           const std::vector<IndexAngles>& angles);

} // namespace ocam::machine::detail
