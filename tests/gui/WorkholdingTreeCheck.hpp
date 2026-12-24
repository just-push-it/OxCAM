// SPDX-FileCopyrightText: OxCAM contributors
// SPDX-License-Identifier: GPL-3.0-or-later
//
// The workholding library's list: jaw sets under the chucks they fit (#556).

#pragma once

#include <filesystem>

class QString;

namespace ocam::gui {

/// --workholding-tree-test (#556): fills the (throwaway) library `folder`, which holds copies of
/// the test chuck and vise, with two chucks of one jaw interface, two jaw sets that fit both, a
/// set that fits neither and the vise, saves a picture of the window to `screenshot`, then works
/// on a set from its place under either chuck: selects, edits, leaves with unsaved changes
/// (Cancel, Save, Discard), changes interfaces, duplicates, deletes, exports and imports. Returns
/// the exit code: 0 when every check passed; each is printed.
int checkWorkholdingTree(const std::filesystem::path& folder, const QString& screenshot);

} // namespace ocam::gui
