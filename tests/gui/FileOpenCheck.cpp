// SPDX-FileCopyrightText: OxCAM contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#include "FileOpenCheck.hpp"

#include "Commands.hpp"
#include "MainWindow.hpp"
#include "SetupPlacementPanel.hpp"
#include "SketchEditor.hpp"
#include "StartHub.hpp"
#include "probes/Probes.hpp"

#include <ocam/document/Document.hpp>

#include <QAction>
#include <QApplication>
#include <QDialog>
#include <QDir>
#include <QElapsedTimer>
#include <QEventLoop>
#include <QFile>
#include <QFileOpenEvent>
#include <QMessageBox>
#include <QPointer>
#include <QPushButton>
#include <QTimer>
#include <cstdio>
#include <filesystem>
#include <functional>

namespace ocam::gui {
namespace {

using test::MainWindowProbe;

void ask(const QString& file) {
    QFileOpenEvent event(file);
    QCoreApplication::sendEvent(qApp, &event);
}

/// Handles events until `done`, or for `ms`; whether it was done.
bool waitFor(const std::function<bool()>& done, int ms) {
    QElapsedTimer waited;
    waited.start();
    while (!done() && waited.elapsed() < ms) {
        QApplication::processEvents(QEventLoop::AllEvents, 50);
    }
    return done();
}

} // namespace

int checkFileOpen(MainWindow& window, const QString& directory) {
    int failed = 0;
    const auto expect = [&failed](bool ok, const char* what) {
        std::printf("%s: %s\n", what, ok ? "ok" : "FAILED");
        std::fflush(stdout);
        failed += ok ? 0 : 1;
    };
    const auto isOpen = [&window](const QString& file) {
        const auto& path = MainWindowProbe(window).document()->path();
        std::error_code error;
        return path && std::filesystem::equivalent(
                           *path, std::filesystem::path(file.toStdU16String()), error);
    };
    const auto never = [] {
        return false;
    };

    QDir().mkpath(directory);
    const QString first = QDir(directory).filePath(QStringLiteral("first.ocam"));
    const QString second = QDir(directory).filePath(QStringLiteral("second.ocam"));
    const auto& sample = MainWindowProbe(window).document()->path();
    for (const QString& file : {first, second}) {
        QFile::remove(file);
        if (!sample || !QFile::copy(QString::fromStdU16String(sample->u16string()), file)) {
            expect(false, "the sample project is copied");
            return 1;
        }
    }

    expect(!window.askedToOpenFile(), "a file on the command line is not the system's");
    ask(first);
    expect(window.askedToOpenFile(), "the window knows it was asked, so no start hub shows");
    expect(waitFor([&] { return isOpen(first); }, 30000), "a double-clicked project opens");

    bool hubShown = false;
    QTimer::singleShot(300, &window, [&] {
        hubShown = qobject_cast<StartHub*>(QApplication::activeModalWidget()) != nullptr;
        ask(second);
    });
    window.showStartHub(); // returns when the hub closes
    expect(hubShown, "the start hub was open");
    expect(waitFor([&] { return isOpen(second); }, 30000), "the project opens in its place");

    // Any other dialog: the project it may be editing stays until it closes.
    {
        QDialog dialog(&window);
        dialog.setWindowModality(Qt::ApplicationModal);
        dialog.show();
        ask(first);
        waitFor(never, 1000);
        expect(dialog.isVisible() && isOpen(second), "a dialog stays open, with its project");
        dialog.reject();
        expect(waitFor([&] { return isOpen(first); }, 30000), "the project opens once it closes");
    }

    // The project that is open, asked for while another loads: it stays.
    ask(second);
    ask(first);
    waitFor(never, 3000);
    expect(isOpen(first), "the last project asked for stays, not the one still loading");

    // A placement and a sketch are not in the project until they are finished: the file waits.
    if (const QPointer<SetupPlacementPanel> placing = MainWindowProbe(window).placeOnMachine()) {
        ask(second);
        waitFor(never, 1000);
        expect(placing && isOpen(first), "a placement stays open, with its project");
        if (placing) {
            emit placing->finished(false);
        }
        expect(waitFor([&] { return isOpen(second); }, 30000), "the project opens once it ends");
    } else {
        expect(false, "the setup is placed on its machine");
    }
    ask(first);
    expect(waitFor([&] { return isOpen(first); }, 30000), "the first project opens again");

    int questions = 0;
    std::size_t drawn = 0; // in the project as the user is asked about it
    QTimer answer;
    QObject::connect(&answer, &QTimer::timeout, &window, [&] {
        if (auto* box = qobject_cast<QMessageBox*>(QApplication::activeModalWidget())) {
            ++questions;
            const auto& sketches = MainWindowProbe(window).document()->project().sketches;
            drawn = sketches.empty() ? 0 : sketches.back().entities.size();
            box->button(QMessageBox::Cancel)->click();
        }
    });
    answer.start(200);
    if (const QPointer<SketchEditor> sketch = MainWindowProbe(window).newSketch()) {
        test::SketchEditorProbe(*sketch).draw("rectangle", {{0, 0}, {60, 30}});
        ask(second);
        waitFor(never, 1000);
        expect(sketch && questions == 0 && isOpen(first), "a sketch stays open, with its project");
        if (sketch) {
            test::SketchEditorProbe(*sketch).finish(true);
        }
        waitFor([&] { return questions > 0; }, 5000);
        expect(questions == 1 && drawn == 8 && isOpen(first),
               "once it is finished the user is asked about the changes, the sketch among them");
    } else {
        expect(false, "a sketch opens");
    }
    questions = 0;

    // Unsaved changes: Cancel keeps them.
    window.commands().find(QStringLiteral("setup.add"))->action->trigger();
    expect(MainWindowProbe(window).document()->isModified(), "the project has unsaved changes");
    ask(first);
    waitFor(never, 1000);
    expect(questions == 0 && isOpen(first) && MainWindowProbe(window).document()->isModified(),
           "the project that is open already stays as it is");
    ask(second);
    waitFor(never, 1000);
    expect(questions == 1 && isOpen(first) && MainWindowProbe(window).document()->isModified(),
           "Cancel keeps the unsaved changes");

    std::printf("file open check: %s\n", failed == 0 ? "all ok" : "FAILED");
    std::fflush(stdout);
    return failed == 0 ? 0 : 1;
}

} // namespace ocam::gui
