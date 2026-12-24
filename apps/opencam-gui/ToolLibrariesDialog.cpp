// SPDX-FileCopyrightText: OxCAM contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#include "ToolLibrariesDialog.hpp"

#include "AppStyle.hpp"
#include "FoldSection.hpp"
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
#include <QMenu>
#include <QMessageBox>
#include <QPushButton>
#include <QSignalBlocker>
#include <QSplitter>
#include <QTreeWidget>
#include <QVBoxLayout>
#include <algorithm>
#include <map>
#include <utility>

namespace ocam::gui {
namespace {

const QString kProjectKey = QStringLiteral("project");

QString fromPath(const std::filesystem::path& p) {
    return QString::fromStdU16String(p.u16string());
}

std::filesystem::path toPath(const QString& s) {
    return std::filesystem::path(s.toStdU16String());
}

// What a row of the list holds: the entry it belongs to (the project or a library file), and for
// a folder's row its path in the library.
constexpr int kKeyRole = Qt::UserRole;
constexpr int kFolderRole = Qt::UserRole + 1;

/// The folders of `lib` as rows: path and text ("name (tools in it)"), parents first.
std::vector<std::pair<QString, QString>> folderRows(const tooling::ToolLibrary& lib) {
    std::vector<std::pair<QString, QString>> rows;
    for (const std::string& path : lib.folders) {
        const auto count =
            std::count_if(lib.tools.begin(), lib.tools.end(), [&](const tooling::Tool& t) {
                return tooling::isInFolder(t.folder, path);
            });
        rows.emplace_back(QString::fromStdString(path),
                          QStringLiteral("%1 (%2)")
                              .arg(QString::fromStdString(tooling::folderName(path)))
                              .arg(count));
    }
    return rows;
}

/// The folder rows under `item`, as folderRows() gives them.
void shownFolderRows(const QTreeWidgetItem* item, std::vector<std::pair<QString, QString>>& rows) {
    for (int i = 0; i < item->childCount(); ++i) {
        const QTreeWidgetItem* child = item->child(i);
        rows.emplace_back(child->data(0, kFolderRole).toString(), child->text(0));
        shownFolderRows(child, rows);
    }
}

/// Puts the folders of `lib` under its row `entry`; true when the rows changed.
bool setFolderRows(QTreeWidgetItem* entry, const tooling::ToolLibrary& lib) {
    const auto rows = folderRows(lib);
    std::vector<std::pair<QString, QString>> shown;
    shownFolderRows(entry, shown);
    // By path: the library lists "A-B" before "A/B", the rows show a folder's own first.
    auto sorted = rows;
    std::sort(sorted.begin(), sorted.end());
    std::sort(shown.begin(), shown.end());
    if (sorted == shown) {
        return false;
    }
    qDeleteAll(entry->takeChildren());
    std::map<std::string, QTreeWidgetItem*> items;
    for (const auto& [path, text] : rows) { // a folder's parents come before it
        const auto parent = items.find(tooling::parentFolder(path.toStdString()));
        auto* item = new QTreeWidgetItem(parent == items.end() ? entry : parent->second, {text});
        item->setData(0, kKeyRole, entry->data(0, kKeyRole));
        item->setData(0, kFolderRole, path);
        item->setToolTip(0, path);
        item->setExpanded(true);
        items[path.toStdString()] = item;
    }
    return true;
}

/// The row of folder `path` under `item`; null when there is none.
QTreeWidgetItem* folderRow(QTreeWidgetItem* item, const QString& path) {
    for (int i = 0; i < item->childCount(); ++i) {
        QTreeWidgetItem* child = item->child(i);
        if (child->data(0, kFolderRole).toString() == path) {
            return child;
        }
        if (QTreeWidgetItem* found = folderRow(child, path)) {
            return found;
        }
    }
    return nullptr;
}

} // namespace

ToolLibrariesDialog::ToolLibrariesDialog(ProjectHooks project, QWidget* parent)
    : QDialog(parent), project_(std::move(project)) {
    setWindowTitle(tr("Tool Library"));
    resize(1420, 780);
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
    list_ = new QTreeWidget;
    list_->setObjectName(QStringLiteral("toolLibraryList"));
    list_->setHeaderHidden(true);
    list_->setIndentation(14);
    list_->setContextMenuPolicy(Qt::CustomContextMenu);
    list_->setToolTip(tr("The project's own tools, then your tool libraries (the default first), "
                         "each with its folders under it: a click on a folder shows its tools. "
                         "Tools copied from a library into the project are the project's: "
                         "the project keeps them wherever it is opened"));
    leftLayout->addWidget(list_, 1);
    // Under the list: first what adds a library to it, then what is done to the one selected.
    auto* create = new QPushButton(tr("New Library"));
    create->setToolTip(tr("Creates an empty tool library"));
    auto* addFile = new QPushButton(tr("Import"));
    addFile->setToolTip(tr("Takes a file by its type. A tool library file (*.ocamtools) you "
                           "already have, such as one on a shared drive, is added to this list; "
                           "the file stays where it is. The tools of a library exported from "
                           "Autodesk Fusion as JSON are added to the library shown, each file's "
                           "in a folder of the file's name"));
    createButton_ = create;
    addFileButton_ = addFile;
    renameButton_ = new QPushButton(tr("Rename"));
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
    leftLayout->addSpacing(6);
    leftLayout->addWidget(new Rule(left));
    leftLayout->addWidget(mutedCaption(tr("Selected library"), left));
    leftLayout->addLayout(row2);
    leftLayout->addWidget(removeButton_);
    left->setMinimumWidth(240);
    splitter->addWidget(left);

    // Right: the selected library's tools and holders.
    auto* right = new QWidget;
    editorArea_ = new QVBoxLayout(right);
    editorArea_->setContentsMargins(0, 0, 0, 0);
    placeholder_ = new QLabel(tr("Select a library on the left, or create one with New Library"));
    placeholder_->setAlignment(Qt::AlignCenter);
    placeholder_->setWordWrap(true);
    editorArea_->addWidget(placeholder_);
    splitter->addWidget(right);
    splitter->setStretchFactor(0, 0);
    splitter->setStretchFactor(1, 1);
    splitter->setSizes({250, 1150});

    // Bottom right: Select (when choosing a tool), then Close.
    // The library shown says how it stands at the start of this row (setEmbedded).
    auto* bottom = new QHBoxLayout;
    footer_ = bottom;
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
                project_.copy(tools, holders, editor_->selectedPreset());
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
        const QStringList files = QFileDialog::getOpenFileNames(
            this, tr("Import"), QString(),
            tr("Tool libraries (*.ocamtools *.json);;OxCAM tool libraries (*.ocamtools);;"
               "Tool libraries exported from Autodesk Fusion (*.json)"));
        QStringList libraries; // listed here
        QStringList exported;  // their tools go into the library shown
        for (const QString& file : files) {
            (file.endsWith(QStringLiteral(".json"), Qt::CaseInsensitive) ? exported : libraries)
                << file;
        }
        for (const QString& file : libraries) {
            ToolLibraries::add(toPath(file));
        }
        if (!libraries.isEmpty()) {
            reload();
            if (exported.isEmpty()) {
                selectKey(fromPath(toPath(libraries.last())));
            }
        }
        if (exported.isEmpty()) {
            return;
        }
        if (!editor_ || editorKey_.isEmpty() || editorKey_ == kProjectKey) {
            QMessageBox::information(this, tr("Import"),
                                     tr("The tools of a library exported from Autodesk Fusion go "
                                        "into one of your tool libraries. Select the library on "
                                        "the left (or make one with New Library), then "
                                        "import the file again."));
            return;
        }
        editor_->importAndReport(exported);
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
    connect(list_, &QTreeWidget::currentItemChanged, this,
            [this](QTreeWidgetItem* now, QTreeWidgetItem* before) {
                if (switching_) {
                    return;
                }
                const QString key = now ? now->data(0, kKeyRole).toString() : QString();
                const QString folder = now ? now->data(0, kFolderRole).toString() : QString();
                if (key != editorKey_) {
                    if (!leaveEntry()) {
                        // Cancelled: the library being edited stays selected.
                        const QSignalBlocker block(list_);
                        list_->setCurrentItem(before);
                        return;
                    }
                    showEntry(key);
                }
                if (editor_ && editorKey_ == key && key != kProjectKey) {
                    switching_ = true; // the row is selected already
                    editor_->setCurrentFolder(folder);
                    switching_ = false;
                }
                updateButtons();
            });
    // A library folded here stays folded when the list is filled again.
    connect(list_, &QTreeWidget::itemCollapsed, this, [this](QTreeWidgetItem* item) {
        if (!switching_ && !item->parent()) {
            folded_.insert(item->data(0, kKeyRole).toString());
        }
    });
    connect(list_, &QTreeWidget::itemExpanded, this, [this](QTreeWidgetItem* item) {
        if (!switching_ && !item->parent()) {
            folded_.remove(item->data(0, kKeyRole).toString());
        }
    });
    connect(list_, &QWidget::customContextMenuRequested, this, &ToolLibrariesDialog::showMenu);
    reload();
}

void ToolLibrariesDialog::showMenu(const QPoint& at) {
    const QTreeWidgetItem* item = list_->itemAt(at);
    QMenu menu(this);
    if (!item) {
        menu.addAction(createButton_->text(), createButton_, &QPushButton::click);
        menu.addAction(addFileButton_->text(), addFileButton_, &QPushButton::click);
    } else if (item == list_->currentItem() && editor_ && editorKey_ != kProjectKey &&
               item->data(0, kKeyRole).toString() == editorKey_) {
        // The press selected the row, so the library is shown, at this folder.
        editor_->fillFolderMenu(&menu);
        if (!item->parent()) {
            menu.addSeparator();
            menu.addAction(tr("Rename Library"), renameButton_, &QPushButton::click);
            menu.addAction(defaultButton_->text(), defaultButton_, &QPushButton::click);
            menu.addAction(removeButton_->text(), removeButton_, &QPushButton::click);
        }
    }
    if (!menu.isEmpty()) {
        menu.exec(list_->viewport()->mapToGlobal(at));
    }
}

QTreeWidgetItem* ToolLibrariesDialog::entryItem(const QString& key) const {
    for (int i = 0; i < list_->topLevelItemCount(); ++i) {
        if (!key.isEmpty() && list_->topLevelItem(i)->data(0, kKeyRole).toString() == key) {
            return list_->topLevelItem(i);
        }
    }
    return nullptr;
}

void ToolLibrariesDialog::syncFolders(bool reveal) {
    QTreeWidgetItem* entry = editor_ && editorKey_ != kProjectKey ? entryItem(editorKey_) : nullptr;
    if (!entry) {
        return;
    }
    const bool before = switching_;
    switching_ = true;
    if (setFolderRows(entry, editor_->library()) && !folded_.contains(editorKey_)) {
        entry->setExpanded(true);
    }
    QTreeWidgetItem* row = folderRow(entry, editor_->currentFolder());
    if (row && reveal) {
        // Shown from the editor (a new folder, an import): in sight here too.
        for (QTreeWidgetItem* up = row->parent(); up; up = up->parent()) {
            up->setExpanded(true);
        }
        folded_.remove(editorKey_);
    } else if (folded_.contains(editorKey_)) {
        row = nullptr; // folded away by the user: the library's own row stands for it
    }
    list_->setCurrentItem(row ? row : entry);
    switching_ = before;
    updateButtons();
}

void ToolLibrariesDialog::reload() {
    const QString current = currentKey();
    switching_ = true;
    list_->clear();
    if (project_.tools) {
        const tooling::ToolLibrary tools =
            editorKey_ == kProjectKey && editor_ ? editor_->library() : project_.tools();
        auto* item = new QTreeWidgetItem(list_, {tr("This project — %n tool(s)", nullptr,
                                                    static_cast<int>(tools.tools.size()))});
        item->setData(0, kKeyRole, kProjectKey);
        item->setToolTip(0, tr("The tools of the open project: the ones its operations can use"));
        QFont italic = item->font(0);
        italic.setItalic(true);
        item->setFont(0, italic);
    }
    std::vector<std::string> problems;
    for (const auto& entry : ToolLibraries::load(&problems)) {
        auto* item = new QTreeWidgetItem(
            list_,
            {tr("%1 — %n tool(s)%2", nullptr, static_cast<int>(entry.library.tools.size()))
                 .arg(QString::fromStdString(entry.library.name.empty() ? std::string("(unnamed)")
                                                                        : entry.library.name),
                      entry.isDefault ? tr("  (default)") : QString())});
        item->setData(0, kKeyRole, fromPath(entry.file));
        item->setToolTip(0, fromPath(entry.file));
        if (entry.isDefault) {
            QFont boldFont = item->font(0);
            boldFont.setBold(true);
            item->setFont(0, boldFont);
        }
        setFolderRows(item, entry.library);
        item->setExpanded(!folded_.contains(fromPath(entry.file)));
    }
    for (const auto& problem : problems) {
        auto* item = new QTreeWidgetItem(list_, {QString::fromStdString(problem)});
        item->setForeground(0, QColor(200, 60, 40));
        item->setFlags(Qt::NoItemFlags);
    }
    if (QTreeWidgetItem* wanted = entryItem(!editorKey_.isEmpty() ? editorKey_ : current)) {
        list_->setCurrentItem(wanted);
    }
    switching_ = false;
    syncFolders(false); // the shown library's folders as they are being edited
    updateButtons();
}

QString ToolLibrariesDialog::currentKey() const {
    const QTreeWidgetItem* item = list_->currentItem();
    return item ? item->data(0, kKeyRole).toString() : QString();
}

void ToolLibrariesDialog::selectKey(const QString& key) {
    if (QTreeWidgetItem* item = entryItem(key)) {
        list_->setCurrentItem(item); // shows it (currentItemChanged)
        if (editorKey_ != key && currentKey() == key) {
            showEntry(key); // was current already, with nothing shown
        }
    }
}

void ToolLibrariesDialog::selectProject() {
    selectKey(kProjectKey);
}

void ToolLibrariesDialog::selectTool(const Uuid& tool, const std::optional<Uuid>& preset) {
    if (editor_ && editor_->showTool(tool) && preset) {
        editor_->selectPreset(*preset);
    }
}

void ToolLibrariesDialog::selectLibrary(const std::optional<std::filesystem::path>& file) {
    const std::optional<std::filesystem::path> target = file ? file : ToolLibraries::defaultFile();
    if (target && entryItem(fromPath(*target))) {
        selectKey(fromPath(*target));
        return;
    }
    // Not listed: the first library, else the project.
    for (int i = 0; i < list_->topLevelItemCount(); ++i) {
        const QString key = list_->topLevelItem(i)->data(0, kKeyRole).toString();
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
        // A tool's holder may come from a library: copied into the project's tools, which are
        // applied with the rest of the edits (one undo step).
        shown->setLibraryHolders([] {
            std::vector<tooling::ToolLibrary> libraries;
            for (auto& entry : ToolLibraries::load()) {
                libraries.push_back(std::move(entry.library));
            }
            return libraries;
        });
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
                    copy(tools, holders, std::nullopt);
                    reload(); // the project's count
                });
        }
    }
    shown->setEmbedded(footer_, true);
    editorArea_->addWidget(shown, 1);
    shown->show();
    placeholder_->setVisible(false);
    editor_ = shown;
    editorKey_ = key;
    // The library's folders are rows of the list here: they follow what the editor does.
    connect(shown, &ToolLibraryDialog::foldersChanged, this, [this] { syncFolders(false); });
    connect(shown, &ToolLibraryDialog::currentFolderChanged, this, [this] {
        if (!switching_) {
            syncFolders(true);
        }
    });
    // Later: a row of the list may be what is being clicked now.
    QMetaObject::invokeMethod(this, [this] { syncFolders(false); }, Qt::QueuedConnection);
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
