// SPDX-FileCopyrightText: OxCAM contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#include "PostsCheckSupport.hpp"

#include "PostLibrary.hpp"
#include "probes/Probes.hpp"

#include <ocam/foundation/Json.hpp>

#include <QCoreApplication>
#include <QDeadlineTimer>
#include <QDir>
#include <QSettings>
#include <QThread>
#include <cstdio>

namespace ocam::gui::test::posts {

void Check::expect(bool ok, const QString& what) {
    std::printf("%s: %s\n", what.toUtf8().constData(), ok ? "ok" : "FAILED");
    std::fflush(stdout);
    failed_ += ok ? 0 : 1;
}

int Check::finish() const {
    std::printf("%s check: %s\n", name_, failed_ == 0 ? "all ok" : "FAILED");
    std::fflush(stdout);
    return failed_ == 0 ? 0 : 1;
}

void useEmptyLibraries(const QString& dir) {
    // A folder of the check's own in `dir`: only that is emptied, never what else is there.
    const QString own = dir + QStringLiteral("/oxcam-posts-check");
    QDir(own).removeRecursively();
    QDir().mkpath(own + QStringLiteral("/posts"));
    QDir().mkpath(own + QStringLiteral("/machines"));
    setLibraryFolder(QStringLiteral("postLibraryFolder"), own + QStringLiteral("/posts"));
    setLibraryFolder(QStringLiteral("machineLibraryFolder"), own + QStringLiteral("/machines"));
}

std::filesystem::path postsFolder() {
    return PostLibrary::folder();
}

void writeText(const std::filesystem::path& file, const std::string& text) {
    writeFileAtomic(file, text);
}

std::string readText(const std::filesystem::path& file) {
    return readFileBytes(file);
}

bool waitFor(const std::function<bool()>& done, int ms) {
    QDeadlineTimer deadline(ms);
    while (!done()) {
        if (deadline.hasExpired()) {
            return false;
        }
        QCoreApplication::processEvents(QEventLoop::AllEvents, 50);
        QThread::msleep(10);
    }
    return true;
}

PostsDialog& openPosts(MainWindow& window) {
    return *MainWindowProbe(window).openPosts();
}

} // namespace ocam::gui::test::posts
