// SPDX-FileCopyrightText: OxCAM contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#include "PostCopyCheck.hpp"

#include "PostEditor.hpp"
#include "PostsCheckSupport.hpp"
#include "PostsDialog.hpp"
#include "probes/Probes.hpp"

#include <ocam/foundation/Cancel.hpp>
#include <ocam/foundation/Error.hpp>
#include <ocam/post/Engine.hpp>

#include <QStringList>
#include <sstream>
#include <string>
#include <vector>

namespace ocam::gui {

using test::PostEditorProbe;
using test::PostsDialogProbe;
using namespace test::posts;

namespace {

std::vector<std::string> linesOf(const std::string& text) {
    std::vector<std::string> lines;
    std::istringstream in(text);
    for (std::string line; std::getline(in, line);) {
        lines.push_back(line);
    }
    return lines;
}

} // namespace

int checkPostCopy(MainWindow& window, const QString& directory) {
    Check check("post copy");
    const EmptyLibraries libraries(directory);
    check.expect(libraries.ok(), QStringLiteral("empty libraries of the check's own"));
    if (!libraries.ok()) {
        return check.finish();
    }
    PostsDialog& dialog = openPosts(window);
    PostsDialogProbe probe(dialog);
    const std::string builtinId = "haas-classic-mill";
    const std::string builtinSource = post::builtinPost(builtinId).source();

    // Read-only, with Edit a Copy.
    check.expect(probe.select(QStringLiteral("Built in"), builtinId),
                 QStringLiteral("the built-in post is listed"));
    PostEditor* viewer = probe.editSelected();
    check.expect(viewer && PostEditorProbe(*viewer).readOnly() &&
                     PostEditorProbe(*viewer).offersCopy() &&
                     PostEditorProbe(*viewer).text().toStdString() == builtinSource,
                 QStringLiteral("a built-in post opens read-only, offering Edit a Copy"));
    if (viewer) {
        viewer->close();
    }

    // A built-in post's id is not free.
    QString why;
    check.expect(!probe.copySelected("fanuc-generic-mill", "Mine", &why) && !why.isEmpty(),
                 QStringLiteral("a copy cannot take a built-in post's id: %1").arg(why));

    // Copy to My Posts.
    why.clear();
    const bool copied = probe.copySelected("haas-classic-mill-copy", "My Haas mill", &why);
    check.expect(copied, QStringLiteral("Copy to My Posts %1").arg(why));
    const std::filesystem::path file = postsFolder() / "haas-classic-mill-copy.js";
    check.expect(std::filesystem::exists(file),
                 QStringLiteral("it writes haas-classic-mill-copy.js"));
    const QStringList mine = probe.rows(QStringLiteral("My posts"));
    check.expect(
        mine.size() == 1 && mine.front() == QStringLiteral("haas-classic-mill-copy|My Haas mill"),
        QStringLiteral("My posts lists the copy: %1").arg(mine.join(QStringLiteral(", "))));
    check.expect(probe.selectedFile() == file, QStringLiteral("the copy is selected"));

    std::string copy;
    try {
        copy = readText(file);
        CancelToken cancel;
        const post::PostScript loaded = post::PostScript::load(copy, "copy.js", cancel);
        check.expect(loaded.manifest().id == "haas-classic-mill-copy" &&
                         loaded.manifest().name == "My Haas mill",
                     QStringLiteral("the copy loads with its id and name"));
    } catch (const Error& e) {
        check.expect(false, QStringLiteral("the copy loads: %1").arg(QString::fromUtf8(e.what())));
    }
    const std::vector<std::string> before = linesOf(builtinSource);
    const std::vector<std::string> after = linesOf(copy);
    int changed = 0;
    bool idAndName = before.size() == after.size();
    for (std::size_t i = 0; idAndName && i < before.size(); ++i) {
        if (before[i] != after[i]) {
            ++changed;
            idAndName = after[i].find("id:") != std::string::npos ||
                        after[i].find("name:") != std::string::npos;
        }
    }
    check.expect(idAndName && changed == 2,
                 QStringLiteral("only the id and name lines differ from the built-in post (%1 "
                                "lines)")
                     .arg(changed));

    // Duplicate the copy.
    why.clear();
    check.expect(probe.copySelected("haas-classic-mill-copy-2", "My Haas mill 2", &why) &&
                     probe.rows(QStringLiteral("My posts")).size() == 2,
                 QStringLiteral("Duplicate makes another post %1").arg(why));

    dialog.close();
    return check.finish();
}

} // namespace ocam::gui
