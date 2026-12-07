// SPDX-FileCopyrightText: OxCAM contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#include "ToolFoldersCheck.hpp"

#include "ToolLibraryDialog.hpp"
#include "probes/Probes.hpp"

#include <ocam/document/Commands.hpp>
#include <ocam/foundation/Error.hpp>
#include <ocam/tooling/ToolLibrary.hpp>

#include <QApplication>
#include <QComboBox>
#include <QDir>
#include <QDoubleSpinBox>
#include <QFile>
#include <QPushButton>
#include <QTreeWidget>
#include <cmath>
#include <cstdio>
#include <filesystem>

namespace ocam::gui {
namespace {

// Libraries as the other program exports them, written by hand with made-up tools.
const char* const kDrills = R"({"data": [
  {"type": "drill", "unit": "millimeters", "description": "Made-up drill 8",
   "guid": "aaaaaaaa-0000-4000-8000-0000000000d1",
   "geometry": {"DC": 8, "LCF": 40, "OAL": 90, "SFDM": 8, "NOF": 2, "SIG": 140, "LB": 55},
   "post-process": {"number": 1},
   "start-values": {"presets": [
     {"name": "Steel", "v_c": 80, "n": 3183.0988618379069, "f_n": 0.2, "tool-coolant": "flood"}]}},
  {"type": "drill", "unit": "millimeters", "description": "Made-up drill 5",
   "guid": "aaaaaaaa-0000-4000-8000-0000000000d2",
   "geometry": {"DC": 5, "LCF": 30, "OAL": 70, "SFDM": 5, "NOF": 2, "SIG": 118, "LB": 40},
   "post-process": {"number": 1}},
  {"type": "drill", "unit": "millimeters", "description": "Made-up drill 3",
   "guid": "aaaaaaaa-0000-4000-8000-0000000000d3",
   "geometry": {"DC": 3, "LCF": 20, "OAL": 50, "SFDM": 3, "NOF": 2, "SIG": 118, "LB": 30}}
], "version": 1})";

const char* const kMills = R"({"data": [
  {"type": "flat end mill", "unit": "millimeters", "description": "Made-up end mill 10",
   "guid": "aaaaaaaa-0000-4000-8000-0000000000e1",
   "geometry": {"DC": 10, "LCF": 25, "OAL": 75, "SFDM": 10, "NOF": 3, "LB": 35},
   "post-process": {"number": 1},
   "start-values": {"presets": [
     {"name": "Aluminium", "v_c": 300, "n": 9549.2965855137202, "f_z": 0.05,
      "v_f": 1432.394487827058, "v_f_plunge": 400, "tool-coolant": "flood"}]}},
  {"type": "boring bar", "unit": "millimeters", "description": "Made-up boring bar",
   "guid": "aaaaaaaa-0000-4000-8000-0000000000e2",
   "geometry": {"DC": 12, "LCF": 4, "OAL": 60, "SFDM": 8, "NOF": 4, "TA": 30}}
], "version": 1})";

// The thread mill gives no pitch: it needs one. The probe is usable, its body to check. The
// single-point thread mill imports with its range of pitches and no note (DL-0112).
const char* const kThreads = R"({"data": [
  {"type": "thread mill", "unit": "millimeters", "description": "Made-up thread mill",
   "guid": "aaaaaaaa-0000-4000-8000-0000000000f1",
   "geometry": {"DC": 8, "LCF": 15, "OAL": 60, "SFDM": 8, "NOF": 3, "LB": 25}},
  {"type": "probe", "unit": "millimeters", "description": "Made-up probe",
   "guid": "aaaaaaaa-0000-4000-8000-0000000000f2",
   "geometry": {"DC": 6, "LB": 100, "SFDM": 4.5}},
  {"type": "thread mill", "unit": "millimeters", "description": "Made-up single-point mill",
   "guid": "aaaaaaaa-0000-4000-8000-0000000000f3",
   "geometry": {"DC": 7.4, "LCF": 2, "OAL": 63, "SFDM": 8, "NOF": 3, "NT": 1, "LB": 30,
                "TPN": 0.75, "TPX": 1.75}}
], "version": 1})";

class Check {
public:
    void expect(bool ok, const QString& what) {
        std::printf("%s: %s\n", what.toUtf8().constData(), ok ? "ok" : "FAILED");
        failed_ += ok ? 0 : 1;
    }
    void same(const QStringList& got, const QStringList& want, const QString& what) {
        expect(got == want,
               QStringLiteral("%1: [%2]%3")
                   .arg(what, got.join(QStringLiteral(" | ")),
                        got == want
                            ? QString()
                            : QStringLiteral(", want [%1]").arg(want.join(QStringLiteral(" | ")))));
    }
    int failed() const { return failed_; }

private:
    int failed_ = 0;
};

QString written(const QDir& dir, const QString& name, const char* text) {
    const QString path = dir.filePath(name);
    QFile file(path);
    if (file.open(QIODevice::WriteOnly | QIODevice::Truncate)) {
        file.write(text);
    }
    return path;
}

void settle() {
    QApplication::processEvents();
    QApplication::processEvents();
}

} // namespace

int checkToolFolders(const QString& directory, const QStringList& files) {
    QDir().mkpath(directory);
    const QDir dir(directory);
    tooling::ToolLibrary lib;
    lib.id = Uuid::generate();
    lib.name = "Shop";
    ToolLibraryDialog dialog(lib, ToolLibraryDialog::Mode::LibraryFile);
    dialog.setToolFilter({}); // a filter kept from an earlier run would hide tools
    dialog.show();
    settle();
    test::ToolLibraryDialogProbe probe(dialog);
    Check check;

    if (!files.isEmpty()) {
        const ToolLibraryDialog::ImportSummary summary = dialog.importTools(files);
        settle();
        std::printf("imported %d tool(s), %d holder(s); %d note(s), %d file(s) not read\n",
                    summary.tools, summary.holders, static_cast<int>(summary.notes.size()),
                    static_cast<int>(summary.failed.size()));
        for (const QString& line : probe.folderLines()) {
            std::printf("  %s\n", line.toUtf8().constData());
        }
        dialog.grab().save(dir.filePath(QStringLiteral("imported_all.png")));
        const tooling::ToolLibrary& got = dialog.library();
        if (!got.folders.empty()) {
            dialog.setCurrentFolder(QString::fromStdString(got.folders.front()));
            if (!got.tools.empty()) {
                probe.selectFirstShown();
            }
            settle();
            dialog.grab().save(dir.filePath(QStringLiteral("imported_folder.png")));
        }
        return summary.failed.isEmpty() ? 0 : 1;
    }

    check.expect(dialog.findChild<QPushButton*>(QStringLiteral("importTools")) != nullptr,
                 QStringLiteral("the window has an Import button"));
    check.expect(!probe.foldersShown(),
                 QStringLiteral("no folder list while the library has no folder"));

    // Two files: each file's tools in a folder of the file's name. The boring bar is left out.
    const QStringList paths{written(dir, QStringLiteral("Drills - Made up.json"), kDrills),
                            written(dir, QStringLiteral("End mills.json"), kMills)};
    ToolLibraryDialog::ImportSummary summary = dialog.importTools(paths);
    settle();
    check.expect(summary.tools == 4 && summary.present == 0 && summary.failed.isEmpty(),
                 QStringLiteral("4 tools imported: %1, %2 present, %3 failed")
                     .arg(summary.tools)
                     .arg(summary.present)
                     .arg(summary.failed.size()));
    check.expect(summary.notes.filter(QStringLiteral("boring bar")).size() == 1,
                 QStringLiteral("a note for the tool left out: [%1]")
                     .arg(summary.notes.join(QStringLiteral(" | "))));
    check.expect(probe.foldersShown(), QStringLiteral("the folder list shows"));
    check.same(probe.folderLines(),
               {QStringLiteral("All tools (4)"), QStringLiteral("Drills - Made up (3)"),
                QStringLiteral("End mills (1)")},
               QStringLiteral("folders after the import"));
    check.expect(dialog.library().validate(tooling::ToolNumbers::Optional).empty(),
                 QStringLiteral("no problems: tools may share a number or have none"));
    dialog.grab().save(dir.filePath(QStringLiteral("folders_all.png")));

    // A folder's tools; a tool without a number shows none.
    dialog.setCurrentFolder(QStringLiteral("Drills - Made up"));
    settle();
    check.same(probe.toolLines(),
               {QStringLiteral("T  Made-up drill 3"), QStringLiteral("T1  Made-up drill 5"),
                QStringLiteral("T1  Made-up drill 8")},
               QStringLiteral("the drills folder"));

    // Importing the same file again adds nothing.
    summary = dialog.importTools({paths.front()});
    settle();
    check.expect(summary.tools == 0 && summary.present == 3,
                 QStringLiteral("a second import adds nothing: %1 added, %2 present")
                     .arg(summary.tools)
                     .arg(summary.present));

    // A folder in a folder, and a tool moved into it.
    dialog.addFolder(QStringLiteral("Drills - Made up/Short"));
    settle();
    check.expect(dialog.currentFolder() == QStringLiteral("Drills - Made up/Short"),
                 QStringLiteral("the new folder is shown: %1").arg(dialog.currentFolder()));
    check.same(probe.toolLines(), {}, QStringLiteral("the new folder is empty"));
    dialog.setCurrentFolder(QStringLiteral("Drills - Made up"));
    settle();
    check.expect(probe.selectToolNamed(QStringLiteral("Made-up drill 3")),
                 QStringLiteral("the 3 mm drill selected"));
    dialog.moveSelectedTo(QStringLiteral("Drills - Made up/Short"));
    settle();
    check.same(probe.folderLines(),
               {QStringLiteral("All tools (4)"), QStringLiteral("Drills - Made up (3)"),
                QStringLiteral("  Short (1)"), QStringLiteral("End mills (1)")},
               QStringLiteral("folders after the move"));
    dialog.setCurrentFolder(QStringLiteral("Drills - Made up/Short"));
    settle();
    check.same(probe.toolLines(), {QStringLiteral("T  Made-up drill 3")},
               QStringLiteral("the folder in the folder"));
    dialog.grab().save(dir.filePath(QStringLiteral("folders_inner.png")));

    // A new tool goes into the folder shown.
    dialog.setCurrentFolder(QStringLiteral("End mills"));
    settle();
    dialog.addTool(tooling::ToolType::BallEndMill);
    settle();
    check.expect(dialog.library().tools.back().folder == "End mills",
                 QStringLiteral("a new tool is in the folder shown: '%1'")
                     .arg(QString::fromStdString(dialog.library().tools.back().folder)));

    // The import report: the notes in groups, what needs a value first, and a note's tool shown
    // in the library by a double-click.
    dialog.importAndReport({written(dir, QStringLiteral("Threads.json"), kThreads), paths.back()});
    settle();
    auto* report = dialog.findChild<QDialog*>(QStringLiteral("importReport"));
    auto* notes = dialog.findChild<QTreeWidget*>(QStringLiteral("importReportNotes"));
    check.expect(report && report->isVisible() && notes, QStringLiteral("the import report shows"));
    if (notes) {
        QStringList groups;
        for (int g = 0; g < notes->topLevelItemCount(); ++g) {
            groups << notes->topLevelItem(g)->text(0);
        }
        check.same(groups,
                   {QStringLiteral("Need a value before they can be used (1)"),
                    QStringLiteral("Left out of the library (1)"),
                    QStringLiteral("Usable, with values to check (1)")},
                   QStringLiteral("the report's groups"));
        QTreeWidgetItem* needs = notes->topLevelItem(0);
        QTreeWidgetItem* row = needs ? needs->child(0) : nullptr;
        check.expect(row && row->text(0) == QStringLiteral("Made-up thread mill") &&
                         row->text(2) == QStringLiteral("Threads"),
                     QStringLiteral("the thread mill's note: %1 | %2")
                         .arg(row ? row->text(0) : QString(), row ? row->text(1) : QString()));
        check.expect(
            dialog.currentFolder() == QStringLiteral("End mills"),
            QStringLiteral("the last file's folder is shown: %1").arg(dialog.currentFolder()));
        if (row) {
            notes->setCurrentItem(row);
            emit notes->itemActivated(row, 0); // as a double-click does
            settle();
        }
        check.expect(dialog.currentFolder() == QStringLiteral("Threads") &&
                         probe.currentToolName() == QStringLiteral("Made-up thread mill"),
                     QStringLiteral("the note's tool is shown: %1 in '%2'")
                         .arg(probe.currentToolName(), dialog.currentFolder()));
        report->grab().save(dir.filePath(QStringLiteral("import_report.png")));
    }
    if (report) {
        report->close();
    }

    // A single-point thread mill: its form and its range of pitches in the editor, in place of
    // one pitch; multi-form shows the pitch again (DL-0112).
    check.expect(probe.selectToolNamed(QStringLiteral("Made-up single-point mill")),
                 QStringLiteral("the single-point thread mill is listed"));
    settle();
    auto* form = dialog.findChild<QComboBox*>(QStringLiteral("threadForm"));
    auto* finest = dialog.findChild<QDoubleSpinBox*>(QStringLiteral("minPitch"));
    auto* coarsest = dialog.findChild<QDoubleSpinBox*>(QStringLiteral("maxPitch"));
    auto* pitch = dialog.findChild<QDoubleSpinBox*>(QStringLiteral("threadPitch"));
    check.expect(form && finest && coarsest && pitch, QStringLiteral("the thread mill's fields"));
    if (form && finest && coarsest && pitch) {
        const auto single = [&] {
            for (const tooling::Tool& t : dialog.library().tools) {
                if (t.name == "Made-up single-point mill") {
                    return t.mill.singlePoint;
                }
            }
            return false;
        };
        check.expect(!form->isHidden() && form->currentIndex() == 1 && !finest->isHidden() &&
                         !coarsest->isHidden() && pitch->isHidden() &&
                         std::abs(finest->value() - 0.75) < 1e-9 &&
                         std::abs(coarsest->value() - 1.75) < 1e-9,
                     QStringLiteral("single point: the range %1 to %2, no pitch")
                         .arg(finest->value())
                         .arg(coarsest->value()));
        form->setCurrentIndex(0);
        settle();
        check.expect(!pitch->isHidden() && finest->isHidden() && coarsest->isHidden() && !single(),
                     QStringLiteral("multi-form: one pitch"));
        form->setCurrentIndex(1);
        settle();
        check.expect(single() && !finest->isHidden(), QStringLiteral("single point again"));
        dialog.grab().save(dir.filePath(QStringLiteral("single_point_thread_mill.png")));
    }

    // The window's save keeps all of it.
    const std::filesystem::path file =
        std::filesystem::path(dir.filePath(QStringLiteral("shop.ocamtools")).toStdU16String());
    std::filesystem::remove(file);
    try {
        const tooling::ToolLibrary saved =
            document::commands::saveLibraryChange(file, dialog.library());
        const tooling::ToolLibrary loaded = tooling::loadToolLibrary(file);
        check.expect(loaded == saved && loaded.folders == dialog.library().folders &&
                         loaded.tools.size() == dialog.library().tools.size(),
                     QStringLiteral("saved and read back with its folders"));
    } catch (const Error& e) {
        check.expect(false, QStringLiteral("saving: %1").arg(QString::fromUtf8(e.what())));
    }
    dialog.hide();
    std::printf("tool folders check: %s\n", check.failed() == 0 ? "all ok" : "FAILED");
    std::fflush(stdout);
    return check.failed();
}

} // namespace ocam::gui
