// SPDX-FileCopyrightText: OxCAM contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <QString>
#include <filesystem>

namespace ocam::gui {

class MainWindow;

/// Parallels in a vise (#557; --parallels-test), on the hole plate's project: `vise` gets its bed
/// (picked), increment, thicknesses and length in the Workholding Library; the project's setup,
/// which held the plate in that vise before, keeps its grip depth until parallels are chosen in its
/// workholding window. Saves library.png, existing.png and setup.png, and the project with the
/// parallels chosen (parallels.ocam), to `out`. The exit code of the test: 0 when all hold.
int checkParallels(MainWindow& window, const std::filesystem::path& vise,
                   const std::filesystem::path& out);

} // namespace ocam::gui
