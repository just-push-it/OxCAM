// SPDX-FileCopyrightText: OxCAM contributors
// SPDX-License-Identifier: GPL-3.0-or-later
//
// The simulated stock at a playback position, as the simulation shows it: the dexel stock
// meshed and coloured by the operation that cut each point (or compared with the part), or a
// turning operation's exact profile revolved. The GUI's simulation and render() both draw it.

#pragma once

#include <ocam/document/Simulate.hpp>
#include <ocam/sim/Compare.hpp>

#include <cstddef>
#include <cstdint>
#include <memory>
#include <optional>
#include <vector>

namespace ocam::view {

/// A playback position: operation (0-based), moves done and the fraction of the next.
struct SimPosition {
    int op = 0;
    std::size_t move = 0;
    double fraction = 0.0;
};

struct SimFrameRequest {
    std::shared_ptr<const document::SetupSimulation> sim;
    SimPosition target;                       ///< Within the simulation's operations and moves.
    bool compare = false;                     ///< Colour by the comparison with the part.
    sim::Rgb stockColour = sim::kStockColour; ///< Uncut stock.
    /// Where the caller's last frame left off, to go on from (the GUI's playback); null starts
    /// from the stock before the operation.
    std::shared_ptr<const sim::Stock> base;
    std::shared_ptr<const sim::LatheStock> baseLathe; ///< Turning: the same, axisymmetric.
    std::size_t from = 0;                             ///< With a base: its moves done...
    double fromFraction = 0.0; ///< ... and the fraction of the next (turning).
    /// Which operation last cut each ray before this one, when known (computed otherwise).
    std::shared_ptr<const std::vector<std::uint8_t>> cutBase;
    /// The display shows the previous frame of the same operation: only what was cut since is
    /// updated.
    bool continuing = false;
};

struct SimFrame {
    std::shared_ptr<const std::vector<std::uint8_t>> cutBase; ///< Computed for this operation.
    /// The stock after whole moves (milling), or the frame itself (turning).
    std::shared_ptr<const sim::Stock> base;
    std::shared_ptr<const sim::LatheStock> baseLathe;
    std::vector<std::shared_ptr<const sim::DisplayMesh>> chunks;
    double volume = 0.0;
    double initialVolume = 0.0;
    std::optional<sim::Comparison> comparison;
};

/// The stock of `request.target`, drawn by `display` (its chunks are the frame's).
SimFrame simulationFrame(const SimFrameRequest& request, sim::StockDisplay& display);

/// The display options the simulation draws its stock with.
sim::DisplayOptions simulationDisplayOptions(const sim::Rgb& stockColour);

/// Where the tool tip is when each move starts, and after the last (WCS).
std::vector<Vec3> moveStarts(const toolpath::Toolpath& path);

/// Where the tool is at a position (WCS tip and axis), from where it starts each move.
std::pair<Vec3, Vec3> toolPoseAt(const document::OperationSimulation& op,
                                 const std::vector<Vec3>& startTips, const SimPosition& at);

} // namespace ocam::view
