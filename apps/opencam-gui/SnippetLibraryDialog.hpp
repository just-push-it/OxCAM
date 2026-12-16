// SPDX-FileCopyrightText: OxCAM contributors
// SPDX-License-Identifier: GPL-3.0-or-later
//
// Libraries > Snippet Library (issue #247, DL-0122): the user's G-code templates (SnippetLibrary),
// listed by name, each edited beside the list: its name, what it is for, whether it is for one
// machine, its G-code with {placeholders}, and its parameters. New, duplicate, delete, import
// and export (a snippet file each). Opened to choose one, it also inserts the selected snippet.

#pragma once

#include <ocam/document/Project.hpp>

#include <QDialog>
#include <optional>
#include <vector>

class QCheckBox;
class QLabel;
class QLineEdit;
class QListWidget;
class QPlainTextEdit;
class QPushButton;
class QTableWidget;

namespace ocam::gui {

class SnippetLibraryDialog : public QDialog {
    Q_OBJECT

public:
    enum class Mode {
        Edit,   ///< Libraries > Snippet Library.
        Choose, ///< Adding a G-code insert from a snippet: Insert takes the selected one.
    };
    explicit SnippetLibraryDialog(Mode mode, QWidget* parent = nullptr);

    /// The snippet Insert took (Mode::Choose), as saved in the library.
    const std::optional<document::Snippet>& chosen() const { return chosen_; }

    /// Closes it once unsaved edits are saved or dropped (settleEdits); stays open on Cancel.
    void reject() override;

private:
    void reload(const std::string& select = {});
    void showSnippet(int row);
    /// The snippet as the fields have it (the selected one's id).
    document::Snippet edited() const;
    /// Saves the edited snippet; false (and says why) when it cannot be.
    bool saveEdited();
    /// True when the fields differ from the selected snippet; asks whether to save them first
    /// and returns false when the user cancels.
    bool settleEdits();
    void addNew(const document::Snippet& snippet);
    void duplicate();
    void removeSelected();
    void importFile();
    void exportFile();
    void markEdited();
    void addParameterRow(const document::SnippetParameter& p);

    Mode mode_;
    std::vector<document::Snippet> snippets_;
    int current_ = -1;
    bool loading_ = false;
    bool dirty_ = false;
    std::optional<document::Snippet> chosen_;

    QListWidget* list_ = nullptr;
    QLabel* problems_ = nullptr;
    QLineEdit* name_ = nullptr;
    QLineEdit* description_ = nullptr;
    QCheckBox* machineSpecific_ = nullptr;
    QPlainTextEdit* text_ = nullptr;
    QTableWidget* parameters_ = nullptr;
    QPushButton* save_ = nullptr;
    QPushButton* duplicate_ = nullptr;
    QPushButton* delete_ = nullptr;
    QPushButton* export_ = nullptr;
    QPushButton* insert_ = nullptr;
};

} // namespace ocam::gui
