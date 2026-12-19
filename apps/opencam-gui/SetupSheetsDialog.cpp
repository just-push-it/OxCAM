// SPDX-FileCopyrightText: OxCAM contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#include "SetupSheetsDialog.hpp"

#include "PostLibrary.hpp"

#include <ocam/foundation/Error.hpp>
#include <ocam/foundation/Json.hpp>

#include <QDesktopServices>
#include <QDialogButtonBox>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QInputDialog>
#include <QLineEdit>
#include <QMessageBox>
#include <QPushButton>
#include <QSplitter>
#include <QTextBrowser>
#include <QTreeWidget>
#include <QUrl>
#include <QVBoxLayout>

namespace ocam::gui {
namespace {

QString qs(const std::string& s) {
    return QString::fromStdString(s);
}

QString pathText(const std::filesystem::path& p) {
    return QString::fromStdU16String(p.u16string());
}

} // namespace

SetupSheetsDialog::SetupSheetsDialog(QWidget* parent) : QDialog(parent) {
    setObjectName(QStringLiteral("setupSheetsDialog"));
    setWindowTitle(tr("Setup Sheets"));
    resize(900, 560);
    auto* layout = new QVBoxLayout(this);

    auto* splitter = new QSplitter(Qt::Horizontal);
    list_ = new QTreeWidget;
    list_->setObjectName(QStringLiteral("setupSheetsList"));
    list_->setColumnCount(3);
    list_->setHeaderLabels({tr("Name"), tr("Id"), tr("Version")});
    list_->setRootIsDecorated(true);
    list_->setUniformRowHeights(true);
    list_->header()->setSectionResizeMode(QHeaderView::Interactive);
    list_->setColumnWidth(0, 240);
    list_->setColumnWidth(1, 150);
    splitter->addWidget(list_);
    details_ = new QTextBrowser;
    details_->setObjectName(QStringLiteral("setupSheetsDetails"));
    details_->setOpenLinks(false);
    splitter->addWidget(details_);
    splitter->setStretchFactor(0, 3);
    splitter->setStretchFactor(1, 2);
    layout->addWidget(splitter, 1);
    connect(list_, &QTreeWidget::currentItemChanged, this, &SetupSheetsDialog::showSelected);
    connect(list_, &QTreeWidget::itemDoubleClicked, this, &SetupSheetsDialog::editSelected);

    auto* bottom = new QHBoxLayout;
    auto button = [&](const QString& text, void (SetupSheetsDialog::*slot)()) {
        auto* b = new QPushButton(text);
        connect(b, &QPushButton::clicked, this, slot);
        bottom->addWidget(b);
        return b;
    };
    edit_ = button(tr("Open in External Editor"), &SetupSheetsDialog::editSelected);
    copy_ = button(tr("Copy..."), &SetupSheetsDialog::copySelected);
    delete_ = button(tr("Delete..."), &SetupSheetsDialog::deleteSelected);
    auto* folder = new QPushButton(tr("Open Folder"));
    connect(folder, &QPushButton::clicked, this, [] {
        QDesktopServices::openUrl(QUrl::fromLocalFile(pathText(SetupSheetLibrary::folder())));
    });
    bottom->addWidget(folder);
    bottom->addStretch();
    auto* close = new QDialogButtonBox(QDialogButtonBox::Close);
    connect(close, &QDialogButtonBox::rejected, this, &QDialog::reject);
    bottom->addWidget(close);
    layout->addLayout(bottom);

    reload();
}

void SetupSheetsDialog::reload(const std::filesystem::path& select) {
    rows_.clear();
    std::vector<std::string> problems;
    for (SetupSheetLibrary::Entry& e : SetupSheetLibrary::load(&problems)) {
        if (e.builtin) {
            rows_.push_back({std::move(e.generator), {}, {}, {}});
        }
    }
    if (rows_.empty()) {
        try {
            (void)post::builtinSheetGeneratorIds();
        } catch (const Error& e) {
            rows_.push_back({std::nullopt, {}, {}, e.what()}); // why there are none
        }
    }
    const std::size_t builtins = rows_.size();
    for (SetupSheetLibrary::File& f : SetupSheetLibrary::scan()) {
        rows_.push_back(
            {std::move(f.generator), std::move(f.file), std::move(f.source), std::move(f.error)});
    }

    list_->clear();
    QTreeWidgetItem* current = nullptr;
    auto group = [&](const QString& title, std::size_t from, std::size_t to) {
        auto* top = new QTreeWidgetItem(list_, {title});
        top->setFlags(Qt::ItemIsEnabled);
        top->setExpanded(true);
        for (std::size_t i = from; i < to; ++i) {
            const Row& row = rows_[i];
            QStringList columns;
            if (row.generator) {
                const post::SheetManifest& m = row.generator->manifest();
                columns = {qs(m.name), qs(m.id), qs(m.version)};
            } else if (!row.file.empty()) {
                columns = {pathText(row.file.filename())};
            } else {
                columns = {qs(row.error)};
            }
            auto* item = new QTreeWidgetItem(top, columns);
            item->setData(0, Qt::UserRole, static_cast<int>(i));
            if (!row.error.empty()) {
                item->setForeground(0, palette().color(QPalette::Disabled, QPalette::Text));
            }
            if (!current || (!select.empty() && row.file == select)) {
                current = item;
            }
        }
        top->setExpanded(true);
    };
    group(tr("Built in"), 0, builtins);
    group(tr("My setup sheets"), builtins, rows_.size());
    list_->setCurrentItem(current);
    showSelected();
}

const SetupSheetsDialog::Row* SetupSheetsDialog::selected() const {
    const QTreeWidgetItem* item = list_->currentItem();
    if (!item || !item->data(0, Qt::UserRole).isValid()) {
        return nullptr;
    }
    return &rows_[static_cast<std::size_t>(item->data(0, Qt::UserRole).toInt())];
}

void SetupSheetsDialog::showSelected() {
    const Row* row = selected();
    const bool mine = row && !row->file.empty();
    edit_->setEnabled(mine);
    delete_->setEnabled(mine);
    copy_->setEnabled(row && row->generator);
    if (!row) {
        details_->clear();
        return;
    }
    QString html;
    if (row->generator) {
        const post::SheetManifest& m = row->generator->manifest();
        html += QStringLiteral("<h3>%1</h3>").arg(qs(m.name).toHtmlEscaped());
        if (!m.description.empty()) {
            html += QStringLiteral("<p>%1</p>").arg(qs(m.description).toHtmlEscaped());
        }
    }
    if (mine) {
        html += QStringLiteral("<p>%1</p>").arg(pathText(row->file).toHtmlEscaped());
    }
    if (!row->error.empty()) {
        html += QStringLiteral("<p>%1</p>").arg(qs(row->error).toHtmlEscaped());
    }
    details_->setHtml(html);
}

void SetupSheetsDialog::copySelected() {
    const Row* row = selected();
    if (row && !row->file.empty()) {
        const std::filesystem::path edited = row->file; // reload() replaces the rows
        reload(edited); // as it is now: it may have been edited outside
        row = selected();
        if (!row || row->file != edited) {
            return; // it is gone: not another one in its place
        }
    }
    if (!row || !row->generator) {
        return;
    }
    const post::SheetManifest& m = row->generator->manifest();
    bool ok = false;
    const QString name = QInputDialog::getText(this, tr("Copy Setup Sheet"), tr("Name"),
                                               QLineEdit::Normal, qs(m.name) + tr(" copy"), &ok)
                             .trimmed();
    if (!ok || name.isEmpty()) {
        return;
    }
    try {
        const std::filesystem::path file = SetupSheetLibrary::writeCopy(
            row->generator->source(), SetupSheetLibrary::copyId(m.id), name.toStdString());
        reload(file);
    } catch (const std::exception& e) {
        QMessageBox::warning(this, tr("Copy Setup Sheet"), QString::fromUtf8(e.what()));
    }
}

void SetupSheetsDialog::deleteSelected() {
    const Row* row = selected();
    if (!row || row->file.empty()) {
        return;
    }
    const std::filesystem::path file = row->file;
    const std::string listed = row->source;
    const QString fileName = pathText(file.filename());
    // The file the user chose, not one put at its path since it was listed.
    const auto unchanged = [&] {
        try {
            if (readFileBytes(file) == listed) {
                return true;
            }
        } catch (const Error&) {
        }
        QMessageBox::warning(this, tr("Delete Setup Sheet"),
                             tr("%1 has changed since it was listed.").arg(fileName));
        reload(file);
        return false;
    };
    if (QMessageBox::question(
            this, tr("Delete Setup Sheet"), tr("Move %1 to the trash?").arg(fileName),
            QMessageBox::Yes | QMessageBox::Cancel, QMessageBox::Cancel) != QMessageBox::Yes) {
        return;
    }
    if (!unchanged()) {
        return;
    }
    QString why;
    if (!PostLibrary::moveToTrash(file, &why)) {
        if (QMessageBox::warning(this, tr("Delete Setup Sheet"),
                                 tr("%1 could not be moved to the trash (%2).\n\nDelete it "
                                    "permanently? This cannot be undone.")
                                     .arg(fileName, why),
                                 QMessageBox::Yes | QMessageBox::Cancel,
                                 QMessageBox::Cancel) == QMessageBox::Yes) {
            if (!unchanged()) {
                return;
            }
            std::error_code ec;
            if (!std::filesystem::remove(file, ec)) {
                QMessageBox::warning(this, tr("Delete Setup Sheet"), qs(ec.message()));
            }
        }
    }
    reload();
}

void SetupSheetsDialog::editSelected() {
    const Row* row = selected();
    if (!row || row->file.empty()) {
        return;
    }
    QString why;
    if (!PostLibrary::openInExternalEditor(row->file, &why)) {
        QMessageBox::warning(this, tr("Open in External Editor"), why);
    }
}

} // namespace ocam::gui
