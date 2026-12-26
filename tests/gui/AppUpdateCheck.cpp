// SPDX-FileCopyrightText: OxCAM contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#include "AppUpdateCheck.hpp"

#include "AppUpdate.hpp"
#include "Commands.hpp"
#include "HelpMenuCheck.hpp"
#include "MainWindow.hpp"
#include "ReleaseSigner.hpp"
#include "SketchEditor.hpp"
#include "probes/Probes.hpp"

#include <QApplication>
#include <QCryptographicHash>
#include <QDesktopServices>
#include <QDir>
#include <QElapsedTimer>
#include <QEventLoop>
#include <QFile>
#include <QKeyEvent>
#include <QMessageBox>
#include <QPointer>
#include <QProgressDialog>
#include <QPushButton>
#include <QSettings>
#include <QTimer>
#include <cstdio>
#include <filesystem>
#include <functional>

namespace ocam::gui {
namespace {

using test::MainWindowProbe;
using test::ReleaseSigner;

const QString kVersion = QStringLiteral("99.0.0");
const QString kInstaller = QStringLiteral("OxCAM-99.0.0-Windows-AMD64-setup.exe");
// test-windows-update.ps1 makes a certificate with these.
const Publisher kPublisher{QStringLiteral("OxCAM Test Publisher"),
                           QStringLiteral("1.3.6.1.4.1.311.97.990309390.766961637")};

void write(const QString& path, const QByteArray& bytes) {
    QFile file(path);
    if (!file.open(QIODevice::WriteOnly) || file.write(bytes) != bytes.size()) {
        std::printf("could not write %s: FAILED\n", qPrintable(path));
    }
}

QByteArray sumsOf(const QByteArray& installer, const QString& name = kInstaller) {
    return QCryptographicHash::hash(installer, QCryptographicHash::Sha256).toHex() + "  " +
           name.toUtf8() + "\n";
}

UpdateCheck::Release releaseIn(const QDir& dir) {
    UpdateCheck::Release release{
        kVersion, QStringLiteral("https://github.com/just-push-it/OxCAM/releases/tag/v99.0.0")};
    for (const QString& name :
         {kInstaller, QStringLiteral("SHA256SUMS"), QStringLiteral("SHA256SUMS.minisig")}) {
        release.files.insert(name, QUrl::fromLocalFile(dir.filePath(name)));
    }
    return release;
}

/// Answers the message boxes that open, and notes what they say.
class Answers : public QObject {
public:
    Answers() {
        connect(&timer_, &QTimer::timeout, this, [this] { look(); });
        timer_.start(30);
    }
    /// The button for each question, by a part of its text.
    std::vector<std::pair<QString, QMessageBox::StandardButton>> answers;
    /// Where to save a picture of each message, by a part of its text.
    std::vector<std::pair<QString, QString>> pictures;
    QStringList seen;

private:
    void look() {
        auto* box = qobject_cast<QMessageBox*>(QApplication::activeModalWidget());
        if (!box) {
            return;
        }
        const QString text = box->text();
        seen << text;
        for (const auto& [part, png] : pictures) {
            if (text.contains(part)) {
                box->grab().save(png);
            }
        }
        for (const auto& [part, button] : answers) {
            if (text.contains(part)) {
                if (auto* b = box->button(button)) {
                    b->click();
                    return;
                }
            }
        }
        box->reject();
    }
    QTimer timer_;
};

} // namespace

int checkAppUpdate(MainWindow& window, const QString& directory) {
    int failed = 0;
    const auto expect = [&failed](bool ok, const QString& what) {
        std::printf("%s: %s\n", qPrintable(what), ok ? "ok" : "FAILED");
        std::fflush(stdout);
        failed += ok ? 0 : 1;
    };
    QDir().mkpath(directory);
    const QDir dir(directory);
    MainWindowProbe probe(window);
    probe.saveAs(
        std::filesystem::path(dir.filePath(QStringLiteral("project.ocam")).toStdU16String()));

    const ReleaseSigner signer;
    const QByteArray installer = QByteArray("the new installer ").repeated(5000);
    const auto put = [&](const QByteArray& file, const QByteArray& sums, const ReleaseSigner& key,
                         const char* comment) {
        write(dir.filePath(kInstaller), file);
        write(dir.filePath(QStringLiteral("SHA256SUMS")), sums);
        write(dir.filePath(QStringLiteral("SHA256SUMS.minisig")),
              QByteArray::fromStdString(key.sign(sums.toStdString(), comment)));
    };
    const auto putGood = [&] {
        put(installer, sumsOf(installer), signer, "OxCAM 99.0.0");
    };

    // The stand-in for the system, and what it was asked to do.
    QString publisherProblem;
    bool installs = true;
    bool installed = true;
    int checks = 0;
    int runs = 0;
    int quits = 0;
    bool ranTheInstaller = false;
    std::function<void()> whileStarting;
    UpdateSystem system;
    system.installed = [&] {
        return installed;
    };
    system.lock = [](const QString&) {
        return std::static_pointer_cast<void>(std::make_shared<int>(0));
    };
    system.checkPublisher = [&](const QString&, const Publisher& publisher) {
        ++checks;
        return publisher.name == kPublisher.name ? publisherProblem : QStringLiteral("wrong name");
    };
    system.run = [&](const QString& path, QObject* context, std::function<void()> started,
                     std::function<void()> notStarted) {
        ++runs;
        QFile file(path);
        ranTheInstaller = file.open(QIODevice::ReadOnly) && file.readAll() == installer;
        QTimer::singleShot(50, context, installs ? started : notStarted);
        if (whileStarting) {
            whileStarting();
        }
    };
    system.quit = [&] {
        ++quits;
    };
    const UpdateIdentity identity{QString::fromStdString(signer.publicKey()), kPublisher};
    probe.setUpdates(identity, system);

    Answers answers;
    answers.pictures = {
        {QStringLiteral("Download and install"), dir.filePath(QStringLiteral("offer.png"))},
        {QStringLiteral("signed hashes name"), dir.filePath(QStringLiteral("stopped.png"))}};
    const auto yes = std::pair{QStringLiteral("Download and install"), QMessageBox::Yes};

    // Offers the release and waits until the update has ended: what its last message said.
    const auto offer = [&](const std::function<void()>& meanwhile = {}) {
        answers.seen.clear();
        checks = runs = quits = 0;
        ranTheInstaller = false;
        probe.offerRelease(releaseIn(dir));
        QElapsedTimer waited;
        waited.start();
        if (meanwhile) {
            meanwhile();
        }
        while (window.findChild<AppUpdate*>() && waited.elapsed() < 20000) {
            QApplication::processEvents(QEventLoop::AllEvents, 20);
            QApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
        }
        if (auto* unfinished = window.findChild<AppUpdate*>()) {
            expect(false, QStringLiteral("the update ends within 20 seconds"));
            delete unfinished;
        }
        return answers.seen.isEmpty() ? QString() : answers.seen.last();
    };
    const auto stopped = [&](const QString& what, const QString& why) {
        const QString said = offer();
        expect(runs == 0 && quits == 0 && said.contains(why) &&
                   said.contains(QStringLiteral("was not installed")),
               QStringLiteral("%1 stops the update: %2").arg(what, said));
    };

    putGood();
    answers.answers = {{QStringLiteral("Download and install"), QMessageBox::No}};
    offer();
    expect(answers.seen.size() == 1 && checks == 0 && runs == 0, QStringLiteral("No does nothing"));

    answers.answers = {yes};
    offer();
    expect(answers.seen.size() == 1 && checks == 1 && runs == 1 && quits == 1 && ranTheInstaller,
           QStringLiteral("a good release is installed and OxCAM closes"));

    put(installer + "x", sumsOf(installer), signer, "OxCAM 99.0.0");
    stopped(QStringLiteral("a changed installer"), QStringLiteral("signed hashes name"));
    expect(checks == 0, QStringLiteral("a changed installer's publisher is not even asked"));
    put(installer, sumsOf(installer), ReleaseSigner{}, "OxCAM 99.0.0");
    stopped(QStringLiteral("another key"), QStringLiteral("another key"));
    put(installer, sumsOf(installer), signer, "OxCAM 98.0.0");
    stopped(QStringLiteral("another release's hashes"), QStringLiteral("not for OxCAM 99.0.0"));
    put(installer, sumsOf(installer, QStringLiteral("other.exe")), signer, "OxCAM 99.0.0");
    stopped(QStringLiteral("hashes without the installer"), QStringLiteral("do not list"));
    putGood();
    write(dir.filePath(QStringLiteral("SHA256SUMS")), sumsOf("something else"));
    stopped(QStringLiteral("changed hashes"), QStringLiteral("do not match their signature"));
    putGood();
    QFile::remove(dir.filePath(QStringLiteral("SHA256SUMS.minisig")));
    stopped(QStringLiteral("a missing signature"), QStringLiteral("could not be downloaded"));
    putGood();
    QFile::remove(dir.filePath(kInstaller));
    stopped(QStringLiteral("a missing installer"), QStringLiteral("could not be downloaded"));

    putGood();
    publisherProblem = QStringLiteral("The installer is not signed.");
    stopped(QStringLiteral("a bad publisher's signature"), publisherProblem);
    publisherProblem.clear();

    installs = false;
    const QString notStarted = offer();
    expect(runs == 1 && quits == 0 && notStarted.contains(QStringLiteral("did not start")),
           QStringLiteral("without permission to install OxCAM stays open: %1").arg(notStarted));
    installs = true;

    // Unsaved changes: Cancel keeps OxCAM open, Discard goes on.
    probe.renameFirstOperation("Changed");
    answers.answers = {yes, {QStringLiteral("Save changes"), QMessageBox::Cancel}};
    offer();
    expect(checks == 1 && runs == 0 && quits == 0 && answers.seen.size() == 2,
           QStringLiteral("Cancel at the unsaved changes stops the update"));
    answers.answers = {yes, {QStringLiteral("Save changes"), QMessageBox::Discard}};
    offer();
    expect(runs == 1 && quits == 1, QStringLiteral("Discard at the unsaved changes installs"));

    // So are the changes of a sketch still open, in a project without others.
    if (const QPointer<SketchEditor> sketch = probe.newSketch(); sketch && probe.save()) {
        test::SketchEditorProbe(*sketch).draw("rectangle", {{0, 0}, {60, 30}});
        answers.answers = {yes, {QStringLiteral("Save changes"), QMessageBox::Cancel}};
        offer();
        expect(checks == 1 && runs == 0 && quits == 0 && answers.seen.size() == 2 && sketch &&
                   sketch->canUndo(),
               QStringLiteral("Cancel at an open sketch's changes stops the update"));
        if (sketch) {
            test::SketchEditorProbe(*sketch).finish(false);
        }
        probe.renameFirstOperation("Changed again");
    } else {
        expect(false, QStringLiteral("a sketch opens"));
    }

    // Cancel in the progress window.
    answers.answers = {yes};
    offer([&] {
        if (auto* progress = window.findChild<QProgressDialog*>()) {
            progress->findChild<QPushButton*>()->click();
        }
    });
    expect(runs == 0 && quits == 0 && answers.seen.size() == 1,
           QStringLiteral("Cancel while downloading stops the update"));

    // Once the installer starts, the progress window can't be closed: the installer waits for
    // OxCAM.
    bool stayed = false;
    whileStarting = [&] {
        if (auto* progress = window.findChild<QProgressDialog*>()) {
            QKeyEvent escape(QEvent::KeyPress, Qt::Key_Escape, Qt::NoModifier);
            QApplication::sendEvent(progress, &escape);
            progress->close();
            stayed = progress->isVisible();
        }
    };
    answers.answers = {yes, {QStringLiteral("Save changes"), QMessageBox::Discard}};
    offer();
    whileStarting = nullptr;
    expect(stayed && runs == 1 && quits == 1,
           QStringLiteral("closing the progress window while the installer starts does nothing "
                          "(it stayed: %1, runs: %2, OxCAM closed: %3)")
               .arg(stayed)
               .arg(runs)
               .arg(quits));

    // Where OxCAM cannot install, it offers the release's page as before.
    const QString page = QStringLiteral("Open its page on GitHub");
    installed = false;
    expect(offer().contains(page), QStringLiteral("a copy from the ZIP is offered the page"));
    installed = true;
    UpdateCheck::Release bare = releaseIn(dir);
    bare.files.remove(QStringLiteral("SHA256SUMS.minisig"));
    answers.seen.clear();
    probe.offerRelease(bare);
    expect(answers.seen.size() == 1 && answers.seen.last().contains(page),
           QStringLiteral("an unsigned release's page is offered"));
    probe.setUpdates(updateIdentity(), system);
    expect(offer().contains(page) && runs == 0,
           QStringLiteral("without the project's keys the page is offered"));

    // The Microsoft Store's copy: only the Store updates it, whatever another copy found.
    {
        QSettings settings;
        settings.setValue(QStringLiteral("updates/latestVersion"), kVersion);
        settings.remove(QStringLiteral("updates/lastCheck"));
        expect(UpdateCheck::knownNewer().has_value(),
               QStringLiteral("a found release is announced in other copies"));
        const QString store = QStringLiteral("ms-windows-store://pdp/?ProductId=TEST");
        const test::UpdateCheckProbe asStore(store);
        OpenedUrls opened;
        QDesktopServices::setUrlHandler(QStringLiteral("ms-windows-store"), &opened, "open");
        answers.seen.clear();
        window.commands().find(QStringLiteral("help.checkForUpdates"))->action->trigger();
        QDesktopServices::unsetUrlHandler(QStringLiteral("ms-windows-store"));
        expect(opened.urls == std::vector<QUrl>{QUrl(store)} && answers.seen.isEmpty(),
               QStringLiteral("Check for Updates opens the Store's page in the Store's copy"));
        window.checkForUpdatesIfDue();
        expect(!settings.contains(QStringLiteral("updates/lastCheck")),
               QStringLiteral("the Store's copy does not ask GitHub at startup"));
        expect(!UpdateCheck::knownNewer().has_value(),
               QStringLiteral("the Store's copy announces no release from GitHub"));
        settings.remove(QStringLiteral("updates/latestVersion"));
    }

    std::printf("app update check: %s\n", failed == 0 ? "all ok" : "FAILED");
    std::fflush(stdout);
    return failed == 0 ? 0 : 1;
}

void runRealUpdate(MainWindow& window, const QString& directory) {
    const QDir dir(directory);
    QFile installer(dir.filePath(kInstaller));
    if (!installer.open(QIODevice::ReadOnly)) {
        std::printf("no installer in %s: FAILED\n", qPrintable(directory));
        QApplication::exit(1);
        return;
    }
    const ReleaseSigner signer;
    const QByteArray sums = sumsOf(installer.readAll());
    write(dir.filePath(QStringLiteral("SHA256SUMS")), sums);
    write(dir.filePath(QStringLiteral("SHA256SUMS.minisig")),
          QByteArray::fromStdString(signer.sign(sums.toStdString(), "OxCAM 99.0.0")));
    // As oxcam-gui does: the installer waits for this process to end.
    announceToInstaller();
    MainWindowProbe probe(window);
    probe.setUpdates(UpdateIdentity{QString::fromStdString(signer.publicKey()), kPublisher},
                     updateSystem());
    auto* answers = new Answers;
    answers->answers = {{QStringLiteral("Download and install"), QMessageBox::Yes}};
    auto* watch = new QTimer(&window);
    QObject::connect(watch, &QTimer::timeout, &window, [answers] {
        // Anything after the offer is the reason it stopped.
        if (answers->seen.size() > 1 ||
            (answers->seen.size() == 1 &&
             !answers->seen.first().contains(QStringLiteral("Download and install")))) {
            std::printf("real update stopped: %s\n", qPrintable(answers->seen.last()));
            std::fflush(stdout);
            QApplication::exit(1);
        }
    });
    watch->start(200);
    probe.offerRelease(releaseIn(dir));
}

} // namespace ocam::gui
