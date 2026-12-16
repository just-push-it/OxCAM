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
#include <QTemporaryDir>
#include <QThread>
#include <cstdio>
#include <memory>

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
    // A new folder of the check's own in `dir`, kept for the whole run and removed after it (or
    // when the next check makes its own): nothing that was there before is touched.
    static std::unique_ptr<QTemporaryDir> own;
    QDir().mkpath(dir);
    own = std::make_unique<QTemporaryDir>(dir + QStringLiteral("/oxcam-posts-check-XXXXXX"));
    if (!own->isValid()) {
        std::printf("cannot make a folder in %s: %s\n", dir.toUtf8().constData(),
                    own->errorString().toUtf8().constData());
        std::fflush(stdout);
        return;
    }
    const QString path = own->path();
    QDir().mkpath(path + QStringLiteral("/posts"));
    QDir().mkpath(path + QStringLiteral("/machines"));
    setLibraryFolder(QStringLiteral("postLibraryFolder"), path + QStringLiteral("/posts"));
    setLibraryFolder(QStringLiteral("machineLibraryFolder"), path + QStringLiteral("/machines"));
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
