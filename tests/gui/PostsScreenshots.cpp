// SPDX-FileCopyrightText: OxCAM contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#include "PostsScreenshots.hpp"

#include "MachineLibrary.hpp"
#include "MainWindow.hpp"
#include "PostChoices.hpp"
#include "PostEditor.hpp"
#include "PostLibrary.hpp"
#include "PostsCheckSupport.hpp"
#include "PostsDialog.hpp"
#include "probes/Probes.hpp"

#include <ocam/document/PostSetup.hpp>
#include <ocam/foundation/Error.hpp>
#include <ocam/machine/Machine.hpp>
#include <ocam/post/Engine.hpp>

#include <QCoreApplication>
#include <QDir>
#include <QPixmap>
#include <QWidget>
#include <algorithm>
#include <cstdio>

namespace ocam::gui {

using test::MainWindowProbe;
using test::PostEditorProbe;
using test::PostsDialogProbe;
using namespace test::posts;

namespace {

bool save(QWidget& widget, const QString& file) {
    for (int i = 0; i < 20; ++i) {
        QCoreApplication::processEvents();
    }
    const bool ok = widget.grab().save(file);
    std::printf("%s: %s\n", file.toUtf8().constData(), ok ? "ok" : "FAILED");
    std::fflush(stdout);
    return ok;
}

} // namespace

int savePostsScreenshots(MainWindow& window, const QString& directory) {
    QDir().mkpath(directory);
    const EmptyLibraries libraries(directory + QStringLiteral("/libraries"));
    if (!libraries.ok()) {
        return 1;
    }
    const std::filesystem::path folder = postsFolder();
    const std::string shop = PostLibrary::templateSource("shop-vmc", "Shop VMC", false);
    writeText(folder / "shop-vmc.js", shop);
    writeText(folder / "old-lathe.js",
              "export const manifest = {\n  id: \"old-lathe\",\n  name: \"Old lathe\"\n  "
              "version: \"1.0.0\",\n};\n");
    writeText(folder / "my-haas-mill.js",
              post::withIdAndName(post::builtinPost("haas-classic-mill").source(), "my-haas-mill",
                                  "My Haas mill"));
    MainWindowProbe(window).modify("Add post", [&](document::Project& p) {
        addProjectPost(p, document::ProjectPost{"shop-vmc.js", shop});
    });

    // A library machine that names no post: it uses the built-in post for its kinematics.
    const auto& machines = machine::builtinMachines();
    const auto mill = std::ranges::find_if(machines, [](const auto& m) { return !m->isLathe(); });
    if (mill == machines.end()) {
        return 1;
    }
    machine::Machine vmc = **mill;
    vmc.id = "vmc-1";
    vmc.name = "VMC 1";
    vmc.post.clear();
    try {
        (void)MachineLibrary::save(vmc);
    } catch (const Error& e) {
        std::printf("the machine is not saved: %s\n", e.what());
        return 1;
    }

    PostsDialog& dialog = openPosts(window);
    dialog.resize(1280, 720);
    PostsDialogProbe probe(dialog);
    bool ok = true;
    probe.select(QStringLiteral("My posts"), "old-lathe");
    ok = save(dialog, directory + QStringLiteral("/posts_manager.png")) && ok;
    probe.select(QStringLiteral("Built in"), "haas-classic-mill");
    ok = save(dialog, directory + QStringLiteral("/posts_details.png")) && ok;
    // Its options with a value saved as your default (#315), then the post's own again.
    QString why;
    if (probe.setOption(QStringLiteral("Line numbers"), true) && probe.saveDefaults(&why)) {
        ok = save(dialog, directory + QStringLiteral("/posts_your_defaults.png")) && ok;
        ok = probe.usePostDefaults(&why) && ok;
    } else {
        std::printf("your defaults are not saved: %s\n", why.toUtf8().constData());
        ok = false;
    }
    probe.select(QStringLiteral("Built in"), document::defaultPostFor(vmc).manifest().id);
    ok = save(dialog, directory + QStringLiteral("/posts_default_of.png")) && ok;

    probe.select(QStringLiteral("My posts"), "shop-vmc");
    if (PostEditor* editor = probe.editSelected()) {
        editor->resize(960, 640);
        PostEditorProbe edit(*editor);
        QString broken = edit.text();
        broken.replace(QStringLiteral("export const options = [];"),
                       QStringLiteral("export const options = [;"));
        edit.setText(broken);
        edit.save();
        ok = save(*editor, directory + QStringLiteral("/post_editor_error.png")) && ok;
        editor->close();
    } else {
        ok = false;
    }
    dialog.close();
    return ok ? 0 : 1;
}

} // namespace ocam::gui
