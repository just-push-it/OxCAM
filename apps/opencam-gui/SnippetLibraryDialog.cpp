// SPDX-FileCopyrightText: OxCAM contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#include "SnippetLibraryDialog.hpp"

#include "SnippetLibrary.hpp"

#include <ocam/document/Snippets.hpp>
#include <ocam/foundation/Error.hpp>
#include <ocam/foundation/Json.hpp>

#include <QCheckBox>
#include <QDialogButtonBox>
#include <QFileDialog>
#include <QFontDatabase>
#include <QFormLayout>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QMessageBox>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QSplitter>
#include <QTableWidget>
#include <QVBoxLayout>
#include <algorithm>

namespace ocam::gui {
namespace {

QString qs(const std::string& s) {
    return QString::fromStdString(s);
}
std::string ss(const QString& s) {
    return s.toStdString();
}

enum Column { Key, Label, Number, Default };

} // namespace

SnippetLibraryDialog::SnippetLibraryDialog(Mode mode, QWidget* parent)
    : QDialog(parent), mode_(mode) {
    setObjectName(QStringLiteral("snippetLibraryDialog"));
    setWindowTitle(mode == Mode::Choose ? tr("Insert From Snippet") : tr("Snippet Library"));
    resize(900, 560);

    auto* root = new QVBoxLayout(this);
    auto* intro = new QLabel(
        tr("G-code templates for G-code inserts. An insert copies the snippet into the project, "
           "so the project posts the same on another computer. {name} in the G-code is "
           "replaced by the parameter of that key; other braces are written as they are. The "
           "text is written to the program exactly as it is here: check it against your "
           "machine's manual."));
    intro->setWordWrap(true);
    root->addWidget(intro);

    auto* split = new QSplitter;
    root->addWidget(split, 1);

    auto* left = new QWidget;
    auto* leftLayout = new QVBoxLayout(left);
    leftLayout->setContentsMargins(0, 0, 0, 0);
    list_ = new QListWidget;
    list_->setObjectName(QStringLiteral("snippetList"));
    leftLayout->addWidget(list_, 1);
    problems_ = new QLabel;
    problems_->setWordWrap(true);
    problems_->hide();
    leftLayout->addWidget(problems_);
    auto* listButtons = new QHBoxLayout;
    auto* add = new QPushButton(tr("New"));
    duplicate_ = new QPushButton(tr("Duplicate"));
    delete_ = new QPushButton(tr("Delete"));
    listButtons->addWidget(add);
    listButtons->addWidget(duplicate_);
    listButtons->addWidget(delete_);
    leftLayout->addLayout(listButtons);
    auto* fileButtons = new QHBoxLayout;
    auto* import = new QPushButton(tr("Import…"));
    export_ = new QPushButton(tr("Export…"));
    fileButtons->addWidget(import);
    fileButtons->addWidget(export_);
    leftLayout->addLayout(fileButtons);
    split->addWidget(left);

    auto* right = new QWidget;
    auto* form = new QFormLayout(right);
    name_ = new QLineEdit;
    name_->setObjectName(QStringLiteral("snippetName"));
    form->addRow(tr("Name"), name_);
    description_ = new QLineEdit;
    description_->setToolTip(tr("What the snippet does, shown when one is chosen"));
    form->addRow(tr("Description"), description_);
    machineSpecific_ = new QCheckBox(tr("For one machine or control"));
    machineSpecific_->setToolTip(
        tr("Its codes are not common to Fanuc-style controls: shown with a warning to check it "
           "against the machine"));
    form->addRow(QString(), machineSpecific_);
    text_ = new QPlainTextEdit;
    text_->setObjectName(QStringLiteral("snippetText"));
    text_->setFont(QFontDatabase::systemFont(QFontDatabase::FixedFont));
    text_->setLineWrapMode(QPlainTextEdit::NoWrap);
    text_->setToolTip(tr("The G-code, one block per line, written as it is with each {key} "
                         "replaced by its parameter's value"));
    form->addRow(tr("G-code"), text_);
    parameters_ = new QTableWidget(0, 4);
    parameters_->setObjectName(QStringLiteral("snippetParameters"));
    parameters_->setHorizontalHeaderLabels({tr("Key"), tr("Label"), tr("Number"), tr("Default")});
    parameters_->horizontalHeader()->setStretchLastSection(true);
    parameters_->verticalHeader()->hide();
    parameters_->setMaximumHeight(150);
    parameters_->setToolTip(
        tr("The values an insert sets: {key} in the G-code is replaced by the value; a number "
           "is checked as one"));
    form->addRow(tr("Parameters"), parameters_);
    auto* paramButtons = new QHBoxLayout;
    auto* addParam = new QPushButton(tr("Add Parameter"));
    auto* removeParam = new QPushButton(tr("Remove Parameter"));
    paramButtons->addWidget(addParam);
    paramButtons->addWidget(removeParam);
    paramButtons->addStretch();
    form->addRow(QString(), paramButtons);
    save_ = new QPushButton(tr("Save"));
    save_->setObjectName(QStringLiteral("snippetSave"));
    form->addRow(QString(), save_);
    split->addWidget(right);
    split->setStretchFactor(1, 1);

    auto* buttons = new QDialogButtonBox(QDialogButtonBox::Close);
    if (mode_ == Mode::Choose) {
        insert_ = buttons->addButton(tr("Insert"), QDialogButtonBox::AcceptRole);
        insert_->setDefault(true);
        buttons->button(QDialogButtonBox::Close)->setText(tr("Cancel"));
    }
    root->addWidget(buttons);

    connect(list_, &QListWidget::currentRowChanged, this, [this](int row) {
        if (loading_ || row == current_) {
            return;
        }
        if (!settleEdits()) {
            const QSignalBlocker block(list_);
            list_->setCurrentRow(current_);
            return;
        }
        // Saving reloads the list, which may sort the snippets differently: the row the user
        // went to is the current one again, found by its id.
        showSnippet(list_->currentRow());
    });
    connect(name_, &QLineEdit::textEdited, this, &SnippetLibraryDialog::markEdited);
    connect(description_, &QLineEdit::textEdited, this, &SnippetLibraryDialog::markEdited);
    connect(machineSpecific_, &QCheckBox::toggled, this, &SnippetLibraryDialog::markEdited);
    connect(text_, &QPlainTextEdit::textChanged, this, &SnippetLibraryDialog::markEdited);
    connect(parameters_, &QTableWidget::itemChanged, this, &SnippetLibraryDialog::markEdited);
    connect(addParam, &QPushButton::clicked, this, [this] {
        addParameterRow({});
        markEdited();
    });
    connect(removeParam, &QPushButton::clicked, this, [this] {
        if (const int row = parameters_->currentRow(); row >= 0) {
            parameters_->removeRow(row);
            markEdited();
        }
    });
    connect(save_, &QPushButton::clicked, this, [this] { (void)saveEdited(); });
    connect(add, &QPushButton::clicked, this, [this] {
        document::Snippet s;
        s.name = ss(tr("New snippet"));
        s.text = "M01";
        addNew(s);
    });
    connect(duplicate_, &QPushButton::clicked, this, &SnippetLibraryDialog::duplicate);
    connect(delete_, &QPushButton::clicked, this, &SnippetLibraryDialog::removeSelected);
    connect(import, &QPushButton::clicked, this, &SnippetLibraryDialog::importFile);
    connect(export_, &QPushButton::clicked, this, &SnippetLibraryDialog::exportFile);
    connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::reject);
    connect(buttons, &QDialogButtonBox::accepted, this, [this] {
        if (current_ < 0 || !settleEdits()) {
            return;
        }
        chosen_ = snippets_[static_cast<std::size_t>(current_)];
        accept();
    });
    connect(list_, &QListWidget::itemDoubleClicked, this, [this, buttons] {
        if (mode_ == Mode::Choose) {
            emit buttons->accepted();
        }
    });

    reload();
}

void SnippetLibraryDialog::reload(const std::string& select) {
    std::vector<std::string> problems;
    snippets_ = SnippetLibrary::load(&problems);
    problems_->setVisible(!problems.empty());
    QStringList lines;
    for (const std::string& p : problems) {
        lines << qs(p);
    }
    problems_->setText(tr("Not loaded:") + QLatin1Char('\n') + lines.join(QLatin1Char('\n')));
    loading_ = true;
    list_->clear();
    int row = snippets_.empty() ? -1 : 0;
    for (std::size_t i = 0; i < snippets_.size(); ++i) {
        const document::Snippet& s = snippets_[i];
        auto* item = new QListWidgetItem(
            s.machineSpecific ? tr("%1 (for one machine)").arg(qs(s.name)) : qs(s.name));
        item->setToolTip(qs(s.description));
        list_->addItem(item);
        if (s.id == select) {
            row = static_cast<int>(i);
        }
    }
    // Still loading: the row's change is not a move of the user's that settles edits.
    list_->setCurrentRow(row);
    loading_ = false;
    showSnippet(row);
}

void SnippetLibraryDialog::reject() {
    // Close, Cancel and Escape: unsaved edits are saved or dropped first, or the dialog stays.
    if (!settleEdits()) {
        return;
    }
    QDialog::reject();
}

void SnippetLibraryDialog::showSnippet(int row) {
    loading_ = true;
    current_ = row;
    const bool any = row >= 0 && row < static_cast<int>(snippets_.size());
    const document::Snippet s =
        any ? snippets_[static_cast<std::size_t>(row)] : document::Snippet{};
    name_->setText(qs(s.name));
    description_->setText(qs(s.description));
    machineSpecific_->setChecked(s.machineSpecific);
    text_->setPlainText(qs(s.text));
    parameters_->setRowCount(0);
    for (const document::SnippetParameter& p : s.parameters) {
        addParameterRow(p);
    }
    for (QWidget* w : std::initializer_list<QWidget*>{name_, description_, machineSpecific_, text_,
                                                      parameters_, duplicate_, delete_, export_}) {
        w->setEnabled(any);
    }
    if (insert_) {
        insert_->setEnabled(any);
    }
    dirty_ = false;
    save_->setEnabled(false);
    loading_ = false;
}

void SnippetLibraryDialog::addParameterRow(const document::SnippetParameter& p) {
    const bool was = loading_;
    loading_ = true;
    const int row = parameters_->rowCount();
    parameters_->insertRow(row);
    parameters_->setItem(row, Key, new QTableWidgetItem(qs(p.key)));
    parameters_->setItem(row, Label, new QTableWidgetItem(qs(p.label)));
    auto* number = new QTableWidgetItem;
    number->setFlags(Qt::ItemIsUserCheckable | Qt::ItemIsEnabled | Qt::ItemIsSelectable);
    number->setCheckState(p.number ? Qt::Checked : Qt::Unchecked);
    parameters_->setItem(row, Number, number);
    parameters_->setItem(row, Default, new QTableWidgetItem(qs(p.defaultValue)));
    loading_ = was;
}

void SnippetLibraryDialog::markEdited() {
    if (loading_ || current_ < 0) {
        return;
    }
    dirty_ = true;
    save_->setEnabled(true);
}

document::Snippet SnippetLibraryDialog::edited() const {
    document::Snippet s;
    if (current_ >= 0) {
        s = snippets_[static_cast<std::size_t>(current_)];
    }
    s.name = ss(name_->text().trimmed());
    s.description = ss(description_->text().trimmed());
    s.machineSpecific = machineSpecific_->isChecked();
    s.text = ss(text_->toPlainText());
    s.parameters.clear();
    for (int r = 0; r < parameters_->rowCount(); ++r) {
        const auto text = [&](int c) {
            const QTableWidgetItem* item = parameters_->item(r, c);
            return item ? ss(item->text().trimmed()) : std::string();
        };
        document::SnippetParameter p;
        p.key = text(Key);
        p.label = text(Label);
        const QTableWidgetItem* number = parameters_->item(r, Number);
        p.number = number && number->checkState() == Qt::Checked;
        p.defaultValue = text(Default);
        s.parameters.push_back(std::move(p));
    }
    return s;
}

bool SnippetLibraryDialog::saveEdited() {
    if (current_ < 0) {
        return true;
    }
    const document::Snippet s = edited();
    try {
        SnippetLibrary::save(s);
    } catch (const Error& e) {
        QMessageBox::warning(this, tr("Snippet Library"),
                             tr("The snippet was not saved: %1").arg(qs(e.what())));
        return false;
    }
    dirty_ = false;
    reload(s.id);
    return true;
}

bool SnippetLibraryDialog::settleEdits() {
    if (!dirty_) {
        return true;
    }
    const auto answer = QMessageBox::question(
        this, tr("Snippet Library"), tr("Save the changes to '%1'?").arg(name_->text()),
        QMessageBox::Save | QMessageBox::Discard | QMessageBox::Cancel, QMessageBox::Save);
    if (answer == QMessageBox::Cancel) {
        return false;
    }
    if (answer == QMessageBox::Save) {
        const int row = list_->currentRow();
        const std::string id = row >= 0 && row < static_cast<int>(snippets_.size())
                                   ? snippets_[static_cast<std::size_t>(row)].id
                                   : std::string();
        if (!saveEdited()) {
            return false;
        }
        // Saving reloads the list: stay where the user was going.
        for (std::size_t i = 0; i < snippets_.size(); ++i) {
            if (snippets_[i].id == id) {
                const QSignalBlocker block(list_);
                list_->setCurrentRow(static_cast<int>(i));
            }
        }
        return true;
    }
    dirty_ = false;
    return true;
}

void SnippetLibraryDialog::addNew(const document::Snippet& snippet) {
    if (!settleEdits()) {
        return;
    }
    document::Snippet s = snippet;
    s.id = document::snippetIdFor(s.name, snippets_);
    try {
        SnippetLibrary::save(s);
    } catch (const Error& e) {
        QMessageBox::warning(this, tr("Snippet Library"),
                             tr("The snippet was not saved: %1").arg(qs(e.what())));
        return;
    }
    reload(s.id);
    name_->setFocus();
    name_->selectAll();
}

void SnippetLibraryDialog::duplicate() {
    if (current_ < 0 || !settleEdits()) {
        return;
    }
    document::Snippet s = snippets_[static_cast<std::size_t>(current_)];
    s.name = ss(tr("%1 copy").arg(qs(s.name)));
    addNew(s);
}

void SnippetLibraryDialog::removeSelected() {
    if (current_ < 0) {
        return;
    }
    const document::Snippet& s = snippets_[static_cast<std::size_t>(current_)];
    if (QMessageBox::question(
            this, tr("Snippet Library"),
            tr("Delete '%1' from the library? Projects keep their own copy.").arg(qs(s.name))) !=
        QMessageBox::Yes) {
        return;
    }
    try {
        SnippetLibrary::remove(s.id);
    } catch (const Error& e) {
        QMessageBox::warning(this, tr("Snippet Library"),
                             tr("The snippet was not deleted: %1").arg(qs(e.what())));
        return;
    }
    dirty_ = false;
    reload();
}

void SnippetLibraryDialog::importFile() {
    const QString file = QFileDialog::getOpenFileName(this, tr("Import Snippet"), QString(),
                                                      tr("Snippet files (*.json)"));
    if (file.isEmpty()) {
        return;
    }
    try {
        const std::filesystem::path path(file.toStdU16String());
        const std::u8string name = path.filename().u8string();
        const std::string source(name.begin(), name.end());
        document::Snippet s =
            document::snippetFromJson(parseJson(readFileBytes(path), source), source);
        addNew(s);
    } catch (const Error& e) {
        QMessageBox::warning(this, tr("Import Snippet"), qs(e.what()));
    }
}

void SnippetLibraryDialog::exportFile() {
    if (current_ < 0 || !settleEdits()) {
        return;
    }
    const document::Snippet& s = snippets_[static_cast<std::size_t>(current_)];
    const QString file =
        QFileDialog::getSaveFileName(this, tr("Export Snippet"), qs(s.id) + QStringLiteral(".json"),
                                     tr("Snippet files (*.json)"));
    if (file.isEmpty()) {
        return;
    }
    try {
        writeFileAtomic(std::filesystem::path(file.toStdU16String()),
                        dumpJson(document::snippetFileJson(s)));
    } catch (const Error& e) {
        QMessageBox::warning(this, tr("Export Snippet"), qs(e.what()));
    }
}

} // namespace ocam::gui
