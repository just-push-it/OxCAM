// SPDX-FileCopyrightText: OxCAM contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#include "LibraryHolderCheck.hpp"

#include "MainWindow.hpp"
#include "ToolLibraries.hpp"
#include "ToolLibrariesDialog.hpp"
#include "ToolLibraryDialog.hpp"
#include "probes/Probes.hpp"

#include <ocam/foundation/Error.hpp>
#include <ocam/tooling/ToolLibrary.hpp>
#include <ocam/tooling/TurningHolder.hpp>

#include <QAction>
#include <QApplication>
#include <QDialogButtonBox>
#include <QDir>
#include <QPushButton>
#include <QTimer>
#include <QTreeWidget>
#include <algorithm>
#include <cstdio>
#include <filesystem>

namespace ocam::gui {
namespace {

using test::MainWindowProbe;
using test::ToolLibraryDialogProbe;

const QString kFromLibrary = QStringLiteral("From library…");
const QString kChuck = QStringLiteral("Library collet chuck");
const QString kShank = QStringLiteral("Library turning shank");
const QString kMismatched = QStringLiteral("Turning copy of a shared holder");
const QString kShared = QStringLiteral("Second shop chuck");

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

long holderCount(const tooling::ToolLibrary& tools, const Uuid& id) {
    return std::count_if(tools.holders.begin(), tools.holders.end(),
                         [&](const tooling::Holder& h) { return h.id == id; });
}

/// The names the chooser lists.
QStringList chooserNames(QWidget* chooser) {
    QStringList names;
    const auto* list = chooser->findChild<QTreeWidget*>(QStringLiteral("libraryHolders"));
    for (int i = 0; list && i < list->topLevelItemCount(); ++i) {
        names << list->topLevelItem(i)->text(0);
    }
    return names;
}

} // namespace

int checkLibraryHolder(MainWindow& window, const QString& directory) {
    Check check;
    QDir().mkpath(directory);
    const QDir dir(directory);

    // A library with a holder for milling tools and one for turning tools.
    tooling::ToolLibrary library;
    library.id = Uuid::generate();
    library.name = "Holder shop";
    tooling::Holder chuck = tooling::makeHolder(kChuck.toStdString(), {});
    tooling::Holder shank = tooling::makeTurningStick({});
    shank.name = kShank.toStdString();
    // A holder id two libraries have (Save As keeps ids): the first library's copy is for
    // turning tools, the second's for milling tools. The chooser offers the one that fits.
    tooling::Holder mismatched = tooling::makeTurningStick({});
    mismatched.name = kMismatched.toStdString();
    library.holders = {chuck, shank, mismatched};
    tooling::ToolLibrary second;
    second.id = Uuid::generate();
    second.name = "Second shop";
    tooling::Holder shared = tooling::makeHolder(kShared.toStdString(), {});
    shared.id = mismatched.id;
    second.holders = {shared};
    const std::filesystem::path file(
        dir.filePath(QStringLiteral("holders.ocamtools")).toStdU16String());
    const std::filesystem::path secondFile(
        dir.filePath(QStringLiteral("second.ocamtools")).toStdU16String());
    try {
        tooling::saveToolLibrary(library, file);
        tooling::saveToolLibrary(second, secondFile);
    } catch (const Error& e) {
        check.expect(false,
                     QStringLiteral("the library is written: ") + QString::fromUtf8(e.what()));
        return 1;
    }
    ToolLibraries::add(file);
    ToolLibraries::add(secondFile);

    const document::Project before = project(window);
    const auto milling =
        std::find_if(before.tools.tools.begin(), before.tools.tools.end(),
                     [](const tooling::Tool& t) { return !tooling::isTurningTool(t.type); });
    if (milling == before.tools.tools.end()) {
        check.expect(false, QStringLiteral("the project has a milling tool"));
        return 1;
    }
    const int number = milling->number;
    const Uuid toolId = milling->id;
    check.expect(!before.tools.findHolder(chuck.id),
                 QStringLiteral("the project does not have the library's holder"));

    // Libraries > Tool Libraries, the tool selected, "From library…", the holder chosen, closed.
    bool opened = false;
    bool chooserOpened = false;
    QTimer::singleShot(300, &window, [&] {
        auto* dialog = qobject_cast<ToolLibrariesDialog*>(QApplication::activeModalWidget());
        auto* editor = dialog ? dialog->findChild<ToolLibraryDialog*>() : nullptr;
        opened = editor != nullptr;
        if (!editor) {
            return;
        }
        ToolLibraryDialogProbe probe(*editor);
        check.expect(probe.selectToolNumber(number),
                     QStringLiteral("the window shows the project's tool T%1").arg(number));
        const QStringList choices = probe.holderChoices();
        check.expect(!choices.isEmpty() && choices.back() == kFromLibrary,
                     QStringLiteral("the Holder box ends with \"From library…\": [%1]")
                         .arg(choices.join(QStringLiteral(" | "))));
        check.expect(!choices.contains(kChuck),
                     QStringLiteral("the box does not list the library's holder itself"));
        // The chooser opens once the pick is handled.
        QTimer::singleShot(300, dialog, [&, dialog, editor] {
            QWidget* chooser = QApplication::activeModalWidget();
            chooserOpened =
                chooser && chooser->objectName() == QStringLiteral("libraryHolderChooser");
            if (!chooserOpened) {
                dialog->reject();
                return;
            }
            const QStringList names = chooserNames(chooser);
            check.expect(names.contains(kChuck) && !names.contains(kShank),
                         QStringLiteral("the chooser lists the milling holder, not the turning "
                                        "one: [%1]")
                             .arg(names.join(QStringLiteral(" | "))));
            check.expect(names.contains(kShared) && !names.contains(kMismatched),
                         QStringLiteral("of a holder two libraries have, the chooser lists the "
                                        "copy that fits"));
            chooser->grab().save(dir.filePath(QStringLiteral("library_holder_chooser.png")));
            auto* list = chooser->findChild<QTreeWidget*>(QStringLiteral("libraryHolders"));
            const auto found = list->findItems(kChuck, Qt::MatchExactly, 0);
            if (!found.isEmpty()) {
                list->setCurrentItem(found.front());
            }
            chooser->findChild<QDialogButtonBox*>()->button(QDialogButtonBox::Ok)->click();
            QTimer::singleShot(100, dialog, [&, dialog, editor] {
                const tooling::ToolLibrary& edited = editor->library();
                const tooling::Tool* t = edited.findTool(toolId);
                check.expect(holderCount(edited, chuck.id) == 1,
                             QStringLiteral("the holder is copied into the project's tools"));
                check.expect(t && t->holderId == chuck.id,
                             QStringLiteral("the tool takes the holder"));
                check.expect(ToolLibraryDialogProbe(*editor).holderChoices().contains(kChuck),
                             QStringLiteral("the Holder box lists it now"));
                dialog->grab().save(dir.filePath(QStringLiteral("library_holder.png")));
                dialog->reject(); // applies the project's tools
            });
        });
        check.expect(probe.pickHolderChoice(kFromLibrary),
                     QStringLiteral("\"From library…\" can be picked"));
    });
    window.commands().find(QStringLiteral("tools.toolLibraries"))->action->trigger();
    check.expect(opened, QStringLiteral("Tool Libraries opens the window on the project's tools"));
    check.expect(chooserOpened, QStringLiteral("\"From library…\" opens the chooser"));

    const document::Project after = project(window);
    const tooling::Tool* t = after.tools.findTool(toolId);
    check.expect(holderCount(after.tools, chuck.id) == 1 &&
                     after.tools.holders.size() == before.tools.holders.size() + 1,
                 QStringLiteral("the project has the holder once"));
    check.expect(t && t->holderId == chuck.id, QStringLiteral("the project's tool has it"));
    QApplication::processEvents(); // the window updates Undo after a change
    MainWindowProbe(window).undo();
    QApplication::processEvents();
    check.expect(project(window) == before,
                 QStringLiteral("one Undo takes back the holder and the tool's choice"));
    MainWindowProbe(window).redo();
    QApplication::processEvents();
    check.expect(project(window) == after, QStringLiteral("Redo gives them back"));

    // Again: the project has the holder, the box lists it and the chooser does not.
    QStringList choices;
    QStringList offered;
    bool chooserAgain = false;
    QTimer::singleShot(300, &window, [&] {
        auto* dialog = qobject_cast<ToolLibrariesDialog*>(QApplication::activeModalWidget());
        auto* editor = dialog ? dialog->findChild<ToolLibraryDialog*>() : nullptr;
        if (!editor) {
            return;
        }
        ToolLibraryDialogProbe probe(*editor);
        probe.selectToolNumber(number);
        choices = probe.holderChoices();
        QTimer::singleShot(300, dialog, [&, dialog] {
            QWidget* chooser = QApplication::activeModalWidget();
            chooserAgain =
                chooser && chooser->objectName() == QStringLiteral("libraryHolderChooser");
            if (chooserAgain) {
                offered = chooserNames(chooser);
                chooser->close();
            }
            QTimer::singleShot(100, dialog, [dialog] { dialog->reject(); });
        });
        probe.pickHolderChoice(kFromLibrary);
    });
    window.commands().find(QStringLiteral("tools.toolLibraries"))->action->trigger();
    check.expect(choices.contains(kChuck),
                 QStringLiteral("opened again, the box lists the holder"));
    check.expect(chooserAgain && !offered.contains(kChuck),
                 QStringLiteral("the chooser does not offer it again: [%1]")
                     .arg(offered.join(QStringLiteral(" | "))));
    check.expect(project(window) == after, QStringLiteral("nothing changed the second time"));

    std::printf("library holder check: %s\n", check.failed() == 0 ? "all ok" : "FAILED");
    std::fflush(stdout);
    return check.failed() == 0 ? 0 : 1;
}

} // namespace ocam::gui
