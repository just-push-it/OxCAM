// SPDX-FileCopyrightText: OxCAM contributors
// SPDX-License-Identifier: GPL-3.0-or-later
//
// Folders of a setup's operations (#194): the tree the project tree shows, and what keeps the
// setup's operations in its order. Folders only group the operations: Setup::operations is the
// order they are machined in, and the tree is that order with the folders around their runs.

#pragma once

#include "ocam/document/Project.hpp"

#include <optional>
#include <vector>

namespace ocam::document {

/// An item of a setup's tree: an operation, or a folder with its items.
struct SetupItem {
    bool isFolder = false;
    Uuid id;
    std::vector<SetupItem> items; ///< A folder's, in order.

    bool operator==(const SetupItem&) const = default;
};

/// The setup's operations and folders as the project tree shows them. Each folder sits where
/// its first operation is (an empty one in front of its `before`, else at the end of its
/// parent) and holds its operations and folders in the setup's order. A reference to a folder
/// the setup does not have, or a parent that would put a folder inside itself, counts as the
/// top level.
std::vector<SetupItem> setupTree(const Setup& setup);

/// Keeps a setup's folders consistent: drops references to folders it does not have (and
/// parents that would put a folder inside itself, and an empty folder's `before` once it holds
/// operations), then puts the operations in the order of setupTree(), so that the operations of
/// each folder follow one another. Returns whether it changed anything. A setup without
/// folders is left as it is (but for an operation's folder that it does not have).
bool normalizeFolders(Setup& setup);

/// Keeps the folders an edit empties where they were: `was` is the setup before the edit. Such a
/// folder is then shown in front of the item that followed it there, if that is still beside it.
void keepEmptiedFolders(const Setup& was, Setup& setup);

const OperationFolder* findFolder(const Setup& setup, const Uuid& id);
OperationFolder* findFolder(Setup& setup, const Uuid& id);

/// Whether the item (an operation's or a folder's container, or a folder) is `folder` or lies
/// inside it. Unset (the top level) is inside no folder.
bool isWithin(const Setup& setup, const std::optional<Uuid>& item, const Uuid& folder);

/// The operations of a folder and of the folders in it, in the setup's order.
std::vector<Uuid> folderOperations(const Setup& setup, const Uuid& folder);

/// The folder and the folders inside it, the folder first, then in the tree's order.
std::vector<Uuid> folderAndInner(const Setup& setup, const Uuid& folder);

/// The item after `item` (an operation or folder) among the items of its folder or of the top
/// level, skipping those in `skip`; nullopt at the end.
std::optional<Uuid> itemAfter(const Setup& setup, const Uuid& item,
                              const std::vector<Uuid>& skip = {});

/// What an operation or a folder of the setup is in: a folder, or unset for the top level.
std::optional<Uuid> containerOf(const Setup& setup, const Uuid& item);

/// How many operations come before the item (an operation or a folder) in the tree's order:
/// where in Setup::operations it starts. nullopt when the setup has no such item.
std::optional<std::size_t> operationsBefore(const Setup& setup, const Uuid& item);

/// Every operation and folder of the setup, in the tree's order (a folder before what is in it).
std::vector<Uuid> treeOrder(const Setup& setup);

} // namespace ocam::document
