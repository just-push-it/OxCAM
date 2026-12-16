// SPDX-FileCopyrightText: OxCAM contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#include "PostEditor.hpp"

#include "PostLibrary.hpp"

#include <ocam/foundation/Error.hpp>
#include <ocam/foundation/Json.hpp>
#include <ocam/post/Engine.hpp>

#include <QCloseEvent>
#include <QFileSystemWatcher>
#include <QFontDatabase>
#include <QHBoxLayout>
#include <QKeySequence>
#include <QLabel>
#include <QLineEdit>
#include <QMessageBox>
#include <QPaintEvent>
#include <QPainter>
#include <QPushButton>
#include <QRegularExpression>
#include <QShortcut>
#include <QSyntaxHighlighter>
#include <QTextBlock>
#include <QVBoxLayout>

namespace ocam::gui {

namespace {

QString qs(const std::string& s) {
    return QString::fromStdString(s);
}

QString pathText(const std::filesystem::path& path) {
    return QString::fromStdU16String(path.u16string());
}

/// The line an engine message names ("my-post.js:12:5: SyntaxError: ..."), or 0.
int errorLineOf(const QString& message) {
    static const QRegularExpression line(QStringLiteral("\\.js:(\\d+)"));
    const QRegularExpressionMatch m = line.match(message);
    return m.hasMatch() ? m.captured(1).toInt() : 0;
}

/// JavaScript colours: keywords, strings, numbers and comments, including comments over several
/// lines (block state 1 inside one).
class JsHighlighter : public QSyntaxHighlighter {
public:
    explicit JsHighlighter(QTextDocument* document) : QSyntaxHighlighter(document) {
        const bool dark = QPalette().color(QPalette::Base).lightness() < 128;
        keyword_.setForeground(dark ? QColor(0x56, 0x9c, 0xd6) : QColor(0x00, 0x33, 0xb3));
        keyword_.setFontWeight(QFont::Bold);
        string_.setForeground(dark ? QColor(0xce, 0x91, 0x78) : QColor(0x06, 0x7d, 0x17));
        number_.setForeground(dark ? QColor(0xb5, 0xce, 0xa8) : QColor(0x17, 0x50, 0xeb));
        comment_.setForeground(dark ? QColor(0x6a, 0x99, 0x55) : QColor(0x8c, 0x8c, 0x8c));
        comment_.setFontItalic(true);
    }

protected:
    void highlightBlock(const QString& text) override {
        static const QRegularExpression keywords(
            QStringLiteral("\\b(?:async|await|break|case|catch|class|const|continue|default|"
                           "delete|do|else|export|extends|false|finally|for|from|function|if|"
                           "import|in|instanceof|let|new|null|of|return|static|super|switch|"
                           "this|throw|true|try|typeof|undefined|var|void|while|yield)\\b"));
        static const QRegularExpression numbers(
            QStringLiteral("\\b(?:0[xX][0-9a-fA-F]+|\\d+(?:\\.\\d*)?(?:[eE][+-]?\\d+)?)\\b"));
        for (auto it = keywords.globalMatch(text); it.hasNext();) {
            const auto m = it.next();
            mark(m.capturedStart(), m.capturedLength(), keyword_);
        }
        for (auto it = numbers.globalMatch(text); it.hasNext();) {
            const auto m = it.next();
            mark(m.capturedStart(), m.capturedLength(), number_);
        }
        // Strings and comments, left to right, so a quote in a comment (or "//" in a string)
        // stays theirs.
        setCurrentBlockState(0);
        qsizetype i = 0;
        if (previousBlockState() == 1) {
            const qsizetype end = text.indexOf(QStringLiteral("*/"));
            const qsizetype stop = end < 0 ? text.size() : end + 2;
            mark(0, stop, comment_);
            if (end < 0) {
                setCurrentBlockState(1);
                return;
            }
            i = stop;
        }
        while (i < text.size()) {
            const QChar c = text[i];
            if (c == QLatin1Char('/') && i + 1 < text.size() && text[i + 1] == QLatin1Char('/')) {
                mark(i, text.size() - i, comment_);
                return;
            }
            if (c == QLatin1Char('/') && i + 1 < text.size() && text[i + 1] == QLatin1Char('*')) {
                const qsizetype end = text.indexOf(QStringLiteral("*/"), i + 2);
                const qsizetype stop = end < 0 ? text.size() : end + 2;
                mark(i, stop - i, comment_);
                if (end < 0) {
                    setCurrentBlockState(1);
                    return;
                }
                i = stop;
                continue;
            }
            if (c == QLatin1Char('"') || c == QLatin1Char('\'') || c == QLatin1Char('`')) {
                qsizetype j = i + 1;
                while (j < text.size() && text[j] != c) {
                    j += text[j] == QLatin1Char('\\') ? 2 : 1;
                }
                const qsizetype stop = std::min<qsizetype>(j + 1, text.size());
                mark(i, stop - i, string_);
                i = stop;
                continue;
            }
            ++i;
        }
    }

private:
    /// setFormat with Qt's int positions (a block is far shorter than INT_MAX).
    void mark(qsizetype start, qsizetype count, const QTextCharFormat& f) {
        setFormat(static_cast<int>(start), static_cast<int>(count), f);
    }

    QTextCharFormat keyword_;
    QTextCharFormat string_;
    QTextCharFormat number_;
    QTextCharFormat comment_;
};

class LineNumbers : public QWidget {
public:
    explicit LineNumbers(CodeEditor* editor) : QWidget(editor), editor_(editor) {}
    QSize sizeHint() const override { return QSize(editor_->lineNumberWidth(), 0); }

protected:
    void paintEvent(QPaintEvent* event) override { editor_->paintLineNumbers(event); }

private:
    CodeEditor* editor_;
};

} // namespace

// -- CodeEditor ------------------------------------------------------------------------------

CodeEditor::CodeEditor(QWidget* parent) : QPlainTextEdit(parent) {
    setObjectName(QStringLiteral("postEditorText"));
    setFont(QFontDatabase::systemFont(QFontDatabase::FixedFont));
    setLineWrapMode(QPlainTextEdit::NoWrap);
    setTabStopDistance(fontMetrics().horizontalAdvance(QLatin1Char(' ')) * 2);
    numbers_ = new LineNumbers(this);
    new JsHighlighter(document());
    connect(this, &QPlainTextEdit::blockCountChanged, this, [this] { updateMargins(); });
    connect(this, &QPlainTextEdit::updateRequest, this, &CodeEditor::updateLineNumbers);
    connect(this, &QPlainTextEdit::cursorPositionChanged, this, &CodeEditor::updateSelections);
    updateMargins();
    updateSelections();
}

int CodeEditor::lineNumberWidth() const {
    int digits = 1;
    for (int n = std::max(1, blockCount()); n >= 10; n /= 10) {
        ++digits;
    }
    return 8 + fontMetrics().horizontalAdvance(QLatin1Char('9')) * std::max(3, digits);
}

void CodeEditor::updateMargins() {
    setViewportMargins(lineNumberWidth(), 0, 0, 0);
}

void CodeEditor::updateLineNumbers(const QRect& rect, int dy) {
    if (dy != 0) {
        numbers_->scroll(0, dy);
    } else {
        numbers_->update(0, rect.y(), numbers_->width(), rect.height());
    }
    if (rect.contains(viewport()->rect())) {
        updateMargins();
    }
}

void CodeEditor::resizeEvent(QResizeEvent* event) {
    QPlainTextEdit::resizeEvent(event);
    const QRect r = contentsRect();
    numbers_->setGeometry(QRect(r.left(), r.top(), lineNumberWidth(), r.height()));
}

void CodeEditor::paintLineNumbers(QPaintEvent* event) {
    QPainter painter(numbers_);
    const QPalette pal = palette();
    painter.fillRect(event->rect(), pal.color(QPalette::AlternateBase));
    QTextBlock block = firstVisibleBlock();
    int number = block.blockNumber() + 1;
    int top = qRound(blockBoundingGeometry(block).translated(contentOffset()).top());
    int bottom = top + qRound(blockBoundingRect(block).height());
    while (block.isValid() && top <= event->rect().bottom()) {
        if (block.isVisible() && bottom >= event->rect().top()) {
            painter.setPen(number == errorLine_ ? QColor(0xc0, 0x39, 0x2b)
                                                : pal.color(QPalette::PlaceholderText));
            painter.drawText(0, top, numbers_->width() - 4, fontMetrics().height(), Qt::AlignRight,
                             QString::number(number));
        }
        block = block.next();
        top = bottom;
        bottom = top + qRound(blockBoundingRect(block).height());
        ++number;
    }
}

void CodeEditor::markErrorLine(int line) {
    errorLine_ = line;
    if (line > 0) {
        const QTextBlock block = document()->findBlockByNumber(line - 1);
        if (block.isValid()) {
            QTextCursor cursor(block);
            setTextCursor(cursor);
            centerCursor();
        }
    }
    updateSelections();
    numbers_->update();
}

void CodeEditor::updateSelections() {
    QList<QTextEdit::ExtraSelection> selections;
    if (errorLine_ > 0) {
        QTextEdit::ExtraSelection error;
        error.format.setBackground(QColor(0xc0, 0x39, 0x2b, 60));
        error.format.setProperty(QTextFormat::FullWidthSelection, true);
        error.cursor = QTextCursor(document()->findBlockByNumber(errorLine_ - 1));
        selections << error;
    }
    if (!isReadOnly()) {
        QTextEdit::ExtraSelection current;
        QColor colour = palette().color(QPalette::Highlight);
        colour.setAlpha(30);
        current.format.setBackground(colour);
        current.format.setProperty(QTextFormat::FullWidthSelection, true);
        current.cursor = textCursor();
        current.cursor.clearSelection();
        selections << current;
    }
    setExtraSelections(selections);
}

// -- PostEditor ------------------------------------------------------------------------------

PostEditor::PostEditor(const std::filesystem::path& file, const QString& title, bool readOnly,
                       const std::string& source, bool canCopy, QWidget* parent)
    : QDialog(parent), file_(file), title_(title), readOnly_(readOnly) {
    setObjectName(QStringLiteral("postEditor"));
    setWindowFlag(Qt::Window);
    setAttribute(Qt::WA_DeleteOnClose);
    setModal(false);
    resize(960, 720);
    auto* layout = new QVBoxLayout(this);

    // The buttons, over the text.
    auto* actions = new QHBoxLayout;
    save_ = new QPushButton(tr("Save"));
    save_->setObjectName(QStringLiteral("postEditorSave"));
    save_->setToolTip(tr("Save the post and check that it loads (Ctrl+S)"));
    connect(save_, &QPushButton::clicked, this, [this] { (void)save(); });
    actions->addWidget(save_);
    auto* findButton = new QPushButton(tr("Find..."));
    connect(findButton, &QPushButton::clicked, this, [this] { showFind(false); });
    actions->addWidget(findButton);
    if (!readOnly_) {
        auto* replaceButton = new QPushButton(tr("Replace..."));
        connect(replaceButton, &QPushButton::clicked, this, [this] { showFind(true); });
        actions->addWidget(replaceButton);
    }
    if (!file_.empty()) {
        auto* external = new QPushButton(tr("Open in External Editor"));
        external->setToolTip(tr("Open the file in the editor set in Preferences, or the "
                                "system's application for .js files. OxCAM sees what it saves."));
        connect(external, &QPushButton::clicked, this, [this] {
            QString why;
            if (!PostLibrary::openInExternalEditor(file_, &why)) {
                QMessageBox::warning(this, tr("Open in External Editor"), why);
            }
        });
        actions->addWidget(external);
    }
    if (readOnly_ && canCopy) {
        auto* copy = new QPushButton(tr("Edit a Copy"));
        copy->setObjectName(QStringLiteral("postEditorEditCopy"));
        copy->setToolTip(tr("Copy the post to My posts, with an id and name of its own, and edit "
                            "the copy"));
        connect(copy, &QPushButton::clicked, this, &PostEditor::editCopyRequested);
        actions->addWidget(copy);
    }
    actions->addStretch();
    if (readOnly_) {
        auto* note = new QLabel(tr("Read-only"));
        note->setToolTip(tr("Built-in posts and the project's copies are not changed in place: "
                            "edit a copy in My posts."));
        actions->addWidget(note);
    }
    layout->addLayout(actions);

    // The file changed outside OxCAM.
    reloadBar_ = new QWidget;
    reloadBar_->setObjectName(QStringLiteral("postEditorReloadBar"));
    auto* reloadRow = new QHBoxLayout(reloadBar_);
    reloadRow->setContentsMargins(0, 0, 0, 0);
    reloadRow->addWidget(new QLabel(tr("The file changed on disk.")));
    auto* reload = new QPushButton(tr("Reload"));
    reload->setObjectName(QStringLiteral("postEditorReload"));
    connect(reload, &QPushButton::clicked, this, &PostEditor::reload);
    reloadRow->addWidget(reload);
    auto* keep = new QPushButton(tr("Keep Mine"));
    connect(keep, &QPushButton::clicked, reloadBar_, &QWidget::hide);
    reloadRow->addWidget(keep);
    reloadRow->addStretch();
    reloadBar_->hide();
    layout->addWidget(reloadBar_);

    text_ = new CodeEditor;
    text_->setReadOnly(readOnly_);
    layout->addWidget(text_, 1);

    // Find and replace.
    findBar_ = new QWidget;
    auto* findLayout = new QVBoxLayout(findBar_);
    findLayout->setContentsMargins(0, 0, 0, 0);
    auto* findRow = new QHBoxLayout;
    findText_ = new QLineEdit;
    findText_->setPlaceholderText(tr("Find"));
    findRow->addWidget(findText_, 1);
    auto* previous = new QPushButton(tr("Previous"));
    connect(previous, &QPushButton::clicked, this, [this] { (void)find(true); });
    auto* next = new QPushButton(tr("Next"));
    connect(next, &QPushButton::clicked, this, [this] { (void)find(false); });
    connect(findText_, &QLineEdit::returnPressed, this, [this] { (void)find(false); });
    findRow->addWidget(previous);
    findRow->addWidget(next);
    auto* closeFind = new QPushButton(tr("Close"));
    connect(closeFind, &QPushButton::clicked, findBar_, &QWidget::hide);
    findRow->addWidget(closeFind);
    findLayout->addLayout(findRow);
    replaceRow_ = new QWidget;
    auto* replaceLayout = new QHBoxLayout(replaceRow_);
    replaceLayout->setContentsMargins(0, 0, 0, 0);
    replaceText_ = new QLineEdit;
    replaceText_->setPlaceholderText(tr("Replace with"));
    replaceLayout->addWidget(replaceText_, 1);
    auto* replace = new QPushButton(tr("Replace"));
    connect(replace, &QPushButton::clicked, this, &PostEditor::replaceOne);
    auto* all = new QPushButton(tr("Replace All"));
    connect(all, &QPushButton::clicked, this, &PostEditor::replaceAll);
    replaceLayout->addWidget(replace);
    replaceLayout->addWidget(all);
    findLayout->addWidget(replaceRow_);
    findBar_->hide();
    layout->addWidget(findBar_);

    status_ = new QLabel;
    status_->setObjectName(QStringLiteral("postEditorStatus"));
    status_->setWordWrap(true);
    status_->setTextInteractionFlags(Qt::TextSelectableByMouse);
    layout->addWidget(status_);

    // Keys: Ctrl+S, Ctrl+F, Ctrl+H, F3 and Shift+F3, Escape closes the find bar first.
    auto* saveKey = new QShortcut(QKeySequence::Save, this);
    connect(saveKey, &QShortcut::activated, this, [this] { (void)save(); });
    connect(new QShortcut(QKeySequence::Find, this), &QShortcut::activated, this,
            [this] { showFind(false); });
    connect(new QShortcut(QKeySequence(Qt::CTRL | Qt::Key_H), this), &QShortcut::activated, this,
            [this] { showFind(true); });
    connect(new QShortcut(QKeySequence::FindNext, this), &QShortcut::activated, this,
            [this] { (void)find(false); });
    connect(new QShortcut(QKeySequence::FindPrevious, this), &QShortcut::activated, this,
            [this] { (void)find(true); });
    save_->setVisible(!readOnly_);
    // Return in the find and replace fields runs the search only: no button of the window takes
    // it (Save would write unsaved edits).
    for (QPushButton* button : findChildren<QPushButton*>()) {
        button->setAutoDefault(false);
        button->setDefault(false);
    }

    if (file_.empty()) {
        onDisk_ = source;
        text_->setPlainText(qs(source));
    } else {
        watcher_ = new QFileSystemWatcher(this);
        watcher_->addPath(pathText(file_));
        connect(watcher_, &QFileSystemWatcher::fileChanged, this, &PostEditor::fileChanged);
        // A file removed and then written again leaves the watch list: its folder says when it
        // is back.
        if (const std::filesystem::path folder = file_.parent_path(); !folder.empty()) {
            watcher_->addPath(pathText(folder));
        }
        connect(watcher_, &QFileSystemWatcher::directoryChanged, this, [this] {
            if (!watcher_->files().contains(pathText(file_)) && std::filesystem::exists(file_)) {
                fileChanged();
            }
        });
        try {
            onDisk_ = readFileBytes(file_);
        } catch (const Error& e) {
            onDisk_ = source;
            status_->setText(qs(e.what()));
        }
        text_->setPlainText(qs(onDisk_));
        if (!readOnly_) {
            check(onDisk_);
        }
    }
    text_->document()->setModified(false);
    connect(text_->document(), &QTextDocument::modificationChanged, this, &PostEditor::updateTitle);
    updateTitle();
}

bool PostEditor::modified() const {
    return !readOnly_ && sourceText() != onDisk_;
}

std::string PostEditor::sourceText() const {
    QString text;
    for (QTextBlock block = text_->document()->begin(); block.isValid(); block = block.next()) {
        if (block != text_->document()->begin()) {
            text += QLatin1Char('\n');
        }
        text += block.text();
    }
    return text.toStdString();
}

void PostEditor::updateTitle() {
    const QString name =
        file_.empty() ? title_ : QString::fromStdU16String(file_.filename().u16string());
    setWindowTitle(
        (text_->document()->isModified() && !readOnly_ ? QStringLiteral("*") : QString()) +
        tr("%1 - Post Editor").arg(name));
}

void PostEditor::check(const std::string& text) {
    const std::u8string name = file_.filename().u8string();
    try {
        CancelToken cancel;
        const post::PostScript loaded =
            post::PostScript::load(text, std::string(name.begin(), name.end()), cancel);
        text_->markErrorLine(0);
        status_->setStyleSheet(QStringLiteral("color: #1e8449;"));
        status_->setText(tr("The post loads: %1 (%2), version %3.")
                             .arg(qs(loaded.manifest().name), qs(loaded.manifest().id),
                                  qs(loaded.manifest().version)));
    } catch (const Error& e) {
        const QString message = qs(e.what());
        const int line = errorLineOf(message);
        status_->setStyleSheet(QStringLiteral("color: #c0392b;"));
        status_->setText(line > 0
                             ? tr("The post does not load (line %1): %2").arg(line).arg(message)
                             : tr("The post does not load: %1").arg(message));
        text_->markErrorLine(line);
    }
}

bool PostEditor::save() {
    if (readOnly_ || file_.empty()) {
        return false;
    }
    const std::string text = sourceText();
    try {
        PostLibrary::write(file_, text);
    } catch (const Error& e) {
        QMessageBox::warning(this, tr("Save Post"), qs(e.what()));
        return false;
    }
    onDisk_ = text;
    fileGone_ = false;
    text_->document()->setModified(false);
    reloadBar_->hide();
    // An atomic write replaces the file: watch the new one.
    if (watcher_ && !watcher_->files().contains(pathText(file_))) {
        watcher_->addPath(pathText(file_));
    }
    check(text);
    updateTitle();
    emit saved(file_);
    return true;
}

void PostEditor::reload() {
    try {
        onDisk_ = readFileBytes(file_);
    } catch (const Error& e) {
        QMessageBox::warning(this, tr("Reload Post"), qs(e.what()));
        return;
    }
    text_->setPlainText(qs(onDisk_));
    text_->document()->setModified(false);
    reloadBar_->hide();
    fileGone_ = false;
    if (readOnly_) {
        status_->clear();
    } else {
        check(onDisk_);
    }
    updateTitle();
}

void PostEditor::fileChanged() {
    // Replaced files leave the watch list: watch the file again while it is there.
    if (watcher_ && !watcher_->files().contains(pathText(file_)) &&
        std::filesystem::exists(file_)) {
        watcher_->addPath(pathText(file_));
    }
    std::string now;
    try {
        now = readFileBytes(file_);
    } catch (const Error&) {
        status_->setStyleSheet(QStringLiteral("color: #c0392b;"));
        status_->setText(tr("The file was removed or renamed outside OxCAM."));
        fileGone_ = true;
        return;
    }
    if (fileGone_) {
        // Back again: the status says what the post on disk does now.
        fileGone_ = false;
        if (readOnly_) {
            status_->clear();
        } else {
            check(now);
        }
    }
    if (now == onDisk_) {
        return; // what was saved here
    }
    reloadBar_->show();
}

void PostEditor::showFind(bool replace) {
    findBar_->show();
    replaceRow_->setVisible(replace && !readOnly_);
    const QString selected = text_->textCursor().selectedText();
    if (!selected.isEmpty() && !selected.contains(QChar::ParagraphSeparator)) {
        findText_->setText(selected);
    }
    findText_->setFocus();
    findText_->selectAll();
}

bool PostEditor::find(bool backwards) {
    const QString what = findText_->text();
    if (what.isEmpty()) {
        return false;
    }
    const QTextDocument::FindFlags flags =
        backwards ? QTextDocument::FindBackward : QTextDocument::FindFlags();
    if (text_->find(what, flags)) {
        return true;
    }
    // From the other end once.
    QTextCursor cursor = text_->textCursor();
    cursor.movePosition(backwards ? QTextCursor::End : QTextCursor::Start);
    text_->setTextCursor(cursor);
    return text_->find(what, flags);
}

void PostEditor::replaceOne() {
    QTextCursor cursor = text_->textCursor();
    // Find matches without regard to case: so does this.
    if (cursor.hasSelection() &&
        cursor.selectedText().compare(findText_->text(), Qt::CaseInsensitive) == 0) {
        cursor.insertText(replaceText_->text());
    }
    (void)find(false);
}

void PostEditor::replaceAll() {
    const QString what = findText_->text();
    if (what.isEmpty()) {
        return;
    }
    QTextDocument* document = text_->document();
    QTextCursor cursor(document);
    cursor.beginEditBlock(); // one undo step
    int count = 0;
    for (QTextCursor found = document->find(what, 0); !found.isNull();
         found = document->find(what, cursor.position())) {
        cursor.setPosition(found.selectionStart());
        cursor.setPosition(found.selectionEnd(), QTextCursor::KeepAnchor);
        cursor.insertText(replaceText_->text());
        ++count;
    }
    cursor.endEditBlock();
    status_->setStyleSheet(QString());
    status_->setText(tr("%n replaced.", nullptr, count));
}

bool PostEditor::settle() {
    if (!modified()) {
        return true;
    }
    const auto answer = QMessageBox::question(
        this, tr("Post Editor"), tr("Save the changes to %1?").arg(windowTitle()),
        QMessageBox::Save | QMessageBox::Discard | QMessageBox::Cancel, QMessageBox::Save);
    if (answer == QMessageBox::Cancel) {
        return false;
    }
    return answer == QMessageBox::Discard || save();
}

void PostEditor::reject() {
    if (settled_ || settle()) {
        QDialog::reject();
    }
}

void PostEditor::closeEvent(QCloseEvent* event) {
    if (settle()) {
        // QDialog::closeEvent calls reject(), which must not ask again (after Discard the text
        // still differs from the file).
        settled_ = true;
        event->accept();
        QDialog::closeEvent(event);
        settled_ = false;
    } else {
        event->ignore();
    }
}

} // namespace ocam::gui
