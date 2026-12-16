// SPDX-FileCopyrightText: OxCAM contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#include "PostRenameCheck.hpp"

#include "MachineLibrary.hpp"
#include "PostLibrary.hpp"
#include "PostsCheckSupport.hpp"
#include "PostsDialog.hpp"
#include "probes/Probes.hpp"

#include <ocam/document/PostSetup.hpp>
#include <ocam/foundation/Cancel.hpp>
#include <ocam/foundation/Error.hpp>
#include <ocam/machine/Machine.hpp>
#include <ocam/post/Engine.hpp>

#include <QStringList>

namespace ocam::gui {

using test::PostsDialogProbe;
using namespace test::posts;

namespace {

/// The default post of the library machine `id`, or "(none)".
std::string machinePost(const std::string& id) {
    for (const auto& entry : MachineLibrary::load()) {
        if (entry.machine.id == id) {
            return entry.machine.post;
        }
    }
    return "(none)";
}

} // namespace

int checkPostRename(MainWindow& window, const QString& directory) {
    Check check("post rename");
    const EmptyLibraries libraries(directory);
    check.expect(libraries.ok(), QStringLiteral("empty libraries of the check's own"));
    if (!libraries.ok()) {
        return check.finish();
    }
    PostsDialog& dialog = openPosts(window);
    PostsDialogProbe probe(dialog);
    QString why;
    check.expect(probe.select(QStringLiteral("Built in"), "fanuc-generic-mill") &&
                     probe.copySelected("shop-a", "Shop A", &why),
                 QStringLiteral("a built-in post copied as shop-a %1").arg(why));

    machine::Machine machine = *machine::builtinMachines().front();
    machine.id = "posts-check-machine";
    machine.name = "Posts check machine";
    machine.post = "shop-a";
    try {
        (void)MachineLibrary::save(machine);
    } catch (const Error& e) {
        check.expect(false, QStringLiteral("the machine is saved: %1").arg(e.what()));
        return check.finish();
    }
    // The manager reads the machines with the posts.
    probe.reload();
    check.expect(probe.select(QStringLiteral("My posts"), "shop-a") &&
                     probe.details().contains(QStringLiteral("Posts check machine")) &&
                     probe.machinesUsing("shop-a") ==
                         QStringList{QStringLiteral("Posts check machine")},
                 QStringLiteral("shop-a's details name the machine that uses it"));

    why.clear();
    check.expect(!probe.renameSelected("fanuc-generic-lathe", "Shop A", true, &why) &&
                     !why.isEmpty(),
                 QStringLiteral("a built-in post's id is refused: %1").arg(why));

    why.clear();
    check.expect(probe.renameSelected("shop-b", "Shop B", true, &why),
                 QStringLiteral("shop-a renamed to shop-b, updating machines %1").arg(why));
    const std::filesystem::path a = postsFolder() / "shop-a.js";
    const std::filesystem::path b = postsFolder() / "shop-b.js";
    check.expect(!std::filesystem::exists(a) && std::filesystem::exists(b),
                 QStringLiteral("the file is now shop-b.js"));
    try {
        CancelToken cancel;
        const post::PostScript loaded = post::PostScript::load(readText(b), "shop-b.js", cancel);
        check.expect(loaded.manifest().id == "shop-b" && loaded.manifest().name == "Shop B",
                     QStringLiteral("its manifest has the new id and name"));
    } catch (const Error& e) {
        check.expect(false, QStringLiteral("shop-b.js loads: %1").arg(e.what()));
    }
    const QStringList mine = probe.rows(QStringLiteral("My posts"));
    check.expect(mine == QStringList{QStringLiteral("shop-b|Shop B")},
                 QStringLiteral("My posts lists shop-b: %1").arg(mine.join(QStringLiteral(", "))));
    check.expect(machinePost(machine.id) == "shop-b",
                 QStringLiteral("the machine now names shop-b: %1")
                     .arg(QString::fromStdString(machinePost(machine.id))));

    // Without updating the machines, they keep the old id.
    why.clear();
    check.expect(probe.select(QStringLiteral("My posts"), "shop-b") &&
                     probe.renameSelected("shop-c", "Shop C", false, &why),
                 QStringLiteral("shop-b renamed to shop-c, machines kept %1").arg(why));
    check.expect(machinePost(machine.id) == "shop-b" &&
                     probe.machinesUsing("shop-b") ==
                         QStringList{QStringLiteral("Posts check machine")},
                 QStringLiteral("the machine still names shop-b, which the manager reports"));

    // A machine that names no post posts with its kinematics' built-in one: that post's
    // details name it too.
    machine::Machine byKinematics = *machine::builtinMachines().front();
    byKinematics.id = "posts-check-default";
    byKinematics.name = "Posts check default";
    byKinematics.post.clear();
    try {
        (void)MachineLibrary::save(byKinematics);
    } catch (const Error& e) {
        check.expect(false, QStringLiteral("the second machine is saved: %1").arg(e.what()));
        return check.finish();
    }
    probe.reload();
    const std::string defaultId = document::defaultPostFor(byKinematics).manifest().id;
    const QStringList users = probe.machinesUsing(defaultId);
    check.expect(users.contains(QStringLiteral("Posts check default (built-in for its "
                                               "kinematics)")),
                 QStringLiteral("%1 is the default post of the machine that names none: %2")
                     .arg(QString::fromStdString(defaultId), users.join(QStringLiteral(", "))));

    // A new post's name goes into a // comment: a line break in it must not end the comment.
    const std::string withBreak = "Shop\xE2\x80\xA8"
                                  "A";
    check.expect(PostLibrary::nameHasLineBreak(withBreak) &&
                     PostLibrary::nameHasLineBreak("Shop\nA") &&
                     !PostLibrary::nameHasLineBreak("Shop A"),
                 QStringLiteral("names with line breaks are refused"));
    try {
        CancelToken cancel;
        const post::PostScript loaded = post::PostScript::load(
            PostLibrary::templateSource("shop-break", withBreak, false), "shop-break.js", cancel);
        check.expect(loaded.manifest().name == withBreak,
                     QStringLiteral("a template whose name has a U+2028 loads with that name"));
    } catch (const Error& e) {
        check.expect(
            false,
            QStringLiteral("a template whose name has a line break loads: %1").arg(e.what()));
    }

    dialog.close();
    return check.finish();
}

} // namespace ocam::gui
