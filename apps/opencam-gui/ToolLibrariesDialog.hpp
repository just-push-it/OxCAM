// SPDX-FileCopyrightText: OxCAM contributors
// SPDX-License-Identifier: GPL-3.0-or-later
//
// The tool library window: the libraries on the left (the open project's tools first, then the
// user's tool libraries, see ToolLibraries), the tools and holders of the one selected on the
// right (ToolLibraryDialog, embedded). Libraries are created, added from a file, renamed, taken
// off the list and made the default here. Changes to the project's tools apply when another
// library is selected or the window closes (one undo step); a library file with unsaved changes
// asks to save them first.

#pragma once

#include <ocam/tooling/ToolLibrary.hpp>

#include <QDialog>
#include <filesystem>
#include <functional>
#include <optional>
#include <vector>

class QLabel;
class QListWidget;
class QPushButton;
class QVBoxLayout;

namespace ocam::gui {

class ToolLibraryDialog;

class ToolLibrariesDialog : public QDialog {
    Q_OBJECT

public:
    /// What the window does with the open project. Without `tools` it lists no project.
    struct ProjectHooks {
        /// The project's tools as they are now.
        std::function<tooling::ToolLibrary()> tools;
        /// Replaces the project's tools with the edited ones (one undo step); false when that is
        /// refused (the user was told why), and the window stays on the edits.
        std::function<bool(const tooling::ToolLibrary&)> apply;
        /// Copies library tools, with the holders they use, into the project.
        std::function<void(const std::vector<tooling::Tool>&, const std::vector<tooling::Holder>&)>
            copy;
        /// The window is open to choose a tool (for an operation): Select, beside Close, passes
        /// the library's selected tool to `copy`, in place of "Copy selected to project".
        bool choose = false;
    };
    explicit ToolLibrariesDialog(ProjectHooks project, QWidget* parent = nullptr);

    /// Shows the project's tools.
    void selectProject();
    /// Shows a library file (the default library when none is given or it is not listed).
    void selectLibrary(const std::optional<std::filesystem::path>& file = std::nullopt);

public slots:
    /// Applies or saves the shown library's changes first (see the class comment).
    void reject() override;

private:
    /// The list's entries: the project (key "project"), then each library by file.
    void reload();
    QString currentKey() const;
    void selectKey(const QString& key);
    /// Shows the entry `key` on the right, replacing the editor shown.
    void showEntry(const QString& key);
    /// Applies or saves the shown editor's changes; false when the user cancels.
    bool leaveEntry();
    std::filesystem::path selectedFile() const;
    void updateButtons();

    ProjectHooks project_;
    QListWidget* list_ = nullptr;
    QPushButton* renameButton_ = nullptr;
    QPushButton* removeButton_ = nullptr;
    QPushButton* defaultButton_ = nullptr;
    QPushButton* selectButton_ = nullptr; ///< Shown when choosing a tool (ProjectHooks::choose).
    QVBoxLayout* editorArea_ = nullptr;
    QLabel* placeholder_ = nullptr;
    ToolLibraryDialog* editor_ = nullptr;
    QString editorKey_;                 ///< The entry the editor shows.
    tooling::ToolLibrary projectShown_; ///< The project's tools when the editor took them.
    bool switching_ = false;
};

} // namespace ocam::gui
