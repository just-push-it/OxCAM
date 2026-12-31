// SPDX-FileCopyrightText: OxCAM contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#include "SetupSheetExport.hpp"

#include "MachinePartsImportDialog.hpp"
#include "PdfWriter.hpp"
#include "SetupSheetLibrary.hpp"

#include <ocam/document/SetupSheet.hpp>
#include <ocam/foundation/Error.hpp>
#include <ocam/view/Render.hpp>

#include <fmt/format.h>

#include <QComboBox>
#include <QCoreApplication>
#include <QDialog>
#include <QDialogButtonBox>
#include <QFileDialog>
#include <QFileInfo>
#include <QFormLayout>
#include <QMessageBox>
#include <QSaveFile>
#include <QSettings>
#include <QStringList>
#include <memory>

namespace ocam::gui {
namespace {

/// The generator to run: the only one, or the user's choice (the last one used first chosen).
/// Nullptr when the user cancels.
const SetupSheetLibrary::Entry* chooseGenerator(QWidget* parent,
                                                const std::vector<SetupSheetLibrary::Entry>& all) {
    if (all.size() == 1) {
        return &all.front();
    }
    QDialog dialog(parent);
    dialog.setWindowTitle(QCoreApplication::translate("SetupSheetExport", "Export Setup Sheet"));
    auto* form = new QFormLayout(&dialog);
    auto* combo = new QComboBox(&dialog);
    const std::string last = SetupSheetLibrary::lastUsed();
    for (std::size_t i = 0; i < all.size(); ++i) {
        combo->addItem(QString::fromStdString(all[i].generator.manifest().name),
                       static_cast<int>(i));
        if (all[i].generator.manifest().id == last) {
            combo->setCurrentIndex(static_cast<int>(i));
        }
    }
    form->addRow(QCoreApplication::translate("SetupSheetExport", "Generator"), combo);
    auto* buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, &dialog);
    QObject::connect(buttons, &QDialogButtonBox::accepted, &dialog, &QDialog::accept);
    QObject::connect(buttons, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);
    form->addRow(buttons);
    if (dialog.exec() != QDialog::Accepted) {
        return nullptr;
    }
    return &all[static_cast<std::size_t>(combo->currentData().toInt())];
}

PdfPage pageOf(const post::SheetManifest& m) {
    PdfPage page;
    if (m.pageSize == "a4") {
        page.size = QPageSize(QPageSize::A4);
    } else if (m.pageSize == "letter") {
        page.size = QPageSize(QPageSize::Letter);
    }
    page.orientation = m.landscape ? QPageLayout::Landscape : QPageLayout::Portrait;
    page.marginMm = m.margin;
    return page;
}

/// The pixels of a sheet's pictures in all: they are kept decoded until the file is written.
constexpr long long kPicturePixels = 64'000'000;

/// A copy of the project whose models no window draws meanwhile (as the agents' render does):
/// the data, the generator and the pictures are made on a worker.
std::shared_ptr<const document::Document> snapshotOf(const document::Document& doc) {
    return std::make_shared<const document::Document>(doc.drawingSnapshot());
}

bool writeSnapshot(QWidget* parent, const std::shared_ptr<const document::Document>& snapshot,
                   const post::SheetGenerator& generator, const QString& path, bool html,
                   std::vector<std::string>& warnings) {
    const QString title = QCoreApplication::translate("SetupSheetExport", "Export Setup Sheet");
    view::sendMessagesToStderr(); // before rendering on another thread (Render.hpp)
    post::SheetResult result;
    std::vector<HtmlImage> images;
    std::vector<std::string> drawn;
    const bool done =
        runWithProgress(parent, title, [&](CancelToken& cancel, ProgressSink& progress) {
            const Json data = document::setupSheetData(*snapshot, {}, cancel, progress);
            progress.report(0.0, generator.manifest().name);
            long long pixels = 0;
            result = generator.run(data, cancel, [&](const Json& request) {
                const view::RenderOptions options = view::renderOptionsFromJson(*snapshot, request);
                pixels += static_cast<long long>(options.width) * options.height;
                if (pixels > kPicturePixels) {
                    throw Error(ErrorCode::InvalidArgument,
                                fmt::format("the pictures come to more than {} megapixels",
                                            kPicturePixels / 1'000'000));
                }
            });
            for (std::size_t i = 0; i < result.pictures.size(); ++i) {
                progress.report(
                    static_cast<double>(i) / static_cast<double>(result.pictures.size()),
                    QCoreApplication::translate("SetupSheetExport", "Pictures").toStdString());
                view::RenderOptions options =
                    view::renderOptionsFromJson(*snapshot, result.pictures[i]);
                options.cancel = &cancel;
                const view::RenderResult picture = view::render(*snapshot, options);
                drawn.insert(drawn.end(), picture.warnings.begin(), picture.warnings.end());
                QImage image;
                image.loadFromData(picture.png.data(), static_cast<int>(picture.png.size()), "PNG");
                images.emplace_back(QUrl(QString::fromStdString(std::string(post::kPictureScheme) +
                                                                std::to_string(i))),
                                    std::move(image));
            }
        });
    if (!done) {
        return false;
    }
    warnings = result.warnings;
    warnings.insert(warnings.end(), drawn.begin(), drawn.end());
    try {
        const QString sheet = QString::fromStdString(result.html);
        if (html) {
            const QByteArray bytes = withDataUrls(withContentPolicy(sheet), images).toUtf8();
            QSaveFile file(path);
            if (!file.open(QIODevice::WriteOnly) || file.write(bytes) != bytes.size() ||
                !file.commit()) {
                throw Error(ErrorCode::Io, QStringLiteral("cannot write %1: %2")
                                               .arg(path, file.errorString())
                                               .toStdString());
            }
        } else {
            writeHtmlPdf(path, sheet, images, pageOf(generator.manifest()));
        }
    } catch (const std::exception& e) {
        QMessageBox::warning(parent, title, QString::fromUtf8(e.what()));
        return false;
    }
    return true;
}

} // namespace

bool writeSetupSheet(QWidget* parent, const document::Document& doc,
                     const post::SheetGenerator& generator, const QString& path, bool html,
                     std::vector<std::string>& warnings) {
    return writeSnapshot(parent, snapshotOf(doc), generator, path, html, warnings);
}

QString exportSetupSheet(QWidget* parent, const document::Document& current) {
    const QString title = QCoreApplication::translate("SetupSheetExport", "Export Setup Sheet");
    // The project as it is now: another can be opened while the dialogs below are up.
    const std::shared_ptr<const document::Document> snapshot = snapshotOf(current);
    const document::Document& doc = *snapshot;
    std::vector<std::string> problems;
    std::vector<SetupSheetLibrary::Entry> all;
    // On a worker, with Cancel: each of the user's scripts runs as it loads.
    if (!runWithProgress(parent, title, [&](CancelToken& cancel, ProgressSink&) {
            all = SetupSheetLibrary::load(&problems, &cancel);
        })) {
        return {};
    }
    if (all.empty()) {
        QStringList lines;
        for (const std::string& p : problems) {
            lines << QString::fromStdString(p);
        }
        QMessageBox::warning(parent, title, lines.join(QLatin1Char('\n')));
        return {};
    }
    const SetupSheetLibrary::Entry* chosen = chooseGenerator(parent, all);
    if (!chosen) {
        return {};
    }

    QSettings settings;
    const QString pdfFilter = QCoreApplication::translate("SetupSheetExport", "PDF (*.pdf)");
    const QString htmlFilter = QCoreApplication::translate("SetupSheetExport", "HTML (*.html)");
    QString filter = settings.value(QStringLiteral("setupSheetFormat")).toString() == "html"
                         ? htmlFilter
                         : pdfFilter;
    QString dir = settings.value(QStringLiteral("setupSheetFolder")).toString();
    if (doc.path()) {
        dir = QFileInfo(QString::fromStdU16String(doc.path()->u16string())).absolutePath();
    }
    const QString base = QString::fromStdString(
        doc.project().name.empty() ? std::string("setup-sheet") : doc.project().name);
    const bool html0 = filter == htmlFilter;
    QString path = QFileDialog::getSaveFileName(
        parent, title, dir + QLatin1Char('/') + base + (html0 ? ".html" : ".pdf"),
        pdfFilter + QStringLiteral(";;") + htmlFilter, &filter);
    if (path.isEmpty()) {
        return {};
    }
    const bool html = filter == htmlFilter ||
                      path.endsWith(QStringLiteral(".html"), Qt::CaseInsensitive) ||
                      path.endsWith(QStringLiteral(".htm"), Qt::CaseInsensitive);
    if (QFileInfo(path).suffix().isEmpty()) {
        path += html ? QStringLiteral(".html") : QStringLiteral(".pdf");
    }
    settings.setValue(QStringLiteral("setupSheetFormat"), html ? "html" : "pdf");
    settings.setValue(QStringLiteral("setupSheetFolder"), QFileInfo(path).absolutePath());
    SetupSheetLibrary::setLastUsed(chosen->generator.manifest().id);

    std::vector<std::string> warnings;
    if (!writeSnapshot(parent, snapshot, chosen->generator, path, html, warnings)) {
        return {};
    }
    if (!warnings.empty()) {
        QStringList lines;
        for (const std::string& w : warnings) {
            lines << QString::fromStdString(w);
        }
        QMessageBox::warning(parent, title, lines.join(QLatin1Char('\n')));
    }
    return path;
}

} // namespace ocam::gui
