// SPDX-FileCopyrightText: OxCAM contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#include "ToolLibraryDialog.hpp"

#include "CuttingPresetDialog.hpp"
#include "FoldSection.hpp"
#include "HolderImportDialog.hpp"
#include "ImportReportDialog.hpp"
#include "ToolProfileView.hpp"
#include "Translations.hpp"
#include "Units.hpp"

#include <ocam/cad/Model.hpp>
#include <ocam/document/Commands.hpp>
#include <ocam/foundation/Error.hpp>
#include <ocam/tooling/FusionImport.hpp>
#include <ocam/tooling/TurningHolder.hpp>

#include <QApplication>
#include <QCheckBox>
#include <QComboBox>
#include <QDialogButtonBox>
#include <QDoubleSpinBox>
#include <QFileDialog>
#include <QFileInfo>
#include <QFormLayout>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QInputDialog>
#include <QKeyEvent>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QMenu>
#include <QMessageBox>
#include <QPushButton>
#include <QScrollArea>
#include <QSettings>
#include <QSpinBox>
#include <QSplitter>
#include <QStackedWidget>
#include <QStyle>
#include <QTabWidget>
#include <QTableWidget>
#include <QToolButton>
#include <QTreeWidget>
#include <QTreeWidgetItemIterator>
#include <QVBoxLayout>
#include <algorithm>
#include <cmath>
#include <map>
#include <numeric>
#include <optional>
#include <set>
#include <utility>
#include <vector>

namespace ocam::gui {
namespace {

using tooling::ToolType;

/// The entries of a list, each with the name it is shown by.
template <class T> using Named = std::vector<std::pair<QString, T>>;

/// Sorts `entries` by their names as shown, in the user's locale, ignoring case.
template <class T> void sortByName(Named<T>& entries) {
    std::stable_sort(entries.begin(), entries.end(), [](const auto& a, const auto& b) {
        return QString::localeAwareCompare(a.first.toLower(), b.first.toLower()) < 0;
    });
}

/// Every tool type with its translated name, sorted by it.
Named<ToolType> toolTypesByName() {
    Named<ToolType> types;
    for (const ToolType t : tooling::allToolTypes()) {
        types.emplace_back(trToolType(t), t);
    }
    sortByName(types);
    return types;
}

// Geometry fields: id, label, degrees?
struct FieldDef {
    const char* id;
    const char* label;
    bool angle;
};

constexpr FieldDef kMillFields[] = {
    {"diameter", QT_TRANSLATE_NOOP("ocam::gui::ToolLibraryDialog", "Diameter"), false},
    {"cornerRadius", QT_TRANSLATE_NOOP("ocam::gui::ToolLibraryDialog", "Corner radius"), false},
    {"fluteLength", QT_TRANSLATE_NOOP("ocam::gui::ToolLibraryDialog", "Flute length"), false},
    {"overallLength", QT_TRANSLATE_NOOP("ocam::gui::ToolLibraryDialog", "Overall length"), false},
    {"shankDiameter", QT_TRANSLATE_NOOP("ocam::gui::ToolLibraryDialog", "Shank diameter"), false},
    {"tipAngle", QT_TRANSLATE_NOOP("ocam::gui::ToolLibraryDialog", "Point angle"), true},
    {"tipDiameter", QT_TRANSLATE_NOOP("ocam::gui::ToolLibraryDialog", "Tip diameter"), false},
    {"tipLength", QT_TRANSLATE_NOOP("ocam::gui::ToolLibraryDialog", "Pilot length"), false},
    {"threadPitch", QT_TRANSLATE_NOOP("ocam::gui::ToolLibraryDialog", "Thread pitch"), false},
    {"minPitch", QT_TRANSLATE_NOOP("ocam::gui::ToolLibraryDialog", "Finest pitch"), false},
    {"maxPitch", QT_TRANSLATE_NOOP("ocam::gui::ToolLibraryDialog", "Coarsest pitch"), false},
    {"neckDiameter", QT_TRANSLATE_NOOP("ocam::gui::ToolLibraryDialog", "Neck diameter"), false},
    {"neckLength", QT_TRANSLATE_NOOP("ocam::gui::ToolLibraryDialog", "Neck length"), false},
    {"triggerOffset", QT_TRANSLATE_NOOP("ocam::gui::ToolLibraryDialog", "Trigger offset"), false},
    {"cornerChamfer", QT_TRANSLATE_NOOP("ocam::gui::ToolLibraryDialog", "Corner chamfer"), false},
    {"taperAngle", QT_TRANSLATE_NOOP("ocam::gui::ToolLibraryDialog", "Lead angle"), true},
    {"bodyLength", QT_TRANSLATE_NOOP("ocam::gui::ToolLibraryDialog", "Body height"), false},
};

constexpr FieldDef kInsertFields[] = {
    {"inscribedCircle", QT_TRANSLATE_NOOP("ocam::gui::ToolLibraryDialog", "Inscribed circle"),
     false},
    {"noseRadius", QT_TRANSLATE_NOOP("ocam::gui::ToolLibraryDialog", "Nose radius"), false},
    {"thickness", QT_TRANSLATE_NOOP("ocam::gui::ToolLibraryDialog", "Thickness"), false},
    {"reliefAngle", QT_TRANSLATE_NOOP("ocam::gui::ToolLibraryDialog", "Relief angle"), true},
    {"cuttingEdge", QT_TRANSLATE_NOOP("ocam::gui::ToolLibraryDialog", "Cutting edge angle"), true},
    {"insertWidth", QT_TRANSLATE_NOOP("ocam::gui::ToolLibraryDialog", "Width"), false},
    {"insertPitch", QT_TRANSLATE_NOOP("ocam::gui::ToolLibraryDialog", "Thread pitch"), false},
};

// A solid bar's dimensions, by the names catalogues sell them by.
constexpr FieldDef kSolidFields[] = {
    {"solidMinBore", QT_TRANSLATE_NOOP("ocam::gui::ToolLibraryDialog", "Min. bore (ØD)"), false},
    {"solidShank", QT_TRANSLATE_NOOP("ocam::gui::ToolLibraryDialog", "Shank (ØDMM)"), false},
    {"solidHead", QT_TRANSLATE_NOOP("ocam::gui::ToolLibraryDialog", "Head length (LH)"), false},
    {"solidLength", QT_TRANSLATE_NOOP("ocam::gui::ToolLibraryDialog", "Overall length (OAL)"),
     false},
    {"solidOverhang", QT_TRANSLATE_NOOP("ocam::gui::ToolLibraryDialog", "Max. overhang (OHX)"),
     false},
    {"solidTip", QT_TRANSLATE_NOOP("ocam::gui::ToolLibraryDialog", "Centre to tip (S)"), false},
    {"solidDepth", QT_TRANSLATE_NOOP("ocam::gui::ToolLibraryDialog", "Max. depth (T-MAX)"), false},
};

// Which optional fields apply to a type (always shown: diameter, flute/overall length, shank).
std::set<QString> fieldsFor(ToolType t) {
    switch (t) {
    case ToolType::BullNoseEndMill:
        return {"cornerRadius", "neckDiameter", "neckLength"};
    case ToolType::FlatEndMill:
        return {"cornerChamfer", "neckDiameter", "neckLength"};
    case ToolType::FaceMill: // a lead angle of 0 is a square shoulder (DL-0111)
        return {"cornerRadius", "taperAngle", "bodyLength"};
    case ToolType::Dovetail:
        return {"cornerRadius", "taperAngle", "neckDiameter", "neckLength"};
    case ToolType::BallEndMill:
        return {"neckDiameter", "neckLength"};
    case ToolType::Drill:
    case ToolType::SpotDrill:
        return {"tipAngle"};
    case ToolType::Chamfer:
    case ToolType::Engraver:
        return {"tipAngle", "tipDiameter"};
    case ToolType::CenterDrill:
        return {"tipAngle", "tipDiameter", "tipLength"};
    case ToolType::Tap:
        return {"threadPitch"};
    case ToolType::ThreadMill: // the pitch or the range, by its form (updateFieldVisibility)
        return {"threadPitch", "minPitch", "maxPitch"};
    case ToolType::SlotCutter:
    case ToolType::Lollipop:
        return {"neckDiameter", "neckLength"};
    case ToolType::BoringBar: // with a neck: a back-boring bar; with a point angle, back chamfers
        return {"tipAngle", "neckDiameter", "neckLength"};
    case ToolType::Probe:
        return {"neckDiameter", "triggerOffset"};
    case ToolType::TurningInsert:
        return {"inscribedCircle", "noseRadius", "thickness", "reliefAngle", "cuttingEdge"};
    case ToolType::GroovingInsert:
    case ToolType::PartingInsert:
        return {"noseRadius", "thickness", "reliefAngle", "insertWidth"};
    case ToolType::ThreadingInsert:
        return {"inscribedCircle", "noseRadius", "thickness", "reliefAngle", "insertPitch"};
    case ToolType::BarPuller: // the largest bar it grips (DL-0091)
        return {"tipDiameter"};
    default:
        return {};
    }
}

/// An angle or a length (in mm until the tool's unit is applied): a value may be typed in any
/// unit of its quantity.
UnitSpinBox* makeSpin(bool angle) {
    auto* s = angle ? new UnitSpinBox(Quantity::Angle, degreeText())
                    : new UnitSpinBox(Quantity::Length, lengthUnitText(LengthUnit::Millimeter));
    s->setDecimals(angle ? 2 : 4);
    s->setRange(0.0, angle ? 180.0 : 10000.0);
    return s;
}

QString qs(const std::string& s) {
    return QString::fromStdString(s);
}

std::string ss(const QString& s) {
    return s.toStdString();
}

double unitFactor(LengthUnit unit) {
    return unit == LengthUnit::Inch ? 25.4 : 1.0;
}

// The tool list's type filter, as the filter combo's item data (and the saved setting): "" (all
// types), "family:<id>" or "type:<tool type id>".
QString familyId(tooling::ToolFamily family) {
    switch (family) {
    case tooling::ToolFamily::HoleMaking:
        return QStringLiteral("hole_making");
    case tooling::ToolFamily::Turning:
        return QStringLiteral("turning");
    case tooling::ToolFamily::Probing:
        return QStringLiteral("probing");
    default:
        return QStringLiteral("milling");
    }
}

QString typeId(ToolType type) {
    const std::string_view id = tooling::toString(type);
    return QString::fromUtf8(id.data(), static_cast<qsizetype>(id.size()));
}

// The width an editor in a scroll area needs for its fields to show whole, with the bar that
// scrolls it up and down.
int editorWidth(const QWidget* editor) {
    return editor->minimumSizeHint().width() +
           QApplication::style()->pixelMetric(QStyle::PM_ScrollBarExtent) + 4;
}

const QString kFilterTypeKey = QStringLiteral("toolLibrary/typeFilter");
const QString kFilterMinKey = QStringLiteral("toolLibrary/minDiameter");
const QString kFilterMaxKey = QStringLiteral("toolLibrary/maxDiameter");
/// The Holder box's "From library…" entry (ProjectTools mode).
const QString kFromLibrary = QStringLiteral("fromLibrary");

} // namespace

ToolLibraryDialog::ToolLibraryDialog(tooling::ToolLibrary library, Mode mode, QWidget* parent)
    : QDialog(parent), lib_(std::move(library)), mode_(mode) {
    saved_ = lib_;
    resize(mode == Mode::LibraryFile ? 1320 : 1100, 700); // a library has its folders too
    buildUi();
    rebuildTable();
    applyFilter(false);
    rebuildHolderTable();
    currentHolder_ = lib_.holders.empty() ? -1 : 0;
    if (currentHolder_ >= 0) {
        const QSignalBlocker block(holderTable_);
        holderTable_->selectRow(0);
    }
    updateTitle();
}

void ToolLibraryDialog::setFile(const std::optional<std::filesystem::path>& file) {
    file_ = file;
    updateTitle();
}

void ToolLibraryDialog::updateTitle() {
    if (modified_) {
        // Embedded in the tool libraries window there is no title to carry the mark.
        modified_->setVisible(isModified());
    }
    if (mode_ != Mode::LibraryFile) {
        setWindowTitle(tr("Project Tools"));
        return;
    }
    QString title = lib_.name.empty() ? tr("Tool Library") : QString::fromStdString(lib_.name);
    if (file_) {
        title +=
            QStringLiteral(" - %1").arg(QString::fromStdU16String(file_->filename().u16string()));
    }
    setWindowTitle(isModified() ? title + QStringLiteral(" *") : title);
}

bool ToolLibraryDialog::isModified() const {
    return mode_ == Mode::LibraryFile && !(lib_ == saved_);
}

bool ToolLibraryDialog::maybeSave() {
    if (!isModified()) {
        return true;
    }
    const auto answer = QMessageBox::question(
        this, windowTitle(), tr("Save the changes to this tool library?"),
        QMessageBox::Save | QMessageBox::Discard | QMessageBox::Cancel, QMessageBox::Save);
    if (answer == QMessageBox::Save) {
        return saveFile(false);
    }
    return answer == QMessageBox::Discard;
}

bool ToolLibraryDialog::finishEditing() {
    // Fields commit when they lose focus (editingFinished): a field being typed in (a tool's or
    // holder's name, say, when Escape closes the window) commits now.
    if (QWidget* focused = QApplication::focusWidget(); focused && isAncestorOf(focused)) {
        focused->clearFocus();
    }
    return mode_ != Mode::LibraryFile || maybeSave();
}

void ToolLibraryDialog::reject() {
    if (!finishEditing()) {
        return;
    }
    QDialog::reject();
}

ToolLibraryDialog::~ToolLibraryDialog() {
    if (statusHosted_) {
        delete issues_.data(); // it is the host window's child
    }
}

void ToolLibraryDialog::setEmbedded(QBoxLayout* footer, bool foldersHosted) {
    embedded_ = true;
    foldersHosted_ = foldersHosted && folders_;
    if (foldersHosted_) {
        folders_->hide(); // still what says which folder is shown
    }
    setWindowFlags(Qt::Widget);
    // The window it is part of opens and imports (ToolLibrariesDialog's Import).
    for (QWidget* w : std::initializer_list<QWidget*>{openButton_, importButton_, buttonBox_}) {
        if (w) {
            w->hide();
        }
    }
    layout()->setContentsMargins(0, 0, 0, 0); // the window it is part of has the margins
    if (footer && issues_) {
        // How the library stands, on the line of the window's own buttons.
        footer->insertWidget(0, issues_, 4);
        statusHosted_ = true;
    }
}

void ToolLibraryDialog::hideEvent(QHideEvent* event) {
    if (statusHosted_ && issues_) {
        issues_->hide(); // gone with the editor, which the window deletes later
    }
    QDialog::hideEvent(event);
}

void ToolLibraryDialog::showEvent(QShowEvent* event) {
    if (statusHosted_ && issues_) {
        issues_->show(); // back with the editor (the window was minimized)
    }
    QDialog::showEvent(event);
}

void ToolLibraryDialog::keyPressEvent(QKeyEvent* event) {
    if (embedded_ && event->key() == Qt::Key_Escape) {
        event->ignore(); // the window it is part of closes
        return;
    }
    // The field has committed its value (editingFinished) before the key gets here. A focused
    // button handles Enter itself and never passes it on.
    if (event->key() == Qt::Key_Return || event->key() == Qt::Key_Enter) {
        event->accept();
        return;
    }
    QDialog::keyPressEvent(event);
}

void ToolLibraryDialog::setAddToProjectHandler(AddToProjectHandler handler) {
    addToProject_ = std::move(handler);
    for (QPushButton* button : {copyToProject_, copyHoldersToProject_}) {
        if (button) {
            button->setVisible(static_cast<bool>(addToProject_));
        }
    }
}

std::vector<tooling::Holder> ToolLibraryDialog::selectedHolders() const {
    std::vector<tooling::Holder> holders;
    for (int i : selectedHolderIndices()) {
        holders.push_back(lib_.holders[static_cast<std::size_t>(i)]);
    }
    return holders;
}

std::vector<int> ToolLibraryDialog::selectedHolderIndices() const {
    std::set<int> rows;
    for (const auto& range : holderTable_->selectedRanges()) {
        for (int r = range.topRow(); r <= range.bottomRow(); ++r) {
            if (r < static_cast<int>(lib_.holders.size()) && !holderTable_->isRowHidden(r)) {
                rows.insert(r);
            }
        }
    }
    return {rows.begin(), rows.end()};
}

void ToolLibraryDialog::applyHolderFilter(bool keepCurrent) {
    tooling::HolderFilter filter;
    filter.text = ss(holderFilterText_->text());
    int first = -1;
    for (int r = 0; r < holderTable_->rowCount(); ++r) {
        const bool show = filter.matches(lib_.holders[static_cast<std::size_t>(r)]) ||
                          (keepCurrent && r == currentHolder_);
        holderTable_->setRowHidden(r, !show);
        first = show && first < 0 ? r : first;
    }
    if (!keepCurrent && (currentHolder_ < 0 || holderTable_->isRowHidden(currentHolder_))) {
        if (first < 0) {
            const QSignalBlocker block(holderTable_);
            holderTable_->clearSelection();
            holderTable_->setCurrentCell(-1, -1);
        }
        selectHolder(first);
    }
}

void ToolLibraryDialog::setLibraryHolders(LibrarySource source) {
    libraries_ = std::move(source);
    refreshHolderCombo();
}

std::pair<std::vector<tooling::Tool>, std::vector<tooling::Holder>>
ToolLibraryDialog::selectedTools() const {
    std::vector<tooling::Tool> tools;
    std::vector<tooling::Holder> holders;
    for (int i : selectedToolIndices()) {
        const tooling::Tool& t = lib_.tools[static_cast<std::size_t>(i)];
        tools.push_back(t);
        if (t.holderId) {
            if (const tooling::Holder* h = lib_.findHolder(*t.holderId)) {
                holders.push_back(*h);
            }
        }
    }
    return {std::move(tools), std::move(holders)};
}

std::optional<Uuid> ToolLibraryDialog::selectedPreset() const {
    if (!presets_ || current_ < 0 || current_ >= static_cast<int>(lib_.tools.size())) {
        return std::nullopt;
    }
    const QListWidgetItem* item = presets_->currentItem();
    if (!item || !item->isSelected()) {
        return std::nullopt;
    }
    // The list shows the current tool's presets in their order (loadPresets).
    const auto& presets = lib_.tools[static_cast<std::size_t>(current_)].presets;
    const int row = presets_->row(item);
    if (row < 0 || row >= static_cast<int>(presets.size())) {
        return std::nullopt;
    }
    return presets[static_cast<std::size_t>(row)].id;
}

void ToolLibraryDialog::buildUi() {
    auto* root = new QVBoxLayout(this);

    // Top: the library itself, its name and its file.
    if (mode_ == Mode::LibraryFile) {
        auto* libraryRow = new QHBoxLayout;
        libraryRow->addWidget(new QLabel(tr("Library name")));
        libraryName_ = new QLineEdit(QString::fromStdString(lib_.name));
        libraryName_->setPlaceholderText(tr("For example Mill 1 aluminium"));
        libraryName_->setToolTip(tr("How the library is listed in the tool libraries and in the "
                                    "tool pickers"));
        libraryName_->setMaximumWidth(380);
        libraryRow->addWidget(libraryName_, 2);
        libraryRow->addStretch(1);
        connect(libraryName_, &QLineEdit::editingFinished, this, [this] {
            lib_.name = libraryName_->text().trimmed().toStdString();
            updateTitle();
        });
        modified_ = mutedCaption(tr("Unsaved changes"));
        modified_->setToolTip(tr("The library differs from its file: Save writes it"));
        modified_->hide();
        libraryRow->addWidget(modified_);
        auto* save = new QPushButton(tr("Save"));
        auto* saveAs = new QPushButton(tr("Save As"));
        auto* importTools = new QPushButton(tr("Import"));
        importTools->setObjectName(QStringLiteral("importTools"));
        importTools->setToolTip(tr("Adds the tools of tool libraries exported from Autodesk "
                                   "Fusion as JSON, each file's in a folder of the file's name"));
        importButton_ = importTools;
        auto* open = new QPushButton(tr("Open"));
        openButton_ = open;
        connect(open, &QPushButton::clicked, this, &ToolLibraryDialog::openFile);
        connect(save, &QPushButton::clicked, this, [this] { saveFile(false); });
        connect(saveAs, &QPushButton::clicked, this, [this] { saveFile(true); });
        connect(importTools, &QPushButton::clicked, this, &ToolLibraryDialog::importFromFiles);
        libraryRow->addWidget(save);
        libraryRow->addWidget(saveAs);
        libraryRow->addWidget(importTools);
        libraryRow->addWidget(open);
        root->addLayout(libraryRow);
    }
    auto* splitter = new QSplitter(this);
    splitter->setChildrenCollapsible(false);
    root->addWidget(splitter, 1);

    // Left: the tool list, what is done to its tools above it and what it shows under that.
    auto* left = new QWidget;
    auto* leftLayout = new QVBoxLayout(left); // the style's margins: padding inside the tab

    auto* listButtons = new QHBoxLayout;
    auto* addButton = new QPushButton(tr("New Tool"));
    addButton->setToolTip(tr("Adds a tool of the type you pick"));
    auto* addMenu = new QMenu(addButton);
    // The tool types and the solid boring bar (no type of its own: nullopt), in one sorted list.
    Named<std::optional<ToolType>> newTools{{tr("Solid boring bar"), std::nullopt}};
    for (const auto& [name, t] : toolTypesByName()) {
        newTools.emplace_back(name, t);
    }
    sortByName(newTools);
    for (const auto& entry : newTools) {
        if (const std::optional<ToolType> type = entry.second) {
            addMenu->addAction(entry.first, this, [this, t = *type] { addTool(t); });
        } else {
            addMenu->addAction(entry.first, this, &ToolLibraryDialog::addSolidBoringBar)
                ->setToolTip(tr("One piece of carbide with no insert or holder, such as a micro "
                                "boring bar, set by the dimensions it is sold by"));
        }
    }
    addButton->setMenu(addMenu);
    listButtons->addWidget(addButton);
    auto* duplicate = new QPushButton(tr("Duplicate"));
    duplicate->setToolTip(tr("Copies the selected tool"));
    connect(duplicate, &QPushButton::clicked, this, &ToolLibraryDialog::duplicateTool);
    listButtons->addWidget(duplicate);
    auto* remove = new QPushButton(tr("Delete"));
    remove->setToolTip(tr("Deletes the selected tools"));
    connect(remove, &QPushButton::clicked, this, &ToolLibraryDialog::deleteTools);
    listButtons->addWidget(remove);
    if (mode_ == Mode::LibraryFile) {
        auto* folderButton = new QPushButton(tr("Folder"));
        folderButton->setToolTip(tr("Folders organize the library's tools: make, rename and "
                                    "delete them, and move the selected tools into one"));
        auto* folderMenu = new QMenu(folderButton);
        connect(folderMenu, &QMenu::aboutToShow, this, [this, folderMenu] {
            folderMenu->clear();
            fillFolderMenu(folderMenu);
        });
        folderButton->setMenu(folderMenu);
        listButtons->addWidget(folderButton);
    }
    listButtons->addStretch(1);
    if (mode_ == Mode::LibraryFile) {
        copyToProject_ = new QPushButton(tr("Copy to Project"));
        copyToProject_->setToolTip(tr("Copies the selected tools, with the holders they use, "
                                      "into the open project"));
        copyToProject_->setVisible(false);
        connect(copyToProject_, &QPushButton::clicked, this, [this] {
            const auto [tools, holders] = selectedTools();
            if (!tools.empty() && addToProject_) {
                addToProject_(tools, holders);
            }
        });
        listButtons->addWidget(copyToProject_);
    }
    leftLayout->addLayout(listButtons);
    leftLayout->addSpacing(4);

    // Filters: text, type or family, diameter range. The type and diameter are kept per user.
    filterText_ = new QLineEdit;
    filterText_->setPlaceholderText(tr("Search name, number, vendor or part numbers"));
    filterText_->setClearButtonEnabled(true);
    auto* searchRow = new QHBoxLayout;
    searchRow->addWidget(filterText_, 1);
    leftLayout->addLayout(searchRow);
    auto* filterRow = new QHBoxLayout;
    filterType_ = new QComboBox;
    filterType_->setToolTip(tr("Show one family or one type of tool"));
    filterType_->addItem(tr("All types"), QString());
    Named<QString> families{{tr("Milling"), QStringLiteral("family:milling")},
                            {tr("Hole making"), QStringLiteral("family:hole_making")},
                            {tr("Turning"), QStringLiteral("family:turning")},
                            {tr("Probing"), QStringLiteral("family:probing")}};
    sortByName(families);
    for (const auto& [name, id] : families) {
        filterType_->addItem(name, id);
    }
    filterType_->insertSeparator(filterType_->count());
    for (const auto& [name, t] : toolTypesByName()) {
        filterType_->addItem(name, QStringLiteral("type:") + typeId(t));
    }
    // The longest type's name does not set the list's width.
    filterType_->setSizeAdjustPolicy(QComboBox::AdjustToMinimumContentsLengthWithIcon);
    filterType_->setMinimumContentsLength(12);
    searchRow->addWidget(filterType_);
    const LengthUnit filterUnit = preferredUnit();
    filterMin_ = new LengthSpinBox(0.0, filterUnit, 0.0, 10000.0);
    filterMax_ = new LengthSpinBox(0.0, filterUnit, 0.0, 10000.0);
    filterMin_->setToolTip(tr("Smallest diameter shown; Any = no limit"));
    filterMax_->setToolTip(tr("Largest diameter shown; Any = no limit"));
    for (LengthSpinBox* spin : {filterMin_, filterMax_}) {
        spin->setSpecialValueText(tr("Any"));
    }
    filterRow->addWidget(mutedCaption(tr("Diameter")));
    filterRow->addWidget(filterMin_);
    filterRow->addWidget(mutedCaption(tr("to")));
    filterRow->addWidget(filterMax_);
    filterRow->addStretch(1);
    auto* clearFilter = new QPushButton(tr("Clear Filters"));
    clearFilter->setToolTip(tr("Show every tool"));
    filterRow->addWidget(clearFilter);
    leftLayout->addLayout(filterRow);
    {
        const QSettings settings;
        const int typeIndex = filterType_->findData(settings.value(kFilterTypeKey).toString());
        filterType_->setCurrentIndex(std::max(0, typeIndex));
        filterMin_->setMm(settings.value(kFilterMinKey, 0.0).toDouble());
        filterMax_->setMm(settings.value(kFilterMaxKey, 0.0).toDouble());
    }
    auto saveFilter = [this] {
        QSettings settings;
        settings.setValue(kFilterTypeKey, filterType_->currentData().toString());
        settings.setValue(kFilterMinKey, filterMin_->mm());
        settings.setValue(kFilterMaxKey, filterMax_->mm());
        applyFilter(false);
    };
    connect(filterText_, &QLineEdit::textChanged, this, [this] { applyFilter(false); });
    connect(filterType_, &QComboBox::currentIndexChanged, this, saveFilter);
    connect(filterMin_, &LengthSpinBox::mmChanged, this, saveFilter);
    connect(filterMax_, &LengthSpinBox::mmChanged, this, saveFilter);
    connect(clearFilter, &QPushButton::clicked, this, [this] {
        setCurrentFolder(QString());
        setToolFilter({});
    });

    table_ = new QTableWidget(0, 4);
    table_->setHorizontalHeaderLabels({tr("T"), tr("Name"), tr("Type"), tr("Ø")});
    table_->horizontalHeader()->setSectionResizeMode(QHeaderView::ResizeToContents);
    table_->horizontalHeader()->setSectionResizeMode(1, QHeaderView::Stretch);
    table_->verticalHeader()->hide();
    table_->setWordWrap(false); // a long name ends in "..." on its one line
    table_->setSelectionBehavior(QAbstractItemView::SelectRows);
    table_->setEditTriggers(QAbstractItemView::NoEditTriggers);
    // Sorted by tool number like a machine's tool table; a header click sorts by its column.
    table_->horizontalHeader()->setSectionsClickable(true);
    table_->horizontalHeader()->setSortIndicatorShown(true);
    table_->horizontalHeader()->setSortIndicator(sortColumn_, sortOrder_);
    connect(table_->horizontalHeader(), &QHeaderView::sortIndicatorChanged, this,
            [this](int column, Qt::SortOrder order) {
                if (column != sortColumn_ && order != Qt::AscendingOrder) {
                    // Qt starts a new column descending: start it ascending, as a list reads.
                    table_->horizontalHeader()->setSortIndicator(column, Qt::AscendingOrder);
                    return;
                }
                sortColumn_ = column;
                sortOrder_ = order;
                const int current = current_;
                rebuildTable();
                selectTool(current);
            });
    if (mode_ == Mode::LibraryFile) {
        // The library's folders beside its tools: a click shows a folder's tools and those of
        // the folders in it.
        folders_ = new QTreeWidget;
        folders_->setObjectName(QStringLiteral("toolFolders"));
        folders_->setHeaderHidden(true);
        folders_->setContextMenuPolicy(Qt::CustomContextMenu);
        auto* listSplitter = new QSplitter(Qt::Horizontal);
        listSplitter->addWidget(folders_);
        listSplitter->addWidget(table_);
        listSplitter->setStretchFactor(0, 0);
        listSplitter->setStretchFactor(1, 1);
        listSplitter->setSizes({135, 450}); // the tools get the room: their columns show whole
        leftLayout->addWidget(listSplitter, 1);
        connect(folders_, &QTreeWidget::currentItemChanged, this, [this] {
            applyFilter(false);
            emit currentFolderChanged();
        });
        connect(folders_, &QWidget::customContextMenuRequested, this, [this](const QPoint& at) {
            QMenu menu(this);
            fillFolderMenu(&menu);
            menu.exec(folders_->viewport()->mapToGlobal(at));
        });
    } else {
        leftLayout->addWidget(table_, 1);
    }
    filterCount_ = mutedCaption(QString());
    leftLayout->addWidget(filterCount_);
    connect(table_, &QTableWidget::currentCellChanged, this, [this](int row, int, int, int) {
        selectTool(row >= 0 && row < static_cast<int>(rows_.size())
                       ? rows_[static_cast<std::size_t>(row)]
                       : -1);
    });

    lists_ = new QTabWidget;
    lists_->addTab(left, tr("Tools"));
    lists_->addTab(buildHolderList(), tr("Holders"));
    splitter->addWidget(lists_);
    connect(lists_, &QTabWidget::currentChanged, this, [this](int tab) { showHolders(tab == 1); });

    // Middle: the selected tool, in sections that fold away.
    toolEditor_ = new QWidget;
    auto* editorLayout = new QVBoxLayout(toolEditor_);
    const auto addSection = [&](const char* key, const QString& title) {
        auto* section =
            new FoldSection(QStringLiteral("toolLibrary/toolSection/") + QLatin1String(key), title);
        auto* form = new QFormLayout;
        form->setContentsMargins(0, 0, 0, 0);
        section->body()->addLayout(form);
        editorLayout->addWidget(section);
        toolForms_.push_back({section, form});
        return form;
    };
    QFormLayout* identity = addSection("tool", tr("Tool"));
    QFormLayout* geometry = addSection("geometry", tr("Geometry"));
    QFormLayout* mounting = addSection("holder", tr("Holder"));
    QFormLayout* catalogue = addSection("catalogue", tr("Material and vendor"));
    holderSection_ = toolForms_[2].section;
    editorLayout->addStretch(1);

    number_ = new QSpinBox;
    if (mode_ == Mode::LibraryFile) {
        // A library's tool may have no number: it gets one in the project that uses it.
        number_->setRange(0, 99999);
        number_->setSpecialValueText(tr("None"));
        number_->setToolTip(tr("The tool's number on the machine. None, or a number another "
                               "tool has, is fine in a library: the tool gets its number in "
                               "the project that uses it"));
    } else {
        number_->setRange(1, 99999);
    }
    name_ = new QLineEdit;
    name_->setObjectName(QStringLiteral("toolName"));
    type_ = new QComboBox;
    for (const auto& [name, t] : toolTypesByName()) {
        type_->addItem(name, static_cast<int>(t));
    }
    // What the disabled editor shows while there is no tool.
    type_->setCurrentIndex(type_->findData(static_cast<int>(tooling::allToolTypes().front())));
    material_ = new QLineEdit;
    coating_ = new QLineEdit;
    vendor_ = new QLineEdit;
    partNumber_ = new QLineEdit;
    productUrl_ = new QLineEdit;
    productUrl_->setObjectName(QStringLiteral("toolProductUrl"));
    insertPartNumber_ = new QLineEdit;
    insertPartNumber_->setObjectName(QStringLiteral("toolInsertPartNumber"));
    insertUrl_ = new QLineEdit;
    insertUrl_->setObjectName(QStringLiteral("toolInsertUrl"));
    comment_ = new QLineEdit;
    holder_ = new QComboBox;
    holder_->setObjectName(QStringLiteral("toolHolder"));
    holderNote_ = new QLabel;
    holderNote_->setObjectName(QStringLiteral("toolHolderNote"));
    holderNote_->setWordWrap(true);
    locking_ = new QComboBox;
    locking_->setObjectName(QStringLiteral("toolLocking"));
    locking_->addItem(tr("Not set: any clamping"),
                      static_cast<int>(tooling::InsertLocking::NotSet));
    locking_->addItem(tr("Cylindrical hole: lever or top and hole clamping (P, M)"),
                      static_cast<int>(tooling::InsertLocking::CylindricalHole));
    locking_->addItem(tr("No hole: top clamping (C)"),
                      static_cast<int>(tooling::InsertLocking::NoHole));
    locking_->addItem(tr("Countersunk hole: screw (S)"),
                      static_cast<int>(tooling::InsertLocking::CountersunkHole));
    locking_->setToolTip(tr("How the insert is held, by the hole it has: only holders with a "
                            "clamping that takes it are offered"));
    // Long texts show in the open list; the form stays as narrow as the rest of the editor.
    for (QComboBox* combo : {holder_, locking_}) {
        combo->setSizeAdjustPolicy(QComboBox::AdjustToMinimumContentsLengthWithIcon);
        combo->setMinimumContentsLength(14);
    }
    stickout_ = makeSpin(false);
    gauge_ = makeSpin(false);
    flutes_ = new QSpinBox;
    flutes_->setRange(1, 64);
    orientation_ = new QSpinBox;
    orientation_->setRange(1, 9);
    hand_ = new QComboBox;
    hand_->addItems({QStringLiteral("N"), QStringLiteral("L"), QStringLiteral("R")});
    insertShape_ = new QComboBox;
    for (const tooling::InsertShape& s : tooling::insertShapes()) {
        insertShape_->addItem(tr("%1: %2").arg(QChar::fromLatin1(s.letter),
                                               QCoreApplication::translate("Tooling", s.name)),
                              QString(QChar::fromLatin1(s.letter)));
    }
    insertShape_->setObjectName(QStringLiteral("insertShape"));
    insertShape_->setToolTip(tr("The insert's shape letter (ISO 1832): its corner angle and "
                                "outline, for the toolpaths and the simulation"));

    // What the tool is.
    identity->addRow(tr("Number"), number_);
    identity->addRow(tr("Name"), name_);
    identity->addRow(tr("Type"), type_);
    unit_ = new QComboBox;
    unit_->addItem(tr("Millimetres"));
    unit_->addItem(tr("Inches"));
    unit_->setToolTip(tr("The unit this tool's dimensions and cutting data are shown in"));
    identity->addRow(tr("Units"), unit_);

    // Its sizes: the rows its type has.
    for (const auto& f : kMillFields) {
        auto* spin = makeSpin(f.angle);
        lengths_.insert(QString::fromLatin1(f.id), spin);
        spin->setObjectName(QString::fromLatin1(f.id));
        geometry->addRow(tr(f.label), spin);
    }
    lengths_["cornerChamfer"]->setSpecialValueText(tr("None"));
    lengths_["cornerChamfer"]->setToolTip(
        tr("A 45° chamfer at the end mill's corner, of this size along the bottom and up the "
           "side. Toolpaths are laid out as for a sharp corner: the chamfer stays in the "
           "corner between a floor and a wall"));
    lengths_["bodyLength"]->setSpecialValueText(tr("Same as the edge"));
    lengths_["bodyLength"]->setToolTip(
        tr("The height of the cutter body from its bottom, at its widest diameter: what the "
           "simulation and the collision checks take for it above the cutting edge"));
    widest_ = new QLabel;
    widest_->setObjectName(QStringLiteral("widestDiameter"));
    widest_->setToolTip(tr("The diameter at the top of the cutting edge: the diameter, and what "
                           "the lead angle adds over the edge's height on each side"));
    geometry->addRow(tr("Widest diameter"), widest_);
    threadHand_ = new QComboBox;
    threadHand_->addItem(tr("Right hand"));
    threadHand_->addItem(tr("Left hand"));
    threadHand_->setObjectName(QStringLiteral("threadHand"));
    threadHand_->setToolTip(tr("The thread this tap cuts: left hand runs the spindle the other way "
                               "(M04) and on the control's left-hand tap cycle"));
    geometry->addRow(tr("Thread hand"), threadHand_);
    threadForm_ = new QComboBox;
    threadForm_->addItem(tr("Multi-form: one pitch"));
    threadForm_->addItem(tr("Single point: a range of pitches"));
    threadForm_->setObjectName(QStringLiteral("threadForm"));
    threadForm_->setToolTip(
        tr("A multi-form thread mill has the whole thread's forms on its flutes, for one pitch. "
           "A single-point one has one tooth form and cuts any pitch in its range, one turn per "
           "pitch: the operation gives the pitch"));
    // Above the pitch it decides: the one pitch, or the range.
    int pitchRow = 0;
    QFormLayout::ItemRole pitchRole{};
    geometry->getWidgetPosition(lengths_["threadPitch"], &pitchRow, &pitchRole);
    geometry->insertRow(pitchRow, tr("Thread form"), threadForm_);
    lengths_["minPitch"]->setToolTip(tr("The finest pitch this single-point thread mill cuts"));
    lengths_["maxPitch"]->setToolTip(tr("The coarsest pitch this single-point thread mill cuts"));
    // 0 means the shank is as wide as the cutter (and follows it).
    lengths_["shankDiameter"]->setSpecialValueText(tr("Same as diameter"));
    lengths_["neckDiameter"]->setSpecialValueText(tr("None"));
    geometry->addRow(tr("Flutes"), flutes_);
    geometry->addRow(tr("Insert shape"), insertShape_);
    for (const auto& f : kInsertFields) {
        auto* spin = makeSpin(f.angle);
        lengths_.insert(QString::fromLatin1(f.id), spin);
        spin->setObjectName(QString::fromLatin1(f.id));
        geometry->addRow(tr(f.label), spin);
    }
    for (const auto& f : kSolidFields) {
        auto* spin = makeSpin(f.angle);
        lengths_.insert(QString::fromLatin1(f.id), spin);
        spin->setObjectName(QString::fromLatin1(f.id));
        geometry->addRow(tr(f.label), spin);
    }
    lengths_["solidOverhang"]->setSpecialValueText(tr("Overall length"));
    lengths_["solidOverhang"]->setToolTip(
        tr("How far it may reach out of its sleeve: deeper toolpaths are refused"));
    lengths_["solidDepth"]->setSpecialValueText(tr("Not stated"));
    lengths_["solidDepth"]->setToolTip(
        tr("The largest depth of cut: a rough with more is refused"));
    lengths_["solidMinBore"]->setToolTip(tr("The smallest bore it fits, tip to back of the head"));
    lengths_["solidTip"]->setToolTip(tr("From the shank's axis to the tip"));
    lengths_["cuttingEdge"]->setSpecialValueText(tr("As on a 93-95° holder"));
    lengths_["cuttingEdge"]->setToolTip(
        tr("The angle of the insert's leading edge to the feed towards the chuck, which places "
           "the insert for the toolpaths and the simulation. An ISO holder sets it."));
    geometry->addRow(tr("Hand"), hand_);
    geometry->addRow(tr("Orientation"), orientation_);

    // How it sits in the machine.
    holder_->setToolTip(tr("The holder this tool sits in, among the library's holders for this "
                           "kind of tool that fit its insert: shape, size, clearance and locking "
                           "style (the Holders tab manages them). An ISO turning holder sets the "
                           "insert's hand, orientation and cutting edge angle."));
    stickout_->setToolTip(tr("How far the tool comes out of the holder: from the holder's face to "
                             "the tool tip; 0 = the overall length"));
    stickout_->setSpecialValueText(tr("Overall length"));
    gauge_->setToolTip(tr("The assembly's length from the spindle gauge line to the tool tip: the "
                          "stickout plus the holder's height (the stickout alone without a "
                          "holder). The machine's tool length, the simulation and the post use "
                          "it; setting it sets the stickout."));
    mounting->addRow(tr("Locking style"), locking_);
    mounting->addRow(tr("Holder"), holder_);
    mounting->addRow(QString(), holderNote_);
    mounting->addRow(tr("Stickout"), stickout_);
    mounting->addRow(tr("Gauge length"), gauge_);
    live_ = new QCheckBox(tr("Live tool"));
    live_->setObjectName(QStringLiteral("toolLive"));
    live_->setToolTip(tr("Live or static, for every operation that uses this tool. On a lathe a "
                         "live tool turns itself in a driven (live) holder while the part stands "
                         "still; a static one stands still while the spindle turns the part, on "
                         "its axis. A drill, spot drill, centre drill, reamer, boring bar or tap "
                         "can be either. A milling cutter is always live, a turning tool always "
                         "static."));
    mounting->addRow(QString(), live_);

    // What it is made of and where it comes from.
    catalogue->addRow(tr("Material"), material_);
    catalogue->addRow(tr("Coating"), coating_);
    catalogue->addRow(tr("Vendor"), vendor_);
    catalogue->addRow(tr("Part number"), partNumber_);
    catalogue->addRow(tr("Product URL"), productUrl_);
    catalogue->addRow(tr("Insert part number"), insertPartNumber_);
    catalogue->addRow(tr("Insert URL"), insertUrl_);
    catalogue->addRow(tr("Comment"), comment_);
    chainTabOrder(toolForms_);

    auto* scroll = new QScrollArea;
    scroll->setFrameShape(QFrame::NoFrame);
    scroll->setWidget(toolEditor_);
    scroll->setWidgetResizable(true);
    scroll->setMinimumWidth(editorWidth(toolEditor_)); // the fields show whole
    editors_ = new QStackedWidget;
    editors_->addWidget(scroll);
    editors_->addWidget(buildHolderEditor());
    splitter->addWidget(editors_);

    // Right: the drawing of the tool, and its cutting presets.
    auto* right = new QWidget;
    auto* rightLayout = new QVBoxLayout(right);
    rightLayout->setContentsMargins(0, 0, 0, 0);
    preview_ = new ToolProfileView;
    rightLayout->addWidget(preview_, 2);
    // A click on a holder's outline picks its row.
    connect(preview_, &ToolProfileView::holderPointClicked, this, [this](int point) {
        if (editors_->currentIndex() == 1 && point < holderPoints_->rowCount()) {
            holderPoints_->setCurrentCell(point, 0);
            holderPoints_->selectRow(point);
        }
    });
    presetsBox_ =
        new FoldSection(QStringLiteral("toolLibrary/presetsSection"), tr("Cutting presets"));
    presets_ = new QListWidget;
    presets_->setToolTip(tr("Double-click a preset to edit it"));
    presets_->setTextElideMode(Qt::ElideRight); // one line per preset
    presets_->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    presetsBox_->body()->addWidget(presets_, 1);
    auto* presetButtons = new QHBoxLayout;
    editPresets_ = new QPushButton(tr("Edit Presets"));
    auto* addPreset = new QPushButton(tr("Add Preset"));
    presetButtons->addWidget(editPresets_);
    presetButtons->addWidget(addPreset);
    presetButtons->addStretch();
    presetsBox_->body()->addLayout(presetButtons);
    rightLayout->addWidget(presetsBox_, 1);
    splitter->addWidget(right);
    splitter->setStretchFactor(0, 1); // a wider window gives the room to the lists
    splitter->setStretchFactor(1, 0);
    splitter->setStretchFactor(2, 0);
    // The editor and the drawing start at the width they need; the lists have the rest.
    right->setMinimumWidth(235);
    splitter->setSizes({4000, 1, 1});

    connect(editPresets_, &QPushButton::clicked, this,
            [this] { editPresets(std::max(0, presets_->currentRow())); });
    connect(presets_, &QListWidget::itemDoubleClicked, this,
            [this](QListWidgetItem* item) { editPresets(presets_->row(item)); });
    connect(addPreset, &QPushButton::clicked, this, [this] { editPresets(-1); });

    // Bottom: how the library stands, then the window's own buttons.
    auto* bottom = new QHBoxLayout;
    issues_ = new QLabel;
    issues_->setWordWrap(true);
    bottom->addWidget(issues_, 1);
    auto* buttons = new QDialogButtonBox(mode_ == Mode::ProjectTools
                                             ? QDialogButtonBox::Ok | QDialogButtonBox::Cancel
                                             : QDialogButtonBox::Close);
    buttonBox_ = buttons;
    connect(buttons, &QDialogButtonBox::accepted, this, [this] {
        if (!issues().empty() &&
            QMessageBox::question(this, windowTitle(),
                                  tr("The tool list has problems (see the bottom of the dialog). "
                                     "Apply anyway?")) != QMessageBox::Yes) {
            return;
        }
        accept();
    });
    connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::reject);
    bottom->addWidget(buttons);
    root->addLayout(bottom);

    // Every editor commits immediately.
    for (auto* line : {name_, material_, coating_, vendor_, partNumber_, productUrl_,
                       insertPartNumber_, insertUrl_, comment_}) {
        connect(line, &QLineEdit::editingFinished, this, &ToolLibraryDialog::commitEditor);
    }
    for (auto* spin : {number_, flutes_, orientation_}) {
        connect(spin, &QSpinBox::valueChanged, this, &ToolLibraryDialog::commitEditor);
    }
    connect(threadHand_, &QComboBox::currentIndexChanged, this, &ToolLibraryDialog::commitEditor);
    connect(threadForm_, &QComboBox::currentIndexChanged, this, &ToolLibraryDialog::commitEditor);
    for (auto* spin : lengths_) {
        connect(spin, &QDoubleSpinBox::valueChanged, this, &ToolLibraryDialog::commitEditor);
    }
    connect(stickout_, &QDoubleSpinBox::valueChanged, this, &ToolLibraryDialog::commitEditor);
    connect(live_, &QCheckBox::toggled, this, &ToolLibraryDialog::commitEditor);
    connect(gauge_, &QDoubleSpinBox::valueChanged, this, &ToolLibraryDialog::commitGauge);
    for (auto* combo : {type_, holder_, hand_, unit_, insertShape_, locking_}) {
        connect(combo, &QComboBox::currentIndexChanged, this, &ToolLibraryDialog::commitEditor);
    }
}

void ToolLibraryDialog::setRowVisible(QWidget* field, bool on) {
    for (const FormSection& part : toolForms_) {
        int row = -1;
        part.form->getWidgetPosition(field, &row, nullptr);
        if (row >= 0) {
            part.form->setRowVisible(row, on);
            return;
        }
    }
}

QLabel* ToolLibraryDialog::rowLabel(QWidget* field) const {
    for (const FormSection& part : toolForms_) {
        if (auto* label = qobject_cast<QLabel*>(part.form->labelForField(field))) {
            return label;
        }
    }
    return nullptr;
}

void ToolLibraryDialog::tidySections(const std::vector<FormSection>& parts, bool hideEmpty) {
    // A section with no row left to show goes; the fields of the others start in one column.
    int width = 0;
    std::vector<QWidget*> labels;
    for (const FormSection& part : parts) {
        bool any = false;
        for (int r = 0; r < part.form->rowCount(); ++r) {
            if (!part.form->isRowVisible(r)) {
                continue;
            }
            any = true;
            const QLayoutItem* item = part.form->itemAt(r, QFormLayout::LabelRole);
            if (QWidget* label = item ? item->widget() : nullptr) {
                label->setMinimumWidth(0);
                if (!part.section->isHidden() || hideEmpty) {
                    labels.push_back(label);
                    width = std::max(width, label->sizeHint().width());
                }
            }
        }
        if (hideEmpty) {
            part.section->setVisible(any);
        }
    }
    for (QWidget* label : labels) {
        label->setMinimumWidth(width);
    }
}

void ToolLibraryDialog::chainTabOrder(const std::vector<FormSection>& parts) {
    // Tab goes down the editor as it reads: a section's title, then its fields.
    QWidget* before = nullptr;
    const auto next = [&](QWidget* widget) {
        if (before && widget) {
            QWidget::setTabOrder(before, widget);
        }
        before = widget ? widget : before;
    };
    for (const FormSection& part : parts) {
        next(part.section->header());
        for (int r = 0; r < part.form->rowCount(); ++r) {
            const QLayoutItem* item = part.form->itemAt(r, QFormLayout::FieldRole);
            next(item ? item->widget() : nullptr);
        }
    }
}

tooling::Tool* ToolLibraryDialog::currentTool() {
    if (current_ < 0 || current_ >= static_cast<int>(lib_.tools.size())) {
        return nullptr;
    }
    return &lib_.tools[static_cast<std::size_t>(current_)];
}

void ToolLibraryDialog::sortRows() {
    rows_.resize(lib_.tools.size());
    std::iota(rows_.begin(), rows_.end(), 0);
    const auto byNumberThenName = [this](int a, int b) {
        const tooling::Tool& ta = lib_.tools[static_cast<std::size_t>(a)];
        const tooling::Tool& tb = lib_.tools[static_cast<std::size_t>(b)];
        if (ta.number != tb.number) {
            return ta.number < tb.number ? -1 : 1;
        }
        return QString::localeAwareCompare(qs(ta.name), qs(tb.name));
    };
    const auto byColumn = [this](int a, int b) {
        const tooling::Tool& ta = lib_.tools[static_cast<std::size_t>(a)];
        const tooling::Tool& tb = lib_.tools[static_cast<std::size_t>(b)];
        switch (sortColumn_) {
        case 1:
            return QString::localeAwareCompare(qs(ta.name), qs(tb.name));
        case 2:
            return QString::localeAwareCompare(trToolType(ta.type), trToolType(tb.type));
        case 3: {
            // Turning tools show no diameter: they sort as the smallest.
            const double da = tooling::isTurningTool(ta.type) ? -1.0 : ta.mill.diameter;
            const double db = tooling::isTurningTool(tb.type) ? -1.0 : tb.mill.diameter;
            return da < db ? -1 : (db < da ? 1 : 0);
        }
        default:
            return 0;
        }
    };
    const bool descending = sortOrder_ == Qt::DescendingOrder;
    std::stable_sort(rows_.begin(), rows_.end(), [&](int a, int b) {
        int c = byColumn(a, b);
        if (c == 0) {
            c = byNumberThenName(a, b);
        }
        return descending ? c > 0 : c < 0;
    });
}

void ToolLibraryDialog::fillRow(int row) {
    const tooling::Tool& t =
        lib_.tools[static_cast<std::size_t>(rows_[static_cast<std::size_t>(row)])];
    const QString texts[] = {
        t.number > 0 ? QString::number(t.number) : QString(), qs(t.name), trToolType(t.type),
        tooling::isTurningTool(t.type) ? QString() : formatLength(t.mill.diameter, t.unit)};
    for (int c = 0; c < 4; ++c) {
        if (QTableWidgetItem* item = table_->item(row, c)) {
            item->setText(texts[c]);
        } else {
            table_->setItem(row, c, new QTableWidgetItem(texts[c]));
        }
    }
}

void ToolLibraryDialog::selectPreset(const Uuid& id) {
    const tooling::Tool* t = currentTool();
    for (std::size_t i = 0; t && i < t->presets.size(); ++i) {
        if (t->presets[i].id == id) {
            presets_->setCurrentRow(static_cast<int>(i)); // the rows are the presets' order
            return;
        }
    }
}

int ToolLibraryDialog::rowOfTool(int index) const {
    const auto it = std::find(rows_.begin(), rows_.end(), index);
    return it == rows_.end() ? -1 : static_cast<int>(it - rows_.begin());
}

void ToolLibraryDialog::rebuildTable() {
    const QSignalBlocker block(table_);
    sortRows();
    table_->setRowCount(static_cast<int>(rows_.size()));
    for (int r = 0; r < table_->rowCount(); ++r) {
        fillRow(r);
    }
    if (const int row = rowOfTool(current_); row >= 0 && table_->currentRow() != row) {
        table_->selectRow(row);
    }
    rebuildFolders();
    applyFilter(true);
    refreshHolderCombo();
    updateIssues();
}

tooling::ToolFilter ToolLibraryDialog::toolFilter() const {
    tooling::ToolFilter filter;
    filter.text = ss(filterText_->text());
    const QString typeFilter = filterType_->currentData().toString();
    if (typeFilter.startsWith(QStringLiteral("family:"))) {
        for (auto family : {tooling::ToolFamily::Milling, tooling::ToolFamily::HoleMaking,
                            tooling::ToolFamily::Turning, tooling::ToolFamily::Probing}) {
            if (typeFilter.mid(7) == familyId(family)) {
                filter.family = family;
            }
        }
    } else if (typeFilter.startsWith(QStringLiteral("type:"))) {
        filter.type = tooling::parseToolType(ss(typeFilter.mid(5)));
    }
    filter.minDiameter = filterMin_->mm();
    filter.maxDiameter = filterMax_->mm();
    if (const QString folder = currentFolder(); !folder.isEmpty()) {
        filter.folder = ss(folder);
    }
    return filter;
}

void ToolLibraryDialog::setToolFilter(const tooling::ToolFilter& filter) {
    {
        const QSignalBlocker b1(filterText_), b2(filterType_), b3(filterMin_), b4(filterMax_);
        filterText_->setText(qs(filter.text));
        QString typeFilter;
        if (filter.type) {
            typeFilter = QStringLiteral("type:") + typeId(*filter.type);
        } else if (filter.family) {
            typeFilter = QStringLiteral("family:") + familyId(*filter.family);
        }
        filterType_->setCurrentIndex(std::max(0, filterType_->findData(typeFilter)));
        filterMin_->setMm(filter.minDiameter);
        filterMax_->setMm(filter.maxDiameter);
    }
    QSettings settings;
    settings.setValue(kFilterTypeKey, filterType_->currentData().toString());
    settings.setValue(kFilterMinKey, filterMin_->mm());
    settings.setValue(kFilterMaxKey, filterMax_->mm());
    applyFilter(false);
}

void ToolLibraryDialog::applyFilter(bool keepCurrent) {
    const tooling::ToolFilter filter = toolFilter();
    const int total = table_->rowCount();
    int shown = 0;
    int first = -1;
    for (int r = 0; r < total; ++r) {
        const int index = rows_[static_cast<std::size_t>(r)];
        const bool show = filter.matches(lib_.tools[static_cast<std::size_t>(index)]) ||
                          (keepCurrent && index == current_);
        table_->setRowHidden(r, !show);
        if (show) {
            ++shown;
            first = first < 0 ? index : first;
        }
    }
    filterCount_->setText(shown == total ? tr("%n tool(s)", nullptr, total)
                                         : tr("%1 of %n tool(s) shown", nullptr, total).arg(shown));
    if (!keepCurrent && (current_ < 0 || table_->isRowHidden(rowOfTool(current_)))) {
        selectTool(first);
    }
}

std::vector<int> ToolLibraryDialog::selectedToolIndices() const {
    std::set<int> indices;
    for (const auto& range : table_->selectedRanges()) {
        for (int r = range.topRow(); r <= range.bottomRow(); ++r) {
            if (!table_->isRowHidden(r)) {
                indices.insert(rows_[static_cast<std::size_t>(r)]);
            }
        }
    }
    return {indices.begin(), indices.end()};
}

void ToolLibraryDialog::refreshCurrentRow() {
    const tooling::Tool* t = currentTool();
    if (!t) {
        return;
    }
    const QSignalBlocker block(table_);
    const std::vector<int> before = rows_;
    sortRows();
    if (rows_ == before) {
        fillRow(rowOfTool(current_));
        return;
    }
    // A new number or name moves the tool in the list: the rows follow, the selection stays.
    for (int r = 0; r < table_->rowCount(); ++r) {
        fillRow(r);
    }
    table_->selectRow(rowOfTool(current_));
    applyFilter(true);
}

void ToolLibraryDialog::selectTool(int index) {
    current_ = index;
    const int row = rowOfTool(index);
    if (row < 0) {
        const QSignalBlocker block(table_);
        table_->clearSelection();
    } else if (table_->currentRow() != row || !table_->item(row, 0) ||
               !table_->item(row, 0)->isSelected()) {
        // Also when it is the current row but no longer selected (after a list that showed
        // nothing): the tool in the editor is the one highlighted.
        const QSignalBlocker block(table_);
        table_->selectRow(row);
    }
    loadEditor();
}

void ToolLibraryDialog::loadEditor() {
    const tooling::Tool* t = currentTool();
    toolEditor_->setEnabled(t != nullptr);
    if (!t) {
        loadPresets();
        return;
    }
    loading_ = true;
    const double f = unitFactor(t->unit);
    unit_->setCurrentIndex(t->unit == LengthUnit::Inch ? 1 : 0);
    applyUnitSuffixes(t->unit);
    number_->setValue(t->number);
    name_->setText(qs(t->name));
    type_->setCurrentIndex(type_->findData(static_cast<int>(t->type)));
    material_->setText(qs(t->material));
    coating_->setText(qs(t->coating));
    vendor_->setText(qs(t->vendor));
    partNumber_->setText(qs(t->partNumber));
    productUrl_->setText(qs(t->productUrl));
    insertPartNumber_->setText(qs(t->insertPartNumber));
    insertUrl_->setText(qs(t->insertUrl));
    comment_->setText(qs(t->comment));
    const tooling::MillGeometry& g = t->mill;
    lengths_["diameter"]->setValue(g.diameter / f);
    lengths_["cornerRadius"]->setValue(g.cornerRadius / f);
    lengths_["fluteLength"]->setValue(g.fluteLength / f);
    lengths_["overallLength"]->setValue(g.overallLength / f);
    lengths_["shankDiameter"]->setValue(g.shankDiameter / f);
    lengths_["tipAngle"]->setValue(radToDeg(g.tipAngle));
    lengths_["tipDiameter"]->setValue(g.tipDiameter / f);
    lengths_["tipLength"]->setValue(g.tipLength / f);
    lengths_["threadPitch"]->setValue(g.threadPitch / f);
    threadHand_->setCurrentIndex(g.leftHand ? 1 : 0);
    threadForm_->setCurrentIndex(g.singlePoint ? 1 : 0);
    lengths_["minPitch"]->setValue(g.minPitch / f);
    lengths_["maxPitch"]->setValue(g.maxPitch / f);
    lengths_["neckDiameter"]->setValue(g.neckDiameter / f);
    lengths_["neckLength"]->setValue(g.neckLength / f);
    lengths_["triggerOffset"]->setValue(g.triggerOffset / f);
    lengths_["cornerChamfer"]->setValue(g.cornerChamfer / f);
    // A dovetail cutter is named by the angle between its bottom and its edge (DL-0111).
    lengths_["taperAngle"]->setValue(t->type == ToolType::Dovetail ? 90.0 - radToDeg(g.taperAngle)
                                                                   : radToDeg(g.taperAngle));
    lengths_["bodyLength"]->setValue(g.bodyLength / f);
    flutes_->setValue(g.flutes);
    const tooling::TurningInsert& in = t->insert;
    {
        // A letter from an older library that is not in the list stays as it is.
        const QString shape = qs(in.shape).toUpper();
        int at = insertShape_->findData(shape.left(1));
        if (at < 0) {
            insertShape_->addItem(shape, shape);
            at = insertShape_->count() - 1;
        }
        insertShape_->setCurrentIndex(at);
    }
    lengths_["inscribedCircle"]->setValue(in.inscribedCircle / f);
    lengths_["noseRadius"]->setValue(in.noseRadius / f);
    lengths_["thickness"]->setValue(in.thickness / f);
    lengths_["reliefAngle"]->setValue(radToDeg(in.reliefAngle));
    lengths_["cuttingEdge"]->setValue(radToDeg(in.cuttingEdgeAngle));
    lengths_["insertWidth"]->setValue(in.width / f);
    lengths_["insertPitch"]->setValue(in.threadPitch / f);
    if (t->solid) {
        const tooling::SolidBar& solid = *t->solid;
        lengths_["solidMinBore"]->setValue(solid.minBore / f);
        lengths_["solidShank"]->setValue(solid.shankDiameter / f);
        lengths_["solidHead"]->setValue(solid.headLength / f);
        lengths_["solidLength"]->setValue(solid.overallLength / f);
        lengths_["solidOverhang"]->setValue(solid.maxOverhang / f);
        lengths_["solidTip"]->setValue(solid.centreToTip / f);
        lengths_["solidDepth"]->setValue(solid.maxDepth / f);
    }
    hand_->setCurrentText(qs(in.hand));
    orientation_->setValue(in.orientation);
    locking_->setCurrentIndex(locking_->findData(static_cast<int>(in.locking)));
    refreshHolderCombo();
    stickout_->setValue(t->stickout / f);
    live_->setChecked(tooling::isLive(*t));
    loading_ = false;

    updateFieldVisibility();
    updateGauge();
    loadPresets();
    preview_->setTool(*t, t->holderId ? lib_.findHolder(*t->holderId) : nullptr);
}

void ToolLibraryDialog::applyUnitSuffixes(LengthUnit unit) {
    const bool inch = unit == LengthUnit::Inch;
    auto apply = [&](UnitSpinBox* spin) {
        spin->setUnitText(lengthUnitText(unit));
        spin->setDecimals(inch ? 5 : 4);
        spin->setMaximum(inch ? 400.0 : 10000.0);
    };
    for (const auto& f : kMillFields) {
        if (!f.angle) {
            apply(lengths_[QString::fromLatin1(f.id)]);
        }
    }
    for (const auto& f : kInsertFields) {
        if (!f.angle) {
            apply(lengths_[QString::fromLatin1(f.id)]);
        }
    }
    for (const auto& f : kSolidFields) {
        apply(lengths_[QString::fromLatin1(f.id)]);
    }
    apply(stickout_);
    apply(gauge_);
}

void ToolLibraryDialog::updateFieldVisibility() {
    const tooling::Tool* t = currentTool();
    if (!t) {
        return;
    }
    const bool turning = tooling::isTurningTool(t->type);
    const std::set<QString> optional = fieldsFor(t->type);
    for (const auto& f : kMillFields) {
        const QString id = QString::fromLatin1(f.id);
        const bool always = id == "diameter" || id == "fluteLength" || id == "overallLength" ||
                            id == "shankDiameter";
        setRowVisible(lengths_[id], !turning && (always || optional.contains(id)));
    }
    const bool probe = t->type == ToolType::Probe;
    // A bar puller (DL-0091) says what bar it takes and how deep, not what it cuts.
    const bool puller = t->type == ToolType::BarPuller;
    const auto relabel = [&](const char* id, const QString& text) {
        if (auto* label = rowLabel(lengths_[id])) {
            label->setText(text);
        }
    };
    relabel("diameter", puller ? tr("Body diameter") : tr("Diameter"));
    const bool faceMill = t->type == ToolType::FaceMill;
    const bool dovetail = t->type == ToolType::Dovetail;
    relabel("fluteLength", puller ? tr("Grip (depth of its jaws)") : tr("Flute length"));
    setRowVisible(widest_, faceMill);
    if (faceMill) {
        widest_->setText(formatLength(tooling::faceMillWidestDiameter(t->mill), t->unit));
    }
    relabel("taperAngle", dovetail ? tr("Dovetail angle") : tr("Lead angle"));
    lengths_["taperAngle"]->setToolTip(
        faceMill ? tr("How far the cutting edge leans out from a square shoulder: 45° for most "
                      "face mills, 0° for a square shoulder. Toolpaths are laid out with the "
                      "diameter, the corner at the bottom: above it a cutter with a lead angle "
                      "is wider, and cuts into a wall beside it")
                 : tr("The angle between the cutter's bottom and its cutting edge, which it is "
                      "named by: 60° for a 60° dovetail cutter"));
    relabel("tipDiameter", puller ? tr("Largest bar") : tr("Tip diameter"));
    setRowVisible(flutes_, !turning && !probe && !puller);
    setRowVisible(threadHand_, t->type == ToolType::Tap);
    // A thread mill shows its pitch, or the range of a single-point one (DL-0112).
    const bool threadMill = t->type == ToolType::ThreadMill;
    const bool singlePoint = tooling::isSinglePointThreadMill(*t);
    setRowVisible(threadForm_, threadMill);
    if (threadMill) {
        setRowVisible(lengths_["threadPitch"], !singlePoint);
        setRowVisible(lengths_["minPitch"], singlePoint);
        setRowVisible(lengths_["maxPitch"], singlePoint);
    }
    // A probe's sizes are its stylus's and its body's.
    const std::pair<const char*, QString> probeLabels[] = {
        {"diameter", probe ? tr("Stylus diameter") : tr("Diameter")},
        {"fluteLength", probe      ? tr("Stylus length")
                        : faceMill ? tr("Edge height")
                        : dovetail ? tr("Cutting height")
                        : puller   ? tr("Grip (depth of its jaws)")
                                   : tr("Flute length")},
        {"neckDiameter", probe ? tr("Stem diameter") : tr("Neck diameter")},
        {"shankDiameter", probe ? tr("Body diameter") : tr("Shank diameter")},
    };
    for (const auto& [id, label] : probeLabels) {
        if (QLabel* fieldLabel = rowLabel(lengths_[id])) {
            fieldLabel->setText(label);
        }
    }
    lengths_["triggerOffset"]->setToolTip(
        tr("How far the stylus ball travels past first contact before the probe triggers, as "
           "its calibration finds it: the ball's effective radius is its radius less this"));
    for (const auto& f : kInsertFields) {
        const QString id = QString::fromLatin1(f.id);
        setRowVisible(lengths_[id], turning && optional.contains(id));
    }
    setRowVisible(insertShape_, t->type == ToolType::TurningInsert);
    setRowVisible(hand_, turning);
    setRowVisible(orientation_, turning);
    setRowVisible(locking_, t->type == ToolType::TurningInsert && !t->solid);
    // A solid bar has no insert or holder: its tip follows from its dimensions.
    const bool solid = t->solid.has_value();
    for (const auto& f : kSolidFields) {
        setRowVisible(lengths_[QString::fromLatin1(f.id)], solid);
    }
    if (solid) {
        setRowVisible(insertShape_, false);
        setRowVisible(lengths_["inscribedCircle"], false);
        setRowVisible(lengths_["thickness"], false);
        setRowVisible(orientation_, false);
        setRowVisible(holder_, false);
    } else {
        setRowVisible(holder_, true);
    }
    // Turning tools sit in their holder by their insert: no stickout or gauge length.
    setRowVisible(stickout_, !turning);
    setRowVisible(gauge_, !turning);
    // Turning tools stand still; a probe or a bar puller cuts nothing. A hole tool is live or
    // static as the user chooses; a milling cutter is always live, shown so (DL-0097).
    setRowVisible(live_, !turning && !probe && !puller);
    {
        const QSignalBlocker quiet(live_);
        live_->setEnabled(tooling::liveIsChosen(t->type));
        live_->setChecked(tooling::isLive(*t));
    }
    // What an ISO holder gives is shown, not edited here.
    const tooling::Holder* holder = t->holderId ? lib_.findHolder(*t->holderId) : nullptr;
    const bool byHolder = holder && holder->iso && t->type == ToolType::TurningInsert;
    for (QWidget* w : std::initializer_list<QWidget*>{
             insertShape_, lengths_["inscribedCircle"], lengths_["reliefAngle"],
             lengths_["cuttingEdge"], hand_, orientation_}) {
        w->setEnabled(!byHolder);
    }
    tidySections(toolForms_, true);
}

void ToolLibraryDialog::updateGauge() {
    const tooling::Tool* t = currentTool();
    if (!t || tooling::isTurningTool(t->type)) {
        return;
    }
    const tooling::Holder* holder = t->holderId ? lib_.findHolder(*t->holderId) : nullptr;
    const double f = unitFactor(t->unit);
    const QSignalBlocker block(gauge_);
    // At least a little longer than the holder: the tool has to come out of it.
    gauge_->setMinimum(holder ? holder->gaugeHeight() / f + std::pow(10.0, -gauge_->decimals())
                              : 0.0);
    gauge_->setValue(tooling::gaugeLength(*t, holder) / f);
}

void ToolLibraryDialog::commitGauge() {
    const tooling::Tool* t = currentTool();
    if (loading_ || !t) {
        return;
    }
    const tooling::Holder* holder = t->holderId ? lib_.findHolder(*t->holderId) : nullptr;
    const double f = unitFactor(t->unit);
    const double stickout = tooling::stickoutForGauge(gauge_->value() * f, holder);
    if (stickout <= 0.0) {
        updateGauge();
        return;
    }
    {
        const QSignalBlocker block(stickout_);
        stickout_->setValue(stickout / f);
    }
    commitEditor();
}

void ToolLibraryDialog::commitEditor() {
    tooling::Tool* t = currentTool();
    if (loading_ || !t) {
        return;
    }
    if (holder_->currentData().toString() == kFromLibrary) {
        // Not a holder: the box shows the tool's own again, and the chooser opens once the
        // box's list has closed.
        refreshHolderCombo();
        QMetaObject::invokeMethod(this, &ToolLibraryDialog::chooseLibraryHolder,
                                  Qt::QueuedConnection);
        return;
    }
    const auto oldType = t->type;
    const auto oldHolder = t->holderId;
    const tooling::TurningInsert oldInsert = t->insert;
    const LengthUnit oldUnit = t->unit;
    t->unit = unit_->currentIndex() == 1 ? LengthUnit::Inch : LengthUnit::Millimeter;
    if (t->unit != oldUnit) {
        // Only the presentation changes: show the stored values in the new unit.
        loadEditor();
        refreshCurrentRow();
        return;
    }
    const double f = unitFactor(t->unit);
    t->number = number_->value();
    t->name = ss(name_->text());
    t->type = static_cast<ToolType>(type_->currentData().toInt());
    t->material = ss(material_->text());
    t->coating = ss(coating_->text());
    t->vendor = ss(vendor_->text());
    t->partNumber = ss(partNumber_->text());
    t->productUrl = ss(productUrl_->text());
    t->insertPartNumber = ss(insertPartNumber_->text());
    t->insertUrl = ss(insertUrl_->text());
    t->comment = ss(comment_->text());
    // Read from the box only while it is the user's to set: one showing another type's fixed
    // value (the type just changed) leaves the tool's as it is.
    if (tooling::liveIsChosen(t->type) && live_->isEnabled()) {
        t->live = live_->isChecked();
    }
    tooling::MillGeometry& g = t->mill;
    g.diameter = lengths_["diameter"]->value() * f;
    g.cornerRadius = lengths_["cornerRadius"]->value() * f;
    g.fluteLength = lengths_["fluteLength"]->value() * f;
    g.overallLength = lengths_["overallLength"]->value() * f;
    g.shankDiameter = lengths_["shankDiameter"]->value() * f;
    g.tipAngle = degToRad(lengths_["tipAngle"]->value());
    g.tipDiameter = lengths_["tipDiameter"]->value() * f;
    g.tipLength = lengths_["tipLength"]->value() * f;
    g.threadPitch = lengths_["threadPitch"]->value() * f;
    g.leftHand = t->type == ToolType::Tap && threadHand_->currentIndex() == 1;
    g.singlePoint = t->type == ToolType::ThreadMill && threadForm_->currentIndex() == 1;
    g.minPitch = lengths_["minPitch"]->value() * f;
    g.maxPitch = lengths_["maxPitch"]->value() * f;
    g.neckDiameter = lengths_["neckDiameter"]->value() * f;
    g.neckLength = lengths_["neckLength"]->value() * f;
    g.triggerOffset = lengths_["triggerOffset"]->value() * f;
    g.cornerChamfer = lengths_["cornerChamfer"]->value() * f;
    g.taperAngle = degToRad(oldType == ToolType::Dovetail ? 90.0 - lengths_["taperAngle"]->value()
                                                          : lengths_["taperAngle"]->value());
    g.bodyLength = lengths_["bodyLength"]->value() * f;
    g.flutes = flutes_->value();
    tooling::TurningInsert& in = t->insert;
    in.shape = ss(insertShape_->currentData().toString());
    in.inscribedCircle = lengths_["inscribedCircle"]->value() * f;
    in.noseRadius = lengths_["noseRadius"]->value() * f;
    in.thickness = lengths_["thickness"]->value() * f;
    in.reliefAngle = degToRad(lengths_["reliefAngle"]->value());
    in.cuttingEdgeAngle = degToRad(lengths_["cuttingEdge"]->value());
    in.width = lengths_["insertWidth"]->value() * f;
    in.threadPitch = lengths_["insertPitch"]->value() * f;
    in.hand = ss(hand_->currentText());
    in.orientation = orientation_->value();
    in.locking = static_cast<tooling::InsertLocking>(locking_->currentData().toInt());
    if (t->solid) {
        t->solid = tooling::SolidBar{
            lengths_["solidMinBore"]->value() * f,  lengths_["solidShank"]->value() * f,
            lengths_["solidHead"]->value() * f,     lengths_["solidLength"]->value() * f,
            lengths_["solidOverhang"]->value() * f, lengths_["solidTip"]->value() * f,
            lengths_["solidDepth"]->value() * f};
        tooling::fitSolidBar(*t);
    }
    const QString holderId = holder_->currentData().toString();
    t->holderId = holderId.isEmpty() ? std::nullopt : Uuid::parse(ss(holderId));
    t->stickout = stickout_->value() * f;
    if (const tooling::Holder* holder = t->holderId ? lib_.findHolder(*t->holderId) : nullptr) {
        if (t->holderId != oldHolder) {
            tooling::fitToHolder(*t, *holder);
        } else if (holder->iso && t->type == ToolType::TurningInsert) {
            // These are not edited while it sits in the holder, and editing something else leaves
            // them as they are, even when they do not fit.
            const tooling::InsertLocking locking = in.locking;
            const double nose = in.noseRadius;
            const double thickness = in.thickness;
            in = oldInsert;
            in.locking = locking;
            in.noseRadius = nose;
            in.thickness = thickness;
        }
    }

    if (t->type != oldType) {
        // Switching type: start from that type's defaults at the same size and number, the
        // stickout kept. The holder stays when it holds the new type.
        tooling::Tool fresh = tooling::retypedTool(*t, t->type);
        const tooling::Holder* holder = t->holderId ? lib_.findHolder(*t->holderId) : nullptr;
        fresh.holderId = holder && !tooling::holds(*holder, t->type) ? std::nullopt : t->holderId;
        *t = fresh;
        if (const tooling::Holder* kept = t->holderId ? lib_.findHolder(*t->holderId) : nullptr) {
            tooling::fitToHolder(*t, *kept);
        }
        loadEditor();
    } else if (t->holderId != oldHolder) {
        loadEditor(); // an ISO holder sets the insert
    } else {
        refreshHolderCombo(); // what fits follows the insert
        updateFieldVisibility();
        updateGauge();
        preview_->setTool(*t, t->holderId ? lib_.findHolder(*t->holderId) : nullptr);
    }
    refreshCurrentRow();
    updateIssues();
}

void ToolLibraryDialog::loadPresets() {
    const tooling::Tool* t = currentTool();
    presets_->clear();
    editPresets_->setEnabled(t != nullptr);
    if (!t) {
        return;
    }
    const LengthUnit unit = t->unit;
    const bool turning = tooling::isTurningTool(t->type);
    for (const tooling::CuttingPreset& p : t->presets) {
        QString text = p.name.empty() ? tr("(unnamed)") : qs(p.name);
        if (!p.materialGroup.empty()) {
            text += QStringLiteral("  [%1]").arg(qs(p.materialGroup));
        }
        const QString speed = QStringLiteral("%1%2")
                                  .arg(surfaceSpeedIn(p.surfaceSpeed, unit), 0, 'f', 0)
                                  .arg(surfaceSpeedSuffix(unit));
        QStringList values;
        values << QStringLiteral("vc ") + speed;
        values << (turning ? tr("f %1").arg(formatLength(p.feedPerTooth, unit))
                           : tr("fz %1").arg(formatLength(p.feedPerTooth, unit)));
        if (t->type == tooling::ToolType::TurningInsert) {
            values << tr("lead f %1").arg(formatLength(p.leadFeedPerRev, unit));
        }
        if (t->type == tooling::ToolType::PartingInsert ||
            t->type == tooling::ToolType::GroovingInsert) {
            values << tr("part-off end f %1").arg(formatLength(p.partOffEndFeed, unit));
        }
        if (!turning) {
            values << formatFeed(p.feedRate(t->mill.diameter, t->mill.flutes), unit);
            values << tr("plunge %1").arg(formatFeed(p.plungeFeed, unit));
            values << tr("ramp %1").arg(formatFeed(p.rampFeed, unit));
            values << tr("lead %1").arg(formatFeed(p.leadFeed, unit));
            values << tr("link %1").arg(formatFeed(p.linkFeed, unit));
        }
        if (p.axialDepth > 0.0) {
            values << tr("ap %1").arg(formatLength(p.axialDepth, unit));
        }
        if (p.radialDepth > 0.0) {
            values << tr("ae %1").arg(formatLength(p.radialDepth, unit));
        }
        // One line each: the name and the cutting speed; the rest in the tooltip.
        auto* item = new QListWidgetItem(QStringLiteral("%1  -  %2").arg(text, speed), presets_);
        item->setToolTip(text + QLatin1Char('\n') + values.join(QStringLiteral(", ")));
    }
    if (t->presets.empty()) {
        auto* none = new QListWidgetItem(tr("No presets yet"));
        none->setToolTip(tr("Operations take their speeds and feeds from a preset: add one"));
        none->setFlags(Qt::NoItemFlags);
        presets_->addItem(none);
    }
}

bool ToolLibraryDialog::editPresets(int index) {
    tooling::Tool* t = currentTool();
    if (!t) {
        return false;
    }
    CuttingPresetDialog dialog(*t, index, this);
    if (index < 0) {
        dialog.addPreset();
    }
    if (dialog.exec() != QDialog::Accepted) {
        return false;
    }
    t->presets = dialog.presets();
    loadPresets();
    updateIssues();
    return true;
}

std::vector<std::string> ToolLibraryDialog::issues() const {
    return lib_.validate(mode_ == Mode::LibraryFile ? tooling::ToolNumbers::Optional
                                                    : tooling::ToolNumbers::Required);
}

void ToolLibraryDialog::updateIssues() {
    updateTitle();
    const auto issues = this->issues();
    if (issues.empty()) {
        issues_->setText(
            tr("%n tool(s), ", nullptr, static_cast<int>(lib_.tools.size())) +
            tr("%n holder(s), no problems.", nullptr, static_cast<int>(lib_.holders.size())));
        issues_->setStyleSheet(QString());
        return;
    }
    QStringList lines;
    for (std::size_t i = 0; i < issues.size() && i < 6; ++i) {
        lines << qs(issues[i]);
    }
    if (issues.size() > 6) {
        lines << tr("... and %1 more").arg(issues.size() - 6);
    }
    issues_->setText(lines.join(QLatin1Char('\n')));
    issues_->setStyleSheet(QStringLiteral("color: #c0392b;"));
}

void ToolLibraryDialog::addTool(ToolType type) {
    // A typical size in the preferred unit: 10 mm, or 1/2 inch (a face mill 50 mm or 2 1/2 inch).
    const LengthUnit unit = preferredUnit();
    const bool inch = unit == LengthUnit::Inch;
    const double size = tooling::typicalDiameter(type);
    tooling::Tool tool =
        tooling::makeDefaultTool(type, lib_.nextFreeNumber(), inch ? size * 1.27 : size);
    tool.unit = unit;
    tool.folder = ss(currentFolder()); // where the list shows it
    if (inch && !tooling::isTurningTool(type)) {
        tool.name = ss(QStringLiteral("%1 Ø%2\"")
                           .arg(trToolType(type))
                           .arg(tool.mill.diameter / 25.4, 0, 'g', 6));
    }
    lib_.tools.push_back(std::move(tool));
    current_ = static_cast<int>(lib_.tools.size()) - 1;
    rebuildTable();
    selectTool(current_);
}

void ToolLibraryDialog::addSolidBoringBar() {
    tooling::Tool tool = tooling::makeSolidBoringBar(lib_.nextFreeNumber());
    tool.unit = preferredUnit();
    tool.folder = ss(currentFolder());
    lib_.tools.push_back(std::move(tool));
    current_ = static_cast<int>(lib_.tools.size()) - 1;
    rebuildTable();
    selectTool(current_);
}

void ToolLibraryDialog::duplicateTool() {
    const tooling::Tool* t = currentTool();
    if (!t) {
        return;
    }
    tooling::Tool copy = *t;
    copy.id = Uuid::generate();
    copy.number = lib_.nextFreeNumber();
    copy.name += " (copy)";
    for (auto& p : copy.presets) {
        p.id = Uuid::generate();
    }
    lib_.tools.push_back(copy);
    current_ = static_cast<int>(lib_.tools.size()) - 1;
    rebuildTable();
    selectTool(current_);
}

void ToolLibraryDialog::deleteTools() {
    const std::vector<int> selected = selectedToolIndices();
    if (selected.empty()) {
        return;
    }
    // The first selected row, where the next tool shown comes after the deletion.
    int firstRow = table_->rowCount();
    for (int i : selected) {
        firstRow = std::min(firstRow, rowOfTool(i));
    }
    for (auto it = selected.rbegin(); it != selected.rend(); ++it) {
        lib_.tools.erase(lib_.tools.begin() + *it);
    }
    current_ = -1;
    rebuildTable();
    // The next tool shown after the deleted ones, else the last one shown.
    int next = -1;
    for (int r = 0; r < table_->rowCount(); ++r) {
        if (!table_->isRowHidden(r)) {
            next = rows_[static_cast<std::size_t>(r)];
            if (r >= firstRow) {
                break;
            }
        }
    }
    selectTool(next);
}

QString ToolLibraryDialog::currentFolder() const {
    const QTreeWidgetItem* item = folders_ ? folders_->currentItem() : nullptr;
    return item ? item->data(0, Qt::UserRole).toString() : QString();
}

void ToolLibraryDialog::setCurrentFolder(const QString& path) {
    if (!folders_) {
        return;
    }
    for (QTreeWidgetItemIterator it(folders_); *it; ++it) {
        if ((*it)->data(0, Qt::UserRole).toString() == path) {
            folders_->setCurrentItem(*it); // the list follows (currentItemChanged)
            return;
        }
    }
}

void ToolLibraryDialog::rebuildFolders() {
    if (!folders_) {
        return;
    }
    const QString shown = currentFolder();
    const QSignalBlocker block(folders_);
    folders_->clear();
    const auto countIn = [this](const std::string& folder) {
        return static_cast<int>(
            std::count_if(lib_.tools.begin(), lib_.tools.end(), [&](const tooling::Tool& t) {
                return tooling::isInFolder(t.folder, folder);
            }));
    };
    auto* all = new QTreeWidgetItem(folders_, {tr("All tools (%1)").arg(countIn({}))});
    all->setData(0, Qt::UserRole, QString());
    QTreeWidgetItem* current = all;
    std::map<std::string, QTreeWidgetItem*> items;
    for (const std::string& path : lib_.folders) { // a folder's parents come before it
        const QString label =
            QStringLiteral("%1 (%2)").arg(qs(tooling::folderName(path))).arg(countIn(path));
        const auto parent = items.find(tooling::parentFolder(path));
        auto* item = parent == items.end() ? new QTreeWidgetItem(folders_, {label})
                                           : new QTreeWidgetItem(parent->second, {label});
        item->setData(0, Qt::UserRole, qs(path));
        item->setToolTip(0, qs(path));
        items[path] = item;
        if (qs(path) == shown) {
            current = item;
        }
    }
    folders_->expandAll();
    folders_->setCurrentItem(current);
    folders_->setVisible(!foldersHosted_ && !lib_.folders.empty());
    emit foldersChanged();
}

void ToolLibraryDialog::fillFolderMenu(QMenu* menu) {
    const bool inFolder = !currentFolder().isEmpty();
    menu->addAction(tr("New folder"), this, &ToolLibraryDialog::newFolder);
    menu->addAction(tr("Rename folder"), this, &ToolLibraryDialog::renameFolder)
        ->setEnabled(inFolder);
    menu->addAction(tr("Delete folder"), this, &ToolLibraryDialog::deleteFolder)
        ->setEnabled(inFolder);
    menu->addSeparator();
    QMenu* move = menu->addMenu(tr("Move selected tools to"));
    move->setEnabled(!selectedToolIndices().empty() && !lib_.folders.empty());
    move->addAction(tr("No folder"), this, [this] { moveSelectedTo(QString()); });
    for (const std::string& path : lib_.folders) {
        QString text = qs(path);
        text.replace(QLatin1Char('&'), QStringLiteral("&&")); // no shortcut letter
        move->addAction(text, this, [this, path] { moveSelectedTo(qs(path)); });
    }
}

void ToolLibraryDialog::addFolder(const QString& path) {
    const std::string added = lib_.addFolder(ss(path));
    if (added.empty()) {
        return;
    }
    rebuildTable();
    setCurrentFolder(qs(added));
}

void ToolLibraryDialog::newFolder() {
    const QString parent = currentFolder();
    bool ok = false;
    const QString name =
        QInputDialog::getText(this, tr("New folder"),
                              parent.isEmpty() ? tr("Folder name")
                                               : tr("Name of the folder in %1").arg(parent),
                              QLineEdit::Normal, QString(), &ok)
            .trimmed();
    if (ok && !name.isEmpty()) {
        addFolder(parent.isEmpty() ? name : parent + QLatin1Char('/') + name);
    }
}

void ToolLibraryDialog::renameFolder() {
    const std::string folder = ss(currentFolder());
    if (folder.empty()) {
        return;
    }
    bool ok = false;
    QString name = QInputDialog::getText(this, tr("Rename folder"), tr("Folder name"),
                                         QLineEdit::Normal, qs(tooling::folderName(folder)), &ok)
                       .trimmed();
    name.remove(QLatin1Char('/')); // a name, not a path
    if (!ok || name.isEmpty()) {
        return;
    }
    const std::string parent = tooling::parentFolder(folder);
    const std::string target = parent.empty() ? ss(name) : parent + "/" + ss(name);
    try {
        lib_.moveFolder(folder, target);
    } catch (const Error& e) {
        QMessageBox::warning(this, tr("Rename folder"), QString::fromUtf8(e.what()));
        return;
    }
    rebuildTable();
    setCurrentFolder(qs(tooling::normalizedFolder(target)));
}

void ToolLibraryDialog::deleteFolder() {
    const std::string folder = ss(currentFolder());
    if (folder.empty()) {
        return;
    }
    const int tools = static_cast<int>(
        std::count_if(lib_.tools.begin(), lib_.tools.end(), [&](const tooling::Tool& t) {
            return tooling::isInFolder(t.folder, folder);
        }));
    const std::string parent = tooling::parentFolder(folder);
    if (tools > 0 &&
        QMessageBox::question(
            this, tr("Delete folder"),
            tr("Delete the folder %1? Its %n tool(s) stay in the library, in %2.", nullptr, tools)
                .arg(qs(folder), parent.empty() ? tr("no folder") : qs(parent))) !=
            QMessageBox::Yes) {
        return;
    }
    lib_.removeFolder(folder);
    rebuildTable();
    setCurrentFolder(qs(parent));
    applyFilter(false);
}

void ToolLibraryDialog::moveSelectedTo(const QString& path) {
    const std::string folder = lib_.addFolder(ss(path));
    for (int i : selectedToolIndices()) {
        lib_.tools[static_cast<std::size_t>(i)].folder = folder;
    }
    rebuildTable();
    applyFilter(false); // the moved tools may have left the folder shown
}

ToolLibraryDialog::ImportSummary ToolLibraryDialog::importTools(const QStringList& paths) {
    ImportSummary summary;
    summary.files = static_cast<int>(paths.size());
    QString lastFolder;
    for (const QString& path : paths) {
        const QString name = QFileInfo(path).completeBaseName();
        try {
            tooling::ImportedTools imported =
                tooling::importFusionTools(std::filesystem::path(path.toStdU16String()));
            for (const std::string& note : imported.notes) {
                summary.notes << QStringLiteral("%1: %2").arg(name, qs(note));
            }
            for (tooling::ImportNote& note : imported.details) {
                summary.details.push_back({name, std::move(note)});
            }
            const bool tools = !imported.tools.empty();
            const tooling::ImportCounts counts =
                tooling::addImported(lib_, std::move(imported), ss(name));
            summary.tools += counts.tools;
            summary.holders += counts.holders;
            summary.present += counts.present;
            if (tools) {
                lastFolder = qs(tooling::normalizedFolder(ss(name)));
            }
        } catch (const Error& e) {
            summary.failed << QStringLiteral("%1: %2").arg(name, QString::fromUtf8(e.what()));
        }
    }
    rebuildTable();
    if (!lastFolder.isEmpty()) {
        setCurrentFolder(lastFolder);
    }
    applyFilter(false);
    if (currentHolder_ < 0 && !lib_.holders.empty()) {
        currentHolder_ = 0;
    }
    rebuildHolderTable();
    selectHolder(currentHolder_);
    return summary;
}

void ToolLibraryDialog::importFromFiles() {
    const QStringList paths =
        QFileDialog::getOpenFileNames(this, tr("Import tools"), QString(),
                                      tr("Tool libraries exported from Autodesk Fusion (*.json)"));
    if (!paths.isEmpty()) {
        importAndReport(paths);
    }
}

void ToolLibraryDialog::importAndReport(const QStringList& paths) {
    ImportSummary summary = importTools(paths);
    if (importReport_) {
        importReport_->close(); // the report of the import before this one
    }
    // Not modal: it stays beside the library while the user goes through its notes.
    const QPointer<ToolLibraryDialog> self(this);
    auto* report = new ImportReportDialog(
        std::move(summary), qs(lib_.name),
        [self](const Uuid& id) { return self && self->showTool(id); }, window());
    report->setAttribute(Qt::WA_DeleteOnClose);
    // The report goes with this editor: the window this is part of replaces the editor when
    // another library is shown, and the report's tools are this library's.
    connect(this, &QObject::destroyed, report, &QWidget::close);
    importReport_ = report;
    report->show();
}

bool ToolLibraryDialog::showTool(const Uuid& id) {
    const auto it = std::find_if(lib_.tools.begin(), lib_.tools.end(),
                                 [&](const tooling::Tool& t) { return t.id == id; });
    if (it == lib_.tools.end()) {
        return false;
    }
    const int index = static_cast<int>(it - lib_.tools.begin());
    if (lists_) {
        lists_->setCurrentIndex(0); // the tools, not the holders
    }
    setCurrentFolder(qs(it->folder));
    current_ = index;
    applyFilter(true); // its row shows also when the filters would hide it
    selectTool(index);
    scrollToCurrentTool();
    if (!isVisible()) {
        // The list has its size once the window is shown.
        QMetaObject::invokeMethod(this, &ToolLibraryDialog::scrollToCurrentTool,
                                  Qt::QueuedConnection);
    }
    return true;
}

void ToolLibraryDialog::scrollToCurrentTool() {
    if (const QTableWidgetItem* cell = table_->item(rowOfTool(current_), 0)) {
        table_->scrollToItem(cell);
    }
}

void ToolLibraryDialog::openFile() {
    if (!maybeSave()) {
        return;
    }
    const QString path = QFileDialog::getOpenFileName(this, tr("Open tool library"), QString(),
                                                      tr("OxCAM tool libraries (*.ocamtools)"));
    if (path.isEmpty()) {
        return;
    }
    try {
        const std::filesystem::path file(path.toStdU16String());
        lib_ = tooling::loadToolLibrary(file);
        saved_ = lib_;
        if (libraryName_) {
            libraryName_->setText(QString::fromStdString(lib_.name));
        }
        setFile(file);
        current_ = -1;
        rebuildTable();
        applyFilter(false);
        currentHolder_ = lib_.holders.empty() ? -1 : 0;
        rebuildHolderTable();
        selectHolder(currentHolder_);
    } catch (const Error& e) {
        QMessageBox::warning(this, tr("Open tool library"), QString::fromUtf8(e.what()));
    }
}

bool ToolLibraryDialog::saveFile(bool askForPath) {
    std::optional<std::filesystem::path> target = askForPath ? std::nullopt : file_;
    if (!target) {
        const QString path = QFileDialog::getSaveFileName(this, tr("Save tool library"), QString(),
                                                          tr("OxCAM tool libraries (*.ocamtools)"));
        if (path.isEmpty()) {
            return false;
        }
        target = std::filesystem::path(path.toStdU16String());
    }
    try {
        if (libraryName_) {
            lib_.name = libraryName_->text().trimmed().toStdString();
        }
        // As the tool-library commands that make it (ADR-0010); the window then holds what the
        // file does. Saved as another file that is there (the file dialog asked to replace
        // it), this window's library replaces it, its id and all.
        const bool same = target == file_;
        const bool replace = !same && std::filesystem::exists(*target);
        tooling::ToolLibrary written;
        try {
            // The file is compared with what was opened as it is read to be written.
            written = document::commands::saveLibraryChange(*target, lib_, same ? &saved_ : nullptr,
                                                            replace);
        } catch (const document::commands::LibraryFileChanged&) {
            // Another program or an AI agent changed it since it was opened here: saving would
            // drop that change, so the user decides.
            const auto answer = QMessageBox::question(
                this, tr("Save tool library"),
                tr("%1 was changed since it was opened here (by another program or an AI agent). "
                   "Save this window's library over it?")
                    .arg(QString::fromStdU16String(target->filename().u16string())),
                QMessageBox::Save | QMessageBox::Cancel, QMessageBox::Cancel);
            if (answer != QMessageBox::Save) {
                return false;
            }
            written = document::commands::saveLibraryChange(*target, lib_);
        }
        lib_ = written;
        saved_ = written;
        setFile(target);
        return true;
    } catch (const Error& e) {
        QMessageBox::warning(this, tr("Save tool library"), QString::fromUtf8(e.what()));
        return false;
    }
}

// -- Holders ------------------------------------------------------------------------------------

namespace {

/// The unit a holder is shown in: its own, or the preferred unit when there is none.
LengthUnit holderUnit(const tooling::Holder* h) {
    return h ? h->unit : preferredUnit();
}

double holderFactor(const tooling::Holder* h) {
    return unitFactor(holderUnit(h));
}

/// An outline value: shown with the unit's decimals, the exact value kept with it so that a
/// value nobody edited is read back unchanged.
QTableWidgetItem* outlineItem(double mm, LengthUnit unit) {
    auto* item = new QTableWidgetItem(formatLength(mm, unit, false));
    item->setData(Qt::UserRole, mm);
    return item;
}

/// An outline cell's value in mm: the kept value while the text is the one shown for it, else
/// the typed text in `unit` (0 when it is not a number).
double outlineValue(const QTableWidgetItem* item, LengthUnit unit) {
    if (!item) {
        return 0.0;
    }
    const QVariant kept = item->data(Qt::UserRole);
    if (kept.isValid() && item->text() == formatLength(kept.toDouble(), unit, false)) {
        return kept.toDouble();
    }
    bool ok = false;
    const double value = item->text().toDouble(&ok);
    return ok ? value * unitFactor(unit) : 0.0;
}

enum HolderColumn { HName, HKind, HDiameter, HLength, HTools, HCount };

QString holderKindText(tooling::HolderKind kind) {
    return kind == tooling::HolderKind::Turning
               ? QCoreApplication::translate("ocam::gui::ToolLibraryDialog", "Turning")
               : QCoreApplication::translate("ocam::gui::ToolLibraryDialog", "Milling");
}

} // namespace

QWidget* ToolLibraryDialog::buildHolderList() {
    auto* page = new QWidget;
    auto* layout = new QVBoxLayout(page); // the style's margins: padding inside the tab
    auto* buttons = new QHBoxLayout;
    auto* add = new QPushButton(tr("New Holder"));
    auto* addMenu = new QMenu(add);
    addMenu
        ->addAction(tr("Turning: square shank (ISO 5608)"), this,
                    [this] { addTurningHolder(false); })
        ->setToolTip(tr("A stick tool holder for indexable inserts, set by its designation"));
    addMenu
        ->addAction(tr("Turning: boring bar (ISO 5609)"), this, [this] { addTurningHolder(true); })
        ->setToolTip(tr("A round bar for indexable inserts, set by its designation"));
    addMenu->addAction(tr("Turning: plain shank"), this, [this] { addTurningStick(false); })
        ->setToolTip(tr("A rectangular shank by its sizes, for grooving, threading and parting "
                        "tools, whose holders are the makers' own"));
    addMenu->addAction(tr("Turning: plain bar"), this, [this] { addTurningStick(true); })
        ->setToolTip(tr("A round bar by its sizes, for inside grooving and threading tools"));
    addMenu->addAction(tr("Milling: stepped holder"), this, &ToolLibraryDialog::addHolder)
        ->setToolTip(tr("A stepped holder: set its dimensions or edit its points"));
    addMenu->setToolTipsVisible(true);
    add->setMenu(addMenu);
    auto* import = new QPushButton(tr("Import STEP"));
    import->setToolTip(tr("A holder from the vendor's solid model: its outline turned about "
                          "its axis"));
    connect(import, &QPushButton::clicked, this, [this] {
        const QString path =
            QFileDialog::getOpenFileName(this, tr("Import holder model"), QString(),
                                         tr("STEP files (*.step *.stp *.STEP *.STP)"));
        if (!path.isEmpty()) {
            importHolder(path);
        }
    });
    auto* duplicate = new QPushButton(tr("Duplicate"));
    duplicate->setToolTip(tr("Copies the selected holder"));
    connect(duplicate, &QPushButton::clicked, this, &ToolLibraryDialog::duplicateHolder);
    auto* remove = new QPushButton(tr("Delete"));
    remove->setToolTip(tr("Deletes the selected holders"));
    connect(remove, &QPushButton::clicked, this, &ToolLibraryDialog::deleteHolders);
    buttons->addWidget(add);
    buttons->addWidget(import);
    buttons->addWidget(duplicate);
    buttons->addWidget(remove);
    buttons->addStretch(1);
    if (mode_ == Mode::LibraryFile) {
        // As the Tools tab's: shown while a project can take them (setAddToProjectHandler).
        copyHoldersToProject_ = new QPushButton(tr("Copy to Project"));
        copyHoldersToProject_->setObjectName(QStringLiteral("copyHoldersToProject"));
        copyHoldersToProject_->setToolTip(tr("Copies the selected holders into the open project; "
                                             "those it has already are left as they are"));
        copyHoldersToProject_->setVisible(static_cast<bool>(addToProject_));
        connect(copyHoldersToProject_, &QPushButton::clicked, this, [this] {
            const std::vector<tooling::Holder> holders = selectedHolders();
            if (!holders.empty() && addToProject_) {
                addToProject_({}, holders);
            }
        });
        buttons->addWidget(copyHoldersToProject_);
    }
    layout->addLayout(buttons);
    layout->addSpacing(4);
    holderFilterText_ = new QLineEdit;
    holderFilterText_->setObjectName(QStringLiteral("holderFilterText"));
    holderFilterText_->setPlaceholderText(
        tr("Search name, ISO designation, vendor, part number or comment"));
    holderFilterText_->setClearButtonEnabled(true);
    connect(holderFilterText_, &QLineEdit::textChanged, this, [this] { applyHolderFilter(false); });
    layout->addWidget(holderFilterText_);
    holderTable_ = new QTableWidget(0, HCount);
    holderTable_->setHorizontalHeaderLabels(
        {tr("Name"), tr("Holds"), tr("Ø"), tr("Length"), tr("Tools")});
    holderTable_->horizontalHeader()->setSectionResizeMode(QHeaderView::ResizeToContents);
    holderTable_->horizontalHeader()->setSectionResizeMode(HName, QHeaderView::Stretch);
    holderTable_->setObjectName(QStringLiteral("holderTable"));
    holderTable_->verticalHeader()->hide();
    holderTable_->setSelectionBehavior(QAbstractItemView::SelectRows);
    holderTable_->setEditTriggers(QAbstractItemView::NoEditTriggers);
    layout->addWidget(holderTable_, 1);
    connect(holderTable_, &QTableWidget::currentCellChanged, this,
            [this](int row, int, int, int) { selectHolder(row); });

    return page;
}

QWidget* ToolLibraryDialog::buildHolderEditor() {
    // The selected holder, in sections that fold away like a tool's; under them, always in
    // sight, what the holder comes to or what is wrong with it.
    auto* page = new QWidget;
    auto* pageLayout = new QVBoxLayout(page);
    pageLayout->setContentsMargins(0, 0, 0, 0);
    holderEditor_ = new QWidget;
    auto* layout = new QVBoxLayout(holderEditor_);
    const auto addSection = [&](const char* key, const QString& title, QFormLayout* form) {
        auto* section = new FoldSection(
            QStringLiteral("toolLibrary/holderSection/") + QLatin1String(key), title);
        if (form) {
            form->setContentsMargins(0, 0, 0, 0);
            section->body()->addLayout(form);
            holderForms_.push_back({section, form});
        }
        return section;
    };
    auto* form = new QFormLayout;
    holderForm_ = form;
    auto* vendorForm = new QFormLayout;
    holderName_ = new QLineEdit;
    holderKind_ = new QComboBox;
    holderKind_->addItem(tr("Milling and drilling tools"),
                         static_cast<int>(tooling::HolderKind::Milling));
    holderKind_->addItem(tr("Turning tools"), static_cast<int>(tooling::HolderKind::Turning));
    holderKind_->setToolTip(tr("Which tools the holder takes: a tool's holder is picked among "
                               "the holders of its kind"));
    holderVendor_ = new QLineEdit;
    holderPartNumber_ = new QLineEdit;
    holderComment_ = new QLineEdit;
    holderUnit_ = new QComboBox;
    holderUnit_->setObjectName(QStringLiteral("holderUnit"));
    holderUnit_->addItem(tr("Millimetres"));
    holderUnit_->addItem(tr("Inches"));
    holderUnit_->setToolTip(tr("The unit this holder's dimensions are shown and entered in"));
    form->addRow(tr("Name"), holderName_);
    form->addRow(tr("Units"), holderUnit_);
    form->addRow(tr("Holds"), holderKind_);
    vendorForm->addRow(tr("Vendor"), holderVendor_);
    vendorForm->addRow(tr("Part number"), holderPartNumber_);
    vendorForm->addRow(tr("Comment"), holderComment_);
    layout->addWidget(addSection("holder", tr("Holder"), form));
    isoForm_ = new QFormLayout;
    isoBox_ = addSection("iso", tr("ISO designation"), isoForm_);
    buildIsoHolderBox();
    layout->addWidget(isoBox_);
    auto* stickForm = new QFormLayout;
    stickBox_ = addSection("plain", tr("Plain holder"), stickForm);
    buildStickHolderBox(stickForm);
    layout->addWidget(stickBox_);
    for (auto* line : {holderName_, holderVendor_, holderPartNumber_, holderComment_}) {
        connect(line, &QLineEdit::editingFinished, this, &ToolLibraryDialog::commitHolderEditor);
    }
    connect(holderKind_, &QComboBox::currentIndexChanged, this,
            &ToolLibraryDialog::commitHolderEditor);
    connect(holderUnit_, &QComboBox::currentIndexChanged, this,
            &ToolLibraryDialog::commitHolderEditor);

    holderOutline_ = addSection("outline", tr("Outline"), nullptr);
    QVBoxLayout* outlineLayout = holderOutline_->body();
    auto* help = new QLabel(tr("Radius and height of each point, from the axis at the tool face "
                               "(height 0) out and up to the axis at the top. Above the gauge "
                               "line (a taper in the spindle) it is drawn lighter and never "
                               "checked for collisions."));
    help->setWordWrap(true);
    outlineLayout->addWidget(help);
    holderPoints_ = new QTableWidget(0, 2);
    holderPoints_->setObjectName(QStringLiteral("holderPoints"));
    holderPoints_->verticalHeader()->hide();
    holderPoints_->horizontalHeader()->setSectionResizeMode(QHeaderView::Stretch);
    holderPoints_->setMinimumHeight(170);
    outlineLayout->addWidget(holderPoints_, 1);
    connect(holderPoints_, &QTableWidget::itemChanged, this,
            &ToolLibraryDialog::commitHolderPoints);
    auto* pointButtons = new QHBoxLayout;
    auto* addPoint = new QPushButton(tr("Add point"));
    auto* removePoint = new QPushButton(tr("Remove point"));
    auto* dimensions = new QPushButton(tr("From dimensions"));
    dimensions->setToolTip(tr("Replaces the outline by a stepped one: nose, body and flange"));
    pointButtons->addWidget(addPoint);
    pointButtons->addWidget(removePoint);
    pointButtons->addStretch();
    pointButtons->addWidget(dimensions);
    outlineLayout->addLayout(pointButtons);
    // Where the holder seats against the spindle face: the top of the outline unless the
    // outline goes on into the spindle.
    holderGaugeRow_ = new QWidget;
    auto* gaugeRow = new QHBoxLayout(holderGaugeRow_);
    gaugeRow->setContentsMargins(0, 0, 0, 0);
    gaugeRow->addWidget(new QLabel(tr("Gauge line")));
    holderGauge_ = new LengthSpinBox(0.0, LengthUnit::Millimeter, 0.0, 10000.0);
    holderGauge_->setObjectName(QStringLiteral("holderGauge"));
    holderGauge_->setToolTip(tr("Height above the tool face where the holder seats against the "
                                "spindle face. The gauge lengths of the tools in it are "
                                "measured from here; the outline above it sits in the spindle."));
    gaugeRow->addWidget(holderGauge_, 1);
    holderGaugeAtPoint_ = new QPushButton(tr("Set at selected point"));
    holderGaugeAtPoint_->setObjectName(QStringLiteral("holderGaugeAtPoint"));
    holderGaugeAtPoint_->setToolTip(tr("The height of the point selected in the outline"));
    gaugeRow->addWidget(holderGaugeAtPoint_);
    auto* gaugeTop = new QPushButton(tr("Top"));
    gaugeTop->setObjectName(QStringLiteral("holderGaugeTop"));
    gaugeTop->setToolTip(tr("The top of the outline: the outline stops at the spindle face"));
    gaugeRow->addWidget(gaugeTop);
    outlineLayout->addWidget(holderGaugeRow_);
    connect(holderGauge_, &QDoubleSpinBox::editingFinished, this, [this] {
        const tooling::Holder* h = currentHolder();
        if (loadingHolder_ || !h) {
            return;
        }
        // Leaving the field as shown keeps the exact value.
        const double shown = h->gaugeHeight() / unitFactor(h->unit);
        if (std::abs(holderGauge_->value() - shown) >
            0.5 * std::pow(10.0, -holderGauge_->decimals())) {
            setHolderGauge(holderGauge_->mm());
        }
    });
    connect(holderGaugeAtPoint_, &QPushButton::clicked, this, [this] {
        const tooling::Holder* h = currentHolder();
        const int row = holderPoints_->currentRow();
        const auto& v = h ? h->profile.vertices() : std::vector<geom2d::Vertex>{};
        if (row >= 0 && row < static_cast<int>(v.size())) {
            setHolderGauge(v[static_cast<std::size_t>(row)].p.y());
        }
    });
    connect(gaugeTop, &QPushButton::clicked, this, [this] { setHolderGauge(std::nullopt); });
    connect(holderPoints_, &QTableWidget::itemSelectionChanged, this,
            &ToolLibraryDialog::highlightOutlineRows);
    layout->addWidget(holderOutline_, 8);
    layout->addWidget(addSection("vendor", tr("Vendor and notes"), vendorForm));
    layout->addStretch(1);
    chainTabOrder(holderForms_);
    auto* scroll = new QScrollArea;
    scroll->setFrameShape(QFrame::NoFrame);
    scroll->setWidget(holderEditor_);
    scroll->setWidgetResizable(true);
    // Its fields show whole too, up to a little more than a tool's need: the lists keep theirs.
    scroll->setMinimumWidth(std::min(editorWidth(holderEditor_), editorWidth(toolEditor_) + 40));
    pageLayout->addWidget(scroll, 1);
    holderInfo_ = new QLabel;
    holderInfo_->setObjectName(QStringLiteral("holderInfo"));
    holderInfo_->setWordWrap(true);
    pageLayout->addWidget(holderInfo_);

    connect(addPoint, &QPushButton::clicked, this, [this] {
        const int row = std::max(0, holderPoints_->currentRow());
        const int at = std::min(row + 1, holderPoints_->rowCount());
        const QSignalBlocker block(holderPoints_);
        holderPoints_->insertRow(at);
        for (int c = 0; c < 2; ++c) {
            const QTableWidgetItem* from = holderPoints_->item(row, c);
            holderPoints_->setItem(
                at, c, from ? from->clone() : new QTableWidgetItem(QStringLiteral("0")));
        }
        holderPoints_->setCurrentCell(at, 0);
        commitHolderPoints();
    });
    connect(removePoint, &QPushButton::clicked, this, [this] {
        const int row = holderPoints_->currentRow();
        if (row >= 0 && holderPoints_->rowCount() > 2) {
            const QSignalBlocker block(holderPoints_);
            holderPoints_->removeRow(row);
            commitHolderPoints();
        }
    });
    connect(dimensions, &QPushButton::clicked, this, &ToolLibraryDialog::holderFromDimensions);
    return page;
}

void ToolLibraryDialog::buildStickHolderBox(QFormLayout* form) {
    stickType_ = new QComboBox;
    stickType_->setObjectName(QStringLiteral("stickType"));
    stickType_->addItem(tr("Shank, for outside and face cuts"), false);
    stickType_->addItem(tr("Bar, for inside cuts"), true);
    const auto makeLength = [&](const QString& tip) {
        auto* spin = new UnitSpinBox(Quantity::Length, lengthUnitText(LengthUnit::Millimeter));
        spin->setDecimals(3);
        spin->setRange(0.0, 10000.0);
        spin->setToolTip(tip);
        connect(spin, &QDoubleSpinBox::editingFinished, this,
                &ToolLibraryDialog::commitStickHolder);
        return spin;
    };
    stickWidth_ = makeLength(tr("The shank's width, or the bar's diameter"));
    stickF_ = makeLength(tr("Dimension f: how far the tool's tip stands from the back of the "
                            "shank, measured across the shank; on a bar, from the bar's axis"));
    stickLength_ = makeLength(tr("From the tip along the holder"));
    connect(stickType_, &QComboBox::currentIndexChanged, this,
            &ToolLibraryDialog::commitStickHolder);
    form->addRow(tr("Holder"), stickType_);
    form->addRow(tr("Width or diameter"), stickWidth_);
    form->addRow(tr("Tip to back of shank (f)"), stickF_);
    if (auto* label = qobject_cast<QLabel*>(form->labelForField(stickF_))) {
        label->setObjectName(QStringLiteral("stickFLabel"));
    }
    form->addRow(tr("Length"), stickLength_);
}

void ToolLibraryDialog::commitStickHolder() {
    tooling::Holder* h = currentHolder();
    if (loadingHolder_ || !h || !h->stick) {
        return;
    }
    const double f = holderFactor(h);
    tooling::setTurningStick(
        *h, tooling::TurningStick{stickType_->currentData().toBool(), stickWidth_->value() * f,
                                  stickF_->value() * f, stickLength_->value() * f});
    loadHolderEditor();
    refreshHolderRow();
    refreshHolderCombo();
    updateIssues();
}

void ToolLibraryDialog::buildIsoHolderBox() {
    isoDesignation_ = new QLineEdit;
    isoDesignation_->setObjectName(QStringLiteral("isoDesignation"));
    isoDesignation_->setToolTip(tr("Type or paste a catalogue code, such as PCLNR 2525M 12 or "
                                   "S25T-PCLNR 12, to set everything below"));
    isoType_ = new QComboBox;
    isoType_->setObjectName(QStringLiteral("isoType"));
    isoType_->addItem(tr("Square shank (ISO 5608)"), false);
    isoType_->addItem(tr("Boring bar (ISO 5609)"), true);
    auto letters = [](const std::vector<tooling::IsoLetter>& list, auto text) {
        auto* combo = new QComboBox;
        for (const tooling::IsoLetter& l : list) {
            combo->addItem(tr("%1: %2").arg(QChar::fromLatin1(l.letter), text(l)),
                           QString(QChar::fromLatin1(l.letter)));
        }
        return combo;
    };
    auto named = [](const tooling::IsoLetter& l) {
        return QCoreApplication::translate("Tooling", l.name);
    };
    isoBarType_ = letters(tooling::boringBarTypes(), named);
    isoClamping_ = letters(tooling::holderClampings(), named);
    isoShape_ = new QComboBox;
    for (const tooling::InsertShape& s : tooling::insertShapes()) {
        isoShape_->addItem(tr("%1: %2").arg(QChar::fromLatin1(s.letter),
                                            QCoreApplication::translate("Tooling", s.name)),
                           QString(QChar::fromLatin1(s.letter)));
    }
    isoStyle_ = letters(tooling::holderStyles(), [&](const tooling::IsoLetter& l) {
        return tr("%1°, %2").arg(l.value).arg(named(l));
    });
    isoStyle_->setToolTip(tr("The tool style: the cutting edge angle, which places the insert for "
                             "the toolpaths and the simulation, and how the shank is offset"));
    isoStyle_->setObjectName(QStringLiteral("isoStyle"));
    isoStyle_->addItem(tr("%1: custom").arg(QChar::fromLatin1(tooling::kCustomStyle)),
                       QString(QChar::fromLatin1(tooling::kCustomStyle)));
    isoStyleAngle_ = makeSpin(true);
    isoStyleAngle_->setObjectName(QStringLiteral("isoStyleAngle"));
    isoStyleAngle_->setToolTip(tr("The cutting edge's angle to the feed towards the chuck, which "
                                  "places the insert for the toolpaths and the simulation"));
    isoClearance_ = letters(tooling::insertClearances(),
                            [](const tooling::IsoLetter& l) { return tr("%1°").arg(l.value); });
    isoClearance_->setObjectName(QStringLiteral("isoClearance"));
    isoClearance_->addItem(tr("%1: custom").arg(QChar::fromLatin1(tooling::kCustomClearance)),
                           QString(QChar::fromLatin1(tooling::kCustomClearance)));
    isoClearanceAngle_ = makeSpin(true);
    isoClearanceAngle_->setObjectName(QStringLiteral("isoClearanceAngle"));
    isoClearanceAngle_->setToolTip(tr("The insert's clearance: the relief angle of the inserts "
                                      "this holder takes"));
    isoHand_ = new QComboBox;
    isoHand_->addItem(tr("R: right hand"), QStringLiteral("R"));
    isoHand_->addItem(tr("L: left hand"), QStringLiteral("L"));
    isoHand_->addItem(tr("N: either hand"), QStringLiteral("N"));
    isoHeight_ = makeSpin(false);
    isoWidth_ = makeSpin(false);
    isoLength_ = letters(tooling::holderLengths(),
                         [](const tooling::IsoLetter& l) { return tr("%1 mm").arg(l.value); });
    isoLength_->setObjectName(QStringLiteral("isoLength"));
    isoLength_->addItem(tr("%1: custom").arg(QChar::fromLatin1(tooling::kCustomLength)),
                        QString(QChar::fromLatin1(tooling::kCustomLength)));
    isoLengthValue_ = makeSpin(false);
    isoLengthValue_->setObjectName(QStringLiteral("isoLengthValue"));
    isoLengthValue_->setToolTip(tr("The holder's overall length"));
    isoSize_ = new QSpinBox;
    isoSize_->setRange(1, 99);
    isoSize_->setToolTip(tr("The insert's size symbol: the length of its side in whole "
                            "millimetres. It gives the inscribed circle."));
    isoF_ = makeSpin(false);
    isoF_->setToolTip(tr("Dimension f: how far the tool's tip stands from the back of the shank, "
                         "measured across the shank; on a boring bar, from the bar's axis. The "
                         "designation does not give it: this is the usual value for the size, "
                         "to check against the holder's data sheet."));
    isoForm_->addRow(tr("Designation"), isoDesignation_);
    isoForm_->addRow(tr("Holder"), isoType_);
    isoForm_->addRow(tr("Bar material"), isoBarType_);
    isoForm_->addRow(tr("Clamping"), isoClamping_);
    isoForm_->addRow(tr("Insert shape"), isoShape_);
    isoForm_->addRow(tr("Style"), isoStyle_);
    isoForm_->addRow(tr("Cutting edge angle"), isoStyleAngle_);
    isoForm_->addRow(tr("Insert clearance"), isoClearance_);
    isoForm_->addRow(tr("Clearance angle"), isoClearanceAngle_);
    isoForm_->addRow(tr("Hand"), isoHand_);
    isoForm_->addRow(tr("Height"), isoHeight_);
    isoForm_->addRow(tr("Width"), isoWidth_);
    isoForm_->addRow(tr("Length"), isoLength_);
    isoForm_->addRow(tr("Overall length"), isoLengthValue_);
    isoForm_->addRow(tr("Insert size"), isoSize_);
    isoForm_->addRow(tr("Tip to back of shank (f)"), isoF_);
    if (auto* label = qobject_cast<QLabel*>(isoForm_->labelForField(isoF_))) {
        label->setObjectName(QStringLiteral("isoFLabel"));
    }

    connect(isoDesignation_, &QLineEdit::editingFinished, this,
            &ToolLibraryDialog::commitIsoDesignation);
    for (QComboBox* combo : {isoType_, isoBarType_, isoClamping_, isoShape_, isoStyle_,
                             isoClearance_, isoHand_, isoLength_}) {
        // Long texts show in the open list; the form stays as narrow as the rest of the editor.
        combo->setSizeAdjustPolicy(QComboBox::AdjustToMinimumContentsLengthWithIcon);
        combo->setMinimumContentsLength(14);
        connect(combo, &QComboBox::currentIndexChanged, this, &ToolLibraryDialog::commitIsoHolder);
    }
    for (QDoubleSpinBox* spin :
         {isoHeight_, isoWidth_, isoF_, isoStyleAngle_, isoClearanceAngle_, isoLengthValue_}) {
        connect(spin, &QDoubleSpinBox::valueChanged, this, &ToolLibraryDialog::commitIsoHolder);
    }
    connect(isoSize_, &QSpinBox::valueChanged, this, &ToolLibraryDialog::commitIsoHolder);
}

void ToolLibraryDialog::loadIsoHolder(const tooling::TurningHolderCode& c) {
    const LengthUnit unit = holderUnit(currentHolder());
    const double f = unitFactor(unit);
    isoDesignation_->setText(qs(tooling::designation(c)));
    isoType_->setCurrentIndex(c.boringBar ? 1 : 0);
    auto choose = [](QComboBox* combo, char letter) {
        combo->setCurrentIndex(combo->findData(QString(QChar::fromLatin1(letter))));
    };
    choose(isoBarType_, c.barType);
    choose(isoClamping_, c.clamping);
    choose(isoShape_, c.insertShape);
    choose(isoStyle_, c.style);
    choose(isoClearance_, c.clearance);
    choose(isoHand_, c.hand);
    choose(isoLength_, c.length);
    for (UnitSpinBox* spin : {isoHeight_, isoWidth_, isoF_, isoLengthValue_}) {
        spin->setUnitText(lengthUnitText(unit));
    }
    isoStyleAngle_->setValue(c.customStyle.value_or(0.0));
    isoClearanceAngle_->setValue(c.customClearance.value_or(0.0));
    isoLengthValue_->setValue(c.customLength.value_or(0.0) / f);
    isoForm_->setRowVisible(isoStyleAngle_, c.style == tooling::kCustomStyle);
    isoForm_->setRowVisible(isoClearanceAngle_, c.clearance == tooling::kCustomClearance);
    isoForm_->setRowVisible(isoLengthValue_, c.length == tooling::kCustomLength);
    isoHeight_->setValue(c.height / f);
    isoWidth_->setValue(c.width / f);
    isoF_->setValue(c.f / f);
    isoSize_->setValue(c.insertSize);
    isoForm_->setRowVisible(isoBarType_, c.boringBar);
    isoForm_->setRowVisible(isoWidth_, !c.boringBar);
    if (auto* label = qobject_cast<QLabel*>(isoForm_->labelForField(isoHeight_))) {
        label->setText(c.boringBar ? tr("Diameter") : tr("Height"));
    }
    if (auto* label = qobject_cast<QLabel*>(isoForm_->labelForField(isoF_))) {
        label->setText(c.boringBar ? tr("Tip to bar's axis (f)") : tr("Tip to back of shank (f)"));
    }
}

void ToolLibraryDialog::commitIsoHolder() {
    const tooling::Holder* h = currentHolder();
    if (loadingHolder_ || !h || !h->iso) {
        return;
    }
    const tooling::TurningHolderCode& old = *h->iso;
    const double f = holderFactor(h);
    auto letter = [](const QComboBox* combo, char fallback) {
        const QString text = combo->currentData().toString();
        return text.isEmpty() ? fallback : text.at(0).toLatin1();
    };
    tooling::TurningHolderCode c = old;
    c.boringBar = isoType_->currentData().toBool();
    c.barType = letter(isoBarType_, c.barType);
    c.clamping = letter(isoClamping_, c.clamping);
    c.insertShape = letter(isoShape_, c.insertShape);
    c.style = letter(isoStyle_, c.style);
    c.clearance = letter(isoClearance_, c.clearance);
    c.hand = letter(isoHand_, c.hand);
    c.length = letter(isoLength_, c.length);
    c.height = isoHeight_->value() * f;
    c.width = c.boringBar ? c.height : isoWidth_->value() * f;
    c.insertSize = isoSize_->value();
    c.f = isoF_->value() * f;
    // A custom value starts from the one its letter stood for, and goes with the letter.
    c.customStyle = c.style != tooling::kCustomStyle ? std::nullopt
                    : old.style != c.style           ? tooling::holderStyleAngle(old)
                                                     : std::optional(isoStyleAngle_->value());
    c.customClearance = c.clearance != tooling::kCustomClearance ? std::nullopt
                        : old.clearance != c.clearance ? tooling::holderClearanceAngle(old)
                                                       : std::optional(isoClearanceAngle_->value());
    c.customLength = c.length != tooling::kCustomLength ? std::nullopt
                     : old.length != c.length           ? std::optional(tooling::holderLength(old))
                                              : std::optional(isoLengthValue_->value() * f);
    // A value the user has not set follows the size and the hand.
    if (old.f == tooling::standardF(old)) {
        c.f = tooling::standardF(c);
    }
    applyIsoHolder(c);
}

void ToolLibraryDialog::commitIsoDesignation() {
    const tooling::Holder* h = currentHolder();
    if (loadingHolder_ || !h || !h->iso) {
        return;
    }
    if (const QString text = isoDesignation_->text(); text != qs(tooling::designation(*h->iso))) {
        if (const auto c = tooling::parseDesignation(ss(text), &*h->iso)) {
            applyIsoHolder(*c);
        } else {
            holderInfo_->setText(tr("%1 is not an ISO designation, such as PCLNR 2525M 12 or "
                                    "S25T-PCLNR 12.")
                                     .arg(text));
            holderInfo_->setStyleSheet(QStringLiteral("color: #c0392b;"));
        }
    }
}

void ToolLibraryDialog::applyIsoHolder(const tooling::TurningHolderCode& code) {
    tooling::Holder* h = currentHolder();
    if (!h) {
        return;
    }
    // A name that was the designation stays the designation.
    const bool named = h->iso && h->name == tooling::designation(*h->iso);
    tooling::setTurningHolderCode(*h, code);
    if (named) {
        h->name = tooling::designation(code);
    }
    for (tooling::Tool& t : lib_.tools) {
        if (t.holderId == h->id) {
            tooling::fitToHolder(t, *h);
        }
    }
    loadHolderEditor();
    refreshHolderRow();
    refreshHolderCombo();
    updateIssues();
}

tooling::Holder* ToolLibraryDialog::currentHolder() {
    if (currentHolder_ < 0 || currentHolder_ >= static_cast<int>(lib_.holders.size())) {
        return nullptr;
    }
    return &lib_.holders[static_cast<std::size_t>(currentHolder_)];
}

void ToolLibraryDialog::showHolders(bool on) {
    editors_->setCurrentIndex(on ? 1 : 0);
    presetsBox_->setVisible(!on);
    if (on) {
        rebuildHolderTable(); // tool counts may have changed
        loadHolderEditor();
    } else {
        loadEditor();
    }
}

void ToolLibraryDialog::rebuildHolderTable() {
    const QSignalBlocker block(holderTable_);
    holderTable_->setRowCount(static_cast<int>(lib_.holders.size()));
    for (int r = 0; r < holderTable_->rowCount(); ++r) {
        for (int c = 0; c < HCount; ++c) {
            holderTable_->setItem(r, c, new QTableWidgetItem);
        }
    }
    const int keep = currentHolder_;
    for (int r = 0; r < holderTable_->rowCount(); ++r) {
        currentHolder_ = r;
        refreshHolderRow();
    }
    currentHolder_ = keep;
    applyHolderFilter(true); // a new holder shows also when the search would hide it
    refreshHolderCombo();
    updateIssues();
}

void ToolLibraryDialog::refreshHolderRow() {
    const tooling::Holder* h = currentHolder();
    if (!h || currentHolder_ >= holderTable_->rowCount()) {
        return;
    }
    const QSignalBlocker block(holderTable_);
    const LengthUnit unit = h->unit;
    const auto users = std::count_if(lib_.tools.begin(), lib_.tools.end(),
                                     [&](const auto& t) { return t.holderId == h->id; });
    holderTable_->item(currentHolder_, HName)->setText(qs(h->name));
    holderTable_->item(currentHolder_, HKind)->setText(holderKindText(h->kind));
    holderTable_->item(currentHolder_, HDiameter)
        ->setText(formatLength(2.0 * h->maxRadius(), unit));
    holderTable_->item(currentHolder_, HLength)->setText(formatLength(h->gaugeHeight(), unit));
    holderTable_->item(currentHolder_, HTools)->setText(QString::number(users));
}

QString ToolLibraryDialog::holderMismatchText(const tooling::Tool& tool,
                                              const tooling::Holder& holder) const {
    QStringList why;
    const tooling::TurningInsert& in = tool.insert;
    for (const tooling::HolderMismatch m : tooling::holderMismatches(tool, holder)) {
        if (!holder.iso) {
            continue;
        }
        const tooling::TurningHolderCode& c = *holder.iso;
        switch (m) {
        case tooling::HolderMismatch::Kind:
            break;
        case tooling::HolderMismatch::Shape:
            why << tr("it takes shape %1, the insert is %2")
                       .arg(QChar::fromLatin1(c.insertShape), qs(in.shape));
            break;
        case tooling::HolderMismatch::Size:
            why << tr("it takes a %1 inscribed circle, the insert has %2")
                       .arg(formatLength(tooling::inscribedCircle(c), tool.unit),
                            formatLength(in.inscribedCircle, tool.unit));
            break;
        case tooling::HolderMismatch::Clearance:
            why << tr("it takes %1 clearance, the insert has %2° relief")
                       .arg(QChar::fromLatin1(c.clearance))
                       .arg(radToDeg(in.reliefAngle), 0, 'g', 4);
            break;
        case tooling::HolderMismatch::Locking:
            why << tr("its clamping %1 does not take this insert's locking style")
                       .arg(QChar::fromLatin1(c.clamping));
            break;
        }
    }
    return why.join(QStringLiteral("; "));
}

void ToolLibraryDialog::refreshHolderCombo() {
    holder_->blockSignals(true);
    holder_->clear();
    holder_->addItem(tr("(none)"));
    const tooling::Tool* t = currentTool();
    // The holders that take the tool, and the one it has even when it does not: an older library's
    // choice, or an insert changed since, stays as it is and says so.
    QStringList hidden;
    QString own;
    for (const auto& h : lib_.holders) {
        const auto misses =
            t ? tooling::holderMismatches(*t, h) : std::vector<tooling::HolderMismatch>{};
        const bool otherKind = !misses.empty() && misses.front() == tooling::HolderMismatch::Kind;
        if (!misses.empty() && t->holderId != h.id) {
            if (!otherKind) {
                hidden << tr("%1: %2").arg(qs(h.name), holderMismatchText(*t, h));
            }
            continue;
        }
        const QString name = misses.empty() ? qs(h.name)
                             : !otherKind   ? tr("%1 (does not fit)").arg(qs(h.name))
                             : h.kind == tooling::HolderKind::Turning
                                 ? tr("%1 (turning holder)").arg(qs(h.name))
                                 : tr("%1 (milling holder)").arg(qs(h.name));
        holder_->addItem(name, QString::fromStdString(h.id.toString()));
        if (otherKind) {
            holder_->setItemData(holder_->count() - 1,
                                 tr("A holder for another kind of tool: listed because this tool "
                                    "uses it"),
                                 Qt::ToolTipRole);
        } else if (!misses.empty()) {
            own = holderMismatchText(*t, h);
            holder_->setItemData(holder_->count() - 1, own, Qt::ToolTipRole);
        }
    }
    if (t && libraries_) {
        holder_->insertSeparator(holder_->count());
        holder_->addItem(tr("From library…"), kFromLibrary);
        holder_->setItemData(holder_->count() - 1,
                             tr("Chooses among the holders of your tool libraries that fit this "
                                "tool, copies the one chosen into the project and gives it to "
                                "the tool"),
                             Qt::ToolTipRole);
    }
    holder_->setCurrentIndex(
        t && t->holderId ? std::max(0, holder_->findData(qs(t->holderId->toString()))) : 0);
    holder_->blockSignals(false);
    QStringList note;
    if (!own.isEmpty()) {
        note << tr("This tool keeps its holder, but it does not fit: %1.").arg(own);
    }
    if (!hidden.isEmpty()) {
        note << tr("%n holder(s) hidden, not fitting this insert.", nullptr,
                   static_cast<int>(hidden.size()));
    }
    holderNote_->setText(note.join(QLatin1Char(' ')));
    holderNote_->setToolTip(hidden.join(QLatin1Char('\n')));
    holderNote_->setStyleSheet(own.isEmpty() ? QString() : QStringLiteral("color: #c0392b;"));
    setRowVisible(holderNote_, !note.isEmpty());
    if (!own.isEmpty()) {
        holderSection_->reveal(); // a problem is not left folded away
    }
}

std::vector<std::pair<tooling::Holder, QString>>
ToolLibraryDialog::libraryHoldersFor(const tooling::Tool& tool) const {
    std::vector<std::pair<tooling::Holder, QString>> found;
    if (!libraries_) {
        return found;
    }
    std::set<Uuid> seen;
    for (const auto& h : lib_.holders) {
        seen.insert(h.id); // the project's own are in the box already
    }
    for (const tooling::ToolLibrary& library : libraries_()) {
        for (const tooling::Holder& h : library.holders) {
            // A copy that does not fit leaves the id to another library's copy that does.
            if (tooling::holderMismatches(tool, h).empty() && seen.insert(h.id).second) {
                found.emplace_back(h, library.name.empty() ? tr("(unnamed)") : qs(library.name));
            }
        }
    }
    return found;
}

void ToolLibraryDialog::chooseLibraryHolder() {
    const tooling::Tool* t = currentTool();
    if (!t) {
        return;
    }
    const auto holders = libraryHoldersFor(*t);
    QDialog chooser(this);
    chooser.setObjectName(QStringLiteral("libraryHolderChooser"));
    chooser.setWindowTitle(tr("Holder From Library"));
    chooser.resize(620, 380);
    auto* layout = new QVBoxLayout(&chooser);
    auto* intro = new QLabel(
        holders.empty()
            ? tr("None of your tool libraries has a holder that fits %1 and is not in the project "
                 "already.")
                  .arg(qs(t->name))
            : tr("The holders of your tool libraries that fit %1. The one you choose is copied "
                 "into the project.")
                  .arg(qs(t->name)));
    intro->setWordWrap(true);
    layout->addWidget(intro);
    auto* list = new QTreeWidget;
    list->setObjectName(QStringLiteral("libraryHolders"));
    list->setRootIsDecorated(false);
    list->setHeaderLabels({tr("Name"), tr("Holds"), tr("Ø"), tr("Length"), tr("Library")});
    for (std::size_t i = 0; i < holders.size(); ++i) {
        const tooling::Holder& h = holders[i].first;
        auto* item = new QTreeWidgetItem(
            list, {qs(h.name), holderKindText(h.kind), formatLength(2.0 * h.maxRadius(), h.unit),
                   formatLength(h.gaugeHeight(), h.unit), holders[i].second});
        item->setData(0, Qt::UserRole, static_cast<int>(i));
    }
    list->header()->setSectionResizeMode(QHeaderView::ResizeToContents);
    list->header()->setSectionResizeMode(0, QHeaderView::Stretch);
    if (list->topLevelItemCount() > 0) {
        list->setCurrentItem(list->topLevelItem(0));
    }
    list->setEnabled(!holders.empty());
    layout->addWidget(list, 1);
    auto* buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel);
    buttons->button(QDialogButtonBox::Ok)->setText(tr("Use Holder"));
    buttons->button(QDialogButtonBox::Ok)->setEnabled(!holders.empty());
    layout->addWidget(buttons);
    connect(buttons, &QDialogButtonBox::accepted, &chooser, &QDialog::accept);
    connect(buttons, &QDialogButtonBox::rejected, &chooser, &QDialog::reject);
    connect(list, &QTreeWidget::itemDoubleClicked, &chooser, &QDialog::accept);
    if (chooser.exec() != QDialog::Accepted || !list->currentItem()) {
        return;
    }
    const int index = list->currentItem()->data(0, Qt::UserRole).toInt();
    if (index >= 0 && index < static_cast<int>(holders.size())) {
        useLibraryHolder(holders[static_cast<std::size_t>(index)].first);
    }
}

void ToolLibraryDialog::useLibraryHolder(const tooling::Holder& holder) {
    tooling::Tool* t = currentTool();
    if (!t) {
        return;
    }
    if (!lib_.findHolder(holder.id)) {
        lib_.holders.push_back(holder);
    }
    t->holderId = holder.id;
    tooling::fitToHolder(*t, *lib_.findHolder(holder.id));
    rebuildHolderTable(); // the copy is listed, and the box offers it
    loadEditor();
    refreshCurrentRow();
    updateIssues();
}

void ToolLibraryDialog::selectHolder(int row) {
    currentHolder_ = row;
    if (row >= 0 && holderTable_->currentRow() != row) {
        const QSignalBlocker block(holderTable_);
        holderTable_->selectRow(row);
    }
    loadHolderEditor();
}

void ToolLibraryDialog::loadHolderEditor() {
    const tooling::Holder* h = currentHolder();
    holderEditor_->setEnabled(h != nullptr);
    loadingHolder_ = true;
    const QSignalBlocker block(holderPoints_);
    const LengthUnit unit = holderUnit(h);
    holderPoints_->setHorizontalHeaderLabels(
        {tr("Radius") + lengthSuffix(unit), tr("Height") + lengthSuffix(unit)});
    if (!h) {
        for (auto* line : {holderName_, holderVendor_, holderPartNumber_, holderComment_}) {
            line->clear();
        }
        holderPoints_->setRowCount(0);
        holderInfo_->setText(lib_.holders.empty()
                                 ? tr("No holders yet: make one or import a STEP model.")
                                 : QString());
        loadingHolder_ = false;
        if (editors_->currentIndex() == 1) {
            preview_->setHolder(tooling::Holder{});
        }
        return;
    }
    holderName_->setText(qs(h->name));
    {
        const QSignalBlocker blockKind(holderKind_);
        holderKind_->setCurrentIndex(holderKind_->findData(static_cast<int>(h->kind)));
    }
    {
        const QSignalBlocker blockUnit(holderUnit_);
        holderUnit_->setCurrentIndex(unit == LengthUnit::Inch ? 1 : 0);
    }
    holderVendor_->setText(qs(h->vendor));
    holderPartNumber_->setText(qs(h->partNumber));
    holderComment_->setText(qs(h->comment));
    holderForm_->setRowVisible(holderKind_, !h->iso && !h->stick);
    holderOutline_->setVisible(!h->iso && !h->stick);
    isoBox_->setVisible(h->iso.has_value());
    stickBox_->setVisible(h->stick.has_value());
    if (h->stick) {
        const double unitSize = unitFactor(unit);
        for (UnitSpinBox* spin : {stickWidth_, stickF_, stickLength_}) {
            spin->setUnitText(lengthUnitText(unit));
            spin->setDecimals(lengthDecimals(unit));
        }
        stickType_->setCurrentIndex(h->stick->bar ? 1 : 0);
        stickWidth_->setValue(h->stick->width / unitSize);
        stickF_->setValue(h->stick->f / unitSize);
        if (auto* label = stickBox_->findChild<QLabel*>(QStringLiteral("stickFLabel"))) {
            label->setText(h->stick->bar ? tr("Tip to bar's axis (f)")
                                         : tr("Tip to back of shank (f)"));
        }
        stickLength_->setValue(h->stick->length / unitSize);
    }
    if (h->iso) {
        loadIsoHolder(*h->iso);
    }
    tidySections(holderForms_, false);
    const auto& v = h->profile.vertices();
    holderPoints_->setRowCount(static_cast<int>(v.size()));
    for (int r = 0; r < holderPoints_->rowCount(); ++r) {
        const Vec2& p = v[static_cast<std::size_t>(r)].p;
        holderPoints_->setItem(r, 0, outlineItem(p.x(), unit));
        holderPoints_->setItem(r, 1, outlineItem(p.y(), unit));
    }
    holderGaugeRow_->setVisible(h->kind == tooling::HolderKind::Milling);
    holderGauge_->setUnit(unit);
    holderGauge_->setMm(h->gaugeHeight());
    holderGaugeAtPoint_->setEnabled(holderPoints_->currentRow() >= 0);
    loadingHolder_ = false;
    const auto users = std::count_if(lib_.tools.begin(), lib_.tools.end(),
                                     [&](const auto& t) { return t.holderId == h->id; });
    const auto issues = h->validate();
    if (h->iso && issues.empty()) {
        const tooling::TurningHolderCode& c = *h->iso;
        tooling::Tool sample = tooling::makeDefaultTool(ToolType::TurningInsert, 1);
        tooling::fitToHolder(sample, *h);
        QString text = tr("%1 long, for inserts with a %2 inscribed circle; %n tool(s) use it.",
                          nullptr, static_cast<int>(users))
                           .arg(formatLength(tooling::holderLength(c), unit),
                                formatLength(sample.insert.inscribedCircle, unit));
        if (c.boringBar) {
            text += QLatin1Char(' ') + tr("Bores from Ø%1 at the least.")
                                           .arg(formatLength(tooling::smallestBore(c), unit));
        }
        holderInfo_->setText(text);
        holderInfo_->setStyleSheet(QString());
        if (editors_->currentIndex() == 1) {
            preview_->setHolder(*h);
        }
        return;
    }
    if (h->stick && issues.empty()) {
        QString text = tr("%1 long; %n tool(s) use it.", nullptr, static_cast<int>(users))
                           .arg(formatLength(h->stick->length, unit));
        if (h->stick->bar) {
            text += QLatin1Char(' ') +
                    tr("Bores from Ø%1 at the least.")
                        .arg(formatLength(h->stick->f + 0.5 * h->stick->width, unit));
        }
        holderInfo_->setText(text);
        holderInfo_->setStyleSheet(QString());
        if (editors_->currentIndex() == 1) {
            preview_->setHolder(*h);
        }
        return;
    }
    holderInfo_->setText(
        issues.empty()
            ? tr("Ø%1 at the widest, %2 from the tool face to the gauge line; %n tool(s) use it.",
                 nullptr, static_cast<int>(users))
                  .arg(formatLength(2.0 * h->maxRadius(), unit),
                       formatLength(h->gaugeHeight(), unit))
            : qs(issues.front()));
    holderInfo_->setStyleSheet(issues.empty() ? QString() : QStringLiteral("color: #c0392b;"));
    if (editors_->currentIndex() == 1) {
        preview_->setHolder(*h);
        highlightOutlineRows();
    }
}

void ToolLibraryDialog::setHolderGauge(std::optional<double> mm) {
    tooling::Holder* h = currentHolder();
    if (!h) {
        return;
    }
    double top = 0.0;
    for (const geom2d::Vertex& v : h->profile.vertices()) {
        top = std::max(top, v.p.y());
    }
    // At the top it is the top: no gauge line of its own, as a holder without a taper.
    if (mm && std::abs(*mm - top) < 1e-9) {
        mm.reset();
    }
    h->gaugeLine = mm;
    loadHolderEditor();
    refreshHolderRow();
    updateIssues();
}

void ToolLibraryDialog::highlightOutlineRows() {
    holderGaugeAtPoint_->setEnabled(holderPoints_->currentRow() >= 0);
    if (editors_->currentIndex() != 1 || holderOutline_->isHidden()) {
        return;
    }
    std::vector<int> rows;
    for (const QModelIndex& index : holderPoints_->selectionModel()->selectedIndexes()) {
        rows.push_back(index.row());
    }
    std::sort(rows.begin(), rows.end());
    rows.erase(std::unique(rows.begin(), rows.end()), rows.end());
    preview_->setHighlightedPoints(std::move(rows));
}

void ToolLibraryDialog::commitHolderEditor() {
    tooling::Holder* h = currentHolder();
    if (loadingHolder_ || !h) {
        return;
    }
    h->name = ss(holderName_->text());
    h->kind = static_cast<tooling::HolderKind>(holderKind_->currentData().toInt());
    h->vendor = ss(holderVendor_->text());
    h->partNumber = ss(holderPartNumber_->text());
    h->comment = ss(holderComment_->text());
    const LengthUnit oldUnit = h->unit;
    h->unit = holderUnit_->currentIndex() == 1 ? LengthUnit::Inch : LengthUnit::Millimeter;
    if (h->unit != oldUnit) {
        // Only the presentation changes: show the stored values in the new unit.
        loadHolderEditor();
    }
    refreshHolderRow();
    refreshHolderCombo();
    updateIssues();
}

void ToolLibraryDialog::commitHolderPoints() {
    tooling::Holder* h = currentHolder();
    if (loadingHolder_ || !h) {
        return;
    }
    const LengthUnit unit = h->unit;
    const auto& old = h->profile.vertices();
    std::vector<geom2d::Vertex> v;
    for (int r = 0; r < holderPoints_->rowCount(); ++r) {
        auto number = [&](int c) {
            return outlineValue(holderPoints_->item(r, c), unit);
        };
        // Arcs stay on the points that keep their place; edited outlines are straight.
        const double bulge = holderPoints_->rowCount() == static_cast<int>(old.size())
                                 ? old[static_cast<std::size_t>(r)].bulge
                                 : 0.0;
        v.push_back({{number(0), number(1)}, bulge});
    }
    h->profile = geom2d::Polyline(std::move(v), false);
    loadHolderEditor();
    refreshHolderRow();
    updateIssues();
}

void ToolLibraryDialog::addTurningHolder(bool boringBar) {
    lib_.holders.push_back(tooling::makeTurningHolder(
        *tooling::parseDesignation(boringBar ? "S25T-PCLNR 12" : "PCLNR 2525M 12")));
    lib_.holders.back().unit = preferredUnit();
    currentHolder_ = static_cast<int>(lib_.holders.size()) - 1;
    rebuildHolderTable();
    lists_->setCurrentIndex(1);
    selectHolder(currentHolder_);
}

void ToolLibraryDialog::addTurningStick(bool bar) {
    lib_.holders.push_back(tooling::makeTurningStick(
        bar ? tooling::TurningStick{true, 16.0, 11.0, 150.0} : tooling::TurningStick{}));
    lib_.holders.back().unit = preferredUnit();
    currentHolder_ = static_cast<int>(lib_.holders.size()) - 1;
    rebuildHolderTable();
    lists_->setCurrentIndex(1);
    selectHolder(currentHolder_);
}

void ToolLibraryDialog::addHolder() {
    lib_.holders.push_back(tooling::makeHolder(ss(tr("New holder")), {}));
    lib_.holders.back().unit = preferredUnit();
    currentHolder_ = static_cast<int>(lib_.holders.size()) - 1;
    rebuildHolderTable();
    lists_->setCurrentIndex(1);
    selectHolder(currentHolder_);
}

bool ToolLibraryDialog::importHolder(const QString& path) {
    cad::Model model;
    QApplication::setOverrideCursor(Qt::WaitCursor);
    try {
        model = cad::Model::importStep(std::filesystem::path(path.toStdU16String()));
    } catch (const Error& e) {
        QApplication::restoreOverrideCursor();
        QMessageBox::warning(this, tr("Import holder"),
                             tr("Could not import %1:\n%2").arg(path, QString::fromUtf8(e.what())));
        return false;
    }
    QApplication::restoreOverrideCursor();
    HolderImportDialog dialog(std::move(model), QFileInfo(path).completeBaseName(), this);
    if (dialog.exec() != QDialog::Accepted) {
        return false;
    }
    lib_.holders.push_back(dialog.holder());
    currentHolder_ = static_cast<int>(lib_.holders.size()) - 1;
    rebuildHolderTable();
    lists_->setCurrentIndex(1);
    selectHolder(currentHolder_);
    return true;
}

void ToolLibraryDialog::duplicateHolder() {
    const tooling::Holder* h = currentHolder();
    if (!h) {
        return;
    }
    tooling::Holder copy = *h;
    copy.id = Uuid::generate();
    copy.name += " (copy)";
    lib_.holders.push_back(copy);
    currentHolder_ = static_cast<int>(lib_.holders.size()) - 1;
    rebuildHolderTable();
    selectHolder(currentHolder_);
}

void ToolLibraryDialog::deleteHolders() {
    const std::vector<int> shown = selectedHolderIndices();
    const std::set<int, std::greater<>> rows(shown.begin(), shown.end());
    if (rows.empty()) {
        return;
    }
    std::set<Uuid> ids;
    for (int r : rows) {
        ids.insert(lib_.holders[static_cast<std::size_t>(r)].id);
    }
    const auto users = std::count_if(lib_.tools.begin(), lib_.tools.end(), [&](const auto& t) {
        return t.holderId && ids.contains(*t.holderId);
    });
    if (users > 0 &&
        QMessageBox::question(this, tr("Delete holder"),
                              tr("%n tool(s) use it; they will have no holder. Delete anyway?",
                                 nullptr, static_cast<int>(users))) != QMessageBox::Yes) {
        return;
    }
    for (auto& t : lib_.tools) {
        if (t.holderId && ids.contains(*t.holderId)) {
            t.holderId.reset();
        }
    }
    for (int r : rows) {
        lib_.holders.erase(lib_.holders.begin() + r);
    }
    currentHolder_ = std::min(currentHolder_, static_cast<int>(lib_.holders.size()) - 1);
    rebuildHolderTable();
    applyHolderFilter(false); // the next holder may be one the search hides
    {
        // The selected rows now hold the holders after the deleted ones: only the current stays.
        const QSignalBlocker block(holderTable_);
        holderTable_->clearSelection();
        if (currentHolder_ >= 0) {
            holderTable_->selectRow(currentHolder_);
        }
    }
    selectHolder(currentHolder_);
}

void ToolLibraryDialog::holderFromDimensions() {
    tooling::Holder* h = currentHolder();
    if (!h) {
        return;
    }
    QDialog dialog(this);
    dialog.setWindowTitle(tr("Holder dimensions"));
    auto* form = new QFormLayout(&dialog);
    const LengthUnit unit = h->unit;
    tooling::HolderDimensions d;
    struct Field {
        QString label;
        double* value;
        QString tip;
    };
    const Field fields[] = {
        {tr("Nose diameter"), &d.noseDiameter, tr("At the tool face")},
        {tr("Nose top diameter"), &d.noseTopDiameter,
         tr("At the top of the nose, for a tapered nose (shrink-fit, collet chucks); 0 = "
            "straight")},
        {tr("Nose length"), &d.noseLength, QString()},
        {tr("Body diameter"), &d.bodyDiameter, tr("0 = no body")},
        {tr("Body length"), &d.bodyLength, QString()},
        {tr("Flange diameter"), &d.flangeDiameter, QString()},
        {tr("Flange length"), &d.flangeLength, tr("Up to the gauge line")},
    };
    std::vector<LengthSpinBox*> spins;
    for (const Field& f : fields) {
        auto* spin = new LengthSpinBox(*f.value, unit, 0.0, 10000.0);
        spin->setToolTip(f.tip);
        form->addRow(f.label, spin);
        spins.push_back(spin);
    }
    auto* buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel);
    connect(buttons, &QDialogButtonBox::accepted, &dialog, &QDialog::accept);
    connect(buttons, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);
    form->addRow(buttons);
    if (dialog.exec() != QDialog::Accepted) {
        return;
    }
    for (std::size_t i = 0; i < spins.size(); ++i) {
        *fields[i].value = spins[i]->mm();
    }
    try {
        h->profile = tooling::makeHolder(h->name, d).profile;
    } catch (const Error& e) {
        QMessageBox::warning(this, tr("Holder dimensions"), QString::fromUtf8(e.what()));
        return;
    }
    loadHolderEditor();
    refreshHolderRow();
    updateIssues();
}

} // namespace ocam::gui
