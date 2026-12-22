// SPDX-FileCopyrightText: OxCAM contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#include "HelpMenuCheck.hpp"

#include "BugReportDialog.hpp"
#include "BuildInfo.hpp"
#include "Commands.hpp"
#include "MainWindow.hpp"

#include <ocam/document/Project.hpp>
#include <ocam/foundation/Version.hpp>
#include <ocam/post/Engine.hpp>

#include <QAction>
#include <QApplication>
#include <QCheckBox>
#include <QClipboard>
#include <QDesktopServices>
#include <QFile>
#include <QMenu>
#include <QMenuBar>
#include <QPushButton>
#include <QTimer>
#include <QUrlQuery>
#include <cstdio>
#include <functional>

namespace ocam::gui {

OpenedUrls::OpenedUrls() {
    QDesktopServices::setUrlHandler(QStringLiteral("https"), this, "open");
}

OpenedUrls::~OpenedUrls() {
    QDesktopServices::unsetUrlHandler(QStringLiteral("https"));
}

int checkHelpMenu(MainWindow& window, const QString& issueTemplate, const QString& screenshot) {
    int failed = 0;
    const auto expect = [&](bool ok, const QString& what) {
        std::printf("%s: %s\n", what.toUtf8().constData(), ok ? "ok" : "FAILED");
        std::fflush(stdout);
        failed += ok ? 0 : 1;
    };
    OpenedUrls opened;

    const QMenu* help = nullptr;
    for (const QAction* a : window.menuBar()->actions()) {
        help = a->text() == QStringLiteral("&Help") ? a->menu() : help;
    }
    const auto inHelp = [&](const char* id) {
        const Command* c = window.commands().find(QString::fromLatin1(id));
        QAction* action = c && help && help->actions().contains(c->action) ? c->action : nullptr;
        expect(action != nullptr, QStringLiteral("%1 is in Help").arg(QString::fromLatin1(id)));
        return action;
    };
    QAction* documentation = inHelp("help.documentation");
    QAction* report = inHelp("help.reportBug");
    if (!documentation || !report) {
        return 1;
    }

    // -- Documentation
    const BuildInfo release{"1234abcd", false, true};
    const BuildInfo development{"1234abcd", true, false};
    const QString site = QStringLiteral("https://just-push-it.github.io/OxCAM/");
    expect(documentationUrl("0.6.0", release) == QUrl(site + QStringLiteral("0.6.0/")),
           QStringLiteral("a release opens its own docs"));
    expect(documentationUrl("0.6.0", development) == QUrl(site + QStringLiteral("dev/")),
           QStringLiteral("a development build opens the development docs"));
    documentation->trigger();
    expect(opened.urls.size() == 1 &&
               opened.urls.front() == documentationUrl(kVersionString, buildInfo()),
           QStringLiteral("Documentation opens this build's docs"));
    opened.urls.clear();

    // -- The lines
    expect(versionAndBuild("0.6.0", release) == QStringLiteral("0.6.0 (1234abcd)"),
           QStringLiteral("a release's version and build"));
    expect(versionAndBuild("0.6.0", development) ==
               QStringLiteral("0.6.0, development build (1234abcd, modified)"),
           QStringLiteral("a development build's version and build"));

    /// Opens the window from the menu, and closes it if `use` left it open.
    const auto inWindow = [&](const std::function<void(BugReportDialog&)>& use) {
        bool shown = false;
        QTimer::singleShot(300, &window, [&] {
            auto* dialog = qobject_cast<BugReportDialog*>(QApplication::activeModalWidget());
            if (!dialog) {
                return;
            }
            shown = true;
            use(*dialog);
            if (dialog->isVisible()) {
                dialog->reject();
            }
        });
        report->trigger();
        expect(shown, QStringLiteral("Report a Bug shows its window"));
    };
    const auto press = [](const BugReportDialog& dialog, const char* name) {
        dialog.findChild<QPushButton*>(QString::fromLatin1(name))->click();
    };
    using Items = QList<std::pair<QString, QString>>;
    const auto items = [&] {
        return opened.urls.empty() ? Items()
                                   : QUrlQuery(opened.urls.back()).queryItems(QUrl::FullyDecoded);
    };
    const auto names = [&] {
        QStringList out;
        for (const auto& [name, value] : items()) {
            out << name;
        }
        return out.join(QLatin1Char(' '));
    };

    QString copied;
    inWindow([&](BugReportDialog& dialog) {
        if (!screenshot.isEmpty()) {
            expect(dialog.grab().save(screenshot), QStringLiteral("saved the window"));
        }
        press(dialog, "bugReportCopy");
        copied = QGuiApplication::clipboard()->text();
        expect(dialog.isVisible() && opened.urls.empty(),
               QStringLiteral("nothing is opened before the user says so"));
        press(dialog, "bugReportOpen");
    });
    expect(opened.urls.size() == 1 &&
               opened.urls.front().toString().startsWith(QStringLiteral(
                   "https://github.com/just-push-it/OxCAM/issues/new?template=bug_report.yml&")),
           QStringLiteral("Open GitHub Issue opens the bug form once"));
    expect(names() == QStringLiteral("template version system machine post"),
           QStringLiteral("everything ticked is filled in: ") + names());
    QFile file(issueTemplate);
    const QString form =
        file.open(QIODevice::ReadOnly) ? QString::fromUtf8(file.readAll()) : QString();
    for (const auto& [name, value] : items()) {
        if (name == QStringLiteral("template")) {
            continue;
        }
        expect(form.contains(QStringLiteral("    id: %1\n").arg(name)),
               QStringLiteral("the form has the field ") + name);
        expect(!value.isEmpty() && copied.contains(value),
               QStringLiteral("the copied report has it too: ") + value);
    }
    // A project with telling names, posted with a post of its own.
    document::Project project;
    project.name = "Secret part";
    document::Setup setup;
    setup.name = "Secret setup";
    const post::PostScript& builtin = post::builtinPost("fanuc-generic-mill");
    project.posts.push_back({"secret-customer.js", builtin.source()});
    setup.post = document::PostChoice{builtin.manifest().id, true};
    const auto fields = [&](const document::Setup* of) {
        QStringList out;
        bool secret = false;
        for (const BugReportLine& line : bugReportLines(project, of)) {
            out << line.field;
            secret = secret || line.value.contains(QStringLiteral("secret"), Qt::CaseInsensitive);
        }
        return secret ? QStringLiteral("a secret") : out.join(QLatin1Char(' '));
    };
    expect(fields(&setup) == QStringLiteral("version system machine post"),
           QStringLiteral("no project, setup or file name is in it: ") + fields(&setup));
    project.posts.front().source = "not a post";
    expect(fields(&setup) == QStringLiteral("version system machine"),
           QStringLiteral("a post that does not load is left out: ") + fields(&setup));
    expect(fields(nullptr) == QStringLiteral("version system"),
           QStringLiteral("no setup, no machine or post: ") + fields(nullptr));

    opened.urls.clear();
    inWindow([&](BugReportDialog& dialog) {
        for (const char* name : {"bugReport_system", "bugReport_machine"}) {
            dialog.findChild<QCheckBox*>(QString::fromLatin1(name))->setChecked(false);
        }
        press(dialog, "bugReportCopy");
        copied = QGuiApplication::clipboard()->text();
        press(dialog, "bugReportOpen");
    });
    expect(names() == QStringLiteral("template version post"),
           QStringLiteral("what is not ticked is left out: ") + names());
    expect(copied.count(QLatin1Char('\n')) == 2,
           QStringLiteral("and out of the copied report: ") + copied);

    // A name with characters that mean something in an address.
    opened.urls.clear();
    const QString name = QStringLiteral("Mill 3+2 & 50% #1");
    BugReportDialog dialog({{QStringLiteral("machine"), QStringLiteral("Machine"), name}});
    press(dialog, "bugReportOpen");
    expect(!opened.urls.empty() && opened.urls.back().toEncoded().endsWith(
                                       "&machine=Mill%203%2B2%20%26%2050%25%20%231"),
           QStringLiteral("a name arrives as it is"));

    opened.urls.clear();
    inWindow([](BugReportDialog& d) { d.reject(); });
    expect(opened.urls.empty(), QStringLiteral("Cancel opens nothing"));

    std::printf("help menu check: %s\n", failed == 0 ? "all ok" : "FAILED");
    std::fflush(stdout);
    return failed == 0 ? 0 : 1;
}

} // namespace ocam::gui
