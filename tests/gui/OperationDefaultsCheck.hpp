// SPDX-FileCopyrightText: OxCAM contributors
// SPDX-License-Identifier: GPL-3.0-or-later
//
// Operation defaults saved by an earlier version (#409).

#pragma once

class QString;

namespace ocam::gui {

/// --check-operation-defaults (with --settings-dir): saved defaults of 3D operations with the
/// machining boundary's side (boundary_side, gone in #373) go through migrateOperationDefaults.
/// One that machined outside a boundary loses the boundary, so new operations start with none,
/// and says so once; one that machined inside keeps it. With `screenshot`, saves the window's
/// message there. Returns the exit code.
int checkOperationDefaults(const QString& screenshot);

} // namespace ocam::gui
