// SPDX-FileCopyrightText: OxCAM contributors
// SPDX-License-Identifier: GPL-3.0-or-later
//
// A part of a panel or an editor under a title: a click on the title (or Space, with the keyboard
// on it) folds the part away or opens it again, and it stays that way for the next session. Used
// by the Simulation panel and the tool library's editors. Also the line drawn above each title,
// and a caption in the muted text colour.

#pragma once

#include <QString>
#include <QWidget>

class QLabel;
class QToolButton;
class QVBoxLayout;

namespace ocam::gui {

/// A line across its parent in the theme's border colour.
class Rule final : public QWidget {
public:
    explicit Rule(QWidget* parent = nullptr);

protected:
    void paintEvent(QPaintEvent* event) override;
};

/// A caption beside a field or under a list, in the muted text colour.
QLabel* mutedCaption(const QString& text, QWidget* parent = nullptr);

class FoldSection final : public QWidget {
public:
    /// `settingsKey` is where the open or folded state is kept (QSettings).
    FoldSection(const QString& settingsKey, const QString& title, QWidget* parent = nullptr);

    /// Where the section's widgets go.
    QVBoxLayout* body() const { return bodyLayout_; }
    void setTitle(const QString& title);
    /// The title, which is a button: for the order Tab goes in.
    QWidget* header() const;
    bool isOpen() const { return open_; }
    /// Opens the section for now, when it has something the user must see (a problem): the
    /// state kept for the next session does not change.
    void reveal();

private:
    void setOpen(bool open);

    QString key_;
    bool open_ = true;
    QToolButton* header_ = nullptr;
    QWidget* body_ = nullptr;
    QVBoxLayout* bodyLayout_ = nullptr;
};

} // namespace ocam::gui
