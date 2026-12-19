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
#include <QPdfWriter>
#include <QSaveFile>
#include <QTextDocument>
#include <QVariant>
#include <algorithm>
#include <iterator>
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

/// Where the comment that starts at `from` ("<!--") ends, as a browser reads it: after "-->" or
/// "--!>", or at once for "<!-->" and "<!--->"; the end of `html` when it is not closed.
qsizetype commentEnd(const QString& html, qsizetype from) {
    const QStringView rest = QStringView(html).sliced(from + 4);
    if (rest.startsWith(u'>')) {
        return from + 5;
    }
    if (rest.startsWith(u"->")) {
        return from + 6;
    }
    const qsizetype dashes = html.indexOf(u"-->", from + 4);
    const qsizetype bang = html.indexOf(u"--!>", from + 4);
    if (dashes < 0 && bang < 0) {
        return html.size();
    }
    if (bang < 0 || (dashes >= 0 && dashes < bang)) {
        return dashes + 3;
    }
    return bang + 4;
}

/// An attribute of a tag: its name and the range of its value (inside the quotes when it has
/// them; empty without a value).
struct Attribute {
    QStringView name;
    qsizetype from = 0;
    qsizetype to = 0;
    bool quoted = false;
};

/// Calls `f(tag, from, end, attributes)` for each tag of `html` in order, `tag` in lower case and
/// [from, end) the tag with its '<' and '>', while `f` returns true. Doctypes and end tags are not
/// tags here; a quoted value is read to its closing quote, whatever it holds. Comments and the
/// text of script, style, textarea and title elements are skipped, unless `everywhere`: then a
/// tag in them is a tag too.
template <class F> void forEachTag(const QString& html, F&& f, bool everywhere = false) {
    const qsizetype n = html.size();
    const auto space = [&](qsizetype k) {
        return k < n && html[k].isSpace();
    };
    std::vector<Attribute> attributes;
    qsizetype i = 0;
    while ((i = html.indexOf(u'<', i)) >= 0) {
        if (!everywhere && QStringView(html).sliced(i).startsWith(u"<!--")) {
            i = commentEnd(html, i);
            continue;
        }
        qsizetype j = i + 1;
        if (j >= n || !html[j].isLetter()) {
            i = j;
            continue;
        }
        while (j < n && !space(j) && html[j] != u'>' && html[j] != u'/') {
            ++j;
        }
        const QString tag = html.sliced(i + 1, j - i - 1).toLower();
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
        const qsizetype end = j < n ? j + 1 : n;
        if (!f(QStringView(tag), i, end, std::as_const(attributes))) {
            return;
        }
        i = end;
        // Elements whose content is text up to their end tag: "</name" then a space, '/' or '>'.
        if (!everywhere &&
            (tag == u"script" || tag == u"style" || tag == u"textarea" || tag == u"title")) {
            const QString endTag = QStringLiteral("</") + tag;
            qsizetype close = i;
            while ((close = html.indexOf(endTag, close, Qt::CaseInsensitive)) >= 0) {
                const qsizetype after = close + endTag.size();
                if (after >= n || space(after) || html[after] == u'/' || html[after] == u'>') {
                    break;
                }
                close = after;
            }
            i = close < 0 ? n : close;
        }
    }
}

/// Where `html`'s prolog ends: its leading spaces, comments and doctype.
qsizetype prologEnd(const QString& html) {
    const qsizetype n = html.size();
    qsizetype i = 0;
    for (;;) {
        while (i < n && html[i].isSpace()) {
            ++i;
        }
        const QStringView rest = QStringView(html).sliced(i);
        if (rest.startsWith(u"<!--")) {
            const qsizetype close = commentEnd(html, i);
            if (close >= html.size()) {
                return i;
            }
            i = close;
        } else if (rest.startsWith(u"<!doctype", Qt::CaseInsensitive)) {
            qsizetype j = i + 9;
            QChar quote;
            while (j < n && (!quote.isNull() || html[j] != u'>')) {
                if (quote.isNull() && (html[j] == u'"' || html[j] == u'\'')) {
                    quote = html[j];
                } else if (html[j] == quote) {
                    quote = QChar();
                }
                ++j;
            }
            if (j >= n) {
                return i;
            }
            i = j + 1;
        } else {
            return i;
        }
    }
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

    GivenImagesDocument doc;
    doc.documentLayout()->setPaintDevice(&writer);
    doc.setDocumentMargin(0.0);
    for (const auto& [url, image] : images) {
        doc.addResource(QTextDocument::ImageResource, url, image);
    }
    doc.setHtml(html);
    doc.setPageSize(writer.pageLayout().paintRectPixels(kLayoutDpi).size());
    doc.print(&writer); // ends its painter: the PDF is complete in `file`
    if (!file.commit()) {
        fail();
    }
}

QString withContentPolicy(const QString& html) {
    const QString meta =
        QStringLiteral("<meta http-equiv=\"Content-Security-Policy\" content=\"%1\">")
            .arg(QString::fromLatin1(kSheetContentPolicy));
    // A refresh is a navigation the policy does not stop: its meta tags go, wherever they are
    // (in a comment or a script's text too), so no reading of the HTML can keep one.
    std::vector<std::pair<qsizetype, qsizetype>> refreshes;
    forEachTag(
        html,
        [&](QStringView tag, qsizetype from, qsizetype end,
            const std::vector<Attribute>& attributes) {
            if (tag == u"meta" && std::ranges::any_of(attributes, [&](const Attribute& a) {
                    return a.name.compare(u"http-equiv", Qt::CaseInsensitive) == 0 &&
                           decodeReferences(QStringView(html).sliced(a.from, a.to - a.from))
                                   .trimmed()
                                   .compare(u"refresh", Qt::CaseInsensitive) == 0;
                })) {
                refreshes.emplace_back(from, end);
            }
            return true;
        },
        true);
    QString out = html;
    for (auto it = refreshes.rbegin(); it != refreshes.rend(); ++it) {
        out.remove(it->first, it->second - it->first);
    }
    // First in the head when nothing but the prolog, spaces and <html> come before it.
    const qsizetype prolog = prologEnd(out);
    qsizetype at = prolog;
    qsizetype seen = prolog;
    forEachTag(
        out, [&](QStringView tag, qsizetype from, qsizetype end, const std::vector<Attribute>&) {
            if (from < prolog || !QStringView(out).sliced(seen, from - seen).trimmed().isEmpty()) {
                return false;
            }
            if (tag == u"head") {
                at = end;
                return false;
            }
            seen = end;
            return tag == u"html";
        });
    return out.insert(at, meta);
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
