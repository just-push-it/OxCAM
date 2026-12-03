// SPDX-FileCopyrightText: OxCAM contributors
// SPDX-License-Identifier: GPL-3.0-or-later
//
// The lock file of a project open in the GUI (ADR-0010 section 3): `part.ocam.lock` next to
// `part.ocam`, holding the process id and the computer name of the program that has it open.
// Programs that write the project from outside (`oxcam-cli edit`, `project new`, MCP `save`)
// check it: a lock held by a running program refuses the write; one left by a program that is
// no longer running is stale, and the write goes ahead with a warning.

#pragma once

#include <filesystem>
#include <optional>
#include <string>

namespace ocam::document {

struct LockOwner {
    long long pid = 0;
    std::string computer;
};

/// This process, as a lock names it.
LockOwner currentLockOwner();

/// `part.ocam` -> `part.ocam.lock`.
std::filesystem::path lockFilePath(const std::filesystem::path& project);

enum class LockState {
    None,  ///< No lock file.
    Held,  ///< Held by a running program (here, or on another computer: that cannot be told).
    Stale, ///< Left by a program that is no longer running, or unreadable.
};

/// The state of a project's lock; `owner` gets who holds it when the file names one.
LockState projectLockState(const std::filesystem::path& project, LockOwner* owner = nullptr);

/// The message refusing to write a project held by a running program.
std::string heldMessage(const std::filesystem::path& project);

/// Holds a project's lock while it lives: writes the lock file, and removes it at the end if it
/// is still this process's. Failing to write one (a read-only folder) is not an error: the
/// project still opens, and `held()` says so.
class ProjectLock {
public:
    explicit ProjectLock(std::filesystem::path project);
    ~ProjectLock();
    ProjectLock(const ProjectLock&) = delete;
    ProjectLock& operator=(const ProjectLock&) = delete;

    bool held() const noexcept { return held_; }
    const std::filesystem::path& project() const noexcept { return project_; }

private:
    std::filesystem::path project_;
    bool held_ = false;
};

} // namespace ocam::document
