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
#include <QMenu>
#include <QMenuBar>
#include <QSet>
#include <QTimer>
#include <QTreeWidget>
#include <cstdio>
#include <filesystem>
#include <functional>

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

/// The letter after '&' in `text`, lower case; empty when there is none.
QString mnemonic(const QString& text) {
    const int at = text.indexOf(QLatin1Char('&'));
    return at >= 0 && at + 1 < text.size() ? text.mid(at + 1, 1).toLower() : QString();
}

/// Whether every one of `texts` has a mnemonic, none shared.
bool ownMnemonics(const QStringList& texts) {
    QSet<QString> seen;
    for (const QString& text : texts) {
        const QString m = mnemonic(text);
        if (m.isEmpty() || seen.contains(m)) {
            return false;
        }
        seen.insert(m);
    }
    return true;
}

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

    // The menu bar.
    QStringList titles;
    QMenu* libraries = nullptr;
    for (QAction* a : window.menuBar()->actions()) {
        titles << a->text();
        if (a->text() == QStringLiteral("&Libraries")) {
            libraries = a->menu();
        }
    }
    check.expect(libraries != nullptr && !titles.contains(QStringLiteral("&Tools")),
                 QStringLiteral("the menu bar has Libraries, no Tools: [%1]")
                     .arg(titles.join(QStringLiteral(" | "))));
    check.expect(ownMnemonics(titles), QStringLiteral("each menu has a mnemonic of its own"));
    if (!libraries) {
        return 1;
    }
    QStringList entries;
    for (const QAction* a : libraries->actions()) {
        if (!a->isSeparator()) {
            entries << a->text();
        }
    }
    const QStringList wanted{QStringLiteral("&Tool Libraries"),
                             QStringLiteral("&Machine Library"),
                             QStringLiteral("&Posts"),
                             QStringLiteral("&Workholding Library"),
                             QStringLiteral("Turret &Blocks and Tailstock Centres"),
                             QStringLiteral("&Snippet Library")};
    check.expect(entries == wanted,
                 QStringLiteral("Libraries lists [%1]").arg(entries.join(QStringLiteral(" | "))));
    check.expect(ownMnemonics(entries), QStringLiteral("each entry has a mnemonic of its own"));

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

    std::printf("libraries menu check: %s\n", check.failed() == 0 ? "all ok" : "FAILED");
    std::fflush(stdout);
    return check.failed() == 0 ? 0 : 1;
}

} // namespace ocam::gui
