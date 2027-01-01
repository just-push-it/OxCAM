// SPDX-FileCopyrightText: OxCAM contributors
// SPDX-License-Identifier: GPL-3.0-or-later
//
// The post editor of Libraries > Posts (#262): a window editing one post's JavaScript, with line
// numbers, syntax highlighting, find and replace, and Save (Ctrl+S). Saving checks the post: it
// is loaded through the post engine and an error is shown with its line. A broken post can still
// be saved. Built-in posts and the project's copies open read-only. The window watches its file
// and offers to reload it when it changes outside OxCAM.

#pragma once

#include <QDialog>
#include <QPlainTextEdit>
#include <QString>
#include <filesystem>
#include <string>

class QCloseEvent;
class QFileSystemWatcher;
class QLabel;
class QLineEdit;
class QPaintEvent;
class QPushButton;
class QResizeEvent;
class QWidget;

namespace ocam::gui {

namespace test {
class PostEditorProbe;
}

/// A plain text editor for code: monospaced, with line numbers and a marked line (an error's).
class CodeEditor : public QPlainTextEdit {
    Q_OBJECT

public:
    explicit CodeEditor(QWidget* parent = nullptr);

    /// Marks line `line` (1-based) as the error's and shows it; 0 clears the mark.
    void markErrorLine(int line);
    int errorLine() const { return errorLine_; }

    int lineNumberWidth() const;
    void paintLineNumbers(QPaintEvent* event);

protected:
    void resizeEvent(QResizeEvent* event) override;

private:
    void updateMargins();
    void updateLineNumbers(const QRect& rect, int dy);
    void updateSelections();

    QWidget* numbers_ = nullptr;
    int errorLine_ = 0;
};

class PostEditor : public QDialog {
    Q_OBJECT
    friend class test::PostEditorProbe;

public:
    /// Edits the post file `file`. With `readOnly` it is shown, not edited: `title` says whose
    /// it is, and `source` is the text when there is no file (a built-in post or a project's
    /// copy). `canCopy`: it offers "Edit a copy" (editCopyRequested).
    PostEditor(const std::filesystem::path& file, const QString& title, bool readOnly,
               const std::string& source, bool canCopy, QWidget* parent = nullptr);

    const std::filesystem::path& file() const { return file_; }
    bool readOnly() const { return readOnly_; }
    /// Whether the text differs from the file's.
    bool modified() const;

    /// Saves the text to the file and checks the post; returns whether it was written. The
    /// result of the check shows under the text.
    bool save();

    /// Closes it once unsaved edits are saved or dropped; stays open on Cancel.
    void reject() override;

signals:
    /// The file was saved.
    void saved(const std::filesystem::path& file);
    /// "Edit a copy" was clicked (a read-only post that can be copied).
    void editCopyRequested();

protected:
    void closeEvent(QCloseEvent* event) override;

private:
    /// Loads the text through the post engine and shows the result: an error with its line, or
    /// that it loads.
    void check(const std::string& text);
    /// Reads the file into the editor.
    void reload();
    /// The file changed on disk: offers to reload it unless it holds what was saved last.
    void fileChanged();
    /// The text as typed, character for character (toPlainText() turns no-break spaces into
    /// spaces); lines end with LF.
    std::string sourceText() const;
    void showFind(bool replace);
    bool find(bool backwards);
    void replaceOne();
    void replaceAll();
    void updateTitle();
    /// True when the window may close: unsaved edits saved or dropped.
    bool settle();

    std::filesystem::path file_;
    QString title_;
    bool readOnly_ = false;
    std::string onDisk_; ///< The file's text as last read or written.

    CodeEditor* text_ = nullptr;
    QLabel* status_ = nullptr;
    QWidget* reloadBar_ = nullptr;
    QWidget* findBar_ = nullptr;
    QLineEdit* findText_ = nullptr;
    QLineEdit* replaceText_ = nullptr;
    QWidget* replaceRow_ = nullptr;
    QPushButton* save_ = nullptr;
    QFileSystemWatcher* watcher_ = nullptr;
    bool settled_ = false;  ///< closing after the unsaved edits were settled
    bool fileGone_ = false; ///< the status says the file was removed or renamed
};

} // namespace ocam::gui
