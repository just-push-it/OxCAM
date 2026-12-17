// SPDX-FileCopyrightText: OxCAM contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#include "PdfWriter.hpp"

#include <ocam/foundation/Error.hpp>

#include <QAbstractTextDocumentLayout>
#include <QBuffer>
#include <QByteArray>
#include <QFile>
#include <QLocale>
#include <QMarginsF>
#include <QPdfWriter>
#include <QTextDocument>
#include <algorithm>

namespace ocam::gui {
namespace {

/// The resolution the document is laid out at: CSS pixels, so an image `width="300"` is 300/96
/// of an inch on paper, as in a browser.
constexpr int kLayoutDpi = 96;

} // namespace

QPageSize PdfPage::defaultSize() {
    return QLocale::system().measurementSystem() == QLocale::ImperialUSSystem
               ? QPageSize(QPageSize::Letter)
               : QPageSize(QPageSize::A4);
}

void writeHtmlPdf(const QString& path, const QString& html, const std::vector<HtmlImage>& images,
                  const PdfPage& page) {
    QFile probe(path);
    if (!probe.open(QIODevice::WriteOnly)) {
        throw Error(
            ErrorCode::Io,
            QStringLiteral("cannot write %1: %2").arg(path, probe.errorString()).toStdString());
    }
    probe.close();

    QPdfWriter writer(path);
    writer.setCreator(QStringLiteral("OxCAM"));
    writer.setResolution(kLayoutDpi);
    writer.setPageLayout(
        QPageLayout(page.size, page.orientation,
                    QMarginsF(page.marginMm, page.marginMm, page.marginMm, page.marginMm),
                    QPageLayout::Millimeter));

    QTextDocument doc;
    doc.documentLayout()->setPaintDevice(&writer);
    doc.setDocumentMargin(0.0);
    for (const auto& [url, image] : images) {
        doc.addResource(QTextDocument::ImageResource, url, image);
    }
    doc.setHtml(html);
    doc.setPageSize(writer.pageLayout().paintRectPixels(kLayoutDpi).size());
    doc.print(&writer);
}

QString withDataUrls(QString html, const std::vector<HtmlImage>& images) {
    std::vector<const HtmlImage*> order;
    for (const HtmlImage& image : images) {
        order.push_back(&image);
    }
    std::ranges::sort(order, [](const HtmlImage* a, const HtmlImage* b) {
        return a->first.toString().size() > b->first.toString().size();
    });
    for (const HtmlImage* image : order) {
        QByteArray png;
        QBuffer buffer(&png);
        buffer.open(QIODevice::WriteOnly);
        image->second.save(&buffer, "PNG");
        html.replace(image->first.toString(), QStringLiteral("data:image/png;base64,") +
                                                  QString::fromLatin1(png.toBase64()));
    }
    return html;
}

} // namespace ocam::gui
