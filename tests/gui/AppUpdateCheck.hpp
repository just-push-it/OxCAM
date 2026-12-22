// SPDX-FileCopyrightText: OxCAM contributors
// SPDX-License-Identifier: GPL-3.0-or-later
//
// Updating from the app (#384, DL-0131), with releases made and signed on the spot.

#pragma once

#include <QString>

namespace ocam::gui {

class MainWindow;

/// Help > Check for Updates' answer to a newer release: installs a good one, and stops, saying
/// why, at anything wrong with it. The system's part (the publisher's signature, running the
/// installer) is a stand-in. Saves pictures of the messages in `directory`. Returns 1 when a
/// check failed.
int checkAppUpdate(MainWindow& window, const QString& directory);

/// The same with the system's own part, on a machine that is thrown away afterwards
/// (.github/scripts/test-windows-update.ps1): installs OxCAM 99.0.0 from its signed installer in
/// `directory`. This process ends with 0 when the installer takes over, with 1 when the update
/// stops.
void runRealUpdate(MainWindow& window, const QString& directory);

} // namespace ocam::gui
