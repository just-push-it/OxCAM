// SPDX-FileCopyrightText: OxCAM contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#include "ToolLibrariesDialog.hpp"

#include "AppStyle.hpp"
#include "ToolLibraries.hpp"
#include "ToolLibraryDialog.hpp"

#include <ocam/document/Commands.hpp>
#include <ocam/foundation/Error.hpp>

#include <QColor>
#include <QFileDialog>
#include <QFont>
#include <QHBoxLayout>
#include <QInputDialog>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QMessageBox>
#include <QPushButton>
#include <QSignalBlocker>
#include <QSplitter>
#include <QVBoxLayout>

namespace ocam::gui {
namespace {

const QString kProjectKey = QStringLiteral("project");

QString fromPath(const std::filesystem::path& p) {
    return QString::fromStdU16String(p.u16string());
}

std::filesystem::path toPath(const QString& s) {
    return std::filesystem::path(s.toStdU16String());
}

} // namespace

ToolLibrariesDialog::ToolLibrariesDialog(ProjectHooks project, QWidget* parent)
    : QDialog(parent), project_(std::move(project)) {
    setWindowTitle(tr("Tool Library"));
    resize(1380, 760);
    auto* layout = new QVBoxLayout(this);
    auto* splitter = new QSplitter(this);
    layout->addWidget(splitter, 1);

    // Left: the libraries and what can be done with them.
    auto* left = new QWidget;
    auto* leftLayout = new QVBoxLayout(left);
    leftLayout->setContentsMargins(0, 0, 0, 0);
    auto* heading = new QLabel(tr("Libraries"));
    QFont bold = heading->font();
    bold.setBold(true);
    heading->setFont(bold);
    leftLayout->addWidget(heading);
    list_ = new QListWidget;
    list_->setObjectName(QStringLiteral("toolLibraryList"));
    list_->setToolTip(tr("The project's own tools, then your tool libraries (the default first). "
                         "Tools copied from a library into the project are the project's: "
                         "the project keeps them wherever it is opened"));
    leftLayout->addWidget(list_, 1);
    auto* create = new QPushButton(tr("New..."));
    create->setToolTip(tr("Creates an empty tool library"));
    auto* addFile = new QPushButton(tr("Add File..."));
    addFile->setToolTip(tr("Lists a tool library file kept elsewhere"));
    renameButton_ = new QPushButton(tr("Rename..."));
    renameButton_->setToolTip(tr("Changes the library's name (the file keeps its name)"));
    defaultButton_ = new QPushButton(tr("Make Default"));
    defaultButton_->setToolTip(tr("The default library is listed first and opens first"));
    removeButton_ = new QPushButton(tr("Remove From List"));
    removeButton_->setToolTip(tr("Takes the library off the list; the file is kept"));
    auto* row1 = new QHBoxLayout;
    row1->addWidget(create);
    row1->addWidget(addFile);
    auto* row2 = new QHBoxLayout;
    row2->addWidget(renameButton_);
    row2->addWidget(defaultButton_);
    leftLayout->addLayout(row1);
    leftLayout->addLayout(row2);
    leftLayout->addWidget(removeButton_);
    splitter->addWidget(left);

    // Right: the selected library's tools and holders.
    auto* right = new QWidget;
    editorArea_ = new QVBoxLayout(right);
    editorArea_->setContentsMargins(0, 0, 0, 0);
    placeholder_ = new QLabel(tr("Select a library on the left, or create one with New..."));
    placeholder_->setAlignment(Qt::AlignCenter);
    placeholder_->setWordWrap(true);
    editorArea_->addWidget(placeholder_);
    splitter->addWidget(right);
    splitter->setStretchFactor(0, 0);
    splitter->setStretchFactor(1, 1);
    splitter->setSizes({260, 1100});

    // Bottom right: Select (when choosing a tool), then Close.
    auto* bottom = new QHBoxLayout;
    bottom->addStretch(1);
    if (project_.choose && project_.copy) {
        selectButton_ = new QPushButton(tr("Select"));
        selectButton_->setObjectName(QStringLiteral("toolLibrarySelect"));
        selectButton_->setToolTip(tr("Uses the selected tool for the operation"));
        setPrimaryButton(selectButton_);
        selectButton_->setDefault(true); // the tool editor keeps Enter to itself
        bottom->addWidget(selectButton_);
        connect(selectButton_, &QPushButton::clicked, this, [this] {
            if (!editor_ || editorKey_ == kProjectKey) {
                return;
            }
            const auto [tools, holders] = editor_->selectedTools();
            if (!tools.empty()) {
                project_.copy(tools, holders);
                reload(); // the project's count
            }
        });
    }
    auto* close = new QPushButton(tr("Close"));
    bottom->addWidget(close);
    layout->addLayout(bottom);
    connect(close, &QPushButton::clicked, this, &QDialog::reject);

    connect(create, &QPushButton::clicked, this, [this] {
        bool ok = false;
        const QString name = QInputDialog::getText(this, tr("New Tool Library"), tr("Name:"),
                                                   QLineEdit::Normal, QString(), &ok)
                                 .trimmed();
        if (!ok || name.isEmpty() || !leaveEntry()) {
            return;
        }
        try {
            const std::filesystem::path file = ToolLibraries::create(name.toStdString());
            editorKey_.clear(); // left
            reload();
            selectKey(fromPath(file));
        } catch (const Error& e) {
            QMessageBox::warning(this, tr("New Tool Library"), QString::fromUtf8(e.what()));
            reload();
        }
    });
    connect(addFile, &QPushButton::clicked, this, [this] {
        const QString file = QFileDialog::getOpenFileName(this, tr("Add Tool Library"), QString(),
                                                          tr("OxCAM tool libraries (*.ocamtools)"));
        if (file.isEmpty()) {
            return;
        }
        ToolLibraries::add(toPath(file));
        reload();
        selectKey(fromPath(toPath(file)));
    });
    connect(renameButton_, &QPushButton::clicked, this, [this] {
        const auto file = selectedFile();
        if (file.empty() || !leaveEntry()) {
            return;
        }
        editorKey_.clear(); // shown again from the file below
        try {
            const tooling::ToolLibrary lib = tooling::loadToolLibrary(file);
            bool ok = false;
            const QString name =
                QInputDialog::getText(this, tr("Rename Tool Library"), tr("Name:"),
                                      QLineEdit::Normal, QString::fromStdString(lib.name), &ok)
                    .trimmed();
            if (ok && !name.isEmpty() && name.toStdString() != lib.name) {
                document::commands::runLibrary(file, "toollib.set",
                                               Json{{"name", name.toStdString()}});
            }
        } catch (const Error& e) {
            QMessageBox::warning(this, tr("Rename Tool Library"), QString::fromUtf8(e.what()));
        }
        reload();
        showEntry(currentKey());
    });
    connect(defaultButton_, &QPushButton::clicked, this, [this] {
        const auto file = selectedFile();
        if (!file.empty()) {
            ToolLibraries::setDefaultFile(file);
            reload();
        }
    });
    connect(removeButton_, &QPushButton::clicked, this, [this] {
        const auto file = selectedFile();
        if (file.empty() || !leaveEntry()) {
            return;
        }
        editorKey_.clear();
        ToolLibraries::remove(file);
        reload();
        showEntry(currentKey());
    });
    connect(list_, &QListWidget::currentItemChanged, this,
            [this](QListWidgetItem* now, QListWidgetItem* before) {
                if (switching_) {
                    return;
                }
                const QString key = now ? now->data(Qt::UserRole).toString() : QString();
                if (key == editorKey_) {
                    updateButtons();
                    return;
                }
                if (!leaveEntry()) {
                    // Cancelled: the library being edited stays selected.
                    const QSignalBlocker block(list_);
                    list_->setCurrentItem(before);
                    return;
                }
                showEntry(key);
                updateButtons();
            });
    reload();
}

void ToolLibrariesDialog::reload() {
    const QString current = currentKey();
    switching_ = true;
    list_->clear();
    if (project_.tools) {
        const tooling::ToolLibrary tools =
            editorKey_ == kProjectKey && editor_ ? editor_->library() : project_.tools();
        auto* item = new QListWidgetItem(
            tr("This project — %n tool(s)", nullptr, static_cast<int>(tools.tools.size())), list_);
        item->setData(Qt::UserRole, kProjectKey);
        item->setToolTip(tr("The tools of the open project: the ones its operations can use"));
        QFont italic = item->font();
        italic.setItalic(true);
        item->setFont(italic);
    }
    std::vector<std::string> problems;
    for (const auto& entry : ToolLibraries::load(&problems)) {
        auto* item = new QListWidgetItem(
            tr("%1 — %n tool(s)%2", nullptr, static_cast<int>(entry.library.tools.size()))
                .arg(QString::fromStdString(entry.library.name.empty() ? std::string("(unnamed)")
                                                                       : entry.library.name),
                     entry.isDefault ? tr("  (default)") : QString()),
            list_);
        item->setData(Qt::UserRole, fromPath(entry.file));
        item->setToolTip(fromPath(entry.file));
        if (entry.isDefault) {
            QFont boldFont = item->font();
            boldFont.setBold(true);
            item->setFont(boldFont);
        }
    }
    for (const auto& problem : problems) {
        auto* item = new QListWidgetItem(QString::fromStdString(problem), list_);
        item->setForeground(QColor(200, 60, 40));
        item->setFlags(Qt::NoItemFlags);
    }
    const QString wanted = !editorKey_.isEmpty() ? editorKey_ : current;
    for (int i = 0; i < list_->count(); ++i) {
        if (!wanted.isEmpty() && list_->item(i)->data(Qt::UserRole).toString() == wanted) {
            list_->setCurrentRow(i);
        }
    }
    switching_ = false;
    updateButtons();
}

QString ToolLibrariesDialog::currentKey() const {
    const QListWidgetItem* item = list_->currentItem();
    return item ? item->data(Qt::UserRole).toString() : QString();
}

void ToolLibrariesDialog::selectKey(const QString& key) {
    for (int i = 0; i < list_->count(); ++i) {
        if (list_->item(i)->data(Qt::UserRole).toString() == key) {
            list_->setCurrentRow(i); // shows it (currentItemChanged)
            if (editorKey_ != key && currentKey() == key) {
                showEntry(key); // was current already, with nothing shown
            }
            return;
        }
    }
}

void ToolLibrariesDialog::selectProject() {
    selectKey(kProjectKey);
}

void ToolLibrariesDialog::selectLibrary(const std::optional<std::filesystem::path>& file) {
    const std::optional<std::filesystem::path> target = file ? file : ToolLibraries::defaultFile();
    if (target) {
        const QString key = fromPath(*target);
        for (int i = 0; i < list_->count(); ++i) {
            if (list_->item(i)->data(Qt::UserRole).toString() == key) {
                selectKey(key);
                return;
            }
        }
    }
    // Not listed: the first library, else the project.
    for (int i = 0; i < list_->count(); ++i) {
        const QString key = list_->item(i)->data(Qt::UserRole).toString();
        if (!key.isEmpty() && key != kProjectKey) {
            selectKey(key);
            return;
        }
    }
    selectProject();
}

void ToolLibrariesDialog::showEntry(const QString& key) {
    if (editor_) {
        editor_->hide();
        editor_->deleteLater();
        editor_ = nullptr;
    }
    editorKey_.clear();
    placeholder_->setVisible(true);
    updateButtons();
    if (key.isEmpty()) {
        return;
    }
    ToolLibraryDialog* shown = nullptr;
    if (key == kProjectKey) {
        if (!project_.tools) {
            return;
        }
        projectShown_ = project_.tools();
        shown = new ToolLibraryDialog(projectShown_, ToolLibraryDialog::Mode::ProjectTools, this);
    } else {
        const std::filesystem::path file = toPath(key);
        tooling::ToolLibrary lib;
        lib.name = tr("My tools").toStdString();
        try {
            if (std::filesystem::exists(file)) {
                lib = tooling::loadToolLibrary(file);
            }
        } catch (const Error& e) {
            placeholder_->setText(QString::fromUtf8(e.what()));
            return;
        }
        shown = new ToolLibraryDialog(lib, ToolLibraryDialog::Mode::LibraryFile, this);
        shown->setFile(file);
        if (project_.copy && !project_.choose) {
            auto copy = project_.copy;
            shown->setAddToProjectHandler(
                [this, copy](const std::vector<tooling::Tool>& tools,
                             const std::vector<tooling::Holder>& holders) {
                    copy(tools, holders);
                    reload(); // the project's count
                });
        }
    }
    shown->setEmbedded();
    editorArea_->addWidget(shown, 1);
    shown->show();
    placeholder_->setVisible(false);
    editor_ = shown;
    editorKey_ = key;
    updateButtons();
}

bool ToolLibrariesDialog::leaveEntry() {
    if (!editor_) {
        return true;
    }
    if (!editor_->finishEditing()) {
        return false;
    }
    if (editorKey_ == kProjectKey) {
        const tooling::ToolLibrary& edited = editor_->library();
        if (!(edited == projectShown_) && project_.apply) {
            if (!edited.validate().empty()) {
                const auto answer = QMessageBox::question(
                    this, windowTitle(),
                    tr("The project's tool list has problems (see the bottom of the list). "
                       "Apply the changes anyway?"),
                    QMessageBox::Apply | QMessageBox::Discard | QMessageBox::Cancel,
                    QMessageBox::Cancel);
                if (answer == QMessageBox::Cancel) {
                    return false;
                }
                if (answer == QMessageBox::Discard) {
                    projectShown_ = edited; // nothing to apply
                    return true;
                }
            }
            if (!project_.apply(edited)) {
                return false;
            }
            projectShown_ = edited;
        }
    } else if (editor_->file() && fromPath(*editor_->file()) != editorKey_) {
        ToolLibraries::add(*editor_->file()); // saved under a new name
    }
    return true;
}

void ToolLibrariesDialog::reject() {
    if (!leaveEntry()) {
        return;
    }
    QDialog::reject();
}

std::filesystem::path ToolLibrariesDialog::selectedFile() const {
    const QString key = currentKey();
    if (key.isEmpty() || key == kProjectKey) {
        return {};
    }
    return toPath(key);
}

void ToolLibrariesDialog::updateButtons() {
    const bool file = !selectedFile().empty();
    for (QPushButton* b : {renameButton_, defaultButton_, removeButton_}) {
        b->setEnabled(file);
    }
    if (selectButton_) {
        // A library's tools are chosen from; the project's own are picked in the operation.
        selectButton_->setEnabled(editor_ && !editorKey_.isEmpty() && editorKey_ != kProjectKey);
    }
}

} // namespace ocam::gui
