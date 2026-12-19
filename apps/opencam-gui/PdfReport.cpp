// SPDX-FileCopyrightText: OxCAM contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#include "PdfReport.hpp"

#include <ocam/foundation/Error.hpp>
#include <ocam/foundation/Json.hpp>

#include <QAbstractTextDocumentLayout>
#include <QBuffer>
#include <QFont>
#include <QLocale>
#include <QMarginsF>
#include <QPageLayout>
#include <QPainter>
#include <QPdfWriter>
#include <QTextDocument>
#include <cmath>
#include <filesystem>
#include <string_view>

namespace ocam::gui {

namespace {

constexpr int kResolution = 300;      ///< Dots per inch of the PDF's layout.
constexpr double kMarginMm = 15.0;    ///< On every side.
constexpr double kFooterPoints = 8.0; ///< The footer's text.
constexpr double kBodyPoints = 9.0;   ///< The report's text, unless its HTML says otherwise.

} // namespace

QPageSize::PageSizeId localePageSize() {
    const QLocale::Territory t = QLocale().territory();
    return t == QLocale::UnitedStates || t == QLocale::Canada ? QPageSize::Letter : QPageSize::A4;
}

QString htmlEscaped(const QString& text) {
    return text.toHtmlEscaped();
}

bool writePdfReport(const QString& path, const QString& html, const PdfReportOptions& options,
                    QString* error) {
    const auto fail = [&] {
        if (error) {
            *error = QStringLiteral("cannot write a PDF to %1").arg(path);
        }
        return false;
    };
    // Drawn in memory, then written in one go: a page that cannot be drawn or a file that
    // cannot be written is an error, and no half-written file is left.
    QByteArray bytes;
    QBuffer buffer(&bytes);
    if (!buffer.open(QIODevice::WriteOnly)) {
        return fail();
    }
    QPdfWriter writer(&buffer);
    writer.setResolution(kResolution);
    writer.setTitle(options.title);
    writer.setCreator(QStringLiteral("OxCAM"));
    writer.setPageLayout(QPageLayout(
        QPageSize(options.pageSize.value_or(localePageSize())),
        options.landscape ? QPageLayout::Landscape : QPageLayout::Portrait,
        QMarginsF(kMarginMm, kMarginMm, kMarginMm, kMarginMm), QPageLayout::Millimeter));

    QPainter painter;
    if (!painter.begin(&writer)) {
        return fail();
    }
    const QRectF page = writer.pageLayout().paintRectPixels(kResolution);
    QFont footerFont = painter.font();
    footerFont.setPointSizeF(kFooterPoints);
    const double footerHeight = std::ceil(kFooterPoints / 72.0 * kResolution * 2.5);

    QTextDocument document;
    document.documentLayout()->setPaintDevice(&writer);
    QFont body = document.defaultFont();
    body.setPointSizeF(kBodyPoints);
    document.setDefaultFont(body);
    document.setDocumentMargin(0);
    document.setHtml(html);
    const QSizeF bodySize(page.width(), page.height() - footerHeight);
    document.setPageSize(bodySize);
    const int pages = std::max(1, document.pageCount());

    for (int i = 0; i < pages; ++i) {
        if (i > 0 && !writer.newPage()) {
            painter.end();
            return fail();
        }
        painter.save();
        const QRectF shown(0, i * bodySize.height(), bodySize.width(), bodySize.height());
        painter.translate(0, -shown.top());
        document.drawContents(&painter, shown);
        painter.restore();

        painter.save();
        painter.setFont(footerFont);
        const QRectF foot(0, page.height() - footerHeight * 0.6, page.width(), footerHeight * 0.6);
        if (!options.footer.isEmpty()) {
            painter.drawText(foot, Qt::AlignLeft | Qt::AlignBottom, options.footer);
        }
        painter.drawText(foot, Qt::AlignRight | Qt::AlignBottom,
                         QStringLiteral("%1 / %2").arg(i + 1).arg(pages));
        painter.restore();
    }
    if (!painter.end() || bytes.isEmpty()) {
        return fail();
    }
    try {
        writeFileAtomic(
            std::filesystem::path(path.toStdU16String()),
            std::string_view(bytes.constData(), static_cast<std::size_t>(bytes.size())));
    } catch (const Error& e) {
        if (error) {
            *error = QString::fromUtf8(e.what());
        }
        return false;
    }
    return true;
}

} // namespace ocam::gui
