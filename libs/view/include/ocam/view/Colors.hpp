// SPDX-FileCopyrightText: OxCAM contributors
// SPDX-License-Identifier: GPL-3.0-or-later
//
// The colours of the 3D view, 0xRRGGBB (sRGB, as the user picked them): the part, the stock,
// the toolpath move types, the selection and the background. The GUI's Preferences set them
// (ocam::gui::ViewColors); a render without the GUI uses these defaults.

#pragma once

#include <ocam/toolpath/Toolpath.hpp>

#include <cstdint>
#include <optional>

namespace ocam::view {

struct Colors {
    std::uint32_t part = 0xB8BFCC;
    /// The part while transparent stock is shown over it: something that stands out from the
    /// stock, so what is left to cut is easy to see.
    std::uint32_t partThroughStock = 0x7CD62E;
    std::uint32_t fixture = 0x6B809E;  ///< Vises, clamps and plates holding the part.
    std::uint32_t stock = 0xC4B296;    ///< Uncut material in the simulation and in-process stock.
    std::uint32_t stockBox = 0xD9A659; ///< The setup's stock, shown see-through.
    std::uint32_t rapid = 0xE64D40;
    std::uint32_t cut = 0x408CFF;
    std::uint32_t plunge = 0x1F8A33;
    std::uint32_t ramp = 0x33E6B3;
    std::uint32_t lead = 0xD959E6; ///< Lead-ins and lead-outs.
    std::uint32_t link = 0xB37400;
    std::uint32_t probe = 0x00D2D2; ///< A spindle probe's moves.
    std::uint32_t selected = 0xFF7300;
    std::uint32_t hover = 0x59CCFF;
    /// The faces and edges an operation holds (its geometry list), apart from the selection.
    std::uint32_t geometry = 0x2BC46A;
    std::uint32_t backgroundTop = 0x4D5461;
    std::uint32_t backgroundBottom = 0x14171C;
    /// The edges of the models and the stock, and the WCS triad, in one colour. Unset: edges in
    /// their model's colour, the triad as OpenCASCADE draws it.
    std::optional<std::uint32_t> lines;

    /// The colour of a move type in the toolpaths.
    std::uint32_t forMove(toolpath::FeedClass feedClass) const;

    bool operator==(const Colors&) const = default;
};

} // namespace ocam::view
