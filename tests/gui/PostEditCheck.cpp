// SPDX-FileCopyrightText: OxCAM contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#include "PostEditCheck.hpp"

#include "PostEditor.hpp"
#include "PostsCheckSupport.hpp"
#include "PostsDialog.hpp"
#include "probes/Probes.hpp"

#include <ocam/post/Engine.hpp>

#include <QStringList>
#include <filesystem>

namespace ocam::gui {

using test::PostEditorProbe;
using test::PostsDialogProbe;
using namespace test::posts;

namespace {

/// The 1-based line of `text` that contains `what`, or 0.
int lineOf(const QString& text, const QString& what) {
    const QStringList lines = text.split(QLatin1Char('\n'));
    for (int i = 0; i < lines.size(); ++i) {
        if (lines[i].contains(what)) {
            return i + 1;
        }
    }
    return 0;
}

bool listedAs(const PostsDialogProbe& probe, const QString& id, const QString& mark) {
    for (const QString& row : probe.rows(QStringLiteral("My posts"))) {
        if (row.startsWith(id + QLatin1Char('|'))) {
            return mark.isEmpty() ? !row.contains(QStringLiteral("does not load"))
                                  : row.contains(mark);
        }
    }
    return false;
}

} // namespace

int checkPostEdit(MainWindow& window, const QString& directory) {
    Check check("post edit");
    useEmptyLibraries(directory);
    PostsDialog& dialog = openPosts(window);
    PostsDialogProbe probe(dialog);
    QString why;
    check.expect(probe.createPost("edit-me", "Edit me", false, &why) &&
                     listedAs(probe, QStringLiteral("edit-me"), QString()),
                 QStringLiteral("a new post from the template loads %1").arg(why));
    const std::filesystem::path file = postsFolder() / "edit-me.js";

    PostEditor* editor =
        probe.select(QStringLiteral("My posts"), "edit-me") ? probe.editSelected() : nullptr;
    check.expect(editor && !PostEditorProbe(*editor).readOnly(),
                 QStringLiteral("a post of My posts opens editable"));
    if (!editor) {
        return check.finish();
    }
    PostEditorProbe edit(*editor);
    const QString good = edit.text();

    // Break it: a statement that does not parse, on a known line.
    QString broken = good;
    broken.replace(QStringLiteral("export const options = [];"),
                   QStringLiteral("export const options = [;"));
    const int brokenLine = lineOf(broken, QStringLiteral("export const options = [;"));
    edit.setText(broken);
    check.expect(edit.save() && readText(file) == broken.toStdString(),
                 QStringLiteral("a broken post is saved anyway"));
    check.expect(edit.status().contains(QStringLiteral("does not load")) &&
                     edit.status().contains(QStringLiteral("line %1").arg(brokenLine)),
                 QStringLiteral("the editor shows the error with its line %1: %2")
                     .arg(brokenLine)
                     .arg(edit.status()));
    check.expect(
        edit.errorLine() == brokenLine,
        QStringLiteral("the editor marks line %1 (%2)").arg(brokenLine).arg(edit.errorLine()));
    check.expect(listedAs(probe, QStringLiteral("edit-me"), QStringLiteral("does not load")),
                 QStringLiteral("the list marks the post as not loading"));
    const bool selected = probe.select(QStringLiteral("My posts"), "edit-me");
    const QString details = probe.details();
    check.expect(
        selected && details.contains(QStringLiteral("does not load")) &&
            details.contains(QStringLiteral("edit-me.js")),
        QStringLiteral("its details give the error: %1").arg(details.simplified().left(200)));

    // Fix it.
    edit.setText(good);
    const bool saved = edit.save();
    check.expect(saved && edit.errorLine() == 0 &&
                     edit.status().contains(QStringLiteral("loads")) &&
                     listedAs(probe, QStringLiteral("edit-me"), QString()),
                 QStringLiteral("fixed, it loads again: %1").arg(edit.status()));

    // A change made outside OxCAM.
    const std::string outside =
        post::withIdAndName(good.toStdString(), "edit-me", "Edited outside");
    writeText(file, outside);
    check.expect(waitFor([&] {
                     return listedAs(probe, QStringLiteral("edit-me"),
                                     QStringLiteral("Edited outside"));
                 }),
                 QStringLiteral("the list shows a change made outside OxCAM"));
    check.expect(waitFor([&] { return edit.reloadOffered(); }),
                 QStringLiteral("the open editor offers to reload"));
    edit.reload();
    check.expect(edit.text().toStdString() == outside && !edit.reloadOffered(),
                 QStringLiteral("Reload shows the new text"));

    // Removed outside OxCAM, and written again a moment later: the editor still follows it.
    std::filesystem::remove(file);
    (void)waitFor([] { return false; }, 600); // the removal is seen and handled first
    const std::string again = post::withIdAndName(good.toStdString(), "edit-me", "Written again");
    writeText(file, again);
    check.expect(waitFor([&] { return edit.reloadOffered(); }),
                 QStringLiteral("a file removed and written again is still followed"));
    edit.reload();
    check.expect(edit.text().toStdString() == again,
                 QStringLiteral("Reload shows what was written again"));

    editor->close();
    dialog.close();
    return check.finish();
}

} // namespace ocam::gui
