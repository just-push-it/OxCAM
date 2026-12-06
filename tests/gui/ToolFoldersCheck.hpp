// SPDX-FileCopyrightText: OxCAM contributors
// SPDX-License-Identifier: GPL-3.0-or-later
//
// Drives the tool library window's import and folders (DL-0110) the way a user does, checks the
// library and the lists after each step, and saves screenshots.

#pragma once

#include <QString>
#include <QStringList>

namespace ocam::gui {

/// Returns the number of failed checks; each check is printed. Screenshots and the files the
/// check writes go in `directory`. With `files`, those are imported and shown instead (a
/// screenshot of the result, no checks of what is in them).
int checkToolFolders(const QString& directory, const QStringList& files);

} // namespace ocam::gui
