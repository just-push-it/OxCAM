// SPDX-FileCopyrightText: OxCAM contributors
// SPDX-License-Identifier: GPL-3.0-or-later
//
// What an import of tools did: the counts, then its notes in groups (the tools that need a value
// before they can be used, what was left out, what was imported differently). It stays open
// beside the tool library, and a note's tool is shown in the library from it.

#pragma once

#include "ToolLibraryDialog.hpp"

#include <QDialog>
#include <functional>

class QLabel;
class QPushButton;
class QTreeWidget;
class QTreeWidgetItem;

namespace ocam::gui {

namespace test {
class ImportReportDialogProbe;
}

class ImportReportDialog final : public QDialog {
    Q_OBJECT
    friend class test::ImportReportDialogProbe;

public:
    /// Shows the tool with this id in the library; false when the library has it no longer.
    using ShowTool = std::function<bool(const Uuid&)>;

    /// `library` is the name of the library the tools went into.
    ImportReportDialog(ToolLibraryDialog::ImportSummary summary, const QString& library,
                       ShowTool showTool, QWidget* parent = nullptr);

    /// The report as plain text, as Copy puts it on the clipboard.
    QString text() const;

private:
    /// The note of a row; none for a group's row.
    const ToolLibraryDialog::ImportSummary::Detail* noteOf(const QTreeWidgetItem* item) const;
    void showToolOf(const QTreeWidgetItem* item);
    void updateButtons();

    ToolLibraryDialog::ImportSummary summary_;
    QString headline_;
    QString caption_;
    ShowTool showTool_;
    QTreeWidget* notes_ = nullptr;
    QLabel* hint_ = nullptr;
    QPushButton* showButton_ = nullptr;
};

} // namespace ocam::gui
