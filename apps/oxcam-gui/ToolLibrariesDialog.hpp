// SPDX-FileCopyrightText: OxCAM contributors
// SPDX-License-Identifier: GPL-3.0-or-later
//
// The tool library window: the libraries on the left (the open project's tools first, then the
// user's tool libraries, see ToolLibraries, each with its folders under it), the tools and holders
// of the one selected on the right (ToolLibraryDialog, embedded). A click on a folder shows its
// tools; a right click on a library or a folder makes, renames and deletes folders. Libraries are
// created, added from a file, renamed, taken off the list and made the default here. Import
// takes a file by its type: a library file is added to the list, the tools of a library exported
// from Autodesk Fusion go into the library shown. Changes to the
// project's tools apply when another library is selected or the window closes (one undo step); a
// library file with unsaved changes asks to save them first.

#pragma once

#include <ocam/tooling/ToolLibrary.hpp>

#include <QDialog>
#include <QSet>
#include <QString>
#include <filesystem>
#include <functional>
#include <optional>
#include <vector>

class QHBoxLayout;
class QLabel;
class QPoint;
class QPushButton;
class QTreeWidget;
class QTreeWidgetItem;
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
        /// Copies library tools, with the holders they use, into the project. When choosing a
        /// tool, `preset` is the cutting preset highlighted in the library (none when none is).
        std::function<void(const std::vector<tooling::Tool>&, const std::vector<tooling::Holder>&,
                           const std::optional<Uuid>& preset)>
            copy;
        /// The window is open to choose a tool (for an operation): Select, beside Close, passes
        /// the library's selected tool and highlighted preset to `copy`, in place of "Copy
        /// selected to project".
        bool choose = false;
    };
    explicit ToolLibrariesDialog(ProjectHooks project, QWidget* parent = nullptr);

    /// Shows the project's tools.
    void selectProject();
    /// Selects a tool of the library shown, and its cutting preset `preset` when it has it.
    void selectTool(const Uuid& tool, const std::optional<Uuid>& preset);
    /// Shows a library file (the default library when none is given or it is not listed).
    void selectLibrary(const std::optional<std::filesystem::path>& file = std::nullopt);

public slots:
    /// Applies or saves the shown library's changes first (see the class comment).
    void reject() override;

private:
    /// The list's entries: the project (key "project"), then each library by file, with its
    /// folders under it.
    void reload();
    /// The row of the entry `key`; null when it is not listed.
    QTreeWidgetItem* entryItem(const QString& key) const;
    /// Brings the shown library's folder rows up to date with its editor (the folders as they are
    /// being edited, the one whose tools are shown selected). With `reveal` the editor went to
    /// that folder itself (a new folder, an import): its row is unfolded into sight. Without, a
    /// library the user folded stays folded.
    void syncFolders(bool reveal);
    /// The menu of the row at `at`: a library's or a folder's, or the list's own.
    void showMenu(const QPoint& at);
    QString currentKey() const;
    void selectKey(const QString& key);
    /// Shows the entry `key` on the right, replacing the editor shown.
    void showEntry(const QString& key);
    /// Applies or saves the shown editor's changes; false when the user cancels.
    bool leaveEntry();
    std::filesystem::path selectedFile() const;
    void updateButtons();

    ProjectHooks project_;
    QTreeWidget* list_ = nullptr;
    QSet<QString> folded_; ///< The libraries whose folders are folded away.
    QPushButton* createButton_ = nullptr;
    QPushButton* addFileButton_ = nullptr;
    QPushButton* renameButton_ = nullptr;
    QPushButton* removeButton_ = nullptr;
    QPushButton* defaultButton_ = nullptr;
    QPushButton* selectButton_ = nullptr; ///< Shown when choosing a tool (ProjectHooks::choose).
    QHBoxLayout* footer_ = nullptr;       ///< The row of Select and Close.
    QVBoxLayout* editorArea_ = nullptr;
    QLabel* placeholder_ = nullptr;
    ToolLibraryDialog* editor_ = nullptr;
    QString editorKey_;                 ///< The entry the editor shows.
    tooling::ToolLibrary projectShown_; ///< The project's tools when the editor took them.
    bool switching_ = false;
};

} // namespace ocam::gui
