// SPDX-FileCopyrightText: OxCAM contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#include "FoldSection.hpp"

#include "Appearance.hpp"

#include <QFont>
#include <QLabel>
#include <QPainter>
#include <QSettings>
#include <QToolButton>
#include <QVBoxLayout>

namespace ocam::gui {

Rule::Rule(QWidget* parent) : QWidget(parent) {
    setFixedHeight(1);
}

void Rule::paintEvent(QPaintEvent* /*event*/) {
    QPainter(this).fillRect(rect(), currentTheme().border);
}

QLabel* mutedCaption(const QString& text, QWidget* parent) {
    auto* label = new QLabel(text, parent);
    label->setForegroundRole(QPalette::PlaceholderText);
    return label;
}

FoldSection::FoldSection(const QString& settingsKey, const QString& title, QWidget* parent)
    : QWidget(parent), key_(settingsKey) {
    auto* layout = new QVBoxLayout(this);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->setSpacing(2);
    layout->addWidget(new Rule(this));
    header_ = new QToolButton(this);
    header_->setText(title);
    header_->setToolButtonStyle(Qt::ToolButtonTextBesideIcon);
    header_->setAutoRaise(true);
    header_->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
    QFont bold = header_->font();
    bold.setBold(true);
    header_->setFont(bold);
    layout->addWidget(header_);
    body_ = new QWidget(this);
    bodyLayout_ = new QVBoxLayout(body_);
    bodyLayout_->setContentsMargins(6, 2, 0, 8);
    layout->addWidget(body_, 1);
    setOpen(QSettings().value(key_, true).toBool());
    connect(header_, &QToolButton::clicked, this, [this] {
        setOpen(!open_);
        QSettings().setValue(key_, open_);
    });
}

void FoldSection::setTitle(const QString& title) {
    header_->setText(title);
}

QWidget* FoldSection::header() const {
    return header_;
}

void FoldSection::reveal() {
    if (!open_) {
        setOpen(true);
    }
}

void FoldSection::setOpen(bool open) {
    open_ = open;
    header_->setArrowType(open ? Qt::DownArrow : Qt::RightArrow);
    body_->setVisible(open);
    // Folded, it takes its title's height and no more, whatever room there is.
    setSizePolicy(QSizePolicy::Preferred, open ? QSizePolicy::Preferred : QSizePolicy::Fixed);
}

} // namespace ocam::gui
