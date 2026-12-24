// SPDX-FileCopyrightText: OxCAM contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#include "WorkholdingTreeCheck.hpp"

#include "JawSets.hpp"
#include "WorkholdingLibrary.hpp"
#include "WorkholdingLibraryDialog.hpp"
#include "probes/Probes.hpp"

#include <ocam/document/Workholding.hpp>

#include <QApplication>
#include <QDialog>
#include <QElapsedTimer>
#include <QFileDialog>
#include <QImage>
#include <QLineEdit>
#include <QMessageBox>
#include <QPointer>
#include <QPushButton>
#include <QString>
#include <QStringList>
#include <QThread>
#include <QTimer>
#include <cstdio>
#include <functional>

namespace ocam::gui {
namespace {

using test::WorkholdingLibraryDialogProbe;

void settle(int ms = 50) {
    QElapsedTimer clock;
    clock.start();
    do {
        QApplication::processEvents(QEventLoop::AllEvents, 10);
        QThread::msleep(2);
    } while (clock.elapsed() < ms);
}

/// Does `act`, answering the message box it opens; true when it opened one.
bool answering(QMessageBox::StandardButton button, const std::function<void()>& act) {
    bool asked = false;
    QTimer poll;
    QObject::connect(&poll, &QTimer::timeout, &poll, [&] {
        auto* box = qobject_cast<QMessageBox*>(QApplication::activeModalWidget());
        if (QAbstractButton* b = box ? box->button(button) : nullptr) {
            asked = true;
            b->click();
        }
    });
    poll.start(10);
    act();
    settle();
    return asked;
}

/// Does `act`, giving the file dialog it opens `path`; true when it opened one.
bool choosing(const QString& path, const std::function<void()>& act) {
    bool asked = false;
    QTimer poll;
    QObject::connect(&poll, &QTimer::timeout, &poll, [&] {
        auto* files = qobject_cast<QFileDialog*>(QApplication::activeModalWidget());
        auto* name = files ? files->findChild<QLineEdit*>(QStringLiteral("fileNameEdit")) : nullptr;
        if (name && !asked) {
            asked = true;
            name->setText(path);
            QMetaObject::invokeMethod(files, "accept");
        }
    });
    poll.start(10);
    act();
    settle();
    return asked;
}

} // namespace

int checkWorkholdingTree(const std::filesystem::path& folder, const QString& screenshot) {
    namespace doc = document;
    int failed = 0;
    const auto check = [&](bool ok, const char* what) {
        std::printf("%s: %s\n", ok ? "ok" : "FAILED", what);
        std::fflush(stdout);
        failed += ok ? 0 : 1;
    };

    doc::WorkholdingPackage chuck = doc::loadWorkholdingFile(folder / "chuck.ocamhold");
    const doc::WorkholdingPackage vise = doc::loadWorkholdingFile(folder / "vise.ocamhold");
    std::filesystem::remove(folder / "chuck.ocamhold");
    std::filesystem::remove(folder / "vise.ocamhold");
    auto [hard, soft] = testJawSets(chuck.workholding);
    const auto save = [](doc::WorkholdingPackage package, const char* name) {
        package.workholding.name = name;
        package.workholding.description.clear();
        WorkholdingLibrary::save(package); // by its id, as the library names its files
    };
    save(chuck, "Chuck 160");
    doc::WorkholdingPackage larger = chuck;
    larger.workholding.id = Uuid::generate();
    larger.workholding.jawMount->interfaceName = "test  JAWS"; // compared without case or spacing
    save(larger, "Chuck 200");
    doc::WorkholdingPackage jaws;
    jaws.files = {*chuck.files.find(hard.parts.front().sha256)};
    jaws.workholding = hard;
    save(jaws, "Hard jaws");
    jaws.workholding = soft;
    save(jaws, "Soft jaws");
    jaws.workholding = soft;
    jaws.workholding.id = Uuid::generate();
    jaws.workholding.jawSet->interfaceName = "Another chuck";
    save(jaws, "Loose jaws");
    save(vise, "Vise");

    // A question nobody expected fails the test instead of holding it up.
    QTimer unexpected;
    QPointer<QWidget> open;
    QObject::connect(&unexpected, &QTimer::timeout, &unexpected, [&] {
        QWidget* modal = QApplication::activeModalWidget();
        if (modal && modal == open) {
            const auto* box = qobject_cast<QMessageBox*>(modal);
            std::printf("left open: %s\n",
                        (box ? box->text() : modal->windowTitle()).toUtf8().constData());
            check(false, "no question is left open");
            modal->close();
        }
        open = modal;
    });
    unexpected.start(3000);

    WorkholdingLibraryDialog dialog;
    dialog.show();
    settle(300);
    WorkholdingLibraryDialogProbe probe(dialog);
    const auto rows = [&](const QStringList& expected) {
        const QStringList shown = probe.listRows();
        if (shown != expected) {
            std::printf("the list shows:\n%s\n",
                        shown.join(QLatin1Char('\n')).toUtf8().constData());
        }
        return shown == expected;
    };
    const auto edited = [&] {
        return dialog.editedPackage().workholding;
    };
    const auto selected = [&](const char* row, const char* name) {
        const bool ok = probe.selectedRow() == QLatin1String(row) && edited().name == name;
        if (!ok) {
            std::printf("selected '%s', in the editor '%s'\n",
                        probe.selectedRow().toUtf8().constData(), edited().name.c_str());
        }
        return ok;
    };
    const auto click = [&](const char* row) {
        if (!probe.clickRow(QLatin1String(row))) {
            check(false, row);
        }
        settle();
    };
    const auto press = [&](const char* button) {
        for (QPushButton* b : dialog.findChildren<QPushButton*>()) {
            if (b->text().startsWith(QLatin1String(button)) && b->isEnabled()) {
                b->click();
                return;
            }
        }
        check(false, button);
    };
    const auto type = [&](const char* text) {
        auto* field = dialog.findChild<QLineEdit*>(QStringLiteral("workholdingJawInterface"));
        field->setText(QLatin1String(text));
        emit field->textEdited(field->text());
    };

    const QStringList all{"Chuck 160",
                          "Chuck 160 > Hard jaws",
                          "Chuck 160 > Soft jaws",
                          "Chuck 200",
                          "Chuck 200 > Hard jaws",
                          "Chuck 200 > Soft jaws",
                          "Vise",
                          "Loose jaws"};
    check(rows(all), "each chuck has the sets that fit it, the one that fits none is last");
    check(selected("Chuck 160", "Chuck 160"), "the first chuck is selected at first");
    click("Chuck 160 > Soft jaws");
    check(selected("Chuck 160 > Soft jaws", "Soft jaws"), "a set is selected by a click");
    check(screenshot.isEmpty() || probe.snapshot().save(screenshot), "the picture is saved");
    click("Chuck 200 > Hard jaws");
    check(selected("Chuck 200 > Hard jaws", "Hard jaws"), "a set is selected under the other");
    const auto fromSecond = dialog.editedPackage();
    click("Chuck 160 > Hard jaws");
    check(selected("Chuck 160 > Hard jaws", "Hard jaws") &&
              dialog.editedPackage().workholding == fromSecond.workholding,
          "both places give the same set");
    click("Loose jaws");
    check(selected("Loose jaws", "Loose jaws"), "the set that fits none is selected");

    // Unsaved changes: kept from one place of the set to the other, asked about elsewhere.
    click("Chuck 200 > Hard jaws");
    probe.rename(QStringLiteral("Zero-point jaws"));
    check(!answering(QMessageBox::Cancel, [&] { click("Chuck 160 > Hard jaws"); }) &&
              selected("Chuck 160 > Hard jaws", "Zero-point jaws"),
          "the set's other place keeps the changes and asks nothing");
    check(answering(QMessageBox::Cancel, [&] { click("Vise"); }) &&
              selected("Chuck 160 > Hard jaws", "Zero-point jaws"),
          "Cancel stays on the set with its changes, where it was selected");
    check(
        answering(QMessageBox::Save, [&] { click("Vise"); }) && selected("Vise", "Vise") &&
            rows({"Chuck 160", "Chuck 160 > Soft jaws", "Chuck 160 > Zero-point jaws", "Chuck 200",
                  "Chuck 200 > Soft jaws", "Chuck 200 > Zero-point jaws", "Vise", "Loose jaws"}),
        "Save goes on to the one clicked, the set renamed in both places");
    click("Chuck 200 > Zero-point jaws");
    probe.rename(QStringLiteral("Not kept"));
    check(answering(QMessageBox::Discard, [&] { click("Chuck 200"); }) &&
              selected("Chuck 200", "Chuck 200"),
          "Discard goes on to the one clicked");
    click("Chuck 200 > Zero-point jaws");
    check(selected("Chuck 200 > Zero-point jaws", "Zero-point jaws"), "the changes are dropped");
    probe.rename(QStringLiteral("Hard jaws"));
    press("Save to library");
    settle();
    check(rows(all) && selected("Chuck 200 > Hard jaws", "Hard jaws"),
          "Save keeps the set selected where it was");

    click("Chuck 160");
    probe.rename(QStringLiteral("Chuck 165"));
    check(answering(QMessageBox::Save, [&] { click("Chuck 200 > Hard jaws"); }) &&
              selected("Chuck 200 > Hard jaws", "Hard jaws"),
          "Save goes on to the set under the chuck it was clicked at");
    click("Chuck 165");
    probe.rename(QStringLiteral("Chuck 160"));
    press("Save to library");
    settle();
    click("Chuck 200 > Hard jaws");

    // The interface name moves the set, and a chuck's moves the sets under it.
    type("Nothing takes it");
    press("Save to library");
    settle();
    check(rows({"Chuck 160", "Chuck 160 > Soft jaws", "Chuck 200", "Chuck 200 > Soft jaws", "Vise",
                "Hard jaws", "Loose jaws"}) &&
              selected("Hard jaws", "Hard jaws"),
          "a set that fits no chuck any more moves to the end, still selected");
    type("Test jaws");
    press("Save to library");
    settle();
    check(rows(all) && selected("Chuck 160 > Hard jaws", "Hard jaws"),
          "and back under both chucks");
    click("Chuck 200");
    type("Another chuck");
    press("Save to library");
    settle();
    check(rows({"Chuck 160", "Chuck 160 > Hard jaws", "Chuck 160 > Soft jaws", "Chuck 200",
                "Chuck 200 > Loose jaws", "Vise"}) &&
              selected("Chuck 200", "Chuck 200"),
          "a chuck's new interface takes the sets that fit it now");
    type("Test jaws");
    press("Save to library");
    settle();
    check(rows(all), "and gives them back");

    // Duplicate, delete, export and import from the second place.
    const QStringList twoSoft{"Chuck 160",
                              "Chuck 160 > Hard jaws",
                              "Chuck 160 > Soft jaws",
                              "Chuck 160 > Soft jaws (copy)",
                              "Chuck 200",
                              "Chuck 200 > Hard jaws",
                              "Chuck 200 > Soft jaws",
                              "Chuck 200 > Soft jaws (copy)",
                              "Vise",
                              "Loose jaws"};
    click("Chuck 200 > Soft jaws");
    press("Duplicate");
    settle();
    check(rows(twoSoft) && selected("Chuck 200 > Soft jaws (copy)", "Soft jaws (copy)"),
          "Duplicate puts the copy under both, selected under the chuck it was made at");
    const QString file = QString::fromStdU16String((folder / ".." / "copy.ocamhold").u16string());
    check(choosing(file, [&] { press("Export..."); }) &&
              std::filesystem::exists(folder / ".." / "copy.ocamhold"),
          "Export writes the set");
    check(answering(QMessageBox::Yes, [&] { press("Delete"); }) && rows(all),
          "Delete takes it from both");
    click("Chuck 200");
    check(choosing(file, [&] { press("Import..."); }) && rows(twoSoft) &&
              selected("Chuck 200 > Soft jaws (copy)", "Soft jaws (copy)"),
          "Import puts it back under both");
    check(answering(QMessageBox::Yes, [&] { press("Delete"); }) && rows(all), "deleted again");
    click("Chuck 160");
    check(answering(QMessageBox::Yes, [&] { press("Delete"); }) &&
              rows({"Chuck 200", "Chuck 200 > Hard jaws", "Chuck 200 > Soft jaws", "Vise",
                    "Loose jaws"}),
          "with one chuck deleted, its sets stay under the other");

    std::printf("workholding tree test: %s\n", failed == 0 ? "all ok" : "FAILED");
    return failed == 0 ? 0 : 1;
}

} // namespace ocam::gui
