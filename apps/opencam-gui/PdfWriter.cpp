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
    // A refresh is a navigation the policy does not stop: every meta tag that names one goes. Each
    // "<meta" of the text is read as a tag on its own, in a comment or a script's text too, so no
    // reading of what comes before it can keep one.
    std::vector<std::pair<qsizetype, qsizetype>> refreshes;
    std::vector<Attribute> attributes;
    const qsizetype n = html.size();
    for (qsizetype i = 0; (i = html.indexOf(u"<meta", i, Qt::CaseInsensitive)) >= 0; i += 5) {
        const qsizetype j = i + 5;
        if (j < n && !htmlSpace(html[j]) && html[j] != u'/' && html[j] != u'>') {
            continue;
        }
        const qsizetype end = readAttributes(html, j, attributes);
        if (std::ranges::any_of(attributes, [&](const Attribute& a) {
                return a.name.compare(u"http-equiv", Qt::CaseInsensitive) == 0 &&
                       decodeReferences(QStringView(html).sliced(a.from, a.to - a.from))
                               .trimmed()
                               .compare(u"refresh", Qt::CaseInsensitive) == 0;
            })) {
            if (!refreshes.empty() && i < refreshes.back().second) {
                refreshes.back().second = std::max(refreshes.back().second, end); // nested
            } else {
                refreshes.emplace_back(i, end);
            }
        }
    }
    // Each becomes a space, so the text on either side cannot join into a new tag.
    QString out = html;
    for (auto it = refreshes.rbegin(); it != refreshes.rend(); ++it) {
        out.replace(it->first, it->second - it->first, QLatin1Char(' '));
    }
    // Right after the doctype, a browser makes it the head's first element, whatever head the
    // sheet writes after it: nothing of the sheet comes before it.
    return out.insert(policyAt(out), meta);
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
