// SPDX-FileCopyrightText: OxCAM contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <filesystem>

namespace ocam::gui {

class MainWindow;

/// Soft jaws for a vise (#558; --soft-jaws-test), in a project of its own: ticked on a made-up vise
/// in the Workholding Library, generated in the workholding window of the setup that holds the
/// part, out of date when its grip depth changes, and generated again. Saves library.png,
/// before.png, setup.png, outofdate.png, jaws.png and page.png, and the project before
/// (before.ocam) and after (soft_jaws.ocam), to `out`. The exit code of the test: 0 when all hold.
int checkSoftJaws(MainWindow& window, const std::filesystem::path& out);

} // namespace ocam::gui
