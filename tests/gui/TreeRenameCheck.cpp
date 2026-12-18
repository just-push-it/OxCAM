// SPDX-FileCopyrightText: OxCAM contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#include "TreeRenameCheck.hpp"

#include "Commands.hpp"
#include "Focus.hpp"
#include "MainWindow.hpp"
#include "ProjectTree.hpp"
#include "probes/Probes.hpp"

#include <ocam/document/Commands.hpp>
#include <ocam/document/Document.hpp>
#include <ocam/document/Project.hpp>

#include <QAction>
#include <QApplication>
#include <QElapsedTimer>
#include <QEventLoop>
#include <QKeyEvent>
#include <QLineEdit>
#include <cstdio>
#include <functional>
#include <string>

namespace ocam::gui {
namespace {

using test::MainWindowProbe;
using test::ProjectTreeProbe;

void settle() {
    for (int i = 0; i < 10; ++i) {
        QApplication::processEvents();
    }
}

bool pump(int ms, const std::function<bool()>& done) {
    QElapsedTimer t;
    t.start();
    while (!done() && t.elapsed() < ms) {
        QApplication::processEvents(QEventLoop::AllEvents, 5);
    }
    return done();
}

/// A key pressed in a widget as the keyboard sends it: the window's shortcuts first (the widget
/// takes the key from them when it accepts the ShortcutOverride), then the press and release.
/// Returns whether the widget took the key from the shortcuts.
bool press(QWidget* widget, int key, const QString& text = QString()) {
    QKeyEvent override(QEvent::ShortcutOverride, key, Qt::NoModifier, text);
    override.ignore();
    QCoreApplication::sendEvent(widget, &override);
    QKeyEvent down(QEvent::KeyPress, key, Qt::NoModifier, text);
    QCoreApplication::sendEvent(widget, &down);
    QKeyEvent up(QEvent::KeyRelease, key, Qt::NoModifier, text);
    QCoreApplication::sendEvent(widget, &up);
    return override.isAccepted();
}

void type(QWidget* widget, const QString& text) {
    for (const QChar c : text) {
        press(widget, c.unicode() == ' ' ? Qt::Key_Space : Qt::Key_unknown, QString(c));
    }
}

} // namespace

int checkTreeRename(MainWindow& window, const QString& screenshot) {
    MainWindowProbe probe(window);
    ProjectTree* treeWidget = probe.tree();
    const document::Document* doc = probe.document();
    const Command* renameCommand = window.commands().find(QStringLiteral("edit.rename"));
    QAction* rename = renameCommand ? renameCommand->action : nullptr;
    if (!treeWidget || !doc || !rename || doc->project().setups.empty() ||
        doc->project().setups.front().operations.empty()) {
        std::fprintf(stderr, "needs the tree, Edit > Rename and a setup with an operation\n");
        return 2;
    }
    int failed = 0;
    const auto expect = [&](bool ok, const std::string& what) {
        std::printf("%s: %s\n", what.c_str(), ok ? "ok" : "FAILED");
        std::fflush(stdout);
        failed += ok ? 0 : 1;
    };
    ProjectTreeProbe tree(*treeWidget);
    constexpr int kOperation = static_cast<int>(Selection::Kind::Operation);
    constexpr int kSetup = static_cast<int>(Selection::Kind::Setup);
    const Uuid setupId = doc->project().setups.front().id;
    const Uuid opId = doc->project().setups.front().operations.front().id;
    const auto opName = [&] {
        const document::Operation* op = doc->project().findOperation(opId);
        return op ? QString::fromStdString(op->name) : QString();
    };
    const auto selected = [&] {
        const Selection s = treeWidget->selection();
        return s.kind == Selection::Kind::Operation && s.id == opId && !s.several();
    };
    const QString original = opName();

    expect(rename->shortcut() == QKeySequence(Qt::Key_F2), "Edit > Rename is F2");
    // Its line shows its time after its name once it has a toolpath.
    expect(pump(300000,
                [&] {
                    return probe.operationState(opId) ==
                           static_cast<int>(ProjectTree::OperationState::Ready);
                }),
           "the first operation has a toolpath");
    settle();
    const QString line = tree.itemText(kOperation, opId);
    expect(line.startsWith(original) && line != original,
           "its line shows more than its name (" + line.toStdString() + ")");
    expect(test::takeFocus(treeWidget, Qt::OtherFocusReason), "the tree has the focus");
    probe.selectOperationById(opId);
    settle();

    const auto openEditor = [&](int kind, const Uuid& id) {
        rename->trigger();
        settle();
        QLineEdit* editor = tree.nameEditor(kind, id);
        if (editor) {
            pump(5000, [&] { return editor->hasFocus(); });
        }
        return editor;
    };

    // F2, then Esc: no change.
    const bool couldUndo = doc->canUndo();
    const std::string undoBefore = doc->undoLabel();
    QLineEdit* editor = openEditor(kOperation, opId);
    expect(editor != nullptr, "F2 opens an editor in the operation's line");
    if (editor) {
        if (!screenshot.isEmpty()) {
            expect(treeWidget->grab().save(screenshot), "saved " + screenshot.toStdString());
        }
        expect(editor->text() == original,
               "it holds the name alone (" + editor->text().toStdString() + ")");
        expect(editor->selectedText() == original, "all of the name is selected");
        expect(editor->hasFocus(), "it has the focus");
        type(editor, QStringLiteral("Not this"));
        expect(press(editor, Qt::Key_Escape), "Esc is the editor's, not the window's");
        settle();
        expect(tree.nameEditor(kOperation, opId) == nullptr, "Esc closes the editor");
        expect(opName() == original, "Esc: the name stays");
        expect(doc->canUndo() == couldUndo && doc->undoLabel() == undoBefore,
               "Esc: nothing to undo");
    }

    // F2, a new name and Enter.
    editor = openEditor(kOperation, opId);
    expect(editor != nullptr, "F2 opens the editor again");
    if (editor) {
        type(editor, QStringLiteral("Renamed facing"));
        expect(press(editor, Qt::Key_Return), "Enter is the editor's, not the window's");
        pump(5000, [&] { return opName() == QStringLiteral("Renamed facing"); });
        settle();
        expect(opName() == QStringLiteral("Renamed facing"),
               "Enter renames it (" + opName().toStdString() + ")");
        expect(tree.nameEditor(kOperation, opId) == nullptr, "Enter closes the editor");
        expect(doc->undoLabel() == "Rename", "one undo step \"Rename\" (" + doc->undoLabel() + ")");
        expect(tree.itemText(kOperation, opId).startsWith(QStringLiteral("Renamed facing")),
               "its line shows the new name");
        expect(selected(), "its line is still the one selected");
        probe.undo();
        settle();
        expect(opName() == original, "Undo puts the old name back");
        expect(doc->canUndo() == couldUndo && doc->undoLabel() == undoBefore,
               "the rename was one undo step");
    }

    // F2, a new name and the focus moved away: renamed as with Enter.
    editor = openEditor(kOperation, opId);
    if (editor) {
        type(editor, QStringLiteral("Left behind"));
        // The tree itself takes the focus, as a click on another line gives it (the editor is
        // inside the tree, so takeFocus() would find the focus there already).
        treeWidget->setFocus(Qt::MouseFocusReason);
        expect(pump(5000, [&] { return QApplication::focusWidget() == treeWidget; }),
               "the focus moves to the tree");
        pump(5000, [&] { return opName() == QStringLiteral("Left behind"); });
        expect(opName() == QStringLiteral("Left behind"),
               "leaving the editor renames it (" + opName().toStdString() + ")");
        expect(tree.nameEditor(kOperation, opId) == nullptr, "leaving it closes the editor");
        settle(); // the window takes the change (Edit > Undo)
        expect(selected(), "its line is still the one selected");
        probe.undo();
        settle();
        expect(opName() == original, "Undo puts the old name back");
    } else {
        expect(false, "F2 opens the editor a third time");
    }

    // F2, the name cleared and Enter: nothing changes.
    const std::string undoNow = doc->undoLabel();
    editor = openEditor(kOperation, opId);
    if (editor) {
        press(editor, Qt::Key_Delete);
        expect(editor->text().isEmpty(), "the name is cleared");
        press(editor, Qt::Key_Return);
        settle();
        expect(opName() == original && doc->undoLabel() == undoNow && doc->canRedo(),
               "an empty name changes nothing (" + opName().toStdString() + ", undo \"" +
                   doc->undoLabel() + "\" after \"" + undoNow + "\", redo \"" + doc->redoLabel() +
                   "\")");
    } else {
        expect(false, "F2 opens the editor a fourth time");
    }

    // The setup: its name without its total.
    probe.selectSetup(setupId);
    settle();
    const QString setupName = QString::fromStdString(doc->project().findSetup(setupId)->name);
    editor = openEditor(kSetup, setupId);
    expect(editor != nullptr, "F2 opens an editor in the setup's line");
    if (editor) {
        expect(editor->text() == setupName, "it holds the setup's name alone (" +
                                                editor->text().toStdString() + ", line " +
                                                tree.itemText(kSetup, setupId).toStdString() + ")");
        press(editor, Qt::Key_Escape);
        settle();
        expect(tree.nameEditor(kSetup, setupId) == nullptr, "Esc closes it");
    }

    // A double-click starts no rename, on an operation's line or a folder's.
    const auto noRenameOnDoubleClick = [&](int kind, const Uuid& id, const std::string& what) {
        const std::string undoHere = doc->undoLabel();
        const auto point = tree.itemPoint(kind, id);
        expect(point.has_value(), what + ": the tree has its line");
        if (!point) {
            return;
        }
        tree.doubleClick(*point);
        settle();
        expect(tree.nameEditor(kind, id) == nullptr, what + ": a double-click opens no editor");
        expect(doc->undoLabel() == undoHere, what + ": a double-click changes nothing");
    };
    noRenameOnDoubleClick(kOperation, opId, "operation");
    auto* changing = const_cast<document::Document*>(doc);
    const Json added = document::commands::run(
        *changing, "folder.add",
        {{"setup", setupId.toString()}, {"operations", Json::array({opId.toString()})}});
    settle();
    const auto folderId = Uuid::parse(added.value("id", std::string()));
    expect(folderId.has_value(), "a folder holds the operation (" + added.dump() + ")");
    if (folderId) {
        noRenameOnDoubleClick(static_cast<int>(Selection::Kind::Folder), *folderId, "folder");
    }

    std::printf("%s\n", failed == 0 ? "tree rename test passed" : "FAILED");
    return failed == 0 ? 0 : 1;
}

} // namespace ocam::gui
