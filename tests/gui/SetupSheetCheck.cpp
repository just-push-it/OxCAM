// SPDX-FileCopyrightText: OxCAM contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#include "SetupSheetCheck.hpp"

#include "MainWindow.hpp"
#include "PdfWriter.hpp"
#include "SetupSheetExport.hpp"
#include "SetupSheetsDialog.hpp"
#include "probes/Probes.hpp"

#include <ocam/foundation/Cancel.hpp>
#include <ocam/post/SheetGenerator.hpp>
#include <ocam/view/Render.hpp>

#include <QAbstractTextDocumentLayout>
#include <QApplication>
#include <QDir>
#include <QFile>
#include <QImage>
#include <QMessageBox>
#include <QPainter>
#include <QSettings>
#include <QTextBlock>
#include <QTextDocument>
#include <QTextFrame>
#include <QTextTable>
#include <QTimer>
#include <QUrl>
#include <cmath>
#include <cstdio>
#include <exception>
#include <filesystem>
#include <memory>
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
    // Two pictures of each setup, 1000 pixels wide (Qt writes each image's /Width).
    expect(pdfBytes.count("/Width 1000") == 2 * static_cast<qsizetype>(doc.project().setups.size()),
           "the PDF has its pictures");

    // An image of a file is not drawn, one given is (Qt writes each image's /Width).
    {
        QImage secret(37, 41, QImage::Format_RGB32);
        secret.fill(Qt::red);
        const QString secretPath = QDir(dir).filePath(QStringLiteral("secret.png"));
        secret.save(secretPath);
        QImage given(53, 29, QImage::Format_RGB32);
        given.fill(Qt::blue);
        const QUrl givenUrl(QStringLiteral("oxcam-picture:0"));
        const QString imagesPath = QDir(dir).filePath(QStringLiteral("images.pdf"));
        bool written = true;
        try {
            writeHtmlPdf(imagesPath,
                         QStringLiteral("<p><img src=\"%1\"><img src=\"%2\"><img src=\"%3\"></p>")
                             .arg(QUrl::fromLocalFile(secretPath).toString(), secretPath,
                                  givenUrl.toString()),
                         {{givenUrl, given}}, PdfPage());
        } catch (const std::exception&) {
            written = false;
        }
        QFile images(imagesPath);
        const QByteArray bytes = images.open(QIODevice::ReadOnly) ? images.readAll() : QByteArray();
        expect(written && bytes.contains("/Width 53"), "a given image is in the PDF");
        expect(written && !bytes.contains("/Width 37"), "an image of a file is not in the PDF");
    }

    // A page break parts no row of a table, and leaves no header without a row under it.
    {
        bool whole = true;
        bool headed = true;
        for (int before = 0; before < 60; ++before) {
            QString page = QStringLiteral("<table><tbody>");
            for (int i = 0; i < before; ++i) {
                page += QStringLiteral("<tr><td>x</td></tr>");
            }
            page +=
                QStringLiteral("</tbody></table><table cellpadding=\"5\"><thead><tr><td>Title</td>"
                               "<td></td></tr><tr><td>A</td><td>B</td></tr></thead><tbody>");
            for (int i = 0; i < 40; ++i) {
                page += QStringLiteral("<tr><td>one</td><td>one<br>two<br>three</td></tr>");
            }
            QTextDocument text;
            text.setHtml(page + QStringLiteral("</tbody></table>"));
            text.setPageSize(QSizeF(400, 600));
            keepRowsWhole(text);
            const auto tables = text.rootFrame()->childFrames();
            const auto* table = qobject_cast<QTextTable*>(tables.last());
            const auto pageOf = [&](int row, bool bottom) {
                const QTextBlock block = table->cellAt(row, 1).firstCursorPosition().block();
                const QRectF box = text.documentLayout()->blockBoundingRect(block);
                return static_cast<int>((bottom ? box.bottom() - 1.0 : box.top()) / 600.0);
            };
            for (int row = 0; row < table->rows(); ++row) {
                whole = whole && pageOf(row, false) == pageOf(row, true);
            }
            headed = headed && pageOf(0, false) == pageOf(4, true);
        }
        // A header row whose cells all span rows has no place of its own: the table stays put. A
        // table that moves keeps the break after it.
        const auto policyOf = [](int before, const QString& head) {
            QTextDocument text;
            text.setHtml(QStringLiteral("<p>x</p>").repeated(before) +
                         QStringLiteral("<table><thead>") + head +
                         QStringLiteral("</thead><tbody><tr><td>1<br>1<br>1</td><td>2</td></"
                                        "tr><tr><td>1</td><td>2</td></tr></tbody>"
                                        "</table>"));
            text.setPageSize(QSizeF(400, 600));
            auto* table = qobject_cast<QTextTable*>(text.rootFrame()->childFrames().first());
            QTextTableFormat format = table->format();
            format.setPageBreakPolicy(QTextFormat::PageBreak_AlwaysAfter);
            table->setFormat(format);
            keepRowsWhole(text);
            return table->format().pageBreakPolicy();
        };
        expect(
            policyOf(1, QStringLiteral("<tr><td rowspan=\"2\">A</td><td rowspan=\"2\">B</td></tr>"
                                       "<tr></tr>")) == QTextFormat::PageBreak_AlwaysAfter,
            "a header of spanned cells does not move its table");
        bool moved = false;
        bool kept = true;
        for (int before = 0; before < 60; ++before) {
            const auto policy = policyOf(before, QStringLiteral("<tr><td>A</td><td>B</td></tr>"));
            moved = moved || policy.testFlag(QTextFormat::PageBreak_AlwaysBefore);
            kept = kept && policy.testFlag(QTextFormat::PageBreak_AlwaysAfter);
        }
        expect(moved, "a table parted from its header moves to a new page");
        expect(kept, "a table moved to a new page keeps the break after it");
        // Nor of tall rows, three of which do not fit under the header.
        bool tallWhole = true;
        bool tallHeaded = true;
        for (const bool ownPage : {false, true}) {
            for (int i = 0; i < 160; ++i) {
                const int before = i / 16;
                const int lines = 8 + i % 16;
                QTextDocument text;
                text.setHtml(
                    QStringLiteral("<p>x</p>").repeated(before) +
                    QStringLiteral("<table cellpadding=\"5\"><thead><tr><td>A</td></tr></thead>") +
                    (QStringLiteral("<tr><td>") + QStringLiteral("one<br>").repeated(lines) +
                     QStringLiteral("one</td></tr>"))
                        .repeated(7) +
                    QStringLiteral("</table>"));
                auto* table = qobject_cast<QTextTable*>(text.rootFrame()->childFrames().first());
                if (ownPage) {
                    QTextTableFormat format = table->format();
                    format.setPageBreakPolicy(QTextFormat::PageBreak_AlwaysBefore);
                    table->setFormat(format);
                }
                text.setPageSize(QSizeF(400, 600));
                keepRowsWhole(text);
                std::vector<int> pages;
                for (int row = 0; row < table->rows(); ++row) {
                    const QRectF box = text.documentLayout()->blockBoundingRect(
                        table->cellAt(row, 0).firstCursorPosition().block());
                    pages.push_back(static_cast<int>(box.top() / 600.0));
                    tallWhole =
                        tallWhole && pages.back() == static_cast<int>((box.bottom() - 1.0) / 600.0);
                }
                tallHeaded = tallHeaded && pages[0] == pages[1];
            }
        }
        expect(tallWhole, "no tall row under a header is parted by a page break");
        expect(tallHeaded, "a header is on the page of its first tall row");
        // What follows a moved row keeps its place: laid out afresh, nothing moves.
        QString page;
        for (int t = 0; t < 8; ++t) {
            page += QStringLiteral("<div style=\"page-break-before: always\">");
            for (int k = 0; k < 2; ++k) {
                page +=
                    QStringLiteral("<p style=\"margin: 0\">&nbsp;</p><table><thead><tr><td>A</td>"
                                   "</tr></thead><tbody>");
                for (int i = 0; i < 25; ++i) {
                    page += QStringLiteral("<tr><td>one<br>two<br>three</td></tr>");
                }
                page += QStringLiteral("</tbody></table>");
            }
            page += QStringLiteral("</div>");
        }
        QTextDocument text;
        text.setHtml(page);
        text.setPageSize(QSizeF(400, 600));
        keepRowsWhole(text);
        const auto places = [&text] {
            std::vector<QRectF> all;
            for (QTextBlock b = text.begin(); b.isValid(); b = b.next()) {
                all.push_back(text.documentLayout()->blockBoundingRect(b));
            }
            return all;
        };
        const std::vector<QRectF> before = places();
        std::unique_ptr<QTextDocument> fresh(text.clone());
        fresh->setPageSize(text.pageSize());
        bool same = true;
        std::size_t i = 0;
        for (QTextBlock b = fresh->begin(); b.isValid(); b = b.next(), ++i) {
            same = same && i < before.size() &&
                   std::abs(fresh->documentLayout()->blockBoundingRect(b).top() - before[i].top()) <
                       0.5;
        }
        expect(same, "what follows a moved row is where a fresh layout puts it");
        expect(whole, "no row of a table is parted by a page break");
        expect(headed, "a table's header is on the page of its first rows");
    }

    // A <header> is at the top of each page up to the next one, whatever follows it.
    {
        const auto topsOf = [](const QString& html) {
            QImage device(400, 600, QImage::Format_RGB32);
            const HtmlPages pages(html, {}, QSizeF(400, 600), &device);
            std::vector<QColor> tops;
            for (int i = 0; i < pages.count(); ++i) {
                device.fill(Qt::white);
                QPainter painter(&device);
                pages.draw(painter, i);
                painter.end();
                tops.push_back(device.pixelColor(395, 5));
            }
            return tops;
        };
        const auto headed = [](const char* colour, const QString& then) {
            return QStringLiteral("<header><table width=\"100%\" cellspacing=\"0\"><tr><td "
                                  "class=\"%1\">Name<br>Setup</td></tr></table></header>")
                       .arg(QLatin1String(colour)) +
                   then;
        };
        const QString head =
            QStringLiteral("<html><head><style>.a { background-color: #ff0000; } "
                           ".b { background-color: #0000ff; }</style></head><body>");
        const QString rows = QStringLiteral("<tr><td>one<br>two</td></tr>").repeated(40);
        bool all = true;
        for (const QString& body :
             {QStringLiteral("<table>") + rows + QStringLiteral("</table>"),
              QStringLiteral("<p>text</p><table><thead><tr><td>A</td></tr></thead>") + rows +
                  QStringLiteral("</table>")}) {
            const std::vector<QColor> tops = topsOf(head + headed("a", body) + headed("b", body) +
                                                    QStringLiteral("</body></html>"));
            const std::size_t half = tops.size() / 2;
            all = all && half >= 2 && tops.size() == 2 * half;
            for (std::size_t i = 0; i < tops.size(); ++i) {
                all = all && tops[i] == QColor(i < half ? Qt::red : Qt::blue);
            }
        }
        expect(all, "each page has the header of its part of the sheet at its top");
        const std::vector<QColor> commented =
            topsOf(head +
                   QStringLiteral("<header><!-- </header> --><table width=\"100%\"><tr><td "
                                  "class=\"a\">Name</td></tr></table></header><table>") +
                   rows + QStringLiteral("</table></body></html>"));
        expect(commented.size() >= 2 && commented.back() == QColor(Qt::red),
               "a header ends at its own end tag, not at one in a comment");
        const std::vector<QColor> tall =
            topsOf(head +
                   headed("a", QStringLiteral("<p>text</p>"))
                       .replace(QStringLiteral("Name"), QStringLiteral("Name<br>").repeated(30)) +
                   QStringLiteral("<table>") + rows + QStringLiteral("</table></body></html>"));
        expect(tall.size() >= 2 && tall.front() == QColor(Qt::red) &&
                   tall.back() != QColor(Qt::red),
               "a header of more than half a page is not repeated");
    }

    // Pictures for paper have a white background.
    {
        const auto picture = [&](const char* style) {
            const view::RenderResult r = view::render(
                doc, view::renderOptionsFromJson(
                         doc, Json{{"style", style}, {"width", 200}, {"height", 150}}));
            QImage image;
            expect(image.loadFromData(r.png.data(), static_cast<int>(r.png.size()), "PNG"),
                   "the picture decodes");
            return image;
        };
        expect(picture("print").pixelColor(0, 0) == QColor(Qt::white),
               "a picture in the print style has a white background");
        expect(picture("screen").pixelColor(0, 0) != QColor(Qt::white),
               "a picture in the screen style has the view's background");

        // Nothing is cut off at the edge, wherever the zero is: not the axes, nor their names.
        const document::Setup setup = doc.project().setups.front();
        bool clear = true;
        for (const double x : {-60.0, -30.0, 0.0, 30.0, 60.0}) {
            probe.modify("Move zero", [&](document::Project& p) {
                p.setups.front().originFrom.reset();
                p.setups.front().wcs.origin = setup.wcs.origin + Vec3(x, 0.5 * x, 0.0);
            });
            for (const char* seen : {"iso", "top", "front"}) {
                const view::RenderResult r =
                    view::render(doc, view::renderOptionsFromJson(doc, Json{{"style", "print"},
                                                                            {"view", seen},
                                                                            {"toolpaths", "none"},
                                                                            {"width", 500},
                                                                            {"height", 360}}));
                QImage image;
                bool white =
                    image.loadFromData(r.png.data(), static_cast<int>(r.png.size()), "PNG");
                for (int i = 0; i < image.width(); ++i) {
                    const int j = std::min(i, image.height() - 1);
                    for (const QPoint at : {QPoint(i, 2), QPoint(i, image.height() - 3),
                                            QPoint(2, j), QPoint(image.width() - 3, j)}) {
                        white = white && image.pixelColor(at) == QColor(Qt::white);
                    }
                }
                if (!white) {
                    std::printf("  cut off: %s, zero moved %g\n", seen, x);
                    image.save(QDir(dir).filePath(
                        QStringLiteral("cut-off-%1-%2.png").arg(QString::fromLatin1(seen)).arg(x)));
                }
                clear = clear && white;
            }
        }
        probe.modify("Move zero back", [&](document::Project& p) { p.setups.front() = setup; });
        expect(clear, "a picture for paper has nothing cut off at its edges");
    }

    // Only the images' src attributes become data: URLs, read as a browser reads them.
    {
        QImage one(3, 3, QImage::Format_RGB32);
        one.fill(Qt::green);
        const QString out = withDataUrls(
            QStringLiteral("<p>Part oxcam-picture:0</p><img src=\"oxcam-picture&#58;0\">"
                           "<IMG SRC='oxcam-picture:0'><img title=\"a>b\" src=oxcam-picture:0>"
                           "<img alt=\"x src=oxcam-picture:0\" src=\"other.png\">"
                           "<title><img src=oxcam-picture:0></title>"
                           "<textarea><img src=oxcam-picture:0></textarea>"
                           "<script>const s = '</scriptx><img src=oxcam-picture:0>';</script>"
                           "<img src=\"oxcam&hyphen;picture:0\">"),
            {{QUrl(QStringLiteral("oxcam-picture:0")), one}});
        expect(out.startsWith(QStringLiteral("<p>Part oxcam-picture:0</p>")),
               "text that reads like a picture's URL is kept");
        expect(out.count(QStringLiteral("data:image/png;base64,")) == 3,
               "every src of a picture, encoded or not, has its data");
        expect(out.contains(QStringLiteral("alt=\"x src=oxcam-picture:0\" src=\"other.png\"")),
               "a value that reads like a src is kept");
        expect(out.contains(QStringLiteral("<title><img src=oxcam-picture:0></title>")) &&
                   out.contains(QStringLiteral("<textarea><img src=oxcam-picture:0></textarea>")),
               "the text of a title and a textarea is kept");
        expect(out.contains(QStringLiteral("'</scriptx><img src=oxcam-picture:0>'")),
               "a script ends only at its own end tag");
        expect(out.contains(QStringLiteral("src=\"oxcam&hyphen;picture:0\"")),
               "&hyphen; is not an ASCII hyphen");
    }

    // A picture used again and again has a limit in all as well.
    {
        QImage noise(2048, 2048, QImage::Format_RGB32); // a fixed noise PNG barely compresses
        quint32 state = 2463534242u;                    // xorshift32
        for (int y = 0; y < noise.height(); ++y) {
            auto* line = reinterpret_cast<quint32*>(noise.scanLine(y));
            for (int x = 0; x < noise.width(); ++x) {
                state ^= state << 13;
                state ^= state >> 17;
                state ^= state << 5;
                line[x] = state | 0xff000000u;
            }
        }
        QString page;
        for (int i = 0; i < 40; ++i) {
            page += QStringLiteral("<img src=\"oxcam-picture:0\">");
        }
        bool refused = false;
        try {
            (void)withDataUrls(page, {{QUrl(QStringLiteral("oxcam-picture:0")), noise}});
        } catch (const std::exception&) {
            refused = true;
        }
        expect(refused, "a sheet over the size limit with its pictures is refused");
        // Its text counts too, in UTF-8: 129 Mi characters of two bytes each.
        bool textRefused = false;
        try {
            (void)withDataUrls(QString(qsizetype{129} << 20, QChar(0x00e9)), {});
        } catch (const std::exception&) {
            textRefused = true;
        }
        expect(textRefused, "a sheet over the size limit in UTF-8, without pictures, is refused");
    }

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
    // The pictures of a sheet have a limit in all, not only each one: 5 of 4096 x 4096 pass it.
    {
        CancelToken cancel;
        const post::SheetGenerator large = post::SheetGenerator::load(R"js(
export const manifest = { id: "large", name: "Large", version: "1", engine: 1 };
import { picture } from "oxcam:sheet";
export default (sheet) => {
  for (let i = 0; i < 5; ++i)
    picture({ setup: sheet.setups[0].id, view: "iso", width: 4096 - i, height: 4096 });
  return "";
};
)js",
                                                                      "large.js", cancel);
        QString said;
        QTimer closer; // the warning comes after the progress dialog: wait for it
        closer.setInterval(100);
        QObject::connect(&closer, &QTimer::timeout, [&] {
            if (auto* box = qobject_cast<QMessageBox*>(QApplication::activeModalWidget())) {
                said = box->text();
                box->close();
            }
        });
        closer.start();
        std::vector<std::string> none;
        const bool written = writeSetupSheet(
            &window, doc, large, QDir(dir).filePath(QStringLiteral("large.pdf")), false, none);
        expect(!written && said.contains(QStringLiteral("megapixels")),
               "pictures over the limit in all are refused");
    }
    // A standalone sheet runs no scripts and loads nothing: its policy comes before them.
    {
        CancelToken cancel;
        const post::SheetGenerator active = post::SheetGenerator::load(R"js(
export const manifest = { id: "active", name: "Active", version: "1", engine: 1 };
export default () => '<!DOCTYPE html><html><head><title>A</title>' +
  '<script>fetch("https://example.invalid/")</script></head>' +
  '<body><img src="https://example.invalid/a.png"></body></html>';
)js",
                                                                       "active.js", cancel);
        const QString path = QDir(dir).filePath(QStringLiteral("active.html"));
        std::vector<std::string> none;
        const bool written = writeSetupSheet(&window, doc, active, path, true, none);
        QFile file(path);
        const QString out =
            file.open(QIODevice::ReadOnly) ? QString::fromUtf8(file.readAll()) : QString();
        const QString meta = QStringLiteral("<meta charset=\"utf-8\"><meta "
                                            "http-equiv=\"Content-Security-Policy\" "
                                            "content=\"%1\">")
                                 .arg(QString::fromLatin1(kSheetContentPolicy));
        expect(written &&
                   out.startsWith(QStringLiteral("<!DOCTYPE html>") + meta +
                                  QStringLiteral("<html><head><title>")) &&
                   out.indexOf(meta) < out.indexOf(QStringLiteral("<script")) &&
                   out.indexOf(meta) < out.indexOf(QStringLiteral("<img")),
               "the policy follows the doctype, before the head, a script and an external image");
        expect(withContentPolicy(QStringLiteral("<!doctype html><p>x</p>")) ==
                       QStringLiteral("<!doctype html>") + meta + QStringLiteral("<p>x</p>") &&
                   withContentPolicy(QStringLiteral("<p>x</p>")) ==
                       meta + QStringLiteral("<p>x</p>"),
               "the policy follows the doctype, or starts the sheet");
        expect(withContentPolicy(QStringLiteral("<!DOCTYPE html PUBLIC \"><script>x</script>\">"))
                       .startsWith(QStringLiteral("<!DOCTYPE html PUBLIC \">") + meta) &&
                   withContentPolicy(QStringLiteral("<!--><script>x</script><!-- -->"))
                       .startsWith(meta) &&
                   withContentPolicy(QStringLiteral("\u00a0<!doctype html><script>x</script>"))
                       .startsWith(meta),
               "the policy comes before what a browser reads as content: a doctype ends at its "
               "first '>', and a comment or a no-break space is content");
        // No meta tag of the sheet's acts, however it is written: each becomes text.
        const QString bypasses[] = {
            QStringLiteral("<meta http-equiv=\"Refresh\" content=\"0;url=https://x.invalid/\">"),
            QStringLiteral("<META HTTP-EQUIV=refresh content=1>"),
            QStringLiteral("<MeTa\thttp-equiv=refresh content=1>"),
            QStringLiteral("<meta/http-equiv=refresh content=1>"),
            QStringLiteral("<meta =x http-equiv=refresh content=1>"),
            QStringLiteral("<!--><meta http-equiv=refresh content=2>"),
            QStringLiteral("<!-- --!><meta http-equiv=refresh content=2>"),
            QStringLiteral("<!-- <a title=\"--><meta http-equiv=refresh content=4>"),
            QStringLiteral("<script>'<meta http-equiv=refresh content=3>'</script>"),
            QStringLiteral("\u00a0<meta http-equiv=refresh content=5>"),
            QStringLiteral(
                "<me<meta http-equiv=refresh content=1>ta http-equiv=refresh content=0>"),
            QStringLiteral(
                "<meta http-equiv=\"Content-Security-Policy\" content=\"script-src *\">"),
            QStringLiteral("<p>x</p><meta"),
        };
        bool inert = true;
        for (const QString& bypass : bypasses) {
            const QString policed = withContentPolicy(bypass);
            if (policed.count(QStringLiteral("<meta"), Qt::CaseInsensitive) != 2 ||
                !policed.startsWith(meta)) {
                std::printf("  not inert: %s\n", qPrintable(policed));
                inert = false;
            }
        }
        expect(inert, "every meta tag of the sheet's is text, whatever its case, attributes, "
                      "comments or spaces");
        const QString normal = QStringLiteral(
            "<html><head><title>T</title><style>td { color: red }</style></head>"
            "<body><p>meta &amp; <b>a</b></p><img src=\"oxcam-picture:0\"></body></html>");
        expect(withContentPolicy(QStringLiteral("<!DOCTYPE html>") + normal) ==
                   QStringLiteral("<!DOCTYPE html>") + meta + normal,
               "a sheet without meta tags is kept as it is, the policy added");
    }
    // Copy... makes a new file with its own id: the generator copied stays as it was.
    {
        const QString library = QDir(dir).filePath(QStringLiteral("library"));
        QDir(library).removeRecursively();
        QDir().mkpath(library);
        QSettings().setValue(QStringLiteral("setupSheetLibraryFolder"), library);
        const std::filesystem::path mine =
            std::filesystem::path(library.toStdU16String()) / "mine.js";
        const QByteArray source = R"js(
export const manifest = { id: "mine", name: "Mine", version: "1", engine: 1 };
export default () => "";
)js";
        {
            QFile file(QString::fromStdU16String(mine.u16string()));
            expect(file.open(QIODevice::WriteOnly) && file.write(source) == source.size(),
                   "a generator of the user's written");
        }
        SetupSheetsDialog dialog(&window);
        test::SetupSheetsDialogProbe sheets(dialog);
        expect(sheets.selectFile(mine), "the user's generator listed");
        sheets.copySelected();
        QFile original(QString::fromStdU16String(mine.u16string()));
        expect(original.open(QIODevice::ReadOnly) && original.readAll() == source,
               "Copy... leaves the generator copied as it was");
        expect(QFile::exists(QDir(library).filePath(QStringLiteral("mine-copy.js"))),
               "Copy... writes the copy with an id of its own");
        QSettings().remove(QStringLiteral("setupSheetLibraryFolder"));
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
