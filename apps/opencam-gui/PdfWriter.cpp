// SPDX-FileCopyrightText: OxCAM contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#include "PdfWriter.hpp"

#include <ocam/foundation/Error.hpp>

#include <QAbstractTextDocumentLayout>
#include <QBuffer>
#include <QByteArray>
#include <QLocale>
#include <QMarginsF>
#include <QPdfWriter>
#include <QRegularExpression>
#include <QSaveFile>
#include <QTextDocument>
#include <QVariant>
#include <algorithm>

namespace ocam::gui {
namespace {

/// The resolution the document is laid out at: CSS pixels, so an image `width="300"` is 300/96
/// of an inch on paper, as in a browser.
constexpr int kLayoutDpi = 96;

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

QString withDataUrls(const QString& html, const std::vector<HtmlImage>& images) {
    // Each src attribute of a tag, its value quoted or not.
    static const QRegularExpression src(
        QStringLiteral(R"((<[^>]*?\ssrc\s*=\s*)("[^"]*"|'[^']*'|[^\s>"']+))"),
        QRegularExpression::CaseInsensitiveOption);
    QString out;
    qsizetype done = 0;
    for (const QRegularExpressionMatch& m : src.globalMatch(html)) {
        QString value = m.captured(2);
        if (value.startsWith(QLatin1Char('"')) || value.startsWith(QLatin1Char('\''))) {
            value = value.mid(1, value.size() - 2);
        }
        // The URL as a browser reads it: its character references decoded.
        QTextDocument decoder;
        decoder.setHtml(QStringLiteral("<p>%1</p>").arg(value));
        const QString url = decoder.toPlainText();
        const auto image = std::ranges::find_if(
            images, [&](const HtmlImage& i) { return i.first.toString() == url; });
        if (image == images.end()) {
            continue;
        }
        QByteArray png;
        QBuffer buffer(&png);
        buffer.open(QIODevice::WriteOnly);
        image->second.save(&buffer, "PNG");
        out += html.mid(done, m.capturedEnd(1) - done);
        out += QStringLiteral("\"data:image/png;base64,") + QString::fromLatin1(png.toBase64()) +
               QLatin1Char('"');
        done = m.capturedEnd(2);
    }
    return out + html.mid(done);
}

} // namespace ocam::gui
