// SPDX-FileCopyrightText: OxCAM contributors
// SPDX-License-Identifier: GPL-3.0-or-later
//
// The lock file of a project open in the GUI (ADR-0010 section 3): `part.ocam.lock` next to
// `part.ocam`, holding the process id, its start time and the computer name of the program that
// has it open. Programs that write the project from outside (`oxcam-cli edit`, `project new`,
// the `save` and `save_as` document actions behind MCP and Python) check it with
// checkLockForWrite: a lock held by another running program refuses the write; one left by a
// program that is no longer running is stale, and the write goes ahead with a warning.

#pragma once

#include <filesystem>
#include <optional>
#include <string>

namespace ocam::document {

struct LockOwner {
    long long pid = 0;
    /// When the process started, in the system's own units (0: not known). A process id the
    /// system gave again to another program after a crash does not hold the lock.
    long long started = 0;
    std::string computer;
};

/// This process, as a lock names it.
LockOwner currentLockOwner();

/// Whether the program `owner` names is running on this computer: the same process, not another
/// one given its id since.
bool lockOwnerRunning(const LockOwner& owner);

/// `part.ocam` -> `part.ocam.lock`.
std::filesystem::path lockFilePath(const std::filesystem::path& project);

enum class LockState {
    None,  ///< No lock file.
    Own,   ///< Held by this process.
    Held,  ///< Held by another running program (here, or on another computer: that cannot be
           ///< told).
    Stale, ///< Left by a program that is no longer running, or unreadable.
};

/// The state of a project's lock; `owner` gets who holds it when the file names one.
LockState projectLockState(const std::filesystem::path& project, LockOwner* owner = nullptr);

/// The message refusing to write a project held by a running program.
std::string heldMessage(const std::filesystem::path& project);

/// Before writing `project` from outside the window that may have it open: throws Error
/// (InvalidArgument, heldMessage) when another running program holds it, unless `ignoreLock`
/// (the user's explicit override, for a lock of another computer that crashed); logs a warning
/// for a stale lock. A lock of this process is no obstacle.
void checkLockForWrite(const std::filesystem::path& project, bool ignoreLock = false);

/// Holds a project's lock while it lives: creates the lock file (atomically, and only when no
/// other running program holds one), and removes it at the end if it is still this process's.
/// Not holding it is not an error: the project still opens. `held()` says whether it is held,
/// `heldBy()` who holds it instead when another program does.
class ProjectLock {
public:
    explicit ProjectLock(std::filesystem::path project);
    ~ProjectLock();
    ProjectLock(const ProjectLock&) = delete;
    ProjectLock& operator=(const ProjectLock&) = delete;

    bool held() const noexcept { return held_; }
    const std::optional<LockOwner>& heldBy() const noexcept { return heldBy_; }
    const std::filesystem::path& project() const noexcept { return project_; }

private:
    std::filesystem::path project_;
    bool held_ = false;
    bool created_ = false; ///< The file is this object's to remove.
    std::optional<LockOwner> heldBy_;
};

} // namespace ocam::document
