// SPDX-FileCopyrightText: OxCAM contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#include "UnfinishedEditsCheck.hpp"

#include "Commands.hpp"
#include "Focus.hpp"
#include "MainWindow.hpp"
#include "SetupPlacementPanel.hpp"
#include "SketchEditor.hpp"
#include "StartHub.hpp"
#include "Units.hpp"
#include "probes/Probes.hpp"

#include <ocam/document/Document.hpp>

#include <QAction>
#include <QApplication>
#include <QDir>
#include <QElapsedTimer>
#include <QFile>
#include <QFileDialog>
#include <QFileInfo>
#include <QKeyEvent>
#include <QLineEdit>
#include <QMenu>
#include <QMessageBox>
#include <QPointer>
#include <QPushButton>
#include <QTimer>
#include <cmath>
#include <cstdio>
#include <filesystem>
#include <functional>
#include <vector>

namespace ocam::gui {
namespace {

using test::MainWindowProbe;

/// Handles events until `done`, or for `ms`; whether it was done.
bool waitFor(const std::function<bool()>& done, int ms) {
    QElapsedTimer waited;
    waited.start();
    while (!done() && waited.elapsed() < ms) {
        QApplication::processEvents(QEventLoop::AllEvents, 50);
    }
    return done();
}

void settle(int ms = 300) {
    waitFor([] { return false; }, ms);
}

std::filesystem::path toPath(const QString& file) {
    return std::filesystem::path(file.toStdU16String());
}

} // namespace

int checkUnfinishedEdits(MainWindow& window, const QString& directory) {
    int failed = 0;
    const auto expect = [&failed](bool ok, const QString& what) {
        std::printf("%s: %s\n", qPrintable(what), ok ? "ok" : "FAILED");
        std::fflush(stdout);
        failed += ok ? 0 : 1;
    };
    MainWindowProbe probe(window);
    QDir().mkpath(directory);
    const QString file = QDir(directory).filePath(QStringLiteral("edited.ocam"));
    const QString other = QDir(directory).filePath(QStringLiteral("other.ocam"));
    const auto sample = probe.document()->path();
    const auto isOpen = [&](const QString& project) {
        const auto& path = probe.document()->path();
        std::error_code error;
        return path && std::filesystem::equivalent(*path, toPath(project), error);
    };
    // A fresh copy of the sample project, open and without changes.
    const auto start = [&] {
        probe.newDocument();
        for (const QString& copy : {file, other}) {
            QFile::remove(copy);
            QFile::copy(QString::fromStdU16String(sample->u16string()), copy);
        }
        window.openFile(file);
        return waitFor([&] { return isOpen(file); }, 30000) && !probe.document()->isModified();
    };
    if (!sample || !start()) {
        expect(false, QStringLiteral("the sample project opens"));
        return 1;
    }

    // Answers the question about unsaved changes, and cancels the file dialogs.
    int questions = 0;
    int fileDialogs = 0;
    QMessageBox::StandardButton answer = QMessageBox::Cancel;
    QTimer answers;
    QObject::connect(&answers, &QTimer::timeout, &window, [&] {
        QWidget* dialog = QApplication::activeModalWidget();
        if (auto* box = qobject_cast<QMessageBox*>(dialog)) {
            ++questions;
            QAbstractButton* button = box->button(answer);
            if (button) {
                button->click();
            } else {
                box->reject();
            }
        } else if (auto* files = qobject_cast<QFileDialog*>(dialog)) {
            ++fileDialogs;
            files->reject();
        }
    });
    answers.start(50);
    const auto run = [&](const char* command) {
        window.commands().find(QString::fromLatin1(command))->action->trigger();
        settle();
    };

    struct Way {
        QString name;
        std::function<void()> go;
    };
    const std::vector<Way> ways{
        {QStringLiteral("New Project"),
         [&] {
             run("file.new");
         }},
        {QStringLiteral("Open Project"),
         [&] {
             run("file.open");
         }},
        {QStringLiteral("Open Recent"),
         [&] {
             RecentProjects::add(other);
             const auto menus = window.findChildren<QMenu*>();
             for (QMenu* menu : menus) {
                 if (menu->title() != QStringLiteral("Open &Recent")) {
                     continue;
                 }
                 emit menu->aboutToShow();
                 const auto actions = menu->actions();
                 for (QAction* action : actions) {
                     if (action->toolTip() == QFileInfo(other).absoluteFilePath()) {
                         action->trigger();
                         break;
                     }
                 }
             }
             settle();
         }},
        {QStringLiteral("The start hub"),
         [&] {
             QTimer::singleShot(200, &window, [] {
                 QWidget* hub = QApplication::activeModalWidget();
                 if (!qobject_cast<StartHub*>(hub)) {
                     return;
                 }
                 const auto buttons = hub->findChildren<QPushButton*>();
                 for (QPushButton* b : buttons) {
                     if (b->text().startsWith(QStringLiteral("New project"))) {
                         b->click();
                         return;
                     }
                 }
             });
             window.showStartHub();
             settle();
         }},
        {QStringLiteral("Closing the window"),
         [&] {
             window.close();
             settle();
         }},
    };

    // Cancel, however the project is left. `open` tells whether the editor is still there with its
    // edit.
    const auto cancels = [&](const QString& what, const std::function<bool()>& open) {
        answer = QMessageBox::Cancel;
        for (const Way& way : ways) {
            questions = fileDialogs = 0;
            way.go();
            expect(questions == 1 && fileDialogs == 0 && isOpen(file) && window.isVisible() &&
                       open(),
                   QStringLiteral("%1 asks about the %2, and Cancel keeps it open")
                       .arg(way.name, what));
        }
    };
    const auto leave = [&](QMessageBox::StandardButton button) {
        answer = button;
        questions = 0;
        run("file.new");
        QApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete); // the editor closed
        return !probe.document()->path();
    };

    // A placement.
    const auto savedOffset = [&] {
        const document::Document saved = document::Document::open(toPath(file));
        const auto& placement = saved.project().setups.front().placement;
        return placement ? placement->offset.x() : 0.0;
    };
    const auto place = [&] {
        const Uuid setup = probe.document()->project().setups.front().id;
        return QPointer<SetupPlacementPanel>(probe.placeOnMachine(setup));
    };
    const auto shift = [](SetupPlacementPanel& panel) {
        test::SetupPlacementPanelProbe(panel).offsetField(0)->setValue(12.0);
    };
    QPointer<SetupPlacementPanel> placing;
    const auto placeAgain = [&] {
        placing = start() ? place() : nullptr;
        expect(!placing.isNull(), QStringLiteral("the setup is placed on its machine"));
        return !placing.isNull();
    };
    if (!placeAgain()) {
        return 1;
    }
    const double before = savedOffset();
    expect(leave(QMessageBox::Cancel) && questions == 0,
           QStringLiteral("an unchanged placement is not asked about"));

    if (!placeAgain()) {
        return 1;
    }
    shift(*placing);
    placing->undo();
    expect(leave(QMessageBox::Cancel) && questions == 0,
           QStringLiteral("nor is one whose change was undone"));

    if (!placeAgain()) {
        return 1;
    }
    shift(*placing);
    cancels(QStringLiteral("placement"), [&] {
        return placing && placing->isVisible() && placing->canUndo() && placing->placement() &&
               std::abs(placing->placement()->offset.x()) > 1e-6;
    });
    const double shifted = placing && placing->placement() ? placing->placement()->offset.x() : 0.0;
    expect(leave(QMessageBox::Discard) && questions == 1 && !placing &&
               std::abs(savedOffset() - before) < 1e-9,
           QStringLiteral("Discard drops the placement"));

    if (!placeAgain()) {
        return 1;
    }
    shift(*placing);
    expect(leave(QMessageBox::Save) && questions == 1 && !placing &&
               std::abs(shifted - before) > 1e-6 && std::abs(savedOffset() - shifted) < 1e-6,
           QStringLiteral("Save puts the placement in the file"));

    // Typed in a field that still has the focus.
    if (!placeAgain()) {
        return 1;
    }
    UnitSpinBox* x = test::SetupPlacementPanelProbe(*placing).offsetField(0);
    expect(test::takeFocus(x, Qt::TabFocusReason), QStringLiteral("its X offset has the focus"));
    x->findChild<QLineEdit*>()->selectAll();
    for (const char c : {'1', '2'}) {
        QKeyEvent down(QEvent::KeyPress, c, Qt::NoModifier, QString(QLatin1Char(c)));
        QCoreApplication::sendEvent(x, &down);
    }
    expect(leave(QMessageBox::Save) && questions == 1 && std::abs(savedOffset() - shifted) < 1e-6,
           QStringLiteral("a value being typed is saved too"));

    // A sketch, itself in the project already.
    const auto savedEntities = [&] {
        const document::Document saved = document::Document::open(toPath(file));
        const auto& sketches = saved.project().sketches;
        return sketches.empty() ? -1 : static_cast<int>(sketches.back().entities.size());
    };
    const auto sketch = [&]() -> QPointer<SketchEditor> {
        QPointer<SketchEditor> editor = probe.newSketch();
        if (!editor || !probe.save() || probe.document()->isModified()) {
            return nullptr;
        }
        return editor;
    };
    const auto draw = [](SketchEditor& editor) {
        test::SketchEditorProbe(editor).draw("rectangle", {{0, 0}, {60, 30}});
    };
    QPointer<SketchEditor> sketching;
    const auto sketchAgain = [&] {
        sketching = start() ? sketch() : nullptr;
        expect(!sketching.isNull(), QStringLiteral("a sketch opens"));
        return !sketching.isNull();
    };
    if (!sketchAgain()) {
        return 1;
    }
    expect(leave(QMessageBox::Cancel) && questions == 0,
           QStringLiteral("an unchanged sketch is not asked about"));

    if (!sketchAgain()) {
        return 1;
    }
    draw(*sketching);
    cancels(QStringLiteral("sketch"), [&] {
        return sketching && sketching->isVisible() && sketching->canUndo() &&
               sketching->sketch().entities.size() == 8;
    });
    expect(leave(QMessageBox::Discard) && questions == 1 && !sketching && savedEntities() == 0,
           QStringLiteral("Discard drops the sketch's changes"));

    if (!sketchAgain()) {
        return 1;
    }
    draw(*sketching);
    expect(leave(QMessageBox::Save) && questions == 1 && !sketching && savedEntities() == 8,
           QStringLiteral("Save puts the sketch's changes in the file"));

    // Save in a project without a file, and Cancel where it asks for one.
    probe.newDocument();
    sketching = probe.newSketch();
    if (sketching) {
        draw(*sketching);
        answer = QMessageBox::Save;
        questions = fileDialogs = 0;
        run("file.new");
        expect(questions == 1 && fileDialogs == 1 && sketching && sketching->isVisible() &&
                   sketching->canUndo() &&
                   probe.document()->project().sketches.back().entities.empty(),
               QStringLiteral("without a file name the sketch stays open, as it was"));
    } else {
        expect(false, QStringLiteral("a sketch opens in a new project"));
    }

    std::printf("unfinished edits check: %s\n", failed == 0 ? "all ok" : "FAILED");
    std::fflush(stdout);
    return failed == 0 ? 0 : 1;
}

} // namespace ocam::gui
