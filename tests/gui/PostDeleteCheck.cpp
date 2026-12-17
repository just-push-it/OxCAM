// SPDX-FileCopyrightText: OxCAM contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#include "PostDeleteCheck.hpp"

#include "MainWindow.hpp"
#include "PostChoices.hpp"
#include "PostsCheckSupport.hpp"
#include "PostsDialog.hpp"
#include "probes/Probes.hpp"

#include <QStringList>

namespace ocam::gui {

using test::MainWindowProbe;
using test::PostsDialogProbe;
using namespace test::posts;

int checkPostDelete(MainWindow& window, const QString& directory) {
    Check check("post delete");
    const EmptyLibraries libraries(directory);
    check.expect(libraries.ok(), QStringLiteral("empty libraries of the check's own"));
    if (!libraries.ok()) {
        return check.finish();
    }
    PostsDialog& dialog = openPosts(window);
    PostsDialogProbe probe(dialog);
    QString why;
    check.expect(probe.select(QStringLiteral("Built in"), "fanuc-generic-lathe") &&
                     probe.copySelected("delete-me", "Delete me", &why),
                 QStringLiteral("a post copied to My posts %1").arg(why));
    const std::filesystem::path file = postsFolder() / "delete-me.js";
    const std::string source = readText(file);
    MainWindowProbe(window).modify("Add post", [&](document::Project& p) {
        addProjectPost(p, document::ProjectPost{"delete-me.js", source});
    });
    probe.reload();

    why.clear();
    check.expect(probe.select(QStringLiteral("Built in"), "fanuc-generic-mill") &&
                     !probe.deleteSelected(&why),
                 QStringLiteral("a built-in post cannot be deleted: %1").arg(why));

    why.clear();
    check.expect(probe.select(QStringLiteral("My posts"), "delete-me") &&
                     probe.deleteSelected(&why),
                 QStringLiteral("Delete %1").arg(why));
    check.expect(!std::filesystem::exists(file), QStringLiteral("the file left My posts' folder"));
    check.expect(probe.rows(QStringLiteral("My posts")).isEmpty(),
                 QStringLiteral("My posts no longer lists it"));
    const QStringList project = probe.rows(QStringLiteral("In this project"));
    check.expect(
        project.size() == 1 && project.front().startsWith(QStringLiteral("delete-me|")),
        QStringLiteral("the project keeps its copy: %1").arg(project.join(QStringLiteral(", "))));
    check.expect(probe.select(QStringLiteral("In this project"), "delete-me") &&
                     probe.saveToMineOffered(),
                 QStringLiteral("the project's copy can be saved to My posts again"));

    dialog.close();
    return check.finish();
}

} // namespace ocam::gui
