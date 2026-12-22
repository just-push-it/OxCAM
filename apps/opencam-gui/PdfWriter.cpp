// SPDX-FileCopyrightText: OxCAM contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#include "PdfWriter.hpp"

#include <ocam/foundation/Error.hpp>

#include <fmt/format.h>

#include <QAbstractTextDocumentLayout>
#include <QBuffer>
#include <QByteArray>
#include <QLocale>
#include <QMarginsF>
#include <QPainter>
#include <QPalette>
#include <QPdfWriter>
#include <QSaveFile>
#include <QTextBlock>
#include <QTextBlockFormat>
#include <QTextCursor>
#include <QTextDocument>
#include <QTextFrame>
#include <QTextLayout>
#include <QTextTable>
#include <QVariant>
#include <algorithm>
#include <cmath>
#include <iterator>
#include <limits>
#include <optional>
#include <utility>
#include <vector>

namespace ocam::gui {
namespace {

/// The resolution the document is laid out at: CSS pixels, so an image `width="300"` is 300/96
/// of an inch on paper, as in a browser.
constexpr int kLayoutDpi = 96;
/// The bytes of a sheet with its pictures inside it (UTF-8), at most.
constexpr qsizetype kMaxHtmlSize = qsizetype{256} << 20;

/// A document that draws only the images it is given: an <img> of a file, a resource or the web
/// draws nothing, so the HTML (a generator's, which may read no files) cannot put one in the PDF.
/// Qt asks for a resource it was not given here; an image it gets no image for it loads from the
/// file of that name itself, so it gets a blank one.
class GivenImagesDocument : public QTextDocument {
protected:
    QVariant loadResource(int type, const QUrl& /*name*/) override {
        if (type != QTextDocument::ImageResource) {
            return {};
        }
        QImage blank(1, 1, QImage::Format_ARGB32);
        blank.fill(Qt::transparent);
        return blank;
    }
};

/// `text` with its character references decoded, as a browser reads an attribute's value: numeric
/// ones (`&#58;`, `&#x3A;`) and the named ones a URL may spell its characters with.
QString decodeReferences(QStringView text) {
    static const std::pair<const char16_t*, char16_t> kNamed[] = {
        {u"amp", u'&'},    {u"lt", u'<'},          {u"gt", u'>'},        {u"quot", u'"'},
        {u"apos", u'\''},  {u"colon", u':'},       {u"sol", u'/'},       {u"period", u'.'},
        {u"equals", u'='}, {u"quest", u'?'},       {u"num", u'#'},       {u"percnt", u'%'},
        {u"lpar", u'('},   {u"rpar", u')'},        {u"comma", u','},     {u"semi", u';'},
        {u"lowbar", u'_'}, {u"hyphen", u'\u2010'}, {u"dash", u'\u2010'}, {u"plus", u'+'}};
    QString out;
    qsizetype i = 0;
    while (i < text.size()) {
        if (text[i] != u'&') {
            out += text[i++];
            continue;
        }
        qsizetype j = i + 1;
        if (j < text.size() && text[j] == u'#') {
            ++j;
            const bool hex = j < text.size() && (text[j] == u'x' || text[j] == u'X');
            j += hex ? 1 : 0;
            const qsizetype digits = j;
            const auto digit = [hex](char16_t c) {
                return (c >= u'0' && c <= u'9') ||
                       (hex && ((c >= u'a' && c <= u'f') || (c >= u'A' && c <= u'F')));
            };
            while (j < text.size() && digit(text[j].unicode())) {
                ++j;
            }
            bool ok = false;
            const uint code = text.sliced(digits, j - digits).toUInt(&ok, hex ? 16 : 10);
            if (ok && code > 0 && code <= 0x10FFFF) {
                const char32_t character = code;
                out += QString::fromUcs4(&character, 1);
                i = j < text.size() && text[j] == u';' ? j + 1 : j;
                continue;
            }
        } else {
            while (j < text.size() && text[j].isLetterOrNumber()) {
                ++j;
            }
            const QStringView name = text.sliced(i + 1, j - i - 1);
            const auto named = std::ranges::find_if(
                kNamed, [&](const auto& n) { return name == QStringView(n.first); });
            if (named != std::end(kNamed) && j < text.size() && text[j] == u';') {
                out += QChar(named->second);
                i = j + 1;
                continue;
            }
        }
        out += text[i++];
    }
    return out;
}

/// Whether `c` is HTML's ASCII whitespace (not every space Qt knows: a browser takes U+00A0 as
/// text).
bool htmlSpace(QChar c) {
    return c == u' ' || c == u'\t' || c == u'\n' || c == u'\f' || c == u'\r';
}

/// Where the comment that starts at `from` ("<!--") ends, as a browser reads it: after the first
/// "-->" or "--!>", or at once for "<!-->" and "<!--->"; the end of `html` when it is not closed.
qsizetype commentEnd(const QString& html, qsizetype from) {
    const qsizetype n = html.size();
    qsizetype k = from + 4;
    if (k < n && html[k] == u'>') {
        return k + 1;
    }
    if (k + 1 < n && html[k] == u'-' && html[k + 1] == u'>') {
        return k + 2;
    }
    while ((k = html.indexOf(u"--", k)) >= 0) {
        if (k + 2 < n && html[k + 2] == u'>') {
            return k + 3;
        }
        if (k + 3 < n && html[k + 2] == u'!' && html[k + 3] == u'>') {
            return k + 4;
        }
        ++k;
    }
    return n;
}

/// An attribute of a tag: its name and the range of its value (inside the quotes when it has
/// them; empty without a value).
struct Attribute {
    QStringView name;
    qsizetype from = 0;
    qsizetype to = 0;
    bool quoted = false;
};

/// Reads the attributes of the tag whose name ends at `j` into `attributes`; returns where the tag
/// ends (after its '>', or the end of `html`). A quoted value is read to its closing quote,
/// whatever it holds.
qsizetype readAttributes(const QString& html, qsizetype j, std::vector<Attribute>& attributes) {
    const qsizetype n = html.size();
    const auto space = [&](qsizetype k) {
        return k < n && htmlSpace(html[k]);
    };
    attributes.clear();
    while (j < n && html[j] != u'>') {
        if (space(j) || html[j] == u'/') {
            ++j;
            continue;
        }
        const qsizetype nameFrom = j;
        while (j < n && !space(j) && html[j] != u'>' && html[j] != u'/' && html[j] != u'=') {
            ++j;
        }
        const QStringView name = QStringView(html).sliced(nameFrom, j - nameFrom);
        while (space(j)) {
            ++j;
        }
        if (j >= n || html[j] != u'=') {
            attributes.push_back({name, j, j, false});
            continue;
        }
        ++j;
        while (space(j)) {
            ++j;
        }
        if (j < n && (html[j] == u'"' || html[j] == u'\'')) {
            const qsizetype close = html.indexOf(html[j], j + 1);
            attributes.push_back({name, j + 1, close < 0 ? n : close, true});
            j = close < 0 ? n : close + 1;
        } else {
            const qsizetype from = j;
            while (j < n && !space(j) && html[j] != u'>') {
                ++j;
            }
            attributes.push_back({name, from, j, false});
        }
    }
    return j < n ? j + 1 : n;
}

/// Calls `f(tag, from, end, attributes)` for each tag of `html` in order, `tag` in lower case and
/// [from, end) the tag with its '<' and '>', while `f` returns true. Comments, doctypes and end
/// tags are not tags here, and the text of script, style, textarea and title elements is skipped.
template <class F> void forEachTag(const QString& html, F&& f) {
    const qsizetype n = html.size();
    std::vector<Attribute> attributes;
    qsizetype i = 0;
    while ((i = html.indexOf(u'<', i)) >= 0) {
        if (QStringView(html).sliced(i).startsWith(u"<!--")) {
            i = commentEnd(html, i);
            continue;
        }
        qsizetype j = i + 1;
        if (j >= n || !html[j].isLetter()) {
            i = j;
            continue;
        }
        while (j < n && !htmlSpace(html[j]) && html[j] != u'>' && html[j] != u'/') {
            ++j;
        }
        const QString tag = html.sliced(i + 1, j - i - 1).toLower();
        const qsizetype end = readAttributes(html, j, attributes);
        if (!f(QStringView(tag), i, end, std::as_const(attributes))) {
            return;
        }
        i = end;
        // Elements whose content is text up to their end tag: "</name" then a space, '/' or '>'.
        if (tag == u"script" || tag == u"style" || tag == u"textarea" || tag == u"title") {
            const QString endTag = QStringLiteral("</") + tag;
            qsizetype close = i;
            while ((close = html.indexOf(endTag, close, Qt::CaseInsensitive)) >= 0) {
                const qsizetype after = close + endTag.size();
                if (after >= n || htmlSpace(html[after]) || html[after] == u'/' ||
                    html[after] == u'>') {
                    break;
                }
                close = after;
            }
            i = close < 0 ? n : close;
        }
    }
}

/// The top and bottom of a table row's text, in the document's coordinates, and the height of the
/// lowest of its cells' first lines.
struct RowExtent {
    double top = 0.0;
    double bottom = 0.0;
    double firstLine = 0.0;
};

RowExtent rowExtent(const QTextTable& table, int row) {
    const QAbstractTextDocumentLayout* layout = table.document()->documentLayout();
    RowExtent extent{std::numeric_limits<double>::max(), std::numeric_limits<double>::lowest(),
                     std::numeric_limits<double>::max()};
    for (int column = 0; column < table.columns(); ++column) {
        const QTextTableCell cell = table.cellAt(row, column);
        if (cell.row() != row || cell.rowSpan() != 1) {
            continue; // of more than one row: not kept together
        }
        const QTextBlock first = cell.firstCursorPosition().block();
        if (first.layout()->lineCount() > 0) {
            extent.firstLine = std::min(extent.firstLine, first.layout()->lineAt(0).height());
        }
        const int last = cell.lastCursorPosition().block().blockNumber();
        for (QTextBlock b = first; b.isValid() && b.blockNumber() <= last; b = b.next()) {
            const QRectF box = layout->blockBoundingRect(b);
            extent.top = std::min(extent.top, box.top());
            extent.bottom = std::max(extent.bottom, box.bottom());
        }
    }
    return extent;
}

/// The rows that stay with a table's header rows.
constexpr int kRowsUnderHeader = 3;

void keepRowsWhole(QTextTable& table) {
    // Laid out again from the start after each change: Qt's own update of what follows a changed
    // table loses the height of the paragraphs there.
    const auto layOutAgain = [&table] {
        QTextDocument* doc = table.document();
        doc->markContentsDirty(0, doc->characterCount());
    };
    const double page = table.document()->pageSize().height();
    const auto pageOf = [page](double y) {
        return static_cast<int>(std::floor(y / page));
    };
    const int headers = std::min(table.format().headerRowCount(), table.rows());
    // Of the header rows with a cell of their own: there may be none.
    const auto headerExtent = [&]() -> std::optional<RowExtent> {
        std::optional<RowExtent> all;
        for (int row = 0; row < headers; ++row) {
            const RowExtent extent = rowExtent(table, row);
            if (extent.bottom <= extent.top) {
                continue;
            }
            if (!all) {
                all = extent;
            }
            all->bottom = std::max(all->bottom, extent.bottom);
        }
        return all;
    };
    const std::optional<RowExtent> header = headerExtent();
    const double headerHeight = header ? header->bottom - header->top : 0.0;
    const QTextTableFormat whole = table.format();
    const int first = header ? pageOf(header->top) : 0;
    const double edge = whole.border() + whole.cellSpacing() + whole.cellPadding();
    if (first > 0 && !whole.pageBreakPolicy().testFlag(QTextFormat::PageBreak_AlwaysBefore) &&
        header->top - first * page < edge + 0.5) {
        // At the top of a page by itself: its edge may still be on the page before, and Qt then
        // draws the header twice.
        QTextTableFormat format = whole;
        format.setPageBreakPolicy(format.pageBreakPolicy() | QTextFormat::PageBreak_AlwaysBefore);
        table.setFormat(format);
        layOutAgain();
        if (pageOf(headerExtent()->top) != first) { // it was on this page as a whole
            table.setFormat(whole);
            layOutAgain();
        }
    }
    bool padded = false; // a row was moved down: the table stays where it is
    for (int row = 0; row < table.rows(); ++row) {
        const RowExtent extent = rowExtent(table, row);
        if (extent.bottom <= extent.top) {
            continue; // nothing of its own
        }
        const bool parted = pageOf(extent.top) != pageOf(extent.bottom - 1.0);
        if (header && row < headers + kRowsUnderHeader) {
            const bool alone = pageOf(headerExtent()->top) != pageOf(extent.bottom - 1.0);
            // The first row takes its header along wherever it goes, so it moves the table.
            const double limit = row <= headers ? 0.9 : 0.5;
            const QTextTableFormat before = table.format();
            if (alone && !padded &&
                !before.pageBreakPolicy().testFlag(QTextFormat::PageBreak_AlwaysBefore) &&
                headerHeight + extent.bottom - extent.top < limit * page) {
                QTextTableFormat format = before;
                format.setPageBreakPolicy(format.pageBreakPolicy() |
                                          QTextFormat::PageBreak_AlwaysBefore);
                table.setFormat(format);
                layOutAgain();
                if (pageOf(headerExtent()->top) == pageOf(rowExtent(table, row).bottom - 1.0)) {
                    continue;
                }
                table.setFormat(before); // the rows above leave it no room on a new page either
                layOutAgain();
            }
        }
        if (row < headers || !parted || extent.bottom - extent.top + headerHeight > 0.9 * page) {
            continue;
        }
        // Down until its first line no longer fits: the row then starts on the next page.
        const double room =
            std::max(page * (pageOf(extent.top) + 1) - extent.top - extent.firstLine + 1.0, 0.0);
        for (int column = 0; column < table.columns(); ++column) {
            QTextTableCell cell = table.cellAt(row, column);
            if (cell.row() != row || cell.column() != column) {
                continue;
            }
            QTextTableCellFormat format = cell.format().toTableCellFormat();
            const double padding = format.hasProperty(QTextFormat::TableCellTopPadding)
                                       ? format.topPadding()
                                       : table.format().cellPadding();
            format.setTopPadding(padding + room);
            cell.setFormat(format);
        }
        padded = true;
        layOutAgain();
    }
}

/// The <header> elements of a sheet, each a document of its own with the sheet's styles, and the
/// sheet without them: a paragraph of 1 px with a mark (headerMark) stands where each one was, on a
/// new page after the first.
struct PageHeaders {
    std::vector<QString> headers;
    QString body;
};

/// The name of the anchor that stands for header `i`.
QString headerMark(std::size_t i) {
    return QStringLiteral("oxcam-header-%1").arg(i);
}

/// Where the end tag of the <header> whose content starts at `from` is, comments skipped; -1 when
/// it has none.
qsizetype headerEnd(const QString& html, qsizetype from) {
    while ((from = html.indexOf(u"<", from)) >= 0) {
        const QStringView rest = QStringView(html).sliced(from);
        if (rest.startsWith(u"<!--")) {
            from = commentEnd(html, from);
            continue;
        }
        if (rest.size() > 8 && rest.startsWith(u"</header", Qt::CaseInsensitive) &&
            (htmlSpace(rest[8]) || rest[8] == u'/' || rest[8] == u'>')) {
            return from;
        }
        ++from;
    }
    return -1;
}

PageHeaders partHeaders(const QString& html) {
    PageHeaders parted;
    QString styles;
    qsizetype done = 0;
    forEachTag(html, [&](QStringView tag, qsizetype from, qsizetype end, const auto&) {
        if (tag == u"style") {
            const qsizetype close = html.indexOf(u"</style", end, Qt::CaseInsensitive);
            styles += QStringView(html).sliced(from, (close < 0 ? html.size() : close) - from);
            styles += QStringLiteral("</style>");
        } else if (tag == u"header" && from >= done) {
            const qsizetype close = headerEnd(html, end);
            const qsizetype after = close < 0 ? -1 : html.indexOf(u'>', close);
            if (after < 0) {
                return false; // not closed: part of the text
            }
            parted.body += QStringView(html).sliced(done, from - done);
            const std::size_t i = parted.headers.size();
            parted.body +=
                QStringLiteral("<p style=\"margin: 0;%1\"><a name=\"%2\">&nbsp;</a></p>")
                    .arg(i > 0 ? QStringLiteral(" page-break-before: always;") : QString(),
                         headerMark(i));
            parted.headers.push_back(html.sliced(end, close - end));
            done = after + 1;
        }
        return true;
    });
    parted.body += QStringView(html).sliced(done);
    for (QString& header : parted.headers) {
        header = QStringLiteral("<html><head>") + styles + QStringLiteral("</head><body>") +
                 header + QStringLiteral("</body></html>");
    }
    return parted;
}

/// The paragraph of the anchor `mark`.
QTextBlock blockOfMark(const QTextDocument& doc, const QString& mark) {
    for (QTextBlock b = doc.begin(); b.isValid(); b = b.next()) {
        for (auto it = b.begin(); !it.atEnd(); ++it) {
            if (it.fragment().charFormat().anchorNames().contains(mark)) {
                return b;
            }
        }
    }
    return {};
}

/// Where the policy goes: after `html`'s doctype when the text starts with one (after ASCII
/// whitespace), else at its start. A doctype ends at its first '>', as a browser ends it.
qsizetype policyAt(const QString& html) {
    qsizetype i = 0;
    while (i < html.size() && htmlSpace(html[i])) {
        ++i;
    }
    if (!QStringView(html).sliced(i).startsWith(u"<!doctype", Qt::CaseInsensitive)) {
        return 0;
    }
    const qsizetype close = html.indexOf(u'>', i);
    return close < 0 ? 0 : close + 1;
}

/// The bytes `text` takes in UTF-8.
qsizetype utf8Size(QStringView text) {
    qsizetype bytes = 0;
    for (qsizetype k = 0; k < text.size(); ++k) {
        const char16_t c = text[k].unicode();
        if (c < 0x80) {
            bytes += 1;
        } else if (c < 0x800) {
            bytes += 2;
        } else if (QChar::isHighSurrogate(c) && k + 1 < text.size() &&
                   QChar::isLowSurrogate(text[k + 1].unicode())) {
            bytes += 4;
            ++k;
        } else {
            bytes += 3;
        }
    }
    return bytes;
}

} // namespace

QPageSize PdfPage::defaultSize() {
    return QLocale::system().measurementSystem() == QLocale::ImperialUSSystem
               ? QPageSize(QPageSize::Letter)
               : QPageSize(QPageSize::A4);
}

void keepRowsWhole(QTextDocument& doc) {
    const auto frames = doc.rootFrame()->childFrames(); // in the document's order
    for (QTextFrame* frame : frames) {
        if (auto* table = qobject_cast<QTextTable*>(frame)) {
            keepRowsWhole(*table);
        }
    }
}

HtmlPages::HtmlPages(const QString& html, const std::vector<HtmlImage>& images, const QSizeF& size,
                     QPaintDevice* device) {
    const auto layOut = [&](const QString& text) {
        auto doc = std::make_unique<GivenImagesDocument>();
        doc->documentLayout()->setPaintDevice(device);
        doc->setDocumentMargin(0.0);
        for (const auto& [url, image] : images) {
            doc->addResource(QTextDocument::ImageResource, url, image);
        }
        doc->setHtml(text);
        return doc;
    };
    const PageHeaders parted = partHeaders(html);
    for (const QString& header : parted.headers) {
        std::unique_ptr<QTextDocument> doc = layOut(header);
        doc->setTextWidth(size.width());
        headerHeight_ = std::max(headerHeight_, std::ceil(doc->size().height()));
        headers_.push_back({std::move(doc), 0});
    }
    if (headerHeight_ > 0.5 * size.height()) {
        headers_.clear();
        headerHeight_ = 0.0;
    }
    body_ = layOut(headers_.empty() ? html : parted.body);
    for (std::size_t i = 0; i < headers_.size(); ++i) {
        QTextCursor mark(blockOfMark(*body_, headerMark(i)));
        QTextBlockFormat format = mark.blockFormat();
        format.setLineHeight(1.0, QTextBlockFormat::FixedHeight);
        mark.setBlockFormat(format);
    }
    body_->setPageSize(QSizeF(size.width(), size.height() - headerHeight_));
    keepRowsWhole(*body_);
    for (std::size_t i = 0; i < headers_.size(); ++i) {
        const QTextBlock block = blockOfMark(*body_, headerMark(i));
        const double top = body_->documentLayout()->blockBoundingRect(block).top();
        headers_[i].firstPage = static_cast<int>(top / body_->pageSize().height());
    }
}

HtmlPages::~HtmlPages() = default;

int HtmlPages::count() const {
    return body_->pageCount();
}

void HtmlPages::draw(QPainter& painter, int page) const {
    const auto drawPart = [&painter](const QTextDocument& doc, const QRectF& part, double top) {
        painter.save();
        painter.translate(0.0, top - part.top());
        painter.setClipRect(part);
        QAbstractTextDocumentLayout::PaintContext context;
        context.clip = part;
        context.palette.setColor(QPalette::Text, Qt::black); // whatever the application's theme
        doc.documentLayout()->draw(&painter, context);
        painter.restore();
    };
    const Header* header = nullptr;
    for (const Header& h : headers_) {
        if (h.firstPage <= page) {
            header = &h;
        }
    }
    const QSizeF size = body_->pageSize();
    if (header != nullptr) {
        drawPart(*header->doc, QRectF(0.0, 0.0, size.width(), headerHeight_), 0.0);
    }
    drawPart(*body_, QRectF(QPointF(0.0, page * size.height()), size), headerHeight_);
}

void writeHtmlPdf(const QString& path, const QString& html, const std::vector<HtmlImage>& images,
                  const PdfPage& page) {
    QSaveFile file(path);
    const auto fail = [&] {
        throw Error(
            ErrorCode::Io,
            QStringLiteral("cannot write %1: %2").arg(path, file.errorString()).toStdString());
    };
    if (!file.open(QIODevice::WriteOnly)) {
        fail();
    }

    QPdfWriter writer(&file);
    writer.setCreator(QStringLiteral("OxCAM"));
    writer.setResolution(kLayoutDpi);
    writer.setPageLayout(
        QPageLayout(page.size, page.orientation,
                    QMarginsF(page.marginMm, page.marginMm, page.marginMm, page.marginMm),
                    QPageLayout::Millimeter));

    const HtmlPages pages(html, images, writer.pageLayout().paintRectPixels(kLayoutDpi).size(),
                          &writer);
    {
        QPainter painter(&writer);
        for (int i = 0; i < pages.count(); ++i) {
            if (i > 0) {
                writer.newPage();
            }
            pages.draw(painter, i);
        }
    } // the painter ends: the PDF is complete in `file`
    if (!file.commit()) {
        fail();
    }
}

QString withContentPolicy(const QString& html) {
    // The file is written as UTF-8 without a byte order mark: it says so itself, since the
    // sheet's own charset tag becomes text with the rest.
    const QString meta =
        QStringLiteral("<meta charset=\"utf-8\"><meta http-equiv=\"Content-Security-Policy\" "
                       "content=\"%1\">")
            .arg(QString::fromLatin1(kSheetContentPolicy));
    // No meta tag of the sheet's may act (a refresh, a policy of its own): a browser starts a tag
    // only where '<' is followed by its name, so each "<meta" then whitespace, '/', '>' or the end
    // becomes "&lt;meta", which it shows as text. Nothing is parsed, so nothing can be read
    // differently; in an attribute's value "&lt;" still reads as '<'.
    const qsizetype n = html.size();
    QString neutral;
    neutral.reserve(n);
    qsizetype done = 0;
    for (qsizetype i = 0; (i = html.indexOf(u"<meta", i, Qt::CaseInsensitive)) >= 0; i += 5) {
        const qsizetype j = i + 5;
        if (j < n && !htmlSpace(html[j]) && html[j] != u'/' && html[j] != u'>') {
            continue;
        }
        neutral += QStringView(html).sliced(done, i - done);
        neutral += u"&lt;";
        done = i + 1;
    }
    neutral += QStringView(html).sliced(done);
    // Right after the doctype, a browser makes it the head's first element, whatever head the
    // sheet writes after it: nothing of the sheet comes before it.
    return neutral.insert(policyAt(neutral), meta);
}

QString withDataUrls(const QString& html, const std::vector<HtmlImage>& images) {
    std::vector<QString> data(images.size()); // each picture encoded once, when first used
    QString out;
    qsizetype bytes = 0; // of `out` in UTF-8, as it is written
    const auto append = [&](QStringView text) {
        bytes += utf8Size(text);
        if (bytes > kMaxHtmlSize) {
            throw Error(ErrorCode::InvalidArgument,
                        fmt::format("the sheet comes to more than {} MB with its pictures",
                                    kMaxHtmlSize >> 20));
        }
        out += text;
    };
    qsizetype done = 0;
    forEachTag(html, [&](QStringView, qsizetype, qsizetype,
                         const std::vector<Attribute>& attributes) {
        for (const Attribute& a : attributes) {
            if (a.name.compare(u"src", Qt::CaseInsensitive) != 0) {
                continue;
            }
            const QString url = decodeReferences(QStringView(html).sliced(a.from, a.to - a.from));
            const auto image = std::ranges::find_if(
                images, [&](const HtmlImage& i) { return i.first.toString() == url; });
            if (image == images.end()) {
                continue;
            }
            QString& url64 = data[static_cast<std::size_t>(image - images.begin())];
            if (url64.isEmpty()) {
                QByteArray png;
                QBuffer buffer(&png);
                buffer.open(QIODevice::WriteOnly);
                image->second.save(&buffer, "PNG");
                url64 =
                    QStringLiteral("data:image/png;base64,") + QString::fromLatin1(png.toBase64());
            }
            append(QStringView(html).sliced(done, a.from - done));
            if (!a.quoted) {
                append(u"\"");
            }
            append(url64);
            if (!a.quoted) {
                append(u"\"");
            }
            done = a.to;
        }
        return true;
    });
    append(QStringView(html).sliced(done));
    return out;
}

} // namespace ocam::gui
