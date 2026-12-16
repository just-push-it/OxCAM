// SPDX-FileCopyrightText: OxCAM contributors
// SPDX-License-Identifier: GPL-3.0-or-later
//
// What the Libraries > Posts checks (#262) share: printing checks, empty post and machine
// libraries of their own, files and waiting.

#pragma once

#include <QString>
#include <filesystem>
#include <functional>
#include <string>

namespace ocam::gui {

class MainWindow;
class PostsDialog;

namespace test::posts {

class Check {
public:
    explicit Check(const char* name) : name_(name) {}
    void expect(bool ok, const QString& what);
    /// Prints "<name> check: all ok" or "... FAILED" and returns the exit code.
    int finish() const;

private:
    const char* name_;
    int failed_ = 0;
};

/// Points the post and machine libraries at empty folders in a new temporary folder
/// `<dir>/oxcam-posts-check-XXXXXX`, removed at exit or at the next call; nothing that was in
/// `<dir>` is touched.
void useEmptyLibraries(const QString& dir);
std::filesystem::path postsFolder();

void writeText(const std::filesystem::path& file, const std::string& text);
std::string readText(const std::filesystem::path& file);

/// Runs the event loop until `done` or `ms` pass; returns `done()`.
bool waitFor(const std::function<bool()>& done, int ms = 5000);

/// Libraries > Posts opened from the window, shown and not modal.
PostsDialog& openPosts(MainWindow& window);

} // namespace test::posts
} // namespace ocam::gui
