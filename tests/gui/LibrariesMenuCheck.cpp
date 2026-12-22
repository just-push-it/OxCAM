// SPDX-FileCopyrightText: OxCAM contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#include "LibrariesMenuCheck.hpp"

#include "Commands.hpp"
#include "MainWindow.hpp"
#include "ToolLibraries.hpp"
#include "ToolLibrariesDialog.hpp"
#include "probes/Probes.hpp"

#include <ocam/foundation/Error.hpp>
#include <ocam/tooling/ToolLibrary.hpp>

#include <QAction>
#include <QApplication>
#include <QDir>
#include <QElapsedTimer>
#include <QEventLoop>
#include <QFile>
#include <QMenu>
#include <QMenuBar>
#include <QMessageBox>
#include <QTimer>
#include <QTreeWidget>
#include <algorithm>
#include <cstdio>
#include <filesystem>
#include <functional>
#include <vector>

namespace ocam::gui {
namespace {

using test::MainWindowProbe;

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

/// Whether `action` is in `menu` or one of its submenus.
bool inMenu(const QMenu* menu, const QAction* action) {
    for (const QAction* a : menu->actions()) {
        if (a == action || (a->menu() && inMenu(a->menu(), action))) {
            return true;
        }
    }
    return false;
}

/// What the tool library window that `open` opens shows: the key of the row selected in its
/// list ("project" for the project's tools, else a library file), or "none" when no window opens.
QString openedOn(MainWindow& window, const std::function<void()>& open) {
    QString key = QStringLiteral("none");
    QTimer::singleShot(300, &window, [&key] {
        auto* dialog = qobject_cast<ToolLibrariesDialog*>(QApplication::activeModalWidget());
        if (!dialog) {
            return;
        }
        const auto* list = dialog->findChild<QTreeWidget*>(QStringLiteral("toolLibraryList"));
        const QTreeWidgetItem* row = list ? list->currentItem() : nullptr;
        while (row && row->parent()) {
            row = row->parent(); // a folder's library
        }
        key = row ? row->data(0, Qt::UserRole).toString() : QString();
        dialog->reject();
    });
    open();
    return key;
}

/// Whether the list's key `key` is the library file `file`.
bool isFile(const QString& key, const std::filesystem::path& file) {
    std::error_code error;
    return !key.isEmpty() && key != QStringLiteral("none") &&
           std::filesystem::equivalent(std::filesystem::path(key.toStdU16String()), file, error);
}

} // namespace

int checkLibrariesMenu(MainWindow& window, const QString& directory) {
    Check check;
    QDir().mkpath(directory);
    tooling::ToolLibrary library;
    library.id = Uuid::generate();
    library.name = "Menu check";
    const QString libraryFile = QDir(directory).filePath(QStringLiteral("menu.ocamtools"));
    const std::filesystem::path file(libraryFile.toStdU16String());
    try {
        tooling::saveToolLibrary(library, file);
    } catch (const Error& e) {
        check.expect(false,
                     QStringLiteral("the library is written: ") + QString::fromUtf8(e.what()));
        return 1;
    }
    ToolLibraries::add(file);
    ToolLibraries::setDefaultFile(file);

    // The commands: the same ids, in the menu's category.
    const CommandRegistry& commands = window.commands();
    for (const char* id :
         {"tools.toolLibraries", "tools.projectTools", "tools.machineLibrary", "tools.postLibrary",
          "tools.workholdingLibrary", "tools.fittingsLibrary"}) {
        const Command* c = commands.find(QString::fromLatin1(id));
        check.expect(c && c->category == QStringLiteral("Libraries"),
                     QStringLiteral("command %1 in Libraries: %2")
                         .arg(QString::fromLatin1(id), c ? c->category : QStringLiteral("none")));
    }
    for (const Command& c : commands.commands()) {
        if (c.category == QStringLiteral("Tools")) {
            check.expect(false, QStringLiteral("command %1 still in Tools").arg(c.id));
        }
    }
    QAction* projectTools = commands.find(QStringLiteral("tools.projectTools"))->action;
    bool inSomeMenu = false;
    for (const QAction* a : window.menuBar()->actions()) {
        inSomeMenu = inSomeMenu || (a->menu() && inMenu(a->menu(), projectTools));
    }
    check.expect(!inSomeMenu && window.actions().contains(projectTools),
                 QStringLiteral("Project Tools is in no menu, still a command of the window"));

    // The project tree's Tools: Project Tools and Tool Libraries.
    QMenu treeMenu;
    MainWindowProbe(window).groupMenu(treeMenu, QStringLiteral("tools"));
    QAction* treeProject = nullptr;
    QAction* treeLibraries = nullptr;
    for (QAction* a : treeMenu.actions()) {
        if (a->text() == QStringLiteral("Project Tools")) {
            treeProject = a;
        } else if (a->text() == QStringLiteral("Tool Libraries")) {
            treeLibraries = a;
        }
    }
    check.expect(treeProject && treeLibraries,
                 QStringLiteral("the tree's Tools menu has Project Tools and Tool Libraries"));

    // Where each opens the window.
    const QString project = QStringLiteral("project");
    QAction* toolLibraries = commands.find(QStringLiteral("tools.toolLibraries"))->action;
    QString on = openedOn(window, [&] { toolLibraries->trigger(); });
    check.expect(on == project, QStringLiteral("Libraries > Tool Libraries opens on the project's "
                                               "tools: %1")
                                    .arg(on));
    on = openedOn(window, [&] { projectTools->trigger(); });
    check.expect(on == project,
                 QStringLiteral("Project Tools opens on the project's tools: %1").arg(on));
    if (treeProject) {
        on = openedOn(window, [&] { treeProject->trigger(); });
        check.expect(on == project,
                     QStringLiteral("the tree's Project Tools opens on them: %1").arg(on));
    }
    if (treeLibraries) {
        on = openedOn(window, [&] { treeLibraries->trigger(); });
        check.expect(
            isFile(on, file),
            QStringLiteral("the tree's Tool Libraries opens on the default library: %1").arg(on));
    }

    // While simulating: Tool Libraries opens, on the default library; Project Tools is off.
    MainWindowProbe(window).setSimulationMode(true);
    check.expect(toolLibraries->isEnabled() && !projectTools->isEnabled(),
                 QStringLiteral("simulating: Tool Libraries on, Project Tools off"));
    on = openedOn(window, [&] { toolLibraries->trigger(); });
    MainWindowProbe(window).setSimulationMode(false);
    check.expect(
        isFile(on, file),
        QStringLiteral("simulating: Tool Libraries opens on the default library: %1").arg(on));

    // A tool library opened as a file (a double-click in the file manager, #384): listed, and
    // shown in the window.
    library.id = Uuid::generate();
    library.name = "Opened as a file";
    const QString openedFile = QDir(directory).filePath(QStringLiteral("opened.ocamtools"));
    const std::filesystem::path opened(openedFile.toStdU16String());
    try {
        tooling::saveToolLibrary(library, opened);
    } catch (const Error& e) {
        check.expect(false, QStringLiteral("the second library is written: ") +
                                QString::fromUtf8(e.what()));
        return 1;
    }
    ToolLibraries::remove(opened);
    std::vector<bool> outcomes;
    QObject::connect(&window, &MainWindow::loadFinished, &window,
                     [&outcomes](bool ok) { outcomes.push_back(ok); });
    on = openedOn(window, [&] {
        window.openFile(openedFile);
        QElapsedTimer waited;
        waited.start();
        while (waited.elapsed() < 500) {
            QApplication::processEvents(QEventLoop::AllEvents, 50);
        }
    });
    check.expect(isFile(on, opened),
                 QStringLiteral("a library opened as a file is shown: %1").arg(on));
    const auto listed = ToolLibraries::files();
    check.expect(std::count_if(listed.begin(), listed.end(),
                               [&](const std::filesystem::path& f) {
                                   std::error_code error;
                                   return std::filesystem::equivalent(f, opened, error);
                               }) == 1,
                 QStringLiteral("a library opened as a file is listed"));

    // One that is not a library: a message, and it is not listed.
    const QString damagedFile = QDir(directory).filePath(QStringLiteral("damaged.ocamtools"));
    if (QFile damaged(damagedFile); damaged.open(QIODevice::WriteOnly)) {
        damaged.write("{");
    }
    bool warned = false;
    QTimer::singleShot(300, &window, [&warned] {
        if (auto* box = qobject_cast<QMessageBox*>(QApplication::activeModalWidget())) {
            warned = true;
            box->reject();
        }
    });
    window.openFile(damagedFile);
    check.expect(warned && ToolLibraries::files().size() == listed.size(),
                 QStringLiteral("a damaged library is refused with a message, and not listed"));
    check.expect(outcomes == std::vector<bool>{true, false},
                 QStringLiteral("loadFinished reports each library file's outcome"));

    std::printf("libraries menu check: %s\n", check.failed() == 0 ? "all ok" : "FAILED");
    std::fflush(stdout);
    return check.failed() == 0 ? 0 : 1;
}

} // namespace ocam::gui
