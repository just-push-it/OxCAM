// SPDX-FileCopyrightText: OxCAM contributors
// SPDX-License-Identifier: GPL-3.0-or-later
//
// The lock file of a project open in the GUI (ADR-0010 section 3).

#include <ocam/document/Commands.hpp>
#include <ocam/document/ProjectLock.hpp>
#include <ocam/foundation/Error.hpp>
#include <ocam/foundation/Json.hpp>

#include <catch2/catch_test_macros.hpp>

#include <filesystem>
#include <fstream>
#include <string>

using namespace ocam;
using namespace ocam::document;
namespace cmd = ocam::document::commands;

namespace {

/// A folder of its own for each test case (they run in parallel).
struct Folder {
    std::filesystem::path dir;
    explicit Folder(const std::string& name)
        : dir(std::filesystem::temp_directory_path() / ("oxcam-lock-" + name)) {
        std::filesystem::remove_all(dir);
        std::filesystem::create_directories(dir);
    }
    ~Folder() {
        std::error_code ec;
        std::filesystem::remove_all(dir, ec);
    }
};

void writeLock(const std::filesystem::path& project, const Json& lock) {
    std::ofstream(lockFilePath(project), std::ios::binary) << lock.dump();
}

Json readLockJson(const std::filesystem::path& project) {
    std::ifstream in(lockFilePath(project), std::ios::binary);
    return Json::parse(in);
}

std::string utf8(const std::filesystem::path& p) {
    const std::u8string text = p.u8string();
    return std::string(text.begin(), text.end());
}

} // namespace

TEST_CASE("a project lock tells this process, another and a gone one apart", "[document][lock]") {
    const Folder f("states");
    const auto project = f.dir / "part.ocam";
    const LockOwner me = currentLockOwner();
    CHECK(projectLockState(project) == LockState::None);

    writeLock(project, Json{{"pid", me.pid}, {"started", me.started}, {"computer", me.computer}});
    CHECK(projectLockState(project) == LockState::Own);

    // Another computer's program cannot be asked: held.
    writeLock(project, Json{{"pid", me.pid}, {"computer", me.computer + "-elsewhere"}});
    LockOwner owner;
    CHECK(projectLockState(project, &owner) == LockState::Held);
    CHECK(owner.computer == me.computer + "-elsewhere");

    // A process that is gone, and our id given to us after another program had it: stale.
    writeLock(project, Json{{"pid", 0}, {"computer", me.computer}});
    CHECK(projectLockState(project) == LockState::Stale);
    if (me.started != 0) {
        writeLock(project,
                  Json{{"pid", me.pid}, {"started", me.started + 1}, {"computer", me.computer}});
        CHECK(projectLockState(project) == LockState::Stale);
    }
    // Unreadable: left behind.
    std::ofstream(lockFilePath(project), std::ios::binary) << "{\"pid\": 1";
    CHECK(projectLockState(project) == LockState::Stale);
}

TEST_CASE("a project lock is taken only when free, and given back only when its own",
          "[document][lock]") {
    const Folder f("hold");
    const auto project = f.dir / "part.ocam";
    const LockOwner me = currentLockOwner();
    SECTION("free, then given back") {
        {
            const ProjectLock lock(project);
            CHECK(lock.held());
            CHECK_FALSE(lock.heldBy());
            CHECK(projectLockState(project) == LockState::Own);
            const Json written = readLockJson(project);
            CHECK(written.at("pid") == me.pid);
            CHECK(written.at("program") == "OxCAM");
            // No file is left aside.
            int files = 0;
            for ([[maybe_unused]] const auto& e : std::filesystem::directory_iterator(f.dir)) {
                ++files;
            }
            CHECK(files == 1);
        }
        CHECK(projectLockState(project) == LockState::None);
    }
    SECTION("another program's lock stays as it is") {
        const Json other{{"pid", 4242}, {"computer", "another computer"}};
        writeLock(project, other);
        {
            const ProjectLock lock(project);
            CHECK_FALSE(lock.held());
            REQUIRE(lock.heldBy());
            CHECK(lock.heldBy()->computer == "another computer");
        }
        CHECK(readLockJson(project) == other); // not overwritten, and not removed after
    }
    SECTION("a second lock of this process leaves the file to the first") {
        const ProjectLock first(project);
        {
            const ProjectLock second(project);
            CHECK(second.held());
        }
        CHECK(projectLockState(project) == LockState::Own);
    }
    SECTION("a stale lock is taken over") {
        writeLock(project, Json{{"pid", 0}, {"computer", me.computer}});
        const ProjectLock lock(project);
        CHECK(lock.held());
        CHECK(projectLockState(project) == LockState::Own);
        // Moved aside in one step to take it over, and nothing is left there.
        int files = 0;
        for ([[maybe_unused]] const auto& e : std::filesystem::directory_iterator(f.dir)) {
            ++files;
        }
        CHECK(files == 1);
    }
    SECTION("a process of another user (or the system) holds it only if it started then") {
        // The system's first process: running, and not this user's to open on every system.
#if defined(_WIN32)
        constexpr long long kSystem = 4;
#else
        constexpr long long kSystem = 1;
#endif
        writeLock(project, Json{{"pid", kSystem}, {"started", 0}, {"computer", me.computer}});
        CHECK(projectLockState(project) == LockState::Held); // started unknown: assume it runs
        writeLock(project, Json{{"pid", kSystem}, {"started", 1}, {"computer", me.computer}});
        CHECK(projectLockState(project) == LockState::Stale); // its id, given again since
    }
    SECTION("a lock another program took meanwhile is not removed") {
        const Json other{{"pid", 4242}, {"computer", "another computer"}};
        {
            const ProjectLock lock(project);
            REQUIRE(lock.held());
            writeLock(project, other);
        }
        CHECK(readLockJson(project) == other);
    }
}

TEST_CASE("writing a project from outside checks its lock", "[document][lock][commands]") {
    const Folder f("write");
    const auto project = f.dir / "part.ocam";
    Document doc = cmd::newProject(Json{{"name", "Locked"}});
    const Json args{{"path", utf8(project)}};

    CHECK_NOTHROW(checkLockForWrite(project));
    writeLock(project, Json{{"pid", 4242}, {"computer", "another computer"}});
    CHECK_THROWS_AS(checkLockForWrite(project), Error);
    CHECK_NOTHROW(checkLockForWrite(project, true));
    try {
        (void)cmd::runAction(doc, "save_as", args);
        FAIL("saved a project another OxCAM has open");
    } catch (const cmd::CommandError& e) {
        CHECK(e.path() == "/path");
        CHECK(std::string(e.what()).find("part.ocam is open in OxCAM") != std::string::npos);
    }
    CHECK_FALSE(std::filesystem::exists(project));
    // The user's override, for a computer that crashed.
    Json ignore = args;
    ignore["ignore_lock"] = true;
    (void)cmd::runAction(doc, "save_as", ignore);
    CHECK(std::filesystem::exists(project));

    // This process's own lock (a window of this process has it open) is no obstacle.
    std::filesystem::remove(lockFilePath(project));
    const ProjectLock mine(project);
    REQUIRE(mine.held());
    CHECK_NOTHROW(cmd::runAction(doc, "save", Json::object()));
}
