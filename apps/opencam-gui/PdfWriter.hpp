// SPDX-FileCopyrightText: OxCAM contributors
// SPDX-License-Identifier: GPL-3.0-or-later
//
// HTML to PDF with Qt's text engine (QTextDocument and QPdfWriter, ADR-0012): the HTML subset
// QTextDocument supports, its images given as resources. Setup sheets write their PDF with it;
// it knows nothing of them, so other documents (inspection reports, #307) can too.

#pragma once

#include <QImage>
#include <QPageLayout>
#include <QPageSize>
#include <QSizeF>
#include <QString>
#include <QUrl>
#include <memory>
#include <utility>
#include <vector>

class QPaintDevice;
class QPainter;
class QTextDocument;

namespace ocam::gui {

struct PdfPage {
    QPageSize size = defaultSize();
    QPageLayout::Orientation orientation = QPageLayout::Portrait;
    double marginMm = 12.0;

    /// Letter where the system's locale measures in US units, else A4.
    static QPageSize defaultSize();
};

/// An image of the HTML, by the URL its <img src> gives.
using HtmlImage = std::pair<QUrl, QImage>;

/// Moves what a page break would part in the tables of `doc` (its page size set) to the next page:
/// a row that fits on a page, and a table's header rows with the first three rows under them.
void keepRowsWhole(QTextDocument& doc);

/// `html` laid out on pages of `size` for `device`. Each <header> element after the first starts a
/// page; each is drawn at the top of every page up to the next one; one that would take more than
/// half a page stays where it is in the text, and then none is repeated.
class HtmlPages {
public:
    HtmlPages(const QString& html, const std::vector<HtmlImage>& images, const QSizeF& size,
              QPaintDevice* device);
    ~HtmlPages();
    HtmlPages(const HtmlPages&) = delete;
    HtmlPages& operator=(const HtmlPages&) = delete;

    int count() const;
    void draw(QPainter& painter, int page) const;

private:
    struct Header {
        std::unique_ptr<QTextDocument> doc;
        int firstPage = 0;
    };
    std::unique_ptr<QTextDocument> body_;
    std::vector<Header> headers_;
    double headerHeight_ = 0.0;
};

/// Lays out `html` as HtmlPages on pages of `page` and writes them to `path`. Throws
/// ocam::Error(Io) when the file cannot be written.
void writeHtmlPdf(const QString& path, const QString& html, const std::vector<HtmlImage>& images,
                  const PdfPage& page);

/// `html` with each src attribute that names one of the images (its character references decoded,
/// as a browser reads it) replaced by a data: URL of its PNG, so the file stands alone. Text and
/// other attributes are left as they are. Throws ocam::Error when the result would pass 256 MB in
/// UTF-8.
QString withDataUrls(const QString& html, const std::vector<HtmlImage>& images);

/// The policy of a standalone sheet: its own pictures and styles, no scripts, no requests.
inline constexpr const char* kSheetContentPolicy =
    "default-src 'none'; img-src data:; style-src 'unsafe-inline'";
/// `html` as a standalone sheet: each of its meta tags turned into text ("&lt;meta"), and a UTF-8
/// charset tag and a Content-Security-Policy meta tag of kSheetContentPolicy right after its
/// doctype when it starts with one, else at its start. A browser makes them the first elements of
/// the head, before anything of the sheet.
QString withContentPolicy(const QString& html);

} // namespace ocam::gui
