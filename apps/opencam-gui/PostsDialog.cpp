// SPDX-FileCopyrightText: OxCAM contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#include "PostsDialog.hpp"

#include "MachineLibrary.hpp"
#include "PostChoices.hpp"
#include "PostEditor.hpp"
#include "PostLibrary.hpp"
#include "PostOptionsForm.hpp"

#include <ocam/document/PostSetup.hpp>
#include <ocam/foundation/Error.hpp>
#include <ocam/foundation/Json.hpp>
#include <ocam/foundation/Units.hpp>

#include <QApplication>
#include <QComboBox>
#include <QDateTime>
#include <QDesktopServices>
#include <QDialogButtonBox>
#include <QDir>
#include <QFileDialog>
#include <QFileInfo>
#include <QFileSystemWatcher>
#include <QFormLayout>
#include <QGroupBox>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QLabel>
#include <QLineEdit>
#include <QLocale>
#include <QMessageBox>
#include <QPushButton>
#include <QRadioButton>
#include <QRegularExpression>
#include <QScrollArea>
#include <QSignalBlocker>
#include <QSplitter>
#include <QTextBrowser>
#include <QTimer>
#include <QTreeWidget>
#include <QTreeWidgetItemIterator>
#include <QUrl>
#include <QVBoxLayout>
#include <algorithm>
#include <cmath>
#include <utility>

namespace ocam::gui {

namespace {

constexpr int kKeyRole = Qt::UserRole;

QString qs(const std::string& s) {
    return QString::fromStdString(s);
}

std::string ss(const QString& s) {
    return s.toStdString();
}

QString pathText(const std::filesystem::path& path) {
    return QString::fromStdU16String(path.u16string());
}

std::filesystem::path toPath(const QString& text) {
    return std::filesystem::path(text.toStdU16String());
}

std::string fileName(const std::filesystem::path& path) {
    const std::u8string name = path.filename().u8string();
    return std::string(name.begin(), name.end());
}

std::string fileStem(const std::filesystem::path& path) {
    const std::u8string name = path.stem().u8string();
    return std::string(name.begin(), name.end());
}

/// A machine kinematics id as people say it.
QString kindLabel(const std::string& kinematics) {
    if (kinematics == "mill3") {
        return QObject::tr("3-axis mill");
    }
    if (kinematics == "mill4_a") {
        return QObject::tr("4-axis mill");
    }
    if (kinematics.starts_with("mill5")) {
        return QObject::tr("5-axis mill");
    }
    if (kinematics == "lathe2") {
        return QObject::tr("lathe");
    }
    return qs(kinematics);
}

/// The kinds of machines a post writes for, each once: "3-axis mill, 5-axis mill".
QString machinesText(const post::PostManifest& manifest) {
    QStringList kinds;
    for (const std::string& m : manifest.machines) {
        const QString k = kindLabel(m);
        if (!kinds.contains(k)) {
            kinds << k;
        }
    }
    return kinds.join(QStringLiteral(", "));
}

QString escaped(const std::string& s) {
    return qs(s).toHtmlEscaped();
}

/// Asks for a post's name and id (and, for a new post, its base). `except`: the file whose id may
/// be kept (renaming). Returns {id, name}, with the base in `lathe`.
std::optional<std::pair<std::string, std::string>>
askIdAndName(QWidget* parent, const QString& title, const QString& name, const QString& id,
             bool* lathe, const std::filesystem::path& except = {}) {
    QDialog dialog(parent);
    dialog.setWindowTitle(title);
    dialog.setMinimumWidth(460);
    auto* layout = new QVBoxLayout(&dialog);
    auto* form = new QFormLayout;
    auto* nameEdit = new QLineEdit(name);
    auto* idEdit = new QLineEdit(id);
    form->addRow(QObject::tr("Name"), nameEdit);
    form->addRow(QObject::tr("Id"), idEdit);
    QRadioButton* mill = nullptr;
    if (lathe) {
        auto* bases = new QHBoxLayout;
        mill = new QRadioButton(QObject::tr("Mill"));
        auto* latheButton = new QRadioButton(QObject::tr("Lathe"));
        mill->setChecked(!*lathe);
        latheButton->setChecked(*lathe);
        bases->addWidget(mill);
        bases->addWidget(latheButton);
        form->addRow(QObject::tr("Based on"), bases);
    }
    layout->addLayout(form);
    auto* problem = new QLabel;
    problem->setWordWrap(true);
    problem->setStyleSheet(QStringLiteral("color: #c0392b;"));
    layout->addWidget(problem);
    auto* buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel);
    layout->addWidget(buttons);
    QObject::connect(buttons, &QDialogButtonBox::accepted, &dialog, &QDialog::accept);
    QObject::connect(buttons, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);
    // The id follows the name until it is typed in.
    bool idTyped = !id.isEmpty();
    QObject::connect(idEdit, &QLineEdit::textEdited, &dialog, [&idTyped] { idTyped = true; });
    QObject::connect(nameEdit, &QLineEdit::textChanged, &dialog, [&](const QString& text) {
        if (!idTyped) {
            QString slug = text.toLower();
            slug.replace(QRegularExpression(QStringLiteral("[^a-z0-9._-]+")), QStringLiteral("-"));
            idEdit->setText(slug.remove(QRegularExpression(QStringLiteral("^[-._]+|-+$"))));
        }
    });
    // Checked as the user types against one reading of the folder (reading it runs every post);
    // the action checks again against the folder as it is then.
    const std::vector<PostLibrary::File> files = PostLibrary::scan();
    auto validate = [&] {
        QString why = PostLibrary::idProblem(ss(idEdit->text().trimmed()), except, files);
        if (why.isEmpty() && nameEdit->text().trimmed().isEmpty()) {
            why = QObject::tr("Give the post a name.");
        }
        // The name goes into a // comment of a new post: a line break there would end it.
        if (why.isEmpty() && PostLibrary::nameHasLineBreak(ss(nameEdit->text()))) {
            why = QObject::tr("The name cannot have a line break in it.");
        }
        problem->setText(why);
        buttons->button(QDialogButtonBox::Ok)->setEnabled(why.isEmpty());
    };
    QObject::connect(idEdit, &QLineEdit::textChanged, &dialog, validate);
    QObject::connect(nameEdit, &QLineEdit::textChanged, &dialog, validate);
    validate();
    nameEdit->setFocus();
    nameEdit->selectAll();
    if (dialog.exec() != QDialog::Accepted) {
        return std::nullopt;
    }
    if (lathe) {
        *lathe = !mill->isChecked();
    }
    return std::pair{ss(idEdit->text().trimmed()), ss(nameEdit->text().trimmed())};
}

} // namespace

PostsDialog::PostsDialog(ProjectHooks project, QWidget* parent)
    : QDialog(parent), project_(std::move(project)) {
    setObjectName(QStringLiteral("postsDialog"));
    setWindowTitle(tr("Posts"));
    resize(1180, 720);
    auto* layout = new QVBoxLayout(this);

    // Filters.
    auto* filters = new QHBoxLayout;
    search_ = new QLineEdit;
    search_->setObjectName(QStringLiteral("postsSearch"));
    search_->setPlaceholderText(tr("Search"));
    search_->setClearButtonEnabled(true);
    filters->addWidget(search_, 1);
    kind_ = new QComboBox;
    kind_->setObjectName(QStringLiteral("postsMachineKind"));
    kind_->addItem(tr("Any machine"), QString());
    kind_->addItem(tr("3-axis mills"), QStringLiteral("mill3"));
    kind_->addItem(tr("4-axis mills"), QStringLiteral("mill4_a"));
    kind_->addItem(tr("5-axis mills"), QStringLiteral("mill5"));
    kind_->addItem(tr("Lathes"), QStringLiteral("lathe2"));
    filters->addWidget(kind_);
    layout->addLayout(filters);
    connect(search_, &QLineEdit::textChanged, this, &PostsDialog::fillList);
    connect(kind_, &QComboBox::currentIndexChanged, this, &PostsDialog::fillList);

    // The list and the details.
    auto* splitter = new QSplitter(Qt::Horizontal);
    list_ = new QTreeWidget;
    list_->setObjectName(QStringLiteral("postsList"));
    list_->setColumnCount(5);
    list_->setHeaderLabels(
        {tr("Name"), tr("Id"), tr("Control"), tr("Machines"), tr("Version / modified")});
    list_->setRootIsDecorated(true);
    list_->setUniformRowHeights(true);
    list_->header()->setSectionResizeMode(QHeaderView::Interactive);
    list_->setColumnWidth(0, 300);
    list_->setColumnWidth(1, 170);
    list_->setColumnWidth(2, 110);
    list_->setColumnWidth(3, 160);
    splitter->addWidget(list_);
    // The details, and under them the post's program options with your defaults (#315).
    auto* right = new QSplitter(Qt::Vertical);
    details_ = new QTextBrowser;
    details_->setObjectName(QStringLiteral("postsDetails"));
    details_->setOpenLinks(false);
    right->addWidget(details_);
    optionsBox_ = new QGroupBox;
    optionsBox_->setObjectName(QStringLiteral("postsOptions"));
    auto* optionsLayout = new QVBoxLayout(optionsBox_);
    auto* scroll = new QScrollArea;
    scroll->setWidgetResizable(true);
    scroll->setFrameShape(QFrame::NoFrame);
    scroll->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    options_ = new PostOptionsForm;
    options_->wrapLongRows();
    scroll->setWidget(options_);
    optionsLayout->addWidget(scroll, 1);
    auto* defaults = new QHBoxLayout;
    saveDefaults_ = new QPushButton(tr("Save as My Defaults"));
    saveDefaults_->setObjectName(QStringLiteral("postsSaveDefaults"));
    postDefaults_ = new QPushButton(tr("Use Post's Defaults"));
    postDefaults_->setObjectName(QStringLiteral("postsPostDefaults"));
    defaults->addWidget(saveDefaults_);
    defaults->addWidget(postDefaults_);
    defaults->addStretch();
    optionsLayout->addLayout(defaults);
    right->addWidget(optionsBox_);
    right->setStretchFactor(0, 1);
    right->setStretchFactor(1, 1);
    splitter->addWidget(right);
    connect(options_, &PostOptionsForm::changed, this, [this] { optionsChanged_ = true; });
    connect(saveDefaults_, &QPushButton::clicked, this, [this] {
        QString why;
        if (!saveDefaults(&why)) {
            QMessageBox::warning(this, tr("Save as My Defaults"), why);
        }
    });
    connect(postDefaults_, &QPushButton::clicked, this, [this] {
        QString why;
        if (!usePostDefaults(&why)) {
            QMessageBox::warning(this, tr("Use Post's Defaults"), why);
        }
    });
    splitter->setStretchFactor(0, 3);
    splitter->setStretchFactor(1, 2);
    layout->addWidget(splitter, 1);
    connect(list_, &QTreeWidget::currentItemChanged, this, [this] {
        showDetails();
        updateButtons();
    });
    connect(list_, &QTreeWidget::itemDoubleClicked, this, [this] { editSelected(); });

    // The actions.
    auto* actions = new QHBoxLayout;
    auto button = [&](const QString& text, void (PostsDialog::*slot)()) {
        auto* b = new QPushButton(text);
        connect(b, &QPushButton::clicked, this, slot);
        actions->addWidget(b);
        return b;
    };
    edit_ = button(tr("Edit..."), &PostsDialog::editSelected);
    external_ = button(tr("Open in External Editor"), &PostsDialog::openExternal);
    copy_ = button(tr("Copy to My Posts..."), &PostsDialog::copySelected);
    rename_ = button(tr("Rename..."), &PostsDialog::renameSelected);
    delete_ = button(tr("Delete..."), &PostsDialog::deleteSelected);
    update_ = button(tr("Update from Library..."), &PostsDialog::updateSelected);
    saveToMine_ = button(tr("Save to My Posts"), &PostsDialog::saveSelectedToMine);
    actions->addStretch();
    layout->addLayout(actions);

    auto* bottom = new QHBoxLayout;
    auto* add = new QPushButton(tr("New Post..."));
    connect(add, &QPushButton::clicked, this, &PostsDialog::newPost);
    bottom->addWidget(add);
    auto* import = new QPushButton(tr("Import..."));
    connect(import, &QPushButton::clicked, this, &PostsDialog::importPosts);
    bottom->addWidget(import);
    export_ = new QPushButton(tr("Export..."));
    connect(export_, &QPushButton::clicked, this, &PostsDialog::exportSelected);
    bottom->addWidget(export_);
    auto* folder = new QPushButton(tr("Open Folder"));
    connect(folder, &QPushButton::clicked, this, &PostsDialog::openFolder);
    bottom->addWidget(folder);
    bottom->addStretch();
    auto* close = new QDialogButtonBox(QDialogButtonBox::Close);
    connect(close, &QDialogButtonBox::rejected, this, &PostsDialog::reject);
    bottom->addWidget(close);
    layout->addLayout(bottom);

    // Changes made to the folder outside OxCAM: read again shortly after they settle.
    watcher_ = new QFileSystemWatcher(this);
    reloadSoon_ = new QTimer(this);
    reloadSoon_->setSingleShot(true);
    reloadSoon_->setInterval(250);
    connect(reloadSoon_, &QTimer::timeout, this, [this] { reload(); });
    connect(watcher_, &QFileSystemWatcher::directoryChanged, reloadSoon_,
            qOverload<>(&QTimer::start));
    connect(watcher_, &QFileSystemWatcher::fileChanged, reloadSoon_, qOverload<>(&QTimer::start));

    reload();
}

PostsDialog::~PostsDialog() = default;

void PostsDialog::reject() {
    for (auto& [file, editor] : editors_) {
        if (editor && !editor->close()) {
            editor->raise();
            return;
        }
    }
    QDialog::reject();
}

// -- Reading ---------------------------------------------------------------------------------

void PostsDialog::reload(const QString& key) {
    const QString keep = !key.isEmpty() ? key : (selected() ? selected()->key : QString());
    rows_.clear();

    for (const std::string& id : post::builtinPostIds()) {
        const post::PostScript& p = post::builtinPost(id);
        Row row;
        row.group = Group::BuiltIn;
        row.id = id;
        row.name = p.manifest().name;
        row.post = p;
        row.source = p.source();
        row.key = QStringLiteral("builtin:") + qs(id);
        rows_.push_back(std::move(row));
    }

    for (PostLibrary::File& f : PostLibrary::scan()) {
        Row row;
        row.group = Group::Mine;
        row.file = f.file;
        row.source = std::move(f.source);
        row.error = std::move(f.error);
        row.builtinId = f.builtinId;
        if (f.post) {
            row.id = f.post->manifest().id;
            row.name = f.post->manifest().name;
            if (row.error.empty()) {
                row.post = std::move(f.post);
            }
        } else {
            row.id = fileStem(f.file);
            row.name = fileName(f.file);
        }
        const QFileInfo info(pathText(f.file));
        row.modified = QLocale().toString(info.lastModified(), QLocale::ShortFormat);
        row.key = QStringLiteral("mine:") + pathText(f.file);
        rows_.push_back(std::move(row));
    }

    if (const document::Project* project = project_.project ? project_.project() : nullptr) {
        for (std::size_t i = 0; i < project->posts.size(); ++i) {
            const document::ProjectPost& p = project->posts[i];
            Row row;
            row.group = Group::Project;
            row.projectIndex = static_cast<int>(i);
            row.source = p.source;
            try {
                CancelToken cancel;
                row.post = post::PostScript::load(p.source,
                                                  p.file.empty() ? "project post" : p.file, cancel);
                row.id = row.post->manifest().id;
                row.name = row.post->manifest().name;
            } catch (const Error& e) {
                row.error = e.what();
                row.id = fileStem(std::filesystem::path(p.file));
                row.name = p.file;
            }
            row.key = QStringLiteral("project:") + qs(p.file);
            rows_.push_back(std::move(row));
        }
    }

    machines_.clear();
    for (const auto& entry : MachineLibrary::load()) {
        // A machine that names no post posts with its kinematics' built-in one.
        machines_.push_back(
            {entry.machine.name, entry.machine.post.empty()
                                     ? document::defaultPostFor(entry.machine).manifest().id
                                     : entry.machine.post});
    }

    watchFolder();
    fillList();
    if (!keep.isEmpty()) {
        for (QTreeWidgetItemIterator it(list_); *it; ++it) {
            if ((*it)->data(0, kKeyRole).toString() == keep) {
                list_->setCurrentItem(*it);
                break;
            }
        }
    }
    showDetails();
    updateButtons();
}

void PostsDialog::watchFolder() {
    const QStringList watched = watcher_->files() + watcher_->directories();
    if (!watched.isEmpty()) {
        watcher_->removePaths(watched);
    }
    watcher_->addPath(pathText(PostLibrary::folder()));
    QStringList files;
    for (const Row& row : rows_) {
        if (row.group == Group::Mine) {
            files << pathText(row.file);
        }
    }
    if (!files.isEmpty()) {
        watcher_->addPaths(files);
    }
}

void PostsDialog::fillList() {
    const QString keep = selected() ? selected()->key : QString();
    const QSignalBlocker block(list_);
    list_->clear();
    const QString search = search_->text().trimmed();
    const std::string kind = ss(kind_->currentData().toString());
    const std::vector<std::string> builtins = post::builtinPostIds();

    auto addGroup = [&](Group group, const QString& title) {
        auto* top = new QTreeWidgetItem(list_);
        top->setFlags(Qt::ItemIsEnabled);
        QFont bold = top->font(0);
        bold.setBold(true);
        top->setFont(0, bold);
        int shown = 0;
        for (const Row& row : rows_) {
            if (row.group != group) {
                continue;
            }
            const QString control = row.post ? qs(row.post->manifest().control) : QString();
            const QString machines = row.post ? machinesText(row.post->manifest()) : QString();
            if (!search.isEmpty()) {
                const QString haystack = qs(row.name) + QLatin1Char(' ') + qs(row.id) +
                                         QLatin1Char(' ') + control + QLatin1Char(' ') +
                                         pathText(row.file.filename());
                if (!haystack.contains(search, Qt::CaseInsensitive)) {
                    continue;
                }
            }
            if (!kind.empty() && row.post &&
                std::ranges::none_of(row.post->manifest().machines,
                                     [&](const std::string& m) { return m.starts_with(kind); })) {
                continue;
            }
            auto* item = new QTreeWidgetItem(top);
            QString name = qs(row.name);
            if (!row.post) {
                name += row.builtinId ? tr("  (not loaded: a built-in post's id)")
                                      : tr("  (does not load)");
                item->setForeground(0, QColor(0xc0, 0x39, 0x2b));
                item->setToolTip(0, qs(row.error));
            }
            item->setText(0, name);
            item->setText(1, qs(row.id));
            item->setText(2, control);
            item->setText(3, machines);
            QString version = row.post ? qs(row.post->manifest().version) : QString();
            if (!row.modified.isEmpty()) {
                version += (version.isEmpty() ? QString() : QStringLiteral(" · ")) + row.modified;
            }
            item->setText(4, version);
            item->setData(0, kKeyRole, row.key);
            ++shown;
        }
        top->setText(0, QStringLiteral("%1 (%2)").arg(title).arg(shown));
        top->setExpanded(true);
    };
    addGroup(Group::BuiltIn, tr("Built in"));
    addGroup(Group::Mine, tr("My posts"));
    if (project_.project && project_.project()) {
        addGroup(Group::Project, tr("In this project"));
    }
    for (QTreeWidgetItemIterator it(list_); *it; ++it) {
        if (!keep.isEmpty() && (*it)->data(0, kKeyRole).toString() == keep) {
            list_->setCurrentItem(*it);
            break;
        }
    }
    // The selection may be filtered out, with the list's signals blocked.
    showDetails();
    updateButtons();
}

const PostsDialog::Row* PostsDialog::find(const QString& key) const {
    for (const Row& row : rows_) {
        if (row.key == key) {
            return &row;
        }
    }
    return nullptr;
}

const PostsDialog::Row* PostsDialog::selected() const {
    const QTreeWidgetItem* item = list_ ? list_->currentItem() : nullptr;
    return item ? find(item->data(0, kKeyRole).toString()) : nullptr;
}

const PostsDialog::Row* PostsDialog::mineWithId(const std::string& id) const {
    for (const Row& row : rows_) {
        if (row.group == Group::Mine && row.post && row.id == id) {
            return &row;
        }
    }
    return nullptr;
}

QStringList PostsDialog::machinesUsing(const std::string& id) const {
    QStringList names;
    for (const MachineUse& m : machines_) {
        if (m.post == id) {
            names << qs(m.name);
        }
    }
    return names;
}

void PostsDialog::updateButtons() {
    const Row* row = selected();
    const bool mine = row && row->group == Group::Mine;
    const bool inProject = row && row->group == Group::Project;
    edit_->setEnabled(row != nullptr);
    external_->setEnabled(mine);
    copy_->setEnabled(row && row->post);
    copy_->setText(mine ? tr("Duplicate...") : tr("Copy to My Posts..."));
    rename_->setEnabled(mine && (row->post || row->builtinId));
    delete_->setEnabled(mine);
    export_->setEnabled(row != nullptr);
    const Row* library = inProject && row->post ? mineWithId(row->id) : nullptr;
    const bool locked = project_.locked && project_.locked();
    update_->setVisible(inProject);
    update_->setEnabled(library && library->source != row->source && !locked);
    saveToMine_->setVisible(inProject);
    saveToMine_->setEnabled(inProject && row->post && !library);
}

QString PostsDialog::detailsHtml(const Row& row) const {
    QString html = QStringLiteral("<h3>%1</h3>").arg(escaped(row.name));
    if (row.builtinId) {
        html += QStringLiteral("<p style='color:#c0392b'><b>%1</b><br>%2</p>")
                    .arg(tr("This post is not loaded: built-in post ids are reserved."),
                         escaped(row.error));
    } else if (!row.post) {
        html += QStringLiteral("<p style='color:#c0392b'><b>%1</b><br>%2</p>")
                    .arg(tr("This post does not load:"), escaped(row.error));
    }
    const std::vector<std::string> builtins = post::builtinPostIds();
    const bool builtinId = std::ranges::find(builtins, row.id) != builtins.end();
    if (row.group == Group::Project && row.post) {
        const Row* library = mineWithId(row.id);
        QString status;
        if (library && library->source == row.source) {
            status = tr("The same as %1 in My posts.").arg(escaped(fileName(library->file)));
        } else if (library) {
            status =
                tr("<b>Differs</b> from %1 in My posts.").arg(escaped(fileName(library->file)));
        } else if (builtinId && post::builtinPost(row.id).source() == row.source) {
            status = tr("The same as the built-in post.");
        } else {
            status = tr("Not in My posts.");
        }
        html += QStringLiteral("<p>%1</p>").arg(status);
    }

    QString table = QStringLiteral("<table cellspacing='0' cellpadding='3'>");
    auto field = [&table](const QString& label, const QString& value) {
        if (!value.isEmpty()) {
            table += QStringLiteral("<tr><td valign='top'><b>%1</b></td><td>%2</td></tr>")
                         .arg(label.toHtmlEscaped(), value);
        }
    };
    QString where;
    switch (row.group) {
    case Group::BuiltIn:
        where = tr("Built into OxCAM");
        break;
    case Group::Mine:
        where = QDir::toNativeSeparators(pathText(row.file)).toHtmlEscaped();
        break;
    case Group::Project:
        where = tr("In the project");
        if (const auto* project = project_.project ? project_.project() : nullptr;
            project && row.projectIndex >= 0 &&
            row.projectIndex < static_cast<int>(project->posts.size())) {
            where = tr("In the project: %1").arg(escaped(project->posts[row.projectIndex].file));
        }
        break;
    }
    field(tr("File"), where);
    if (row.post) {
        const post::PostManifest& m = row.post->manifest();
        field(tr("Description"), escaped(m.description));
        field(tr("Machines"), machinesText(m).toHtmlEscaped());
        QStringList cycles;
        for (const std::string& c : m.cycles) {
            cycles << qs(c);
        }
        field(tr("Canned cycles"),
              cycles.isEmpty() ? tr("none") : cycles.join(QStringLiteral(", ")));
        // Only for posts of machines with more than three axes.
        if (std::ranges::any_of(m.machines, [](const std::string& k) {
                return k.starts_with("mill4") || k.starts_with("mill5");
            })) {
            field(tr("Multi-axis"), m.tcp ? tr("tool centre point control")
                                          : tr("machine positions, inverse-time feeds"));
        }
    }
    if (row.group != Group::Project) {
        const QStringList users = machinesUsing(row.id);
        field(tr("Default post of"),
              users.isEmpty() ? tr("none") : users.join(QStringLiteral(", ")).toHtmlEscaped());
    }
    table += QStringLiteral("</table>");
    html += table;

    if (row.post && !row.post->options().empty()) {
        html += QStringLiteral("<h4>%1</h4><table cellspacing='0' cellpadding='3'>"
                               "<tr><th align='left'>%2</th><th align='left'>%3</th>"
                               "<th align='left'>%4</th></tr>")
                    .arg(tr("Options"), tr("Option"), tr("Default"), tr("For"));
        for (const post::PostOption& o : row.post->options()) {
            html += QStringLiteral("<tr><td>%1</td><td>%2</td><td>%3</td></tr>")
                        .arg(escaped(o.label),
                             escaped(o.defaultValue.is_string() ? o.defaultValue.get<std::string>()
                                                                : o.defaultValue.dump()),
                             o.scope == post::PostOption::Scope::Program ? tr("program")
                                                                         : tr("each operation"));
        }
        html += QStringLiteral("</table>");
    }
    return html;
}

void PostsDialog::showDetails() {
    const Row* row = selected();
    details_->setHtml(row ? detailsHtml(*row) : QString());
    showOptions(false);
}

const PostsDialog::Row* PostsDialog::defaultsRow() const {
    const Row* row = selected();
    // Your defaults are by post id: for the built-in posts and My posts that load.
    return row && row->post && row->group != Group::Project ? row : nullptr;
}

void PostsDialog::showOptions(bool force) {
    const Row* row = defaultsRow();
    const QString key = row ? row->key : QString();
    const std::string source = row ? row->source : std::string();
    // A reload (the folder changed) keeps the values being changed of the same post: those
    // changed, and one being typed (a text or number editor tells the form when it is left).
    QWidget* focus = QApplication::focusWidget();
    const bool editing = optionsChanged_ || (focus && options_->isAncestorOf(focus));
    if (!force && editing && key == optionsKey_ && source == optionsSource_) {
        if (row) {
            postDefaults_->setEnabled(PostLibrary::hasUserDefaults(row->id));
        }
        return;
    }
    optionsKey_ = key;
    optionsSource_ = source;
    optionsChanged_ = false;
    std::vector<PostOptionsForm::Layer> layers;
    if (row) {
        layers.push_back(yourDefaultsLayer(PostLibrary::userDefaults(row->id)));
    }
    options_->show(row ? &*row->post : nullptr, layers);
    optionsBox_->setVisible(row != nullptr);
    if (row) {
        optionsBox_->setTitle(tr("Program options of %1").arg(qs(row->name)));
        const bool hasOptions = std::ranges::any_of(row->post->options(), [](const auto& o) {
            return o.scope == post::PostOption::Scope::Program;
        });
        saveDefaults_->setEnabled(hasOptions);
        postDefaults_->setEnabled(PostLibrary::hasUserDefaults(row->id));
    }
}

PostOptionsForm::Layer PostsDialog::yourDefaultsLayer(Json values) {
    return {tr("your default"), tr("Your saved default for this post"), std::move(values)};
}

bool PostsDialog::saveDefaults(QString* why) {
    const Row* row = defaultsRow();
    if (!row) {
        *why = tr("Select a built-in post or one of My posts that loads.");
        return false;
    }
    try {
        PostLibrary::setUserDefaults(row->id, options_->values());
    } catch (const Error& e) {
        *why = tr("Your defaults were not saved:\n\n%1").arg(qs(e.what()));
        return false;
    }
    showOptions(true);
    return true;
}

bool PostsDialog::usePostDefaults(QString* why) {
    const Row* row = defaultsRow();
    if (!row) {
        *why = tr("Select a built-in post or one of My posts that loads.");
        return false;
    }
    try {
        PostLibrary::setUserDefaults(row->id, Json::object());
    } catch (const Error& e) {
        *why = tr("Your defaults were not removed:\n\n%1").arg(qs(e.what()));
        return false;
    }
    showOptions(true);
    return true;
}

// -- What the buttons do ---------------------------------------------------------------------

std::optional<std::filesystem::path> PostsDialog::copyToMine(const Row& row, const std::string& id,
                                                             const std::string& name,
                                                             QString* why) {
    if (!row.post) {
        *why = tr("The post does not load, so it cannot be copied.");
        return std::nullopt;
    }
    if (const QString problem = PostLibrary::idProblem(id); !problem.isEmpty()) {
        *why = problem;
        return std::nullopt;
    }
    try {
        const std::string source = PostLibrary::withIdAndName(row.source, id, name);
        const std::filesystem::path file = PostLibrary::fileFor(id);
        PostLibrary::write(file, source);
        reload(QStringLiteral("mine:") + pathText(file));
        return file;
    } catch (const Error& e) {
        *why = qs(e.what());
        return std::nullopt;
    }
}

bool PostsDialog::renameMine(const Row& row, const std::string& id, const std::string& name,
                             bool updateMachines, QString* why) {
    if (row.group != Group::Mine || (!row.post && !row.builtinId)) {
        *why = tr("Only posts of My posts that load can be renamed.");
        return false;
    }
    if (const QString problem = PostLibrary::idProblem(id, row.file); !problem.isEmpty()) {
        *why = problem;
        return false;
    }
    const std::string oldId = row.id;
    const std::filesystem::path oldFile = row.file;
    const std::filesystem::path newFile = PostLibrary::fileFor(id);
    // The post's editor settles its unsaved edits first, so that what is renamed is the post as
    // the user left it.
    if (!closeEditor(oldFile, why)) {
        return false;
    }
    try {
        const std::string source = PostLibrary::withIdAndName(readFileBytes(oldFile), id, name);
        PostLibrary::write(newFile, source);
    } catch (const Error& e) {
        *why = qs(e.what());
        return false;
    }
    // Your defaults go with the post to its new id (#315), unless the new id has some already,
    // before anything uses the new id. The old id keeps them too: projects that have the post
    // under it still use them. A post not loaded for its built-in post's id has none: those
    // are the built-in post's.
    if (!row.builtinId && id != oldId && PostLibrary::hasUserDefaults(oldId) &&
        !PostLibrary::hasUserDefaults(id)) {
        try {
            PostLibrary::setUserDefaults(id, PostLibrary::userDefaults(oldId));
        } catch (const Error& e) {
            std::error_code ec;
            if (!std::filesystem::equivalent(oldFile, newFile, ec)) {
                std::filesystem::remove(newFile, ec);
            }
            *why = tr("Your defaults for the post could not be copied to its new id (%1).")
                       .arg(qs(e.what()));
            return false;
        }
    }
    // The machines next; the old file goes last, so that every machine names a post that is
    // there, whatever fails.
    if (updateMachines && id != oldId) {
        try {
            for (auto& entry : MachineLibrary::load()) {
                if (entry.machine.post == oldId) {
                    entry.machine.post = id;
                    (void)MachineLibrary::save(entry.machine);
                }
            }
        } catch (const Error& e) {
            *why = tr("%1 was written, but a machine could not be changed to it (%2). %3 stays "
                      "for the machines that still name '%4'.")
                       .arg(qs(fileName(newFile)), qs(e.what()), qs(fileName(oldFile)), qs(oldId));
            reload(QStringLiteral("mine:") + pathText(newFile));
            return false;
        }
    }
    std::error_code ec;
    if (!std::filesystem::equivalent(oldFile, newFile, ec) &&
        !std::filesystem::remove(oldFile, ec)) {
        *why = tr("%1 was written, but %2 could not be removed (%3): remove it yourself.")
                   .arg(qs(fileName(newFile)), qs(fileName(oldFile)), qs(ec.message()));
        reload(QStringLiteral("mine:") + pathText(newFile));
        return false;
    }
    reload(QStringLiteral("mine:") + pathText(newFile));
    return true;
}

bool PostsDialog::closeEditor(const std::filesystem::path& file, QString* why) {
    auto it = editors_.find(file);
    if (it == editors_.end()) {
        return true;
    }
    if (it->second && !it->second->close()) {
        why->clear(); // kept open by the user: nothing to report
        return false;
    }
    editors_.erase(it);
    return true;
}

bool PostsDialog::deleteMine(const Row& row, QString* why) {
    if (row.group != Group::Mine) {
        *why = tr("Only posts of My posts can be deleted.");
        return false;
    }
    if (!closeEditor(row.file, why)) {
        return false;
    }
    if (!PostLibrary::moveToTrash(row.file, why)) {
        if (why->isEmpty()) {
            *why = tr("the system gave no reason");
        }
        return false;
    }
    reload();
    return true;
}

std::optional<std::filesystem::path>
PostsDialog::createPost(const std::string& id, const std::string& name, bool lathe, QString* why) {
    if (const QString problem = PostLibrary::idProblem(id); !problem.isEmpty()) {
        *why = problem;
        return std::nullopt;
    }
    try {
        const std::filesystem::path file = PostLibrary::fileFor(id);
        PostLibrary::write(file, PostLibrary::templateSource(id, name, lathe));
        reload(QStringLiteral("mine:") + pathText(file));
        return file;
    } catch (const Error& e) {
        *why = qs(e.what());
        return std::nullopt;
    }
}

std::optional<std::filesystem::path> PostsDialog::importPost(const std::filesystem::path& from,
                                                             QString* why) {
    try {
        std::string source = readFileBytes(from);
        CancelToken cancel;
        const post::PostScript loaded = post::PostScript::load(source, fileName(from), cancel);
        std::string id = loaded.manifest().id;
        if (!PostLibrary::idProblem(id).isEmpty()) {
            // Taken by a built-in post or one of My posts: imported under an id of its own.
            id = PostLibrary::copyId(id);
            source = PostLibrary::withIdAndName(source, id, loaded.manifest().name);
        }
        const std::filesystem::path file = PostLibrary::fileFor(id);
        PostLibrary::write(file, source);
        reload(QStringLiteral("mine:") + pathText(file));
        return file;
    } catch (const Error& e) {
        *why = qs(e.what());
        return std::nullopt;
    }
}

bool PostsDialog::exportPost(const Row& row, const std::filesystem::path& to, QString* why) {
    try {
        PostLibrary::write(to, row.source);
        return true;
    } catch (const Error& e) {
        *why = qs(e.what());
        return false;
    }
}

bool PostsDialog::updateFromLibrary(const Row& row, QString* why) {
    if (project_.locked && project_.locked()) {
        *why = tr("The program is locked while the simulation is open: close the simulation "
                  "first.");
        return false;
    }
    const Row* library = row.group == Group::Project ? mineWithId(row.id) : nullptr;
    const document::Project* project = project_.project ? project_.project() : nullptr;
    if (!library || !project || row.projectIndex < 0 ||
        row.projectIndex >= static_cast<int>(project->posts.size())) {
        *why = tr("My posts has no post with the id '%1'.").arg(qs(row.id));
        return false;
    }
    document::ProjectPost copy =
        projectCopy(PostLibrary::Entry{*library->post, library->source, library->file});
    // The project's copy keeps its file name, so it is replaced where it is.
    copy.file = project->posts[static_cast<std::size_t>(row.projectIndex)].file;
    const QString key = row.key;
    const bool changed =
        project_.change && project_.change("Update post " + row.id,
                                           [&](document::Project& p) { addProjectPost(p, copy); });
    if (!changed) {
        *why = tr("The project was not changed.");
        return false;
    }
    reload(key);
    return true;
}

std::optional<std::filesystem::path> PostsDialog::saveToMine(const Row& row, QString* why) {
    if (row.group != Group::Project || !row.post) {
        *why = tr("Only the project's posts that load can be saved to My posts.");
        return std::nullopt;
    }
    if (const QString problem = PostLibrary::idProblem(row.id); !problem.isEmpty()) {
        *why = problem + QLatin1Char(' ') +
               tr("Copy it to My posts instead: the copy gets an id of its own.");
        return std::nullopt;
    }
    try {
        const std::filesystem::path file = PostLibrary::fileFor(row.id);
        PostLibrary::write(file, row.source);
        reload(row.key);
        return file;
    } catch (const Error& e) {
        *why = qs(e.what());
        return std::nullopt;
    }
}

PostEditor* PostsDialog::openEditor(const Row& row) {
    const bool mine = row.group == Group::Mine;
    if (mine) {
        if (auto it = editors_.find(row.file); it != editors_.end() && it->second) {
            it->second->show();
            it->second->raise();
            it->second->activateWindow();
            return it->second;
        }
    }
    const QString title = row.group == Group::BuiltIn
                              ? tr("%1 (built in)").arg(qs(row.name))
                              : tr("%1 (in this project)").arg(qs(row.name));
    auto* editor = new PostEditor(mine ? row.file : std::filesystem::path(), title, !mine,
                                  row.source, !mine && row.post.has_value(), this);
    if (mine) {
        editors_[row.file] = editor;
        connect(editor, &PostEditor::saved, this, [this](const std::filesystem::path& file) {
            reload(QStringLiteral("mine:") + pathText(file));
        });
    } else {
        const QString key = row.key;
        connect(editor, &PostEditor::editCopyRequested, this, [this, editor, key] {
            const Row* source = find(key);
            if (!source) {
                return;
            }
            // A copy: the folder may change, and the rows with it, while the user answers.
            const Row copySource = *source;
            const auto name =
                askIdAndName(editor, tr("Edit a Copy"), tr("%1 (my copy)").arg(qs(copySource.name)),
                             qs(PostLibrary::copyId(copySource.id)), nullptr);
            if (!name) {
                return;
            }
            QString why;
            if (!copyToMine(copySource, name->first, name->second, &why)) {
                QMessageBox::warning(editor, tr("Edit a Copy"), why);
                return;
            }
            editor->close();
            if (const Row* now = selected()) {
                openEditor(*now);
            }
        });
    }
    editor->show();
    return editor;
}

// -- The buttons -----------------------------------------------------------------------------

void PostsDialog::copySelected() {
    const Row* row = selected();
    if (!row || !row->post) {
        return;
    }
    const Row source = *row;
    const std::string id = PostLibrary::copyId(source.id);
    const auto answer = askIdAndName(
        this, row->group == Group::Mine ? tr("Duplicate Post") : tr("Copy to My Posts"),
        tr("%1 (copy)").arg(qs(source.name)), qs(id), nullptr);
    if (!answer) {
        return;
    }
    QString why;
    if (!copyToMine(source, answer->first, answer->second, &why)) {
        QMessageBox::warning(this, tr("Copy Post"), why);
    }
}

void PostsDialog::renameSelected() {
    const Row* row = selected();
    if (!row || row->group != Group::Mine || (!row->post && !row->builtinId)) {
        return;
    }
    const Row source = *row;
    const auto answer =
        askIdAndName(this, tr("Rename Post"), qs(source.name), qs(source.id), nullptr, source.file);
    if (!answer) {
        return;
    }
    const QStringList users = machinesUsing(source.id);
    bool updateMachines = false;
    if (!users.isEmpty() && answer->first != source.id) {
        const auto reply = QMessageBox::question(
            this, tr("Rename Post"),
            tr("These machines in your machine library use '%1' as their default post:\n\n%2\n\n"
               "Change them to '%3'?")
                .arg(qs(source.id), users.join(QStringLiteral("\n")), qs(answer->first)),
            QMessageBox::Yes | QMessageBox::No, QMessageBox::Yes);
        updateMachines = reply == QMessageBox::Yes;
    }
    QString why;
    if (!renameMine(source, answer->first, answer->second, updateMachines, &why)) {
        if (!why.isEmpty()) { // empty: its editor was kept open
            QMessageBox::warning(this, tr("Rename Post"), why);
        }
        return;
    }
    if (!users.isEmpty() && !updateMachines && answer->first != source.id) {
        QMessageBox::information(
            this, tr("Rename Post"),
            tr("These machines still name '%1', which no post of My posts has now:\n\n%2")
                .arg(qs(source.id), users.join(QStringLiteral("\n"))));
    }
}

void PostsDialog::deleteSelected() {
    const Row* row = selected();
    if (!row || row->group != Group::Mine) {
        return;
    }
    const Row source = *row;
    const QStringList users = machinesUsing(source.id);
    QString text = tr("Move %1 to the trash?").arg(qs(fileName(source.file)));
    if (!users.isEmpty()) {
        text += QStringLiteral("\n\n") + tr("These machines use it as their default post:\n%1")
                                             .arg(users.join(QStringLiteral("\n")));
    }
    text += QStringLiteral("\n\n") +
            tr("Projects that carry a copy of it keep their copy and post the same.");
    if (QMessageBox::question(this, tr("Delete Post"), text, QMessageBox::Yes | QMessageBox::Cancel,
                              QMessageBox::Cancel) != QMessageBox::Yes) {
        return;
    }
    QString why;
    if (deleteMine(source, &why) || why.isEmpty()) {
        return; // deleted, or its editor was kept open
    }
    // No trash for it: deleting for good is asked separately.
    if (QMessageBox::warning(this, tr("Delete Post"),
                             tr("%1 could not be moved to the trash (%2).\n\nDelete it "
                                "permanently? This cannot be undone.")
                                 .arg(qs(fileName(source.file)), why),
                             QMessageBox::Yes | QMessageBox::Cancel,
                             QMessageBox::Cancel) == QMessageBox::Yes) {
        std::error_code ec;
        if (!std::filesystem::remove(source.file, ec)) {
            QMessageBox::warning(this, tr("Delete Post"), qs(ec.message()));
        }
        reload();
    }
}

void PostsDialog::newPost() {
    bool lathe = false;
    const auto answer = askIdAndName(this, tr("New Post"), tr("My post"), QString(), &lathe);
    if (!answer) {
        return;
    }
    QString why;
    if (!createPost(answer->first, answer->second, lathe, &why)) {
        QMessageBox::warning(this, tr("New Post"), why);
        return;
    }
    if (const Row* row = selected()) {
        openEditor(*row);
    }
}

void PostsDialog::importPosts() {
    const QStringList files = QFileDialog::getOpenFileNames(this, tr("Import Posts"), QString(),
                                                            tr("Post processors (*.js)"));
    QStringList problems;
    QStringList renamed;
    for (const QString& file : files) {
        QString why;
        const std::filesystem::path from = toPath(file);
        const auto made = importPost(from, &why);
        if (!made) {
            problems << QStringLiteral("%1: %2").arg(QFileInfo(file).fileName(), why);
        } else if (fileStem(*made) != fileStem(from)) {
            renamed << tr("%1 as %2").arg(QFileInfo(file).fileName(), pathText(made->filename()));
        }
    }
    if (!renamed.isEmpty()) {
        QMessageBox::information(this, tr("Import Posts"),
                                 tr("Imported under ids of their own, as theirs were taken:\n\n%1")
                                     .arg(renamed.join(QStringLiteral("\n"))));
    }
    if (!problems.isEmpty()) {
        QMessageBox::warning(this, tr("Import Posts"),
                             tr("Not imported, as they do not load:\n\n%1")
                                 .arg(problems.join(QStringLiteral("\n\n"))));
    }
}

void PostsDialog::exportSelected() {
    const Row* row = selected();
    if (!row) {
        return;
    }
    const Row source = *row;
    const QString to =
        QFileDialog::getSaveFileName(this, tr("Export Post"), qs(source.id) + QStringLiteral(".js"),
                                     tr("Post processors (*.js)"));
    if (to.isEmpty()) {
        return;
    }
    QString why;
    if (!exportPost(source, toPath(to), &why)) {
        QMessageBox::warning(this, tr("Export Post"), why);
    }
}

void PostsDialog::openFolder() {
    QDesktopServices::openUrl(QUrl::fromLocalFile(pathText(PostLibrary::folder())));
}

void PostsDialog::editSelected() {
    if (const Row* row = selected()) {
        openEditor(*row);
    }
}

void PostsDialog::openExternal() {
    const Row* row = selected();
    if (!row || row->group != Group::Mine) {
        return;
    }
    QString why;
    if (!PostLibrary::openInExternalEditor(row->file, &why)) {
        QMessageBox::warning(this, tr("Open in External Editor"), why);
    }
}

void PostsDialog::updateSelected() {
    const Row* row = selected();
    if (!row || row->group != Group::Project) {
        return;
    }
    const Row source = *row;
    if (QMessageBox::question(
            this, tr("Update from Library"),
            tr("Replace the project's copy of %1 with the one in My posts?\n\nThe programs the "
               "project's setups post with it may change: post them again and check them before "
               "cutting. Undo puts the old copy back.")
                .arg(qs(source.name)),
            QMessageBox::Yes | QMessageBox::Cancel, QMessageBox::Yes) != QMessageBox::Yes) {
        return;
    }
    QString why;
    if (!updateFromLibrary(source, &why)) {
        QMessageBox::warning(this, tr("Update from Library"), why);
    }
}

void PostsDialog::saveSelectedToMine() {
    const Row* row = selected();
    if (!row) {
        return;
    }
    const Row source = *row;
    QString why;
    if (!saveToMine(source, &why)) {
        QMessageBox::warning(this, tr("Save to My Posts"), why);
    }
}

} // namespace ocam::gui
