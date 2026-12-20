// SPDX-FileCopyrightText: OxCAM contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

namespace ocam::gui {

class MainWindow;

/// `--load-limit-test`, with --smoke-test of a project with 3D roughing (#440). On its first 3D
/// roughing operation:
/// - unset, Load limit shows the preset's radial depth and Largest engagement that width's angle;
/// - the Cutting tab has no Radial depth; another milling operation's still has it;
/// - an angle typed saves its width and shows it as the Load limit; a width typed saves it and
///   shows its angle.
/// Returns the exit code: 0 when every check passed; each check is printed.
int checkLoadLimit(MainWindow& window);

} // namespace ocam::gui
