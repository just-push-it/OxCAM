// SPDX-FileCopyrightText: OxCAM contributors
// SPDX-License-Identifier: GPL-3.0-or-later
//
// OxCAM desktop application. Usage: oxcam-gui [file]
// With a project (.ocam), STEP or tool library (.ocamtools) file it opens that file; without
// one, the start hub opens.
// Once a day it asks GitHub whether a newer release is out (Edit > Preferences turns it off).
// The GUI checks run a separate program, oxcam-gui-test (tests/gui), built on the same library.

#include "AppStartup.hpp"
#include "MainWindow.hpp"
#include "StartHub.hpp"

#include <QApplication>
#include <QCommandLineParser>
#include <QTimer>
#include <string>
#include <vector>

#ifdef Q_OS_WIN
#include <qt_windows.h>
#include <sddl.h>
#endif

namespace {

// Tells the Windows installer and uninstaller (packaging/windows/oxcam.iss, AppMutex) that OxCAM
// is open, so they ask the user to close it rather than replace its files. One mutex for this
// session and one for all; everyone may look at them, also an installer run as another user.
// Windows removes them when the program ends.
void announceToInstaller() {
#ifdef Q_OS_WIN
    SECURITY_ATTRIBUTES attributes{sizeof(SECURITY_ATTRIBUTES), nullptr, FALSE};
    // SYNCHRONIZE for everyone, all access for the system and administrators.
    ConvertStringSecurityDescriptorToSecurityDescriptorW(
        L"D:(A;;0x100000;;;WD)(A;;GA;;;SY)(A;;GA;;;BA)", SDDL_REVISION_1,
        &attributes.lpSecurityDescriptor, nullptr);
    // Asking for no more than that, every further window holds them too: CreateMutexW would ask for
    // all access and get nothing, and closing the first window would hide the others.
    CreateMutexExW(&attributes, L"OxCAM-GUI", 0, SYNCHRONIZE);
    CreateMutexExW(&attributes, L"Global\\OxCAM-GUI", 0, SYNCHRONIZE);
    LocalFree(attributes.lpSecurityDescriptor);
#endif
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
    announceToInstaller();

    const std::vector<std::string> droppedBoundaries = ocam::gui::configureApplication(app);

    ocam::gui::MainWindow window;
    window.show();
    window.showDroppedBoundaryDefaults(droppedBoundaries);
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
