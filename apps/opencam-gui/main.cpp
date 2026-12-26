// SPDX-FileCopyrightText: OxCAM contributors
// SPDX-License-Identifier: GPL-3.0-or-later
//
// OxCAM desktop application. Usage: oxcam-gui [file]
// With a project (.ocam), STEP or tool library (.ocamtools) file it opens that file; without
// one, the start hub opens.
// Once a day it asks GitHub whether a newer release is out (Edit > Preferences turns it off).
// The GUI checks run a separate program, oxcam-gui-test (tests/gui), built on the same library.

#include "AppStartup.hpp"
#include "AppUpdate.hpp"
#include "MainWindow.hpp"
#include "StartHub.hpp"
#include "UpdateSystem.hpp"

#include <QApplication>
#include <QCommandLineParser>
#include <QMessageBox>
#include <QTimer>
#if defined(__APPLE__)
#include <CoreFoundation/CoreFoundation.h>
#endif

namespace {

/// Shows the start hub, unless the system started OxCAM to open a file.
void showStartHub(ocam::gui::MainWindow& window) {
    QTimer::singleShot(0, &window, [&window] {
        if (!window.askedToOpenFile()) {
            window.showStartHub();
        }
    });
}

} // namespace

int main(int argc, char** argv) {
    QApplication app(argc, argv);
    ocam::gui::prepareApplication();

    QCommandLineParser parser;
    parser.setApplicationDescription(QStringLiteral("OxCAM desktop application"));
    parser.addHelpOption();
    parser.addVersionOption();
    parser.addPositionalArgument(
        QStringLiteral("file"), QStringLiteral("Project (.ocam), STEP or tool library (.ocamtools) "
                                               "file."));
    parser.process(app);
    // Not in oxcam-gui-test, which no installer replaces, nor in the Microsoft Store's copy, which
    // may be open beside an installed one that is being updated.
    if (ocam::gui::UpdateCheck::storePage().isEmpty()) {
        ocam::gui::announceToInstaller();
        ocam::gui::AppUpdate::removeDownloads();
    }

    const ocam::gui::StartupNotes notes = ocam::gui::configureApplication(app);
    if (!notes.userFolderProblem.isEmpty()) {
        QMessageBox::warning(nullptr, QStringLiteral("OxCAM"), notes.userFolderProblem);
    }

    ocam::gui::MainWindow window;
    window.show();
    window.showDroppedBoundaryDefaults(notes.droppedBoundaries);
    // Not in oxcam-gui-test: its checks never go on the network.
    window.checkForUpdatesIfDue();
    const QStringList files = parser.positionalArguments();
    if (!files.isEmpty()) {
        window.openFile(files.front());
    } else if (ocam::gui::StartHub::showAtStartup()) {
#if defined(__APPLE__)
        // macOS hands over a double-clicked file as it finishes launching the program, and drops
        // it when a dialog is already open: the hub waits for that.
        CFNotificationCenterAddObserver(
            CFNotificationCenterGetLocalCenter(), &window,
            [](CFNotificationCenterRef, void* observer, CFNotificationName, const void*,
               CFDictionaryRef) { showStartHub(*static_cast<ocam::gui::MainWindow*>(observer)); },
            CFSTR("NSApplicationDidFinishLaunchingNotification"), nullptr,
            CFNotificationSuspensionBehaviorDeliverImmediately);
#else
        showStartHub(window);
#endif
    }
    return QApplication::exec();
}
