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
        QTimer::singleShot(0, &window, [&window] { window.showStartHub(); });
    }
    return QApplication::exec();
}
