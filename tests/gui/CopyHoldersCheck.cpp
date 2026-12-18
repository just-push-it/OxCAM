// SPDX-FileCopyrightText: OxCAM contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#include "CopyHoldersCheck.hpp"

#include "MainWindow.hpp"
#include "ToolLibraries.hpp"
#include "ToolLibrariesDialog.hpp"
#include "ToolLibraryDialog.hpp"
#include "probes/Probes.hpp"

#include <ocam/foundation/Error.hpp>
#include <ocam/tooling/ToolLibrary.hpp>

#include <QAction>
#include <QApplication>
#include <QDir>
#include <QMessageBox>
#include <QPushButton>
#include <QStatusBar>
#include <QTimer>
#include <QTreeWidget>
#include <algorithm>
#include <cstdio>
#include <filesystem>
#include <functional>

namespace ocam::gui {
namespace {

using test::MainWindowProbe;
using test::ToolLibraryDialogProbe;

const QString kA = QStringLiteral("Shop holder A");
const QString kB = QStringLiteral("Shop holder B");
const QString kBroken = QStringLiteral("Shop holder with a bad gauge line");
const QString kC = QStringLiteral("Shop holder C");

class Check {
public:
    void expect(bool ok, const QString& what) {
        std::printf("%s: %s\n", what.toUtf8().constData(), ok ? "ok" : "FAILED");
        std::fflush(stdout);
        failed_ += ok ? 0 : 1;
    }
    int failed() const { return failed_; }

private:
    int failed_ = 0;
};

const document::Project& project(MainWindow& window) {
    return MainWindowProbe(window).document()->project();
}

long holderCount(const document::Project& p, const Uuid& id) {
    return std::count_if(p.tools.holders.begin(), p.tools.holders.end(),
                         [&](const tooling::Holder& h) { return h.id == id; });
}

/// Opens the tool library window with Libraries > Tool Libraries, shows the library `file` and
/// runs `work` with its editor (null when it is not shown), then closes the window.
void inLibrary(MainWindow& window, const std::filesystem::path& file,
               const std::function<void(ToolLibrariesDialog&, ToolLibraryDialog*)>& work) {
    QTimer::singleShot(300, &window, [&] {
        auto* dialog = qobject_cast<ToolLibrariesDialog*>(QApplication::activeModalWidget());
        if (!dialog) {
            return;
        }
        dialog->selectLibrary(file);
        QApplication::processEvents();
        ToolLibraryDialog* editor = nullptr;
        for (auto* shown : dialog->findChildren<ToolLibraryDialog*>()) {
            if (shown->isVisible() && shown->file() == file) {
                editor = shown;
            }
        }
        work(*dialog, editor);
        dialog->reject();
    });
    window.commands().find(QStringLiteral("tools.toolLibraries"))->action->trigger();
}

} // namespace

int checkCopyHolders(MainWindow& window, const QString& directory) {
    Check check;
    QDir().mkpath(directory);
    const QDir dir(directory);

    tooling::ToolLibrary library;
    library.id = Uuid::generate();
    library.name = "Holder shop";
    const tooling::Holder a = tooling::makeHolder(kA.toStdString(), {});
    const tooling::Holder b = tooling::makeHolder(kB.toStdString(), {});
    // A holder the project refuses: its gauge line is above its outline.
    tooling::Holder broken = tooling::makeHolder(kBroken.toStdString(), {});
    broken.gaugeLine = 1.0e6;
    const tooling::Holder c = tooling::makeHolder(kC.toStdString(), {});
    library.holders = {a, b, broken, c};
    const std::filesystem::path file(
        dir.filePath(QStringLiteral("shop.ocamtools")).toStdU16String());
    try {
        tooling::saveToolLibrary(library, file);
    } catch (const Error& e) {
        check.expect(false,
                     QStringLiteral("the library is written: ") + QString::fromUtf8(e.what()));
        return 1;
    }
    ToolLibraries::add(file);

    const document::Project before = project(window);
    document::Project afterA;
    document::Project afterB;
    bool shown = false;
    inLibrary(window, file, [&](ToolLibrariesDialog& dialog, ToolLibraryDialog* editor) {
        shown = editor != nullptr;
        if (!editor) {
            return;
        }
        ToolLibraryDialogProbe probe(*editor);
        probe.showHolderTab();
        QApplication::processEvents();
        QPushButton* copy = probe.copyHoldersButton();
        check.expect(copy && copy->isVisible() && copy->isEnabled(),
                     QStringLiteral("the Holders tab shows Copy to Project, enabled"));
        if (!copy) {
            return;
        }
        check.expect(probe.selectHoldersNamed({kA}), QStringLiteral("holder A selected"));
        copy->click();
        afterA = project(window);
        check.expect(holderCount(afterA, a.id) == 1 && holderCount(afterA, b.id) == 0 &&
                         afterA.tools.holders.size() == before.tools.holders.size() + 1,
                     QStringLiteral("A copied: the project has A"));
        check.expect(probe.selectHoldersNamed({kA, kB}), QStringLiteral("A and B selected"));
        copy->click();
        afterB = project(window);
        check.expect(holderCount(afterB, a.id) == 1 && holderCount(afterB, b.id) == 1 &&
                         afterB.tools.holders.size() == before.tools.holders.size() + 2,
                     QStringLiteral("A and B copied: B added, A left as it was"));
        copy->click();
        check.expect(project(window) == afterB,
                     QStringLiteral("copied again: nothing changes, nothing is duplicated"));

        // A holder the project refuses: the warning says why, and no "Added" follows it.
        check.expect(probe.selectHoldersNamed({kBroken}),
                     QStringLiteral("the holder with a bad gauge line selected"));
        window.statusBar()->clearMessage();
        bool warned = false;
        QTimer::singleShot(200, &dialog, [&] {
            if (auto* box = qobject_cast<QMessageBox*>(QApplication::activeModalWidget())) {
                warned = true;
                box->close();
            }
        });
        copy->click();
        const QString status = window.statusBar()->currentMessage();
        check.expect(warned, QStringLiteral("a refused copy shows a warning"));
        check.expect(project(window) == afterB, QStringLiteral("a refused copy changes nothing"));
        check.expect(!status.startsWith(QStringLiteral("Added")),
                     QStringLiteral("a refused copy reports no holder added: \"%1\"").arg(status));
        dialog.grab().save(dir.filePath(QStringLiteral("copy_holders.png")));
    });
    check.expect(shown, QStringLiteral("the tool library window shows the library"));

    // Each copy that added a holder is one undo step; the one that added nothing is none.
    QApplication::processEvents(); // the window updates Undo after a change
    MainWindowProbe(window).undo();
    QApplication::processEvents();
    check.expect(project(window) == afterA, QStringLiteral("Undo takes back B's copy"));
    MainWindowProbe(window).undo();
    QApplication::processEvents();
    check.expect(project(window) == before, QStringLiteral("Undo again takes back A's"));
    MainWindowProbe(window).redo();
    MainWindowProbe(window).redo();
    QApplication::processEvents();
    check.expect(project(window) == afterB, QStringLiteral("Redo twice gives them back"));

    // While simulating the project cannot change: as on the Tools tab, no Copy to Project.
    MainWindowProbe(window).setSimulationMode(true);
    bool listsProject = true;
    bool hidden = false;
    inLibrary(window, file, [&](ToolLibrariesDialog& dialog, ToolLibraryDialog* editor) {
        const auto* list = dialog.findChild<QTreeWidget*>(QStringLiteral("toolLibraryList"));
        listsProject =
            list && list->topLevelItemCount() > 0 &&
            list->topLevelItem(0)->data(0, Qt::UserRole).toString() == QStringLiteral("project");
        if (editor) {
            ToolLibraryDialogProbe probe(*editor);
            probe.showHolderTab();
            QApplication::processEvents();
            hidden = probe.copyHoldersButton() && !probe.copyHoldersButton()->isVisible();
        }
    });
    MainWindowProbe(window).setSimulationMode(false);
    check.expect(!listsProject, QStringLiteral("simulating: the window lists no project"));
    check.expect(hidden, QStringLiteral("simulating: the Holders tab has no Copy to Project"));

    // The search (#320): the list shows the holders it matches, and the buttons act on those.
    const document::Project beforeSearch = project(window);
    bool searched = false;
    bool searchWarned = false; // outlives the window: its timer may fire after it closes
    inLibrary(window, file, [&](ToolLibrariesDialog& dialog, ToolLibraryDialog* editor) {
        if (!editor) {
            return;
        }
        searched = true;
        ToolLibraryDialogProbe probe(*editor);
        probe.showHolderTab();
        probe.setHolderSearch(QStringLiteral("HOLDER c"));
        QApplication::processEvents();
        check.expect(probe.shownHolderNames() == QStringList{kC},
                     QStringLiteral("searching \"HOLDER c\" shows holder C only"));
        dialog.grab().save(dir.filePath(QStringLiteral("holder_search.png")));
        // The hidden holder with a bad gauge line is left out: no warning, C is copied.
        check.expect(probe.selectHoldersNamed({kBroken, kC}),
                     QStringLiteral("C and the hidden holder selected"));
        QTimer::singleShot(200, &dialog, [&searchWarned] {
            if (auto* box = qobject_cast<QMessageBox*>(QApplication::activeModalWidget())) {
                searchWarned = true;
                box->close();
            }
        });
        probe.copyHoldersButton()->click();
        const document::Project& p = project(window);
        check.expect(!searchWarned && holderCount(p, c.id) == 1 &&
                         p.tools.holders.size() == beforeSearch.tools.holders.size() + 1,
                     QStringLiteral("Copy to Project copies the holder shown only"));

        // A new holder shows and is selected though the search does not match it.
        probe.addMillingHolder();
        const QString added = probe.currentHolderName();
        check.expect(!added.isEmpty() && probe.shownHolderNames() == QStringList({kC, added}),
                     QStringLiteral("a new holder is shown and selected"));
        // Delete leaves the hidden holders selected with it.
        check.expect(probe.selectHoldersNamed({kA, kB, added}),
                     QStringLiteral("the new holder and hidden A and B selected"));
        probe.deleteSelectedHolders();
        check.expect(probe.holderNames() == QStringList({kA, kB, kBroken, kC}),
                     QStringLiteral("Delete deletes the holder shown only"));
        check.expect(probe.currentHolderName() == kC,
                     QStringLiteral("after Delete, the holder shown is current"));

        // Deleting two rows: the rows after them move up, and are not selected with them.
        for (int i = 0; i < 4; ++i) {
            probe.duplicateCurrentHolder(); // C, then each copy in turn
        }
        const QString c1 = kC + QStringLiteral(" (copy)");
        const QString c2 = c1 + QStringLiteral(" (copy)");
        const QString c3 = c2 + QStringLiteral(" (copy)");
        const QString c4 = c3 + QStringLiteral(" (copy)");
        check.expect(probe.shownHolderNames() == QStringList({kC, c1, c2, c3, c4}),
                     QStringLiteral("Duplicate: each copy is shown"));
        check.expect(probe.selectHoldersNamed({c1, c2}), QStringLiteral("two copies selected"));
        probe.deleteSelectedHolders();
        check.expect(probe.selectedHolderNames() == QStringList{probe.currentHolderName()} &&
                         probe.currentHolderName() == c4,
                     QStringLiteral("after Delete, the current holder only is selected"));
        check.expect(probe.selectHoldersNamed({c3, c4}),
                     QStringLiteral("the other copies selected"));
        probe.deleteSelectedHolders();
        check.expect(probe.holderNames() == QStringList({kA, kB, kBroken, kC}),
                     QStringLiteral("the copies are deleted"));

        probe.setHolderSearch(QStringLiteral("no such holder"));
        check.expect(probe.shownHolderNames().isEmpty() && probe.currentHolderName().isEmpty(),
                     QStringLiteral("a search matching nothing shows no holder, none current"));
        probe.setHolderSearch(QString());
        check.expect(probe.shownHolderNames() == QStringList({kA, kB, kBroken, kC}),
                     QStringLiteral("clearing the search shows every holder"));
    });
    check.expect(searched, QStringLiteral("the tool library window shows the library again"));

    std::printf("copy holders check: %s\n", check.failed() == 0 ? "all ok" : "FAILED");
    std::fflush(stdout);
    return check.failed() == 0 ? 0 : 1;
}

} // namespace ocam::gui
