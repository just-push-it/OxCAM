// SPDX-FileCopyrightText: OxCAM contributors
// SPDX-License-Identifier: GPL-3.0-or-later
//
// PDF reports (DL-0124): a page of HTML, in the rich-text subset QTextDocument lays out, printed to
// a PDF file with QPdfWriter. Shared by the inspection report and the setup sheets (#308); it
// needs nothing beyond Qt GUI.

#pragma once

#include <QPageSize>
#include <QString>
#include <optional>

namespace ocam::gui {

struct PdfReportOptions {
    QString title;  ///< The PDF's title (its metadata).
    QString footer; ///< Left of the page number at the foot of every page; may be empty.
    /// A4 or Letter by the locale (US and Canada: Letter) when unset.
    std::optional<QPageSize::PageSizeId> pageSize;
    bool landscape = false;
};

/// The page size of the user's locale: Letter in the US and Canada, A4 elsewhere.
QPageSize::PageSizeId localePageSize();

/// Escapes text for HTML (&, <, >, ").
QString htmlEscaped(const QString& text);

/// Writes `html` to the PDF file `path`, paginated, with the page number ("2 / 5") at the foot of
/// each page, `options.footer` left of it. False (and `error` set) when the file cannot be written.
bool writePdfReport(const QString& path, const QString& html, const PdfReportOptions& options,
                    QString* error = nullptr);

} // namespace ocam::gui
