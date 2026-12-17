// SPDX-FileCopyrightText: OxCAM contributors
// SPDX-License-Identifier: GPL-3.0-or-later
//
// What the files of the Properties panel (PropertyPanel*.cpp) share: the panel's spacing and the
// widgets and helpers of more than one page. Not part of the panel's interface (PropertyPanel.hpp).

#pragma once

#include "Appearance.hpp"
#include "FoldSection.hpp"
#include "PropertyPanel.hpp"
#include "Translations.hpp"

#include <ocam/document/Probing.hpp>
#include <ocam/foundation/Error.hpp>
#include <ocam/strategies/Common.hpp>
#include <ocam/strategies/Probing.hpp>

#include <QComboBox>
#include <QEvent>
#include <QFormLayout>
#include <QGridLayout>
#include <QHBoxLayout>
#include <QLabel>
#include <QPainter>
#include <QPainterPath>
#include <QStyleOptionComboBox>
#include <QVBoxLayout>
#include <algorithm>
#include <optional>
#include <string>
#include <utility>
#include <vector>

namespace ocam::gui {
namespace {

/// The panel's spacing, the same on every page and tab: between a label and its field and
/// between the fields and buttons of one row (the style's own layout spacing)...
constexpr int kFieldSpacing = 6;
/// ...and between rows, and above a row of buttons under a list.
constexpr int kRowSpacing = 6;

/// A row of fields or buttons side by side, `kFieldSpacing` apart.
inline QHBoxLayout* fieldRow(QWidget* parent = nullptr) {
    auto* row = new QHBoxLayout(parent);
    row->setSpacing(kFieldSpacing);
    if (parent) {
        row->setContentsMargins(0, 0, 0, 0);
    }
    return row;
}

/// Whether a combo box shows its current entry cut short (elided): the box is narrower than it.
inline bool comboElided(const QComboBox* combo) {
    QStyleOptionComboBox option;
    option.initFrom(combo);
    option.editable = combo->isEditable();
    option.currentText = combo->currentText();
    option.currentIcon = combo->itemIcon(combo->currentIndex());
    option.iconSize = combo->iconSize();
    const QRect field = combo->style()->subControlRect(QStyle::CC_ComboBox, &option,
                                                       QStyle::SC_ComboBoxEditField, combo);
    int needed = combo->fontMetrics().horizontalAdvance(combo->currentText());
    if (!option.currentIcon.isNull()) {
        needed += combo->iconSize().width() + 4;
    }
    return needed > field.width();
}

/// A heading over a group of rows inside a section or a tab, across the form: in the muted
/// text colour, so it reads as a caption under the section's title and not as another title.
inline void addHeading(QFormLayout* form, const QString& text) {
    QLabel* heading = mutedCaption(text);
    heading->setObjectName(QStringLiteral("rowsHeading"));
    heading->setTextFormat(Qt::PlainText);
    // Apart from the rows above it, when it has any.
    heading->setContentsMargins(0, form->rowCount() > 0 ? kRowSpacing : 0, 0, 0);
    form->addRow(heading);
}

/// A row of a Pick button (and what the caller puts beside it) with what is picked in words
/// under it, or that nothing is: the button alone does not tell.
inline void addPickRow(QFormLayout* form, const QString& label, QHBoxLayout* row,
                       const QString& picked, const QString& name) {
    row->setSpacing(10);
    auto* field = new QVBoxLayout;
    field->setContentsMargins(0, 0, 0, 0);
    field->setSpacing(2);
    field->addLayout(row);
    QLabel* what = mutedCaption(picked.isEmpty() ? PropertyPanel::tr("Nothing picked") : picked);
    what->setObjectName(name);
    what->setTextFormat(Qt::PlainText);
    what->setWordWrap(true);
    field->addWidget(what);
    form->addRow(label, field);
}

/// What the settings above it come to, read only: figures under a heading in a tinted box, what
/// each one is on the left in the muted colour. Not rows of the form, which are for typing in.
class ResultBox final : public QWidget {
public:
    explicit ResultBox(const QString& title) {
        setObjectName(QStringLiteral("resultBox"));
        grid_ = new QGridLayout(this);
        grid_->setContentsMargins(8, 6, 8, 7);
        grid_->setHorizontalSpacing(kFieldSpacing);
        grid_->setVerticalSpacing(3);
        grid_->setColumnStretch(1, 1);
        QLabel* heading = mutedCaption(title);
        heading->setTextFormat(Qt::PlainText);
        grid_->addWidget(heading, 0, 0, 1, 2);
    }
    /// A figure: `value` keeps its object name and tooltip, and its text can be selected.
    void add(const QString& what, QLabel* value) {
        const int row = grid_->rowCount();
        QLabel* caption = mutedCaption(what);
        caption->setTextFormat(Qt::PlainText);
        caption->setProperty("singleLine", true); // see compactPage
        caption->setToolTip(value->toolTip());
        value->setTextInteractionFlags(Qt::TextSelectableByMouse);
        grid_->addWidget(caption, row, 0, Qt::AlignTop);
        grid_->addWidget(value, row, 1, Qt::AlignTop);
    }

protected:
    void paintEvent(QPaintEvent* /*event*/) override {
        const ThemeColors& theme = currentTheme();
        QPainter painter(this);
        painter.setRenderHint(QPainter::Antialiasing);
        QPainterPath box;
        box.addRoundedRect(QRectF(rect()).adjusted(0.5, 0.5, -0.5, -0.5), kCornerRadius,
                           kCornerRadius);
        painter.fillPath(box, theme.surface);
        painter.setPen(theme.border);
        painter.drawPath(box);
    }

private:
    QGridLayout* grid_ = nullptr;
};

/// Shows a list's current entry in full under the list while the list shows it cut short (a
/// long machine or tool name in a narrow dock), and nothing while it fits.
class FullNameBelow final : public QObject {
public:
    FullNameBelow(QComboBox* combo, QLabel* below) : QObject(combo), combo_(combo), below_(below) {
        combo->installEventFilter(this);
        connect(combo, &QComboBox::currentTextChanged, this, [this] { update(); });
        update();
    }
    bool eventFilter(QObject* watched, QEvent* event) override {
        if (watched == combo_ &&
            (event->type() == QEvent::Resize || event->type() == QEvent::Show)) {
            // Once the row is laid out: showing the name changes the page's height.
            QMetaObject::invokeMethod(this, [this] { update(); }, Qt::QueuedConnection);
        }
        return false;
    }

private:
    void update() {
        const bool cut = comboElided(combo_);
        if (cut) {
            below_->setText(combo_->currentText());
        }
        below_->setVisible(cut);
    }
    QComboBox* combo_;
    QLabel* below_;
};

/// `combo` as a row's field with its current entry in full under it while it is cut short.
inline QWidget* withFullName(QComboBox* combo) {
    auto* holder = new QWidget;
    holder->setProperty("rowInput", QVariant::fromValue<QWidget*>(combo)); // see compactPage
    auto* layout = new QVBoxLayout(holder);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->setSpacing(2);
    layout->addWidget(combo);
    QLabel* below = mutedCaption(QString());
    below->setObjectName(combo->objectName() + QStringLiteral("FullName"));
    below->setTextFormat(Qt::PlainText);
    below->setWordWrap(true);
    below->hide();
    layout->addWidget(below);
    new FullNameBelow(combo, below);
    return holder;
}

/// Puts a fitting from the library into the project, replacing the project's copy of the same
/// id: in the same step as choosing it, so one choice is one undo step.
inline void putFitting(document::Project& p, const std::optional<document::LatheFitting>& fitting) {
    if (!fitting) {
        return;
    }
    const auto it =
        std::find_if(p.fittings.begin(), p.fittings.end(),
                     [&](const document::LatheFitting& f) { return f.id == fitting->id; });
    if (it != p.fittings.end()) {
        *it = *fitting;
    } else {
        p.fittings.push_back(*fitting);
    }
}

/// Whether `list` holds the face or edge `r` (whatever its side).
inline bool holds(const std::vector<document::ShapeRef>& list, const document::ShapeRef& r) {
    return std::any_of(list.begin(), list.end(),
                       [&](const document::ShapeRef& x) { return x.sameShape(r); });
}

/// One click on an item of an operation's geometry: takes it out of `geometry` when any of its
/// faces or edges is there (with the rest of a contour it is numbered in), else adds it. True
/// when it was added.
inline bool toggleItem(std::vector<document::ShapeRef>& geometry,
                       const std::vector<document::ShapeRef>& item) {
    std::vector<int> contours; // the numbered contours of the edges clicked
    bool there = false;
    for (const document::ShapeRef& r : item) {
        for (const document::ShapeRef& g : geometry) {
            if (g.sameShape(r)) {
                there = true;
                if (g.contour > 0) {
                    contours.push_back(g.contour);
                }
            }
        }
    }
    if (there) {
        std::erase_if(geometry, [&](const document::ShapeRef& r) {
            return holds(item, r) || (r.contour > 0 && std::find(contours.begin(), contours.end(),
                                                                 r.contour) != contours.end());
        });
        return false;
    }
    geometry.insert(geometry.end(), item.begin(), item.end());
    return true;
}

/// How near edge ends must be to join into a contour, as generating chains them (mm).
constexpr double kChainTolerance = 1e-3;

/// A number for a new contour in `geometry` (ShapeRef::contour): one past the highest.
inline int nextContour(const std::vector<document::ShapeRef>& geometry) {
    int highest = 0;
    for (const document::ShapeRef& r : geometry) {
        highest = std::max(highest, r.contour);
    }
    return highest + 1;
}

using document::Project;
using document::Setup;
using document::StockKind;

/// Picking faces on a probing operation fills in the nominal values they give (DL-0090). Faces
/// that are not yet a feature it measures leave the values as they are; the toolpath says why.
inline void fillProbeNominals(const document::Document& doc, Project& pr, const Uuid& id) {
    const Setup* owner = nullptr;
    const document::Operation* op = std::as_const(pr).findOperation(id, &owner);
    if (!op || !owner || !strategies::isProbingStrategy(op->type) || op->geometry.empty()) {
        return;
    }
    try {
        Json params = document::withProbeNominals(doc, *owner, *op);
        pr.findOperation(id)->parameters = std::move(params);
    } catch (const Error&) {
        // not (yet) a feature the operation measures
    }
}

inline QString qs(const std::string& s) {
    return QString::fromStdString(s);
}

inline std::string ss(const QString& s) {
    return s.toStdString();
}

} // namespace
} // namespace ocam::gui
