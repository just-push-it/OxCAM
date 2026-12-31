// SPDX-FileCopyrightText: OxCAM contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#include "ImportReportDialog.hpp"

#include "FoldSection.hpp"

#include <QApplication>
#include <QClipboard>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QLabel>
#include <QPushButton>
#include <QStyle>
#include <QStyledItemDelegate>
#include <QTreeWidget>
#include <QVBoxLayout>
#include <algorithm>
#include <array>

namespace ocam::gui {
namespace {

using Kind = tooling::ImportNote::Kind;

constexpr int kNoteRole = Qt::UserRole; // the note's index in the summary's details
constexpr int kToolColumn = 0;
constexpr int kNoteColumn = 1;
constexpr int kFileColumn = 2;
constexpr int kRowPadding = 10; // above and below a note's text together [px]

// The groups in the order shown: what the user must act on first.
constexpr std::array<Kind, 4> kGroups{Kind::Needs, Kind::LeftOut, Kind::Check, Kind::Changed};

// Rows as tall as their wrapped text needs in the column's width.
class WrappedRows final : public QStyledItemDelegate {
public:
    explicit WrappedRows(QTreeWidget* tree) : QStyledItemDelegate(tree), tree_(tree) {}

    QSize sizeHint(const QStyleOptionViewItem& option, const QModelIndex& index) const override {
        QSize size = QStyledItemDelegate::sizeHint(option, index);
        if (index.column() != kNoteColumn || !index.parent().isValid()) {
            return size;
        }
        QStyleOptionViewItem item = option;
        initStyleOption(&item, index);
        const int margin = tree_->style()->pixelMetric(QStyle::PM_FocusFrameHMargin) + 1;
        const int width = std::max(40, tree_->header()->sectionSize(kNoteColumn) - 2 * margin);
        const QRect text =
            item.fontMetrics.boundingRect(QRect(0, 0, width, 100000), Qt::TextWordWrap, item.text);
        size.setHeight(std::max(size.height(), text.height() + kRowPadding));
        return size;
    }

private:
    QTreeWidget* tree_;
};

/// The note as shown: its preset first when it is about one, and a capital to start with.
QString shownText(const tooling::ImportNote& note) {
    QString text = QString::fromStdString(note.text);
    if (note.about == tooling::ImportNote::About::Preset) {
        return ImportReportDialog::tr("Preset '%1': %2")
            .arg(QString::fromStdString(note.preset), text);
    }
    if (!text.isEmpty()) {
        text[0] = text[0].toUpper();
    }
    return text;
}

} // namespace

ImportReportDialog::ImportReportDialog(ToolLibraryDialog::ImportSummary summary,
                                       const QString& library, ShowTool showTool, QWidget* parent)
    : QDialog(parent), summary_(std::move(summary)), showTool_(std::move(showTool)) {
    setWindowTitle(tr("Import report"));
    setObjectName(QStringLiteral("importReport"));
    setSizeGripEnabled(true);

    headline_ = tr("%1 and %2 imported")
                    .arg(tr("%n tool(s)", nullptr, summary_.tools),
                         tr("%n holder(s)", nullptr, summary_.holders));
    QStringList caption;
    caption << (library.isEmpty()
                    ? tr("From %n file(s).", nullptr, summary_.files)
                    : tr("From %n file(s) into %1.", nullptr, summary_.files).arg(library));
    if (summary_.present > 0) {
        caption << tr("%n tool(s) were in the library already: they stay as they are.", nullptr,
                      summary_.present);
    }
    caption_ = caption.join(QLatin1Char(' '));

    auto* layout = new QVBoxLayout(this);
    layout->setContentsMargins(16, 14, 16, 12);
    layout->setSpacing(6);
    auto* headline = new QLabel(headline_, this);
    headline->setObjectName(QStringLiteral("importReportHeadline"));
    QFont big = headline->font();
    big.setPointSizeF(big.pointSizeF() * 1.35);
    big.setBold(true);
    headline->setFont(big);
    layout->addWidget(headline);
    QLabel* caption2 = mutedCaption(caption_, this);
    caption2->setWordWrap(true);
    layout->addWidget(caption2);
    for (const QString& failed : summary_.failed) {
        auto* line = new QLabel(tr("Could not import %1").arg(failed), this);
        line->setWordWrap(true);
        line->setTextInteractionFlags(Qt::TextSelectableByMouse);
        line->setStyleSheet(QStringLiteral("color: #c0392b;"));
        layout->addWidget(line);
    }
    layout->addSpacing(6);

    notes_ = new QTreeWidget(this);
    notes_->setObjectName(QStringLiteral("importReportNotes"));
    notes_->setColumnCount(3);
    notes_->setHeaderLabels({tr("Tool"), tr("Note"), tr("File")});
    notes_->setRootIsDecorated(true);
    notes_->setIndentation(14);
    notes_->setWordWrap(true);
    notes_->setTextElideMode(Qt::ElideRight);
    notes_->setUniformRowHeights(false);
    notes_->setAlternatingRowColors(false);
    notes_->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    notes_->setItemDelegate(new WrappedRows(notes_));
    notes_->header()->setStretchLastSection(false);
    notes_->header()->setSectionResizeMode(kToolColumn, QHeaderView::Interactive);
    notes_->header()->setSectionResizeMode(kNoteColumn, QHeaderView::Stretch);
    notes_->header()->setSectionResizeMode(kFileColumn, QHeaderView::Interactive);
    notes_->setColumnWidth(kToolColumn, 270);
    notes_->setColumnWidth(kFileColumn, 170);

    const auto title = [](Kind kind, int count) {
        switch (kind) {
        case Kind::Needs:
            return tr("Need a value before they can be used (%1)").arg(count);
        case Kind::LeftOut:
            return tr("Left out of the library (%1)").arg(count);
        case Kind::Check:
            return tr("Usable, with values to check (%1)").arg(count);
        case Kind::Changed:
            break;
        }
        return tr("Imported differently from the file (%1)").arg(count);
    };
    for (const Kind kind : kGroups) {
        QTreeWidgetItem* group = nullptr;
        for (std::size_t i = 0; i < summary_.details.size(); ++i) {
            const tooling::ImportNote& note = summary_.details[i].note;
            if (note.kind != kind) {
                continue;
            }
            if (!group) {
                group = new QTreeWidgetItem(notes_);
                QFont bold = group->font(0);
                bold.setBold(true);
                group->setFont(0, bold);
                group->setFlags(Qt::ItemIsEnabled);
                if (kind == Kind::Needs) {
                    group->setIcon(0, style()->standardIcon(QStyle::SP_MessageBoxWarning));
                }
            }
            auto* row = new QTreeWidgetItem(group);
            const bool wholeFile = note.about == tooling::ImportNote::About::File;
            const QString name = QString::fromStdString(note.name);
            row->setText(kToolColumn, wholeFile        ? tr("(the whole file)")
                                      : name.isEmpty() ? tr("(unnamed)")
                                                       : name);
            row->setToolTip(kToolColumn, name);
            row->setText(kNoteColumn, shownText(note));
            row->setText(kFileColumn, summary_.details[i].file);
            row->setToolTip(kFileColumn, summary_.details[i].file);
            row->setData(0, kNoteRole, static_cast<int>(i));
            row->setTextAlignment(kToolColumn, Qt::AlignLeft | Qt::AlignVCenter);
            row->setTextAlignment(kNoteColumn, Qt::AlignLeft | Qt::AlignVCenter);
            row->setTextAlignment(kFileColumn, Qt::AlignLeft | Qt::AlignVCenter);
            if (wholeFile || name.isEmpty()) {
                row->setForeground(kToolColumn, palette().brush(QPalette::PlaceholderText));
            }
        }
        if (group) {
            group->setText(0, title(kind, group->childCount()));
            group->setFirstColumnSpanned(true);
            group->setExpanded(true);
        }
    }
    // A column's new width wraps the notes anew.
    connect(notes_->header(), &QHeaderView::sectionResized, notes_,
            [this] { notes_->doItemsLayout(); });

    const bool any = !summary_.details.empty();
    if (any) {
        layout->addWidget(notes_, 1);
    } else {
        notes_->hide();
        layout->addWidget(new Rule(this));
        QLabel* none = mutedCaption(summary_.tools + summary_.holders > 0
                                        ? tr("Everything was imported as the files state it.")
                                        : tr("Nothing was added to the library."),
                                    this);
        layout->addWidget(none);
        layout->addStretch(1);
    }

    auto* footer = new QHBoxLayout;
    hint_ = mutedCaption(QString(), this);
    hint_->setObjectName(QStringLiteral("importReportHint"));
    footer->addWidget(hint_, 1);
    showButton_ = new QPushButton(tr("Show Tool"), this);
    showButton_->setObjectName(QStringLiteral("importReportShowTool"));
    showButton_->setToolTip(tr("Shows the note's tool in the library. A double-click on the "
                               "note does the same."));
    auto* copy = new QPushButton(tr("Copy"), this);
    copy->setToolTip(tr("Copies the report as text."));
    auto* close = new QPushButton(tr("Close"), this);
    close->setDefault(true);
    showButton_->setAutoDefault(false);
    copy->setAutoDefault(false);
    showButton_->setVisible(any);
    copy->setVisible(any || !summary_.failed.isEmpty());
    footer->addWidget(showButton_);
    footer->addWidget(copy);
    footer->addWidget(close);
    layout->addSpacing(4);
    layout->addLayout(footer);

    connect(close, &QPushButton::clicked, this, &QDialog::close);
    connect(copy, &QPushButton::clicked, this, [this] {
        QApplication::clipboard()->setText(text());
        hint_->setText(tr("The report is on the clipboard."));
    });
    connect(showButton_, &QPushButton::clicked, this,
            [this] { showToolOf(notes_->currentItem()); });
    connect(notes_, &QTreeWidget::itemActivated, this,
            [this](QTreeWidgetItem* item) { showToolOf(item); });
    connect(notes_, &QTreeWidget::currentItemChanged, this, [this] { updateButtons(); });
    updateButtons();
    resize(any ? QSize(860, 560) : QSize(520, 190));
}

const ToolLibraryDialog::ImportSummary::Detail*
ImportReportDialog::noteOf(const QTreeWidgetItem* item) const {
    if (!item || !item->parent()) {
        return nullptr;
    }
    const int index = item->data(0, kNoteRole).toInt();
    return index >= 0 && index < static_cast<int>(summary_.details.size())
               ? &summary_.details[static_cast<std::size_t>(index)]
               : nullptr;
}

void ImportReportDialog::updateButtons() {
    const auto* detail = noteOf(notes_->currentItem());
    showButton_->setEnabled(detail && !detail->note.tool.isNil());
    if (!detail) {
        const bool tools = std::any_of(summary_.details.begin(), summary_.details.end(),
                                       [](const auto& d) { return !d.note.tool.isNil(); });
        hint_->setText(tools ? tr("Double-click a note to show its tool in the library.")
                             : QString());
    } else if (detail->note.tool.isNil()) {
        hint_->setText(detail->note.about == tooling::ImportNote::About::File
                           ? tr("This note is about the file's tools.")
                           : tr("This one is not in the library."));
    } else {
        hint_->setText(QString());
    }
}

void ImportReportDialog::showToolOf(const QTreeWidgetItem* item) {
    const auto* detail = noteOf(item);
    if (!detail || detail->note.tool.isNil() || !showTool_) {
        return;
    }
    if (!showTool_(detail->note.tool)) {
        hint_->setText(tr("The library shown no longer has this tool."));
    }
}

QString ImportReportDialog::text() const {
    QStringList lines{headline_, caption_};
    for (const QString& failed : summary_.failed) {
        lines << tr("Could not import %1").arg(failed);
    }
    for (int g = 0; g < notes_->topLevelItemCount(); ++g) {
        const QTreeWidgetItem* group = notes_->topLevelItem(g);
        lines << QString() << group->text(0);
        for (int r = 0; r < group->childCount(); ++r) {
            const QTreeWidgetItem* row = group->child(r);
            lines << QStringLiteral("  %1: %2 [%3]")
                         .arg(row->text(kToolColumn), row->text(kNoteColumn),
                              row->text(kFileColumn));
        }
    }
    return lines.join(QLatin1Char('\n'));
}

} // namespace ocam::gui
