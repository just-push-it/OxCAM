// SPDX-FileCopyrightText: OxCAM contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#include "WorkholdingLibraryDialog.hpp"

#include "AppStyle.hpp"
#include "MachinePartsImportDialog.hpp"
#include "OcctView.hpp"
#include "PartTable.hpp"
#include "Units.hpp"
#include "WorkholdingLibrary.hpp"
#include "WorkholdingWizard.hpp"

#include <ocam/cad/Datum.hpp>
#include <ocam/foundation/Error.hpp>
#include <ocam/foundation/Sha256.hpp>

#include <QApplication>
#include <QCheckBox>
#include <QComboBox>
#include <QDoubleSpinBox>
#include <QFileDialog>
#include <QFileInfo>
#include <QFormLayout>
#include <QGridLayout>
#include <QGroupBox>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QInputDialog>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QMessageBox>
#include <QPushButton>
#include <QRegularExpression>
#include <QScrollArea>
#include <QSettings>
#include <QSignalBlocker>
#include <QSlider>
#include <QSpinBox>
#include <QSplitter>
#include <QTableWidget>
#include <QTimer>
#include <QToolButton>
#include <QTreeWidget>
#include <QTreeWidgetItemIterator>
#include <QVBoxLayout>
#include <algorithm>
#include <cmath>
#include <iterator>
#include <limits>
#include <numbers>
#include <optional>
#include <set>
#include <utility>

namespace ocam::gui {
namespace {

using document::DatumAxis;
using document::DatumKind;
using document::DatumShape;
using document::HoldingKind;
using document::StockHolding;
using document::WorkholdingDatum;
using document::WorkholdingMember;
using document::WorkholdingPart;

constexpr std::uint32_t kHighlight = 0x2EC4FF;

// The library's tree: each row's index in items_, and the id of the chuck it is or is under.
constexpr int kItemRole = Qt::UserRole;
constexpr int kChuckRole = Qt::UserRole + 1;

QString qs(const std::string& s) {
    return QString::fromStdString(s);
}
std::string ss(const QString& s) {
    return s.trimmed().toStdString();
}

void setUpNumber(QDoubleSpinBox* s, double min, double max, int decimals) {
    s->setRange(min, max);
    s->setDecimals(decimals);
    s->setKeyboardTracking(false);
    s->setMinimumWidth(80);
}

QDoubleSpinBox* number(double min, double max, int decimals = 3) {
    auto* s = new QDoubleSpinBox;
    setUpNumber(s, min, max, decimals);
    return s;
}

double mmPer(LengthUnit unit) {
    return toMm(1.0, unit);
}

/// A length kept in mm and shown in `unit`: a value may be typed in any unit of length. What it is
/// given stays exactly that until another value is entered, however many digits it shows.
class LengthField : public UnitSpinBox {
public:
    LengthField(LengthUnit unit, double minMm, double maxMm, int mmDecimals, int inchDecimals)
        : UnitSpinBox(Quantity::Length, lengthUnitText(unit)), factor_(mmPer(unit)) {
        const bool inch = unit == LengthUnit::Inch;
        setUpNumber(this, minMm / factor_, maxMm / factor_, inch ? inchDecimals : mmDecimals);
        setSingleStep(inch ? 0.01 : 1.0);
        setTrailingZeros(!inch);
    }
    void setMm(double mm) {
        exact_ = mm;
        // As the field rounds it: its own signal reads mm() already.
        shown_ = std::clamp(QString::number(mm / factor_, 'f', decimals()).toDouble(), minimum(),
                            maximum());
        setValue(shown_);
    }
    double mm() const { return value() == shown_ ? exact_ : value() * factor_; }

private:
    double factor_;
    double shown_ = std::numeric_limits<double>::quiet_NaN();
    double exact_ = 0.0;
};

LengthField* lengthNumber(LengthUnit unit, double min, double max, int mmDecimals = 3,
                          int inchDecimals = 6) {
    return new LengthField(unit, min, max, mmDecimals, inchDecimals);
}
void setMm(QDoubleSpinBox* field, double mm) {
    static_cast<LengthField*>(field)->setMm(mm);
}
double mmOf(const QDoubleSpinBox* field) {
    return static_cast<const LengthField*>(field)->mm();
}

/// A length as a table shows it, in `unit` without it, with `extra` more digits than usual.
QString tableLength(double mm, LengthUnit unit, int extra = 0) {
    if (unit == LengthUnit::Millimeter) {
        return QString::number(mm, 'g', 10 + extra);
    }
    const double inches = mm / mmPer(unit);
    if (inches != 0.0 && std::abs(inches) < 5e-7) {
        return QString::number(inches, 'g', 6 + extra); // not 0
    }
    QString text = QString::number(inches, 'f', 6 + extra);
    while (text.endsWith(QLatin1Char('0'))) {
        text.chop(1);
    }
    if (text.endsWith(QLatin1Char('.'))) {
        text.chop(1);
    }
    return text;
}

/// A length [mm] as typed, a number in `unit` or with its own; nullopt when it is not one.
std::optional<double> typedLength(const QString& text, LengthUnit unit) {
    const QString typed = text.trimmed();
    const TypedValue v = readTypedValue(ss(typed), Quantity::Length, "mm", 9);
    if (v.state != TypedState::Acceptable) {
        return std::nullopt;
    }
    const bool bare = numberLength(ss(typed)) == ss(typed).size();
    return bare ? v.value * mmPer(unit) : v.value;
}

// A number's cell keeps the number itself with the text that shows it: it is read back exactly
// unless the text was changed.
constexpr int kExact = Qt::UserRole;
constexpr int kExactText = Qt::UserRole + 1;

void showExact(QTableWidgetItem* item, double v, const QString& text) {
    item->setData(kExact, v);
    item->setData(kExactText, text);
    item->setText(text);
}
std::optional<double> exactOf(const QTableWidgetItem* item) {
    const QVariant text = item->data(kExactText);
    return text.isValid() && text.toString() == item->text()
               ? std::optional(item->data(kExact).toDouble())
               : std::nullopt;
}

QTableWidgetItem* numberItem(double v) {
    auto* item = new QTableWidgetItem;
    showExact(item, v, QString::number(v, 'g', 10));
    return item;
}
QTableWidgetItem* lengthItem(double mm, LengthUnit unit) {
    auto* item = new QTableWidgetItem;
    showExact(item, mm, tableLength(mm, unit));
    return item;
}

/// The library's own messages give lengths in mm to three decimals: the same in `unit`.
QString inUnit(const QString& message, LengthUnit unit) {
    if (unit == LengthUnit::Millimeter) {
        return message;
    }
    static const QRegularExpression lengths(
        QStringLiteral("(-?\\d+\\.\\d{3})(?: to (-?\\d+\\.\\d{3}))? mm\\b"));
    QString out;
    qsizetype done = 0;
    for (auto it = lengths.globalMatch(message); it.hasNext();) {
        const QRegularExpressionMatch m = it.next();
        out += message.mid(done, m.capturedStart() - done);
        if (m.capturedLength(2) > 0) {
            out += formatLength(m.captured(1).toDouble(), unit, false) + QStringLiteral(" to ") +
                   formatLength(m.captured(2).toDouble(), unit);
        } else {
            out += formatLength(m.captured(1).toDouble(), unit);
        }
        done = m.capturedEnd();
    }
    return out + message.mid(done);
}

/// The opening beside its slider.
QString openingText(double mm, LengthUnit unit) {
    return QString::number(mm / mmPer(unit), 'f', unit == LengthUnit::Inch ? 3 : 1) +
           lengthSuffix(unit);
}

/// The entries of a holding's slot positions: none for an empty cell, else what is between the
/// commas (an empty one is an entry, and no position).
QStringList slotPositionEntries(const QString& text) {
    const QString typed = text.trimmed();
    return typed.isEmpty() ? QStringList() : typed.split(QLatin1Char(','));
}

double cellNumber(const QTableWidget* t, int row, int col) {
    const QTableWidgetItem* item = t->item(row, col);
    return item ? exactOf(item).value_or(item->text().toDouble()) : 0.0;
}
/// A length's cell [mm]: 0 when it is empty or not a length.
double cellLength(const QTableWidget* t, int row, int col, LengthUnit unit) {
    const QTableWidgetItem* item = t->item(row, col);
    if (!item) {
        return 0.0;
    }
    const auto exact = exactOf(item);
    return exact ? *exact : typedLength(item->text(), unit).value_or(0.0);
}
/// Shows what was typed in a length's cell in `unit`, when it is a length.
void settleLength(QTableWidgetItem* item, LengthUnit unit) {
    if (exactOf(item)) {
        return;
    }
    if (const auto mm = typedLength(item->text(), unit)) {
        const QSignalBlocker block(item->tableWidget());
        showExact(item, *mm, tableLength(*mm, unit));
    }
}

/// `scale`: what one of the numbers' steps, a decimal, is.
QString vecText(const Vec3& v, double scale = 1000.0) {
    auto n = [scale](double x) {
        const double r = std::round(x * scale) / scale;
        return QString::number(r == 0.0 ? 0.0 : r, 'g', 8);
    };
    return QStringLiteral("%1, %2, %3").arg(n(v.x()), n(v.y()), n(v.z()));
}

std::string comboText(const QTableWidget* t, int row, int col) {
    const auto* c = qobject_cast<const QComboBox*>(t->cellWidget(row, col));
    return c ? c->currentData().toString().toStdString() : std::string();
}

/// The six directions along the template's axes.
const Vec3 kDirections[] = {Vec3::UnitX(),  -Vec3::UnitX(), Vec3::UnitY(),
                            -Vec3::UnitY(), Vec3::UnitZ(),  -Vec3::UnitZ()};

/// "Model +Y", or the exact direction's components: a direction in the parts' (STEP model's)
/// own coordinates, not the machine's.
QString modelDirection(const Vec3& d) {
    return QCoreApplication::translate("WorkholdingLibraryDialog", "Model %1")
        .arg(qs(document::modelDirectionText(d)));
}

constexpr std::uint32_t kUpColour = 0x40D070;      // up, agreeing with the jaw tops
constexpr std::uint32_t kUpWrongColour = 0xFF8C1A; // up, not the jaw tops' direction

enum MemberColumn { kMemberName, kDirX, kDirY, kDirZ, kMin, kMax, kLinked, kRatio };
enum HoldingColumn {
    kHoldingName,
    kHoldingKind,
    kFaceA,
    kFaceB,
    kSeat,
    kXDatum,
    kAxis,
    kGrip,
    kDepth,
    kTenon,
    kFloorClearance,
    kFlankAngles,
    kSlotWidth,
    kSlotAt,
    kMinDiameter,
    kMaxDiameter,
    kAnchor,
    kFixedFlank,
    kCentre,
    kBed
};
/// The holding columns that are one length.
constexpr int kHoldingLengths[] = {kGrip,      kDepth,       kTenon,      kFloorClearance,
                                   kSlotWidth, kMinDiameter, kMaxDiameter};

/// The mount's row among the kind's datum rows (the others are holding columns).
constexpr int kMountRole = -1;

/// "X min, Y mid, Z min" labels of the 27 stock points of a seat, index x + 3y + 9z.
QString anchorLabel(int x, int y, int z) {
    const char* names[] = {"min", "middle", "max"};
    return QStringLiteral("X %1, Y %2, Z %3")
        .arg(QLatin1String(names[x]), QLatin1String(names[y]), QLatin1String(names[z]));
}

} // namespace

WorkholdingLibraryDialog::WorkholdingLibraryDialog(QWidget* parent) : QDialog(parent) {
    setWindowTitle(tr("Workholding Library"));
    setWindowFlags(windowFlags() | Qt::WindowMinMaxButtonsHint);
    resize(1560, 900);
    buildUi();
    reloadList();
    const QByteArray geometry =
        QSettings().value(QStringLiteral("workholdingLibraryGeometry")).toByteArray();
    if (!geometry.isEmpty()) {
        restoreGeometry(geometry);
    }
}

void WorkholdingLibraryDialog::done(int result) {
    QSettings().setValue(QStringLiteral("workholdingLibraryGeometry"), saveGeometry());
    QDialog::done(result);
}

void WorkholdingLibraryDialog::buildUi() {
    auto* root = new QVBoxLayout(this);
    auto* splitter = new QSplitter(this);
    root->addWidget(splitter, 1);

    // Left: the templates and library actions.
    auto* left = new QWidget;
    auto* leftLayout = new QVBoxLayout(left);
    leftLayout->setContentsMargins(0, 0, 0, 0);
    list_ = new QTreeWidget;
    list_->setHeaderHidden(true);
    leftLayout->addWidget(list_, 1);
    auto* buttons = new QGridLayout;
    auto* add = new QPushButton(tr("New from STEP..."));
    add->setToolTip(tr("A new workholding from its maker's STEP file: every body becomes a part"));
    auto* duplicate = new QPushButton(tr("Duplicate"));
    delete_ = new QPushButton(tr("Delete"));
    auto* importButton = new QPushButton(tr("Import..."));
    auto* exportButton = new QPushButton(tr("Export..."));
    buttons->addWidget(add, 0, 0);
    buttons->addWidget(duplicate, 0, 1);
    buttons->addWidget(delete_, 0, 2);
    buttons->addWidget(importButton, 1, 0);
    buttons->addWidget(exportButton, 1, 1);
    leftLayout->addLayout(buttons);
    auto* folder =
        new QLabel(tr("Library folder: %1")
                       .arg(QString::fromStdU16String(WorkholdingLibrary::folder().u16string())));
    folder->setWordWrap(true);
    folder->setTextInteractionFlags(Qt::TextSelectableByMouse);
    folder->setStyleSheet(QStringLiteral("color: gray"));
    leftLayout->addWidget(folder);
    splitter->addWidget(left);

    // Right: the preview over the editor.
    auto* right = new QSplitter(Qt::Vertical);
    auto* previewBox = new QWidget;
    auto* previewLayout = new QVBoxLayout(previewBox);
    previewLayout->setContentsMargins(0, 0, 0, 0);
    preview_ = new OcctView;
    preview_->setMinimumHeight(320);
    previewLayout->addWidget(preview_, 1);
    auto* viewRow = new QHBoxLayout;
    auto* hideSelected = new QPushButton(tr("Hide selected"));
    auto* isolate = new QPushButton(tr("Isolate selected"));
    auto* showAll = new QPushButton(tr("Show all"));
    pickDatum_ = new QPushButton(tr("Pick datum..."));
    pickDatum_->setCheckable(true);
    pickDatum_->setToolTip(tr("Click a face, edge or vertex of a part: a flat face gives its "
                              "centre and normal, a round face or circular edge its axis, a "
                              "straight edge its middle and direction, a vertex its point"));
    pickPoint_ = new QPushButton(tr("Pick point on face..."));
    pickPoint_->setCheckable(true);
    pickPoint_->setToolTip(tr("Click a face: the point clicked, with the face's normal there"));
    for (QPushButton* b : {hideSelected, isolate, showAll}) {
        viewRow->addWidget(b);
    }
    pickNote_ = new QLabel;
    pickNote_->setStyleSheet(QStringLiteral("color: gray"));
    viewRow->addWidget(pickNote_, 1);
    previewLayout->addLayout(viewRow);
    // The jaws moved together by their opening, or closed on a trial stock.
    openingBar_ = new QWidget;
    auto* openingLayout = new QHBoxLayout(openingBar_);
    openingLayout->setContentsMargins(0, 0, 0, 0);
    openingLabel_ = new QLabel(tr("Opening"));
    openingLayout->addWidget(openingLabel_);
    opening_ = new QSlider(Qt::Horizontal);
    opening_->setToolTip(tr("Moves the jaws together, as a setup closes them (the preview only)"));
    openingLayout->addWidget(opening_, 1);
    openingValue_ = new QLabel;
    openingValue_->setMinimumWidth(80);
    openingLayout->addWidget(openingValue_);
    trial_ = new QCheckBox(tr("Close on a trial stock"));
    trial_->setToolTip(tr("Shows a stock of this size in the jaws, as a setup holds it"));
    openingLayout->addWidget(trial_);
    const char* sizes[] = {QT_TR_NOOP("Width"), QT_TR_NOOP("Length"), QT_TR_NOOP("Height")};
    const char* sizeTips[] = {QT_TR_NOOP("Across the jaws, from one clamping face to the other"),
                              QT_TR_NOOP("Along the jaws"),
                              QT_TR_NOOP("From the stock's bottom to its top")};
    const double sizeValues[] = {60, 100, 40};
    for (int k = 0; k < 3; ++k) {
        trialSize_[k] = lengthNumber(unit_, 1, 1e5, 1, 3);
        setMm(trialSize_[k], sizeValues[k]);
        trialSize_[k]->setToolTip(tr(sizeTips[k]));
        trialLabel_[k] = new QLabel(tr(sizes[k]));
        openingLayout->addWidget(trialLabel_[k]);
        openingLayout->addWidget(trialSize_[k]);
    }
    previewLayout->addWidget(openingBar_);
    jogForm_ = new QFormLayout;
    previewLayout->addLayout(jogForm_);
    right->addWidget(previewBox);

    auto* scroll = new QScrollArea;
    scroll->setWidgetResizable(true);
    editor_ = new QWidget;
    auto* editorLayout = new QVBoxLayout(editor_);

    auto* identity = new QGroupBox(tr("Workholding"));
    auto* identityGrid = new QGridLayout(identity);
    name_ = new QLineEdit;
    description_ = new QLineEdit;
    type_ = new QComboBox;
    type_->setObjectName(QStringLiteral("workholdingType"));
    type_->addItem(tr("(choose)"), -1);
    const std::pair<document::FixtureType, const char*> kinds[] = {
        {document::FixtureType::Vise, QT_TR_NOOP("Standard vise")},
        {document::FixtureType::SelfCentringVise, QT_TR_NOOP("Self-centring vise")},
        {document::FixtureType::Dovetail, QT_TR_NOOP("Dovetail fixture")},
        {document::FixtureType::Seat, QT_TR_NOOP("Plate or custom seat")},
        {document::FixtureType::Chuck, QT_TR_NOOP("Chuck")},
        {document::FixtureType::Collet, QT_TR_NOOP("Collet chuck")},
        {document::FixtureType::Custom, QT_TR_NOOP("Something else, set up by hand")},
    };
    for (const auto& [kind, text] : kinds) {
        type_->addItem(tr(text), static_cast<int>(kind));
    }
    type_->setToolTip(tr("What kind of workholding this is: the settings shown are the ones that "
                         "kind has. It changes nothing a setup computes."));
    typeNote_ = new QLabel;
    typeNote_->setObjectName(QStringLiteral("workholdingTypeNote"));
    typeNote_->setWordWrap(true);
    typeNote_->setStyleSheet(QStringLiteral("color: #e07a10"));
    auto* wizard = new QPushButton(tr("Set up with the wizard..."));
    wizard->setToolTip(tr("Answer a few questions and click the parts and faces: the jaws, "
                          "their motion and where the stock sits are set up for you"));
    connect(wizard, &QPushButton::clicked, this, &WorkholdingLibraryDialog::setUpWithWizard);
    identityGrid->addWidget(new QLabel(tr("Name")), 0, 0);
    identityGrid->addWidget(name_, 0, 1);
    identityGrid->addWidget(new QLabel(tr("Description")), 0, 2);
    identityGrid->addWidget(description_, 0, 3, 1, 2);
    identityGrid->addWidget(new QLabel(tr("Kind")), 1, 0);
    identityGrid->addWidget(type_, 1, 1);
    identityGrid->addWidget(typeNote_, 1, 2, 1, 2);
    identityGrid->addWidget(wizard, 1, 4);
    identityGrid->setColumnStretch(1, 2);
    identityGrid->setColumnStretch(3, 3);
    // Beside it, how the fixture stands on the machine (filled in below).
    auto* topRow = new QHBoxLayout;
    topRow->addWidget(identity, 3, Qt::AlignTop);
    editorLayout->addLayout(topRow);

    // Up is an axis of the parts' own (STEP) coordinates, not the machine's Z: a vise drawn
    // Y-up has its jaw tops facing the model's +Y.
    const QString upTip =
        tr("Which axis of the STEP model points up, out of the fixture (toward the spindle). Not "
           "the machine's Z: a vise drawn Y-up in its CAD system has Model +Y here. The arrow "
           "in the preview shows it, beside the model's own X, Y and Z.");
    up_ = new QComboBox;
    for (int i = 0; i < 6; ++i) {
        up_->addItem(modelDirection(kDirections[i]), i);
    }
    up_->setObjectName(QStringLiteral("workholdingUp"));
    up_->setToolTip(upTip);
    pickUp_ = new QPushButton(tr("Pick"));
    pickUp_->setCheckable(true);
    pickUp_->setToolTip(tr("Click a face in the preview whose outward normal points up (the jaw "
                           "tops), or a straight edge or round face along the up direction"));
    flipUp_ = new QPushButton(tr("Flip"));
    flipUp_->setToolTip(tr("Reverse up (an edge or axis picked may point down)"));
    auto* upRow = new QWidget;
    auto* upLayout = new QHBoxLayout(upRow);
    upLayout->setContentsMargins(0, 0, 0, 0);
    upLayout->addWidget(up_, 1);
    upLayout->addWidget(pickUp_);
    upLayout->addWidget(flipUp_);
    upWarningRow_ = new QWidget;
    auto* upWarningLayout = new QHBoxLayout(upWarningRow_);
    upWarningLayout->setContentsMargins(0, 0, 0, 0);
    upWarning_ = new QLabel;
    upWarning_->setWordWrap(true);
    upWarning_->setStyleSheet(QStringLiteral("color: #e07a10"));
    useSeatUp_ = new QPushButton(tr("Use the jaw tops' direction"));
    upWarningLayout->addWidget(upWarning_, 1);
    upWarningLayout->addWidget(useSeatUp_, 0, Qt::AlignTop);
    upWarningRow_->hide();
    mount_ = new QComboBox;
    mount_->setToolTip(tr("The datum the workholding sits on the machine by (a setup can snap "
                          "it onto the machine): its base's bottom, a zero-point pin"));

    // The kind's own settings, side by side: what holds the stock, its sizes, a dovetail's
    // pins; how it stands on the machine is beside the name. Each datum is chosen from the datums
    // or picked on the model; the values are the first holding's.
    auto roleRow = [this](QFormLayout* form, int column, QComboBox* combo) {
        auto* row = new QWidget;
        auto* layout = new QHBoxLayout(row);
        layout->setContentsMargins(0, 0, 0, 0);
        combo->setMinimumContentsLength(8);
        combo->setSizeAdjustPolicy(QComboBox::AdjustToMinimumContentsLengthWithIcon);
        auto* pick = new QPushButton(tr("Pick"));
        pick->setCheckable(true);
        pick->setToolTip(tr("Click it on the model in the preview"));
        layout->addWidget(combo, 1);
        layout->addWidget(pick);
        auto* label = new QLabel;
        form->addRow(label, row);
        roles_.push_back({column, row, label, combo, pick});
        connect(pick, &QPushButton::clicked, this, [this, column](bool on) {
            pickRole_ = column;
            startPick(on ? Pick::Role : Pick::None);
        });
        if (column == kMountRole) {
            return;
        }
        combo->setObjectName(QStringLiteral("workholdingRole%1").arg(column));
        connect(combo, &QComboBox::currentIndexChanged, this, [this, column, combo] {
            if (loading_) {
                return;
            }
            setRoleDatum(column, combo->currentData().toString());
        });
    };
    auto* sections = new QHBoxLayout;
    holdsBox_ = new QGroupBox(tr("What holds the stock"));
    holdsForm_ = new QFormLayout(holdsBox_);
    for (const int column : {kAxis, kFaceA, kFaceB, kSeat, kBed, kXDatum, kCentre}) {
        roleRow(holdsForm_, column, new QComboBox);
    }
    anchorRow_ = new QWidget;
    auto* anchorLayout = new QHBoxLayout(anchorRow_);
    anchorLayout->setContentsMargins(0, 0, 0, 0);
    const char* axisNames[] = {"X", "Y", "Z"};
    for (int k = 0; k < 3; ++k) {
        anchor_[k] = new QComboBox;
        for (const char* at : {QT_TR_NOOP("min"), QT_TR_NOOP("middle"), QT_TR_NOOP("max")}) {
            anchor_[k]->addItem(QStringLiteral("%1 %2").arg(QLatin1String(axisNames[k]), tr(at)));
        }
        anchor_[k]->setToolTip(tr("Which point of the stock goes onto the seat"));
        anchorLayout->addWidget(anchor_[k]);
        connect(anchor_[k], &QComboBox::currentIndexChanged, this, [this] {
            if (loading_) {
                return;
            }
            const int index = anchor_[0]->currentIndex() + 3 * anchor_[1]->currentIndex() +
                              9 * anchor_[2]->currentIndex();
            if (auto* cell = qobject_cast<QComboBox*>(holdings_->cellWidget(0, kAnchor))) {
                cell->setCurrentIndex(std::max(0, cell->findData(index)));
            }
        });
    }
    holdsForm_->addRow(tr("Stock point"), anchorRow_);
    asRead_ = new QLabel;
    asRead_->setObjectName(QStringLiteral("workholdingAsRead"));
    asRead_->setWordWrap(true);
    asRead_->setStyleSheet(QStringLiteral("color: gray"));
    holdsForm_->addRow(asRead_);
    sections->addWidget(holdsBox_, 1, Qt::AlignTop);

    // A value of the first holding, kept in its table cell (the table is what is saved).
    auto holdingValue = [this](int column, const QString& tip, const QString& zero = QString()) {
        QDoubleSpinBox* spin = lengthNumber(unit_, 0, 1e5);
        spin->setToolTip(tip);
        spin->setMinimumWidth(120); // room for what a 0 says
        if (!zero.isEmpty()) {
            spin->setSpecialValueText(zero);
        }
        connect(spin, &QDoubleSpinBox::valueChanged, this, [this, column, spin] {
            if (loading_ || holdings_->rowCount() == 0) {
                return;
            }
            holdings_->setItem(0, column, lengthItem(mmOf(spin), unit_));
        });
        return spin;
    };
    sizeBox_ = new QGroupBox;
    sizeForm_ = new QFormLayout(sizeBox_);
    rangeRow_ = new QWidget;
    auto* rangeLayout = new QHBoxLayout(rangeRow_);
    rangeLayout->setContentsMargins(0, 0, 0, 0);
    minOpening_ = lengthNumber(unit_, 0, 1e5);
    maxOpening_ = lengthNumber(unit_, 0, 1e5);
    rangeLayout->addWidget(minOpening_);
    rangeLayout->addWidget(new QLabel(tr("to")));
    rangeLayout->addWidget(maxOpening_);
    rangeLayout->addStretch(1);
    rangeLabel_ = new QLabel(tr("Opening range"));
    sizeForm_->addRow(rangeLabel_, rangeRow_);
    gripDepth_ = holdingValue(kGrip, tr("How far the stock reaches below the jaw tops (setups "
                                        "can change it)"));
    sizeForm_->addRow(tr("Grip depth"), gripDepth_);
    // Inch sizes to 1/64 in (0.396875 mm) stay what they are.
    parallelIncrement_ = lengthNumber(unit_, 0, 1e4, 6);
    parallelIncrement_->setObjectName(QStringLiteral("workholdingParallelIncrement"));
    sizeForm_->addRow(tr("Parallel increment"), parallelIncrement_);
    parallelThicknesses_ = new QLineEdit;
    parallelThicknesses_->setObjectName(QStringLiteral("workholdingParallelThicknesses"));
    sizeForm_->addRow(tr("Parallel thicknesses"), parallelThicknesses_);
    parallelLength_ = lengthNumber(unit_, 0, 1e4, 6);
    parallelLength_->setObjectName(QStringLiteral("workholdingParallelLength"));
    parallelLength_->setSpecialValueText(QStringLiteral(" "));
    sizeForm_->addRow(tr("Parallel length"), parallelLength_);
    for (QDoubleSpinBox* spin : {parallelIncrement_, parallelLength_}) {
        static_cast<UnitSpinBox*>(spin)->setTrailingZeros(false);
        connect(spin, &QDoubleSpinBox::valueChanged, this, &WorkholdingLibraryDialog::markDirty);
    }
    connect(parallelThicknesses_, &QLineEdit::textEdited, this,
            &WorkholdingLibraryDialog::markDirty);
    tenonWidth_ = holdingValue(kTenon,
                               tr("The tenon's width at the stock's shoulder. 0: between the "
                                  "flanks as they are modelled"),
                               tr("As modelled"));
    sizeForm_->addRow(tr("Width"), tenonWidth_);
    fixedFlank_ = new QComboBox;
    fixedFlank_->setObjectName(QStringLiteral("workholdingFixedFlank"));
    fixedFlank_->addItem(tr("Self-centring"), static_cast<int>(document::FixedFlank::None));
    fixedFlank_->addItem(tr("Flank A"), static_cast<int>(document::FixedFlank::FlankA));
    fixedFlank_->addItem(tr("Flank B"), static_cast<int>(document::FixedFlank::FlankB));
    connect(fixedFlank_, &QComboBox::currentIndexChanged, this, [this] {
        if (loading_ || holdings_->rowCount() == 0) {
            return;
        }
        if (auto* cell = qobject_cast<QComboBox*>(holdings_->cellWidget(0, kFixedFlank))) {
            cell->setCurrentIndex(std::max(0, cell->findData(fixedFlank_->currentData())));
        }
    });
    sizeForm_->addRow(tr("Fixed flank"), fixedFlank_);
    tenonDepth_ = holdingValue(kDepth,
                               tr("The tenon's height below the stock's shoulder. 0: down to the "
                                  "fixture's floor, found where the flanks end, less the floor "
                                  "clearance"),
                               tr("To the floor"));
    tenonDepth_->setObjectName(QStringLiteral("workholdingTenonDepth"));
    sizeForm_->addRow(tr("Depth"), tenonDepth_);
    floorClearance_ =
        holdingValue(kFloorClearance, tr("How far the tenon's bottom stays above the fixture's "
                                         "floor, so the stock sits on the seat by its shoulders"));
    sizeForm_->addRow(tr("Floor clearance"), floorClearance_);
    membersNote_ = new QLabel;
    membersNote_->setWordWrap(true);
    membersNote_->setStyleSheet(QStringLiteral("color: gray"));
    sizeForm_->addRow(membersNote_);
    sections->addWidget(sizeBox_, 1, Qt::AlignTop);

    pinsBox_ = new QGroupBox(tr("Locating pins"));
    auto* pinsLayout = new QVBoxLayout(pinsBox_);
    pins_ = new QTableWidget(0, 3);
    pins_->setObjectName(QStringLiteral("workholdingPins"));
    pins_->setHorizontalHeaderLabels({tr("Along"), tr("Across"), tr("Slot opens to")});
    pins_->horizontalHeader()->setSectionResizeMode(QHeaderView::Stretch);
    pins_->verticalHeader()->hide();
    pins_->setMaximumHeight(120);
    pins_->setMinimumWidth(200);
    pins_->setToolTip(tr("One row per round locating pin, from the middle of the dovetail: "
                         "along it, and across it towards flank B. The stock gets a slot per "
                         "pin: round about the pin, open through the nearer side."));
    pinsLayout->addWidget(pins_);
    auto* pinButtons = new QHBoxLayout;
    pickPins_ = new QPushButton(tr("Pick pins"));
    pickPins_->setObjectName(QStringLiteral("workholdingPickPins"));
    pickPins_->setCheckable(true);
    pickPins_->setToolTip(tr("Click the round side of each pin on the model; click this again "
                             "when done"));
    auto* addPin = new QPushButton(tr("Add by position"));
    auto* removePin = new QPushButton(tr("Remove"));
    for (QPushButton* b : {pickPins_, addPin, removePin}) {
        pinButtons->addWidget(b);
    }
    pinButtons->addStretch();
    pinsLayout->addLayout(pinButtons);
    auto* slotForm = new QFormLayout;
    slotWidth_ = holdingValue(kSlotWidth, tr("How wide each slot is: the pin's diameter, or a "
                                             "little more. A slot is as deep as the tenon"));
    slotForm->addRow(tr("Slot width"), slotWidth_);
    pinsLayout->addLayout(slotForm);
    sections->addWidget(pinsBox_, 1, Qt::AlignTop);
    connect(pins_, &QTableWidget::itemChanged, this, &WorkholdingLibraryDialog::pinsEdited);
    connect(pickPins_, &QPushButton::clicked, this,
            [this](bool on) { startPick(on ? Pick::Pins : Pick::None); });
    connect(addPin, &QPushButton::clicked, this, [this] {
        {
            const QSignalBlocker block(pins_);
            const int r = pins_->rowCount();
            pins_->insertRow(r);
            pins_->setItem(r, 0, new QTableWidgetItem(QStringLiteral("0")));
            pins_->setItem(r, 1, new QTableWidgetItem(QStringLiteral("0")));
        }
        pinsEdited();
    });
    connect(removePin, &QPushButton::clicked, this, [this] {
        if (const int r = pins_->currentRow(); r >= 0) {
            {
                const QSignalBlocker block(pins_);
                pins_->removeRow(r);
            }
            pinsEdited();
        }
    });

    machineBox_ = new QGroupBox(tr("On the machine"));
    auto* machineForm = new QFormLayout(machineBox_);
    auto* upLabel = new QLabel(tr("Model axis up"));
    upLabel->setToolTip(upTip);
    machineForm->addRow(upLabel, upRow);
    machineForm->addRow(upWarningRow_);
    roleRow(machineForm, kMountRole, mount_);
    roles_.back().label->setText(tr("Stands on"));
    topRow->addWidget(machineBox_, 2, Qt::AlignTop);
    editorLayout->addLayout(sections);

    result_ = new QLabel;
    result_->setObjectName(QStringLiteral("workholdingResult"));
    result_->setWordWrap(true);
    editorLayout->addWidget(result_);
    issues_ = new QLabel;
    issues_->setWordWrap(true);
    issues_->setStyleSheet(QStringLiteral("color: #d04040"));
    editorLayout->addWidget(issues_);
    buildJawsUi(editorLayout);

    // Everything a kind's page and the wizard set up, by hand.
    advancedToggle_ = new QToolButton;
    advancedToggle_->setText(tr("All parts, members, datums and holdings"));
    advancedToggle_->setCheckable(true);
    advancedToggle_->setToolButtonStyle(Qt::ToolButtonTextBesideIcon);
    advancedToggle_->setArrowType(Qt::RightArrow);
    advancedToggle_->setAutoRaise(true);
    editorLayout->addWidget(advancedToggle_);
    advanced_ = new QWidget;
    auto* advancedLayout = new QVBoxLayout(advanced_);
    advancedLayout->setContentsMargins(0, 0, 0, 0);

    auto* partsBox = new QGroupBox(tr("Parts"));
    auto* partsLayout = new QVBoxLayout(partsBox);
    auto* partsHelp = new QLabel(
        tr("Each body of the STEP file is a part, where the file puts it. Say what moves each "
           "one: the base (fixed) or a moving member. With several rows selected, a change to "
           "Carried by, Collides or Shown applies to all of them. Parts that do not collide are "
           "left out of the toolpaths' clearance and the collision checks."));
    partsHelp->setWordWrap(true);
    partsLayout->addWidget(partsHelp);
    parts_ = new PartTable(false, tr("Faces"));
    parts_->setMinimumHeight(160);
    partsLayout->addWidget(parts_);
    auto* partButtons = new QHBoxLayout;
    auto* importParts = new QPushButton(tr("Import STEP parts..."));
    auto* merge = new QPushButton(tr("Merge selected"));
    auto* removePart = new QPushButton(tr("Remove selected"));
    for (QPushButton* b : {importParts, merge, removePart}) {
        partButtons->addWidget(b);
    }
    partButtons->addStretch();
    partsLayout->addLayout(partButtons);
    advancedLayout->addWidget(partsBox);

    auto* membersBox = new QGroupBox(tr("Moving members"));
    auto* membersLayout = new QVBoxLayout(membersBox);
    auto* membersHelp = new QLabel(
        tr("A member (a jaw, a clamp) moves its parts and datums along its direction, its travel "
           "measured from where the parts are modelled, within its limits. A linked member "
           "follows another: its travel is the ratio times the other's, along its own direction "
           "(a self-centring vise's second jaw: the opposite direction, ratio 1)."));
    membersHelp->setWordWrap(true);
    membersLayout->addWidget(membersHelp);
    members_ = new QTableWidget(0, 8);
    members_->setHorizontalHeaderLabels({tr("Member"), tr("Dir x"), tr("Dir y"), tr("Dir z"),
                                         tr("Min travel"), tr("Max travel"), tr("Linked to"),
                                         tr("Ratio")});
    members_->horizontalHeader()->setSectionResizeMode(QHeaderView::Stretch);
    members_->verticalHeader()->hide();
    members_->setMinimumHeight(110);
    membersLayout->addWidget(members_);
    auto* memberButtons = new QHBoxLayout;
    auto* addMember = new QPushButton(tr("Add member"));
    auto* removeMember = new QPushButton(tr("Remove member"));
    auto* directionFromDatum = new QPushButton(tr("Direction from selected datum"));
    for (QPushButton* b : {addMember, removeMember, directionFromDatum}) {
        memberButtons->addWidget(b);
    }
    memberButtons->addStretch();
    membersLayout->addLayout(memberButtons);
    advancedLayout->addWidget(membersBox);

    auto* datumsBox = new QGroupBox(tr("Datums"));
    auto* datumsLayout = new QVBoxLayout(datumsBox);
    auto* datumsHelp = new QLabel(
        tr("Named points with a direction: picked on the parts in the preview (they move with "
           "the part's member), typed, offset from another datum, or midway between two. Jaw "
           "faces, the centre line, a dovetail's flanks and the seat are datums."));
    datumsHelp->setWordWrap(true);
    datumsLayout->addWidget(datumsHelp);
    datumTable_ = new QTableWidget(0, 5);
    datumTable_->setHorizontalHeaderLabels(
        {tr("Datum"), tr("Kind"), tr("On"), tr("Point"), tr("Direction")});
    datumTable_->horizontalHeader()->setSectionResizeMode(QHeaderView::Stretch);
    datumTable_->verticalHeader()->hide();
    datumTable_->setSelectionBehavior(QAbstractItemView::SelectRows);
    datumTable_->setEditTriggers(QAbstractItemView::NoEditTriggers);
    datumTable_->setMinimumHeight(140);
    datumsLayout->addWidget(datumTable_);
    auto* datumButtons = new QHBoxLayout;
    auto* typed = new QPushButton(tr("Typed"));
    auto* offset = new QPushButton(tr("Offset from selected"));
    auto* midpoint = new QPushButton(tr("Midpoint of two selected"));
    auto* flip = new QPushButton(tr("Flip direction"));
    auto* removeDatum = new QPushButton(tr("Remove"));
    for (QPushButton* b : {pickDatum_, pickPoint_, typed, offset, midpoint, flip, removeDatum}) {
        datumButtons->addWidget(b);
    }
    datumButtons->addStretch();
    datumsLayout->addLayout(datumButtons);
    datumForm_ = new QWidget;
    datumLayout_ = new QFormLayout(datumForm_);
    datumName_ = new QLineEdit;
    datumMember_ = new QComboBox;
    auto* pointRow = new QHBoxLayout;
    auto* dirRow = new QHBoxLayout;
    for (int k = 0; k < 3; ++k) {
        datumPoint_[k] = lengthNumber(unit_, -1e5, 1e5);
        datumDirection_[k] = number(-1, 1, 6);
        datumDirection_[k]->setSingleStep(0.1);
        pointRow->addWidget(datumPoint_[k]);
        dirRow->addWidget(datumDirection_[k]);
    }
    datumFrom_ = new QComboBox;
    datumTo_ = new QComboBox;
    datumAlong_ = new QComboBox;
    datumAlong_->addItem(tr("X"), static_cast<int>(DatumAxis::X));
    datumAlong_->addItem(tr("Y"), static_cast<int>(DatumAxis::Y));
    datumAlong_->addItem(tr("Z"), static_cast<int>(DatumAxis::Z));
    datumAlong_->addItem(tr("Its direction"), static_cast<int>(DatumAxis::Direction));
    datumDistance_ = lengthNumber(unit_, -1e5, 1e5);
    datumLayout_->addRow(tr("Name"), datumName_);
    datumLayout_->addRow(tr("Moves with"), datumMember_);
    datumLayout_->addRow(tr("Point"), pointRow);
    datumLayout_->addRow(tr("Direction"), dirRow);
    datumLayout_->addRow(tr("From"), datumFrom_);
    datumLayout_->addRow(tr("To"), datumTo_);
    datumLayout_->addRow(tr("Along"), datumAlong_);
    datumLayout_->addRow(tr("Distance"), datumDistance_);
    datumsLayout->addWidget(datumForm_);
    advancedLayout->addWidget(datumsBox);

    auto* holdingsBox = new QGroupBox(tr("Stock holdings"));
    auto* holdingsLayout = new QVBoxLayout(holdingsBox);
    auto* holdingsHelp = new QLabel(
        tr("One row per way the fixture holds stock; the settings above are the first row's. "
           "Each column says what it is when the pointer rests on its heading."));
    holdingsHelp->setWordWrap(true);
    holdingsLayout->addWidget(holdingsHelp);
    holdings_ = new QTableWidget(0, 20);
    holdings_->setHorizontalHeaderLabels({tr("Holding"),
                                          tr("Kind"),
                                          tr("Face A"),
                                          tr("Face B"),
                                          tr("Seat / tops"),
                                          tr("X datum"),
                                          tr("Axis"),
                                          tr("Grip depth"),
                                          tr("Tenon depth"),
                                          tr("Tenon width"),
                                          tr("Floor clearance"),
                                          tr("Dovetail as read"),
                                          tr("Slot width"),
                                          tr("Slot positions"),
                                          tr("Collet min Ø"),
                                          tr("Collet max Ø"),
                                          tr("Stock point"),
                                          tr("Fixed flank"),
                                          tr("Centre"),
                                          tr("Bed")});
    const QString holdingTips[] = {
        tr("The holding's name: a setup chooses the holding by it"),
        tr("Jaws clamp the stock's width, a dovetail holds a tenon, a seat takes the stock on a "
           "face, a chuck grips a bar on its diameter"),
        tr("Jaws: the face the stock's side sits on. Dovetail: flank A. Chuck: a jaw's gripping "
           "face"),
        tr("Jaws: the other clamping face (the stock is centred when both move). Dovetail: "
           "flank B"),
        tr("Jaws: the jaw tops. Dovetail: the face the stock's shoulders sit on. Seat: the face "
           "the stock sits on. Chuck: the front of the jaws"),
        tr("Seat: a datum whose direction the stock's X runs along"),
        tr("Chuck: the axis the bar is centred on"),
        tr("Jaws: how far the stock reaches below the jaw tops. Chuck: how far its end is behind "
           "the front of the jaws"),
        tr("Dovetail: the tenon's depth below the shoulder; 0 reaches down to the fixture's "
           "floor, less the floor clearance"),
        tr("Dovetail: the tenon's width at the shoulder; 0 is between the flanks as modelled"),
        tr("Dovetail: how far the tenon's bottom stays above the fixture's floor"),
        tr("Dovetail: the flank angles and the tenon's depth, as read from the model"),
        tr("Dovetail: the width of the slot each locating pin sits in; a slot is as deep as the "
           "tenon"),
        tr("Dovetail: each pin's place along the dovetail from the stock's middle, with its "
           "place across towards face B after a colon (20:12), separated by commas"),
        tr("Collet chuck: the smallest stock diameter it grips"),
        tr("Collet chuck: the largest stock diameter it grips"),
        tr("Seat: which point of the stock goes onto the seat datum"),
    };
    for (int c = 0; c < static_cast<int>(std::size(holdingTips)); ++c) {
        holdings_->horizontalHeaderItem(c)->setToolTip(holdingTips[c]);
    }
    // Every column at its own width, scrolled sideways: twenty do not fit.
    holdings_->horizontalHeader()->setSectionResizeMode(QHeaderView::ResizeToContents);
    holdings_->verticalHeader()->hide();
    holdings_->setMinimumHeight(110);
    holdingsLayout->addWidget(holdings_);
    auto* holdingButtons = new QHBoxLayout;
    auto* addJaws = new QPushButton(tr("Add jaws"));
    auto* addDovetail = new QPushButton(tr("Add dovetail"));
    auto* addSeat = new QPushButton(tr("Add seat"));
    auto* addChuck = new QPushButton(tr("Add chuck"));
    auto* removeHolding = new QPushButton(tr("Remove holding"));
    for (QPushButton* b : {addJaws, addDovetail, addSeat, addChuck, removeHolding}) {
        holdingButtons->addWidget(b);
    }
    holdingButtons->addStretch();
    holdingsLayout->addLayout(holdingButtons);
    advancedLayout->addWidget(holdingsBox);

    editorLayout->addWidget(advanced_);
    editorLayout->addStretch();
    scroll->setWidget(editor_);
    right->addWidget(scroll);
    right->setStretchFactor(0, 2);
    right->setStretchFactor(1, 3);
    splitter->addWidget(right);
    splitter->setStretchFactor(1, 4);
    splitter->setSizes({320, 1240});

    auto* bottom = new QHBoxLayout;
    save_ = new QPushButton(tr("Save to library"));
    use_ = new QPushButton;
    use_->hide();
    setPrimaryButton(use_); // the window's main action when choosing for a setup
    auto* close = new QPushButton(tr("Close"));
    bottom->addWidget(save_);
    bottom->addStretch();
    bottom->addWidget(use_);
    bottom->addWidget(close);
    root->addLayout(bottom);

    // Library.
    connect(list_, &QTreeWidget::currentItemChanged, this,
            &WorkholdingLibraryDialog::onListSelection);
    connect(add, &QPushButton::clicked, this, &WorkholdingLibraryDialog::newTemplate);
    connect(duplicate, &QPushButton::clicked, this, &WorkholdingLibraryDialog::duplicateCurrent);
    connect(delete_, &QPushButton::clicked, this, &WorkholdingLibraryDialog::deleteCurrent);
    connect(importButton, &QPushButton::clicked, this, &WorkholdingLibraryDialog::importTemplate);
    connect(exportButton, &QPushButton::clicked, this, &WorkholdingLibraryDialog::exportCurrent);
    connect(save_, &QPushButton::clicked, this, [this] { saveCurrent(); });
    connect(close, &QPushButton::clicked, this, &WorkholdingLibraryDialog::reject);
    connect(use_, &QPushButton::clicked, this, [this] {
        if ((dirty_ || (currentItem() && currentItem()->file.empty())) && !saveCurrent()) {
            return;
        }
        if (const Item* item = currentItem(); item && useHandler_) {
            useHandler_(item->package);
            accept();
        }
    });
    for (QLineEdit* e : {name_, description_}) {
        connect(e, &QLineEdit::textEdited, this, &WorkholdingLibraryDialog::markDirty);
    }
    connect(up_, &QComboBox::currentIndexChanged, this, [this] {
        markDirty();
        updatePreview();
    });
    connect(pickUp_, &QPushButton::clicked, this,
            [this](bool on) { startPick(on ? Pick::Up : Pick::None); });
    connect(flipUp_, &QPushButton::clicked, this, [this] { setUp(-shownUp()); });
    connect(useSeatUp_, &QPushButton::clicked, this, [this] { useSeatUp(); });
    connect(mount_, &QComboBox::currentIndexChanged, this, &WorkholdingLibraryDialog::markDirty);

    // Preview.
    connect(preview_, &OcctView::selectionChanged, this, [this] { previewPicked(); });
    connect(pickDatum_, &QPushButton::clicked, this,
            [this](bool on) { startPick(on ? Pick::Datum : Pick::None); });
    connect(pickPoint_, &QPushButton::clicked, this,
            [this](bool on) { startPick(on ? Pick::PointOnFace : Pick::None); });
    connect(hideSelected, &QPushButton::clicked, this, [this] {
        for (const int r : parts_->selectedRows()) {
            viewShown_[static_cast<std::size_t>(r)] = 0;
        }
        updatePreview();
    });
    connect(isolate, &QPushButton::clicked, this, [this] {
        const std::vector<int> rows = parts_->selectedRows();
        if (rows.empty()) {
            return;
        }
        std::fill(viewShown_.begin(), viewShown_.end(), 0);
        for (const int r : rows) {
            viewShown_[static_cast<std::size_t>(r)] = 1;
        }
        updatePreview();
        preview_->fitAll();
    });
    connect(showAll, &QPushButton::clicked, this, [this] {
        std::fill(viewShown_.begin(), viewShown_.end(), 1);
        updatePreview();
    });

    // Parts.
    connect(parts_, &PartTable::edited, this, [this] {
        markDirty();
        updatePreview();
    });
    connect(parts_, &QTableWidget::itemSelectionChanged, this,
            &WorkholdingLibraryDialog::updatePreview);
    connect(importParts, &QPushButton::clicked, this, &WorkholdingLibraryDialog::importParts);
    connect(merge, &QPushButton::clicked, this, &WorkholdingLibraryDialog::mergeSelectedParts);
    connect(removePart, &QPushButton::clicked, this,
            &WorkholdingLibraryDialog::removeSelectedParts);

    // Members.
    connect(members_, &QTableWidget::itemChanged, this, [this](QTableWidgetItem* item) {
        if (item->column() == kMin || item->column() == kMax) {
            settleLength(item, unit_);
        }
        membersEdited();
    });
    connect(addMember, &QPushButton::clicked, this, [this] {
        std::set<std::string> names(memberNames_.begin(), memberNames_.end());
        std::string name = tr("Moving jaw").toStdString();
        for (int n = 2; names.contains(name); ++n) {
            name = tr("Member %1").arg(n).toStdString();
        }
        addMemberRow({name, Vec3::UnitY(), 0.0, 100.0, {}, 1.0});
        membersEdited();
    });
    connect(removeMember, &QPushButton::clicked, this, [this] {
        if (const int r = members_->currentRow(); r >= 0) {
            members_->removeRow(r);
            membersEdited();
        }
    });
    connect(directionFromDatum, &QPushButton::clicked, this, [this] {
        const int m = members_->currentRow();
        const int d = datumTable_->currentRow();
        if (m < 0 || d < 0 || d >= static_cast<int>(datums_.size())) {
            QMessageBox::information(this, tr("Member direction"),
                                     tr("Select a member and a datum with a direction."));
            return;
        }
        try {
            const auto value = document::datumAt(editedPackage().workholding,
                                                 datums_[static_cast<std::size_t>(d)].name, {});
            if (value.direction.isZero()) {
                throw Error(ErrorCode::InvalidArgument, "the datum has no direction");
            }
            const QSignalBlocker block(members_);
            for (int k = 0; k < 3; ++k) {
                members_->setItem(m, kDirX + k, numberItem(value.direction[k]));
            }
            membersEdited();
        } catch (const Error& e) {
            QMessageBox::information(this, tr("Member direction"), QString::fromUtf8(e.what()));
        }
    });

    // Datums.
    connect(datumTable_, &QTableWidget::itemSelectionChanged, this,
            &WorkholdingLibraryDialog::datumSelected);
    connect(typed, &QPushButton::clicked, this, [this] {
        WorkholdingDatum d;
        d.name = uniqueDatumName("Datum");
        d.kind = DatumKind::Typed;
        addDatum(d);
    });
    connect(offset, &QPushButton::clicked, this, [this] {
        const int r = datumTable_->currentRow();
        if (r < 0 || r >= static_cast<int>(datums_.size())) {
            QMessageBox::information(this, tr("Offset datum"),
                                     tr("Select the datum to start from."));
            return;
        }
        WorkholdingDatum d;
        d.kind = DatumKind::Offset;
        d.from = datums_[static_cast<std::size_t>(r)].name;
        d.name = uniqueDatumName(d.from + " offset");
        d.along = DatumAxis::Direction;
        d.distance = 10.0;
        addDatum(d);
    });
    connect(midpoint, &QPushButton::clicked, this, [this] {
        std::vector<int> rows;
        for (const QModelIndex& i : datumTable_->selectionModel()->selectedRows()) {
            rows.push_back(i.row());
        }
        std::sort(rows.begin(), rows.end());
        if (rows.size() != 2) {
            QMessageBox::information(this, tr("Midpoint datum"), tr("Select two datums."));
            return;
        }
        WorkholdingDatum d;
        d.kind = DatumKind::Midpoint;
        d.from = datums_[static_cast<std::size_t>(rows[0])].name;
        d.to = datums_[static_cast<std::size_t>(rows[1])].name;
        d.name = uniqueDatumName("Centre");
        addDatum(d);
    });
    connect(flip, &QPushButton::clicked, this, [this] {
        const int r = datumTable_->currentRow();
        if (r >= 0 && r < static_cast<int>(datums_.size())) {
            auto& d = datums_[static_cast<std::size_t>(r)];
            if (d.kind == DatumKind::Picked || d.kind == DatumKind::Typed) {
                d.direction = -d.direction;
                refreshDatumTable();
                datumSelected();
                markDirty();
            }
        }
    });
    connect(removeDatum, &QPushButton::clicked, this, [this] {
        const int r = datumTable_->currentRow();
        if (r >= 0 && r < static_cast<int>(datums_.size())) {
            datums_.erase(datums_.begin() + r);
            refreshDatumTable();
            refreshDatumChoices();
            markDirty();
        }
    });
    connect(datumName_, &QLineEdit::editingFinished, this,
            &WorkholdingLibraryDialog::datumFormEdited);
    for (QComboBox* c : {datumMember_, datumFrom_, datumTo_, datumAlong_}) {
        connect(c, &QComboBox::currentIndexChanged, this,
                &WorkholdingLibraryDialog::datumFormEdited);
    }
    for (int k = 0; k < 3; ++k) {
        connect(datumPoint_[k], &QDoubleSpinBox::valueChanged, this,
                &WorkholdingLibraryDialog::datumFormEdited);
        connect(datumDirection_[k], &QDoubleSpinBox::valueChanged, this,
                &WorkholdingLibraryDialog::datumFormEdited);
    }
    connect(datumDistance_, &QDoubleSpinBox::valueChanged, this,
            &WorkholdingLibraryDialog::datumFormEdited);

    // Holdings.
    auto addHolding = [this](HoldingKind kind, const QString& base) {
        StockHolding h;
        h.kind = kind;
        std::set<std::string> names;
        for (const auto& x : editedHoldings()) {
            names.insert(x.name);
        }
        h.name = base.toStdString();
        for (int n = 2; names.contains(h.name); ++n) {
            h.name = QStringLiteral("%1 %2").arg(base).arg(n).toStdString();
        }
        addHoldingRow(h);
        markDirty();
    };
    connect(addJaws, &QPushButton::clicked, this,
            [addHolding] { addHolding(HoldingKind::Jaws, tr("Jaws")); });
    connect(addDovetail, &QPushButton::clicked, this,
            [addHolding] { addHolding(HoldingKind::Dovetail, tr("Dovetail")); });
    connect(addSeat, &QPushButton::clicked, this,
            [addHolding] { addHolding(HoldingKind::Seat, tr("Seat")); });
    connect(addChuck, &QPushButton::clicked, this,
            [addHolding] { addHolding(HoldingKind::Chuck, tr("Chuck")); });
    connect(removeHolding, &QPushButton::clicked, this, [this] {
        if (const int r = holdings_->currentRow(); r >= 0) {
            holdings_->removeRow(r);
            markDirty();
        }
    });
    connect(holdings_, &QTableWidget::itemChanged, this, [this](QTableWidgetItem* item) {
        const int c = item->column();
        if (std::find(std::begin(kHoldingLengths), std::end(kHoldingLengths), c) !=
            std::end(kHoldingLengths)) {
            settleLength(item, unit_);
        } else if (c == kSlotAt) {
            QStringList entries = slotPositionEntries(item->text());
            for (QString& entry : entries) {
                if (const auto at = slotPosition(entry)) {
                    entry = slotText(at->first, at->second);
                }
            }
            const QSignalBlocker block(holdings_);
            item->setText(entries.join(QStringLiteral(", ")));
        }
        markDirty();
    });

    // The simple part.
    connect(advancedToggle_, &QToolButton::toggled, this, [this](bool on) { showAdvanced(on); });
    for (QDoubleSpinBox* s : {minOpening_, maxOpening_}) {
        connect(s, &QDoubleSpinBox::valueChanged, this,
                &WorkholdingLibraryDialog::openingRangeEdited);
    }
    connect(type_, &QComboBox::currentIndexChanged, this, [this] {
        if (loading_) {
            return;
        }
        // A pick in progress was for the kind left behind: its row may be gone.
        startPick(Pick::None);
        // The kind's holding: made when the fixture has none, and the only holding made that
        // kind's when it is another's (a kind chosen is what the fixture is). Several holdings
        // are left as they are.
        const std::optional<document::FixtureType> type = shownType();
        if (type && *type != document::FixtureType::Custom && holdings_->rowCount() < 2) {
            const bool jaws = *type == document::FixtureType::Vise ||
                              *type == document::FixtureType::SelfCentringVise;
            const HoldingKind kind = jaws ? HoldingKind::Jaws
                                     : *type == document::FixtureType::Dovetail
                                         ? HoldingKind::Dovetail
                                     : *type == document::FixtureType::Seat ? HoldingKind::Seat
                                                                            : HoldingKind::Chuck;
            const auto named = [](HoldingKind k) {
                return k == HoldingKind::Jaws       ? tr("Jaws")
                       : k == HoldingKind::Dovetail ? tr("Dovetail")
                       : k == HoldingKind::Seat     ? tr("Seat")
                                                    : tr("Chuck");
            };
            if (holdings_->rowCount() == 0) {
                StockHolding h;
                h.kind = kind;
                h.name = named(kind).toStdString();
                h.depth = 0.0; // a dovetail's tenon: down to the floor, until one is typed
                addHoldingRow(h);
            } else if (auto* cell =
                           qobject_cast<QComboBox*>(holdings_->cellWidget(0, kHoldingKind));
                       cell && cell->currentData().toInt() != static_cast<int>(kind)) {
                const QSignalBlocker block(holdings_);
                const QSignalBlocker blockCell(cell);
                // It keeps its name: setups that use the fixture name the holding.
                cell->setCurrentIndex(cell->findData(static_cast<int>(kind)));
                if (kind == HoldingKind::Dovetail) {
                    // Not another kind's depth: down to the floor, until one is typed.
                    holdings_->setItem(0, kDepth, lengthItem(0.0, unit_));
                }
            }
        }
        markDirty();
        updatePreview();
    });
    connect(opening_, &QSlider::valueChanged, this, [this](int v) {
        const document::WorkholdingTemplate w = editedPackage().workholding;
        if (w.holdings.empty() || trial_->isChecked()) {
            return;
        }
        try {
            jogTravel_ = document::travelsForOpening(w, w.holdings.front(), v / 10.0, jogTravel_);
            openingValue_->setText(openingText(v / 10.0, unit_));
            for (const auto& [name, slider] : jog_) {
                const QSignalBlocker block(slider);
                slider->setValue(static_cast<int>(std::round(jogTravel_[name] * 10.0)));
            }
        } catch (const Error& e) {
            pickNote_->setText(inUnit(QString::fromUtf8(e.what()), unit_));
        }
        updatePreview();
    });
    connect(trial_, &QCheckBox::toggled, this, [this] {
        opening_->setEnabled(!trial_->isChecked());
        updatePreview();
    });
    for (QDoubleSpinBox* s : trialSize_) {
        connect(s, &QDoubleSpinBox::valueChanged, this, &WorkholdingLibraryDialog::updatePreview);
    }
    showAdvanced(QSettings().value(QStringLiteral("workholdingAdvanced"), false).toBool());
}

void WorkholdingLibraryDialog::setUseHandler(
    const QString& setupName, std::function<void(const document::WorkholdingPackage&)> handler) {
    useHandler_ = std::move(handler);
    use_->setText(tr("Use for %1").arg(setupName));
    use_->setVisible(static_cast<bool>(useHandler_));
}

// -- Library ----------------------------------------------------------------------------------

void WorkholdingLibraryDialog::reloadList(const std::optional<Uuid>& selectId) {
    items_.clear();
    std::vector<std::string> problems;
    for (auto& entry : WorkholdingLibrary::load(&problems)) {
        items_.push_back({std::move(entry.package), entry.file});
    }
    if (!problems.empty()) {
        QStringList text;
        for (const auto& p : problems) {
            text << qs(p);
        }
        QMessageBox::warning(this, tr("Workholding library"),
                             tr("Some workholding files could not be read:\n\n%1")
                                 .arg(text.join(QLatin1Char('\n'))));
    }
    fillList();
    int row = -1;
    for (std::size_t i = 0; selectId && i < items_.size(); ++i) {
        if (items_[i].package.workholding.id == *selectId) {
            row = static_cast<int>(i);
        }
    }
    if (row < 0 && list_->topLevelItemCount() > 0) {
        row = list_->topLevelItem(0)->data(0, kItemRole).toInt();
    }
    currentRow_ = -1;
    dirty_ = false;
    if (row >= 0) {
        selectItem(row);
    }
    editor_->setEnabled(row >= 0);
    updateIssues();
}

void WorkholdingLibraryDialog::fillList() {
    const QSignalBlocker block(list_);
    std::set<QString> collapsed;
    for (int i = 0; i < list_->topLevelItemCount(); ++i) {
        const QTreeWidgetItem* row = list_->topLevelItem(i);
        if (row->childCount() > 0 && !row->isExpanded()) {
            collapsed.insert(row->data(0, kChuckRole).toString());
        }
    }
    list_->clear();
    const auto entry = [this](std::size_t i) {
        const document::WorkholdingTemplate& w = items_[i].package.workholding;
        auto* row = new QTreeWidgetItem({qs(w.name)});
        row->setToolTip(0, qs(w.description));
        row->setData(0, kItemRole, static_cast<int>(i));
        return row;
    };
    std::vector<bool> placed(items_.size(), false);
    for (std::size_t i = 0; i < items_.size(); ++i) {
        const document::WorkholdingTemplate& w = items_[i].package.workholding;
        if (w.jawSet) {
            continue;
        }
        QTreeWidgetItem* row = entry(i);
        const QString id = qs(w.id.toString());
        row->setData(0, kChuckRole, id);
        list_->addTopLevelItem(row);
        for (std::size_t k = 0; k < items_.size(); ++k) {
            if (document::jawSetFits(w, items_[k].package.workholding)) {
                QTreeWidgetItem* set = entry(k);
                set->setData(0, kChuckRole, id);
                row->addChild(set);
                placed[k] = true;
            }
        }
        row->setExpanded(!collapsed.contains(id));
    }
    for (std::size_t i = 0; i < items_.size(); ++i) {
        if (items_[i].package.workholding.jawSet && !placed[i]) {
            list_->addTopLevelItem(entry(i));
        }
    }
}

void WorkholdingLibraryDialog::showInList(int row) {
    const QSignalBlocker block(list_);
    QTreeWidgetItem* found = nullptr;
    for (QTreeWidgetItemIterator it(list_); *it; ++it) {
        if ((*it)->data(0, kItemRole).toInt() != row) {
            continue;
        }
        const bool same = under_ && (*it)->data(0, kChuckRole).toString() == qs(under_->toString());
        if (!found || same) {
            found = *it;
        }
        if (same) {
            break;
        }
    }
    if (found) {
        under_ = Uuid::parse(ss(found->data(0, kChuckRole).toString()));
    }
    list_->setCurrentItem(found);
}

void WorkholdingLibraryDialog::selectTemplate(const Uuid& id) {
    for (std::size_t i = 0; i < items_.size(); ++i) {
        if (items_[i].package.workholding.id == id) {
            selectItem(static_cast<int>(i));
            return;
        }
    }
}

WorkholdingLibraryDialog::Item* WorkholdingLibraryDialog::currentItem() {
    return currentRow_ >= 0 && currentRow_ < static_cast<int>(items_.size())
               ? &items_[static_cast<std::size_t>(currentRow_)]
               : nullptr;
}

const WorkholdingLibraryDialog::Item* WorkholdingLibraryDialog::currentItem() const {
    return currentRow_ >= 0 && currentRow_ < static_cast<int>(items_.size())
               ? &items_[static_cast<std::size_t>(currentRow_)]
               : nullptr;
}

void WorkholdingLibraryDialog::onListSelection() {
    const QTreeWidgetItem* chosen = list_->currentItem();
    if (!chosen) {
        return;
    }
    const std::optional<Uuid> before =
        std::exchange(under_, Uuid::parse(ss(chosen->data(0, kChuckRole).toString())));
    if (!selectItem(chosen->data(0, kItemRole).toInt())) {
        under_ = before;
        showInList(currentRow_);
    }
    // The view is still handling the click: once it is done, the row it highlights is again the
    // one in the editor, also when a save filled the tree anew.
    QTimer::singleShot(0, this, [this] { showInList(currentRow_); });
}

bool WorkholdingLibraryDialog::selectItem(int row) {
    if (row == currentRow_) {
        return true;
    }
    if (dirty_) {
        const std::filesystem::path file = items_[static_cast<std::size_t>(row)].file;
        const std::optional<Uuid> under = under_;
        if (!confirmDiscard()) {
            return false;
        }
        under_ = under; // saving showed the one saved
        // Saving read the library again: the one asked for may have another index now.
        const auto it = std::find_if(items_.begin(), items_.end(),
                                     [&](const Item& item) { return item.file == file; });
        if (it == items_.end()) {
            return false;
        }
        row = static_cast<int>(it - items_.begin());
    }
    // An unsaved new template that is left is dropped.
    if (const Item* old = currentItem(); old && old->file.empty()) {
        const int dropped = currentRow_;
        items_.erase(items_.begin() + dropped);
        currentRow_ = -1;
        row = row > dropped ? row - 1 : row;
        fillList();
    }
    currentRow_ = row;
    showInList(row);
    if (const Item* item = currentItem()) {
        loadEditor(*item);
    }
    return true;
}

void WorkholdingLibraryDialog::loadEditor(const Item& item) {
    loading_ = true;
    startPick(Pick::None);
    const document::WorkholdingTemplate& w = item.package.workholding;
    name_->setText(qs(w.name));
    description_->setText(qs(w.description));
    type_->setCurrentIndex(std::max(0, type_->findData(w.type ? static_cast<int>(*w.type) : -1)));
    // As stored: an up off the model's axes is kept, not turned into one of them.
    if (up_->count() > 6) {
        const QSignalBlocker block(up_);
        up_->removeItem(6);
    }
    exactUp_.reset();
    showUp(w.up.norm() > 1e-12 ? w.up : Vec3(Vec3::UnitZ()));
    files_ = item.package.files;
    models_.clear();
    {
        const QSignalBlocker block(members_);
        members_->setRowCount(0);
    }
    memberNames_.clear();
    for (const auto& m : w.members) {
        addMemberRow(m);
    }
    for (int r = 0; r < members_->rowCount(); ++r) {
        memberNames_.push_back(members_->item(r, kMemberName)->text().toStdString());
    }
    std::vector<std::pair<QString, QString>> carriers;
    for (const auto& m : w.members) {
        carriers.emplace_back(qs(m.name), qs(m.name));
    }
    parts_->setRowCount(0);
    parts_->setCarriers(carriers);
    partData_.clear();
    for (const auto& p : w.parts) {
        addPartRow(p);
    }
    viewShown_.assign(partData_.size(), -1);
    datums_ = w.datums;
    exactLengths_.clear();
    setMm(parallelIncrement_, w.parallels.increment);
    setMm(parallelLength_, w.parallels.length);
    QStringList thicknesses;
    for (const double t : w.parallels.thicknesses) {
        thicknesses << lengthText(t) + lengthSuffix(unit_);
    }
    parallelThicknesses_->setText(thicknesses.join(QStringLiteral(", ")));
    {
        const QSignalBlocker block(holdings_);
        holdings_->setRowCount(0);
    }
    for (const auto& h : w.holdings) {
        addHoldingRow(h);
    }
    refreshDatumTable();
    refreshDatumChoices();
    mount_->setCurrentIndex(std::max(0, mount_->findData(qs(w.mount))));
    loadJaws(w);
    jogTravel_.clear();
    rebuildJog();
    editor_->setEnabled(true);
    delete_->setEnabled(true);
    loading_ = false;
    dirty_ = item.file.empty();
    previewFitted_ = false;
    refreshSimple();
    updatePreview();
    updateIssues();
}

document::WorkholdingPackage WorkholdingLibraryDialog::editedPackage() const {
    document::WorkholdingPackage pkg;
    document::WorkholdingTemplate& w = pkg.workholding;
    if (const Item* item = currentItem()) {
        w.id = item->package.workholding.id;
    }
    w.name = ss(name_->text());
    w.description = ss(description_->text());
    w.parts = editedParts();
    w.members = editedMembers();
    w.datums = datums_;
    w.holdings = editedHoldings();
    w.mount = mount_->currentData().toString().toStdString();
    w.type = shownType();
    w.up = shownUp();
    if (takesParallelSizes()) {
        w.parallels.increment = mmOf(parallelIncrement_);
        w.parallels.length = mmOf(parallelLength_);
        for (const QString& entry : slotPositionEntries(parallelThicknesses_->text())) {
            if (const auto t = parallelThickness(entry)) {
                w.parallels.thicknesses.push_back(*t);
            }
        }
    }
    // Each dovetail's floor as its flanks have it now (DL-0113); kept as it was read when a
    // flank's model is not loaded.
    for (StockHolding& h : w.holdings) {
        if (h.kind != HoldingKind::Dovetail) {
            continue;
        }
        const auto floor = document::dovetailFloorDepth(w, h, [this](const WorkholdingPart& p) {
            const auto it = models_.find(p.sha256);
            return it == models_.end() ? nullptr : &it->second;
        });
        if (floor) {
            h.floorDepth = *floor; // as measured, 0 included: the flanks end at the seat
        } else if (const Item* item = currentItem()) {
            // Not measured (a flank's model is not loaded): the floor as it was read stays
            // while the flanks are the ones it was read from, and is unknown (0) otherwise.
            const document::WorkholdingTemplate& before = item->package.workholding;
            const StockHolding* was = before.findHolding(h.name);
            const auto same = [&](const std::string& now, const std::string& then) {
                const WorkholdingDatum* a = w.findDatum(now);
                const WorkholdingDatum* b = before.findDatum(then);
                return a && b && *a == *b;
            };
            if (was && was->kind == HoldingKind::Dovetail && same(h.faceA, was->faceA) &&
                same(h.faceB, was->faceB)) {
                h.floorDepth = was->floorDepth;
            }
        }
    }
    editedJaws(w);
    for (const auto& p : w.parts) {
        if (const auto it = files_.find(p.sha256); it != files_.end()) {
            pkg.files.emplace(p.sha256, it->second);
        }
    }
    return pkg;
}

void WorkholdingLibraryDialog::markDirty() {
    if (loading_ || !currentItem()) {
        return;
    }
    refreshTopJaws();
    dirty_ = true;
    updateIssues();
    refreshSimple();
}

void WorkholdingLibraryDialog::updateIssues() {
    if (!currentItem()) {
        issues_->clear();
        save_->setEnabled(false);
        use_->setEnabled(false);
        delete_->setEnabled(false);
        return;
    }
    const document::WorkholdingPackage pkg = editedPackage();
    QStringList issues;
    for (const auto& issue : pkg.workholding.validate()) {
        issues << inUnit(qs(issue), unit_);
    }
    // Slot positions that are not numbers are not in the package: they stop Save and Use.
    const QStringList unread = unreadSlotPositions();
    issues << unread;
    issues_->setText(issues.join(QLatin1Char('\n')));
    // Each dovetail's angles as its flanks give them (DL-0113).
    {
        const QSignalBlocker block(holdings_);
        const auto& holdings = pkg.workholding.holdings;
        for (int r = 0; r < holdings_->rowCount() && r < static_cast<int>(holdings.size()); ++r) {
            QString text;
            const StockHolding& h = holdings[static_cast<std::size_t>(r)];
            if (h.kind == HoldingKind::Dovetail) {
                try {
                    const document::DovetailTenon t = document::dovetailTenon(pkg.workholding, h);
                    const auto degrees = [](double a) {
                        return QString::number(a * 180.0 / std::numbers::pi, 'f', 2);
                    };
                    text = std::abs(t.angleA - t.angleB) < 1e-9
                               ? tr("%1°").arg(degrees(t.angleA))
                               : tr("%1° / %2°").arg(degrees(t.angleA), degrees(t.angleB));
                    // The tenon as it will be made, and the floor it stays clear of.
                    text += h.floorDepth > 0.0
                                ? tr(", tenon %1 deep (floor %2)")
                                      .arg(formatLength(t.depth, unit_, false),
                                           formatLength(h.floorDepth, unit_, false))
                                : tr(", tenon %1 deep").arg(formatLength(t.depth, unit_, false));
                } catch (const Error&) {
                    // Its flanks are not chosen yet, or do not lean over the tenon.
                }
            }
            if (QTableWidgetItem* item = holdings_->item(r, kFlankAngles)) {
                item->setText(text);
            }
        }
    }
    refreshUpWarning(pkg.workholding);
    save_->setEnabled(dirty_ && issues.isEmpty());
    save_->setText(dirty_ ? tr("Save to library *") : tr("Save to library"));
    use_->setEnabled(issues.isEmpty());
}

bool WorkholdingLibraryDialog::saveCurrent() {
    if (!currentItem()) {
        return false;
    }
    // Whatever asks for the save (the button, leaving the fixture): what is typed and not
    // read would be left out of the file.
    if (const QStringList unread = unreadSlotPositions(); !unread.isEmpty()) {
        QMessageBox::warning(this, tr("Workholding library"), unread.join(QLatin1Char('\n')));
        return false;
    }
    const document::WorkholdingPackage pkg = editedPackage();
    try {
        WorkholdingLibrary::save(pkg);
    } catch (const Error& e) {
        QMessageBox::warning(this, tr("Workholding library"), QString::fromUtf8(e.what()));
        return false;
    }
    dirty_ = false;
    reloadList(pkg.workholding.id);
    return true;
}

bool WorkholdingLibraryDialog::confirmDiscard() {
    const auto answer = QMessageBox::question(
        this, tr("Workholding library"), tr("Save the changes to this workholding?"),
        QMessageBox::Save | QMessageBox::Discard | QMessageBox::Cancel);
    if (answer == QMessageBox::Save) {
        return saveCurrent();
    }
    if (answer == QMessageBox::Discard) {
        dirty_ = false;
        return true;
    }
    return false;
}

void WorkholdingLibraryDialog::reject() {
    if (dirty_ && !confirmDiscard()) {
        return;
    }
    QDialog::reject();
}

void WorkholdingLibraryDialog::newTemplate() {
    if (dirty_ && !confirmDiscard()) {
        return;
    }
    QSettings settings;
    const QString folder = settings.value(QStringLiteral("workholdingPartsFolder")).toString();
    const QStringList files =
        QFileDialog::getOpenFileNames(this, tr("New workholding from STEP"), folder,
                                      tr("STEP files (*.step *.stp *.STEP *.STP)"));
    if (files.isEmpty()) {
        return;
    }
    settings.setValue(QStringLiteral("workholdingPartsFolder"),
                      QFileInfo(files.front()).absolutePath());
    std::vector<document::SolidPart> parts = MachinePartsImportDialog::runSolids(files, this);
    if (parts.empty()) {
        return;
    }
    // Every body a part, then the wizard asks what it is and which parts and faces do what.
    auto [start, models] = packageFromParts(
        QFileInfo(files.front()).completeBaseName().toStdString(), std::move(parts));
    document::WorkholdingPackage result;
    if (runWizard(start, models, result)) {
        newFromPackage(std::move(result));
    } else if (QMessageBox::question(this, tr("New workholding"),
                                     tr("Keep the parts to set them up by hand?")) ==
               QMessageBox::Yes) {
        newFromPackage(std::move(start));
        showAdvanced(true);
    }
}

std::pair<document::WorkholdingPackage, std::map<std::string, cad::Model>>
WorkholdingLibraryDialog::packageFromParts(const std::string& name,
                                           std::vector<document::SolidPart> parts) const {
    document::WorkholdingPackage pkg;
    pkg.workholding.name = name;
    std::map<std::string, cad::Model> models;
    static constexpr std::uint32_t kPalette[] = {0x6B809E, 0xA08C6E, 0x6E9E7C,
                                                 0x9E6E8E, 0x8E9E6E, 0x6E9A9E};
    CancelToken cancel;
    NullProgress progress;
    for (auto& solid : parts) {
        try {
            std::string bytes = solid.model.exportStepData();
            WorkholdingPart part;
            part.name = solid.name;
            part.sha256 = sha256Hex(bytes);
            part.colour = solid.colour ? *solid.colour : kPalette[pkg.workholding.parts.size() % 6];
            // Read back from its file: the sub-shape numbers datums refer to.
            models.emplace(part.sha256,
                           cad::Model::importStepData(bytes, solid.name, cancel, progress));
            pkg.files.emplace(part.sha256, std::move(bytes));
            pkg.workholding.parts.push_back(part);
        } catch (const Error&) {
            // a body that does not write: left out (rare: the import read it)
        }
    }
    return {std::move(pkg), std::move(models)};
}

bool WorkholdingLibraryDialog::runWizard(const document::WorkholdingPackage& start,
                                         const std::map<std::string, cad::Model>& models,
                                         document::WorkholdingPackage& result) {
    WorkholdingWizard wizard(start, models, this);
    if (wizard.exec() != QDialog::Accepted) {
        return false;
    }
    result = wizard.result();
    return true;
}

void WorkholdingLibraryDialog::setUpWithWizard() {
    if (!currentItem()) {
        return;
    }
    document::WorkholdingPackage start = editedPackage();
    if (start.workholding.parts.empty()) {
        QMessageBox::information(this, tr("Set up workholding"),
                                 tr("Import the workholding's STEP parts first."));
        return;
    }
    std::map<std::string, cad::Model> models;
    for (const auto& p : start.workholding.parts) {
        if (const cad::Model* m = modelOf(p.sha256)) {
            models.emplace(p.sha256, *m);
        }
    }
    document::WorkholdingPackage result;
    if (!runWizard(start, models, result)) {
        return;
    }
    // In the editor as the edited template (not saved yet).
    Item edited{std::move(result), {}};
    loadEditor(edited);
    dirty_ = true;
    updateIssues();
}

void WorkholdingLibraryDialog::newFromPackage(document::WorkholdingPackage package) {
    items_.push_back({std::move(package), {}});
    fillList();
    dirty_ = false;
    selectItem(static_cast<int>(items_.size()) - 1);
}

void WorkholdingLibraryDialog::showAdvanced(bool on) {
    {
        const QSignalBlocker block(advancedToggle_);
        advancedToggle_->setChecked(on);
    }
    advancedToggle_->setArrowType(on ? Qt::DownArrow : Qt::RightArrow);
    updateSectionVisibility();
    // The members' own travel sliders belong to the hand-made setup.
    for (int r = 0; r < jogForm_->rowCount(); ++r) {
        jogForm_->setRowVisible(r, on);
    }
    QSettings().setValue(QStringLiteral("workholdingAdvanced"), on);
}

void WorkholdingLibraryDialog::refreshSimple() {
    const document::WorkholdingTemplate w = editedPackage().workholding;
    const bool wasLoading = loading_;
    loading_ = true;
    std::optional<std::pair<double, double>> range;
    const document::StockHolding* h = w.holdings.empty() ? nullptr : &w.holdings.front();
    if (h) {
        try {
            range = h->kind == HoldingKind::Seat ? std::nullopt : document::openingRange(w, *h);
        } catch (const Error&) {
            range.reset();
        }
    }
    // A chuck grips round stock: a diameter and a length along its axis.
    const bool round = h && h->kind == HoldingKind::Chuck;
    rangeLabel_->setText(round ? tr("Diameters gripped") : tr("Opening range"));
    trialLabel_[0]->setText(round ? tr("Diameter") : tr("Width"));
    trialSize_[0]->setToolTip(round ? tr("The diameter the jaws close on")
                                    : tr("Across the jaws, from one clamping face to the other"));
    trialLabel_[1]->setVisible(!round);
    trialSize_[1]->setVisible(!round);
    trialLabel_[2]->setText(round ? tr("Length") : tr("Height"));
    trialSize_[2]->setToolTip(round ? tr("From the stock's end in the jaws to its front")
                                    : tr("From the stock's bottom to its top"));
    // A collet chuck's range is its stock diameters, not its members' travel.
    const bool collet = h && h->kind == HoldingKind::Chuck && !range;
    const std::optional<std::pair<double, double>> shown =
        collet ? std::optional(std::pair{h->minDiameter, h->maxDiameter}) : range;
    rangeRow_->setEnabled(shown.has_value());
    if (shown) {
        setMm(minOpening_, shown->first);
        setMm(maxOpening_, shown->second);
    }
    gripDepth_->setEnabled(h && (h->kind == HoldingKind::Jaws || h->kind == HoldingKind::Chuck));
    if (h) {
        setMm(gripDepth_, h->gripDepth);
    }
    openingBar_->setVisible(h != nullptr);
    // Nothing moves (a dovetail as modelled, a plate, a collet): no opening to set.
    for (QWidget* part : {static_cast<QWidget*>(openingLabel_), static_cast<QWidget*>(opening_),
                          static_cast<QWidget*>(openingValue_)}) {
        part->setVisible(range.has_value());
    }
    opening_->setEnabled(range.has_value() && !trial_->isChecked());
    if (range && h) {
        const QSignalBlocker block(opening_);
        opening_->setRange(static_cast<int>(std::floor(range->first * 10.0)),
                           static_cast<int>(std::ceil(range->second * 10.0)));
        try {
            const double now =
                document::holdingOpening(w, *h, document::memberTravels(w, jogTravel_));
            opening_->setValue(static_cast<int>(std::round(now * 10.0)));
            openingValue_->setText(openingText(now, unit_));
        } catch (const Error&) {
            openingValue_->clear();
        }
    } else {
        openingValue_->clear();
    }
    refreshTypePage(w);
    loading_ = wasLoading;
}

std::optional<document::FixtureType> WorkholdingLibraryDialog::shownType() const {
    const int kind = type_->currentData().toInt();
    return kind < 0 ? std::nullopt : std::optional(static_cast<document::FixtureType>(kind));
}

void WorkholdingLibraryDialog::updateSectionVisibility() {
    using document::FixtureType;
    const std::optional<FixtureType> type = shownType();
    const bool page = type && *type != FixtureType::Custom;
    const bool all = advancedToggle_->isChecked();
    holdsBox_->setVisible(page);
    sizeBox_->setVisible(page && *type != FixtureType::Seat);
    pinsBox_->setVisible(type == FixtureType::Dovetail);
    machineBox_->setVisible(type.has_value());
    result_->setVisible(type == FixtureType::Dovetail && !result_->text().isEmpty());
    // Jaw sets go with chucks; a fixture set up by hand has only the tables.
    jawsBox_->setVisible(all || type == FixtureType::Chuck || jawRole_->currentIndex() != 0);
    advanced_->setVisible(all || type == FixtureType::Custom);
}

void WorkholdingLibraryDialog::refreshTypePage(const document::WorkholdingTemplate& w) {
    using document::FixtureType;
    const std::optional<FixtureType> type = w.type;
    const StockHolding* h = w.holdings.empty() ? nullptr : &w.holdings.front();
    // What each datum is called for this kind; empty: the kind has no such datum.
    const auto roleName = [&](int column) -> QString {
        if (!type) {
            return {};
        }
        switch (*type) {
        case FixtureType::Vise:
            return column == kFaceA   ? tr("Fixed jaw face")
                   : column == kFaceB ? tr("Moving jaw face")
                   : column == kSeat  ? tr("Jaw tops")
                   : column == kBed   ? tr("Bed")
                                      : QString();
        case FixtureType::SelfCentringVise:
            return column == kFaceA   ? tr("First jaw face")
                   : column == kFaceB ? tr("Second jaw face")
                   : column == kSeat  ? tr("Jaw tops")
                   : column == kBed   ? tr("Bed")
                                      : QString();
        case FixtureType::Dovetail:
            return column == kFaceA    ? tr("Flank A")
                   : column == kFaceB  ? tr("Flank B")
                   : column == kSeat   ? tr("Seat")
                   : column == kCentre ? tr("Centre")
                                       : QString();
        case FixtureType::Seat:
            return column == kSeat     ? tr("Seat face")
                   : column == kXDatum ? tr("Stock's X along")
                                       : QString();
        case FixtureType::Chuck:
            return column == kAxis    ? tr("Axis")
                   : column == kFaceA ? tr("Gripping face")
                   : column == kSeat  ? tr("Jaw front")
                                      : QString();
        case FixtureType::Collet:
            return column == kAxis    ? tr("Bore axis")
                   : column == kFaceA ? tr("Bore face")
                   : column == kSeat  ? tr("Front")
                                      : QString();
        case FixtureType::Custom:
            break;
        }
        return {};
    };
    for (const RoleRow& r : roles_) {
        if (r.column == kMountRole) {
            continue; // the mount's own combo, filled with the datum choices
        }
        const QString name = roleName(r.column);
        holdsForm_->setRowVisible(r.row, !name.isEmpty());
        r.label->setText(name);
        const std::string chosen = !h                    ? std::string()
                                   : r.column == kFaceA  ? h->faceA
                                   : r.column == kFaceB  ? h->faceB
                                   : r.column == kSeat   ? h->seat
                                   : r.column == kXDatum ? h->xDatum
                                   : r.column == kCentre ? h->centre
                                   : r.column == kBed    ? h->bed
                                                         : h->axis;
        const QSignalBlocker block(r.combo);
        r.combo->clear();
        r.combo->addItem(r.column == kXDatum                       ? tr("(the fixture's X)")
                         : r.column == kCentre || r.column == kBed ? tr("(none)")
                                                                   : tr("(choose)"),
                         QString());
        for (const auto& d : w.datums) {
            r.combo->addItem(qs(d.name), qs(d.name));
        }
        r.combo->setCurrentIndex(std::max(0, r.combo->findData(qs(chosen))));
        r.combo->setEnabled(h != nullptr);
        r.pick->setEnabled(h != nullptr);
    }
    holdsForm_->setRowVisible(anchorRow_, type == FixtureType::Seat);
    if (h) {
        for (int k = 0; k < 3; ++k) {
            const QSignalBlocker block(anchor_[k]);
            anchor_[k]->setCurrentIndex(std::clamp(h->anchor[static_cast<std::size_t>(k)], 0, 2));
        }
    }

    const bool dovetail = type == FixtureType::Dovetail;
    const bool round = type == FixtureType::Chuck || type == FixtureType::Collet;
    const bool jaws = type == FixtureType::Vise || type == FixtureType::SelfCentringVise;
    sizeBox_->setTitle(dovetail ? tr("Tenon") : round ? tr("Grip") : tr("Opening"));
    // A dovetail whose flank moves opens over a range too; one as modelled has none to set.
    sizeForm_->setRowVisible(rangeRow_, jaws || round || (dovetail && !w.members.empty()));
    // With parallels the setups' choice of them gives it; a holding without a bed has its own.
    const bool ownGrip =
        !(w.parallels.increment > 0.0) || (h && h->bed.empty() && w.holdings.size() > 1);
    sizeForm_->setRowVisible(gripDepth_, (jaws && ownGrip) || round);
    for (QWidget* field :
         {static_cast<QWidget*>(parallelIncrement_), static_cast<QWidget*>(parallelThicknesses_),
          static_cast<QWidget*>(parallelLength_)}) {
        sizeForm_->setRowVisible(field, jaws);
    }
    for (QDoubleSpinBox* spin : {tenonWidth_, tenonDepth_, floorClearance_}) {
        sizeForm_->setRowVisible(spin, dovetail);
    }
    sizeForm_->setRowVisible(fixedFlank_, dovetail);
    if (h) {
        const QSignalBlocker block(fixedFlank_);
        fixedFlank_->setCurrentIndex(
            std::max(0, fixedFlank_->findData(static_cast<int>(h->fixedFlank))));
        setMm(tenonWidth_, h->tenonWidth);
        setMm(tenonDepth_, h->depth);
        setMm(floorClearance_, h->floorClearance);
        setMm(slotWidth_, h->slotWidth);
    }
    // What moves, said in a line: the parts table and the members table set it.
    QStringList moving;
    for (const WorkholdingMember& m : w.members) {
        moving << (m.linkedTo.empty()
                       ? tr("%1 moves along %2").arg(qs(m.name), modelDirection(m.direction))
                       : tr("%1 follows %2").arg(qs(m.name), qs(m.linkedTo)));
    }
    membersNote_->setText(moving.join(QStringLiteral("; ")));
    sizeForm_->setRowVisible(membersNote_, (jaws || round) && !moving.isEmpty());

    // A dovetail: what its flanks give, its pins, and what the stock is cut to.
    QString read;
    QString cut;
    if (dovetail && h) {
        const auto length = [this](double v) {
            return formatLength(v, unit_);
        };
        const auto degrees = [](double a) {
            return QString::number(a * 180.0 / std::numbers::pi, 'f', 2);
        };
        try {
            const document::DovetailTenon t = document::dovetailTenon(w, *h);
            read = tr("Read from the model: flanks at %1° and %2°")
                       .arg(degrees(t.angleA), degrees(t.angleB));
            if (h->floorDepth > 0.0) {
                read += tr(", the floor %1 below the seat").arg(length(h->floorDepth));
            }
            cut = tr("Stock is cut to a tenon %1 wide and %2 deep")
                      .arg(length(t.width), length(t.depth));
            if (!t.slotOffsets.empty()) {
                cut += tr(", with a slot %1 wide, as deep as the tenon, at each pin")
                           .arg(length(t.slotWidth));
            }
            cut += QLatin1Char('.');
            if (const auto off = document::dovetailOffCentre(w, *h);
                off && *off > document::kOffCentreTolerance) {
                cut += tr(" The stock's middle is %1 off the centre.").arg(length(*off));
            }
        } catch (const Error&) {
            // Its flanks are not chosen yet, or do not hold a tenon: the issues say which.
        }
    }
    asRead_->setText(read);
    holdsForm_->setRowVisible(asRead_, !read.isEmpty());
    result_->setText(cut);
    const QTableWidgetItem* slotsAt =
        holdings_->rowCount() > 0 ? holdings_->item(0, kSlotAt) : nullptr;
    showPins(slotsAt ? slotsAt->text() : QString());

    // No kind yet (a file written before it was kept): ask. A jaw set is no fixture.
    QString note;
    if (!type && jawRole_->currentIndex() != 2) {
        note = tr("Choose what kind of workholding this is, to see its settings.");
    } else if (type && *type != FixtureType::Custom && w.holdings.size() > 1) {
        note = tr("These are the settings of '%1'. The other holdings are in the table below.")
                   .arg(qs(h->name));
    }
    typeNote_->setText(note);
    updateSectionVisibility();
}

void WorkholdingLibraryDialog::setRoleDatum(int column, const QString& datum) {
    const auto set = [&](int c) {
        if (auto* cell = qobject_cast<QComboBox*>(holdings_->cellWidget(0, c))) {
            cell->setCurrentIndex(std::max(0, cell->findData(datum)));
        }
    };
    set(column);
}

void WorkholdingLibraryDialog::showPins(const QString& positions) {
    const QSignalBlocker block(pins_);
    const QStringList entries = slotPositionEntries(positions);
    pins_->setRowCount(static_cast<int>(entries.size()));
    for (int r = 0; r < static_cast<int>(entries.size()); ++r) {
        const auto at = slotPosition(entries[r]);
        // What is not a position is shown as typed, each part in its cell: the issues name it.
        const QString typed = entries[r].trimmed();
        const qsizetype colon = typed.indexOf(QLatin1Char(':'));
        const QString cells[] = {at          ? lengthText(at->first)
                                 : colon < 0 ? typed
                                             : typed.left(colon).trimmed(),
                                 at          ? lengthText(at->second)
                                 : colon < 0 ? QString()
                                             : typed.mid(colon + 1).trimmed(),
                                 !at                 ? QString()
                                 : at->second >= 0.0 ? tr("Flank B's side")
                                                     : tr("Flank A's side")};
        for (int c = 0; c < 3; ++c) {
            QTableWidgetItem* item = pins_->item(r, c);
            if (!item) {
                item = new QTableWidgetItem;
                if (c == 2) {
                    item->setFlags(Qt::ItemIsEnabled);
                }
                pins_->setItem(r, c, item);
            }
            if (item->text() != cells[c]) {
                item->setText(cells[c]);
            }
        }
    }
}

void WorkholdingLibraryDialog::pinsEdited() {
    if (loading_ || holdings_->rowCount() == 0) {
        return;
    }
    QStringList entries;
    for (int r = 0; r < pins_->rowCount(); ++r) {
        const QString along = pins_->item(r, 0) ? pins_->item(r, 0)->text().trimmed() : QString();
        const QString across = pins_->item(r, 1) ? pins_->item(r, 1)->text().trimmed() : QString();
        const auto alongMm = lengthOf(along);
        const auto acrossMm = lengthOf(across);
        if (alongMm && (across.isEmpty() || acrossMm)) {
            entries << slotText(*alongMm, acrossMm.value_or(0.0));
            continue;
        }
        // A cell is one number. What is not (nothing along, two numbers pasted into a cell) is
        // kept as an entry that cannot be read, so the issues name it, each cell as typed so
        // it is put right where it is: but for a comma or a colon in it, which would make it
        // other pins, and left empty it would be saved as no pin.
        const auto kept = [](QString cell) {
            cell.replace(QLatin1Char(','), QLatin1Char(' '))
                .replace(QLatin1Char(':'), QLatin1Char(' '));
            return cell.simplified();
        };
        QString first = kept(along);
        QString second = kept(across);
        const bool firstNumber = lengthOf(first).has_value();
        const bool secondNumber = lengthOf(second).has_value();
        if (first.isEmpty()) {
            first = QStringLiteral("?");
        } else if (firstNumber && (second.isEmpty() || secondNumber)) {
            // Without its separator, a number: marked in the cell that had it, so putting that
            // cell right is all it takes.
            if (!second.isEmpty() && second != across) {
                second = QStringLiteral("? ") + second;
            } else {
                first = QStringLiteral("? ") + first;
            }
        }
        entries << (second.isEmpty() ? first : QStringLiteral("%1:%2").arg(first, second));
    }
    // The holding's cell is what is saved (and what says a position is not one).
    holdings_->setItem(0, kSlotAt, new QTableWidgetItem(entries.join(QStringLiteral(", "))));
}

QString WorkholdingLibraryDialog::pickedForRole(const WorkholdingPart& part,
                                                const cad::Model& model, cad::SubShapeType type,
                                                int index) {
    const auto row = std::find_if(roles_.begin(), roles_.end(),
                                  [&](const RoleRow& r) { return r.column == pickRole_; });
    if (row == roles_.end() || (pickRole_ != kMountRole && holdings_->rowCount() == 0)) {
        return {};
    }
    const HoldingKind kind =
        pickRole_ == kMountRole ? HoldingKind::Seat : editedHoldings().front().kind;
    const bool collet = shownType() == document::FixtureType::Collet;
    WorkholdingDatum d;
    // A chuck's gripping face on a round face: a point on it at the radius gripped, as the
    // wizard takes it (a round face's own datum is its axis, where nothing grips). A collet's
    // bore picked for its axis gives its bore face too, while none is chosen.
    std::optional<WorkholdingDatum> bore;
    try {
        d = document::pickedDatum("", part, model, type, index);
        if (kind == HoldingKind::Chuck && type == cad::SubShapeType::Face &&
            (pickRole_ == kFaceA || (pickRole_ == kAxis && collet))) {
            const cad::SubShapeGeometry g = cad::subShapeGeometry(model, type, index);
            if (g.kind == cad::SubShapeGeometry::Kind::Cylinder) {
                const Vec3 c = cad::signatureOf(model, type, index).centroid;
                const Vec3 along = g.direction.normalized();
                Vec3 out = c - g.point;
                out -= out.dot(along) * along;
                if (out.norm() < 1e-6) {
                    out = along.unitOrthogonal(); // a full bore: any side
                }
                const Vec3 on =
                    g.point + (c - g.point).dot(along) * along + g.radius * out.normalized();
                const WorkholdingDatum grip =
                    document::pickedDatum("", part, model, type, index, on);
                if (pickRole_ == kFaceA) {
                    d = grip;
                } else {
                    bore = grip;
                }
            }
        }
    } catch (const Error& e) {
        return inUnit(QString::fromUtf8(e.what()), unit_);
    }
    // A face that clamps or seats is flat; an axis is a round face's or a circular edge's.
    const bool flat = pickRole_ == kMountRole || pickRole_ == kBed ||
                      (pickRole_ == kSeat && kind != HoldingKind::Chuck) ||
                      ((pickRole_ == kFaceA || pickRole_ == kFaceB) &&
                       (kind == HoldingKind::Jaws || kind == HoldingKind::Dovetail));
    if (flat && d.shape != DatumShape::Plane) {
        return tr("%1 is a flat face: click one.").arg(row->label->text());
    }
    if (pickRole_ == kAxis && d.shape != DatumShape::Axis) {
        return tr("The axis is a round face's or a circular edge's: click one.");
    }
    if (pickRole_ == kCentre && d.shape != DatumShape::Axis) {
        return tr("The centre is a round face's or a circular edge's: click one.");
    }
    if (pickRole_ == kXDatum && d.direction.isZero()) {
        return tr("Click a straight edge or a flat face: the stock's X runs along it.");
    }
    // The datum the row has, when it was picked too and nothing else uses it, is picked again;
    // else a new one (a datum another holding, the mount, a datum or a jaw stands on stays).
    const std::string chosen = row->combo->currentData().toString().toStdString();
    const auto existing = std::find_if(datums_.begin(), datums_.end(), [&](const auto& x) {
        return !chosen.empty() && x.name == chosen && x.kind == DatumKind::Picked;
    });
    int uses = 0;
    if (existing != datums_.end()) {
        const document::WorkholdingTemplate w = editedPackage().workholding;
        const auto count = [&](const std::string& name) {
            uses += name == chosen ? 1 : 0;
        };
        for (const StockHolding& h : w.holdings) {
            for (const std::string* name :
                 {&h.faceA, &h.faceB, &h.seat, &h.xDatum, &h.axis, &h.centre, &h.bed}) {
                count(*name);
            }
        }
        count(w.mount);
        for (const WorkholdingDatum& x : w.datums) {
            count(x.from);
            count(x.to);
        }
        if (w.jawMount) {
            count(w.jawMount->seat);
        }
        if (w.jawSet) {
            count(w.jawSet->front);
            for (const auto& option : w.jawSet->options) {
                count(option.seat);
                for (const auto& step : option.steps) {
                    count(step.grip);
                    count(step.stop);
                }
            }
        }
    }
    if (existing != datums_.end() && uses <= 1) {
        d.name = existing->name;
        *existing = d;
    } else {
        d.name = uniqueDatumName(row->label->text().toStdString());
        datums_.push_back(d);
    }
    const bool needsBore = bore && comboText(holdings_, 0, kFaceA).empty();
    if (needsBore) {
        bore->name = uniqueDatumName(tr("Bore face").toStdString());
        datums_.push_back(*bore);
    }
    startPick(Pick::None);
    refreshDatumTable();
    refreshDatumChoices();
    if (pickRole_ == kMountRole) {
        mount_->setCurrentIndex(std::max(0, mount_->findData(qs(d.name))));
    } else {
        setRoleDatum(pickRole_, qs(d.name));
        if (needsBore) {
            setRoleDatum(kFaceA, qs(bore->name));
        }
    }
    markDirty();
    updatePreview();
    return tr("%1: picked on '%2'.").arg(row->label->text(), qs(part.name));
}

QString WorkholdingLibraryDialog::pickedPin(const WorkholdingPart& part, cad::SubShapeType type,
                                            int index) {
    const document::WorkholdingTemplate w = editedPackage().workholding;
    if (w.holdings.empty() || holdings_->rowCount() == 0) {
        return {};
    }
    const StockHolding& h = w.holdings.front();
    try {
        document::WorkholdingPick pick;
        pick.part = part.id;
        pick.type = type;
        pick.index = index;
        const document::DovetailPins pins = document::dovetailPins(
            w, h, {pick}, [this](const WorkholdingPart& p) { return modelOf(p.sha256); });
        if (pins.along.empty()) {
            return tr("Click the round side of a pin (a cylinder).");
        }
        const double along = pins.along.front();
        const double across = pins.across.empty() ? 0.0 : pins.across.front();
        for (std::size_t i = 0; i < h.slotOffsets.size(); ++i) {
            const double has = i < h.slotAcross.size() ? h.slotAcross[i] : 0.0;
            if (std::abs(h.slotOffsets[i] - along) < 1e-3 && std::abs(has - across) < 1e-3) {
                return tr("That pin has its slot already.");
            }
        }
        // The slots are one width: this pin's diameter where that is more than they have, so a
        // pin picked later never narrows them for the others.
        StockHolding sized = h;
        document::setDovetailSlots(sized, pins, 0.0);
        sized.slotWidth = std::max(sized.slotWidth, h.slotWidth);
        const auto rounded = [](double v) {
            const double r = std::round(v * 1e6) / 1e6;
            return r == 0.0 ? 0.0 : r;
        };
        QString positions =
            holdings_->item(0, kSlotAt) ? holdings_->item(0, kSlotAt)->text().trimmed() : QString();
        positions += (positions.isEmpty() ? QString() : QStringLiteral(", ")) +
                     slotText(rounded(along), rounded(across));
        {
            const QSignalBlocker block(holdings_);
            holdings_->setItem(0, kSlotAt, new QTableWidgetItem(positions));
            holdings_->setItem(0, kSlotWidth, lengthItem(sized.slotWidth, unit_));
        }
        markDirty();
        return tr("Pin added: its slot opens to %1.")
            .arg(across >= 0.0 ? tr("flank B's side") : tr("flank A's side"));
    } catch (const Error& e) {
        return inUnit(QString::fromUtf8(e.what()), unit_);
    }
}

void WorkholdingLibraryDialog::openingRangeEdited() {
    if (loading_) {
        return;
    }
    document::WorkholdingTemplate w = editedPackage().workholding;
    if (w.holdings.empty() || !(maxOpening_->value() > minOpening_->value())) {
        return;
    }
    bool collet = false;
    try {
        const StockHolding& h = w.holdings.front();
        collet = h.kind == HoldingKind::Chuck && !document::openingRange(w, h);
    } catch (const Error&) {
    }
    if (collet) {
        // A collet chuck: the diameters are the holding's (its table is what is saved).
        {
            const QSignalBlocker block(holdings_);
            holdings_->setItem(0, kMinDiameter, lengthItem(mmOf(minOpening_), unit_));
            holdings_->setItem(0, kMaxDiameter, lengthItem(mmOf(maxOpening_), unit_));
        }
        markDirty();
        refreshSimple();
        updatePreview(); // a trial stock in or out of the new range
        return;
    }
    try {
        document::setOpeningRange(w, w.holdings.front(), mmOf(minOpening_), mmOf(maxOpening_));
    } catch (const Error& e) {
        pickNote_->setText(inUnit(QString::fromUtf8(e.what()), unit_));
        return;
    }
    // The members' ranges follow (their table is what is saved).
    {
        const QSignalBlocker block(members_);
        for (int r = 0; r < members_->rowCount(); ++r) {
            const std::string name =
                members_->item(r, kMemberName) ? ss(members_->item(r, kMemberName)->text()) : "";
            if (const WorkholdingMember* m = w.findMember(name)) {
                members_->setItem(r, kMin, lengthItem(m->minTravel, unit_));
                members_->setItem(r, kMax, lengthItem(m->maxTravel, unit_));
            }
        }
    }
    rebuildJog();
    markDirty();
    refreshSimple();
}

void WorkholdingLibraryDialog::duplicateCurrent() {
    if (!currentItem() || (dirty_ && !confirmDiscard())) {
        return;
    }
    document::WorkholdingPackage copy = currentItem()->package;
    copy.workholding.id = Uuid::generate();
    copy.workholding.name += " (copy)";
    try {
        WorkholdingLibrary::save(copy);
    } catch (const Error& e) {
        QMessageBox::warning(this, tr("Workholding library"), QString::fromUtf8(e.what()));
        return;
    }
    reloadList(copy.workholding.id);
}

void WorkholdingLibraryDialog::deleteCurrent() {
    Item* item = currentItem();
    if (!item) {
        return;
    }
    if (QMessageBox::question(this, tr("Delete workholding"),
                              tr("Delete '%1' from the library? Projects keep their own copies.")
                                  .arg(qs(item->package.workholding.name))) != QMessageBox::Yes) {
        return;
    }
    if (!item->file.empty()) {
        WorkholdingLibrary::remove(item->package.workholding.id);
    }
    dirty_ = false;
    reloadList();
}

void WorkholdingLibraryDialog::importTemplate() {
    if (dirty_ && !confirmDiscard()) {
        return;
    }
    const QString path = QFileDialog::getOpenFileName(this, tr("Import workholding"), QString(),
                                                      tr("Workholding templates (*.ocamhold)"));
    if (path.isEmpty()) {
        return;
    }
    try {
        document::WorkholdingPackage pkg =
            document::loadWorkholdingFile(std::filesystem::path(path.toStdU16String()));
        if (std::any_of(items_.begin(), items_.end(), [&](const Item& i) {
                return i.package.workholding.id == pkg.workholding.id;
            })) {
            pkg.workholding.id = Uuid::generate(); // keep the library's own one
        }
        WorkholdingLibrary::save(pkg);
        reloadList(pkg.workholding.id);
    } catch (const Error& e) {
        QMessageBox::warning(this, tr("Import workholding"), QString::fromUtf8(e.what()));
    }
}

void WorkholdingLibraryDialog::exportCurrent() {
    if (!currentItem()) {
        return;
    }
    if (const QStringList unread = unreadSlotPositions(); !unread.isEmpty()) {
        QMessageBox::warning(this, tr("Export workholding"), unread.join(QLatin1Char('\n')));
        return;
    }
    const document::WorkholdingPackage pkg = editedPackage();
    const QString path = QFileDialog::getSaveFileName(
        this, tr("Export workholding"), qs(pkg.workholding.name) + QStringLiteral(".ocamhold"),
        tr("Workholding templates (*.ocamhold)"));
    if (path.isEmpty()) {
        return;
    }
    try {
        document::saveWorkholdingFile(std::filesystem::path(path.toStdU16String()), pkg);
    } catch (const Error& e) {
        QMessageBox::warning(this, tr("Export workholding"), QString::fromUtf8(e.what()));
    }
}

// -- Parts ------------------------------------------------------------------------------------

const cad::Model* WorkholdingLibraryDialog::modelOf(const std::string& sha256) {
    if (const auto it = models_.find(sha256); it != models_.end()) {
        return &it->second;
    }
    const auto file = files_.find(sha256);
    if (file == files_.end()) {
        return nullptr;
    }
    try {
        CancelToken cancel;
        NullProgress progress;
        return &models_
                    .emplace(sha256,
                             cad::Model::importStepData(file->second, "part", cancel, progress))
                    .first->second;
    } catch (const Error&) {
        return nullptr;
    }
}

void WorkholdingLibraryDialog::addPartRow(const WorkholdingPart& part) {
    PartTable::Row row;
    row.name = part.name;
    row.carrier = part.member;
    row.colour = part.colour;
    row.collides = part.collides;
    row.shown = part.shown;
    const cad::Model* model = modelOf(part.sha256);
    row.note = model ? QString::number(model->info().faces) : tr("missing");
    parts_->addRow(row);
    partData_.push_back(part);
    viewShown_.push_back(-1);
}

std::vector<WorkholdingPart> WorkholdingLibraryDialog::editedParts() const {
    std::vector<WorkholdingPart> out;
    for (int r = 0; r < parts_->rowCount() && r < static_cast<int>(partData_.size()); ++r) {
        WorkholdingPart p = partData_[static_cast<std::size_t>(r)];
        const PartTable::Row row = parts_->row(r);
        p.name = row.name;
        p.member = row.carrier;
        p.colour = row.colour;
        p.collides = row.collides;
        p.shown = row.shown;
        out.push_back(std::move(p));
    }
    return out;
}

void WorkholdingLibraryDialog::addParts(std::vector<document::SolidPart> parts) {
    if (!currentItem()) {
        return;
    }
    QApplication::setOverrideCursor(Qt::WaitCursor);
    for (auto& solid : parts) {
        try {
            std::string bytes = solid.model.exportStepData();
            WorkholdingPart part;
            part.name = solid.name;
            part.sha256 = sha256Hex(bytes);
            // The file's colour, else one of a few that tell neighbouring parts apart.
            static constexpr std::uint32_t kPalette[] = {0x6B809E, 0xA08C6E, 0x6E9E7C,
                                                         0x9E6E8E, 0x8E9E6E, 0x6E9A9E};
            part.colour = solid.colour ? *solid.colour : kPalette[partData_.size() % 6];
            files_.emplace(part.sha256, std::move(bytes));
            addPartRow(part);
        } catch (const Error& e) {
            QApplication::restoreOverrideCursor();
            QMessageBox::warning(this, tr("Workholding parts"), QString::fromUtf8(e.what()));
            QApplication::setOverrideCursor(Qt::WaitCursor);
        }
    }
    QApplication::restoreOverrideCursor();
    markDirty();
    previewFitted_ = false;
    updatePreview();
}

void WorkholdingLibraryDialog::importParts() {
    if (!currentItem()) {
        return;
    }
    QSettings settings;
    const QString folder = settings.value(QStringLiteral("workholdingPartsFolder")).toString();
    const QStringList files = QFileDialog::getOpenFileNames(
        this, tr("Import workholding parts"), folder, tr("STEP files (*.step *.stp *.STEP *.STP)"));
    if (files.isEmpty()) {
        return;
    }
    settings.setValue(QStringLiteral("workholdingPartsFolder"),
                      QFileInfo(files.front()).absolutePath());
    addParts(MachinePartsImportDialog::runSolids(files, this));
}

void WorkholdingLibraryDialog::mergeSelectedParts() {
    const std::vector<int> rows = parts_->selectedRows();
    if (rows.size() < 2) {
        QMessageBox::information(this, tr("Merge parts"),
                                 tr("Select two or more parts that move together."));
        return;
    }
    const std::vector<WorkholdingPart> parts = editedParts();
    for (const auto& d : datums_) {
        for (const int r : rows) {
            if (d.part && *d.part == parts[static_cast<std::size_t>(r)].id) {
                QMessageBox::information(
                    this, tr("Merge parts"),
                    tr("The datum '%1' is picked on '%2': remove it first.")
                        .arg(qs(d.name), qs(parts[static_cast<std::size_t>(r)].name)));
                return;
            }
        }
    }
    bool ok = false;
    const QString name = QInputDialog::getText(
        this, tr("Merge parts"), tr("Name of the merged part:"), QLineEdit::Normal,
        qs(parts[static_cast<std::size_t>(rows.front())].name), &ok);
    if (!ok || name.trimmed().isEmpty()) {
        return;
    }
    std::vector<cad::Model> models;
    for (const int r : rows) {
        if (const cad::Model* m = modelOf(parts[static_cast<std::size_t>(r)].sha256)) {
            models.push_back(*m);
        }
    }
    WorkholdingPart merged = parts[static_cast<std::size_t>(rows.front())];
    merged.id = Uuid::generate();
    merged.name = ss(name);
    try {
        std::string bytes = cad::compound(models).exportStepData();
        merged.sha256 = sha256Hex(bytes);
        files_.emplace(merged.sha256, std::move(bytes));
    } catch (const Error& e) {
        QMessageBox::warning(this, tr("Merge parts"), QString::fromUtf8(e.what()));
        return;
    }
    parts_->removeRows(rows);
    for (auto it = rows.rbegin(); it != rows.rend(); ++it) {
        partData_.erase(partData_.begin() + *it);
        viewShown_.erase(viewShown_.begin() + *it);
    }
    addPartRow(merged);
    markDirty();
    updatePreview();
}

void WorkholdingLibraryDialog::removeSelectedParts() {
    const std::vector<int> rows = parts_->selectedRows();
    if (rows.empty()) {
        return;
    }
    const std::vector<WorkholdingPart> parts = editedParts();
    std::set<Uuid> gone;
    for (const int r : rows) {
        gone.insert(parts[static_cast<std::size_t>(r)].id);
    }
    // Datums picked on them go too.
    std::erase_if(datums_,
                  [&](const WorkholdingDatum& d) { return d.part && gone.contains(*d.part); });
    parts_->removeRows(rows);
    for (auto it = rows.rbegin(); it != rows.rend(); ++it) {
        partData_.erase(partData_.begin() + *it);
        viewShown_.erase(viewShown_.begin() + *it);
    }
    refreshDatumTable();
    refreshDatumChoices();
    markDirty();
    updatePreview();
}

// -- Members ----------------------------------------------------------------------------------

void WorkholdingLibraryDialog::addMemberRow(const WorkholdingMember& m) {
    const QSignalBlocker block(members_);
    const int r = members_->rowCount();
    members_->insertRow(r);
    members_->setItem(r, kMemberName, new QTableWidgetItem(qs(m.name)));
    for (int k = 0; k < 3; ++k) {
        members_->setItem(r, kDirX + k, numberItem(m.direction[k]));
    }
    members_->setItem(r, kMin, lengthItem(m.minTravel, unit_));
    members_->setItem(r, kMax, lengthItem(m.maxTravel, unit_));
    auto* linked = new QComboBox;
    linked->addItem(tr("(moves on its own)"), QString());
    for (const auto& name : memberNames_) {
        if (name != m.name) {
            linked->addItem(qs(name), qs(name));
        }
    }
    if (!m.linkedTo.empty() && linked->findData(qs(m.linkedTo)) < 0) {
        linked->addItem(qs(m.linkedTo), qs(m.linkedTo));
    }
    linked->setCurrentIndex(std::max(0, linked->findData(qs(m.linkedTo))));
    connect(linked, &QComboBox::currentIndexChanged, this,
            &WorkholdingLibraryDialog::membersEdited);
    members_->setCellWidget(r, kLinked, linked);
    members_->setItem(r, kRatio, numberItem(m.ratio));
}

std::vector<WorkholdingMember> WorkholdingLibraryDialog::editedMembers() const {
    std::vector<WorkholdingMember> out;
    for (int r = 0; r < members_->rowCount(); ++r) {
        WorkholdingMember m;
        if (const QTableWidgetItem* name = members_->item(r, kMemberName)) {
            m.name = ss(name->text());
        }
        m.direction = Vec3(cellNumber(members_, r, kDirX), cellNumber(members_, r, kDirY),
                           cellNumber(members_, r, kDirZ));
        if (m.direction.norm() > 1e-12) {
            m.direction.normalize();
        }
        m.minTravel = cellLength(members_, r, kMin, unit_);
        m.maxTravel = cellLength(members_, r, kMax, unit_);
        m.linkedTo = comboText(members_, r, kLinked);
        m.ratio = cellNumber(members_, r, kRatio);
        out.push_back(std::move(m));
    }
    return out;
}

void WorkholdingLibraryDialog::membersEdited() {
    if (loading_) {
        return;
    }
    // Renamed members: what refers to them follows.
    std::vector<std::string> now;
    for (int r = 0; r < members_->rowCount(); ++r) {
        now.push_back(members_->item(r, kMemberName) ? ss(members_->item(r, kMemberName)->text())
                                                     : std::string());
    }
    std::map<std::string, std::string> renamed;
    if (now.size() == memberNames_.size()) {
        for (std::size_t i = 0; i < now.size(); ++i) {
            if (now[i] != memberNames_[i] && !memberNames_[i].empty()) {
                renamed[memberNames_[i]] = now[i];
            }
        }
    }
    memberNames_ = now;
    std::vector<std::pair<QString, QString>> carriers;
    for (const auto& n : now) {
        carriers.emplace_back(qs(n), qs(n));
    }
    std::vector<WorkholdingPart> parts = editedParts();
    for (auto& d : datums_) {
        if (const auto it = renamed.find(d.member); it != renamed.end()) {
            d.member = it->second;
        }
    }
    parts_->setCarriers(carriers);
    for (int r = 0; r < parts_->rowCount() && r < static_cast<int>(parts.size()); ++r) {
        if (const auto it = renamed.find(parts[static_cast<std::size_t>(r)].member);
            it != renamed.end()) {
            if (auto* combo = qobject_cast<QComboBox*>(parts_->cellWidget(r, 1))) {
                const QSignalBlocker block(combo);
                combo->setCurrentIndex(std::max(0, combo->findData(qs(it->second))));
            }
        }
    }
    // The link choices.
    for (int r = 0; r < members_->rowCount(); ++r) {
        auto* linked = qobject_cast<QComboBox*>(members_->cellWidget(r, kLinked));
        if (!linked) {
            continue;
        }
        std::string current = linked->currentData().toString().toStdString();
        if (const auto it = renamed.find(current); it != renamed.end()) {
            current = it->second;
        }
        const QSignalBlocker block(linked);
        linked->clear();
        linked->addItem(tr("(moves on its own)"), QString());
        for (const auto& n : now) {
            if (n != now[static_cast<std::size_t>(r)]) {
                linked->addItem(qs(n), qs(n));
            }
        }
        linked->setCurrentIndex(std::max(0, linked->findData(qs(current))));
    }
    refreshDatumTable();
    datumSelected();
    rebuildJog();
    markDirty();
    updatePreview();
}

// -- Datums -----------------------------------------------------------------------------------

std::string WorkholdingLibraryDialog::uniqueDatumName(const std::string& base) const {
    auto taken = [&](const std::string& n) {
        return std::any_of(datums_.begin(), datums_.end(),
                           [&](const WorkholdingDatum& d) { return d.name == n; });
    };
    std::string name = base;
    for (int n = 2; taken(name); ++n) {
        name = base + " " + std::to_string(n);
    }
    return name;
}

void WorkholdingLibraryDialog::addDatum(WorkholdingDatum datum) {
    datums_.push_back(std::move(datum));
    refreshDatumTable();
    refreshDatumChoices();
    datumTable_->selectRow(static_cast<int>(datums_.size()) - 1);
    markDirty();
    updatePreview();
}

void WorkholdingLibraryDialog::refreshDatumTable() {
    const document::WorkholdingTemplate w = editedPackage().workholding;
    const int selected = datumTable_->currentRow();
    const QSignalBlocker block(datumTable_);
    datumTable_->setRowCount(0);
    for (const WorkholdingDatum& d : datums_) {
        const int r = datumTable_->rowCount();
        datumTable_->insertRow(r);
        QString kind;
        QString on;
        switch (d.kind) {
        case DatumKind::Picked: {
            const WorkholdingPart* p = d.part ? w.findPart(*d.part) : nullptr;
            const char* what = d.type == cad::SubShapeType::Edge     ? "edge"
                               : d.type == cad::SubShapeType::Vertex ? "vertex"
                                                                     : "face";
            kind =
                tr("picked %1 (%2)").arg(QLatin1String(what), qs(std::string(toString(d.shape))));
            on = p ? qs(p->name) + (p->member.empty() ? QString()
                                                      : QStringLiteral(" (%1)").arg(qs(p->member)))
                   : tr("missing part");
            break;
        }
        case DatumKind::Typed:
            kind = tr("typed");
            on = d.member.empty() ? tr("base") : qs(d.member);
            break;
        case DatumKind::Offset:
            kind = tr("offset");
            on =
                tr("%1 + %2").arg(qs(d.from), tableLength(d.distance, unit_) + lengthSuffix(unit_));
            break;
        case DatumKind::Midpoint:
            kind = tr("midpoint");
            on = tr("%1 / %2").arg(qs(d.from), qs(d.to));
            break;
        }
        QString point;
        QString direction;
        try {
            const auto v = document::datumAt(w, d.name, {});
            point = vecText(v.point / mmPer(unit_), unit_ == LengthUnit::Inch ? 10000.0 : 1000.0);
            direction = v.direction.isZero() ? tr("none") : vecText(v.direction);
        } catch (const Error& e) {
            point = inUnit(QString::fromUtf8(e.what()), unit_);
        }
        const QString cells[] = {qs(d.name), kind, on, point, direction};
        for (int c = 0; c < 5; ++c) {
            datumTable_->setItem(r, c, new QTableWidgetItem(cells[c]));
        }
    }
    if (selected >= 0 && selected < datumTable_->rowCount()) {
        datumTable_->selectRow(selected);
    }
}

void WorkholdingLibraryDialog::refreshDatumChoices() {
    auto refill = [&](QComboBox* combo, const QString& empty) {
        if (!combo) {
            return;
        }
        const QSignalBlocker block(combo);
        const QString current = combo->currentData().toString();
        combo->clear();
        combo->addItem(empty, QString());
        for (const auto& d : datums_) {
            combo->addItem(qs(d.name), qs(d.name));
        }
        combo->setCurrentIndex(std::max(0, combo->findData(current)));
    };
    refill(mount_, tr("(the template origin)"));
    refill(jawSeat_, tr("(choose)"));
    refill(jawFront_, tr("(choose)"));
    for (int r = 0; jawSteps_ && r < jawSteps_->rowCount(); ++r) {
        for (const int c : {1, 2}) {
            refill(qobject_cast<QComboBox*>(jawSteps_->cellWidget(r, c)), tr("(choose)"));
        }
    }
    refill(datumFrom_, tr("(choose)"));
    refill(datumTo_, tr("(choose)"));
    for (int r = 0; r < holdings_->rowCount(); ++r) {
        for (const int c : {kFaceA, kFaceB, kSeat, kXDatum, kAxis, kCentre, kBed}) {
            refill(qobject_cast<QComboBox*>(holdings_->cellWidget(r, c)),
                   c == kXDatum                ? tr("(template X)")
                   : c == kCentre || c == kBed ? tr("(none)")
                                               : tr("(choose)"));
        }
    }
}

void WorkholdingLibraryDialog::datumSelected() {
    const int r = datumTable_->currentRow();
    const bool any = r >= 0 && r < static_cast<int>(datums_.size());
    datumForm_->setEnabled(any);
    if (!any) {
        return;
    }
    const WorkholdingDatum& d = datums_[static_cast<std::size_t>(r)];
    const bool wasLoading = loading_;
    loading_ = true;
    datumName_->setText(qs(d.name));
    {
        const QSignalBlocker block(datumMember_);
        datumMember_->clear();
        datumMember_->addItem(tr("Base"), QString());
        for (const auto& n : memberNames_) {
            datumMember_->addItem(qs(n), qs(n));
        }
        datumMember_->setCurrentIndex(std::max(0, datumMember_->findData(qs(d.member))));
    }
    for (int k = 0; k < 3; ++k) {
        const QSignalBlocker b1(datumPoint_[k]);
        const QSignalBlocker b2(datumDirection_[k]);
        setMm(datumPoint_[k], d.point[k]);
        datumDirection_[k]->setValue(d.direction[k]);
    }
    {
        const QSignalBlocker b1(datumFrom_);
        const QSignalBlocker b2(datumTo_);
        const QSignalBlocker b3(datumAlong_);
        const QSignalBlocker b4(datumDistance_);
        datumFrom_->setCurrentIndex(std::max(0, datumFrom_->findData(qs(d.from))));
        datumTo_->setCurrentIndex(std::max(0, datumTo_->findData(qs(d.to))));
        datumAlong_->setCurrentIndex(std::max(0, datumAlong_->findData(static_cast<int>(d.along))));
        setMm(datumDistance_, d.distance);
    }
    const bool typed = d.kind == DatumKind::Typed;
    const bool offset = d.kind == DatumKind::Offset;
    const bool midpoint = d.kind == DatumKind::Midpoint;
    // Rows: name, moves with, point, direction, from, to, along, distance.
    const bool rows[] = {true, typed, typed, typed, offset || midpoint, midpoint, offset, offset};
    for (int i = 0; i < 8; ++i) {
        datumLayout_->setRowVisible(i, rows[i]);
    }
    loading_ = wasLoading;
    updatePreview();
}

void WorkholdingLibraryDialog::renameDatum(const std::string& from, const std::string& to) {
    for (auto& d : datums_) {
        if (d.from == from) {
            d.from = to;
        }
        if (d.to == from) {
            d.to = to;
        }
    }
    for (int r = 0; r < holdings_->rowCount(); ++r) {
        for (const int c : {kFaceA, kFaceB, kSeat, kXDatum, kAxis, kCentre, kBed}) {
            if (auto* combo = qobject_cast<QComboBox*>(holdings_->cellWidget(r, c));
                combo && combo->currentData().toString() == qs(from)) {
                const QSignalBlocker block(combo);
                combo->setItemData(combo->currentIndex(), qs(to));
                combo->setItemText(combo->currentIndex(), qs(to));
            }
        }
    }
    if (mount_->currentData().toString() == qs(from)) {
        const QSignalBlocker block(mount_);
        mount_->setItemData(mount_->currentIndex(), qs(to));
    }
}

void WorkholdingLibraryDialog::datumFormEdited() {
    if (loading_) {
        return;
    }
    const int r = datumTable_->currentRow();
    if (r < 0 || r >= static_cast<int>(datums_.size())) {
        return;
    }
    WorkholdingDatum& d = datums_[static_cast<std::size_t>(r)];
    const std::string name = ss(datumName_->text());
    if (!name.empty() && name != d.name) {
        if (std::any_of(datums_.begin(), datums_.end(),
                        [&](const WorkholdingDatum& x) { return x.name == name; })) {
            QMessageBox::information(this, tr("Datum"),
                                     tr("Another datum is called '%1'.").arg(qs(name)));
        } else {
            const std::string old = d.name;
            d.name = name;
            renameDatum(old, name);
        }
    }
    if (d.kind == DatumKind::Typed) {
        d.member = datumMember_->currentData().toString().toStdString();
        for (int k = 0; k < 3; ++k) {
            d.point[k] = mmOf(datumPoint_[k]);
            d.direction[k] = datumDirection_[k]->value();
        }
    }
    if (d.kind == DatumKind::Offset || d.kind == DatumKind::Midpoint) {
        d.from = datumFrom_->currentData().toString().toStdString();
    }
    if (d.kind == DatumKind::Midpoint) {
        d.to = datumTo_->currentData().toString().toStdString();
    }
    if (d.kind == DatumKind::Offset) {
        d.along = static_cast<DatumAxis>(datumAlong_->currentData().toInt());
        d.distance = mmOf(datumDistance_);
    }
    refreshDatumTable();
    refreshDatumChoices();
    markDirty();
    updatePreview();
}

// -- Holdings ---------------------------------------------------------------------------------

void WorkholdingLibraryDialog::addHoldingRow(const StockHolding& h) {
    const QSignalBlocker block(holdings_);
    const int r = holdings_->rowCount();
    holdings_->insertRow(r);
    holdings_->setItem(r, kHoldingName, new QTableWidgetItem(qs(h.name)));
    auto* kind = new QComboBox;
    kind->addItem(tr("Jaws"), static_cast<int>(HoldingKind::Jaws));
    kind->addItem(tr("Dovetail"), static_cast<int>(HoldingKind::Dovetail));
    kind->addItem(tr("Seat"), static_cast<int>(HoldingKind::Seat));
    kind->addItem(tr("Chuck"), static_cast<int>(HoldingKind::Chuck));
    kind->setCurrentIndex(std::max(0, kind->findData(static_cast<int>(h.kind))));
    connect(kind, &QComboBox::currentIndexChanged, this, &WorkholdingLibraryDialog::markDirty);
    holdings_->setCellWidget(r, kHoldingKind, kind);
    for (const auto& [column, value] :
         {std::pair{kFaceA, h.faceA}, std::pair{kFaceB, h.faceB}, std::pair{kSeat, h.seat},
          std::pair{kXDatum, h.xDatum}, std::pair{kAxis, h.axis}, std::pair{kCentre, h.centre},
          std::pair{kBed, h.bed}}) {
        auto* combo = new QComboBox;
        combo->addItem(column == kXDatum                     ? tr("(template X)")
                       : column == kCentre || column == kBed ? tr("(none)")
                                                             : tr("(choose)"),
                       QString());
        for (const auto& d : datums_) {
            combo->addItem(qs(d.name), qs(d.name));
        }
        combo->setCurrentIndex(std::max(0, combo->findData(qs(value))));
        if (column == kSeat || column == kCentre) {
            // The up arrow starts at the seat and is coloured by whether up agrees with it; a
            // trial stock in a dovetail sits by its centre.
            connect(combo, &QComboBox::currentIndexChanged, this, [this] {
                markDirty();
                if (!loading_) {
                    updatePreview();
                }
            });
        } else {
            connect(combo, &QComboBox::currentIndexChanged, this,
                    &WorkholdingLibraryDialog::markDirty);
        }
        holdings_->setCellWidget(r, column, combo);
    }
    holdings_->setItem(r, kGrip, lengthItem(h.gripDepth, unit_));
    holdings_->setItem(r, kDepth, lengthItem(h.depth, unit_));
    holdings_->setItem(r, kTenon, lengthItem(h.tenonWidth, unit_));
    holdings_->setItem(r, kFloorClearance, lengthItem(h.floorClearance, unit_));
    // Read from the flanks (updateIssues), not typed.
    auto* angles = new QTableWidgetItem;
    angles->setFlags(Qt::ItemIsEnabled);
    holdings_->setItem(r, kFlankAngles, angles);
    holdings_->setItem(r, kSlotWidth, lengthItem(h.slotWidth, unit_));
    QStringList slotsAt;
    for (std::size_t i = 0; i < h.slotOffsets.size(); ++i) {
        const double across = i < h.slotAcross.size() ? h.slotAcross[i] : 0.0;
        slotsAt << slotText(h.slotOffsets[i], across);
    }
    holdings_->setItem(r, kSlotAt, new QTableWidgetItem(slotsAt.join(QStringLiteral(", "))));
    holdings_->setItem(r, kMinDiameter, lengthItem(h.minDiameter, unit_));
    holdings_->setItem(r, kMaxDiameter, lengthItem(h.maxDiameter, unit_));
    auto* anchor = new QComboBox;
    for (int z = 0; z < 3; ++z) {
        for (int y = 0; y < 3; ++y) {
            for (int x = 0; x < 3; ++x) {
                anchor->addItem(anchorLabel(x, y, z), x + 3 * y + 9 * z);
            }
        }
    }
    anchor->setCurrentIndex(
        std::max(0, anchor->findData(h.anchor[0] + 3 * h.anchor[1] + 9 * h.anchor[2])));
    connect(anchor, &QComboBox::currentIndexChanged, this, &WorkholdingLibraryDialog::markDirty);
    holdings_->setCellWidget(r, kAnchor, anchor);
    auto* fixed = new QComboBox;
    fixed->addItem(tr("Self-centring"), static_cast<int>(document::FixedFlank::None));
    fixed->addItem(tr("Flank A"), static_cast<int>(document::FixedFlank::FlankA));
    fixed->addItem(tr("Flank B"), static_cast<int>(document::FixedFlank::FlankB));
    fixed->setCurrentIndex(std::max(0, fixed->findData(static_cast<int>(h.fixedFlank))));
    // A trial stock in the dovetail moves with the flank that locates it.
    connect(fixed, &QComboBox::currentIndexChanged, this, [this] {
        markDirty();
        if (!loading_) {
            updatePreview();
        }
    });
    holdings_->setCellWidget(r, kFixedFlank, fixed);
}

bool WorkholdingLibraryDialog::takesParallelSizes() const {
    using document::FixtureType;
    const std::optional<FixtureType> type = shownType();
    return !type || type == FixtureType::Vise || type == FixtureType::SelfCentringVise ||
           type == FixtureType::Custom;
}

QString WorkholdingLibraryDialog::lengthText(double mm) {
    QString text = tableLength(mm, unit_);
    for (int extra = 1; extra < 8; ++extra) {
        const auto it = exactLengths_.find(text);
        if (it == exactLengths_.end() || it->second == mm) {
            break;
        }
        text = tableLength(mm, unit_, extra); // another length reads the same
    }
    exactLengths_[text] = mm;
    return text;
}

std::optional<double> WorkholdingLibraryDialog::lengthOf(const QString& text) const {
    QString typed = text.trimmed();
    QString number = typed;
    if (number.endsWith(lengthSuffix(unit_))) {
        number.chop(lengthSuffix(unit_).size());
    }
    const auto it = exactLengths_.find(number);
    return it != exactLengths_.end() ? std::optional(it->second) : typedLength(typed, unit_);
}

QString WorkholdingLibraryDialog::slotText(double along, double across) {
    return across == 0.0 ? lengthText(along)
                         : QStringLiteral("%1:%2").arg(lengthText(along), lengthText(across));
}

std::optional<std::pair<double, double>>
WorkholdingLibraryDialog::slotPosition(const QString& entry) const {
    const QStringList pair = entry.split(QLatin1Char(':'));
    const auto along = lengthOf(pair.value(0));
    const auto across = pair.size() < 2 ? std::optional(0.0) : lengthOf(pair.value(1));
    if (!along || !across || pair.size() > 2) {
        return std::nullopt;
    }
    return std::pair{*along, *across};
}

std::optional<double> WorkholdingLibraryDialog::parallelThickness(const QString& entry) const {
    const auto mm = lengthOf(entry);
    return mm && *mm > 0.0 ? mm : std::nullopt;
}

QStringList WorkholdingLibraryDialog::unreadSlotPositions() const {
    QStringList out;
    for (const QString& entry : slotPositionEntries(parallelThicknesses_->text())) {
        if (takesParallelSizes() && !parallelThickness(entry)) {
            out << tr("'%1' is not a parallel's thickness").arg(entry.trimmed());
        }
    }
    for (int r = 0; r < holdings_->rowCount(); ++r) {
        const QTableWidgetItem* slotsAt = holdings_->item(r, kSlotAt);
        const QTableWidgetItem* name = holdings_->item(r, kHoldingName);
        for (const QString& part : slotPositionEntries(slotsAt ? slotsAt->text() : QString())) {
            if (!slotPosition(part)) {
                out << tr("holding '%1': '%2' is not a slot position: a number, or two with a "
                          "colon between them")
                           .arg(name ? name->text() : QString(), part.trimmed());
            }
        }
        // A size that is not a number would be saved as 0: a tenon to the floor, no clearance.
        for (const int c : kHoldingLengths) {
            const QTableWidgetItem* cell = holdings_->item(r, c);
            const QString text = cell ? cell->text().trimmed() : QString();
            if (!text.isEmpty() && !exactOf(cell) && !typedLength(text, unit_)) {
                const QTableWidgetItem* header = holdings_->horizontalHeaderItem(c);
                out << tr("holding '%1': %2 '%3' is not a number")
                           .arg(name ? name->text() : QString(),
                                header ? header->text() : QString(), text);
            }
        }
    }
    return out;
}

std::vector<StockHolding> WorkholdingLibraryDialog::editedHoldings() const {
    std::vector<StockHolding> out;
    for (int r = 0; r < holdings_->rowCount(); ++r) {
        StockHolding h;
        if (const QTableWidgetItem* name = holdings_->item(r, kHoldingName)) {
            h.name = ss(name->text());
        }
        if (const auto* kind =
                qobject_cast<const QComboBox*>(holdings_->cellWidget(r, kHoldingKind))) {
            h.kind = static_cast<HoldingKind>(kind->currentData().toInt());
        }
        h.faceA = comboText(holdings_, r, kFaceA);
        h.faceB = comboText(holdings_, r, kFaceB);
        h.seat = comboText(holdings_, r, kSeat);
        h.xDatum = comboText(holdings_, r, kXDatum);
        h.gripDepth = cellLength(holdings_, r, kGrip, unit_);
        h.depth = cellLength(holdings_, r, kDepth, unit_);
        h.tenonWidth = cellLength(holdings_, r, kTenon, unit_);
        h.floorClearance = cellLength(holdings_, r, kFloorClearance, unit_);
        h.slotWidth = cellLength(holdings_, r, kSlotWidth, unit_);
        if (const QTableWidgetItem* slotsAt = holdings_->item(r, kSlotAt)) {
            for (const QString& part : slotPositionEntries(slotsAt->text())) {
                if (const auto at = slotPosition(part)) {
                    h.slotOffsets.push_back(at->first);
                    h.slotAcross.push_back(at->second);
                }
            }
        }
        h.axis = comboText(holdings_, r, kAxis);
        h.minDiameter = cellLength(holdings_, r, kMinDiameter, unit_);
        h.maxDiameter = cellLength(holdings_, r, kMaxDiameter, unit_);
        if (const auto* anchor =
                qobject_cast<const QComboBox*>(holdings_->cellWidget(r, kAnchor))) {
            const int i = anchor->currentData().toInt();
            h.anchor = {i % 3, (i / 3) % 3, i / 9};
        }
        if (const auto* fixed =
                qobject_cast<const QComboBox*>(holdings_->cellWidget(r, kFixedFlank))) {
            h.fixedFlank = static_cast<document::FixedFlank>(fixed->currentData().toInt());
        }
        h.centre = comboText(holdings_, r, kCentre);
        h.bed = comboText(holdings_, r, kBed);
        out.push_back(std::move(h));
    }
    return out;
}

// -- Preview ----------------------------------------------------------------------------------

void WorkholdingLibraryDialog::startPick(Pick mode) {
    pick_ = mode;
    {
        const QSignalBlocker b1(pickDatum_);
        const QSignalBlocker b2(pickPoint_);
        const QSignalBlocker b3(pickUp_);
        pickDatum_->setChecked(mode == Pick::Datum);
        pickPoint_->setChecked(mode == Pick::PointOnFace);
        pickUp_->setChecked(mode == Pick::Up);
        const QSignalBlocker b4(pickPins_);
        pickPins_->setChecked(mode == Pick::Pins);
        for (const RoleRow& r : roles_) {
            const QSignalBlocker b(r.pick);
            r.pick->setChecked(mode == Pick::Role && r.column == pickRole_);
        }
    }
    QString role;
    for (const RoleRow& r : roles_) {
        if (r.column == pickRole_) {
            role = r.label->text();
        }
    }
    pickNote_->setText(
        mode == Pick::Datum         ? tr("Click a face, edge or vertex of a part.")
        : mode == Pick::PointOnFace ? tr("Click a point on a face of a part.")
        : mode == Pick::Role        ? tr("%1: click it on the model.").arg(role)
        : mode == Pick::Pins        ? tr("Click the round side of each locating pin.")
        : mode == Pick::Up
            ? tr("Click the face that points up (the jaw tops: up is its outward normal), or a "
                 "straight edge or round face along the up direction.")
            : QString());
}

void WorkholdingLibraryDialog::previewPicked() {
    const std::vector<OcctView::PickedShape> shapes = preview_->selectedShapes();
    if (shapes.empty()) {
        return;
    }
    const OcctView::PickedShape s = shapes.front();
    const std::vector<WorkholdingPart> parts = editedParts();
    const auto it = std::find_if(parts.begin(), parts.end(),
                                 [&](const WorkholdingPart& p) { return p.id == s.model; });
    if (it == parts.end()) {
        return;
    }
    const int row = static_cast<int>(it - parts.begin());
    if (pick_ == Pick::None) {
        parts_->selectRow(row);
        return;
    }
    const cad::Model* model = modelOf(it->sha256);
    if (!model) {
        return;
    }
    if (pick_ == Pick::Up) {
        pickNote_->setText(applyUpPick(*it, *model, s.type, s.index, true));
        return;
    }
    if (pick_ == Pick::Role) {
        pickNote_->setText(pickedForRole(*it, *model, s.type, s.index));
        return;
    }
    if (pick_ == Pick::Pins) {
        pickNote_->setText(pickedPin(*it, s.type, s.index));
        return;
    }
    try {
        std::optional<Vec3> onFace;
        if (pick_ == Pick::PointOnFace) {
            if (s.type != cad::SubShapeType::Face || !preview_->lastPickedPoint()) {
                pickNote_->setText(tr("Click a face."));
                return;
            }
            // Back to where the part is modelled.
            const auto travel = document::memberTravels(editedPackage().workholding, jogTravel_);
            Vec3 moved = Vec3::Zero();
            for (const auto& m : editedMembers()) {
                if (m.name == it->member && travel.contains(m.name)) {
                    moved = m.direction * travel.at(m.name);
                }
            }
            onFace = *preview_->lastPickedPoint() - moved;
        }
        WorkholdingDatum d = document::pickedDatum("", *it, *model, s.type, s.index, onFace);
        const char* base = d.shape == DatumShape::Plane  ? "Face"
                           : d.shape == DatumShape::Axis ? "Axis"
                           : d.shape == DatumShape::Line ? "Edge"
                                                         : "Point";
        d.name = uniqueDatumName(it->name + " " + base);
        startPick(Pick::None);
        addDatum(d);
        pickNote_->setText(tr("Datum '%1' added.").arg(qs(d.name)));
    } catch (const Error& e) {
        pickNote_->setText(inUnit(QString::fromUtf8(e.what()), unit_));
    }
}

// -- Up ---------------------------------------------------------------------------------------

void WorkholdingLibraryDialog::showUp(const Vec3& direction) {
    const QSignalBlocker block(up_);
    const int axis = document::modelAxisIndex(direction);
    if (axis >= 0) {
        up_->setCurrentIndex(axis);
        return;
    }
    // Off the model's axes (picked on a tilted face, or as stored): its own entry, kept exactly.
    exactUp_ = direction.normalized();
    const QString text = tr("%1 (exact)").arg(modelDirection(*exactUp_));
    if (up_->count() < 7) {
        up_->addItem(text, 6);
    } else {
        up_->setItemText(6, text);
    }
    up_->setCurrentIndex(6);
}

void WorkholdingLibraryDialog::setUp(const Vec3& direction) {
    if (direction.norm() < 1e-12) {
        return;
    }
    showUp(direction);
    markDirty();
    updatePreview();
}

Vec3 WorkholdingLibraryDialog::shownUp() const {
    const int i = up_->currentIndex();
    if (i == 6 && exactUp_) {
        return *exactUp_;
    }
    return kDirections[std::clamp(i, 0, 5)];
}

QString WorkholdingLibraryDialog::applyUpPick(const WorkholdingPart& part, const cad::Model& model,
                                              cad::SubShapeType type, int index, bool ask) {
    std::optional<Vec3> direction;
    DatumShape shape = DatumShape::Point;
    try {
        // The exact geometry of the face or edge (its STEP B-rep), as datums are picked.
        const WorkholdingDatum d = document::pickedDatum("", part, model, type, index);
        shape = d.shape;
        direction = document::upFromDatum(d);
    } catch (const Error& e) {
        return inUnit(QString::fromUtf8(e.what()), unit_);
    }
    if (!direction) {
        return tr("A vertex has no direction: click a face, or an edge along up.");
    }
    startPick(Pick::None);
    const QString from = shape == DatumShape::Plane  ? tr("the face's outward normal")
                         : shape == DatumShape::Axis ? tr("the round face's axis")
                         : shape == DatumShape::Line ? tr("the edge's direction")
                                                     : tr("the face's normal there");
    const bool line = shape == DatumShape::Axis || shape == DatumShape::Line;
    const QString flip = line ? tr(" Flip it if it points down.") : QString();
    const document::UpSnap snap = document::snapUp(*direction);
    const Vec3 axis = kDirections[snap.axis];
    if (snap.snapped) {
        setUp(axis);
        return snap.degrees < 1e-6 ? tr("Up is %1: %2.%3").arg(modelDirection(axis), from, flip)
                                   : tr("Up is %1: %2, %3 degrees off it, taken as the axis.%4")
                                         .arg(modelDirection(axis), from,
                                              QString::number(snap.degrees, 'f', 1), flip);
    }
    const bool keep =
        ask && QMessageBox::question(
                   this, tr("Model axis pointing up"),
                   tr("%1 points %2, %3 degrees from the nearest model axis (%4).\n\nKeep this "
                      "exact direction as up? No takes %4.")
                       .arg(from, modelDirection(*direction), QString::number(snap.degrees, 'f', 1),
                            modelDirection(axis))) == QMessageBox::Yes;
    if (keep) {
        setUp(*direction);
        return tr("Up is the exact direction %1: %2.%3")
            .arg(modelDirection(*direction), from, flip);
    }
    setUp(axis);
    return tr("Up is %1, the nearest model axis: %2 is %3 degrees off it.%4")
        .arg(modelDirection(axis), from, QString::number(snap.degrees, 'f', 1), flip);
}

void WorkholdingLibraryDialog::refreshUpWarning(const document::WorkholdingTemplate& w) {
    const std::optional<document::UpMismatch> m = document::upMismatch(w);
    seatUp_.reset();
    if (!m) {
        upWarning_->clear();
        upWarningRow_->hide();
        return;
    }
    seatUp_ = m->seatDirection;
    upWarning_->setText(
        tr("Up (%1) is %2 degrees from the direction of '%3' (%4), the seat of holding '%5': a "
           "setup would hold the stock on its side.")
            .arg(modelDirection(w.up), QString::number(m->degrees, 'f', 1), qs(m->seat),
                 modelDirection(m->seatDirection), qs(m->holding)));
    upWarningRow_->show();
}

bool WorkholdingLibraryDialog::useSeatUp() {
    if (!seatUp_) {
        return false;
    }
    setUp(*seatUp_);
    return true;
}

void WorkholdingLibraryDialog::rebuildJog() {
    while (jogForm_->rowCount() > 0) {
        jogForm_->removeRow(0);
    }
    jog_.clear();
    for (const auto& m : editedMembers()) {
        if (!m.linkedTo.empty() || m.name.empty()) {
            continue; // follows another
        }
        auto* slider = new QSlider(Qt::Horizontal);
        slider->setRange(static_cast<int>(std::floor(m.minTravel * 10.0)),
                         static_cast<int>(std::ceil(m.maxTravel * 10.0)));
        slider->setValue(static_cast<int>(
            std::round((jogTravel_.contains(m.name) ? jogTravel_.at(m.name) : 0.0) * 10.0)));
        slider->setToolTip(tr("Moves the member in the preview only"));
        const std::string name = m.name;
        connect(slider, &QSlider::valueChanged, this, [this, name](int v) {
            jogTravel_[name] = v / 10.0;
            updatePreview();
        });
        jogForm_->addRow(tr("%1 travel").arg(qs(m.name)), slider);
        jog_[m.name] = slider;
    }
    // The members' own sliders only with the Advanced section (the Opening slider moves them).
    for (int r = 0; r < jogForm_->rowCount(); ++r) {
        jogForm_->setRowVisible(r, advancedToggle_ && advancedToggle_->isChecked());
    }
}

void WorkholdingLibraryDialog::updatePreview() {
    if (!preview_ || !currentItem()) {
        return;
    }
    const document::WorkholdingTemplate w = editedPackage().workholding;
    auto travel = document::memberTravels(w, jogTravel_);
    // A trial stock in the jaws: the members close on it, as a setup closes them.
    std::vector<std::pair<Vec3, Vec3>> stockEdges;
    if (trial_->isChecked() && !w.holdings.empty()) {
        document::SetupWorkholding placement;
        placement.templateId = w.id;
        // A chuck's stock is round, standing along its axis.
        const bool round = w.holdings.front().kind == HoldingKind::Chuck;
        const Vec3 size(mmOf(trialSize_[0]), mmOf(trialSize_[1]), mmOf(trialSize_[2]));
        const double r = size.x() / 2.0;
        const geom3d::Aabb3 stock =
            round ? geom3d::Aabb3{Vec3(-r, -r, -size.z()), Vec3(r, r, 0)}
                  : geom3d::Aabb3{Vec3(0, 0, -size.z()), Vec3(size.x(), size.y(), 0)};
        try {
            const document::WorkholdingPose pose = document::poseWorkholding(w, placement, stock);
            travel = pose.travel;
            stockEdges = trialStockOutline(stock, round, pose.templateToWcs.inverse());
            if (w.holdings.front().kind != HoldingKind::Seat) {
                openingValue_->setText(openingText(pose.opening, unit_));
            }
            pickNote_->setText(pose.warnings.empty() ? QString()
                                                     : inUnit(qs(pose.warnings.front()), unit_));
        } catch (const Error& e) {
            pickNote_->setText(inUnit(QString::fromUtf8(e.what()), unit_));
        }
    }
    auto moved = [&](const std::string& member) {
        Transform3 t = Transform3::Identity();
        if (const WorkholdingMember* m = member.empty() ? nullptr : w.findMember(member)) {
            const auto it = travel.find(member);
            t.translation() = m->direction.normalized() * (it == travel.end() ? 0.0 : it->second);
        }
        return t;
    };
    std::set<int> selected;
    for (const int r : parts_->selectedRows()) {
        selected.insert(r);
    }
    std::vector<OcctView::ViewModel> models;
    for (std::size_t i = 0; i < w.parts.size(); ++i) {
        const WorkholdingPart& p = w.parts[i];
        const bool shown =
            i < viewShown_.size() && viewShown_[i] >= 0 ? viewShown_[i] == 1 : p.shown;
        const cad::Model* m = modelOf(p.sha256);
        if (!shown || !m) {
            continue;
        }
        OcctView::ViewModel vm;
        vm.id = p.id;
        vm.model = *m;
        vm.placement = moved(p.member);
        vm.colour = selected.contains(static_cast<int>(i)) ? kHighlight : p.colour;
        models.push_back(std::move(vm));
    }
    preview_->setModels(models);
    // The datums: a cross at each point and a line along its direction, moved with the members.
    OcctView::MachineScene scene;
    const int selectedDatum = datumTable_->currentRow();
    for (std::size_t i = 0; i < w.datums.size(); ++i) {
        try {
            const document::DatumValue v = document::datumAt(w, w.datums[i].name, travel);
            const bool hot = static_cast<int>(i) == selectedDatum;
            const Vec3 axes[] = {Vec3::UnitX(), Vec3::UnitY(), Vec3::UnitZ()};
            for (const Vec3& axis : axes) {
                scene.lines.push_back({v.point - 3.0 * axis, v.point + 3.0 * axis, hot, 0xFF5050u});
            }
            if (!v.direction.isZero()) {
                scene.lines.push_back({v.point, v.point + 25.0 * v.direction, hot, 0xFF5050u});
            }
        } catch (const Error&) {
            // shown in the table
        }
    }
    for (const auto& [from, to] : stockEdges) {
        scene.lines.push_back({from, to, true, 0xFFD040u});
    }
    // Up, as an arrow from the jaw tops (or the parts' middle), and the model's own axes at its
    // origin: an up chosen sideways shows as an arrow lying along the jaws.
    geom3d::Aabb3 bounds;
    for (const auto& vm : models) {
        bounds.extend(vm.model.info().bounds);
    }
    if (!bounds.isEmpty() && w.up.norm() > 1e-12) {
        const Vec3 up = w.up.normalized();
        Vec3 from = bounds.center();
        const std::optional<document::UpMismatch> wrong = document::upMismatch(w);
        if (!w.holdings.empty() && !w.holdings.front().seat.empty()) {
            try {
                from = document::datumAt(w, w.holdings.front().seat, travel).point;
            } catch (const Error&) {
                // shown in the issues
            }
        }
        const double length = std::max(30.0, 0.5 * (bounds.max - bounds.min).norm());
        auto arrow = [&](const Vec3& d, std::uint32_t colour, bool hot, const QString& text) {
            const Vec3 tip = from + length * d;
            Vec3 side = d.cross(Vec3::UnitZ());
            if (side.norm() < 0.1) {
                side = d.cross(Vec3::UnitX());
            }
            side = side.normalized() * (0.08 * length);
            const Vec3 back = tip - 0.18 * length * d;
            scene.lines.push_back({from, tip, hot, colour});
            scene.lines.push_back({tip, back + side, hot, colour});
            scene.lines.push_back({tip, back - side, hot, colour});
            scene.labels.push_back({tip, text.toStdString(), colour});
        };
        if (wrong) {
            arrow(wrong->seatDirection, kUpColour, false,
                  tr("%1: %2").arg(qs(wrong->seat), modelDirection(wrong->seatDirection)));
        }
        arrow(up, wrong ? kUpWrongColour : kUpColour, true,
              wrong ? tr("Up: %1 (not the jaw tops)").arg(modelDirection(up))
                    : tr("Up: %1").arg(modelDirection(up)));
        scene.frames.push_back(Transform3::Identity());
    }
    preview_->setMachine(scene);
    if (!previewFitted_ && !models.empty()) {
        preview_->fitAll();
        previewFitted_ = true;
    }
}

void WorkholdingLibraryDialog::buildJawsUi(QVBoxLayout* into) {
    auto* box = new QGroupBox(tr("Jaws"));
    box->setObjectName(QStringLiteral("workholdingJaws"));
    jawsBox_ = box;
    auto* layout = new QVBoxLayout(box);
    box->setToolTip(
        tr("A chuck can take jaw sets on its master jaws (members Jaw 1, Jaw 2, ...): say where a "
           "jaw seats on master jaw 1, and which of its parts are its own top jaws (left out when "
           "a setup puts a set on). A jaw set is one jaw, copied onto each master jaw. Its options "
           "are the ways it goes on, as a vise's holdings are its ways of holding: a jaw that goes "
           "on either way round is two options, each with its own seat, way in towards the axis "
           "and steps. Both name their interface (a label); a setup offers the jaw sets whose "
           "interface the chuck takes."));
    auto* help = new QLabel(tr("Jaw sets a setup can put on this chuck's master jaws, or this "
                               "template as a jaw set. Both name the interface they share."));
    help->setWordWrap(true);
    layout->addWidget(help);
    auto* top = new QFormLayout;
    jawRole_ = new QComboBox;
    jawRole_->setObjectName(QStringLiteral("workholdingJawRole"));
    jawRole_->addItem(tr("Neither"));
    jawRole_->addItem(tr("A chuck that takes jaw sets"));
    jawRole_->addItem(tr("A jaw set"));
    top->addRow(tr("This is"), jawRole_);
    jawInterface_ = new QLineEdit;
    jawInterface_->setObjectName(QStringLiteral("workholdingJawInterface"));
    jawInterface_->setPlaceholderText(tr("A name for how jaws go on"));
    jawInterface_->setToolTip(tr("How jaws go on master jaws, by name: compared without regard to "
                                 "case or spacing"));
    top->addRow(tr("Interface"), jawInterface_);
    layout->addLayout(top);

    // The seat is one field for both roles, moved between a slot in each form (updateJawRows).
    const auto seatSlot = [] {
        auto* slot = new QWidget;
        auto* slotLayout = new QHBoxLayout(slot);
        slotLayout->setContentsMargins(0, 0, 0, 0);
        return slot;
    };
    chuckJawRows_ = new QWidget;
    auto* chuckForm = new QFormLayout(chuckJawRows_);
    chuckForm->setContentsMargins(0, 0, 0, 0);
    chuckSeatSlot_ = seatSlot();
    setSeatSlot_ = seatSlot();
    jawSeat_ = new QComboBox;
    jawSeat_->setObjectName(QStringLiteral("workholdingJawSeat"));
    jawSeat_->setToolTip(tr("Chuck: a datum on master jaw 1 where a jaw's seat goes, its direction "
                            "out of the chuck. Jaw set: the datum of this option that sits there, "
                            "its direction out of the chuck."));
    chuckSeatSlot_->layout()->addWidget(jawSeat_);
    chuckForm->addRow(tr("Jaw seat"), chuckSeatSlot_);
    topJaws_ = new QListWidget;
    topJaws_->setObjectName(QStringLiteral("workholdingTopJaws"));
    topJaws_->setMaximumHeight(110);
    topJaws_->setToolTip(
        tr("Ticked: the chuck's own top jaws, left out when a setup puts a jaw set "
           "on"));
    chuckForm->addRow(tr("Its own top jaws"), topJaws_);
    layout->addWidget(chuckJawRows_);

    jawSetRows_ = new QWidget;
    auto* setForm = new QFormLayout(jawSetRows_);
    setForm->setContentsMargins(0, 0, 0, 0);
    jawKind_ = new QComboBox;
    jawKind_->setObjectName(QStringLiteral("workholdingJawKind"));
    jawKind_->addItem(tr("Hard: steps to grip with"));
    jawKind_->addItem(tr("Soft: a blank, bored to fit"));
    setForm->addRow(tr("Kind"), jawKind_);
    jawFront_ = new QComboBox;
    jawFront_->setObjectName(QStringLiteral("workholdingJawFront"));
    jawFront_->setToolTip(tr("Its face towards the work: soft jaws are bored back from it"));
    setForm->addRow(tr("Front"), jawFront_);
    auto* optionRow = new QWidget;
    auto* optionLayout = new QHBoxLayout(optionRow);
    optionLayout->setContentsMargins(0, 0, 0, 0);
    jawOption_ = new QComboBox;
    jawOption_->setObjectName(QStringLiteral("workholdingJawOption"));
    jawOption_->setToolTip(tr("The ways the jaw goes on a master jaw, such as OD and reversed for "
                              "ID: the fields below are this one's"));
    auto* addOption = new QPushButton(tr("Add option"));
    addOption->setObjectName(QStringLiteral("workholdingJawAddOption"));
    addOption->setToolTip(tr("Another way on, starting as a copy of this one: give it its seat, "
                             "way in and steps"));
    auto* removeOption = new QPushButton(tr("Remove"));
    removeOption->setObjectName(QStringLiteral("workholdingJawRemoveOption"));
    optionLayout->addWidget(jawOption_, 1);
    optionLayout->addWidget(addOption);
    optionLayout->addWidget(removeOption);
    setForm->addRow(tr("Option"), optionRow);
    jawOptionName_ = new QLineEdit;
    jawOptionName_->setObjectName(QStringLiteral("workholdingJawOptionName"));
    jawOptionName_->setPlaceholderText(tr("OD, Reversed (ID), ..."));
    setForm->addRow(tr("Option name"), jawOptionName_);
    setForm->addRow(tr("Jaw seat"), setSeatSlot_);
    auto* inward = new QWidget;
    auto* inwardLayout = new QHBoxLayout(inward);
    inwardLayout->setContentsMargins(0, 0, 0, 0);
    for (auto*& s : jawInward_) {
        s = number(-1.0, 1.0, 4);
        inwardLayout->addWidget(s);
        connect(s, &QDoubleSpinBox::valueChanged, this, &WorkholdingLibraryDialog::markDirty);
    }
    inward->setToolTip(tr("Towards the chuck's axis with the jaw on this way, in the jaw's own "
                          "coordinates"));
    setForm->addRow(tr("In towards the axis"), inward);
    jawSteps_ = new QTableWidget(0, 3);
    jawSteps_->setObjectName(QStringLiteral("workholdingJawSteps"));
    jawSteps_->setHorizontalHeaderLabels({tr("Step"), tr("Grips on"), tr("Work stops on")});
    jawSteps_->horizontalHeader()->setSectionResizeMode(QHeaderView::Stretch);
    jawSteps_->verticalHeader()->hide();
    jawSteps_->setMaximumHeight(140);
    jawSteps_->setToolTip(tr("Each step: the datum on the face that grips (its normal facing the "
                             "axis grips an outside diameter, facing away an inside one) and the "
                             "one the work's end stops against. A soft blank's step is what it "
                             "clamps the boring ring or plug by."));
    connect(jawSteps_, &QTableWidget::itemChanged, this, &WorkholdingLibraryDialog::markDirty);
    setForm->addRow(tr("Steps"), jawSteps_);
    auto* stepButtons = new QWidget;
    auto* stepLayout = new QHBoxLayout(stepButtons);
    stepLayout->setContentsMargins(0, 0, 0, 0);
    auto* addStep = new QPushButton(tr("Add step"));
    addStep->setObjectName(QStringLiteral("workholdingJawAddStep"));
    auto* removeStep = new QPushButton(tr("Remove step"));
    stepLayout->addWidget(addStep);
    stepLayout->addWidget(removeStep);
    stepLayout->addStretch(1);
    setForm->addRow(QString(), stepButtons);
    connect(addStep, &QPushButton::clicked, this, [this] {
        addJawStepRow({ss(tr("Step %1").arg(jawSteps_->rowCount() + 1)), {}, {}});
        markDirty();
    });
    connect(removeStep, &QPushButton::clicked, this, [this] {
        if (jawSteps_->currentRow() >= 0) {
            jawSteps_->removeRow(jawSteps_->currentRow());
            markDirty();
        }
    });
    layout->addWidget(jawSetRows_);
    into->addWidget(box);

    connect(jawRole_, &QComboBox::currentIndexChanged, this, [this] {
        updateJawRows();
        markDirty();
    });
    connect(jawInterface_, &QLineEdit::textEdited, this, &WorkholdingLibraryDialog::markDirty);
    for (QComboBox* c : {jawSeat_, jawFront_, jawKind_}) {
        connect(c, &QComboBox::currentIndexChanged, this, &WorkholdingLibraryDialog::markDirty);
    }
    connect(jawOption_, &QComboBox::currentIndexChanged, this, [this](int index) {
        if (!loading_ && index >= 0) {
            showJawOption(index);
        }
    });
    connect(jawOptionName_, &QLineEdit::textEdited, this, [this](const QString& text) {
        if (jawOptionShown_ >= 0) {
            jawOption_->setItemText(jawOptionShown_, text);
            markDirty();
        }
    });
    connect(addOption, &QPushButton::clicked, this, [this] {
        document::JawOption copy = shownJawOption();
        copy.name = ss(tr("Option %1").arg(jawOptionData_.size() + 1));
        if (jawOptionShown_ >= 0) {
            jawOptionData_[static_cast<std::size_t>(jawOptionShown_)] = shownJawOption();
        }
        jawOptionData_.push_back(copy);
        {
            const QSignalBlocker block(jawOption_);
            jawOption_->addItem(qs(copy.name));
        }
        jawOptionShown_ = -1; // what the fields show is kept above
        jawOption_->setCurrentIndex(jawOption_->count() - 1);
        markDirty();
    });
    connect(removeOption, &QPushButton::clicked, this, [this] {
        if (jawOptionShown_ < 0 || jawOptionData_.size() < 2) {
            return; // a jaw set goes on some way
        }
        const int gone = jawOptionShown_;
        jawOptionData_.erase(jawOptionData_.begin() + gone);
        jawOptionShown_ = -1;
        {
            const QSignalBlocker block(jawOption_);
            jawOption_->removeItem(gone);
        }
        showJawOption(std::min(gone, jawOption_->count() - 1));
        markDirty();
    });
    connect(topJaws_, &QListWidget::itemChanged, this, [this](QListWidgetItem* item) {
        const int r = topJaws_->row(item);
        if (!loading_ && r >= 0 && r < static_cast<int>(partData_.size())) {
            partData_[static_cast<std::size_t>(r)].topJaw = item->checkState() == Qt::Checked;
            markDirty();
        }
    });
    updateJawRows();
}

void WorkholdingLibraryDialog::updateJawRows() {
    const int role = jawRole_->currentIndex();
    jawInterface_->setEnabled(role != 0);
    chuckJawRows_->setVisible(role == 1);
    jawSetRows_->setVisible(role == 2);
    // The seat is one field for both: in the chuck's rows, or the jaw set's. Only the field
    // moves, between the two rows' slots; the rows and their labels stay in their forms.
    QWidget* slot = role == 2 ? setSeatSlot_ : role == 1 ? chuckSeatSlot_ : nullptr;
    if (slot && jawSeat_->parentWidget() != slot) {
        jawSeat_->parentWidget()->layout()->removeWidget(jawSeat_);
        slot->layout()->addWidget(jawSeat_);
    }
}

void WorkholdingLibraryDialog::addJawStepRow(const document::JawStep& step) {
    const QSignalBlocker block(jawSteps_);
    const int r = jawSteps_->rowCount();
    jawSteps_->insertRow(r);
    jawSteps_->setItem(r, 0, new QTableWidgetItem(qs(step.name)));
    for (const auto& [c, value] : {std::pair{1, step.grip}, std::pair{2, step.stop}}) {
        auto* combo = new QComboBox;
        combo->addItem(tr("(choose)"), QString());
        for (const auto& d : datums_) {
            combo->addItem(qs(d.name), qs(d.name));
        }
        combo->setCurrentIndex(std::max(0, combo->findData(qs(value))));
        connect(combo, &QComboBox::currentIndexChanged, this, &WorkholdingLibraryDialog::markDirty);
        jawSteps_->setCellWidget(r, c, combo);
    }
}

void WorkholdingLibraryDialog::refreshTopJaws() {
    const QSignalBlocker block(topJaws_);
    topJaws_->clear();
    for (std::size_t i = 0; i < partData_.size(); ++i) {
        auto* item = new QListWidgetItem(qs(partData_[i].name));
        item->setFlags(Qt::ItemIsEnabled | Qt::ItemIsUserCheckable);
        item->setCheckState(partData_[i].topJaw ? Qt::Checked : Qt::Unchecked);
        topJaws_->addItem(item);
    }
}

void WorkholdingLibraryDialog::loadJaws(const document::WorkholdingTemplate& w) {
    const QSignalBlocker b1(jawRole_);
    jawRole_->setCurrentIndex(w.jawSet ? 2 : w.jawMount ? 1 : 0);
    updateJawRows();
    jawInterface_->setText(w.jawSet     ? qs(w.jawSet->interfaceName)
                           : w.jawMount ? qs(w.jawMount->interfaceName)
                                        : QString());
    if (const auto& m = w.jawMount) {
        jawSeat_->setCurrentIndex(std::max(0, jawSeat_->findData(qs(m->seat))));
    }
    const document::JawSet set = w.jawSet.value_or(document::JawSet{});
    jawKind_->setCurrentIndex(set.kind == document::JawSet::Kind::Soft ? 1 : 0);
    jawFront_->setCurrentIndex(std::max(0, jawFront_->findData(qs(set.front))));
    jawOptionData_ = set.options;
    if (jawOptionData_.empty()) {
        jawOptionData_.push_back({ss(tr("Normal")), {}, Vec3::UnitX(), {}});
    }
    {
        const QSignalBlocker block(jawOption_);
        jawOption_->clear();
        for (const document::JawOption& o : jawOptionData_) {
            jawOption_->addItem(qs(o.name));
        }
        jawOption_->setCurrentIndex(0);
    }
    jawOptionShown_ = -1;
    showJawOption(0);
    refreshTopJaws();
}

document::JawOption WorkholdingLibraryDialog::shownJawOption() const {
    document::JawOption o;
    o.name = ss(jawOptionName_->text().simplified());
    o.seat = ss(jawSeat_->currentData().toString());
    o.inward = Vec3(jawInward_[0]->value(), jawInward_[1]->value(), jawInward_[2]->value());
    for (int r = 0; r < jawSteps_->rowCount(); ++r) {
        const QTableWidgetItem* name = jawSteps_->item(r, 0);
        const auto datum = [&](int c) {
            const auto* combo = qobject_cast<QComboBox*>(jawSteps_->cellWidget(r, c));
            return combo ? ss(combo->currentData().toString()) : std::string();
        };
        o.steps.push_back(
            {name ? ss(name->text().simplified()) : std::string(), datum(1), datum(2)});
    }
    return o;
}

void WorkholdingLibraryDialog::showJawOption(int index) {
    if (jawOptionShown_ >= 0 && jawOptionShown_ < static_cast<int>(jawOptionData_.size())) {
        jawOptionData_[static_cast<std::size_t>(jawOptionShown_)] = shownJawOption();
    }
    if (index < 0 || index >= static_cast<int>(jawOptionData_.size())) {
        return;
    }
    const bool wasLoading = loading_;
    loading_ = true; // filling the fields changes nothing
    const document::JawOption& o = jawOptionData_[static_cast<std::size_t>(index)];
    jawOptionName_->setText(qs(o.name));
    if (jawRole_->currentIndex() == 2) {
        const QSignalBlocker block(jawSeat_);
        jawSeat_->setCurrentIndex(std::max(0, jawSeat_->findData(qs(o.seat))));
    }
    for (int k = 0; k < 3; ++k) {
        const QSignalBlocker block(jawInward_[k]);
        jawInward_[k]->setValue(o.inward[k]);
    }
    {
        const QSignalBlocker block(jawSteps_);
        jawSteps_->setRowCount(0);
    }
    for (const document::JawStep& step : o.steps) {
        addJawStepRow(step);
    }
    {
        const QSignalBlocker block(jawOption_);
        jawOption_->setCurrentIndex(index);
    }
    jawOptionShown_ = index;
    loading_ = wasLoading;
}

void WorkholdingLibraryDialog::editedJaws(document::WorkholdingTemplate& w) const {
    const int role = jawRole_->currentIndex();
    const std::string mountName = ss(jawInterface_->text().simplified());
    w.jawMount.reset();
    w.jawSet.reset();
    if (role == 1) {
        w.jawMount = document::JawMount{mountName, ss(jawSeat_->currentData().toString())};
    } else if (role == 2) {
        document::JawSet set;
        set.interfaceName = mountName;
        set.kind = jawKind_->currentIndex() == 1 ? document::JawSet::Kind::Soft
                                                 : document::JawSet::Kind::Hard;
        set.front = ss(jawFront_->currentData().toString());
        set.options = jawOptionData_;
        if (jawOptionShown_ >= 0 && jawOptionShown_ < static_cast<int>(set.options.size())) {
            set.options[static_cast<std::size_t>(jawOptionShown_)] = shownJawOption();
        }
        w.jawSet = std::move(set);
    }
    if (role != 1) {
        for (document::WorkholdingPart& p : w.parts) {
            p.topJaw = false; // only a chuck taking jaw sets has top jaws to leave out
        }
    }
}

} // namespace ocam::gui
