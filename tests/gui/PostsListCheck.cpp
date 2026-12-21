// SPDX-FileCopyrightText: OxCAM contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#include "PostsListCheck.hpp"

#include "Commands.hpp"
#include "MainWindow.hpp"
#include "PostChoices.hpp"
#include "PostLibrary.hpp"
#include "PostsCheckSupport.hpp"
#include "PostsDialog.hpp"
#include "probes/Probes.hpp"

#include <ocam/post/Engine.hpp>

#include <QAction>
#include <QApplication>
#include <QComboBox>
#include <QLineEdit>
#include <QTimer>

namespace ocam::gui {

using test::MainWindowProbe;
using test::PostsDialogProbe;
using namespace test::posts;

namespace {

/// The source of the project's post in `file`, or empty.
std::string projectSource(MainWindow& window, const std::string& file) {
    for (const document::ProjectPost& p : MainWindowProbe(window).document()->project().posts) {
        if (p.file == file) {
            return p.source;
        }
    }
    return {};
}

bool hasRow(const QStringList& rows, const QString& id, const QString& mark = QString()) {
    for (const QString& row : rows) {
        if (row.startsWith(id + QLatin1Char('|')) && (mark.isEmpty() || row.contains(mark))) {
            return true;
        }
    }
    return false;
}

} // namespace

int checkPostsList(MainWindow& window, const QString& directory) {
    Check check("posts list");
    const EmptyLibraries libraries(directory);
    check.expect(libraries.ok(), QStringLiteral("empty libraries of the check's own"));
    if (!libraries.ok()) {
        return check.finish();
    }
    const std::filesystem::path folder = postsFolder();
    const std::string shop = PostLibrary::templateSource("shop-mill", "Shop mill", false);
    writeText(folder / "shop-mill.js", shop);
    writeText(folder / "broken.js", "export const manifest = {\n  id: \"broken\",\n");
    writeText(folder / "clash.js",
              post::withIdAndName(post::builtinPost("fanuc-generic-mill").source(),
                                  "fanuc-generic-mill", "My generic mill"));
    // The project carries the shop post, under a file name of its own, and another after it.
    MainWindowProbe(window).modify("Add post", [&](document::Project& p) {
        addProjectPost(p, document::ProjectPost{"project-shop.js", shop});
        addProjectPost(p, document::ProjectPost{"other.js", PostLibrary::templateSource(
                                                                "other-mill", "Other", false)});
    });

    // The menu opens the manager.
    const Command* command = window.commands().find(QStringLiteral("tools.postLibrary"));
    bool opened = false;
    QTimer::singleShot(300, &window, [&opened] {
        if (auto* d = qobject_cast<PostsDialog*>(QApplication::activeModalWidget())) {
            opened = true;
            d->reject();
        }
    });
    if (command) {
        command->action->trigger();
    }
    check.expect(command && opened, QStringLiteral("Libraries > Posts opens the posts manager"));

    PostsDialog& dialog = openPosts(window);
    PostsDialogProbe probe(dialog);
    const QStringList groups = probe.groups();
    check.expect(groups.size() == 3 && groups[0].startsWith(QStringLiteral("Built in")) &&
                     groups[1].startsWith(QStringLiteral("My posts")) &&
                     groups[2].startsWith(QStringLiteral("In this project")),
                 QStringLiteral("three groups: %1").arg(groups.join(QStringLiteral(" | "))));

    const QStringList builtin = probe.rows(QStringLiteral("Built in"));
    bool allBuiltins = !post::builtinPostIds().empty();
    for (const std::string& id : post::builtinPostIds()) {
        allBuiltins = allBuiltins && hasRow(builtin, QString::fromStdString(id));
    }
    check.expect(allBuiltins && builtin.size() == static_cast<int>(post::builtinPostIds().size()),
                 QStringLiteral("Built in lists every built-in post: %1")
                     .arg(builtin.join(QStringLiteral(", "))));
    bool controls = true;
    for (const char* id :
         {"masso-g3-mill", "masso-g3-lathe", "centroid-cnc12-mill", "centroid-cnc12-lathe"}) {
        controls = controls && hasRow(builtin, QString::fromLatin1(id));
    }
    check.expect(controls, QStringLiteral("Built in has the MASSO and Centroid posts"));

    const QStringList mine = probe.rows(QStringLiteral("My posts"));
    check.expect(
        mine.size() == 3 && hasRow(mine, QStringLiteral("shop-mill")),
        QStringLiteral("My posts lists the user's posts: %1").arg(mine.join(QStringLiteral(", "))));
    check.expect(hasRow(mine, QStringLiteral("broken"), QStringLiteral("does not load")),
                 QStringLiteral("a post that does not load is listed, marked"));
    bool selected = probe.select(QStringLiteral("My posts"), "broken");
    QString details = probe.details();
    check.expect(selected && details.contains(QStringLiteral("does not load")) &&
                     details.contains(QStringLiteral("broken.js")),
                 QStringLiteral("its details say why: %1").arg(details.simplified().left(200)));
    check.expect(hasRow(mine, QStringLiteral("fanuc-generic-mill"),
                        QStringLiteral("not loaded: a built-in post's id")),
                 QStringLiteral("a post with a built-in post's id is not loaded, marked"));
    selected = probe.select(QStringLiteral("My posts"), "fanuc-generic-mill");
    details = probe.details();
    check.expect(selected && details.contains(QStringLiteral("ids are reserved")) &&
                     PostLibrary::load().size() == 1,
                 QStringLiteral("its details say why, and the library offers only the post that "
                                "loads: %1")
                     .arg(details.simplified().left(160)));
    QString renameWhy;
    check.expect(
        probe.renameSelected("my-generic-mill", "My generic mill", false, &renameWhy) &&
            PostLibrary::load().size() == 2,
        QStringLiteral("Rename gives it an id of its own, and it loads %1").arg(renameWhy));

    const QStringList project = probe.rows(QStringLiteral("In this project"));
    check.expect(project.size() == 2 && hasRow(project, QStringLiteral("shop-mill")),
                 QStringLiteral("In this project lists the project's post: %1")
                     .arg(project.join(QStringLiteral(", "))));
    selected = probe.select(QStringLiteral("In this project"), "shop-mill");
    details = probe.details();
    check.expect(selected && details.contains(QStringLiteral("The same as shop-mill.js")) &&
                     !probe.updateOffered() && !probe.saveToMineOffered(),
                 QStringLiteral("the project's copy is the same as My posts': %1")
                     .arg(details.simplified().left(200)));

    // Details of a built-in post: its manifest and options.
    check.expect(probe.select(QStringLiteral("Built in"), "fanuc-generic-lathe") &&
                     probe.details().contains(QStringLiteral("lathe")) &&
                     probe.details().contains(QStringLiteral("Canned cycles")) &&
                     probe.details().contains(QStringLiteral("Options")) &&
                     probe.details().contains(QStringLiteral("Built into OxCAM")),
                 QStringLiteral("a built-in post's details show its manifest and options"));

    // Filters.
    auto* search = dialog.findChild<QLineEdit*>(QStringLiteral("postsSearch"));
    auto* kind = dialog.findChild<QComboBox*>(QStringLiteral("postsMachineKind"));
    search->setText(QStringLiteral("broken"));
    check.expect(probe.rows(QStringLiteral("My posts")).size() == 1 &&
                     probe.rows(QStringLiteral("Built in")).isEmpty(),
                 QStringLiteral("the search narrows the list"));
    search->clear();
    kind->setCurrentIndex(kind->findData(QStringLiteral("lathe2")));
    const QStringList lathes = probe.rows(QStringLiteral("Built in"));
    check.expect(
        hasRow(lathes, QStringLiteral("fanuc-generic-lathe")) &&
            !hasRow(lathes, QStringLiteral("fanuc-generic-mill")),
        QStringLiteral("the machine kind narrows it: %1").arg(lathes.join(QStringLiteral(", "))));
    kind->setCurrentIndex(0);

    // My posts' file changes outside OxCAM: the copy differs; Update from library, Undo.
    const std::string changed = post::withIdAndName(shop, "shop-mill", "Shop mill, version 2");
    writeText(folder / "shop-mill.js", changed);
    const bool followed = waitFor([&] {
        return hasRow(probe.rows(QStringLiteral("My posts")), QStringLiteral("shop-mill"),
                      QStringLiteral("version 2"));
    });
    check.expect(followed, QStringLiteral("the list follows a file changed outside OxCAM"));
    check.expect(probe.select(QStringLiteral("In this project"), "shop-mill") &&
                     probe.details().contains(QStringLiteral("Differs")) && probe.updateOffered(),
                 QStringLiteral("the project's copy differs; Update from library is offered"));
    QString why;
    check.expect(probe.updateSelectedFromLibrary(&why) &&
                     projectSource(window, "project-shop.js") == changed &&
                     MainWindowProbe(window).document()->project().posts.front().file ==
                         "project-shop.js",
                 QStringLiteral("Update from library replaces the copy where it is %1").arg(why));
    MainWindowProbe(window).undo();
    check.expect(projectSource(window, "project-shop.js") == shop,
                 QStringLiteral("one Undo puts the old copy back"));

    dialog.close();
    return check.finish();
}

} // namespace ocam::gui
