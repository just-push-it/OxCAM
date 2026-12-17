// SPDX-FileCopyrightText: OxCAM contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#include "SetupSheetCheck.hpp"

#include "MainWindow.hpp"
#include "SetupSheetExport.hpp"
#include "SetupSheetsDialog.hpp"
#include "probes/Probes.hpp"

#include <ocam/post/SheetGenerator.hpp>

#include <QApplication>
#include <QDir>
#include <QFile>
#include <cstdio>
#include <string>
#include <vector>

namespace ocam::gui {

int checkSetupSheet(MainWindow& window, const QString& dir) {
    int failed = 0;
    auto expect = [&failed](bool ok, const char* what) {
        std::printf("%s: %s\n", what, ok ? "ok" : "FAILED");
        std::fflush(stdout);
        failed += ok ? 0 : 1;
    };
    test::MainWindowProbe probe(window);
    probe.modify("Edit part", [](document::Project& p) { p.part = "SHEET-308"; });
    const document::Document& doc = *probe.document();
    const post::SheetGenerator& generator =
        post::builtinSheetGenerator(post::kDefaultSheetGenerator);
    QDir().mkpath(dir);

    const QString pdfPath = QDir(dir).filePath(QStringLiteral("setup-sheet.pdf"));
    std::vector<std::string> warnings;
    expect(writeSetupSheet(&window, doc, generator, pdfPath, false, warnings), "PDF written");
    QFile pdf(pdfPath);
    const QByteArray pdfBytes = pdf.open(QIODevice::ReadOnly) ? pdf.readAll() : QByteArray();
    expect(pdfBytes.startsWith("%PDF-"), "the PDF is a PDF");
    // Two pictures of each setup make it far larger than its text alone.
    expect(pdfBytes.size() > 50000, "the PDF has its pictures");

    const QString htmlPath = QDir(dir).filePath(QStringLiteral("setup-sheet.html"));
    expect(writeSetupSheet(&window, doc, generator, htmlPath, true, warnings), "HTML written");
    QFile html(htmlPath);
    const QString text =
        html.open(QIODevice::ReadOnly) ? QString::fromUtf8(html.readAll()) : QString();
    expect(text.contains(QString::fromStdString(doc.project().name).toHtmlEscaped()),
           "the HTML has the project's name");
    expect(text.contains(QStringLiteral("SHEET-308")), "the HTML has the project's part");
    expect(text.contains(QStringLiteral("data:image/png;base64,")) &&
               !text.contains(QString::fromLatin1(post::kPictureScheme.data(),
                                                  static_cast<int>(post::kPictureScheme.size()))),
           "the HTML has its pictures inside it");
    expect(warnings.empty(), "no warnings");
    for (const std::string& w : warnings) {
        std::printf("  warning: %s\n", w.c_str());
    }
    // Libraries > Setup Sheets, for pull requests' pictures.
    {
        SetupSheetsDialog dialog(&window);
        dialog.show();
        QApplication::processEvents();
        expect(dialog.grab().save(QDir(dir).filePath(QStringLiteral("setup-sheets-dialog.png"))),
               "Libraries > Setup Sheets saved");
        dialog.close();
    }
    std::printf("setup sheet check: %s\n", failed == 0 ? "all ok" : "FAILED");
    std::fflush(stdout);
    return failed == 0 ? 0 : 1;
}

} // namespace ocam::gui
