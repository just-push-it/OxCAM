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

namespace {

const QString kPostsKey = QStringLiteral("postLibraryFolder");
const QString kMachinesKey = QStringLiteral("machineLibraryFolder");

QString makePath(const QString& dir) {
    QDir().mkpath(dir);
    return dir + QStringLiteral("/oxcam-posts-check-XXXXXX");
}

QVariant settingNow(const QString& key) {
    const QSettings settings;
    return settings.contains(key) ? settings.value(key) : QVariant();
}

void restoreSetting(const QString& key, const QVariant& value) {
    QSettings settings;
    if (value.isValid()) {
        settings.setValue(key, value);
    } else {
        settings.remove(key);
    }
}

} // namespace

EmptyLibraries::EmptyLibraries(const QString& dir) : folder_(makePath(dir)) {
    if (!folder_.isValid()) {
        std::printf("cannot make a folder in %s: %s\n", dir.toUtf8().constData(),
                    folder_.errorString().toUtf8().constData());
        std::fflush(stdout);
        return;
    }
    const QString path = folder_.path();
    if (!QDir().mkpath(path + QStringLiteral("/posts")) ||
        !QDir().mkpath(path + QStringLiteral("/machines"))) {
        std::printf("cannot make the library folders in %s\n", path.toUtf8().constData());
        std::fflush(stdout);
        return;
    }
    postsBefore_ = settingNow(kPostsKey);
    machinesBefore_ = settingNow(kMachinesKey);
    setLibraryFolder(kPostsKey, path + QStringLiteral("/posts"));
    setLibraryFolder(kMachinesKey, path + QStringLiteral("/machines"));
    ok_ = true;
}

EmptyLibraries::~EmptyLibraries() {
    if (ok_) {
        restoreSetting(kPostsKey, postsBefore_);
        restoreSetting(kMachinesKey, machinesBefore_);
    }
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
