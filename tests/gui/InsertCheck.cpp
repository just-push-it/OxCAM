// SPDX-FileCopyrightText: OxCAM contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#include "InsertCheck.hpp"

#include "Commands.hpp"
#include "MainWindow.hpp"
#include "ProjectTree.hpp"
#include "PropertyPanel.hpp"
#include "SnippetLibrary.hpp"
#include "probes/Probes.hpp"

#include <ocam/document/PostSetup.hpp>
#include <ocam/document/Snippets.hpp>
#include <ocam/foundation/Cancel.hpp>
#include <ocam/foundation/Progress.hpp>

#include <QAction>
#include <QCoreApplication>
#include <QEvent>
#include <QEventLoop>
#include <QLineEdit>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QSettings>
#include <QTemporaryDir>
#include <QTreeWidgetItemIterator>
#include <cstdio>
#include <optional>
#include <string>
#include <vector>

namespace ocam::gui {

using test::MainWindowProbe;

int checkInserts(MainWindow& window) {
    MainWindowProbe probe(window);
    int failed = 0;
    const auto expect = [&](bool ok, const std::string& what) {
        std::printf("%s: %s\n", what.c_str(), ok ? "ok" : "FAILED");
        std::fflush(stdout);
        failed += ok ? 0 : 1;
    };
    // Pages drawn again are deleted later: gone before their fields are looked for.
    const auto settle = [] {
        for (int i = 0; i < 10; ++i) {
            QCoreApplication::processEvents(QEventLoop::AllEvents, 5);
            QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
        }
    };
    const document::Document& d = *probe.document();
    if (d.project().setups.empty() || d.project().setups.front().operations.empty()) {
        std::fprintf(stderr, "needs the sample project\n");
        return 2;
    }
    const Uuid setupId = d.project().setups.front().id;
    // The setup's operations as they are now (a reference: never a copy kept past an edit).
    const auto operations = [&]() -> const std::vector<document::Operation>& {
        return d.project().findSetup(setupId)->operations;
    };

    // A library of its own: a new folder gets the examples. The setting is put back however the
    // check ends (run without --settings-dir, it is the user's).
    const QString libraryKey = QStringLiteral("snippetLibraryFolder");
    const QVariant libraryBefore = QSettings().value(libraryKey);
    struct RestoreLibrary {
        QString key;
        QVariant value;
        ~RestoreLibrary() {
            QSettings settings;
            if (value.isValid()) {
                settings.setValue(key, value);
            } else {
                settings.remove(key);
            }
        }
    } restoreLibrary{libraryKey, libraryBefore};
    QTemporaryDir dir;
    QSettings().setValue(libraryKey, dir.filePath(QStringLiteral("snippets")));
    const auto examples = SnippetLibrary::load();
    expect(examples.size() == document::exampleSnippets().size(),
           "a new library has the example snippets");
    document::Snippet probeCheck;
    probeCheck.id = "probe-check";
    probeCheck.name = "Probe check";
    probeCheck.text = "(CHECK {what})\nM01";
    probeCheck.parameters.push_back({"what", "What to check", false, "THE BORE"});
    SnippetLibrary::save(probeCheck);
    const std::optional<document::Snippet> saved = SnippetLibrary::find("probe-check");
    expect(saved && saved->text == probeCheck.text, "a snippet saved in the library loads");
    if (!saved) {
        return failed;
    }

    // G-code > Optional stop, after the last operation.
    probe.selectOperation(static_cast<int>(operations().size()) - 1);
    settle();
    const Command* stop =
        window.commands().find(QStringLiteral("operation.nc_insert.optional_stop"));
    expect(stop && stop->action, "the G-code menu has Optional stop");
    if (!stop || !stop->action) {
        return failed;
    }
    const std::size_t before = operations().size();
    stop->action->trigger();
    settle();
    expect(operations().size() == before + 1 && document::isNcInsert(operations().back().type),
           "Optional stop adds a G-code insert");
    const Uuid stopId = operations().back().id;
    bool shown = false;
    for (QTreeWidgetItemIterator it(probe.tree()); *it; ++it) {
        shown = shown || ((*it)->text(1) == QStringLiteral("M01") &&
                          (*it)->text(0).startsWith(QStringLiteral("Optional stop")));
    }
    expect(shown, "the tree shows the insert with its summary M01");

    // From the library's snippet: copied into the project, with its page.
    probe.insertSnippet(*saved);
    settle();
    expect(operations().size() == before + 2, "an insert from a snippet is added");
    const Uuid snippetOp = operations().back().id;
    expect(d.project().findSnippet("probe-check") != nullptr,
           "the snippet is copied into the project");
    probe.selectOperationById(snippetOp);
    settle();
    PropertyPanel* panel = probe.propertyPanel();
    auto* output = panel->findChild<QPlainTextEdit*>(QStringLiteral("insertOutput"));
    expect(output && output->toPlainText() == QStringLiteral("(CHECK THE BORE)\nM01"),
           "the insert's page shows its output with the default value");
    auto* value = panel->findChild<QLineEdit*>(QStringLiteral("insertValue_what"));
    expect(value != nullptr, "the page has the snippet's parameter");
    if (value) {
        value->setText(QStringLiteral("THE SLOT"));
        emit value->editingFinished();
        settle();
        output = panel->findChild<QPlainTextEdit*>(QStringLiteral("insertOutput"));
        expect(output && output->toPlainText() == QStringLiteral("(CHECK THE SLOT)\nM01"),
               "a value typed changes the output");
    }

    // Posted: in their places, the snippet filled.
    CancelToken cancel;
    NullProgress progress;
    const document::Setup& setup = *d.project().findSetup(setupId);
    const document::PostOutput out =
        document::postSetup(d, setupId, document::machineFor(d.project(), setup), cancel, progress);
    for (const std::string& e : out.errors) {
        std::printf("  post error: %s\n", e.c_str());
    }
    expect(out.errors.empty(), "the setup posts");
    const std::size_t check = out.gcode.find("(CHECK THE SLOT)");
    const std::size_t m01 =
        check == std::string::npos ? std::string::npos : out.gcode.rfind("M01", check);
    expect(m01 != std::string::npos && check != std::string::npos,
           "the program has the optional stop, then the snippet's text with the value");
    const std::size_t lastCut = out.gcode.rfind("G1 ");
    expect(lastCut != std::string::npos && lastCut < m01,
           "the inserts come after the last operation's cuts");

    // The library's copy changed: the page offers it, also when saved in the same second as the
    // project's copy (the library's is then the later one).
    document::Snippet changed = *saved;
    changed.text = "(CHECK {what} AGAIN)\nM01";
    SnippetLibrary::save(changed);
    probe.selectOperationById(stopId);
    settle();
    probe.selectOperationById(snippetOp);
    settle();
    auto* update = panel->findChild<QPushButton*>(QStringLiteral("insertUpdateSnippet"));
    expect(update != nullptr, "a newer library copy is offered");
    if (update) {
        update->click();
        settle();
        const document::Snippet* inProject = d.project().findSnippet("probe-check");
        expect(inProject && inProject->text == changed.text,
               "Update From Library puts it in the project");
        output = panel->findChild<QPlainTextEdit*>(QStringLiteral("insertOutput"));
        expect(output && output->toPlainText() == QStringLiteral("(CHECK THE SLOT AGAIN)\nM01"),
               "the output follows, with the insert's value");
        expect(panel->findChild<QPushButton*>(QStringLiteral("insertUpdateSnippet")) == nullptr,
               "then it is not offered any more");
    }

    // Ctrl+S with the focus still in a raw insert's G-code: what is typed is saved with it.
    const Command* raw = window.commands().find(QStringLiteral("operation.nc_insert.raw"));
    const Command* save = window.commands().find(QStringLiteral("file.save"));
    expect(raw && raw->action && save && save->action, "the raw G-code and Save commands");
    if (raw && raw->action && save && save->action) {
        raw->action->trigger();
        settle();
        const Uuid rawId = operations().back().id;
        probe.selectOperationById(rawId);
        settle();
        auto* text = panel->findChild<QPlainTextEdit*>(QStringLiteral("insertText"));
        expect(text != nullptr, "the raw insert's page has its G-code");
        QTemporaryDir saveDir;
        if (text && saveDir.isValid()) {
            probe.saveAs(std::filesystem::path(
                saveDir.filePath(QStringLiteral("inserts.ocam")).toStdU16String()));
            text->setPlainText(QStringLiteral("M31\nM32")); // typed: the field not left
            save->action->trigger();
            settle();
            const document::Operation* op = d.project().findOperation(rawId);
            expect(op && op->parameters.contains("text") && op->parameters.at("text") == "M31\nM32",
                   "Save keeps the G-code typed in the field");
            expect(!d.isModified(), "and it is in the file saved");
        }
    }
    return failed;
}

} // namespace ocam::gui
