// SPDX-FileCopyrightText: OxCAM contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#include "PostsScreenshots.hpp"

#include "MainWindow.hpp"
#include "PostChoices.hpp"
#include "PostEditor.hpp"
#include "PostLibrary.hpp"
#include "PostsCheckSupport.hpp"
#include "PostsDialog.hpp"
#include "probes/Probes.hpp"

#include <ocam/post/Engine.hpp>

#include <QCoreApplication>
#include <QDir>
#include <QPixmap>
#include <QWidget>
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

    PostsDialog& dialog = openPosts(window);
    dialog.resize(1280, 720);
    PostsDialogProbe probe(dialog);
    bool ok = true;
    probe.select(QStringLiteral("My posts"), "old-lathe");
    ok = save(dialog, directory + QStringLiteral("/posts_manager.png")) && ok;
    probe.select(QStringLiteral("Built in"), "haas-classic-mill");
    ok = save(dialog, directory + QStringLiteral("/posts_details.png")) && ok;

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
