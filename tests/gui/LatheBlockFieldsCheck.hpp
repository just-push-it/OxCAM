// SPDX-FileCopyrightText: OxCAM contributors
// SPDX-License-Identifier: GPL-3.0-or-later
//
// The turret block editor's Tool shank and driven holder fields, and its example tool (#278).

#pragma once

#include <functional>

class QString;
class QWidget;

namespace ocam::gui {

/// --lathe-block-fields-test <dir> (#278). A block library in `dir` has a radial milling unit as
/// the Wasino MXW20 is (round shanks to 20 mm, mount type "Wasino LJ milling unit"), written in
/// fitting file version 2, before blocks said whether they are driven. In Libraries > Turret
/// Blocks and Tailstock Centres it shows: its "Tool shank" row offers Square, Round and Square or
/// round, with Round chosen; "Driven (live) tool holder" is ticked (its mount type names a milling
/// unit); the example tool in the preview is a round shank with its tip on the tool mount's axis,
/// out by the overhang. Unticked and saved, the library has it static; ticked again, driven; Square
/// or round is Both. Saves the dialog, the block on the lathe, to `dir`/lathe_block_fields.png.
/// `keepAside` places the dialog as the other checks do. Returns the exit code: 0 when every
/// check passed; each is printed.
int checkLatheBlockFields(const QString& directory, const std::function<void(QWidget&)>& keepAside);

} // namespace ocam::gui
