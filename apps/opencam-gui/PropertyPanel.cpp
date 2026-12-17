// SPDX-FileCopyrightText: OxCAM contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#include "PropertyPanel.hpp"

#include "Appearance.hpp"
#include "ComboLists.hpp"
#include "FoldSection.hpp"
#include "LatheFittingsDialog.hpp"
#include "MachineLibrary.hpp"
#include "ParamEditors.hpp"
#include "PostChoices.hpp"
#include "PostLibrary.hpp"
#include "ToolLibraries.hpp"
#include "ToolTips.hpp"
#include "Translations.hpp"
#include "Units.hpp"
#include "ViewColors.hpp"
#include "WorkholdingLibrary.hpp"

#include <ocam/cad/Features.hpp>
#include <ocam/cad/SubShape.hpp>
#include <ocam/document/Commands.hpp>
#include <ocam/document/FixtureHits.hpp>
#include <ocam/document/Folders.hpp>
#include <ocam/document/Formulas.hpp>
#include <ocam/document/Generate.hpp>
#include <ocam/document/HoleSelection.hpp>
#include <ocam/document/LatheMachine.hpp>
#include <ocam/document/ModelPlacement.hpp>
#include <ocam/document/Patterns.hpp>
#include <ocam/document/PostSetup.hpp>
#include <ocam/document/Probing.hpp>
#include <ocam/document/Wcs.hpp>
#include <ocam/document/Workholding.hpp>
#include <ocam/foundation/Error.hpp>
#include <ocam/strategies/Common.hpp>
#include <ocam/strategies/Probing.hpp>
#include <ocam/strategies/Turning.hpp>

#include <QApplication>
#include <QButtonGroup>
#include <QCheckBox>
#include <QComboBox>
#include <QDialog>
#include <QDialogButtonBox>
#include <QDoubleSpinBox>
#include <QEvent>
#include <QFileDialog>
#include <QFont>
#include <QFontDatabase>
#include <QFormLayout>
#include <QFrame>
#include <QGridLayout>
#include <QGuiApplication>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QHideEvent>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QMessageBox>
#include <QMouseEvent>
#include <QPainter>
#include <QPainterPath>
#include <QPlainTextEdit>
#include <QPointer>
#include <QPushButton>
#include <QRegularExpression>
#include <QScopeGuard>
#include <QScrollBar>
#include <QShowEvent>
#include <QSignalBlocker>
#include <QSpinBox>
#include <QStandardItemModel>
#include <QStyleOptionComboBox>
#include <QStyleOptionToolButton>
#include <QStylePainter>
#include <QTabWidget>
#include <QTableWidget>
#include <QTextDocument>
#include <QTimer>
#include <QToolButton>
#include <QToolTip>
#include <QVBoxLayout>
#include <algorithm>
#include <functional>
#include <limits>
#include <memory>
#include <numbers>
#include <set>
#include <tuple>
#include <utility>
#include <vector>

namespace ocam::gui {
namespace {

/// The panel's spacing, the same on every page and tab: between a label and its field and
/// between the fields and buttons of one row (the style's own layout spacing)...
constexpr int kFieldSpacing = 6;
/// ...and between rows, and above a row of buttons under a list.
constexpr int kRowSpacing = 6;

/// A row of fields or buttons side by side, `kFieldSpacing` apart.
QHBoxLayout* fieldRow(QWidget* parent = nullptr) {
    auto* row = new QHBoxLayout(parent);
    row->setSpacing(kFieldSpacing);
    if (parent) {
        row->setContentsMargins(0, 0, 0, 0);
    }
    return row;
}

/// A form of the panel's pages, sections and tabs, with the panel's spacing.
void spaceForm(QFormLayout* form) {
    form->setHorizontalSpacing(kFieldSpacing);
    form->setVerticalSpacing(kRowSpacing);
}

/// Lays a list's rows out again when its viewport changes width: a list places the widgets
/// of its rows once, so a list that narrowed afterwards cut them off at the right.
class RowsFollowWidth : public QObject {
public:
    explicit RowsFollowWidth(QListWidget* list) : QObject(list), list_(list) {
        list->viewport()->installEventFilter(this);
    }
    bool eventFilter(QObject* watched, QEvent* event) override {
        if (event->type() == QEvent::Resize && watched == list_->viewport()) {
            list_->doItemsLayout();
        }
        return false;
    }

private:
    QListWidget* list_;
};

/// Calls `changed` with true when the mouse comes over one of the widgets or one takes the
/// focus, and with false when it leaves or loses it (a height row and its plane, #195).
class HoverWatch : public QObject {
public:
    HoverWatch(QWidget* owner, std::function<void(bool hover, bool on)> changed)
        : QObject(owner), changed_(std::move(changed)) {}
    void watch(QWidget* w) { w->installEventFilter(this); }
    bool eventFilter(QObject*, QEvent* event) override {
        switch (event->type()) {
        case QEvent::Enter:
            changed_(true, true);
            break;
        case QEvent::Leave:
            changed_(true, false);
            break;
        case QEvent::FocusIn:
            changed_(false, true);
            break;
        case QEvent::FocusOut:
            changed_(false, false);
            break;
        default:
            break;
        }
        return false;
    }

private:
    std::function<void(bool, bool)> changed_;
};

/// The text of a check box too long for one line, beside the box: it wraps (a check box's own
/// text never does, and its whole width widened the page), and a click on it ticks the box as
/// a click on the box's own text does. It follows the box's enabled state.
class CheckBoxText : public QLabel {
public:
    CheckBoxText(QCheckBox* box, const QString& text) : QLabel(text), box_(box) {
        setTextFormat(Qt::PlainText);
        setWordWrap(true);
        // Its first line beside the box, at the top as the box is: centred (a label's default)
        // in a row taller than the text, it sat below the box (#182).
        setAlignment(Qt::AlignLeft | Qt::AlignTop);
        setToolTip(box->toolTip());
        setEnabled(box->isEnabled());
        box->installEventFilter(this);
    }

protected:
    bool eventFilter(QObject* watched, QEvent* event) override {
        if (watched == box_ && event->type() == QEvent::EnabledChange) {
            setEnabled(box_->isEnabled());
        }
        return QLabel::eventFilter(watched, event);
    }
    void mouseReleaseEvent(QMouseEvent* event) override {
        if (event->button() == Qt::LeftButton && box_ && box_->isEnabled() &&
            rect().contains(event->position().toPoint())) {
            box_->setFocus(Qt::MouseFocusReason);
            box_->click();
            return;
        }
        QLabel::mouseReleaseEvent(event);
    }

private:
    QPointer<QCheckBox> box_;
};

/// Whether a combo box shows its current entry cut short (elided): the box is narrower than it.
bool comboElided(const QComboBox* combo) {
    QStyleOptionComboBox option;
    option.initFrom(combo);
    option.editable = combo->isEditable();
    option.currentText = combo->currentText();
    option.currentIcon = combo->itemIcon(combo->currentIndex());
    option.iconSize = combo->iconSize();
    const QRect field = combo->style()->subControlRect(QStyle::CC_ComboBox, &option,
                                                       QStyle::SC_ComboBoxEditField, combo);
    int needed = combo->fontMetrics().horizontalAdvance(combo->currentText());
    if (!option.currentIcon.isNull()) {
        needed += combo->iconSize().width() + 4;
    }
    return needed > field.width();
}

/// The title of a section that folds (PropertyPanel::addSection), as FoldSection draws its own:
/// bold with an arrow, the same open and folded. The button is checked while the section is
/// open, but is not drawn as a checked button.
class SectionHead final : public QToolButton {
public:
    using QToolButton::QToolButton;

protected:
    void paintEvent(QPaintEvent* /*event*/) override {
        QStylePainter painter(this);
        QStyleOptionToolButton option;
        initStyleOption(&option);
        option.state &= ~QStyle::State_On;
        painter.drawComplexControl(QStyle::CC_ToolButton, option);
    }
};

/// One part of a segmented control: buttons side by side with no gap that read as one control,
/// rounded only at its outer ends, the checked part filled as a checked tool button.
class SegmentButton final : public QToolButton {
public:
    enum class Place { First, Middle, Last };
    explicit SegmentButton(Place place) : place_(place) {
        setCheckable(true);
        setAutoRaise(false);
        setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
    }

protected:
    void paintEvent(QPaintEvent* /*event*/) override {
        const ThemeColors& theme = currentTheme();
        QStylePainter painter(this);
        painter.setRenderHint(QPainter::Antialiasing);
        const QRectF box = QRectF(rect()).adjusted(0.5, 0.5, -0.5, -0.5);
        // The rounded box reaches past the inner sides, which the clip cuts square.
        const double reach = kCornerRadius + 1.0;
        const QRectF shape = box.adjusted(place_ == Place::First ? 0.0 : -reach, 0.0,
                                          place_ == Place::Last ? 0.0 : reach, 0.0);
        QPainterPath path;
        path.addRoundedRect(shape, kCornerRadius, kCornerRadius);
        const bool on = isChecked();
        const bool down = isDown();
        const bool hover = underMouse() && isEnabled();
        const QColor fill = !isEnabled() ? theme.window
                            : down       ? theme.buttonPressed
                            : on         ? theme.accentSoft
                            : hover      ? theme.buttonHover
                                         : theme.button;
        painter.setClipRect(rect());
        painter.fillPath(path, fill);
        painter.setPen(theme.border);
        painter.drawPath(path);
        if (place_ != Place::Last) {
            painter.drawLine(QPointF(box.right(), box.top()), QPointF(box.right(), box.bottom()));
        }
        QStyleOptionToolButton option;
        initStyleOption(&option);
        painter.drawControl(QStyle::CE_ToolButtonLabel, option);
    }
    void enterEvent(QEnterEvent* event) override {
        QToolButton::enterEvent(event);
        update();
    }
    void leaveEvent(QEvent* event) override {
        QToolButton::leaveEvent(event);
        update();
    }

private:
    Place place_;
};

/// A heading over a group of rows inside a section or a tab, across the form: in the muted
/// text colour, so it reads as a caption under the section's title and not as another title.
void addHeading(QFormLayout* form, const QString& text) {
    QLabel* heading = mutedCaption(text);
    heading->setObjectName(QStringLiteral("rowsHeading"));
    heading->setTextFormat(Qt::PlainText);
    // Apart from the rows above it, when it has any.
    heading->setContentsMargins(0, form->rowCount() > 0 ? kRowSpacing : 0, 0, 0);
    form->addRow(heading);
}

/// A row of a Pick button (and what the caller puts beside it) with what is picked in words
/// under it, or that nothing is: the button alone does not tell.
void addPickRow(QFormLayout* form, const QString& label, QHBoxLayout* row, const QString& picked,
                const QString& name) {
    row->setSpacing(10);
    auto* field = new QVBoxLayout;
    field->setContentsMargins(0, 0, 0, 0);
    field->setSpacing(2);
    field->addLayout(row);
    QLabel* what = mutedCaption(picked.isEmpty() ? PropertyPanel::tr("Nothing picked") : picked);
    what->setObjectName(name);
    what->setTextFormat(Qt::PlainText);
    what->setWordWrap(true);
    field->addWidget(what);
    form->addRow(label, field);
}

/// What the settings above it come to, read only: figures under a heading in a tinted box, what
/// each one is on the left in the muted colour. Not rows of the form, which are for typing in.
class ResultBox final : public QWidget {
public:
    explicit ResultBox(const QString& title) {
        setObjectName(QStringLiteral("resultBox"));
        grid_ = new QGridLayout(this);
        grid_->setContentsMargins(8, 6, 8, 7);
        grid_->setHorizontalSpacing(kFieldSpacing);
        grid_->setVerticalSpacing(3);
        grid_->setColumnStretch(1, 1);
        QLabel* heading = mutedCaption(title);
        heading->setTextFormat(Qt::PlainText);
        grid_->addWidget(heading, 0, 0, 1, 2);
    }
    /// A figure: `value` keeps its object name and tooltip, and its text can be selected.
    void add(const QString& what, QLabel* value) {
        const int row = grid_->rowCount();
        QLabel* caption = mutedCaption(what);
        caption->setTextFormat(Qt::PlainText);
        caption->setProperty("singleLine", true); // see compactPage
        caption->setToolTip(value->toolTip());
        value->setTextInteractionFlags(Qt::TextSelectableByMouse);
        grid_->addWidget(caption, row, 0, Qt::AlignTop);
        grid_->addWidget(value, row, 1, Qt::AlignTop);
    }

protected:
    void paintEvent(QPaintEvent* /*event*/) override {
        const ThemeColors& theme = currentTheme();
        QPainter painter(this);
        painter.setRenderHint(QPainter::Antialiasing);
        QPainterPath box;
        box.addRoundedRect(QRectF(rect()).adjusted(0.5, 0.5, -0.5, -0.5), kCornerRadius,
                           kCornerRadius);
        painter.fillPath(box, theme.surface);
        painter.setPen(theme.border);
        painter.drawPath(box);
    }

private:
    QGridLayout* grid_ = nullptr;
};

/// Shows a list's current entry in full under the list while the list shows it cut short (a
/// long machine or tool name in a narrow dock), and nothing while it fits.
class FullNameBelow final : public QObject {
public:
    FullNameBelow(QComboBox* combo, QLabel* below) : QObject(combo), combo_(combo), below_(below) {
        combo->installEventFilter(this);
        connect(combo, &QComboBox::currentTextChanged, this, [this] { update(); });
        update();
    }
    bool eventFilter(QObject* watched, QEvent* event) override {
        if (watched == combo_ &&
            (event->type() == QEvent::Resize || event->type() == QEvent::Show)) {
            // Once the row is laid out: showing the name changes the page's height.
            QMetaObject::invokeMethod(this, [this] { update(); }, Qt::QueuedConnection);
        }
        return false;
    }

private:
    void update() {
        const bool cut = comboElided(combo_);
        if (cut) {
            below_->setText(combo_->currentText());
        }
        below_->setVisible(cut);
    }
    QComboBox* combo_;
    QLabel* below_;
};

/// `combo` as a row's field with its current entry in full under it while it is cut short.
QWidget* withFullName(QComboBox* combo) {
    auto* holder = new QWidget;
    holder->setProperty("rowInput", QVariant::fromValue<QWidget*>(combo)); // see compactPage
    auto* layout = new QVBoxLayout(holder);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->setSpacing(2);
    layout->addWidget(combo);
    QLabel* below = mutedCaption(QString());
    below->setObjectName(combo->objectName() + QStringLiteral("FullName"));
    below->setTextFormat(Qt::PlainText);
    below->setWordWrap(true);
    below->hide();
    layout->addWidget(below);
    new FullNameBelow(combo, below);
    return holder;
}

/// Puts a fitting from the library into the project, replacing the project's copy of the same
/// id: in the same step as choosing it, so one choice is one undo step.
void putFitting(document::Project& p, const std::optional<document::LatheFitting>& fitting) {
    if (!fitting) {
        return;
    }
    const auto it =
        std::find_if(p.fittings.begin(), p.fittings.end(),
                     [&](const document::LatheFitting& f) { return f.id == fitting->id; });
    if (it != p.fittings.end()) {
        *it = *fitting;
    } else {
        p.fittings.push_back(*fitting);
    }
}

/// Operations that follow closed loops of edges (contours, chamfers, a machining boundary's
/// contours).
bool takesEdges(const document::Operation& op) {
    const strategies::StrategyInfo* info = strategies::findStrategy(op.type);
    if (!info) {
        return false;
    }
    const strategies::GeometryUse use = strategies::geometryUseOf(*info, op.parameters);
    return use == strategies::GeometryUse::FacesOrEdges || use == strategies::GeometryUse::Edges ||
           use == strategies::GeometryUse::Contours;
}

/// Whether `list` holds the face or edge `r` (whatever its side).
bool holds(const std::vector<document::ShapeRef>& list, const document::ShapeRef& r) {
    return std::any_of(list.begin(), list.end(),
                       [&](const document::ShapeRef& x) { return x.sameShape(r); });
}

/// One click on an item of an operation's geometry: takes it out of `geometry` when any of its
/// faces or edges is there (with the rest of a contour it is numbered in), else adds it. True
/// when it was added.
bool toggleItem(std::vector<document::ShapeRef>& geometry,
                const std::vector<document::ShapeRef>& item) {
    std::vector<int> contours; // the numbered contours of the edges clicked
    bool there = false;
    for (const document::ShapeRef& r : item) {
        for (const document::ShapeRef& g : geometry) {
            if (g.sameShape(r)) {
                there = true;
                if (g.contour > 0) {
                    contours.push_back(g.contour);
                }
            }
        }
    }
    if (there) {
        std::erase_if(geometry, [&](const document::ShapeRef& r) {
            return holds(item, r) || (r.contour > 0 && std::find(contours.begin(), contours.end(),
                                                                 r.contour) != contours.end());
        });
        return false;
    }
    geometry.insert(geometry.end(), item.begin(), item.end());
    return true;
}

/// How near edge ends must be to join into a contour, as generating chains them (mm).
constexpr double kChainTolerance = 1e-3;

/// A number for a new contour in `geometry` (ShapeRef::contour): one past the highest.
int nextContour(const std::vector<document::ShapeRef>& geometry) {
    int highest = 0;
    for (const document::ShapeRef& r : geometry) {
        highest = std::max(highest, r.contour);
    }
    return highest + 1;
}

using document::Project;
using document::Setup;
using document::StockKind;

/// Picking faces on a probing operation fills in the nominal values they give (DL-0090). Faces
/// that are not yet a feature it measures leave the values as they are; the toolpath says why.
void fillProbeNominals(const document::Document& doc, Project& pr, const Uuid& id) {
    const Setup* owner = nullptr;
    const document::Operation* op = std::as_const(pr).findOperation(id, &owner);
    if (!op || !owner || !strategies::isProbingStrategy(op->type) || op->geometry.empty()) {
        return;
    }
    try {
        Json params = document::withProbeNominals(doc, *owner, *op);
        pr.findOperation(id)->parameters = std::move(params);
    } catch (const Error&) {
        // not (yet) a feature the operation measures
    }
}

/// The formula fields of the operation (document::operationFormulaFields) that set an override:
/// those of one value share it (the cutting speed and the spindle speed, say).
std::vector<std::string>
overrideFormulaKeys(std::optional<double> document::PresetOverrides::*field) {
    using O = document::PresetOverrides;
    const std::string prefix = "preset_overrides.";
    if (field == &O::surfaceSpeed) {
        return {prefix + "surface_speed", prefix + "spindle_rpm"};
    }
    if (field == &O::feedPerTooth) {
        return {prefix + "feed_per_tooth", prefix + "feed_per_rev", prefix + "feed_rate"};
    }
    const std::pair<std::optional<double> O::*, const char*> others[] = {
        {&O::plungeFeed, "plunge_feed"},
        {&O::rampFeed, "ramp_feed"},
        {&O::leadFeed, "lead_feed"},
        {&O::pullFeed, "pull_feed"},
        {&O::leadFeedPerRev, "lead_feed_per_rev"},
        {&O::partOffEndFeed, "part_off_end_feed"},
        {&O::axialDepth, "axial_depth"},
        {&O::radialDepth, "radial_depth"}};
    for (const auto& [member, key] : others) {
        if (field == member) {
            return {prefix + key};
        }
    }
    return {};
}

QString qs(const std::string& s) {
    return QString::fromStdString(s);
}

std::string ss(const QString& s) {
    return s.toStdString();
}

// Operation types offered in the editor: every registered strategy.
QList<QPair<QString, QString>> operationTypes() {
    QList<QPair<QString, QString>> types;
    for (const auto& info : strategies::strategies()) {
        types.append({QString::fromStdString(info.id), trStrategy(info.label)});
    }
    return types;
}

} // namespace

PropertyPanel::PropertyPanel(QWidget* parent) : QScrollArea(parent) {
    setWidgetResizable(true);
    // A page wider than the dock (narrower than its fields can go) scrolls, never cut off.
    setHorizontalScrollBarPolicy(Qt::ScrollBarAsNeeded);
    setMinimumWidth(240);
}

QPushButton* PropertyPanel::pickButton(const QString& id, const QString& text) {
    auto* button = new QPushButton(text);
    button->setCheckable(true);
    button->setChecked(pending_ && pending_->id == id);
    return button;
}

void PropertyPanel::withPick(const QString& id, std::optional<cad::SubShapeType> type,
                             const QString& prompt,
                             std::function<void(const document::ShapeRef&)> apply) {
    if (pending_ && pending_->id == id) {
        cancelPick(); // the button again: stop waiting
        return;
    }
    std::vector<document::ShapeRef> refs =
        type ? picked(*type)
             : (pickedShapes_ ? pickedShapes_() : std::vector<document::ShapeRef>{});
    if (!refs.empty()) {
        cancelPick();
        apply(refs.front());
        return;
    }
    // Nothing suitable is selected: the next pick in the view finishes the action. One pick
    // waits at a time: picking an operation's geometry (which would take the pick first) stops.
    stopWcsPick();
    stopAlignPick();
    stopGeometryPick();
    pending_ = PendingPick{id, type, std::move(apply)};
    updatePicking();
    showHeightsOverlay(); // the heights' planes go while a pick waits (#195)
    emit pickPrompt(prompt + tr(" (Esc cancels)"));
    refreshLater(); // shows the button as waiting
}

void PropertyPanel::startWcsPick(const Uuid& setupId, WcsTarget target) {
    if (wcsPick_ && wcsPick_->setup == setupId && wcsPick_->target == target) {
        cancelPick(); // the button again: stop waiting
        return;
    }
    cancelPick();
    wcsPick_ = WcsPick{setupId, target};
    updatePicking();
    emit workholdingPickingRequested(true);
    emit vertexPickingRequested(target == WcsTarget::Origin);
    const bool stockAxis = target == WcsTarget::StockFirstAxis || target == WcsTarget::StockZAxis;
    emit pickPrompt(target == WcsTarget::Origin
                        ? tr("Click a circular edge, a face or a corner of the part or a fixture "
                             "for the WCS origin (Esc cancels)")
                    : stockAxis
                        ? tr("Click a face or edge of the part or a fixture model for the stock's "
                             "axis (Esc cancels)")
                        : tr("Click a face or edge of the part or a fixture for the WCS axis "
                             "(Esc cancels)"));
    refreshLater(); // shows the button as waiting
}

void PropertyPanel::stopWcsPick() {
    if (wcsPick_) {
        wcsPick_.reset();
        updatePicking();
        emit workholdingPickingRequested(false);
        emit vertexPickingRequested(false);
        emit pickPrompt(QString());
        refreshLater();
    }
}

bool PropertyPanel::applyWcsPick(const ViewPick& pick) {
    const WcsPick want = *wcsPick_;
    const Setup* setup = doc_->project().findSetup(want.setup);
    if (!setup) {
        stopWcsPick();
        return true;
    }
    // On the part or a fixture model (a project model), or on a workholding part.
    const document::ModelEntry* entry = doc_->project().findModel(pick.model);
    const cad::Model* model = entry ? doc_->model(pick.model) : nullptr;
    const document::WorkholdingTemplate* holder =
        setup->workholding ? doc_->project().findWorkholding(setup->workholding->templateId)
                           : nullptr;
    const document::WorkholdingPart* part = holder ? holder->findPart(pick.model) : nullptr;
    if (!model && part) {
        model = doc_->modelData(part->sha256);
    }
    if (!model) {
        return false;
    }
    const bool stockAxis =
        want.target == WcsTarget::StockFirstAxis || want.target == WcsTarget::StockZAxis;
    if (stockAxis && part) {
        // The workholding stands along the stock's axes: it cannot give them.
        emit pickPrompt(tr("Pick the stock's axis on the part or a fixture model, not on the "
                           "workholding (Esc cancels)"));
        return true; // still waiting
    }
    const cad::SubShapeGeometry g = cad::subShapeGeometry(*model, pick.type, pick.index);
    using Kind = cad::SubShapeGeometry::Kind;
    const QString what = pick.type == cad::SubShapeType::Vertex ? tr("Corner")
                         : g.kind == Kind::Circle               ? tr("Circle")
                         : pick.type == cad::SubShapeType::Edge ? tr("Edge")
                         : g.kind == Kind::Plane                ? tr("Face")
                                                                : tr("Round face");
    const QString label = part ? tr("%1 of '%2' (workholding)").arg(what, qs(part->name))
                               : tr("%1 of '%2'").arg(what, qs(entry->name));
    try {
        std::optional<document::ShapeRef> ref;
        std::optional<document::WorkholdingDatum> datum;
        if (part) {
            datum = document::pickedDatum("WCS pick", *part, *model, pick.type, pick.index);
        } else {
            ref = document::ShapeRef{pick.model, pick.type, pick.index,
                                     cad::signatureOf(*model, pick.type, pick.index)};
        }
        if (want.target == WcsTarget::Origin) {
            stopWcsPick();
            commit("Pick WCS origin", [&](Project& p) {
                Setup* s = p.findSetup(want.setup);
                if (!s) {
                    return;
                }
                document::WcsOrigin o = s->originFrom.value_or(document::WcsOrigin{});
                o.from = document::OriginFrom::Point;
                o.point = ref;
                o.workholdingPoint = datum;
                o.label = label.toStdString();
                s->originFrom = o;
            });
            return true;
        }
        // An axis: its direction now, project frame (one on the workholding as it is placed).
        const Vec3 direction = ref ? document::axisOfShape(*doc_, *ref)
                                   : document::workholdingPoint(*doc_, *setup, *datum).direction;
        if (direction.norm() < 1e-9) {
            throw Error(ErrorCode::InvalidArgument,
                        "pick a flat or round face, or a straight or circular edge");
        }
        stopWcsPick();
        if (stockAxis) {
            commit("Pick stock axis", [&](Project& p) {
                Setup* s = p.findSetup(want.setup);
                if (!s || !s->stockAxes || !s->stockAxes->from) {
                    return;
                }
                document::WcsOrientation o = *s->stockAxes->from;
                auto& slot = want.target == WcsTarget::StockZAxis ? o.z : o.first;
                const bool flip = slot && slot->flip;
                slot = document::AxisPick{label.toStdString(), ref, direction, flip};
                document::setStockOrientation(*s, o);
            });
            return true;
        }
        commit("Pick WCS axis", [&](Project& p) {
            Setup* s = p.findSetup(want.setup);
            if (!s || !s->orientation) {
                return;
            }
            document::WcsOrientation o = *s->orientation;
            auto& slot = want.target == WcsTarget::ZAxis ? o.z : o.first;
            const bool flip = slot && slot->flip;
            slot = document::AxisPick{label.toStdString(), ref, direction, flip};
            // Only the WCS turns (DL-0103): the workholding stands along the stock's axes.
            document::setOrientation(*s, o);
        });
    } catch (const Error& e) {
        emit pickPrompt(QString::fromUtf8(e.what()));
    }
    return true;
}

void PropertyPanel::cancelPick() {
    stopWcsPick();
    stopAlignPick();
    setOpenChain({}); // Esc drops an open contour being picked
    stopGeometryPick();
    emit vertexPickingRequested(false);
    if (pending_) {
        pending_.reset();
        updatePicking();
        emit pickPrompt(QString());
        refreshLater();
    }
}

bool PropertyPanel::pickTakesStock() const {
    return alignPick_.has_value() ||
           (pending_ && (pending_->id.startsWith(QStringLiteral("height")) ||
                         pending_->id.startsWith(QStringLiteral("limit_"))));
}

void PropertyPanel::updatePicking() {
    const bool takesStock = picking() && pickTakesStock();
    if (picking() != pickingSent_ || takesStock != pickTakesStockSent_) {
        pickingSent_ = picking();
        pickTakesStockSent_ = takesStock;
        emit pickingChanged(pickingSent_);
    }
}

void PropertyPanel::refreshLater() {
    // Not at once: the page being replaced may own the button that is being clicked.
    QTimer::singleShot(0, this, [this] { showSelection(selection_); });
}

void PropertyPanel::viewSelectionChanged(bool individual, bool second) {
    if (alignPick_ && doc_) {
        // A face, edge or vertex of the model being placed, then one of another model.
        for (const ViewPick& pick : viewPicks_ ? viewPicks_() : std::vector<ViewPick>{}) {
            if (applyAlignPick(pick)) {
                return;
            }
        }
        return;
    }
    if (wcsPick_ && doc_) {
        // A face, edge or vertex for the WCS: the first one on the part, a fixture or the
        // workholding finishes it; anything else keeps it waiting.
        for (const ViewPick& pick : viewPicks_ ? viewPicks_() : std::vector<ViewPick>{}) {
            if (applyWcsPick(pick)) {
                return;
            }
        }
        return;
    }
    if (geometryPick_ && doc_) {
        const Uuid id = *geometryPick_;
        const Setup* owner = nullptr;
        const document::Operation* op = doc_->project().findOperation(id, &owner);
        if (!op || !owner) {
            stopGeometryPick();
            return;
        }
        // The list is what the operation holds: each click adds an item to it or takes one out,
        // and leaves nothing selected in the view (which shows the list in its own colour).
        std::vector<document::ShapeRef> clicked =
            pickedShapes_ ? pickedShapes_() : std::vector<document::ShapeRef>{};
        if (!clicked.empty()) {
            emit highlightShapes({});
        }
        std::erase_if(clicked,
                      [&](const document::ShapeRef& r) { return !accepts(*op, *owner, r); });
        const std::vector<PickMode> modes = pickModes(*op);
        const PickMode mode = modes.empty() ? PickMode::Contour : pickMode_;
        if (mode == PickMode::OpenContour) {
            // One click, one edge. A double-click finishes the contour with the edge clicked
            // (its first click took it: the second does not take it off again).
            if (!clicked.empty() && !(second && holds(openChain_, clicked.front()))) {
                openContourClick(*op, *owner, clicked.front());
            }
            if (second) {
                finishOpenContour();
            }
            return;
        }
        if (second) {
            return; // the first click of the double-click took it: the second leaves it
        }
        // Shift takes one edge: an open contour of its own where the operation takes them.
        const bool opens =
            std::find(modes.begin(), modes.end(), PickMode::OpenContour) != modes.end();
        std::vector<document::ShapeRef> geometry = op->geometry;
        std::vector<document::ShapeRef> added;
        for (const document::ShapeRef& r : clicked) {
            std::vector<document::ShapeRef> item;
            if (individual && opens && r.type == cad::SubShapeType::Edge) {
                document::ShapeRef edge = r; // an open contour of its own (DL-0109)
                edge.contour = nextContour(geometry);
                item = {edge};
            } else {
                item = clickedItem(*op, *owner, r, individual);
                // An edge on no closed outline across the tool axis (on no flat face across it):
                // an open contour of its own, rather than an edge that closes nothing.
                if (opens && r.type == cad::SubShapeType::Edge && item.size() == 1 &&
                    !holds(geometry, r)) {
                    const auto chain = document::contourChain(
                        *doc_, document::operationSetup(*owner, *op), item, kChainTolerance);
                    if (chain && !chain->path.isClosed()) {
                        item.front().contour = nextContour(geometry);
                        emit pickPrompt(tr("That edge is on no closed outline across the tool "
                                           "axis: taken as an open contour"));
                    }
                }
            }
            if (toggleItem(geometry, item)) {
                added.insert(added.end(), item.begin(), item.end());
            }
        }
        for (const document::ShapeRef& hole : withSameSizeHoles(*op, *owner, added, op->geometry)) {
            if (!holds(geometry, hole)) {
                geometry.push_back(hole);
            }
        }
        if (geometry != op->geometry) {
            commit("Pick operation geometry", [&](Project& pr) {
                if (document::Operation* o = pr.findOperation(id)) {
                    o->geometry = geometry;
                    fillProbeNominals(*doc_, pr, id);
                }
            });
        }
        return;
    }
    if (!pending_) {
        return;
    }
    std::vector<document::ShapeRef> refs =
        pending_->type ? picked(*pending_->type)
                       : (pickedShapes_ ? pickedShapes_() : std::vector<document::ShapeRef>{});
    if (refs.empty()) {
        return; // nothing, or the wrong kind: keep waiting
    }
    const auto apply = std::move(pending_->apply);
    pending_.reset();
    updatePicking();
    emit pickPrompt(QString());
    apply(refs.front()); // commits, which rebuilds the page
    refreshLater();
}

std::vector<document::ShapeRef> PropertyPanel::picked(cad::SubShapeType type) const {
    std::vector<document::ShapeRef> refs =
        pickedShapes_ ? pickedShapes_() : std::vector<document::ShapeRef>{};
    std::erase_if(refs, [type](const document::ShapeRef& r) { return r.type != type; });
    return refs;
}

bool PropertyPanel::eventFilter(QObject* watched, QEvent* event) {
    auto* combo = qobject_cast<QComboBox*>(watched);
    if (combo && event->type() == QEvent::ToolTip && comboElided(combo)) {
        const QString name = combo->currentText();
        const QString tip = combo->toolTip();
        QString text = name;
        if (!tip.isEmpty()) {
            text = Qt::mightBeRichText(tip)
                       ? QStringLiteral("<p><b>%1</b></p>%2").arg(name.toHtmlEscaped(), tip)
                       : name + QStringLiteral("\n\n") + tip;
        }
        QToolTip::showText(static_cast<QHelpEvent*>(event)->globalPos(), text, combo);
        return true;
    }
    return QScrollArea::eventFilter(watched, event);
}

void PropertyPanel::compactPage() {
    QWidget* page = widget();
    if (!page) {
        return;
    }
    // Combo boxes size to a few characters (eliding long names), buttons and labels to the
    // width they are given, so the page follows the dock's width.
    for (auto* combo : page->findChildren<QComboBox*>()) {
        combo->setSizeAdjustPolicy(QComboBox::AdjustToMinimumContentsLengthWithIcon);
        combo->setMinimumContentsLength(6);
        // Open, the list shows whole names however narrow the box; closed and cut short, its
        // tooltip shows the whole name (eventFilter).
        showEntriesInFull(combo);
        combo->installEventFilter(this);
    }
    // A spin box asks for the width of the longest value its range allows (−100000.0000 mm),
    // more than a row beside a list has in the dock: at the least it is as wide as a short value
    // ("000.00 mm"; a longer one scrolls in its field), and it grows with the dock as before.
    for (auto* spin : page->findChildren<QAbstractSpinBox*>()) {
        QString prefix;
        QString suffix;
        QStringList range;
        if (auto* d = qobject_cast<QDoubleSpinBox*>(spin)) {
            // A UnitSpinBox's unit is in its text, and so in its minimumSizeHint, unlike a
            // suffix: it is in `range` and not added again.
            prefix = d->prefix();
            suffix = d->suffix();
            range << d->textFromValue(d->minimum()) << d->textFromValue(d->maximum());
        } else if (auto* i = qobject_cast<QSpinBox*>(spin)) {
            prefix = i->prefix();
            suffix = i->suffix();
            range << spin->locale().toString(i->minimum()) << spin->locale().toString(i->maximum());
        } else {
            continue;
        }
        const QFontMetrics metrics = spin->fontMetrics();
        int widest = 0;
        for (const QString& value : range) {
            widest = std::max(widest, metrics.horizontalAdvance(prefix + value + suffix));
        }
        const int shortValue =
            metrics.horizontalAdvance(prefix + spin->locale().toString(0.0, 'f', 2) + suffix) +
            metrics.horizontalAdvance(QStringLiteral("00"));
        const int hint = spin->minimumSizeHint().width();
        if (shortValue < widest) {
            spin->setMinimumWidth(hint - widest + shortValue);
        }
    }
    // A check box's text never wraps: a long one widened the page by all of its width. It goes
    // to a label beside the box that wraps (and ticks the box when clicked).
    const int textCap = fontMetrics().averageCharWidth() * 26;
    for (auto* box : page->findChildren<QCheckBox*>()) {
        const QString text = box->text();
        QLayout* layout = box->parentWidget() ? box->parentWidget()->layout() : nullptr;
        if (text.isEmpty() || !layout || box->fontMetrics().horizontalAdvance(text) <= textCap) {
            continue;
        }
        auto* holder = new QWidget;
        QLayoutItem* old = layout->replaceWidget(box, holder);
        if (!old) {
            delete holder;
            continue;
        }
        delete old; // the item, not the box
        auto* line = new QHBoxLayout(holder);
        line->setContentsMargins(0, 0, 0, 0);
        box->setText(QString());
        box->setAccessibleName(text);
        auto* label = new CheckBoxText(box, text);
        // Without its text the box is only as high as its indicator, shorter than a line of
        // text: at the top, it sat above the middle of the text's first line (#182). As high as
        // that line, the style centres the indicator on it.
        box->setFixedHeight(std::max(box->sizeHint().height(), label->fontMetrics().height()));
        line->addWidget(box, 0, Qt::AlignTop);
        line->addWidget(label, 1);
    }
    for (auto* button : page->findChildren<QPushButton*>()) {
        if (button->property("keepWidth").toBool()) {
            continue; // a button beside a field keeps its text's width
        }
        button->setMinimumWidth(0);
        button->setSizePolicy(QSizePolicy::Ignored, button->sizePolicy().verticalPolicy());
    }
    for (auto* label : page->findChildren<QLabel*>()) {
        label->setWordWrap(!label->property("singleLine").toBool());
    }
    // The labels that sit beside their fields in the page's own forms: they get one width, so
    // the fields line up in one column down the page, its sections and its tabs.
    // Not in a form with a row of three or more fields side by side (a height's reference,
    // offset and Pick): it keeps its labels' own width, so that those fit a narrow dock.
    const auto crowded = [](const QFormLayout* form) {
        for (int row = 0; row < form->rowCount(); ++row) {
            if (form->itemAt(row, QFormLayout::SpanningRole)) {
                continue; // across the form, not beside a label
            }
            QLayoutItem* item = form->itemAt(row, QFormLayout::FieldRole);
            if (item && item->widget() && item->widget()->property("narrowRow").toBool()) {
                continue; // short buttons of equal width: they fit beside any label
            }
            QLayout* line = !item            ? nullptr
                            : item->layout() ? item->layout()
                            : item->widget() ? item->widget()->layout()
                                             : nullptr;
            int fields = 0;
            for (int i = 0; line && i < line->count(); ++i) {
                fields += line->itemAt(i)->widget() ? 1 : 0;
            }
            if (fields >= 3) {
                return true;
            }
        }
        return false;
    };
    std::vector<QLabel*> beside;
    for (auto* form : page->findChildren<QFormLayout*>()) {
        form->setFieldGrowthPolicy(QFormLayout::AllNonFixedFieldsGrow);
        const bool aligned = form->property("pageRows").toBool() && !crowded(form);
        // A row's label explains it, titled with its name; its input field shows no tooltip
        // of its own (it would cover what is being typed or chosen).
        for (int row = 0; row < form->rowCount(); ++row) {
            QLayoutItem* labelItem = form->itemAt(row, QFormLayout::LabelRole);
            QLayoutItem* fieldItem = form->itemAt(row, QFormLayout::FieldRole);
            auto* label = labelItem ? qobject_cast<QLabel*>(labelItem->widget()) : nullptr;
            if (!label || label->text().isEmpty()) {
                continue;
            }
            QString tip = label->toolTip();
            QWidget* field = fieldItem ? fieldItem->widget() : nullptr;
            if (field && field->property("rowInput").isValid()) {
                field = field->property("rowInput").value<QWidget*>(); // withFullName
            }
            if (field &&
                (qobject_cast<QAbstractSpinBox*>(field) || qobject_cast<QComboBox*>(field) ||
                 qobject_cast<QLineEdit*>(field) || qobject_cast<QCheckBox*>(field))) {
                if (tip.isEmpty()) {
                    tip = field->toolTip();
                }
                field->setToolTip(QString());
            }
            if (!tip.isEmpty() && !Qt::mightBeRichText(tip)) {
                label->setToolTip(formatToolTip(tip, label->text()));
            }
            // A label too long to sit beside its field gets a line of its own above it,
            // wrapping across the page. In the label column it widened the column for every
            // row (squeezing all the fields), or wrapped into a row too short to show it.
            const int cap = label->fontMetrics().averageCharWidth() * 26;
            if (label->fontMetrics().horizontalAdvance(label->text()) > cap && fieldItem) {
                const QFormLayout::TakeRowResult taken = form->takeRow(row);
                QWidget* labelWidget = taken.labelItem->widget();
                QLayoutItem* item = taken.fieldItem;
                delete taken.labelItem; // the item, not the widget
                form->insertRow(row, labelWidget);
                if (QWidget* widget = item->widget()) {
                    form->insertRow(row + 1, QString(), widget);
                    delete item; // the wrapper only
                } else if (QLayout* layout = item->layout()) {
                    form->insertRow(row + 1, QString(), layout); // a layout is its own item
                } else {
                    delete item;
                }
                ++row; // past the field's own row
            } else if (fieldItem) {
                // A short label beside its field stays on one line: wrapped, it was cut off by
                // its row (as high as the field), and the fields give way instead.
                label->setWordWrap(false);
                if (aligned) {
                    beside.push_back(label);
                }
            }
        }
    }
    // One long label does not push every field of the page aside: the common width is that of
    // the widest label of ordinary length, and a form with a longer one is wider on its own.
    const int ordinary = fontMetrics().averageCharWidth() * 22;
    int common = 0;
    for (const QLabel* label : beside) {
        const int width = label->sizeHint().width();
        if (width <= ordinary) {
            common = std::max(common, width);
        }
    }
    for (QLabel* label : beside) {
        label->setMinimumWidth(std::max(common, label->minimumWidth()));
    }
}

void PropertyPanel::commit(const std::string& label, const std::function<void(Project&)>& change) {
    if (!doc_) {
        return;
    }
    try {
        // As the commands an agent runs (ADR-0010), one undo step.
        document::commands::applyChange(*doc_, label, change);
    } catch (const Error& e) {
        QMessageBox::warning(this, tr("Edit"), QString::fromUtf8(e.what()));
        // The project is as it was: so are the fields (not the refused value left in one).
        refreshLater();
    }
}

std::optional<FieldFormula> PropertyPanel::operationFormula(const document::Operation& op,
                                                            const std::string& key,
                                                            std::vector<std::string> siblings) {
    if (!doc_ || !document::findOperationField(doc_->project(), op, key)) {
        return std::nullopt;
    }
    FieldFormula f;
    f.unit = unit_;
    if (const auto it = op.formulas.find(key); it != op.formulas.end()) {
        f.formula = qs(it->second);
        // Its own problem only: the preset's formulas are the preset editor's.
        for (const tooling::FormulaProblem& problem :
             document::operationFormulaProblems(doc_->project(), op, false)) {
            if (problem.field == key) {
                f.problem = tr("%1 (at character %2)")
                                .arg(qs(problem.message))
                                .arg(static_cast<qulonglong>(problem.position + 1));
                break;
            }
        }
    }
    const Uuid id = op.id;
    // The values when the list is shown: the page may be older than the project.
    f.variables = [this, id]() -> std::vector<tooling::FormulaVariable> {
        if (!doc_) {
            return {};
        }
        const document::Operation* o = doc_->project().findOperation(id);
        return o ? document::operationVariables(doc_->project(), *o)
                 : std::vector<tooling::FormulaVariable>{};
    };
    f.set = [this, id, key, siblings](const std::optional<std::string>& formula) {
        commit(formula ? "Set formula of " + key : "Remove formula of " + key, [&](Project& pr) {
            if (document::Operation* o = pr.findOperation(id)) {
                if (formula) {
                    for (const std::string& other : siblings) {
                        o->formulas.erase(other); // one value, one formula
                    }
                    o->formulas[key] = *formula;
                } else {
                    o->formulas.erase(key);
                }
            }
        });
    };
    // A variable the formula uses that the project does not have (issue #302): made with it.
    f.create = [this, id, key, siblings](const std::string& formula,
                                         const FieldFormula::NewVariables& variables) {
        commit("Set formula of " + key, [&](Project& pr) {
            document::Operation* o = pr.findOperation(id);
            if (!o) {
                return; // gone since the field asked: nothing made for it
            }
            for (const auto& [name, value] : variables) {
                const std::string checked = document::checkProjectVariableName(pr, name);
                if (!document::projectVariableValue(value, pr.displayUnit)) {
                    throw Error(ErrorCode::InvalidArgument, "'" + value + "' is not a number");
                }
                pr.variables.push_back({checked, value});
            }
            for (const std::string& other : siblings) {
                o->formulas.erase(other); // one value, one formula
            }
            o->formulas[key] = formula;
        });
    };
    f.canCreate = [this](const std::string& name) {
        try {
            (void)document::checkProjectVariableName(doc_->project(), name);
            return true;
        } catch (const Error&) {
            return false;
        }
    };
    f.readsAsValue = [this](const std::string& value) {
        return document::projectVariableValue(value, doc_->project().displayUnit).has_value();
    };
    return f;
}

void PropertyPanel::enableOperationFormula(UnitSpinBox* box, const document::Operation& op,
                                           const std::string& key,
                                           std::vector<std::string> siblings) {
    if (std::optional<FieldFormula> f = operationFormula(op, key, std::move(siblings))) {
        box->enableFormulas(std::move(*f));
    }
}

QFormLayout* PropertyPanel::newForm(const QString& title) {
    issuesBox_ = nullptr; // owned by the page being replaced
    auto* page = new QWidget;
    auto* layout = new QVBoxLayout(page);
    // What is selected, the largest text of the page: its sections' titles are bold at the
    // text's size, the headings inside them muted.
    auto* heading = new QLabel(title);
    heading->setObjectName(QStringLiteral("pageTitle"));
    heading->setTextFormat(Qt::PlainText);
    QFont large = heading->font();
    large.setBold(true);
    large.setPointSizeF(large.pointSizeF() * 1.25);
    heading->setFont(large);
    layout->addWidget(heading);
    layout->addSpacing(2);
    auto* form = new QFormLayout;
    form->setProperty("pageRows", true); // see compactPage
    spaceForm(form);
    layout->addLayout(form);
    layout->addStretch();
    pageLayout_ = layout;
    // The previous page's tabs say nothing more as they go (a tab change would end a pick).
    if (tabs_) {
        disconnect(tabs_, nullptr, this, nullptr);
        tabs_ = nullptr;
    }
    setWidget(page); // deletes the previous page
    return form;
}

QString PropertyPanel::jawEntryName(const document::WorkholdingTemplate& set,
                                    const std::string& option) const {
    const document::JawOption* o = set.jawSet ? set.jawSet->findOption(option) : nullptr;
    if (!o || set.jawSet->options.size() < 2) {
        return qs(set.name);
    }
    return tr("%1 (%2)").arg(qs(set.name), qs(o->name));
}

QFormLayout* PropertyPanel::addSection(const QString& key, const QString& title, bool open) {
    const auto it = sectionOpen_.find(key);
    const bool shown = it == sectionOpen_.end() ? open : it->second;
    auto* box = new QWidget;
    box->setObjectName(QStringLiteral("section_") + key);
    auto* layout = new QVBoxLayout(box);
    layout->setContentsMargins(0, 8, 0, 0);
    layout->setSpacing(2);
    // As the Simulation panel's sections (FoldSection): a line, then the title, the same open
    // and folded.
    layout->addWidget(new Rule(box));
    auto* head = new SectionHead;
    head->setObjectName(QStringLiteral("sectionHead_") + key);
    head->setText(title);
    head->setToolTip(title);
    head->setCheckable(true);
    head->setChecked(shown);
    head->setArrowType(shown ? Qt::DownArrow : Qt::RightArrow);
    head->setToolButtonStyle(Qt::ToolButtonTextBesideIcon);
    head->setAutoRaise(true);
    // A long title does not widen the page: the dock can be narrow.
    head->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Fixed);
    head->setMinimumWidth(0);
    QFont bold = head->font();
    bold.setBold(true);
    head->setFont(bold);
    auto* body = new QWidget;
    auto* form = new QFormLayout(body);
    // Its rows line up with the page's own above it (compactPage gives the labels one width).
    form->setContentsMargins(0, 2, 0, 4);
    form->setProperty("pageRows", true);
    spaceForm(form);
    body->setVisible(shown);
    connect(head, &QToolButton::toggled, this, [this, key, head, body](bool on) {
        sectionOpen_[key] = on;
        head->setArrowType(on ? Qt::DownArrow : Qt::RightArrow);
        body->setVisible(on);
    });
    layout->addWidget(head);
    layout->addWidget(body);
    pageLayout_->insertWidget(pageLayout_->count() - 1, box); // above the stretch
    return form;
}

void PropertyPanel::addTabs(const QString& key) {
    // The tabs take the page's height: no stretch below the rows above them.
    if (QLayoutItem* stretch = pageLayout_->takeAt(pageLayout_->count() - 1)) {
        delete stretch;
    }
    auto* tabs = new QTabWidget;
    tabs->setObjectName(key + QStringLiteral("Tabs"));
    tabs->setDocumentMode(true);
    // Names in full, scrolled when the dock is too narrow for them all.
    tabs->setElideMode(Qt::ElideNone);
    tabs->setUsesScrollButtons(true);
    // Closer together than the application's tabs, so that an operation's five fit the dock at
    // its usual width without scrolling.
    tabs->setStyleSheet(QStringLiteral("QTabBar::tab { padding: 6px 6px; margin-right: 0px; }"));
    pageLayout_->addWidget(tabs, 1);
    tabs_ = tabs;
    tabsKey_ = key;
}

QFormLayout* PropertyPanel::addTab(const QString& key, const QString& title, const QString& tip) {
    auto* area = new QScrollArea;
    area->setObjectName(QStringLiteral("tab_") + key);
    area->setWidgetResizable(true);
    area->setFrameShape(QFrame::NoFrame);
    area->setHorizontalScrollBarPolicy(Qt::ScrollBarAsNeeded);
    auto* page = new QWidget;
    auto* layout = new QVBoxLayout(page);
    // The tab's rows start where the rows above the tabs do, and have the dock's width.
    layout->setContentsMargins(0, 10, 0, 6);
    auto* form = new QFormLayout;
    form->setObjectName(QStringLiteral("tabForm"));
    form->setProperty("pageRows", true); // see compactPage
    spaceForm(form);
    // The rows at the top, close together; the rest of the tab stays empty below them.
    form->setFormAlignment(Qt::AlignLeft | Qt::AlignTop);
    layout->addLayout(form);
    layout->addStretch(1);
    area->setWidget(page);
    const int index = tabs_->addTab(area, title);
    tabs_->setTabToolTip(index, tip);
    return form;
}

QFormLayout* PropertyPanel::finishTabs() {
    QTabWidget* tabs = tabs_;
    for (int i = tabs->count() - 1; i >= 0; --i) {
        QWidget* tab = tabs->widget(i);
        const auto* form = tab->findChild<QFormLayout*>(QStringLiteral("tabForm"));
        if (!form || form->rowCount() == 0) {
            tabs->removeTab(i);
            delete tab;
        }
    }
    const auto chosen = tabChosen_.find(tabsKey_);
    if (chosen != tabChosen_.end()) {
        if (auto* tab = tabs->findChild<QWidget*>(QStringLiteral("tab_") + chosen->second)) {
            tabs->setCurrentWidget(tab);
        }
    }
    const QString key = tabsKey_;
    connect(tabs, &QTabWidget::currentChanged, this, [this, key, tabs](int index) {
        QWidget* tab = tabs->widget(index);
        if (tab) {
            tabChosen_[key] = tab->objectName().mid(4); // after "tab_"
        }
        // Leaving the Geometry tab ends picking its geometry, as Done does (#275); coming back
        // does not start it again.
        if (geometryPick_ && !(tab && tab->objectName() == QStringLiteral("tab_geometry"))) {
            stopGeometryPick();
        }
    });
    // Each tab scrolls back to where it was once its rows are laid out (a hidden tab's when it
    // is first shown), unless it is scrolled before then.
    for (int i = 0; i < tabs->count(); ++i) {
        auto* area = qobject_cast<QScrollArea*>(tabs->widget(i));
        const auto saved = area ? tabScroll_.find(area->objectName()) : tabScroll_.end();
        if (saved == tabScroll_.end() || saved->second <= 0) {
            continue;
        }
        QScrollBar* bar = area->verticalScrollBar();
        const int target = saved->second;
        auto restore = std::make_shared<QMetaObject::Connection>();
        auto stop = std::make_shared<QMetaObject::Connection>();
        *restore = connect(bar, &QScrollBar::rangeChanged, bar, [bar, target, restore, stop] {
            bar->setValue(std::min(target, bar->maximum()));
            if (bar->maximum() >= target) {
                QObject::disconnect(*restore);
                QObject::disconnect(*stop);
            }
        });
        *stop = connect(bar, &QScrollBar::actionTriggered, bar, [restore, stop] {
            QObject::disconnect(*restore);
            QObject::disconnect(*stop);
        });
    }
    tabScroll_.clear();
    auto* below = new QFormLayout;
    below->setProperty("pageRows", true); // see compactPage
    spaceForm(below);
    pageLayout_->addLayout(below);
    return below;
}

void PropertyPanel::showSelection(const Selection& selection) {
    // Redrawn for the same item (after an edit), its tabs keep their scroll positions.
    tabScroll_.clear();
    if (tabs_ && selection == selection_) {
        for (int i = 0; i < tabs_->count(); ++i) {
            if (auto* area = qobject_cast<QScrollArea*>(tabs_->widget(i))) {
                tabScroll_[area->objectName()] = area->verticalScrollBar()->value();
            }
        }
    }
    if (!(selection == selection_)) {
        chipPinned_.clear(); // a chip's highlight belongs to its page
    }
    if (pending_ && !(selection == selection_)) {
        pending_.reset();
        updatePicking();
        emit pickPrompt(QString());
    }
    // A contour's settings belong to their operation: another item shown closes them.
    if (contourSettings_ && !(selection.kind == Selection::Kind::Operation &&
                              selection.id == contourSettingsOperation_)) {
        contourSettings_->reject();
    }
    if (geometryPick_ &&
        !(selection.kind == Selection::Kind::Operation && selection.id == *geometryPick_)) {
        openChain_.clear();
        emit openContourPicking(false);
        geometryPick_.reset();
        updatePicking();
        emit geometryPickingRequested(false);
        emit pickPrompt(QString());
    }
    selection_ = selection;
    showGeometryMarks();
    // The page being built says which limits and heights it draws (buildLimits,
    // buildHeightPlanes) and which feature a chip highlights; none until it does.
    limitRings_.clear();
    heightPlanes_.clear();
    heightsFromToolpath_ = false;
    heightHovered_.clear();
    heightFocused_.clear();
    setChipHighlight({});
    QTimer::singleShot(0, this, [this] { showHeightsOverlay(); });
    const auto compact = qScopeGuard([this] { compactPage(); });
    if (!doc_) {
        setWidget(new QWidget);
        return;
    }
    const Project& p = doc_->project();
    unit_ = p.displayUnit;
    if (turretOnly_) {
        // The turret window: a lathe setup's turret table, nothing else.
        const Setup* s =
            selection.kind == Selection::Kind::Setup ? p.findSetup(selection.id) : nullptr;
        const machine::Machine* m = s ? document::findMachineFor(p, *s) : nullptr;
        QFormLayout* form = newForm(s ? qs(s->name) : tr("Turret setup"));
        if (m && m->lathe) {
            buildTurret(form, *s, *m);
        } else {
            form->addRow(new QLabel(tr("The setup is not on a lathe with a turret.")));
        }
        return;
    }
    if (selection.several()) {
        buildSeveral(selection.all());
        return;
    }
    switch (selection.kind) {
    case Selection::Kind::Model:
        if (const auto* m = p.findModel(selection.id)) {
            buildModel(*m);
            return;
        }
        break;
    case Selection::Kind::Tool:
        if (const auto* t = p.tools.findTool(selection.id)) {
            buildTool(*t);
            return;
        }
        break;
    case Selection::Kind::Setup:
        if (const auto* s = p.findSetup(selection.id)) {
            buildSetup(*s);
            return;
        }
        break;
    case Selection::Kind::Operation: {
        const Setup* owner = nullptr;
        if (const auto* op = p.findOperation(selection.id, &owner)) {
            buildOperation(*op, *owner);
            return;
        }
        break;
    }
    case Selection::Kind::Sketch:
        if (const auto* sk = p.findSketch(selection.id)) {
            buildSketch(*sk);
            return;
        }
        break;
    case Selection::Kind::Folder:
        for (const Setup& s : p.setups) {
            if (const document::OperationFolder* f = document::findFolder(s, selection.id)) {
                buildFolder(s, *f);
                return;
            }
        }
        break;
    default:
        break;
    }
    buildProject();
}

void PropertyPanel::buildSeveral(const std::vector<Uuid>& operations) {
    const Project& p = doc_->project();
    QFormLayout* form =
        newForm(tr("%n toolpaths selected", nullptr, static_cast<int>(operations.size())));
    // Each setup's selected operations, in program order.
    for (const Setup& s : p.setups) {
        QStringList names;
        for (const document::Operation& op : s.operations) {
            if (std::find(operations.begin(), operations.end(), op.id) != operations.end()) {
                names << (op.enabled ? qs(op.name) : tr("%1 (off)").arg(qs(op.name)));
            }
        }
        if (names.isEmpty()) {
            continue;
        }
        auto* list = new QLabel(names.join(QLatin1Char('\n')));
        list->setWordWrap(true);
        form->addRow(qs(s.name), list);
    }
    auto* hint = new QLabel(tr("Select one toolpath to edit it. Right-click for what applies to "
                               "all of them; drag them to move them."));
    hint->setWordWrap(true);
    form->addRow(hint);
}

void PropertyPanel::buildFolder(const Setup& setup, const document::OperationFolder& folder) {
    QFormLayout* form = newForm(qs(folder.name));
    form->addRow(tr("Setup"), new QLabel(qs(setup.name)));
    // Its operations, in program order (#194).
    const std::vector<Uuid> ids = document::folderOperations(setup, folder.id);
    QStringList names;
    for (const document::Operation& op : setup.operations) {
        if (std::find(ids.begin(), ids.end(), op.id) != ids.end()) {
            names << (op.enabled ? qs(op.name) : tr("%1 (off)").arg(qs(op.name)));
        }
    }
    auto* list = new QLabel(names.isEmpty() ? tr("None yet") : names.join(QLatin1Char('\n')));
    list->setWordWrap(true);
    form->addRow(tr("Operations"), list);
    buildPattern(form, setup, folder);
    auto* hint = new QLabel(
        folder.pattern
            ? tr("Its operations are generated once, at instance 1, and machined at every "
                 "instance: the copies are checked against the fixtures and the part, simulated "
                 "and posted with the same feeds and speeds. Drag operations into it.")
            : tr("A folder groups operations; they are machined in the order the tree shows. "
                 "Right-click for what applies to all of its operations (Post, Generate, "
                 "Simulate); drag operations into it."));
    hint->setWordWrap(true);
    form->addRow(hint);
}

void PropertyPanel::setFolderPattern(const Uuid& setupId, const Uuid& folderId,
                                     const std::optional<document::OperationPattern>& pattern,
                                     const std::string& label) {
    if (!doc_) {
        return;
    }
    if (pattern) {
        // As folder.set checks it: values that make a pattern, picks it can take.
        const document::Setup* setup = doc_->project().findSetup(setupId);
        std::string problem = document::patternProblem(*pattern);
        if (problem.empty() && setup) {
            try {
                (void)document::patternAxes(*doc_, *setup, *pattern);
            } catch (const Error& e) {
                problem = e.what();
            }
        }
        if (!problem.empty()) {
            const QString why = QString::fromStdString(problem);
            QTimer::singleShot(0, this, [this, why] {
                QMessageBox::warning(this, tr("Pattern"), why);
                showSelection(selection_); // the fields as the project has them
            });
            return;
        }
    }
    commit(label, [&](Project& p) {
        document::Setup* setup = p.findSetup(setupId);
        document::OperationFolder* folder =
            setup ? document::findFolder(*setup, folderId) : nullptr;
        if (folder) {
            folder->pattern = pattern;
        }
    });
}

void PropertyPanel::buildPattern(QFormLayout* form, const document::Setup& setup,
                                 const document::OperationFolder& folder) {
    using document::OperationPattern;
    using document::PatternKind;
    const Uuid setupId = setup.id;
    const Uuid folderId = folder.id;
    const std::optional<OperationPattern> now = folder.pattern;
    // One value changed: the pattern as it is with that change, one undo step.
    const auto change = [this, setupId, folderId,
                         now](const std::function<void(OperationPattern&)>& edit) {
        OperationPattern p = now.value_or(OperationPattern{});
        edit(p);
        setFolderPattern(setupId, folderId, p, "Change pattern");
    };
    addHeading(form, tr("Pattern"));
    // Patterns are for mills (DL-0121): a lathe setup's folder says so, unless it has one
    // already (moved there), which it can only take away.
    const machine::Machine* onMachine =
        doc_ ? document::findMachineFor(doc_->project(), setup) : nullptr;
    if (onMachine && onMachine->isLathe() && !now) {
        auto* note = new QLabel(tr("Pattern folders are for mills: this setup is on a lathe."));
        note->setWordWrap(true);
        form->addRow(note);
        return;
    }
    auto* type = new QComboBox;
    type->setObjectName(QStringLiteral("patternType"));
    type->addItem(tr("None (a plain folder)"));
    type->addItem(tr("Linear"));
    type->addItem(tr("Circular"));
    type->setCurrentIndex(!now ? 0 : now->kind == PatternKind::Linear ? 1 : 2);
    type->setToolTip(tr("A pattern folder machines its operations at every instance of a linear "
                        "or circular pattern (mills only)"));
    connect(type, &QComboBox::activated, this, [this, setupId, folderId, now](int index) {
        if (index == 0) {
            setFolderPattern(setupId, folderId, std::nullopt, "Make plain folder");
            return;
        }
        OperationPattern p = now.value_or(OperationPattern{});
        p.kind = index == 1 ? PatternKind::Linear : PatternKind::Circular;
        setFolderPattern(setupId, folderId, p, "Set pattern");
    });
    form->addRow(tr("Type"), type);
    if (!now) {
        return;
    }
    const OperationPattern& pat = *now;
    const auto countBox = [](int value, const QString& name, const QString& tip) {
        auto* box = new QSpinBox;
        box->setObjectName(name);
        box->setRange(1, 10000);
        box->setValue(value);
        box->setKeyboardTracking(false);
        box->setToolTip(tip);
        return box;
    };
    const auto shapeText = [this](const std::optional<document::ShapeRef>& ref) {
        if (!ref) {
            return QString();
        }
        const document::ModelEntry* entry =
            doc_ ? doc_->project().findModel(ref->modelId) : nullptr;
        const QString what = ref->type == cad::SubShapeType::Edge ? tr("edge") : tr("face");
        return entry ? tr("A %1 of %2").arg(what, qs(entry->name)) : tr("A %1").arg(what);
    };
    if (pat.kind == PatternKind::Linear) {
        // Direction 1, and direction 2 for a grid.
        const auto direction = [&](bool second) {
            const document::PatternDirection d =
                second ? pat.second.value_or(document::PatternDirection{
                             document::PatternAxis::Y, std::nullopt, false, 2, 10.0,
                             document::PatternSpacing::Between})
                       : pat.first;
            const auto editDir = [change, second](
                                     const std::function<void(document::PatternDirection&)>& e) {
                change([&](OperationPattern& p) {
                    if (second) {
                        document::PatternDirection d2 =
                            p.second.value_or(document::PatternDirection{document::PatternAxis::Y});
                        e(d2);
                        p.second = d2;
                    } else {
                        e(p.first);
                    }
                });
            };
            const QString prefix = second ? QStringLiteral("pattern2") : QStringLiteral("pattern1");
            addHeading(form, second ? tr("Direction 2") : tr("Direction 1"));
            auto* row = new QHBoxLayout;
            auto* axis = new QComboBox;
            axis->setObjectName(prefix + QStringLiteral("Axis"));
            axis->addItem(tr("X"));
            axis->addItem(tr("Y"));
            axis->addItem(tr("Z"));
            axis->addItem(tr("Picked"));
            axis->setCurrentIndex(static_cast<int>(d.axis));
            axis->setToolTip(tr("Along the setup's WCS X, Y or Z, or a picked straight edge or "
                                "planar face (its normal)"));
            connect(axis, &QComboBox::activated, this, [editDir](int index) {
                editDir([&](document::PatternDirection& dir) {
                    dir.axis = static_cast<document::PatternAxis>(index);
                });
            });
            row->addWidget(axis);
            const QString pickId = prefix + QStringLiteral("Pick");
            auto* pick = pickButton(pickId, tr("Pick"));
            pick->setObjectName(pickId);
            pick->setToolTip(tr("Along a straight edge, or a planar face's normal: the selected "
                                "one, or the next one you pick"));
            connect(pick, &QPushButton::clicked, this, [this, pickId, editDir] {
                withPick(pickId, std::nullopt,
                         tr("Pick a straight edge or a planar face for the pattern's direction"),
                         [editDir](const document::ShapeRef& ref) {
                             editDir([&](document::PatternDirection& dir) {
                                 dir.axis = document::PatternAxis::Picked;
                                 dir.shape = ref;
                             });
                         });
            });
            row->addWidget(pick);
            auto* flip = new QCheckBox(tr("Flip"));
            flip->setObjectName(prefix + QStringLiteral("Flip"));
            flip->setChecked(d.flip);
            flip->setToolTip(tr("The other way along the direction"));
            connect(flip, &QCheckBox::toggled, this, [editDir](bool on) {
                editDir([&](document::PatternDirection& dir) { dir.flip = on; });
            });
            row->addWidget(flip);
            row->addStretch();
            addPickRow(form, tr("Along"), row,
                       d.axis == document::PatternAxis::Picked ? shapeText(d.shape) : QString(),
                       prefix + QStringLiteral("Picked"));
            auto* count = countBox(d.count, prefix + QStringLiteral("Count"),
                                   tr("Instances along this direction, the first included"));
            connect(count, &QSpinBox::valueChanged, this, [editDir](int v) {
                editDir([&](document::PatternDirection& dir) { dir.count = v; });
            });
            form->addRow(tr("Count"), count);
            auto* spacing = new LengthSpinBox(d.spacing, unit_, -100000.0, 100000.0);
            spacing->setObjectName(prefix + QStringLiteral("Spacing"));
            spacing->setToolTip(tr("Between neighbouring instances, or from the first to the "
                                   "last (Spacing is)"));
            connect(spacing, &LengthSpinBox::mmChanged, this, [editDir](double v) {
                editDir([&](document::PatternDirection& dir) { dir.spacing = v; });
            });
            form->addRow(tr("Spacing"), spacing);
            auto* spacingIs = new QComboBox;
            spacingIs->setObjectName(prefix + QStringLiteral("SpacingIs"));
            spacingIs->addItem(tr("Between neighbours"));
            spacingIs->addItem(tr("First to last"));
            spacingIs->setCurrentIndex(d.spacingIs == document::PatternSpacing::Total ? 1 : 0);
            connect(spacingIs, &QComboBox::activated, this, [editDir](int index) {
                editDir([&](document::PatternDirection& dir) {
                    dir.spacingIs = index == 1 ? document::PatternSpacing::Total
                                               : document::PatternSpacing::Between;
                });
            });
            form->addRow(tr("Spacing is"), spacingIs);
        };
        direction(false);
        auto* grid = new QCheckBox(tr("Second direction (a grid)"));
        grid->setObjectName(QStringLiteral("patternGrid"));
        grid->setChecked(pat.second.has_value());
        connect(grid, &QCheckBox::toggled, this, [change](bool on) {
            change([&](OperationPattern& p) {
                if (on) {
                    p.second = document::PatternDirection{document::PatternAxis::Y};
                } else {
                    p.second.reset();
                }
            });
        });
        form->addRow(QString(), grid);
        if (pat.second) {
            direction(true);
        }
    } else {
        addHeading(form, tr("Axis"));
        auto* row = new QHBoxLayout;
        auto* axis = new QComboBox;
        axis->setObjectName(QStringLiteral("patternAxis"));
        axis->addItem(tr("Setup Z"));
        axis->addItem(tr("4th axis (A)"));
        axis->addItem(tr("Picked"));
        axis->setCurrentIndex(static_cast<int>(pat.axis));
        axis->setToolTip(tr("About the setup's Z through the centre, the 4th axis (each "
                            "instance indexed on A), or a picked cylindrical face or circular "
                            "edge"));
        connect(axis, &QComboBox::activated, this, [change](int index) {
            change(
                [&](OperationPattern& p) { p.axis = static_cast<document::CircularAxis>(index); });
        });
        row->addWidget(axis);
        const QString pickId = QStringLiteral("patternAxisPick");
        auto* pick = pickButton(pickId, tr("Pick"));
        pick->setObjectName(pickId);
        pick->setToolTip(tr("About a cylindrical face or a circular edge: the selected one, or "
                            "the next one you pick"));
        connect(pick, &QPushButton::clicked, this, [this, pickId, change] {
            withPick(pickId, std::nullopt,
                     tr("Pick a cylindrical face or a circular edge for the pattern's axis"),
                     [change](const document::ShapeRef& ref) {
                         change([&](OperationPattern& p) {
                             p.axis = document::CircularAxis::Picked;
                             p.axisShape = ref;
                         });
                     });
        });
        row->addWidget(pick);
        row->addStretch();
        addPickRow(form, tr("About"), row,
                   pat.axis == document::CircularAxis::Picked ? shapeText(pat.axisShape)
                                                              : QString(),
                   QStringLiteral("patternAxisPicked"));
        if (pat.axis == document::CircularAxis::SetupZ) {
            const char* names[] = {"patternCentreX", "patternCentreY"};
            const QString labels[] = {tr("Centre X"), tr("Centre Y")};
            for (int a = 0; a < 2; ++a) {
                auto* centre = new LengthSpinBox(pat.centre[a], unit_);
                centre->setObjectName(QLatin1String(names[a]));
                centre->setToolTip(tr("Where the axis is, in the setup's WCS"));
                connect(centre, &LengthSpinBox::mmChanged, this, [change, a](double v) {
                    change([&](OperationPattern& p) { p.centre[a] = v; });
                });
                form->addRow(labels[a], centre);
            }
        }
        auto* count = countBox(pat.count, QStringLiteral("patternCount"),
                               tr("Instances round the axis, the first included"));
        connect(count, &QSpinBox::valueChanged, this,
                [change](int v) { change([&](OperationPattern& p) { p.count = v; }); });
        form->addRow(tr("Count"), count);
        auto* equal = new QCheckBox(tr("Equal spacing"));
        equal->setObjectName(QStringLiteral("patternEqual"));
        equal->setChecked(pat.equalSpacing);
        equal->setToolTip(tr("The angle is the total the instances share out (360°: all round); "
                             "otherwise it is the angle between neighbours"));
        connect(equal, &QCheckBox::toggled, this,
                [change](bool on) { change([&](OperationPattern& p) { p.equalSpacing = on; }); });
        form->addRow(QString(), equal);
        auto* angle = new QDoubleSpinBox;
        angle->setObjectName(QStringLiteral("patternAngle"));
        angle->setRange(-360.0, 360.0);
        angle->setDecimals(3);
        angle->setSuffix(degreeText());
        angle->setValue(pat.angle);
        angle->setKeyboardTracking(false);
        connect(angle, &QDoubleSpinBox::valueChanged, this,
                [change](double v) { change([&](OperationPattern& p) { p.angle = v; }); });
        form->addRow(pat.equalSpacing ? tr("Total angle") : tr("Angle between"), angle);
        auto* step = new QLabel(
            tr("%1 between neighbours")
                .arg(QString::number(document::circularStep(pat), 'g', 6) + degreeText()));
        step->setObjectName(QStringLiteral("patternStep"));
        form->addRow(QString(), step);
        auto* direction = new QComboBox;
        direction->setObjectName(QStringLiteral("patternDirection"));
        direction->addItem(tr("Anticlockwise"));
        direction->addItem(tr("Clockwise"));
        direction->setCurrentIndex(pat.clockwise ? 1 : 0);
        direction->setToolTip(tr("Seen from the positive end of the axis"));
        connect(direction, &QComboBox::activated, this, [change](int index) {
            change([&](OperationPattern& p) { p.clockwise = index == 1; });
        });
        form->addRow(tr("Direction"), direction);
    }
    addHeading(form, tr("Instances"));
    QStringList skipped;
    for (int n : pat.skip) {
        skipped << QString::number(n);
    }
    auto* skip = new QLineEdit(skipped.join(QStringLiteral(", ")));
    skip->setObjectName(QStringLiteral("patternSkip"));
    skip->setPlaceholderText(tr("none"));
    skip->setToolTip(tr("Instance numbers not machined, such as 3, 5 (instance 1, the operations "
                        "as they are, is always machined). A linear pattern numbers along "
                        "direction 1 first."));
    connect(skip, &QLineEdit::editingFinished, this, [this, skip, change, now] {
        std::vector<int> numbers;
        for (const QString& part : skip->text().split(
                 QRegularExpression(QStringLiteral("[,;\\s]+")), Qt::SkipEmptyParts)) {
            bool ok = false;
            const int n = part.toInt(&ok);
            if (!ok) {
                QTimer::singleShot(0, this, [this, part] {
                    QMessageBox::warning(this, tr("Pattern"),
                                         tr("'%1' is not an instance number").arg(part));
                    showSelection(selection_);
                });
                return;
            }
            numbers.push_back(n);
        }
        std::sort(numbers.begin(), numbers.end());
        numbers.erase(std::unique(numbers.begin(), numbers.end()), numbers.end());
        if (numbers == now->skip) {
            return;
        }
        change([&](OperationPattern& p) { p.skip = numbers; });
    });
    form->addRow(tr("Skip"), skip);
    auto* order = new QComboBox;
    order->setObjectName(QStringLiteral("patternOrder"));
    order->addItem(tr("By operation"));
    order->addItem(tr("By instance"));
    order->setCurrentIndex(pat.order == document::PatternOrder::ByInstance ? 1 : 0);
    order->setToolTip(tr("By operation: each operation at every instance before the next "
                         "operation (fewer tool changes). By instance: all the operations at "
                         "an instance before the next instance."));
    connect(order, &QComboBox::activated, this, [change](int index) {
        change([&](OperationPattern& p) {
            p.order = index == 1 ? document::PatternOrder::ByInstance
                                 : document::PatternOrder::ByOperation;
        });
    });
    form->addRow(tr("Order"), order);
    const int all = document::instanceCount(pat);
    const int machined = all - static_cast<int>(pat.skip.size());
    auto* summary = new QLabel(qs(document::patternSummary(pat, unit_)) + QLatin1Char('\n') +
                               tr("%n instance(s) machined", nullptr, std::max(machined, 0)));
    summary->setObjectName(QStringLiteral("patternSummary"));
    summary->setWordWrap(true);
    form->addRow(tr("Machined"), summary);
}

void PropertyPanel::buildProject() {
    const Project& p = doc_->project();
    QFormLayout* form = newForm(tr("Project"));
    auto* name = new QLineEdit(qs(p.name));
    connect(name, &QLineEdit::editingFinished, this, [this, name] {
        commit("Rename project", [&](Project& pr) { pr.name = ss(name->text()); });
    });
    form->addRow(tr("Name"), name);
    // For the setup sheet (#308).
    for (const auto& row :
         {std::tuple{tr("Part"), &Project::part, "Edit part"},
          std::tuple{tr("Material"), &Project::material, "Edit material"},
          std::tuple{tr("Programmer"), &Project::programmer, "Edit programmer"}}) {
        const auto field = std::get<1>(row);
        const char* edit = std::get<2>(row);
        auto* line = new QLineEdit(qs(p.*field));
        connect(line, &QLineEdit::editingFinished, this, [this, line, field, edit] {
            if (ss(line->text()) != doc_->project().*field) {
                commit(edit, [&](Project& pr) { pr.*field = ss(line->text()); });
            }
        });
        form->addRow(std::get<0>(row), line);
    }

    auto* unit = new QComboBox;
    unit->addItem(tr("Millimetres"), static_cast<int>(LengthUnit::Millimeter));
    unit->addItem(tr("Inches"), static_cast<int>(LengthUnit::Inch));
    unit->setCurrentIndex(p.displayUnit == LengthUnit::Inch ? 1 : 0);
    connect(unit, &QComboBox::currentIndexChanged, this, [this, unit] {
        commit("Change display unit", [&](Project& pr) {
            pr.displayUnit = static_cast<LengthUnit>(unit->currentData().toInt());
        });
    });
    form->addRow(tr("Display unit"), unit);

    auto* notes = new QPlainTextEdit(qs(p.notes));
    notes->setMaximumHeight(120);
    auto* saveNotes = new QPushButton(tr("Save notes"));
    connect(saveNotes, &QPushButton::clicked, this, [this, notes] {
        commit("Edit notes", [&](Project& pr) { pr.notes = ss(notes->toPlainText()); });
    });
    form->addRow(tr("Notes"), notes);
    form->addRow(QString(), saveNotes);
    buildProjectVariables(form);

    const auto issues = p.validate();
    auto* status = new QLabel(
        issues.empty() ? tr("No problems found.")
                       : tr("%n problem(s):\n", nullptr, static_cast<int>(issues.size())) +
                             qs(issues.front()));
    status->setWordWrap(true);
    status->setAlignment(Qt::AlignLeft | Qt::AlignTop);
    form->addRow(tr("Check"), status);
}

void PropertyPanel::buildProjectVariables(QFormLayout* form) {
    // The project's variables (issue #302): a name and a value each. A row added is made once
    // it has both; renaming or deleting one leaves the formulas that use it as they are.
    const Project& p = doc_->project();
    auto* table = new QTableWidget(static_cast<int>(p.variables.size()), 2);
    table->setObjectName(QStringLiteral("projectVariables"));
    table->setHorizontalHeaderLabels({tr("Name"), tr("Value")});
    table->verticalHeader()->hide();
    table->horizontalHeader()->setStretchLastSection(true);
    table->setSelectionBehavior(QAbstractItemView::SelectRows);
    table->setSelectionMode(QAbstractItemView::SingleSelection);
    table->setMaximumHeight(160);
    for (std::size_t i = 0; i < p.variables.size(); ++i) {
        const int row = static_cast<int>(i);
        table->setItem(row, 0, new QTableWidgetItem(qs(p.variables[i].name)));
        table->setItem(row, 1, new QTableWidgetItem(qs(p.variables[i].value)));
    }
    const std::size_t count = p.variables.size();
    // The variable a row shows, by its name: the project may have changed since (an agent).
    std::vector<std::string> shown;
    for (const document::ProjectVariable& v : p.variables) {
        shown.push_back(v.name);
    }
    const auto shownAt = [shown](auto& pr, std::size_t row) {
        auto& vars = pr.variables;
        const auto it = std::find_if(vars.begin(), vars.end(), [&](const auto& v) {
            return row < shown.size() && v.name == shown[row];
        });
        using Found = decltype(&*it);
        return it == vars.end() ? Found{} : &*it;
    };
    connect(
        table, &QTableWidget::itemChanged, this,
        [this, table, count, shownAt](QTableWidgetItem* item) {
            const auto row = static_cast<std::size_t>(item->row());
            const auto text = [table, row](int column) {
                const QTableWidgetItem* cell = table->item(static_cast<int>(row), column);
                QString t = cell ? cell->text().trimmed() : QString();
                if (column == 0 && t.startsWith(u'#')) {
                    t.remove(0, 1);
                }
                return ss(t);
            };
            const auto checkedValue = [](const Project& pr, const std::string& value) {
                if (!document::projectVariableValue(value, pr.displayUnit)) {
                    throw Error(ErrorCode::InvalidArgument, "'" + value + "' is not a number");
                }
                return value;
            };
            if (row >= count) {
                const std::string name = text(0);
                const std::string value = text(1);
                if (name.empty() || value.empty()) {
                    return; // made once it has both
                }
                commit("Add variable #" + name, [&](Project& pr) {
                    pr.variables.push_back(
                        {document::checkProjectVariableName(pr, name), checkedValue(pr, value)});
                });
                return;
            }
            if (!shownAt(doc_->project(), row)) {
                return; // gone since the list was shown; showing the page again lists what is there
            }
            const std::string was = shownAt(doc_->project(), row)->name;
            if (item->column() == 0) {
                const std::string name = text(0);
                commit("Rename variable #" + was, [&](Project& pr) {
                    shownAt(pr, row)->name = document::checkProjectVariableName(pr, name, was);
                });
            } else {
                const std::string value = text(1);
                commit("Edit variable #" + was,
                       [&](Project& pr) { shownAt(pr, row)->value = checkedValue(pr, value); });
            }
        });
    form->addRow(tr("Variables"), table);

    auto* add = new QPushButton(tr("Add"));
    add->setObjectName(QStringLiteral("addVariable"));
    connect(add, &QPushButton::clicked, this, [table, count] {
        // One row not made yet at a time: making a variable shows the page again.
        int row = static_cast<int>(count);
        if (row == table->rowCount()) {
            const QSignalBlocker block(table); // empty: nothing to make yet
            table->insertRow(row);
            table->setItem(row, 0, new QTableWidgetItem);
            table->setItem(row, 1, new QTableWidgetItem);
        }
        table->setCurrentCell(row, 0);
        table->editItem(table->item(row, 0));
    });
    auto* remove = new QPushButton(tr("Delete"));
    remove->setObjectName(QStringLiteral("deleteVariable"));
    connect(remove, &QPushButton::clicked, this, [this, table, count, shownAt] {
        const int row = table->currentRow();
        if (row < 0) {
            return;
        }
        if (static_cast<std::size_t>(row) >= count) {
            table->removeRow(row); // not made yet
            return;
        }
        const document::ProjectVariable* gone =
            shownAt(doc_->project(), static_cast<std::size_t>(row));
        if (!gone) {
            return; // deleted already
        }
        const std::string name = gone->name;
        commit("Delete variable #" + name, [&](Project& pr) {
            std::erase_if(pr.variables, [&](const auto& v) { return v.name == name; });
        });
    });
    // Under the list, apart from it.
    auto* buttonsBox = new QWidget;
    QHBoxLayout* buttons = fieldRow(buttonsBox);
    buttons->setContentsMargins(0, kRowSpacing, 0, 0);
    buttons->addWidget(add);
    buttons->addWidget(remove);
    form->addRow(QString(), buttonsBox);
}

void PropertyPanel::buildModel(const document::ModelEntry& model) {
    const Uuid id = model.id;
    QFormLayout* form = newForm(tr("Model"));
    auto* name = new QLineEdit(qs(model.name));
    connect(name, &QLineEdit::editingFinished, this, [this, id, name] {
        commit("Rename model", [&](Project& pr) {
            for (auto& m : pr.models) {
                if (m.id == id) {
                    m.name = ss(name->text());
                }
            }
        });
    });
    form->addRow(tr("Name"), name);
    if (!model.blank) {
        auto* source = new QLabel(qs(model.sourcePath));
        source->setWordWrap(true);
        source->setTextInteractionFlags(Qt::TextSelectableByMouse);
        form->addRow(tr("Imported from"), source);
    }

    // What the model is, read only: in a box, apart from the rows that are typed in.
    auto* facts = new ResultBox(model.blank ? tr("Generated dovetail blank") : tr("Geometry"));
    facts->setObjectName(QStringLiteral("modelFacts"));
    QStringList fixtureOf;
    QStringList stockOf;
    for (const auto& s : doc_->project().setups) {
        if (std::find(s.fixtures.begin(), s.fixtures.end(), id) != s.fixtures.end()) {
            fixtureOf << qs(s.name);
        }
        if (s.stock.kind == StockKind::Model && s.stock.model == id) {
            stockOf << qs(s.name);
        }
    }
    const auto wrapped = [](const QString& text) {
        auto* label = new QLabel(text);
        label->setWordWrap(true);
        return label;
    };
    if (!fixtureOf.isEmpty()) {
        facts->add(tr("Fixture in"), wrapped(fixtureOf.join(QStringLiteral(", "))));
    }
    if (!stockOf.isEmpty()) {
        QLabel* label = wrapped(stockOf.join(QStringLiteral(", ")));
        label->setToolTip(tr("The stock of these setups: not machined, the toolpaths and the "
                             "simulation start from it"));
        facts->add(tr("Stock of"), label);
    }

    if (const cad::Model* cadModel = doc_->model(id)) {
        const cad::ModelInfo info = cadModel->info();
        const Vec3 size = info.bounds.size();
        facts->add(tr("Size"), wrapped(QStringLiteral("%1 × %2 × %3")
                                           .arg(formatLength(size.x(), unit_, false),
                                                formatLength(size.y(), unit_, false),
                                                formatLength(size.z(), unit_))));
        facts->add(tr("Volume"), new QLabel(formatVolume(info.volume, unit_)));
        facts->add(tr("Faces"), new QLabel(QString::number(info.faces)));
        const auto holes = cad::findHoles(*cadModel);
        QStringList lines;
        for (const auto& h : holes) {
            lines << QStringLiteral("Ø%1 × %2")
                         .arg(formatLength(h.diameter, unit_, false), formatLength(h.depth, unit_));
        }
        auto* holesLabel = new QLabel(holes.empty() ? tr("none") : lines.join(QLatin1Char('\n')));
        facts->add(tr("Holes (Z)"), holesLabel);
    } else {
        facts->add(tr("Shape"), new QLabel(tr("Not loaded")));
    }
    form->addRow(facts);

    if (model.blank) {
        buildDovetailBlank(addSection(QStringLiteral("modelShape"), tr("Shape"), true), model);
    }
    buildModelPlacement(addSection(QStringLiteral("modelPosition"), tr("Position"), true), model);
}

void PropertyPanel::buildSketch(const document::Sketch& sketch) {
    const Uuid id = sketch.id;
    QFormLayout* form = newForm(tr("Sketch"));
    auto* name = new QLineEdit(qs(sketch.name));
    connect(name, &QLineEdit::editingFinished, this, [this, id, name] {
        commit("Rename sketch", [&](Project& pr) {
            if (document::Sketch* s = pr.findSketch(id)) {
                s->name = ss(name->text());
            }
        });
    });
    form->addRow(tr("Name"), name);
    const Project& p = doc_->project();
    const document::ModelEntry* on = sketch.faceModel ? p.findModel(*sketch.faceModel) : nullptr;
    form->addRow(tr("Plane"),
                 new QLabel(on ? tr("On a face of %1 (follows it)").arg(qs(on->name))
                               : tr("Origin %1, %2, %3; normal %4, %5, %6")
                                     .arg(formatLength(sketch.origin.x(), unit_, false),
                                          formatLength(sketch.origin.y(), unit_, false),
                                          formatLength(sketch.origin.z(), unit_, false))
                                     .arg(sketch.normal.x(), 0, 'g', 4)
                                     .arg(sketch.normal.y(), 0, 'g', 4)
                                     .arg(sketch.normal.z(), 0, 'g', 4)));
    document::Sketch solved = sketch;
    QString freedom;
    try {
        const document::SketchStatus st = document::solveSketch(solved);
        freedom = st.freedom == sketch::Freedom::Under   ? tr("%n degree(s) of freedom", "", st.dof)
                  : st.freedom == sketch::Freedom::Fully ? tr("Fully constrained")
                                                         : tr("Over-constrained");
    } catch (const Error& e) {
        freedom = QString::fromUtf8(e.what());
    }
    form->addRow(tr("Constraints"), new QLabel(freedom));
    const document::SketchProfiles profiles = document::sketchProfiles(sketch, 1e-3);
    QString shape = tr("%n closed profile(s)", "", static_cast<int>(profiles.regions.size()));
    if (!profiles.openEnds.empty()) {
        shape += QStringLiteral("; ") +
                 tr("%n open chain(s)", "", static_cast<int>(profiles.openEnds.size() / 2));
    }
    form->addRow(tr("Profiles"), new QLabel(shape));
    auto* open = new QPushButton(tr("Edit Sketch"));
    open->setObjectName(QStringLiteral("editSketch"));
    connect(open, &QPushButton::clicked, this, [this, id] { emit editSketchRequested(id); });
    form->addRow(QString(), open);
}

void PropertyPanel::buildDovetailBlank(QFormLayout* form, const document::ModelEntry& model) {
    const Uuid id = model.id;
    const document::DovetailBlankSpec& spec = *model.blank;
    addHeading(form, tr("Block"));
    // One value changed: the blank is made again (model.set_dovetail_blank), one undo step.
    const auto setAll = [this, id](Json values) {
        if (!doc_) {
            return;
        }
        values["model"] = id.toString();
        try {
            const Json result = document::commands::run(*doc_, "model.set_dovetail_blank", values,
                                                        "Resize dovetail blank");
            const int broken = static_cast<int>(result.value("broken", Json::array()).size());
            if (broken > 0) {
                // Not from here: this runs in the changed field's own signal, and the page (the
                // field with it) is made again while the message is up.
                QTimer::singleShot(0, this, [this, broken] {
                    QMessageBox::warning(
                        this, tr("Dovetail blank"),
                        tr("The blank has other faces now, and %n face(s), edge(s) or point(s) "
                           "picked on it could not be found again. Pick them again in the "
                           "operations and setups that show a problem.",
                           nullptr, broken));
                });
            }
        } catch (const Error& e) {
            const QString why = QString::fromUtf8(e.what());
            QTimer::singleShot(0, this, [this, why] {
                QMessageBox::warning(this, tr("Dovetail blank"), why);
                // The project is as it was: so are the fields.
                showSelection(selection_);
            });
        }
    };
    const auto set = [setAll](const char* key, const Json& value) {
        setAll(Json{{key, value}});
    };
    const auto length = [&](const QString& label, const char* name, double value,
                            const QString& tip, std::function<void(double)> changed) {
        auto* spin = new LengthSpinBox(value, unit_);
        spin->setObjectName(QLatin1String(name));
        spin->setToolTip(tip);
        connect(spin, &LengthSpinBox::mmChanged, this, std::move(changed));
        form->addRow(label, spin);
    };
    const char* sizeNames[] = {"blankSizeX", "blankSizeY", "blankSizeZ"};
    const QString sizeLabels[] = {tr("Width"), tr("Length"), tr("Height")};
    const QString sizeTips[] = {tr("The stock's size across the dovetail (the blank's X)"),
                                tr("The stock's size along the dovetail (the blank's Y)"),
                                tr("The stock's height, the tenon included (the blank's Z)")};
    for (int a = 0; a < 3; ++a) {
        length(sizeLabels[a], sizeNames[a], spec.size[a], sizeTips[a],
               [this, id, a, set](double v) {
                   const document::ModelEntry* m = doc_ ? doc_->project().findModel(id) : nullptr;
                   if (!m || !m->blank) {
                       return;
                   }
                   Vec3 size = m->blank->size;
                   size[a] = v;
                   set("size", Json::array({size.x(), size.y(), size.z()}));
               });
    }
    addHeading(form, tr("Tenon"));
    length(tr("Width"), "blankTenonWidth", spec.tenon.width,
           tr("The tenon's width where it meets the shoulder"),
           [set](double v) { set("tenon_width", v); });
    length(tr("Depth"), "blankTenonDepth", spec.tenon.depth,
           tr("From the shoulder down to the tenon's bottom"),
           [set](double v) { set("tenon_depth", v); });
    const auto angle = [&](const QString& label, const char* name, const char* key, double value) {
        auto* spin = new UnitSpinBox(Quantity::Angle, degreeText());
        spin->setObjectName(QLatin1String(name));
        spin->setRange(0.001, 90.0); // every angle the blank takes (checkDovetailBlank)
        spin->setDecimals(3);
        spin->setKeyboardTracking(false);
        spin->setValue(radToDeg(value));
        spin->setToolTip(tr("The dovetail angle of this flank, between the shoulder and the "
                            "flank: 60° for a 60° dovetail, the figure its cutter is named by; "
                            "90° for a straight side"));
        connect(spin, &QDoubleSpinBox::valueChanged, this,
                [set, key](double degrees) { set(key, degrees); });
        form->addRow(label, spin);
    };
    angle(tr("Angle at −X"), "blankAngleA", "angle_a_deg", spec.tenon.angleA);
    angle(tr("Angle at +X"), "blankAngleB", "angle_b_deg", spec.tenon.angleB);
    addHeading(form, tr("Locating slots"));
    length(tr("Width"), "blankSlotWidth", spec.tenon.slotWidth,
           tr("The locating slots' width along the dovetail: the pin's diameter and its "
              "clearance. A slot is as deep as the tenon"),
           [set](double v) { set("slot_width", v); });
    // The slots' positions, in the display unit: "along" or "along:across".
    const double perUnit = unit_ == LengthUnit::Inch ? 25.4 : 1.0;
    // Shown rounded, to the digits a length is shown with (4 in inches, 3 in mm): a position
    // taken from a fixture's pin is seldom round in the unit shown. An entry left as shown
    // keeps its exact value (see below); one retyped is what was typed.
    const int digits = lengthDecimals(unit_);
    const auto shown = [perUnit, digits](double mm) {
        QString text = QString::number(mm / perUnit, 'f', digits);
        // But never as 0 what is not: across, the sign is the side the slot opens to, so a
        // pin a hair off the middle is shown in full.
        if (mm != 0.0 && text.toDouble() == 0.0) {
            return QString::number(mm / perUnit, 'g', QLocale::FloatingPointShortest);
        }
        while (text.contains(QLatin1Char('.')) &&
               (text.endsWith(QLatin1Char('0')) || text.endsWith(QLatin1Char('.')))) {
            const bool point = text.endsWith(QLatin1Char('.'));
            text.chop(1);
            if (point) {
                break;
            }
        }
        return text == QStringLiteral("-0") ? QStringLiteral("0") : text;
    };
    QStringList at;
    std::vector<std::pair<double, double>> exact;
    for (std::size_t i = 0; i < spec.tenon.slotOffsets.size(); ++i) {
        const double across = spec.tenon.slotAcrossAt(i);
        const QString along = shown(spec.tenon.slotOffsets[i]);
        at << (across == 0.0 ? along : QStringLiteral("%1:%2").arg(along, shown(across)));
        exact.emplace_back(spec.tenon.slotOffsets[i], across);
    }
    auto* slotsAt = new QLineEdit(at.join(QStringLiteral(", ")));
    slotsAt->setObjectName(QStringLiteral("blankSlotOffsets"));
    slotsAt->setToolTip(tr("Each locating pin's centre from the stock's middle along the "
                           "dovetail, with its place across from the tenon's middle towards +X "
                           "after a colon (20:12), separated by commas (%1); empty for no "
                           "slots. A slot is a half circle about its pin, open through the "
                           "nearer side of the stock. Another number of slots gives the blank "
                           "other faces: what is picked on it is then found again where it can "
                           "be")
                            .arg(lengthSuffix(unit_).trimmed()));
    connect(
        slotsAt, &QLineEdit::editingFinished, this, [this, slotsAt, setAll, perUnit, at, exact] {
            Json offsets = Json::array();
            Json acrosses = Json::array();
            // Empty: no slots. Else every entry between the commas is a position.
            const QString typed = slotsAt->text().trimmed();
            if (typed == at.join(QStringLiteral(", "))) {
                return; // as shown: nothing was typed
            }
            const QStringList entries =
                typed.isEmpty() ? QStringList() : typed.split(QLatin1Char(','));
            // An entry that says what a slot was shown as is that slot, wherever it is in the
            // list now (one before it may have been deleted): the one at its place first.
            std::vector<bool> taken(static_cast<std::size_t>(at.size()), false);
            const auto shownAs = [&](qsizetype i, const QString& text) -> qsizetype {
                if (i < at.size() && !taken[static_cast<std::size_t>(i)] && at[i] == text) {
                    return i;
                }
                for (qsizetype k = 0; k < at.size(); ++k) {
                    if (!taken[static_cast<std::size_t>(k)] && at[k] == text) {
                        return k;
                    }
                }
                return -1;
            };
            for (qsizetype i = 0; i < entries.size(); ++i) {
                const QString& text = entries[i];
                if (const qsizetype k = shownAs(i, text.trimmed()); k >= 0) {
                    // Not retyped: the slot's own position, not the rounded one shown.
                    taken[static_cast<std::size_t>(k)] = true;
                    offsets.push_back(exact[static_cast<std::size_t>(k)].first);
                    acrosses.push_back(exact[static_cast<std::size_t>(k)].second);
                    continue;
                }
                const QStringList pair = text.split(QLatin1Char(':'));
                bool ok = false;
                const double along = pair.value(0).trimmed().toDouble(&ok);
                bool okAcross = pair.size() < 2;
                const double across =
                    pair.size() < 2 ? 0.0 : pair.value(1).trimmed().toDouble(&okAcross);
                if (!ok || !okAcross || pair.size() > 2) {
                    QMessageBox::warning(this, tr("Dovetail blank"),
                                         tr("'%1' is not a position: a number, or two with a colon "
                                            "between them.")
                                             .arg(text.trimmed()));
                    refreshLater();
                    return;
                }
                offsets.push_back(along * perUnit);
                acrosses.push_back(across * perUnit);
            }
            setAll(Json{{"slot_offsets", offsets}, {"slot_across", acrosses}});
        });
    form->addRow(tr("Positions"), slotsAt);
    QLabel* how = mutedCaption(tr("In %1, from the middle: along, or along:across. Commas "
                                  "between slots.")
                                   .arg(lengthSuffix(unit_).trimmed()));
    how->setObjectName(QStringLiteral("blankSlotOffsetsHint"));
    how->setWordWrap(true);
    form->addRow(QString(), how);
}

void PropertyPanel::buildModelPlacement(QFormLayout* form, const document::ModelEntry& model) {
    const Uuid id = model.id;
    const char* axes[] = {"X", "Y", "Z"};
    auto place = [this, id](const std::string& label, const document::Frame& placement) {
        commit(label, [&](Project& pr) {
            for (auto& m : pr.models) {
                if (m.id == id) {
                    m.placement = placement;
                }
            }
        });
    };
    // The placement as numbers (DL-0096): its origin and its turns about X, then Y, then Z.
    for (int a = 0; a < 3; ++a) {
        auto* spin = new LengthSpinBox(model.placement.origin[a], unit_);
        spin->setObjectName(QStringLiteral("modelOrigin") + QLatin1String(axes[a]));
        connect(spin, &LengthSpinBox::mmChanged, this, [this, id, a](double v) {
            commit("Move model", [&](Project& pr) {
                for (auto& m : pr.models) {
                    if (m.id == id) {
                        m.placement.origin[a] = v;
                    }
                }
            });
        });
        spin->setToolTip(
            tr("The model's origin along the project %1 axis").arg(QLatin1String(axes[a])));
        if (a == 0) {
            addHeading(form, tr("Origin"));
        }
        form->addRow(QLatin1String(axes[a]), spin);
    }
    Vec3 angles = Vec3::Zero();
    try {
        angles = document::placementAngles(model.placement);
    } catch (const Error&) {
        // a degenerate placement: shown as no turn, typing a turn sets it right
    }
    for (int a = 0; a < 3; ++a) {
        auto* spin = new UnitSpinBox(Quantity::Angle, degreeText());
        spin->setObjectName(QStringLiteral("modelAngle") + QLatin1String(axes[a]));
        spin->setRange(-360.0, 360.0);
        spin->setDecimals(3);
        spin->setKeyboardTracking(false);
        spin->setValue(radToDeg(angles[a]));
        spin->setToolTip(tr("The model's turn about the project %1 axis, about its origin (the "
                            "turns apply about X, then Y, then Z)")
                             .arg(QLatin1String(axes[a])));
        connect(spin, &QDoubleSpinBox::valueChanged, this, [this, id, a, place](double degrees) {
            const document::ModelEntry* m = doc_->project().findModel(id);
            if (!m) {
                return;
            }
            Vec3 now = Vec3::Zero();
            try {
                now = document::placementAngles(m->placement);
            } catch (const Error&) {
            }
            now[a] = degToRad(degrees);
            place("Turn model", document::withPlacementAngles(m->placement, now));
        });
        if (a == 0) {
            addHeading(form, tr("Rotation"));
        }
        form->addRow(QLatin1String(axes[a]), spin);
    }
    // What moves the model when pressed, apart from the values above that are the placement.
    form = addSection(QStringLiteral("modelMove"), tr("Turn and align"), true);
    // Turns about the project axes through the model's centre: 90° or a typed angle.
    addHeading(form, tr("Turn about its centre"));
    auto* turnButtons = new QWidget;
    turnButtons->setProperty("narrowRow", true); // see compactPage
    auto* turns = fieldRow(turnButtons);
    auto* angle = new UnitSpinBox(Quantity::Angle, degreeText());
    angle->setObjectName(QStringLiteral("modelTurnAngle"));
    angle->setRange(-360.0, 360.0);
    angle->setDecimals(3);
    angle->setValue(turnAngle_);
    angle->setToolTip(tr("The angle the buttons below turn the model by"));
    connect(angle, &QDoubleSpinBox::valueChanged, this, [this](double v) { turnAngle_ = v; });
    form->addRow(tr("Angle"), angle);
    for (int a = 0; a < 3; ++a) {
        auto* turn = new QPushButton(QLatin1String(axes[a]));
        turn->setObjectName(QStringLiteral("modelTurn") + QLatin1String(axes[a]));
        turn->setToolTip(tr("Turns the model by the angle about the project %1 axis, around its "
                            "centre")
                             .arg(QLatin1String(axes[a])));
        connect(turn, &QPushButton::clicked, this, [this, id, a, place] {
            const auto bounds = doc_->modelBounds(id);
            const document::ModelEntry* m = doc_->project().findModel(id);
            if (!bounds || !m) {
                return;
            }
            place("Turn model", document::rotatedPlacement(m->placement, Vec3::Unit(a),
                                                           degToRad(turnAngle_), bounds->center()));
        });
        turns->addWidget(turn);
    }
    form->addRow(tr("Turn about"), turnButtons);

    // Against another model: align picked faces, edges or corners, or a side at an offset.
    const Project& p = doc_->project();
    if (p.models.size() < 2) {
        return;
    }
    addHeading(form, tr("Align with another model"));
    auto* align = new QPushButton(tr("Pick and Align…"));
    align->setObjectName(QStringLiteral("modelAlign"));
    align->setCheckable(true);
    align->setChecked(alignPick_ && alignPick_->model == id);
    align->setToolTip(tr("Click a face, edge or corner of this model, then one of another model: "
                         "this model turns and moves so that they coincide (faces against each "
                         "other), then moves on by the offset"));
    connect(align, &QPushButton::clicked, this, [this, id] { startAlignPick(id); });
    auto* alignOffset = new LengthSpinBox(alignOffset_, unit_);
    alignOffset->setObjectName(QStringLiteral("modelAlignOffset"));
    alignOffset->setToolTip(tr("How far the model stays off the other one's face, along its "
                               "normal"));
    connect(alignOffset, &LengthSpinBox::mmChanged, this, [this](double v) { alignOffset_ = v; });
    form->addRow(tr("Offset"), alignOffset);
    auto* flush = new QCheckBox(tr("Flush"));
    flush->setObjectName(QStringLiteral("modelAlignFlush"));
    flush->setChecked(alignFlip_);
    flush->setToolTip(tr("Faces point the same way instead of against each other; edges run the "
                         "other way round"));
    connect(flush, &QCheckBox::toggled, this, [this](bool on) { alignFlip_ = on; });
    form->addRow(QString(), flush);
    form->addRow(QString(), align);

    addHeading(form, tr("Offset from another model's side"));

    auto* other = new QComboBox;
    other->setObjectName(QStringLiteral("modelOffsetFrom"));
    for (const auto& m : p.models) {
        if (m.id != id) {
            other->addItem(qs(m.name), qs(m.id.toString()));
        }
    }
    if (sideOffset_.other) {
        other->setCurrentIndex(std::max(0, other->findData(qs(sideOffset_.other->toString()))));
    }
    sideOffset_.other = Uuid::parse(ss(other->currentData().toString()));
    connect(other, &QComboBox::currentIndexChanged, this, [this, other] {
        sideOffset_.other = Uuid::parse(ss(other->currentData().toString()));
    });
    form->addRow(tr("Model"), other);
    auto* axis = new QComboBox;
    axis->setObjectName(QStringLiteral("modelOffsetAxis"));
    for (int a = 0; a < 3; ++a) {
        axis->addItem(QLatin1String(axes[a]), a);
    }
    axis->setCurrentIndex(std::clamp(sideOffset_.axis, 0, 2));
    connect(axis, &QComboBox::currentIndexChanged, this,
            [this, axis] { sideOffset_.axis = axis->currentData().toInt(); });
    form->addRow(tr("Axis"), axis);
    auto* side = new QComboBox;
    side->setObjectName(QStringLiteral("modelOffsetSide"));
    side->addItem(tr("− side"), static_cast<int>(document::BoxSide::Min));
    side->addItem(tr("Middle"), static_cast<int>(document::BoxSide::Middle));
    side->addItem(tr("+ side"), static_cast<int>(document::BoxSide::Max));
    side->setCurrentIndex(side->findData(static_cast<int>(sideOffset_.side)));
    connect(side, &QComboBox::currentIndexChanged, this, [this, side] {
        sideOffset_.side = static_cast<document::BoxSide>(side->currentData().toInt());
    });
    form->addRow(tr("Side"), side);
    auto* distance = new LengthSpinBox(sideOffset_.offset, unit_);
    distance->setObjectName(QStringLiteral("modelOffsetDistance"));
    distance->setToolTip(tr("From the other model's side: outwards for the − and + sides, along "
                            "the axis for the middle"));
    connect(distance, &LengthSpinBox::mmChanged, this,
            [this](double v) { sideOffset_.offset = v; });
    form->addRow(tr("Offset"), distance);
    auto* apply = new QPushButton(tr("Apply"));
    apply->setObjectName(QStringLiteral("modelOffsetApply"));
    apply->setToolTip(tr("Moves the model along the axis only, so that its side is at the other "
                         "model's same side plus the offset"));
    connect(apply, &QPushButton::clicked, this, [this, id, place] {
        const document::ModelEntry* m = doc_->project().findModel(id);
        const auto mine = doc_->modelBounds(id);
        const auto theirs =
            sideOffset_.other ? doc_->modelBounds(*sideOffset_.other) : std::nullopt;
        if (!m || !mine || !theirs) {
            emit pickPrompt(tr("The models' sizes are not known: are they loaded?"));
            return;
        }
        place("Place model",
              document::offsetFromSide(m->placement, *mine, *theirs, sideOffset_.axis,
                                       sideOffset_.side, sideOffset_.offset));
    });
    form->addRow(QString(), apply);
}

void PropertyPanel::startAlignPick(const Uuid& modelId) {
    if (alignPick_ && alignPick_->model == modelId) {
        cancelPick(); // the button again: stop waiting
        return;
    }
    cancelPick();
    alignPick_ = AlignPick{modelId, std::nullopt};
    updatePicking();
    emit vertexPickingRequested(true);
    const document::ModelEntry* entry = doc_->project().findModel(modelId);
    emit pickPrompt(tr("Click the face, edge or corner of '%1' to align (Esc cancels)")
                        .arg(entry ? qs(entry->name) : QString()));
    refreshLater(); // shows the button as waiting
}

void PropertyPanel::stopAlignPick() {
    if (alignPick_) {
        alignPick_.reset();
        updatePicking();
        emit vertexPickingRequested(false);
        emit pickPrompt(QString());
        refreshLater();
    }
}

bool PropertyPanel::applyAlignPick(const ViewPick& pick) {
    // Only on project models (not on a workholding's parts).
    const document::ModelEntry* entry = doc_->project().findModel(pick.model);
    const cad::Model* model = entry ? doc_->model(pick.model) : nullptr;
    if (!model) {
        return false;
    }
    const document::ShapeRef ref{pick.model, pick.type, pick.index,
                                 cad::signatureOf(*model, pick.type, pick.index)};
    AlignPick& want = *alignPick_;
    if (pick.model == want.model) {
        // The feature of the model being placed (picked again: the new one).
        want.moving = ref;
        emit pickPrompt(tr("Now click the face, edge or corner of another model to align it "
                           "with (Esc cancels)"));
        return true;
    }
    if (!want.moving) {
        return false; // first a feature of the model being placed
    }
    const Uuid id = want.model;
    try {
        const document::Frame placed =
            document::alignModel(*doc_, *want.moving, ref, alignOffset_, alignFlip_);
        stopAlignPick();
        commit("Align model", [&](Project& p) {
            for (auto& m : p.models) {
                if (m.id == id) {
                    m.placement = placed;
                }
            }
        });
    } catch (const Error& e) {
        stopAlignPick();
        emit pickPrompt(QString::fromUtf8(e.what()));
    }
    return true;
}

void PropertyPanel::buildTool(const tooling::Tool& tool) {
    QFormLayout* form = newForm(tr("Tool T%1").arg(tool.number));
    const QString type = trToolType(tool.type);
    form->addRow(tr("Name"), new QLabel(qs(tool.name)));
    form->addRow(tr("Type"), new QLabel(type));
    if (tool.type == tooling::ToolType::BarPuller) {
        form->addRow(tr("Largest bar"), new QLabel(formatLength(tool.mill.tipDiameter, tool.unit)));
        form->addRow(tr("Grip"), new QLabel(formatLength(tool.mill.fluteLength, tool.unit)));
    } else if (!tooling::isTurningTool(tool.type)) {
        form->addRow(tr("Diameter"), new QLabel(formatLength(tool.mill.diameter, tool.unit)));
        form->addRow(tr("Flute length"),
                     new QLabel(formatLength(tool.mill.fluteLength, tool.unit)));
        form->addRow(tr("Flutes"), new QLabel(QString::number(tool.mill.flutes)));
    }
    form->addRow(tr("Presets"), new QLabel(QString::number(tool.presets.size())));
    const auto issues = tool.validate();
    if (!issues.empty()) {
        auto* label = new QLabel(qs(issues.front()));
        label->setStyleSheet(QStringLiteral("color: #c0392b;"));
        label->setWordWrap(true);
        form->addRow(tr("Problem"), label);
    }
    auto* edit = new QPushButton(tr("Edit project tools..."));
    connect(edit, &QPushButton::clicked, this, &PropertyPanel::editProjectToolsRequested);
    form->addRow(QString(), edit);
}

void PropertyPanel::buildSetup(const Setup& setup) {
    const Project& p = doc_->project();
    const Uuid id = setup.id;
    auto edit = [this, id](const std::string& label, std::function<void(Setup&)> change) {
        commit(label, [&](Project& pr) {
            if (Setup* s = pr.findSetup(id)) {
                change(*s);
            }
        });
    };

    QFormLayout* form = newForm(tr("Setup"));
    auto* name = new QLineEdit(qs(setup.name));
    connect(name, &QLineEdit::editingFinished, this,
            [edit, name] { edit("Rename setup", [&](Setup& s) { s.name = ss(name->text()); }); });
    form->addRow(tr("Name"), name);

    auto* model = new QComboBox;
    model->setObjectName(QStringLiteral("setupModel"));
    model->addItem(tr("(none)"));
    for (const auto& m : p.models) {
        // A stock model is never the part (it is what the part is machined out of).
        if (m.id != setup.modelId && document::isStockModel(p, m.id)) {
            continue;
        }
        model->addItem(qs(m.name), qs(m.id.toString()));
    }
    model->setCurrentIndex(
        setup.modelId ? std::max(0, model->findData(qs(setup.modelId->toString()))) : 0);
    connect(model, &QComboBox::currentIndexChanged, this, [edit, model] {
        const auto mid = Uuid::parse(ss(model->currentData().toString()));
        edit("Change setup model", [&](Setup& s) { s.modelId = mid; });
    });
    form->addRow(tr("Model"), model);

    // Machine: the project's own machines, then the user's machine library (choosing one of
    // those copies it into the project), then Manage machine library.... The built-in examples
    // are not listed: they are in the library window (Show built-ins), where Use for the setup
    // takes one. A setup already on a built-in shows it, labelled so, until another is chosen.
    enum Source { BuiltIn, InProject, InLibrary, Manage, Missing };
    constexpr int kSourceRole = Qt::UserRole + 1;
    auto* machineBox = new QComboBox;
    machineBox->setObjectName(QStringLiteral("setupMachine"));
    const document::Project& project = doc_->project();
    const machine::Machine* current = document::findMachineFor(project, setup);
    std::vector<machine::Machine> library;
    // The library's machine of the same id as the project's copy the setup uses, when it is
    // newer: a higher revision, or the same one with other contents (a file changed outside the
    // library, which does not count). A copy of a higher revision than the library's is left.
    std::optional<machine::Machine> newer;
    for (auto& entry : MachineLibrary::load()) {
        if (const machine::Machine* own = project.findMachine(entry.machine.id)) {
            if (own == current && entry.machine.revision >= own->revision &&
                *own != entry.machine) {
                newer = std::move(entry.machine);
            }
        } else {
            library.push_back(std::move(entry.machine));
        }
    }
    // Where a machine comes from is the heading over its group, so its name comes first.
    auto addMachine = [&](const QString& text, const machine::Machine& m, Source source,
                          const QString& from) {
        machineBox->addItem(text, qs(m.id));
        machineBox->setItemData(machineBox->count() - 1, static_cast<int>(source), kSourceRole);
        machineBox->setItemData(
            machineBox->count() - 1,
            QStringLiteral("%1\n%2 (%3, %4)")
                .arg(qs(m.name), from, qs(m.id), qs(std::string(machine::toString(m.kinematics)))),
            Qt::ToolTipRole);
    };
    if (current && !project.findMachine(current->id)) {
        // A built-in the setup names (by id, no copy in the project): first, as it is, until
        // another is chosen.
        addMachine(tr("%1 (built-in)").arg(qs(current->name)), *current, BuiltIn,
                   tr("Built in: the others are in Manage machine library..."));
    }
    if (!project.machines.empty()) {
        addListHeading(machineBox, tr("In this project"));
        for (const auto& m : project.machines) {
            addMachine(qs(m.name), m, InProject, tr("In this project"));
        }
    }
    if (!library.empty()) {
        addListHeading(machineBox, tr("In your library"));
        for (const auto& m : library) {
            addMachine(qs(m.name), m, InLibrary,
                       tr("In your library: copied into the project when chosen"));
        }
    }
    machineBox->insertSeparator(machineBox->count());
    machineBox->addItem(tr("Manage machine library..."));
    machineBox->setItemData(machineBox->count() - 1, static_cast<int>(Manage), kSourceRole);
    machineBox->setItemData(machineBox->count() - 1,
                            tr("Your machine library, and OxCAM's built-in machines under Show "
                               "built-ins: choose one there and Use it for this setup"),
                            Qt::ToolTipRole);
    if (!current) {
        // What the setup names shows as it is, until another is chosen: nothing stands in for it.
        machineBox->insertItem(0, tr("Not found: %1").arg(qs(setup.machine)), qs(setup.machine));
        machineBox->setItemData(0, static_cast<int>(Missing), kSourceRole);
    }
    int mi = 0;
    for (int i = 0; current && i < machineBox->count(); ++i) {
        if (machineBox->itemData(i).toString() == qs(current->id) &&
            machineBox->itemData(i, kSourceRole).toInt() != InLibrary) {
            mi = i;
        }
    }
    machineBox->setCurrentIndex(mi);
    connect(machineBox, &QComboBox::currentIndexChanged, this,
            [this, edit, machineBox, mi, library, setupId = setup.id](int i) {
                const auto source =
                    static_cast<Source>(machineBox->itemData(i, kSourceRole).toInt());
                const std::string machineId = machineBox->itemData(i).toString().toStdString();
                if (source == Missing) {
                    return;
                }
                if (source == Manage) {
                    {
                        const QSignalBlocker block(machineBox);
                        machineBox->setCurrentIndex(mi);
                    }
                    // Once the list is done with its signal: the library rebuilds this page,
                    // the list with it.
                    QTimer::singleShot(0, this, [this] { emit manageMachinesRequested(); });
                    return;
                }
                if (source == InLibrary) {
                    const auto it =
                        std::find_if(library.begin(), library.end(),
                                     [&](const machine::Machine& m) { return m.id == machineId; });
                    if (it == library.end()) {
                        return;
                    }
                    const machine::Machine chosen = *it;
                    commit("Use machine " + chosen.name, [&](document::Project& edited) {
                        edited.machines.push_back(chosen);
                        if (Setup* s = edited.findSetup(setupId)) {
                            s->machine = chosen.id;
                        }
                    });
                    return;
                }
                edit("Change machine", [&](Setup& s) { s.machine = machineId; });
            });
    if (!newer) {
        form->addRow(tr("Machine"), machineBox);
    } else {
        // The project keeps its copy (so it opens anywhere) until the user takes the library's:
        // Update, beside the list.
        const machine::Machine* own = project.findMachine(newer->id);
        const int had = own ? own->revision : 0;
        auto* row = new QWidget;
        auto* rowLayout = fieldRow(row);
        rowLayout->addWidget(machineBox, 1);
        auto* update = new QPushButton(tr("Update"));
        update->setObjectName(QStringLiteral("setupMachineUpdate"));
        update->setToolTip(tr("Replace this project's copy of %1 with the machine library's, "
                              "for every setup of the project that uses it (Undo puts it back)")
                               .arg(qs(newer->name)));
        rowLayout->addWidget(update);
        form->addRow(tr("Machine"), row);
        auto* hint = new QLabel(
            newer->revision > had
                ? tr("The machine library has a newer %1: revision %2, this project's is %3.")
                      .arg(qs(newer->name))
                      .arg(newer->revision)
                      .arg(had)
                : tr("The machine library's %1 differs from this project's copy (both revision "
                     "%2): its file was changed outside the library.")
                      .arg(qs(newer->name))
                      .arg(had));
        hint->setObjectName(QStringLiteral("setupMachineNewer"));
        hint->setWordWrap(true);
        hint->setStyleSheet(QStringLiteral("color: #c08000"));
        form->addRow(QString(), hint);
        connect(update, &QPushButton::clicked, this, [this, chosen = *newer] {
            commit("Update machine " + chosen.name + " from the library",
                   [&](document::Project& edited) {
                       for (machine::Machine& m : edited.machines) {
                           if (m.id == chosen.id) {
                               m = chosen;
                           }
                       }
                   });
        });
    }
    if (!current) {
        auto* warn = new QLabel(qs(document::machineProblem(project, setup)));
        warn->setWordWrap(true);
        warn->setStyleSheet(QStringLiteral("color: #c0392b;"));
        form->addRow(QString(), warn);
    } else if (const machine::Machine& m = *current; m.isLathe()) {
        // What operations here can ask of the turret: it follows the machine chosen above.
        auto* turret = new QLabel(
            (m.liveTooling
                 ? tr("Live tooling up to %1 rpm, C axis").arg(m.liveMaxSpindle * 60.0, 0, 'f', 0)
                 : tr("No live tooling")) +
            QStringLiteral(", ") + (m.hasYAxis() ? tr("Y axis") : tr("no Y axis")));
        turret->setObjectName(QStringLiteral("setupTurret"));
        turret->setWordWrap(true);
        turret->setToolTip(tr("From the machine (Machine Library). A hole operation with Live "
                              "tool checked needs live tooling, and a hole across the part that "
                              "does not cross its axis needs a Y axis."));
        form->addRow(tr("Turret"), turret);
    }
    if (current && !current->isLathe()) {
        // Where the work sits on the machine (DL-0037): solve, the post and the simulation use it.
        auto* place = new QPushButton(tr("Place on machine..."));
        place->setToolTip(tr("Mount the work on a face, edge or point of the machine (a "
                             "zero-point plate, a rotary table, a faceplate)"));
        connect(place, &QPushButton::clicked, this,
                [this, id] { emit placeOnMachineRequested(id); });
        form->addRow(tr("Placement"), place);
        if (const std::string problem = document::placementProblem(setup, *current);
            !problem.empty()) {
            auto* warn = new QLabel(qs(problem));
            warn->setWordWrap(true);
            warn->setStyleSheet(QStringLiteral("color: #c0392b;"));
            form->addRow(QString(), warn);
        }
    }
    // The usual things first, open, in the order they hang on each other (DL-0103): the part in
    // its stock, the stock in what holds it, and the WCS, which turns without moving either. The
    // rest folds away.
    buildStock(addSection(QStringLiteral("stock"), tr("Stock"), true), setup);
    buildWorkholding(addSection(QStringLiteral("workholding"), tr("Workholding"), true), setup);
    buildWcs(addSection(QStringLiteral("wcs"), tr("WCS"), true), setup);
    if (current && current->isLathe()) {
        buildLatheSupports(
            addSection(QStringLiteral("supports"), tr("Tailstock and supports"), false), setup);
        if (current->lathe) {
            buildTurret(addSection(QStringLiteral("turret"), tr("Turret: tools and blocks"), false),
                        setup, *current);
        }
    }

    // Fixtures: models that hold the part. Milling toolpaths keep the tool and its holder clear
    // of them.
    form = addSection(QStringLiteral("fixtures"),
                      setup.fixtures.empty()
                          ? tr("Fixtures")
                          : tr("Fixtures (%1)").arg(static_cast<int>(setup.fixtures.size())),
                      false);
    const Setup* linkedSource = document::workholdingSource(p, setup);
    if (linkedSource) {
        form->addRow(QString(), linkedNote(*linkedSource));
    }
    for (const auto& m : p.models) {
        if (setup.modelId == m.id ||
            (setup.stock.kind == StockKind::Model && setup.stock.model == m.id)) {
            continue;
        }
        auto* box = new QCheckBox(qs(m.name));
        box->setChecked(std::find(setup.fixtures.begin(), setup.fixtures.end(), m.id) !=
                        setup.fixtures.end());
        box->setToolTip(tr("Toolpaths of this setup keep the tool and its holder clear of it"));
        box->setEnabled(!linkedSource); // the source setup's (DL-0101)
        const Uuid mid = m.id;
        connect(box, &QCheckBox::toggled, this, [edit, mid](bool on) {
            edit(on ? "Add fixture" : "Remove fixture", [&](Setup& s) {
                std::erase(s.fixtures, mid);
                if (on) {
                    s.fixtures.push_back(mid);
                }
            });
        });
        form->addRow(QString(), box);
    }
    auto* fixtureClearance = new LengthSpinBox(setup.fixtureClearance, unit_, 0.0, 1000.0);
    fixtureClearance->setToolTip(
        tr("How close the tool, its shank and its holder may come to the fixtures"));
    connect(fixtureClearance, &LengthSpinBox::mmChanged, this, [edit](double v) {
        edit("Change fixture clearance", [&](Setup& s) { s.fixtureClearance = v; });
    });
    form->addRow(tr("Clearance"), fixtureClearance);

    if (current) {
        buildPost(addSection(QStringLiteral("post"), tr("Post"), false), setup, *current);
    }
}

namespace {

/// The sides of the stock along its X, Y and Z axes: at −axis, at +axis.
constexpr const char* kStockSides[3][2] = {
    {QT_TRANSLATE_NOOP("PropertyPanel", "left"), QT_TRANSLATE_NOOP("PropertyPanel", "right")},
    {QT_TRANSLATE_NOOP("PropertyPanel", "front"), QT_TRANSLATE_NOOP("PropertyPanel", "back")},
    {QT_TRANSLATE_NOOP("PropertyPanel", "bottom"), QT_TRANSLATE_NOOP("PropertyPanel", "top")}};

} // namespace

void PropertyPanel::buildStock(QFormLayout* form, const Setup& setup) {
    using document::StockSize;
    const Project& p = doc_->project();
    const Uuid id = setup.id;
    const document::Stock& stock = setup.stock;
    const char* names[] = {"X", "Y", "Z"};
    // Stock of an earlier file placed in the project frame becomes fixed stock where it is on
    // its first edit, so the rows show (and edit) that.
    const bool legacy = stock.boxCorners || stock.cylinderPlacement;
    const document::Stock shown = legacy ? fixedStock(id, stock.kind).value_or(stock) : stock;
    auto edit = [this, id, legacy](const std::string& label,
                                   std::function<void(document::Stock&)> change) {
        const Setup* now = doc_->project().findSetup(id);
        const auto settled = legacy && now ? fixedStock(id, now->stock.kind) : std::nullopt;
        commit(label, [&](Project& pr) {
            if (Setup* s = pr.findSetup(id)) {
                if (settled) {
                    s->stock = *settled;
                }
                change(s->stock);
            }
        });
    };
    // A new shape or size: fixed stock starts as the stock now, where it is (the bore stays
    // as typed); stock from the part starts centred.
    auto reshape = [this, id](const std::string& label, StockKind kind, StockSize size) {
        const bool sized = kind != StockKind::FromSetup && kind != StockKind::Model;
        const auto seeded = size == StockSize::Fixed && sized ? fixedStock(id, kind) : std::nullopt;
        commit(label, [&](Project& pr) {
            if (Setup* s = pr.findSetup(id)) {
                const bool sizeChanged = s->stock.size != size;
                // Prepared for a dovetail holding: a box's, whatever its size comes from.
                const bool prepared = s->stock.prepared && kind == StockKind::Box;
                if (seeded) {
                    const double bore = s->stock.innerDiameter;
                    s->stock = *seeded;
                    s->stock.innerDiameter = bore;
                } else if (sizeChanged) {
                    // Placed from the part: no offsets (the sides stay for fixed stock again).
                    for (document::StockPosition& at : s->stock.position) {
                        at.offset = 0.0;
                    }
                }
                s->stock.kind = kind;
                s->stock.size = size;
                s->stock.prepared = prepared;
                s->stock.boxCorners.reset();
                s->stock.cylinderPlacement.reset();
            }
        });
    };

    buildStockAxes(form, setup);
    // What the stock's directions are named by: its own axes, or the WCS axes where it lies along
    // them (lathes).
    const QString axesName = setup.stockAxes ? tr("stock") : tr("WCS");
    addHeading(form, tr("Stock settings"));
    auto* shape = new QComboBox;
    shape->setObjectName(QStringLiteral("setupStockShape"));
    shape->addItem(tr("Box"), static_cast<int>(StockKind::Box));
    shape->addItem(tr("Cylinder"), static_cast<int>(StockKind::Cylinder));
    shape->addItem(tr("Tube"), static_cast<int>(StockKind::Tube));
    shape->addItem(tr("Hex bar"), static_cast<int>(StockKind::Hex));
    shape->setItemData(shape->count() - 1, tr("A hexagonal bar, sized across its flats"),
                       Qt::ToolTipRole);
    shape->addItem(tr("From earlier setup"), static_cast<int>(StockKind::FromSetup));
    shape->addItem(tr("From model"), static_cast<int>(StockKind::Model));
    shape->setItemData(shape->count() - 1,
                       tr("A model of the project is the stock (a casting, a forging, a blank), "
                          "where its placement puts it"),
                       Qt::ToolTipRole);
    shape->setCurrentIndex(shape->findData(static_cast<int>(stock.kind)));
    connect(shape, &QComboBox::currentIndexChanged, this, [reshape, shape, size = stock.size] {
        reshape("Change stock shape", static_cast<StockKind>(shape->currentData().toInt()), size);
    });
    form->addRow(tr("Shape"), shape);

    if (stock.kind == StockKind::FromSetup) {
        auto* source = new QComboBox;
        source->addItem(tr("(choose)"));
        for (const auto& other : p.setups) {
            if (other.id == id) {
                break; // only earlier setups
            }
            source->addItem(qs(other.name), qs(other.id.toString()));
        }
        source->setCurrentIndex(
            stock.sourceSetup ? std::max(0, source->findData(qs(stock.sourceSetup->toString())))
                              : 0);
        connect(source, &QComboBox::currentIndexChanged, this, [edit, source] {
            const auto sid = Uuid::parse(ss(source->currentData().toString()));
            edit("Change stock source", [&](document::Stock& st) { st.sourceSetup = sid; });
        });
        form->addRow(tr("Source setup"), source);
        // The clamped unit as the source setup left it (DL-0101): its workholding, jaws and
        // fixtures, where they closed there. The placement and machine stay this setup's.
        auto* same = new QCheckBox(tr("Workholding: same as source setup"));
        same->setObjectName(QStringLiteral("setupSameWorkholding"));
        same->setChecked(stock.workholdingFromSource);
        same->setEnabled(stock.sourceSetup.has_value());
        same->setToolTip(
            tr("Keep the source setup's workholding, jaws and fixtures exactly where they closed "
               "there: the stock, part and workholding stay one clamped unit. The placement and "
               "machine stay this setup's own (they start as the source's), so the unit can move "
               "onto a 4th axis, an angle plate or another angle. Turned off, this setup keeps a "
               "copy to edit"));
        connect(same, &QCheckBox::toggled, this, [edit](bool on) {
            edit(on ? "Keep the source setup's workholding" : "Give the setup its own workholding",
                 [&](document::Stock& st) { st.workholdingFromSource = on; });
        });
        form->addRow(QString(), same);
    } else if (stock.kind == StockKind::Model) {
        // Any model but the part and the fixtures; its placement (on the model's page) puts it.
        auto* model = new QComboBox;
        model->setObjectName(QStringLiteral("stockModel"));
        model->addItem(tr("(choose)"));
        for (const auto& m : p.models) {
            if (m.id == setup.modelId || std::find(setup.fixtures.begin(), setup.fixtures.end(),
                                                   m.id) != setup.fixtures.end()) {
                continue;
            }
            model->addItem(qs(m.name), qs(m.id.toString()));
        }
        model->setCurrentIndex(
            stock.model ? std::max(0, model->findData(qs(stock.model->toString()))) : 0);
        model->setToolTip(tr("The model that is the stock. It is not machined; place it against "
                             "the part on its model page"));
        connect(model, &QComboBox::currentIndexChanged, this, [edit, model] {
            const auto mid = Uuid::parse(ss(model->currentData().toString()));
            edit("Change stock model", [&](document::Stock& st) { st.model = mid; });
        });
        form->addRow(tr("Stock model"), model);
    } else {
        const bool round = stock.kind != StockKind::Box;
        auto* size = new QComboBox;
        size->setObjectName(QStringLiteral("setupStockSize"));
        size->addItem(tr("Fixed"), static_cast<int>(StockSize::Fixed));
        if (setup.modelId || stock.size != StockSize::Fixed) {
            size->addItem(tr("Offset from part"), static_cast<int>(StockSize::OffsetFromPart));
            size->addItem(tr("No additional stock"), static_cast<int>(StockSize::Part));
        }
        size->setCurrentIndex(size->findData(static_cast<int>(stock.size)));
        size->setToolTip(tr("Fixed: typed dimensions. Offset from part: the part's extent plus "
                            "the offsets. No additional stock: the part's extent"));
        connect(size, &QComboBox::currentIndexChanged, this, [reshape, size, kind = stock.kind] {
            reshape("Change stock size", kind, static_cast<StockSize>(size->currentData().toInt()));
        });
        form->addRow(tr("Size"), size);

        if (round) {
            auto* axis = new QComboBox;
            for (int a = 0; a < 3; ++a) {
                axis->addItem(tr("Along %1 %2").arg(axesName, QLatin1String(names[a])), a);
            }
            axis->setCurrentIndex(std::clamp(shown.axis, 0, 2));
            connect(axis, &QComboBox::currentIndexChanged, this, [edit, axis] {
                const int a = axis->currentData().toInt();
                edit("Change stock axis", [&](document::Stock& st) { st.axis = a; });
            });
            form->addRow(tr("Axis"), axis);
        }
        if (stock.kind == StockKind::Hex) {
            // A pair of flats faces one of the two axes across the bar.
            const int along = std::clamp(shown.axis, 0, 2);
            auto* flats = new QComboBox;
            flats->setObjectName(QStringLiteral("setupStockFlats"));
            for (int a = 0; a < 3; ++a) {
                if (a != along) {
                    flats->addItem(tr("Facing %1 %2").arg(axesName, QLatin1String(names[a])), a);
                }
            }
            flats->setCurrentIndex(flats->findData(document::hexFlatsAxis(shown)));
            flats->setToolTip(tr("The %1 axis a pair of the bar's flats faces (for example the "
                                 "direction a vise closes in)")
                                  .arg(axesName));
            connect(flats, &QComboBox::currentIndexChanged, this, [edit, flats] {
                const int a = flats->currentData().toInt();
                edit("Change stock flats", [&](document::Stock& st) { st.flats = a; });
            });
            form->addRow(tr("Flats"), flats);
        }

        auto stockLength = [&](const QString& label, double value, double min, auto setter) {
            auto* spin = new LengthSpinBox(value, unit_, min);
            connect(spin, &LengthSpinBox::mmChanged, this, [edit, setter](double v) {
                edit("Edit stock", [&](document::Stock& st) { setter(st, v); });
            });
            form->addRow(label, spin);
            return spin;
        };
        if (stock.size == StockSize::Fixed && !round) {
            const char* sizeNames[] = {QT_TR_NOOP("Width (X)"), QT_TR_NOOP("Length (Y)"),
                                       QT_TR_NOOP("Height (Z)")};
            for (int a = 0; a < 3; ++a) {
                stockLength(tr(sizeNames[a]), shown.boxSize[a], 0.0,
                            [a](document::Stock& st, double v) { st.boxSize[a] = v; })
                    ->setToolTip(
                        tr("The stock's size along %1 %2").arg(axesName, QLatin1String(names[a])));
            }
        } else if (stock.size == StockSize::Fixed) {
            const bool hex = stock.kind == StockKind::Hex;
            auto* across = stockLength(hex ? tr("Across flats") : tr("Diameter"), shown.diameter,
                                       0.0, [](document::Stock& st, double v) { st.diameter = v; });
            if (hex) {
                across->setToolTip(tr("The bar's size across its flats (its nominal size)"));
            }
            stockLength(tr("Length"), shown.length, 0.0, [](document::Stock& st, double v) {
                st.length = v;
            })->setToolTip(tr("The stock's length along its axis"));
        }
        if (stock.kind == StockKind::Tube) {
            stockLength(tr("Inner diameter"), shown.innerDiameter, 0.0,
                        [](document::Stock& st, double v) { st.innerDiameter = v; })
                ->setToolTip(tr("The diameter of the tube's bore"));
        }
        if (stock.size == StockSize::OffsetFromPart) {
            // Across the stock, then at its ends: along Z (and for a box) top and bottom.
            const int along = round ? std::clamp(shown.axis, 0, 2) : 2;
            const QString axisName = QLatin1String(names[along]);
            stockLength(tr("Side offset"), stock.offsetSide, 0.0,
                        [](document::Stock& st, double v) { st.offsetSide = v; })
                ->setToolTip(
                    stock.kind == StockKind::Hex
                        ? tr("Added to the part's extent from the stock's axis towards "
                             "each flat")
                    : round ? tr("Added to the part's radius about the stock's axis")
                            : tr("Added to the part in %1 X and Y on every side").arg(axesName));
            stockLength(along == 2 ? tr("Top offset") : tr("End offset +%1").arg(axisName),
                        stock.offsetTop, 0.0,
                        [](document::Stock& st, double v) { st.offsetTop = v; })
                ->setToolTip(tr("Added to the part at its %2 +%1 end").arg(axisName, axesName));
            stockLength(along == 2 ? tr("Bottom offset") : tr("End offset −%1").arg(axisName),
                        stock.offsetBottom, 0.0,
                        [](document::Stock& st, double v) { st.offsetBottom = v; })
                ->setToolTip(tr("Added to the part at its %2 −%1 end").arg(axisName, axesName));
            stockLength(tr("Round up to"), stock.roundTo, 0.0,
                        [](document::Stock& st, double v) { st.roundTo = v; })
                ->setToolTip(stock.kind == StockKind::Hex
                                 ? tr("Rounds the stock's size across flats and its length up "
                                      "to a multiple of this value; 0 = no rounding")
                             : round ? tr("Rounds the stock's diameter and length up to a multiple "
                                          "of this value; 0 = no rounding")
                                     : tr("Rounds the stock's sizes up to a multiple of this value "
                                          "(for example 1.11 to 1.25 with 0.25); the extra goes to "
                                          "both sides in X and Y and to the top. 0 = no rounding"));
        }
        // A box held by a dovetail: prepared for it, the tenon and slots already machined
        // (DL-0113). Shown while set whatever holds it, so it can be turned off.
        const document::WorkholdingTemplate* held =
            setup.workholding ? p.findWorkholding(setup.workholding->templateId) : nullptr;
        const document::StockHolding* holding =
            !held ? nullptr
            : setup.workholding->holding.empty()
                ? (held->holdings.empty() ? nullptr : &held->holdings.front())
                : held->findHolding(setup.workholding->holding);
        if (!round &&
            (stock.prepared || (holding && holding->kind == document::HoldingKind::Dovetail))) {
            auto* prepared = new QCheckBox(tr("Prepared for the dovetail"));
            prepared->setObjectName(QStringLiteral("setupStockPrepared"));
            prepared->setChecked(stock.prepared);
            prepared->setToolTip(
                tr("The stock comes with the tenon and the locating slots the setup's dovetail "
                   "holding asks for, already machined on the side the fixture is on. The "
                   "stock's size is the block's before that, the tenon included. The simulation "
                   "starts from this stock"));
            connect(prepared, &QCheckBox::toggled, this, [edit](bool on) {
                edit(on ? "Stock prepared for the dovetail" : "Stock not prepared",
                     [&](document::Stock& st) { st.prepared = on; });
            });
            form->addRow(QString(), prepared);
        }
        buildStockPosition(form, setup, shown, edit);
    }

    if (const auto resolved = doc_->stockShape(id)) {
        const Vec3 extent = resolved->kind == document::StockShape::Kind::Box
                                ? resolved->box.size()
                                : resolved->bounds().size();
        // What the settings above come to: figures, not fields.
        auto* result = new ResultBox(tr("Resulting stock"));
        auto* sizeLabel = new QLabel(QStringLiteral("%1 × %2 × %3")
                                         .arg(formatLength(extent.x(), unit_, false),
                                              formatLength(extent.y(), unit_, false),
                                              formatLength(extent.z(), unit_)));
        sizeLabel->setObjectName(QStringLiteral("setupStockSizeResult"));
        sizeLabel->setToolTip(tr("The stock's size along %1 X, Y and Z").arg(axesName));
        result->add(tr("Size"), sizeLabel);
        form->addRow(result);
        if (const auto& blank = resolved->prepared) {
            // What the dovetail holding asks of the stock, or why it cannot be made on it.
            const document::DovetailTenon& t = blank->tenon;
            const auto degrees = [](double a) {
                return QString::number(a * 180.0 / std::numbers::pi, 'g', 4) + QStringLiteral("°");
            };
            auto* tenon = new QLabel(blank->problem.empty()
                                         ? tr("%1 wide, %2 deep, %3 and %4; %n locating slot(s)",
                                              nullptr, static_cast<int>(t.slotOffsets.size()))
                                               .arg(formatLength(t.width, unit_),
                                                    formatLength(t.depth, unit_), degrees(t.angleA),
                                                    degrees(t.angleB))
                                         : tr("The stock cannot be prepared for the dovetail: %1.")
                                               .arg(qs(blank->problem)));
            tenon->setObjectName(QStringLiteral("setupStockTenon"));
            tenon->setWordWrap(true);
            if (!blank->problem.empty()) {
                tenon->setStyleSheet(QStringLiteral("color: #c0392b;"));
            }
            result->add(tr("Tenon"), tenon);
            // On the setup whose box it is: stock taken from an earlier setup is that
            // setup's stock as cut, which the blank's values do not describe.
            if (blank->problem.empty() && setup.stock.kind == document::StockKind::Box) {
                // The prepared stock as a model: the part of the job that prepares it (DL-0113).
                auto* asModel = new QPushButton(tr("Add as a Model"));
                asModel->setObjectName(QStringLiteral("setupStockAsModel"));
                asModel->setToolTip(
                    tr("Adds the prepared stock to the project as a model, where the stock is: "
                       "the part of the job that cuts the tenon and the locating slots. Its "
                       "sizes are changed on the model's page"));
                connect(asModel, &QPushButton::clicked, this, [this, id] {
                    if (!doc_) {
                        return;
                    }
                    try {
                        (void)document::commands::run(*doc_, "model.add_dovetail_blank",
                                                      Json{{"setup", id.toString()}},
                                                      "Add dovetail blank");
                    } catch (const Error& e) {
                        QMessageBox::warning(this, tr("Dovetail blank"),
                                             QString::fromUtf8(e.what()));
                    }
                });
                form->addRow(QString(), asModel);
            }
        }
        // Where the part ends up: the stock beyond the part's box on each side.
        const auto around = document::stockAroundPart(
            p, setup,
            [this](const Uuid& m, const Mat3& axes) { return doc_->modelBounds(m, axes); },
            [this](const Uuid& m, const Vec3& point, const Vec3& direction) {
                return doc_->modelRadius(m, point, direction);
            },
            [this](const Uuid& m, const Vec3& point, const Vec3& direction) {
                return doc_->modelReach(m, point, direction);
            });
        for (int a = 0; around && a < 3; ++a) {
            const auto [below, above] = (*around)[static_cast<std::size_t>(a)];
            auto* label = new QLabel(tr("%1 %2 · %3 %4")
                                         .arg(formatLength(below, unit_), tr(kStockSides[a][0]),
                                              formatLength(above, unit_), tr(kStockSides[a][1])));
            label->setObjectName(QStringLiteral("setupStockAround") + QLatin1String(names[a]));
            label->setToolTip(tr("The stock beyond the part's box along %2 %1, at each side "
                                 "(negative: the part sticks out)")
                                  .arg(QLatin1String(names[a]), axesName));
            result->add(tr("Beyond part %1").arg(QLatin1String(names[a])), label);
        }
    } else {
        auto* warn = new QLabel(
            stock.kind == StockKind::Tube
                ? tr("Stock cannot be resolved with these settings: the tube's inner diameter "
                     "must be above 0 and smaller than its outer diameter.")
            : stock.kind == StockKind::Model
                ? tr("Choose the model that is the stock (not the part, not a fixture).")
                : tr("Stock cannot be resolved with these settings."));
        warn->setWordWrap(true);
        warn->setStyleSheet(QStringLiteral("color: #c0392b;"));
        form->addRow(QString(), warn);
    }
}

void PropertyPanel::buildStockPosition(QFormLayout* form, const Setup& setup,
                                       const document::Stock& shown, const StockEdit& edit) {
    using document::StockPositionUse;
    using document::StockSide;
    const Uuid id = setup.id;
    const char* names[] = {"X", "Y", "Z"};
    const QString axesName = setup.stockAxes ? tr("stock") : tr("WCS");
    for (int a = 0; a < 3; ++a) {
        const auto use = document::stockPositionUse(shown, a);
        if (use == StockPositionUse::None) {
            continue;
        }
        const QString axis = QLatin1String(names[a]);
        const document::StockPosition at = shown.position[static_cast<std::size_t>(a)];
        auto* offset = new LengthSpinBox(at.offset, unit_, -100000.0);
        offset->setObjectName(QStringLiteral("setupStockOffset") + axis);
        connect(offset, &LengthSpinBox::mmChanged, this, [edit, a](double v) {
            edit("Move stock",
                 [&](document::Stock& st) { st.position[static_cast<std::size_t>(a)].offset = v; });
        });
        if (use == StockPositionUse::Shift) {
            // Moved from where it is placed, by a file of an earlier version ("Base X"): shown
            // until it is 0, so nothing moves the stock unseen.
            offset->setToolTip(tr("Moves the stock along %2 %1 from where it is placed (from "
                                  "an earlier version's Base %1). Set it to 0 to remove it")
                                   .arg(axis, axesName));
            form->addRow(tr("Moved along %1").arg(axis), offset);
            continue;
        }
        const QString low = tr(kStockSides[a][0]);
        const QString high = tr(kStockSides[a][1]);
        auto* from = new QComboBox;
        from->setObjectName(QStringLiteral("setupStockFrom") + axis);
        from->addItem(tr("Centre"), static_cast<int>(StockSide::Centre));
        from->addItem(tr("From %1 (−%2)").arg(low, axis), static_cast<int>(StockSide::Min));
        from->addItem(tr("From %1 (+%2)").arg(high, axis), static_cast<int>(StockSide::Max));
        from->setCurrentIndex(from->findData(static_cast<int>(at.side)));
        from->setToolTip(tr("What the stock is placed from along %4 %1: its middle on the "
                            "part's, or its %2 or %3 side from the part's")
                             .arg(axis, low, high, axesName));
        // Another reference keeps the stock where it is: the offset is measured again.
        connect(from, &QComboBox::currentIndexChanged, this, [this, edit, from, id, a] {
            const auto side = static_cast<StockSide>(from->currentData().toInt());
            const auto boxes = sizedBox(id);
            edit("Change stock position", [&](document::Stock& st) {
                auto& to = st.position[static_cast<std::size_t>(a)];
                to = boxes ? document::stockPositionFrom(side, boxes->first.min[a],
                                                         boxes->first.max[a], boxes->second, a)
                           : document::StockPosition{side, 0.0};
            });
        });
        switch (at.side) {
        case StockSide::Centre:
            offset->setToolTip(tr("Moves the stock's middle along %2 +%1 from the part's "
                                  "middle (0 = centred)")
                                   .arg(axis, axesName));
            break;
        case StockSide::Min:
        case StockSide::Max: {
            const QString side = at.side == StockSide::Min ? low : high;
            offset->setToolTip(tr("From the part's %1 side out to the stock's %1 side (0 = "
                                  "flush; negative: the part sticks out)")
                                   .arg(side));
            break;
        }
        }
        auto* row = new QWidget;
        auto* line = fieldRow(row);
        line->addWidget(from, 1);
        line->addWidget(offset, 1);
        const bool round = shown.kind != StockKind::Box;
        form->addRow(round ? tr("Position along %1").arg(axis) : tr("Position %1").arg(axis), row);
    }
}

std::optional<document::Stock> PropertyPanel::fixedStock(const Uuid& setupId,
                                                         document::StockKind kind) const {
    const Setup* s = doc_ ? doc_->project().findSetup(setupId) : nullptr;
    const auto shape = s ? doc_->stockShape(setupId) : std::nullopt;
    const auto sized = s ? sizedBox(setupId) : std::nullopt;
    if (!shape || !sized) {
        return std::nullopt;
    }
    document::Stock out = s->stock;
    out.kind = kind;
    out.size = document::StockSize::Fixed;
    out.boxCorners.reset();
    out.cylinderPlacement.reset();
    const auto& [box, part] = *sized;
    const Vec3 size = box.size();
    const bool round = kind != document::StockKind::Box;
    if (!round) {
        out.boxSize = size;
    } else {
        const Mat3 axes = document::stockAxesOf(*s);
        if (shape->kind == document::StockShape::Kind::Cylinder ||
            shape->kind == document::StockShape::Kind::Hex) {
            // The same bar on the nearest of the stock's axes, of the same nominal size (a hex's
            // across flats is a round bar's diameter and the other way round).
            (axes.transpose() * shape->axis).cwiseAbs().maxCoeff(&out.axis);
            out.diameter = shape->diameter;
            out.length = shape->length;
        } else {
            // Round stock around the box: its corners on the circle (a hex: around that circle).
            const int k = std::clamp(out.axis, 0, 2);
            out.diameter = std::hypot(size[(k + 1) % 3], size[(k + 2) % 3]);
            out.length = size[k];
        }
    }
    // Where it is, from the same sides as before. Across a bar's axis there is no side: a bar
    // stays where it is, a box becoming one is centred on the part.
    const bool wasRound = shape->kind == document::StockShape::Kind::Cylinder ||
                          shape->kind == document::StockShape::Kind::Hex;
    for (int a = 0; a < 3; ++a) {
        const auto i = static_cast<std::size_t>(a);
        if (round && a != out.axis) {
            out.position[i] = wasRound
                                  ? document::stockPositionFrom(document::StockSide::Centre,
                                                                box.min[a], box.max[a], part, a)
                                  : document::StockPosition{};
        } else {
            out.position[i] = document::stockPositionFrom(s->stock.position[i].side, box.min[a],
                                                          box.max[a], part, a);
        }
    }
    return out;
}

void PropertyPanel::buildLatheSupports(QFormLayout* form, const document::Setup& setup) {
    const Uuid id = setup.id;
    auto edit = [this, id](const char* what, auto change) {
        commit(what, [&](document::Project& p) {
            if (document::Setup* s = p.findSetup(id)) {
                change(*s);
            }
        });
    };
    const auto spin = [&](double value, double lo, double hi, const QString& label,
                          const QString& tip, auto set) {
        auto* box = new LengthSpinBox(value, unit_, lo, hi);
        box->setToolTip(tip);
        connect(box, &LengthSpinBox::mmChanged, this, [edit, set](double v) {
            edit("Change lathe support", [&](document::Setup& s) { set(s, v); });
        });
        form->addRow(label, box);
    };

    auto* tailstock = new QCheckBox(tr("Tailstock"));
    tailstock->setChecked(setup.tailstock.has_value());
    tailstock->setToolTip(tr("A centre on the spindle axis, kept clear of like a fixture. It stays "
                             "in for the whole setup: to face and centre drill first, do that in "
                             "a setup before it, and continue that setup's stock here."));
    connect(tailstock, &QCheckBox::toggled, this, [edit](bool on) {
        edit("Tailstock", [&](document::Setup& s) {
            s.tailstock = on ? std::make_optional(document::LatheTailstock{}) : std::nullopt;
        });
    });
    form->addRow(QString(), tailstock);
    if (const auto& t = setup.tailstock) {
        // The centre fitted: a model from the library, or a plain cone of these sizes.
        // Only what fits the machine's quill is offered; one already fitted stays, said.
        const machine::Machine* onMachine = document::findMachineFor(doc_->project(), setup);
        const auto fits = [&](const document::LatheFitting& f) {
            return !onMachine || !document::mountMismatch(f, *onMachine);
        };
        std::vector<document::FittingPackage> centres;
        int notFitting = 0;
        for (document::FittingPackage& pkg : LatheFittingLibrary::load()) {
            const document::LatheFitting* own = doc_->project().findFitting(pkg.fitting.id);
            if (pkg.fitting.kind == document::LatheFitting::Kind::Centre &&
                (!own || *own != pkg.fitting)) {
                if (fits(pkg.fitting)) {
                    centres.push_back(std::move(pkg));
                } else {
                    ++notFitting;
                }
            }
        }
        auto* centreBox = new QComboBox;
        centreBox->setObjectName(QStringLiteral("setupTailstockCentre"));
        centreBox->setToolTip(
            tr("The centre in the quill, such as a live centre, shown and checked "
               "as its model. Its tip goes at the point above, and the quill "
               "starts where it seats."));
        centreBox->addItem(tr("Plain cone"));
        for (const document::LatheFitting& f : doc_->project().fittings) {
            const bool fitted = t->centre && *t->centre == f.id;
            if (f.kind == document::LatheFitting::Kind::Centre && (fits(f) || fitted)) {
                centreBox->addItem(fits(f) ? qs(f.name)
                                           : tr("%1 (does not fit this machine)").arg(qs(f.name)),
                                   qs(f.id.toString()));
                if (fitted) {
                    centreBox->setCurrentIndex(centreBox->count() - 1);
                }
            } else if (f.kind == document::LatheFitting::Kind::Centre) {
                ++notFitting;
            }
        }
        if (!centres.empty()) {
            addListHeading(centreBox, tr("In your library"));
        }
        for (const document::FittingPackage& pkg : centres) {
            centreBox->addItem(qs(pkg.fitting.name), qs(pkg.fitting.id.toString()));
            centreBox->setItemData(centreBox->count() - 1,
                                   tr("%1\nIn your library: copied into the project when chosen")
                                       .arg(qs(pkg.fitting.name)),
                                   Qt::ToolTipRole);
        }
        if (notFitting > 0 && onMachine && onMachine->lathe && onMachine->lathe->tailstock) {
            centreBox->insertSeparator(centreBox->count());
            centreBox->addItem(tr("(%n more that do not fit)", nullptr, notFitting));
            centreBox->setItemData(
                centreBox->count() - 1,
                tr("%n more centres that do not fit a quill taking %1", nullptr, notFitting)
                    .arg(qs(onMachine->lathe->tailstock->quillInterface)),
                Qt::ToolTipRole);
            centreBox->setItemData(centreBox->count() - 1, 0, Qt::UserRole - 1); // disabled
        }
        centreBox->insertSeparator(centreBox->count());
        centreBox->addItem(tr("Manage centres..."), QStringLiteral("manage"));
        connect(centreBox, &QComboBox::activated, this, [this, id, centreBox, centres](int i) {
            const QString itemText = centreBox->itemData(i).toString();
            if (itemText == QLatin1String("manage")) {
                // Once the list is done with its signal: the library rebuilds this page.
                QTimer::singleShot(0, this, [this] { emit manageFittingsRequested(); });
                return;
            }
            const auto chosen = Uuid::parse(ss(itemText));
            std::optional<document::LatheFitting> taken;
            if (chosen) {
                const auto it = std::find_if(
                    centres.begin(), centres.end(),
                    [&](const document::FittingPackage& pkg) { return pkg.fitting.id == *chosen; });
                if (it != centres.end()) {
                    try {
                        doc_->keepFittingFile(*it);
                    } catch (const Error& e) {
                        QMessageBox::warning(this, tr("Tailstock"), QString::fromUtf8(e.what()));
                        return;
                    }
                    taken = it->fitting;
                }
            }
            commit("Change the tailstock's centre", [&](Project& p) {
                putFitting(p, taken);
                if (Setup* st = p.findSetup(id); st && st->tailstock) {
                    st->tailstock->centre = chosen;
                }
            });
        });
        form->addRow(tr("Centre fitted"), centreBox);
        spin(t->tipZ, -100000.0, 100000.0, tr("Centre's point at Z"),
             tr("In the setup's WCS: where the point sits in the part's centre hole"),
             [](document::Setup& s, double v) { s.tailstock->tipZ = v; });
        if (!t->centre) {
            spin(t->centreDiameter, 0.01, 10000.0, tr("Centre diameter"), QString(),
                 [](document::Setup& s, double v) { s.tailstock->centreDiameter = v; });
        }
        spin(t->quillDiameter, 0.01, 10000.0, tr("Quill diameter"), QString(),
             [](document::Setup& s, double v) { s.tailstock->quillDiameter = v; });
        spin(t->quillLength, 0.01, 10000.0, tr("Quill length"),
             onMachine && onMachine->lathe && onMachine->lathe->tailstock &&
                     onMachine->lathe->tailstock->quillTravel > 0.0
                 ? tr("How far the quill is out of the tailstock. Machine '%1''s quill goes "
                      "out %2 mm at most.")
                       .arg(qs(onMachine->name))
                       .arg(onMachine->lathe->tailstock->quillTravel)
                 : tr("How far the quill is out of the tailstock"),
             [](document::Setup& s, double v) { s.tailstock->quillLength = v; });
        // Out further than the machine's quill goes: said, never shortened.
        if (const auto why =
                onMachine ? document::quillBeyondTravel(setup, *onMachine) : std::nullopt) {
            auto* warn = new QLabel(qs(*why));
            warn->setObjectName(QStringLiteral("setupQuillBeyondTravel"));
            warn->setWordWrap(true);
            warn->setStyleSheet(QStringLiteral("color: #c0392b;"));
            form->addRow(QString(), warn);
        }
    }
    auto* steady = new QCheckBox(tr("Steady rest"));
    steady->setChecked(setup.steadyRest.has_value());
    steady->setToolTip(tr("Jaws around the work at one height, kept clear of like a fixture: "
                          "passes stop in front of it. What lies behind it is for another setup "
                          "or Z range."));
    connect(steady, &QCheckBox::toggled, this, [edit](bool on) {
        edit("Steady rest", [&](document::Setup& s) {
            s.steadyRest = on ? std::make_optional(document::LatheSteadyRest{}) : std::nullopt;
        });
    });
    form->addRow(QString(), steady);
    if (const auto& r = setup.steadyRest) {
        spin(r->z, -100000.0, 100000.0, tr("At Z"),
             tr("The middle of its jaws, in the setup's WCS"),
             [](document::Setup& s, double v) { s.steadyRest->z = v; });
        spin(r->width, 0.01, 10000.0, tr("Width"), tr("Of its jaws, along Z"),
             [](document::Setup& s, double v) { s.steadyRest->width = v; });
        auto* grip = new LengthSpinBox(r->gripDiameter, unit_, 0.0, 10000.0);
        grip->setSpecialValueText(tr("Stock diameter"));
        grip->setToolTip(tr("The diameter its jaws close on"));
        connect(grip, &LengthSpinBox::mmChanged, this, [edit](double v) {
            edit("Change lathe support",
                 [&](document::Setup& s) { s.steadyRest->gripDiameter = v; });
        });
        form->addRow(tr("Grips"), grip);
        spin(r->outerDiameter, 0.01, 10000.0, tr("Outer diameter"), QString(),
             [](document::Setup& s, double v) { s.steadyRest->outerDiameter = v; });
    }
}

QLabel* PropertyPanel::linkedNote(const Setup& source) {
    auto* note = new QLabel(tr("From setup '%1'").arg(qs(source.name)));
    note->setToolTip(tr("Stock: Workholding same as source setup. Set up... opens them in setup "
                        "'%1'; turn that off to edit a copy here.")
                         .arg(qs(source.name)));
    note->setObjectName(QStringLiteral("setupWorkholdingLinked"));
    note->setWordWrap(true);
    return note;
}

QWidget* PropertyPanel::setUpRow(const QString& name, const QString& objectName,
                                 const Uuid& setupId) {
    auto* row = new QWidget;
    auto* layout = fieldRow(row);
    auto* label = new QLabel(name);
    label->setObjectName(objectName);
    label->setWordWrap(true);
    auto* button = new QPushButton(tr("Set up..."));
    button->setObjectName(objectName + QStringLiteral("SetUp"));
    button->setProperty("keepWidth", true); // beside the name, its text's width
    button->setToolTip(tr("Choose what holds the stock and its jaws, from the project or the "
                          "library, and see what the project has copied in"));
    connect(button, &QPushButton::clicked, this,
            [this, setupId] { emit workholdingSetupRequested(setupId); });
    layout->addWidget(label, 1);
    layout->addWidget(button);
    return row;
}

void PropertyPanel::buildWorkholding(QFormLayout* form, const Setup& setup) {
    const Project& p = doc_->project();
    // What holds the stock, its jaws and how it holds it are set in the workholding dialog
    // (WorkholdingSetupDialog); the page names them, and says what is wrong.
    const document::WorkholdingTemplate* t =
        setup.workholding ? p.findWorkholding(setup.workholding->templateId) : nullptr;
    QWidget* row =
        setUpRow(t ? qs(t->name) : tr("(none)"), QStringLiteral("setupWorkholdingName"), setup.id);
    form->addRow(tr("Workholding"), row);
    // Kept from the source setup (DL-0101): shown, and Set up... opens the source's.
    if (const Setup* source = document::workholdingSource(p, setup)) {
        if (auto* button = row->findChild<QPushButton*>()) {
            button->setToolTip(tr("Set up the workholding of setup '%1', which this setup keeps")
                                   .arg(qs(source->name)));
        }
        form->addRow(QString(), linkedNote(*source));
    }
    if (!setup.workholding) {
        return;
    }
    const document::SetupWorkholding& w = *setup.workholding;
    const document::WorkholdingTemplate* set = w.jawSet ? p.findWorkholding(*w.jawSet) : nullptr;
    if (t && t->jawMount) {
        auto* jaws = new QLabel(set ? jawEntryName(*set, w.jawOption) : tr("(none chosen)"));
        jaws->setObjectName(QStringLiteral("setupJawSetName"));
        form->addRow(tr("Jaws"), jaws);
    }
    // Why the workholding cannot hold the stock this way, or what to look out for: said once.
    // Stock beyond its reach is drawn with the jaws as far as they go.
    const auto problem = [form](const QString& text) {
        auto* label = new QLabel(text.isEmpty() ? text : text.left(1).toUpper() + text.mid(1));
        label->setObjectName(QStringLiteral("setupWorkholdingProblem"));
        label->setWordWrap(true);
        label->setStyleSheet(QStringLiteral("color: #c0392b;"));
        form->addRow(QString(), label);
    };
    try {
        if (const auto pose = document::shownWorkholdingPose(*doc_, setup)) {
            if (pose->outOfReach) {
                problem(qs(document::reachMessage(*pose->outOfReach, unit_)) + QLatin1Char('.'));
            } else if (!pose->refusal.empty()) {
                problem(qs(pose->refusal) + QLatin1Char('.'));
            } else if (t && t->jawMount && !set) {
                problem(tr("No jaws chosen for the chuck: Set up... chooses them."));
            }
            if (!pose->warnings.empty()) {
                QStringList lines;
                for (const auto& warning : pose->warnings) {
                    lines << qs(warning);
                }
                auto* warn = new QLabel(lines.join(QLatin1Char('\n')));
                warn->setWordWrap(true);
                warn->setStyleSheet(QStringLiteral("color: #c08000"));
                form->addRow(QString(), warn);
            }
        }
    } catch (const Error& e) {
        problem(QString::fromUtf8(e.what()));
    }
    // The library's copy of the chuck or its jaw set changed since the project took it: the
    // dialog updates it (the project's may hold the stock where the library's would not).
    QStringList newer;
    for (const auto& entry : WorkholdingLibrary::load()) {
        const document::WorkholdingTemplate& lib = entry.package.workholding;
        const bool used = (t && lib.id == t->id) || (w.jawSet && lib.id == *w.jawSet);
        const document::WorkholdingTemplate* own = p.findWorkholding(lib.id);
        if (used && own && *own != lib) {
            newer << qs(lib.name);
        }
    }
    if (!newer.isEmpty()) {
        auto* hint = new QLabel(tr("The library's %1 differs from this project's copy: Set up... "
                                   "can update it.")
                                    .arg(newer.join(tr(" and "))));
        hint->setObjectName(QStringLiteral("setupWorkholdingNewer"));
        hint->setWordWrap(true);
        hint->setStyleSheet(QStringLiteral("color: #c08000"));
        form->addRow(QString(), hint);
    }
    // Soft jaws are bored by an operation of the setup.
    const bool soft = set && set->jawSet && set->jawSet->kind == document::JawSet::Kind::Soft;
    const bool haveOp =
        std::any_of(setup.operations.begin(), setup.operations.end(),
                    [](const document::Operation& o) { return o.type == "turn_soft_jaws"; });
    if (soft && !haveOp) {
        auto* addOp = new QPushButton(tr("Add the boring operation"));
        addOp->setObjectName(QStringLiteral("setupAddSoftJawOp"));
        addOp->setToolTip(tr("An operation at the start of the setup that bores these jaws to "
                             "their bore: choose its tool and cutting data like any other"));
        const Uuid id = setup.id;
        connect(addOp, &QPushButton::clicked, this, [this, id] {
            commit("Add the soft jaw boring", [&](Project& pr) {
                if (Setup* s = pr.findSetup(id)) {
                    document::Operation op;
                    op.name = ss(tr("Bore soft jaws"));
                    op.type = "turn_soft_jaws";
                    op.parameters = Json::object();
                    s->operations.insert(s->operations.begin(), op);
                }
            });
        });
        form->addRow(QString(), addOp);
    }
}

std::optional<std::pair<geom3d::Aabb3, geom3d::Aabb3>>
PropertyPanel::sizedBox(const Uuid& setupId) const {
    const Setup* s = doc_ ? doc_->project().findSetup(setupId) : nullptr;
    if (!s) {
        return std::nullopt;
    }
    try {
        // Along the stock's axes (DL-0103), as resolveStock places it.
        const Mat3 axes = document::stockAxesOf(*s);
        const geom3d::Aabb3 box =
            document::workBox(*doc_, *s, document::OriginFrom::StockBox, axes);
        geom3d::Aabb3 part; // the project origin without a model
        part.extend(Vec3::Zero());
        if (s->modelId) {
            const auto bounds = doc_->modelBounds(*s->modelId, axes);
            if (!bounds || bounds->isEmpty()) {
                return std::nullopt;
            }
            part = *bounds;
        }
        return std::pair{box, part};
    } catch (const Error&) {
        return std::nullopt;
    }
}

void PropertyPanel::buildStockAxes(QFormLayout* form, const Setup& setup) {
    if (!setup.stockAxes) {
        return; // a lathe's stock lies along its WCS, the spindle axis
    }
    const Uuid id = setup.id;
    auto edit = [this, id](const std::string& label, const document::WcsOrientation& o) {
        commit(label, [&](Project& pr) {
            if (Setup* s = pr.findSetup(id)) {
                try {
                    document::setStockOrientation(*s, o);
                } catch (const Error& e) {
                    emit pickPrompt(QString::fromUtf8(e.what()));
                }
            }
        });
    };
    addHeading(form, tr("Part in the stock"));
    const std::optional<document::WcsOrientation>& from = setup.stockAxes->from;
    auto* mode = new QComboBox;
    mode->setObjectName(QStringLiteral("setupStockAxes"));
    mode->addItem(tr("Part axes"), static_cast<int>(document::OrientationMode::Default));
    mode->addItem(tr("X and Z from picks"), static_cast<int>(document::OrientationMode::XZ));
    mode->addItem(tr("Y and Z from picks"), static_cast<int>(document::OrientationMode::YZ));
    if (!from) {
        // The WCS axes of a file of an earlier version, where the stock lay along the WCS.
        mode->addItem(tr("As set"), -1);
        mode->setCurrentIndex(mode->count() - 1);
    } else {
        mode->setCurrentIndex(mode->findData(static_cast<int>(from->mode)));
    }
    mode->setToolTip(tr("How the part lies in the stock. The stock's X, Y and Z are the part's "
                        "as modelled, or Z from a picked face or edge of the part and X (or Y) "
                        "from another. The stock is sized and placed on the part along them, the "
                        "workholding holds the stock along them, and the WCS points along them "
                        "unless it has picks of its own. Changing them turns the stock and its "
                        "workholding on the part together; they stay as they are on the machine."));
    connect(mode, &QComboBox::currentIndexChanged, this, [edit, mode] {
        const int m = mode->currentData().toInt();
        if (m < 0) {
            return;
        }
        document::WcsOrientation o;
        o.mode = static_cast<document::OrientationMode>(m);
        edit("Change stock axes", o);
    });
    form->addRow(tr("Stock axes"), mode);
    if (!from || from->mode == document::OrientationMode::Default) {
        return;
    }
    const bool alongY = from->mode == document::OrientationMode::YZ;
    const struct {
        const std::optional<document::AxisPick>& pick;
        WcsTarget target;
        QString label;
    } axes[] = {{from->first, WcsTarget::StockFirstAxis, alongY ? tr("Y from") : tr("X from")},
                {from->z, WcsTarget::StockZAxis, tr("Z from")}};
    for (const auto& a : axes) {
        const QString tip = tr("Click a flat or round face, or a straight or circular edge, of "
                               "the part or a fixture model: a face gives its normal (a round "
                               "one its axis), an edge its direction");
        auto* row = fieldRow();
        auto* pick = new QPushButton(tr("Pick"));
        pick->setObjectName(a.target == WcsTarget::StockZAxis
                                ? QStringLiteral("setupStockAxisPickZ")
                                : QStringLiteral("setupStockAxisPickFirst"));
        pick->setCheckable(true);
        pick->setChecked(wcsPick_ && wcsPick_->setup == id && wcsPick_->target == a.target);
        pick->setToolTip(a.pick ? tr("Picked: %1\n%2").arg(qs(a.pick->label), tip) : tip);
        const WcsTarget target = a.target;
        connect(pick, &QPushButton::clicked, this,
                [this, id, target] { startWcsPick(id, target); });
        auto* flip = new QCheckBox(tr("Flip"));
        flip->setObjectName(a.target == WcsTarget::StockZAxis
                                ? QStringLiteral("setupStockAxisFlipZ")
                                : QStringLiteral("setupStockAxisFlipFirst"));
        flip->setChecked(a.pick && a.pick->flip);
        flip->setToolTip(tr("The stock's axis runs the other way: the stock and its workholding "
                            "turn round on the part. Without a pick, the axis keeps its line."));
        connect(flip, &QCheckBox::toggled, this, [this, id, target](bool on) {
            commit("Flip stock axis", [&](Project& pr) {
                Setup* s = pr.findSetup(id);
                if (!s || !s->stockAxes || !s->stockAxes->from) {
                    return;
                }
                try {
                    document::Frame current;
                    const Mat3 now = document::stockAxesOf(*s);
                    current.xAxis = now.col(0);
                    current.zAxis = now.col(2);
                    document::setStockOrientation(
                        *s, document::flipAxis(*s->stockAxes->from,
                                               target == WcsTarget::StockZAxis
                                                   ? document::OrientationAxis::Z
                                                   : document::OrientationAxis::First,
                                               on, current));
                } catch (const Error& e) {
                    emit pickPrompt(QString::fromUtf8(e.what()));
                }
            });
        });
        // A share of the row: the page's buttons take the width they are given (compactPage).
        row->addWidget(pick, 2);
        row->addWidget(flip);
        row->addStretch(3);
        addPickRow(form, a.label, row, a.pick ? qs(a.pick->label) : QString(),
                   a.target == WcsTarget::StockZAxis ? QStringLiteral("setupStockAxisPickedZ")
                                                     : QStringLiteral("setupStockAxisPickedFirst"));
    }
}

void PropertyPanel::buildWcs(QFormLayout* form, const Setup& setup) {
    const Uuid id = setup.id;
    auto edit = [this, id](const std::string& label, std::function<void(Setup&)> change) {
        commit(label, [&](Project& pr) {
            if (Setup* s = pr.findSetup(id)) {
                change(*s);
            }
        });
    };
    auto problemLabel = [form](const QString& text) {
        auto* warn = new QLabel(text);
        warn->setWordWrap(true);
        warn->setStyleSheet(QStringLiteral("color: #c0392b;"));
        form->addRow(QString(), warn);
    };
    // A picked face, edge or vertex: what it is, the pick button and (axes) the flip box.
    auto pickRow = [this, form, id](const QString& label, const QString& picked, WcsTarget target,
                                    const QString& tip) {
        auto* row = fieldRow();
        auto* pick = new QPushButton(tr("Pick"));
        pick->setObjectName(target == WcsTarget::FirstAxis ? QStringLiteral("setupWcsPickFirst")
                            : target == WcsTarget::ZAxis   ? QStringLiteral("setupWcsPickZ")
                                                           : QStringLiteral("setupWcsPickOrigin"));
        pick->setCheckable(true);
        pick->setChecked(wcsPick_ && wcsPick_->setup == id && wcsPick_->target == target);
        pick->setToolTip(picked.isEmpty() ? tip : tr("Picked: %1\n%2").arg(picked, tip));
        connect(pick, &QPushButton::clicked, this,
                [this, id, target] { startWcsPick(id, target); });
        // A share of the row: the page's buttons take the width they are given (compactPage).
        row->addWidget(pick, 2);
        row->addStretch(3);
        addPickRow(form, label, row, picked,
                   target == WcsTarget::FirstAxis ? QStringLiteral("setupWcsPickedFirst")
                   : target == WcsTarget::ZAxis   ? QStringLiteral("setupWcsPickedZ")
                                                  : QStringLiteral("setupWcsPickedOrigin"));
        return row;
    };

    // -- The work offset the WCS is on the machine, as the setup's post writes them, as many as
    // it declares and the machine has.
    addWorkOffsetRows(form, doc_->project(), setup, setup.workOffset, false, [edit](int n) {
        edit("Change work offset", [&](Setup& s) { s.workOffset = n; });
    });

    // -- The WCS axes: the stock's (the part's own on a lathe), or Z and X (or Y) from picked
    // faces and edges. Only the WCS turns (DL-0103).
    addHeading(form, tr("WCS axes"));
    const bool ownAxes = (setup.wcs.zAxis.normalized() - Vec3::UnitZ()).norm() < 1e-9 &&
                         (setup.wcs.xAxis.normalized() - Vec3::UnitX()).norm() < 1e-9;
    const document::WcsOrientation orientation =
        setup.orientation.value_or(document::WcsOrientation{});
    auto* mode = new QComboBox;
    mode->setObjectName(QStringLiteral("setupWcsAxes"));
    mode->addItem(setup.stockAxes ? tr("Stock axes") : tr("Part axes"),
                  static_cast<int>(document::OrientationMode::Default));
    mode->addItem(tr("X and Z from picks"), static_cast<int>(document::OrientationMode::XZ));
    mode->addItem(tr("Y and Z from picks"), static_cast<int>(document::OrientationMode::YZ));
    if (!setup.orientation && !ownAxes) {
        mode->addItem(tr("As set (earlier version)"), -1);
        mode->setCurrentIndex(mode->count() - 1);
    } else {
        mode->setCurrentIndex(mode->findData(static_cast<int>(orientation.mode)));
    }
    mode->setToolTip(
        setup.stockAxes
            ? tr("Where the WCS axes point: along the stock's axes (Stock axes, under Stock), or "
                 "Z from a picked face or edge and X (or Y) from another, square to Z. Only the "
                 "WCS turns: the part, the stock, the workholding and their place on the machine "
                 "stay as they are.")
            : tr("The WCS axes: the part's as modelled, or Z from a picked face or edge and X (or "
                 "Y) from another, square to Z. Pick on the part or a fixture."));
    connect(mode, &QComboBox::currentIndexChanged, this, [this, edit, mode] {
        const int m = mode->currentData().toInt();
        if (m < 0) {
            return;
        }
        edit("Change part orientation", [&](Setup& s) {
            document::WcsOrientation o;
            o.mode = static_cast<document::OrientationMode>(m);
            try {
                document::setOrientation(s, o);
            } catch (const Error& e) {
                emit pickPrompt(QString::fromUtf8(e.what()));
            }
        });
    });
    form->addRow(tr("Orientation"), mode);
    if (setup.orientation && orientation.mode != document::OrientationMode::Default) {
        const bool alongY = orientation.mode == document::OrientationMode::YZ;
        const struct {
            const std::optional<document::AxisPick>& pick;
            WcsTarget target;
            QString label;
        } axes[] = {{orientation.first, WcsTarget::FirstAxis, alongY ? tr("Y from") : tr("X from")},
                    {orientation.z, WcsTarget::ZAxis, tr("Z from")}};
        for (const auto& a : axes) {
            QHBoxLayout* row =
                pickRow(a.label, a.pick ? qs(a.pick->label) : QString(), a.target,
                        tr("Click a flat or round face, or a straight or circular edge, of the "
                           "part or a fixture: a face gives its normal (a round one its axis), an "
                           "edge its direction"));
            auto* flip = new QCheckBox(tr("Flip"));
            flip->setObjectName(a.target == WcsTarget::ZAxis ? QStringLiteral("setupWcsFlipZ")
                                                             : QStringLiteral("setupWcsFlipFirst"));
            flip->setChecked(a.pick && a.pick->flip);
            flip->setToolTip(tr("The WCS axis runs the other way. Nothing else moves. Without a "
                                "pick, the axis keeps its line."));
            const WcsTarget target = a.target;
            connect(flip, &QCheckBox::toggled, this, [this, edit, target](bool on) {
                edit("Flip WCS axis", [&](Setup& s) {
                    if (!s.orientation) {
                        return;
                    }
                    try {
                        document::setOrientation(
                            s, document::flipAxis(*s.orientation,
                                                  target == WcsTarget::ZAxis
                                                      ? document::OrientationAxis::Z
                                                      : document::OrientationAxis::First,
                                                  on, s.wcs));
                    } catch (const Error& e) {
                        emit pickPrompt(QString::fromUtf8(e.what()));
                    }
                });
            });
            row->insertWidget(1, flip);
        }
    }

    // -- Origin: a point of the stock's, the part's or the fixtures' box, or a picked point,
    // moved by an offset along the WCS axes; kept there when the stock or the fixtures change.
    addHeading(form, tr("WCS origin"));
    auto* from = new QComboBox;
    from->addItem(tr("Stock box"), static_cast<int>(document::OriginFrom::StockBox));
    from->addItem(tr("Part box"), static_cast<int>(document::OriginFrom::PartBox));
    from->addItem(tr("Fixture box"), static_cast<int>(document::OriginFrom::FixtureBox));
    from->addItem(tr("Picked point"), static_cast<int>(document::OriginFrom::Point));
    if (!setup.originFrom) {
        from->addItem(tr("As set (earlier version)"), -1);
        from->setCurrentIndex(from->count() - 1);
    } else {
        from->setCurrentIndex(from->findData(static_cast<int>(setup.originFrom->from)));
    }
    from->setToolTip(tr("What the WCS origin is measured from: a point of the stock's, the "
                        "part's or the fixtures' (fixture models and workholding) box, or a "
                        "picked circle's centre, face's centre or corner"));
    connect(from, &QComboBox::currentIndexChanged, this, [edit, from] {
        const int f = from->currentData().toInt();
        if (f < 0) {
            return;
        }
        edit("Change WCS origin", [&](Setup& s) {
            document::WcsOrigin o = s.originFrom.value_or(document::WcsOrigin{});
            o.from = static_cast<document::OriginFrom>(f);
            s.originFrom = o;
        });
    });
    form->addRow(tr("Origin from"), from);

    if (!setup.originFrom) {
        // Files of earlier versions: the origin as set, in the part's frame, until a reference
        // is chosen.
        const char* names[] = {"X", "Y", "Z"};
        for (int a = 0; a < 3; ++a) {
            auto* spin = new LengthSpinBox(setup.wcs.origin[a], unit_);
            connect(spin, &LengthSpinBox::mmChanged, this, [edit, a](double v) {
                edit("Move WCS origin", [&](Setup& s) { s.wcs.origin[a] = v; });
            });
            form->addRow(tr("Origin %1 (part frame)").arg(QLatin1String(names[a])), spin);
        }
        return;
    }
    const document::WcsOrigin& origin = *setup.originFrom;
    if (origin.from == document::OriginFrom::Point) {
        pickRow(tr("Point"), qs(origin.label), WcsTarget::Origin,
                tr("Click a circular edge (its centre), a face (its centre; a round face's axis) "
                   "or a corner of the part or a fixture"));
    } else {
        // The box's level along Z and its 3 x 3 position seen from above.
        auto* level = new QComboBox;
        level->addItem(tr("Top"), 2);
        level->addItem(tr("Middle"), 1);
        level->addItem(tr("Bottom"), 0);
        level->setCurrentIndex(level->findData(origin.box[2]));
        connect(level, &QComboBox::currentIndexChanged, this, [edit, level] {
            const int k = level->currentData().toInt();
            edit("Change WCS origin", [&](Setup& s) {
                if (s.originFrom) {
                    s.originFrom->box[2] = k;
                }
            });
        });
        auto* grid = new QGridLayout;
        grid->setSpacing(2);
        const char* arrows[3][3] = {{"↖", "↑", "↗"}, {"←", "•", "→"}, {"↙", "↓", "↘"}};
        const char* yNames[3] = {QT_TR_NOOP("back"), "", QT_TR_NOOP("front")};
        const char* xNames[3] = {QT_TR_NOOP("left"), "", QT_TR_NOOP("right")};
        for (int row = 0; row < 3; ++row) {
            for (int col = 0; col < 3; ++col) {
                auto* b = new QToolButton;
                b->setText(QString::fromUtf8(arrows[row][col]));
                b->setFixedSize(28, 24);
                b->setCheckable(true);
                const int ix = col;     // 0 = WCS X min (left)
                const int iy = 2 - row; // 2 = WCS Y max (back)
                b->setChecked(origin.box[0] == ix && origin.box[1] == iy);
                const QString where =
                    row == 1 && col == 1
                        ? tr("centre")
                        : QStringLiteral("%1 %2").arg(tr(yNames[row]), tr(xNames[col])).trimmed();
                b->setToolTip(tr("The origin at the %1 of the box, seen from above").arg(where));
                connect(b, &QToolButton::clicked, this, [edit, ix, iy] {
                    edit("Change WCS origin", [&](Setup& s) {
                        if (s.originFrom) {
                            s.originFrom->box[0] = ix;
                            s.originFrom->box[1] = iy;
                        }
                    });
                });
                grid->addWidget(b, row, col);
            }
        }
        // The point seen from above, said in words beside the buttons; then its level.
        const QString across = origin.box[0] == 0   ? tr("left")
                               : origin.box[0] == 2 ? tr("right")
                                                    : QString();
        const QString along = origin.box[1] == 0   ? tr("front")
                              : origin.box[1] == 2 ? tr("back")
                                                   : QString();
        QString where = QStringLiteral("%1 %2").arg(along, across).trimmed();
        if (where.isEmpty()) {
            where = tr("centre");
        }
        where[0] = where.at(0).toUpper();
        QLabel* chosen = mutedCaption(tr("%1, seen from above").arg(where));
        chosen->setObjectName(QStringLiteral("setupWcsBoxPointName"));
        auto* boxRow = new QHBoxLayout;
        boxRow->setSpacing(kFieldSpacing);
        boxRow->addLayout(grid);
        boxRow->addWidget(chosen, 1);
        form->addRow(tr("Box point"), boxRow);
        level->setObjectName(QStringLiteral("setupWcsBoxLevel"));
        level->setToolTip(tr("The level of the origin in the box: its top, its middle or its "
                             "bottom"));
        form->addRow(tr("Box level"), level);
    }
    const char* names[] = {"X", "Y", "Z"};
    for (int a = 0; a < 3; ++a) {
        auto* spin = new LengthSpinBox(origin.offset[a], unit_);
        spin->setToolTip(
            tr("Moves the origin from the chosen point along WCS %1").arg(QLatin1String(names[a])));
        connect(spin, &LengthSpinBox::mmChanged, this, [edit, a](double v) {
            edit("Offset WCS origin", [&](Setup& s) {
                if (s.originFrom) {
                    s.originFrom->offset[a] = v;
                }
            });
        });
        form->addRow(tr("Offset %1").arg(QLatin1String(names[a])), spin);
    }
    // Why it cannot be found, if it cannot (the view shows where it is).
    try {
        document::resolveWcsOrigin(*doc_, setup);
    } catch (const Error& e) {
        problemLabel(QString::fromUtf8(e.what()));
    }
}

void PropertyPanel::buildPresetOverrides(QFormLayout* form, const document::Operation& op,
                                         const tooling::CuttingPreset& preset,
                                         const tooling::Tool& tool) {
    const Uuid id = op.id;
    const document::PresetOverrides& po = op.presetOverrides;
    const tooling::CuttingPreset effective = po.appliedTo(preset);
    const bool turning = tooling::isTurningTool(tool.type);
    // Drilling cycles feed straight down at the cutting feed (fz z n): they are set as a feed per
    // revolution and a plunge feed rate. Taps feed at the pitch.
    const bool tapping = tool.type == tooling::ToolType::Tap;
    const bool drilling = op.type == "drill" || tapping ||
                          (op.type == "bore" && (tool.type == tooling::ToolType::Reamer ||
                                                 tool.type == tooling::ToolType::BoringBar));
    const double d = tool.mill.diameter;
    // The flutes generation multiplies by (none is no feed), and one to divide an entered
    // value by.
    const int flutes = std::max(0, tool.mill.flutes);
    const int divisor = std::max(1, flutes);
    const bool inch = unit_ == LengthUnit::Inch;
    // Values the operation sets for itself; one equal to the preset's is not stored. A value
    // typed replaces the formulas that set it (issue #191).
    auto store = [this, id](std::optional<double> document::PresetOverrides::*field,
                            double presetValue, double v) {
        commit("Change speeds and feeds", [&](Project& pr) {
            if (document::Operation* o = pr.findOperation(id)) {
                o->presetOverrides.*field =
                    std::abs(v - presetValue) <= 1e-9 * std::max(1.0, std::abs(presetValue))
                        ? std::nullopt
                        : std::optional(v);
                for (const std::string& key : overrideFormulaKeys(field)) {
                    o->formulas.erase(key);
                }
            }
        });
    };
    // A field that may be a formula's: `key` after "preset_overrides.", one of `field`'s.
    auto formulaOf = [this, &op](UnitSpinBox* box,
                                 std::optional<double> document::PresetOverrides::*field,
                                 const char* key) {
        const std::string own = std::string("preset_overrides.") + key;
        std::vector<std::string> siblings = overrideFormulaKeys(field);
        std::erase(siblings, own);
        enableOperationFormula(box, op, own, std::move(siblings));
    };
    auto setUp = [](QDoubleSpinBox* s, double value, double min, double max, int decimals) {
        s->setDecimals(decimals);
        s->setRange(min, max);
        s->setKeyboardTracking(false);
        s->setValue(value);
        return s;
    };
    // A feed or a speed: a value may be typed in any unit of its quantity.
    auto spin = [setUp](double value, double min, double max, int decimals, Quantity quantity,
                        const QString& unit) {
        return static_cast<UnitSpinBox*>(
            setUp(new UnitSpinBox(quantity, unit), value, min, max, decimals));
    };
    // The spindle speed (rpm is not a unit fields convert).
    auto rpmSpin = [setUp](double value, double min, double max) {
        return static_cast<UnitSpinBox*>(
            setUp(new UnitSpinBox(Quantity::Length, tr("rpm")), value, min, max, 0));
    };

    const auto addReset = [&] {
        if (po.empty()) {
            return; // Nothing to reset: no button that cannot be pressed, and no caption.
        }
        auto* reset = new QPushButton(tr("Reset to preset"));
        reset->setObjectName(QStringLiteral("presetReset"));
        reset->setToolTip(tr("Values changed here apply to this operation only; the tool's preset "
                             "stays as it is"));
        connect(reset, &QPushButton::clicked, this, [this, id] {
            commit("Reset speeds and feeds", [&](Project& pr) {
                if (document::Operation* o = pr.findOperation(id)) {
                    o->presetOverrides = {};
                    // And the formulas that set them: they would set them again.
                    std::erase_if(o->formulas, [](const auto& f) {
                        return f.first.starts_with("preset_overrides.");
                    });
                }
            });
        });
        form->addRow(QString(), reset);
    };
    if (tool.type == tooling::ToolType::BarPuller) {
        // A bar pull (DL-0091): the spindle stands still, and its two feeds are the puller's.
        const double perMinute = inch ? 60.0 / 25.4 : 60.0;
        const QString feedUnit = feedUnitText(unit_);
        form->addRow(tr("Spindle"), new QLabel(tr("Stopped (chuck opens)")));
        auto* onto = spin(effective.plungeFeed * perMinute, 0.0, 1.0e6, inch ? 2 : 0,
                          Quantity::Feed, feedUnit);
        onto->setToolTip(tr("Feed of the puller onto the bar and off it again (the preset's "
                            "plunge feed)"));
        connect(onto, &QDoubleSpinBox::valueChanged, this, [store, preset, perMinute](double v) {
            store(&document::PresetOverrides::plungeFeed, preset.plungeFeed, v / perMinute);
        });
        formulaOf(onto, &document::PresetOverrides::plungeFeed, "plunge_feed");
        form->addRow(tr("Feed onto the bar"), onto);
        auto* pull = spin(effective.pullFeed * perMinute, 0.0, 1.0e6, inch ? 2 : 0, Quantity::Feed,
                          feedUnit);
        pull->setToolTip(tr("Feed of the pull, the chuck open"));
        connect(pull, &QDoubleSpinBox::valueChanged, this, [store, preset, perMinute](double v) {
            store(&document::PresetOverrides::pullFeed, preset.pullFeed, v / perMinute);
        });
        formulaOf(pull, &document::PresetOverrides::pullFeed, "pull_feed");
        form->addRow(tr("Pull feed"), pull);
        addReset();
        return;
    }

    // Cutting speed and spindle speed are one value: n = vc / (pi D).
    auto* vc = spin(surfaceSpeedIn(effective.surfaceSpeed, unit_), 0.1, 100000.0, 1,
                    Quantity::SurfaceSpeed, surfaceSpeedUnitText(unit_));
    connect(vc, &QDoubleSpinBox::valueChanged, this, [store, preset, unit = unit_](double v) {
        store(&document::PresetOverrides::surfaceSpeed, preset.surfaceSpeed,
              surfaceSpeedToMmPerSecond(v, unit));
    });
    vc->setToolTip(tr("Surface speed of the cutting edge (vc); the spindle speed follows from "
                      "it and the tool diameter"));
    formulaOf(vc, &document::PresetOverrides::surfaceSpeed, "surface_speed");
    vc->setObjectName(QStringLiteral("cuttingSpeed")); // a turning op's spindle rows follow it
    form->addRow(tr("Cutting speed"), vc);
    if (!turning && d > 0.0) {
        auto* rpm = rpmSpin(effective.spindleSpeed(d) * 60.0, 1.0, 200000.0);
        connect(rpm, &QDoubleSpinBox::valueChanged, this, [store, preset, d](double v) {
            store(&document::PresetOverrides::surfaceSpeed, preset.surfaceSpeed,
                  v / 60.0 * kPi * d); // rev/min -> mm/s at the cutting diameter
        });
        rpm->setObjectName(QStringLiteral("spindleRpm"));
        formulaOf(rpm, &document::PresetOverrides::surfaceSpeed, "spindle_rpm");
        // On a lathe a live tool's speed is its own: the part stands still.
        const Setup* owner = nullptr;
        doc_->project().findOperation(op.id, &owner);
        const machine::Machine* onMachine =
            owner ? document::findMachineFor(doc_->project(), *owner) : nullptr;
        const bool live =
            onMachine && onMachine->isLathe() && document::liveDrive(doc_->project(), op);
        rpm->setToolTip(live
                            ? tr("The live tool's speed: the cutting speed at the tool's diameter. "
                                 "The part stands still at its C angle.")
                            : tr("Spindle speed: the cutting speed at the tool's diameter"));
        form->addRow(live ? tr("Live tool speed") : tr("Spindle speed"), rpm);
    }

    const double n = !turning && d > 0.0 ? effective.spindleSpeed(d) : 0.0; // rev/s
    const double factor = inch ? 60.0 / 25.4 : 60.0; // mm/s -> in/min or mm/min
    const QString rateSuffix = inch ? tr(" in/min") : tr(" mm/min");
    if (tapping) {
        // The feed the cycle's F is: the tap's pitch times the spindle speed, computed as
        // generation computes it (ADR-0004). Nothing stands in for a missing pitch or speed.
        const strategies::Feeds f = strategies::feedsFor(tool, &effective);
        const double feed = strategies::tappingFeed(tool, f.spindle);
        const double pitch = tool.mill.threadPitch;
        QString text;
        if (pitch <= 0.0) {
            text = tr("None: the tap has no thread pitch. Set its Thread pitch in the tool "
                      "library.");
        } else if (d <= 0.0) {
            text = tr("None: the tap has no diameter, so no spindle speed. Set its Diameter in "
                      "the tool library.");
        } else if (feed <= 0.0) {
            text = tr("None: no spindle speed. Set the Cutting speed here or in the preset.");
        } else {
            // The pitch as set, without trailing zeros; the feed rounded as the spin boxes and
            // the posts show feeds (whole mm/min, hundredths of in/min).
            QString pitchText =
                QString::number(pitch / (inch ? 25.4 : 1.0), 'f', lengthDecimals(unit_));
            while (pitchText.contains(QLatin1Char('.')) && pitchText.endsWith(QLatin1Char('0'))) {
                pitchText.chop(1);
            }
            if (pitchText.endsWith(QLatin1Char('.'))) {
                pitchText.chop(1);
            }
            text =
                tr("%1%2 (%3%4 pitch × %5 rpm)")
                    .arg(QString::number(feed * factor, 'f', inch ? 2 : 0), rateSuffix, pitchText,
                         lengthSuffix(unit_), QString::number(f.spindle * 60.0, 'f', 0));
        }
        auto* feedLabel = new QLabel(text);
        feedLabel->setObjectName(QStringLiteral("tappingFeed"));
        feedLabel->setWordWrap(true);
        feedLabel->setTextInteractionFlags(Qt::TextSelectableByMouse);
        feedLabel->setToolTip(tr("The tapping feed: the tap's thread pitch × the spindle speed. "
                                 "The pitch is the tap's, in the tool library."));
        form->addRow(tr("Feed"), feedLabel);
    } else if (drilling && d > 0.0) {
        // Feed per revolution (fz z) and the plunge feed rate it gives at this spindle speed.
        auto* fr = new LengthSpinBox(effective.feedPerTooth * flutes, unit_, 0.0);
        connect(fr, &LengthSpinBox::mmChanged, this, [store, preset, divisor](double v) {
            store(&document::PresetOverrides::feedPerTooth, preset.feedPerTooth, v / divisor);
        });
        fr->setToolTip(tr("How far the tool advances per spindle revolution"));
        formulaOf(fr, &document::PresetOverrides::feedPerTooth, "feed_per_rev");
        form->addRow(tr("Feed per revolution"), fr);
        auto* vf = spin(effective.feedRate(d, flutes) * factor, 0.0, 1.0e6, inch ? 2 : 0,
                        Quantity::Feed, feedUnitText(unit_));
        connect(vf, &QDoubleSpinBox::valueChanged, this,
                [store, preset, n, divisor, factor](double v) {
                    if (n > 0.0) {
                        store(&document::PresetOverrides::feedPerTooth, preset.feedPerTooth,
                              v / factor / (divisor * n));
                    }
                });
        vf->setToolTip(tr("The feed into the hole: feed per revolution × spindle speed"));
        formulaOf(vf, &document::PresetOverrides::feedPerTooth, "feed_rate");
        form->addRow(tr("Plunge feed rate"), vf);
    } else {
        // Chip load and feed rate are one value at that spindle speed: vf = fz z n.
        auto* fz = new LengthSpinBox(effective.feedPerTooth, unit_, 0.0);
        connect(fz, &LengthSpinBox::mmChanged, this, [store, preset](double v) {
            store(&document::PresetOverrides::feedPerTooth, preset.feedPerTooth, v);
        });
        fz->setToolTip(turning ? tr("How far the insert advances per spindle revolution")
                               : tr("Chip load: how far the tool advances per tooth (fz); the "
                                    "feed rate follows from it"));
        formulaOf(fz, &document::PresetOverrides::feedPerTooth, "feed_per_tooth");
        form->addRow(turning ? tr("Feed per revolution") : tr("Feed per tooth"), fz);
        if (tool.type == tooling::ToolType::TurningInsert) {
            auto* lead = new LengthSpinBox(effective.leadFeedPerRev, unit_, 0.0);
            connect(lead, &LengthSpinBox::mmChanged, this, [store, preset](double v) {
                store(&document::PresetOverrides::leadFeedPerRev, preset.leadFeedPerRev, v);
            });
            lead->setToolTip(tr("Feed per revolution of the lead-in and lead-out moves on and off "
                                "the cut"));
            formulaOf(lead, &document::PresetOverrides::leadFeedPerRev, "lead_feed_per_rev");
            form->addRow(tr("Lead feed per revolution"), lead);
        }
        if (op.type == "turn_partoff") {
            auto* end = new LengthSpinBox(effective.partOffEndFeed, unit_, 0.0);
            connect(end, &LengthSpinBox::mmChanged, this, [store, preset](double v) {
                store(&document::PresetOverrides::partOffEndFeed, preset.partOffEndFeed, v);
            });
            end->setToolTip(tr("Feed per revolution over the end of the cut, as the part comes "
                               "off; \"End feed over the last\" sets over how much"));
            formulaOf(end, &document::PresetOverrides::partOffEndFeed, "part_off_end_feed");
            form->addRow(tr("Part-off end feed"), end);
        }
        if (!turning && d > 0.0) {
            auto* vf = spin(effective.feedRate(d, flutes) * factor, 0.0, 1.0e6, inch ? 2 : 0,
                            Quantity::Feed, feedUnitText(unit_));
            connect(vf, &QDoubleSpinBox::valueChanged, this,
                    [store, preset, n, divisor, factor](double v) {
                        if (n > 0.0) {
                            store(&document::PresetOverrides::feedPerTooth, preset.feedPerTooth,
                                  v / factor / (divisor * n));
                        }
                    });
            vf->setToolTip(tr("Cutting feed: feed per tooth × flutes × spindle speed"));
            formulaOf(vf, &document::PresetOverrides::feedPerTooth, "feed_rate");
            form->addRow(tr("Feed rate"), vf);
        }
    }

    if (!drilling) {
        // The step down and stepover of every strategy are the preset's depths of cut.
        auto addLength = [&](const QString& label, const QString& tip,
                             std::optional<double> document::PresetOverrides::*field,
                             double presetValue, const char* key) {
            auto* s = new LengthSpinBox((po.*field).value_or(presetValue), unit_, 0.0);
            s->setToolTip(tip);
            formulaOf(s, field, key);
            connect(s, &LengthSpinBox::mmChanged, this,
                    [store, field, presetValue](double v) { store(field, presetValue, v); });
            form->addRow(label, s);
        };
        // The 2D operations show their step down under "Multiple step downs", only when it is on.
        const strategies::StrategyInfo* info = strategies::findStrategy(op.type);
        if (!info || !info->find(strategies::kMultipleStepDownsKey)) {
            addLength(turning ? tr("Depth of cut (ap)") : tr("Axial depth (ap)"),
                      tr("The step down: the depth of each level or pass, from the tool's "
                         "cutting preset"),
                      &document::PresetOverrides::axialDepth, preset.axialDepth, "axial_depth");
        }
        if (!turning) {
            addLength(tr("Radial depth (ae)"),
                      tr("The stepover: the width of each pass, from the tool's cutting preset"),
                      &document::PresetOverrides::radialDepth, preset.radialDepth, "radial_depth");
        }
    }
    if (!turning && !drilling) {
        // Plunges into material feed at their own rate.
        auto* plunge = spin(effective.plungeFeed * factor, 0.0, 1.0e6, inch ? 2 : 0, Quantity::Feed,
                            feedUnitText(unit_));
        plunge->setToolTip(tr("Feed for plunges straight down into the material"));
        formulaOf(plunge, &document::PresetOverrides::plungeFeed, "plunge_feed");
        connect(plunge, &QDoubleSpinBox::valueChanged, this, [store, preset, factor](double v) {
            store(&document::PresetOverrides::plungeFeed, preset.plungeFeed, v / factor);
        });
        form->addRow(tr("Plunge feed rate"), plunge);
        // Ramps and helixes into the material, too.
        auto* ramp = spin(effective.rampFeed * factor, 0.0, 1.0e6, inch ? 2 : 0, Quantity::Feed,
                          feedUnitText(unit_));
        ramp->setToolTip(tr("Feed for ramps and helixes into the material"));
        formulaOf(ramp, &document::PresetOverrides::rampFeed, "ramp_feed");
        connect(ramp, &QDoubleSpinBox::valueChanged, this, [store, preset, factor](double v) {
            store(&document::PresetOverrides::rampFeed, preset.rampFeed, v / factor);
        });
        form->addRow(tr("Ramp feed rate"), ramp);
        auto* lead = spin(effective.leadFeed * factor, 0.0, 1.0e6, inch ? 2 : 0, Quantity::Feed,
                          feedUnitText(unit_));
        lead->setToolTip(tr("Feed for the lead-in and lead-out moves on and off the wall"));
        formulaOf(lead, &document::PresetOverrides::leadFeed, "lead_feed");
        connect(lead, &QDoubleSpinBox::valueChanged, this, [store, preset, factor](double v) {
            store(&document::PresetOverrides::leadFeed, preset.leadFeed, v / factor);
        });
        form->addRow(tr("Lead feed rate"), lead);
    }

    // The coolant (DL-0116): one of the machine's options, a group shown by its name. A coolant
    // the machine does not have stays shown, with the reason generation refuses it.
    {
        const Setup* owner = nullptr;
        doc_->project().findOperation(op.id, &owner);
        const machine::Machine* onMachine =
            owner ? document::findMachineFor(doc_->project(), *owner) : nullptr;
        std::vector<tooling::CoolantSet> options;
        if (onMachine) {
            options = onMachine->coolantOptions();
        } else {
            options.emplace_back(tooling::Coolant::Off);
            for (const tooling::Coolant c : tooling::basicCoolants()) {
                options.emplace_back(c);
            }
        }
        auto* coolant = new QComboBox;
        coolant->setObjectName(QStringLiteral("operationCoolant"));
        for (const tooling::CoolantSet c : options) {
            coolant->addItem(QString::fromStdString(onMachine ? onMachine->coolantName(c)
                                                              : tooling::displayName(c)),
                             QString::fromStdString(tooling::toString(c)));
        }
        const QString current = QString::fromStdString(tooling::toString(effective.coolant));
        int index = coolant->findData(current);
        QString problem;
        if (index < 0) {
            coolant->addItem(
                tr("%1 (not on this machine)")
                    .arg(QString::fromStdString(tooling::displayName(effective.coolant))),
                current);
            index = coolant->count() - 1;
            if (onMachine) {
                try {
                    document::checkCoolant(*onMachine, op, effective.coolant);
                } catch (const Error& e) {
                    problem = QString::fromUtf8(e.what());
                }
            }
        }
        coolant->setCurrentIndex(index);
        coolant->setToolTip(tr("Coolant for this operation: the tool's preset gives it, a value "
                               "chosen here applies to this operation only. The list is the "
                               "machine's coolants and coolant groups."));
        connect(coolant, &QComboBox::currentIndexChanged, this, [this, id, preset, coolant](int) {
            const std::optional<tooling::CoolantSet> c =
                tooling::parseCoolantSet(coolant->currentData().toString().toStdString());
            if (!c) {
                return;
            }
            commit("Change coolant", [&](Project& pr) {
                if (document::Operation* o = pr.findOperation(id)) {
                    o->presetOverrides.coolant =
                        *c == preset.coolant ? std::nullopt : std::optional(*c);
                }
            });
        });
        form->addRow(tr("Coolant"), coolant);
        if (!problem.isEmpty()) {
            auto* warn = new QLabel(problem);
            warn->setObjectName(QStringLiteral("operationCoolantProblem"));
            warn->setWordWrap(true);
            warn->setStyleSheet(QStringLiteral("color: #c0392b;"));
            form->addRow(QString(), warn);
        }
    }
    addReset();
}

void PropertyPanel::openContourSettings(const Uuid& id, const std::vector<int>& members,
                                        document::GeometrySide natural, bool open,
                                        const document::ShapeRef& ref, const QString& name) {
    // One contour's settings at a time.
    if (contourSettings_) {
        contourSettings_->reject();
    }
    // The faces and edges of the contour as they are now: OK finds them again by what they are,
    // for the list may have changed while the settings were open (an undo, a pick).
    std::vector<document::ShapeRef> shapes;
    if (const document::Operation* o = doc_ ? doc_->project().findOperation(id) : nullptr) {
        for (const int m : members) {
            if (m >= 0 && m < static_cast<int>(o->geometry.size())) {
                shapes.push_back(o->geometry[static_cast<std::size_t>(m)]);
            }
        }
    }
    auto* dialog = new QDialog(this);
    dialog->setObjectName(QStringLiteral("contourSettings"));
    dialog->setAttribute(Qt::WA_DeleteOnClose);
    contourSettings_ = dialog;
    contourSettingsOperation_ = id;
    dialog->setWindowTitle(name);
    dialog->setMinimumWidth(260);
    auto* form = new QFormLayout(dialog);
    // The side it opens to (away from the part) is stored as Default, as before; Reverse side
    // takes the other (#117).
    const document::GeometrySide other =
        open ? (natural == document::GeometrySide::Left ? document::GeometrySide::Right
                                                        : document::GeometrySide::Left)
        : natural == document::GeometrySide::Outside ? document::GeometrySide::Inside
                                                     : document::GeometrySide::Outside;
    auto* side = new QCheckBox(tr("Reverse side"));
    side->setObjectName(QStringLiteral("geometryReverseSide"));
    side->setChecked(ref.side != document::GeometrySide::Default && ref.side != natural);
    side->setToolTip(tr("Cut on the side toward the part instead of the side away from it. The "
                        "view shows the side, and the way the tool goes"));
    form->addRow(side);
    LengthSpinBox* start = nullptr;
    LengthSpinBox* end = nullptr;
    QCheckBox* reverse = nullptr;
    if (open) {
        // How far the cut runs on past its ends.
        start = new LengthSpinBox(ref.extendStart, unit_, 0.0, 10000.0);
        start->setDecimals(unit_ == LengthUnit::Inch ? 3 : 2);
        start->setObjectName(QStringLiteral("geometryExtendStart"));
        start->setToolTip(tr("How far the cut runs on past the end it starts from, along the "
                             "contour"));
        form->addRow(tr("Extend start"), start);
        end = new LengthSpinBox(ref.extendEnd, unit_, 0.0, 10000.0);
        end->setDecimals(unit_ == LengthUnit::Inch ? 3 : 2);
        end->setObjectName(QStringLiteral("geometryExtendEnd"));
        end->setToolTip(tr("How far the cut runs on past the end it stops at, along the "
                           "contour"));
        form->addRow(tr("Extend end"), end);
        if (ref.reverse) {
            // An earlier version's Reverse: shown only to be taken off. The side and the cut
            // direction decide where a contour starts now.
            reverse = new QCheckBox(tr("Run from the other end"));
            reverse->setObjectName(QStringLiteral("geometryReverse"));
            reverse->setChecked(true);
            reverse->setToolTip(tr("Set by an earlier version: this open contour runs from the "
                                   "other end than its side and the cut direction give. Clear "
                                   "it to run it as they give"));
            form->addRow(reverse);
        }
    }
    auto* buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel);
    form->addRow(buttons);
    connect(buttons, &QDialogButtonBox::accepted, dialog, &QDialog::accept);
    connect(buttons, &QDialogButtonBox::rejected, dialog, &QDialog::reject);
    connect(dialog, &QDialog::accepted, this, [this, id, shapes, other, side, start, end, reverse] {
        const document::GeometrySide stored =
            side->isChecked() ? other : document::GeometrySide::Default;
        const double extendStart = start ? start->mm() : 0.0;
        const double extendEnd = end ? end->mm() : 0.0;
        const bool keepReverse = reverse && reverse->isChecked();
        const bool openContour = start != nullptr;
        commit("Contour settings", [&](Project& pr) {
            if (document::Operation* o = pr.findOperation(id)) {
                for (document::ShapeRef& r : o->geometry) {
                    if (std::any_of(shapes.begin(), shapes.end(),
                                    [&r](const document::ShapeRef& s) { return s.sameShape(r); })) {
                        r.side = stored;
                        if (openContour) {
                            r.extendStart = extendStart;
                            r.extendEnd = extendEnd;
                            r.reverse = keepReverse;
                        }
                    }
                }
            }
        });
    });
    // Against the left edge of the 3D view, inside it, so the part stays in sight; or where the
    // user last moved them, while that is on a screen (#149). Not modal: the view can be turned
    // to look at the side while they are open.
    dialog->adjustSize();
    std::optional<QPoint> at;
    if (contourSettingsPos_ && QGuiApplication::screenAt(*contourSettingsPos_ + QPoint(20, 10))) {
        at = *contourSettingsPos_;
    } else if (dialogArea_) {
        const DialogArea area = dialogArea_();
        constexpr int margin = 12;
        const QPoint corner = area.view.topLeft() + QPoint(margin, margin);
        // Inside the window when the view cannot hold them: its left and top edges first.
        const QSize size = dialog->frameGeometry().size();
        at = QPoint(std::max(area.window.left(),
                             std::min(corner.x(), area.window.right() + 1 - size.width())),
                    std::max(area.window.top(),
                             std::min(corner.y(), area.window.bottom() + 1 - size.height())));
    }
    if (at) {
        dialog->move(*at);
    }
    dialog->setModal(false);
    dialog->show();
    dialog->raise();
    dialog->activateWindow();
    // Where they were shown, once the window system has placed them: a move from there is the
    // user's, and the next settings open where it left them.
    auto placed = std::make_shared<std::optional<QPoint>>();
    QTimer::singleShot(0, dialog, [dialog, placed] { *placed = dialog->pos(); });
    connect(dialog, &QDialog::finished, this, [this, dialog, placed] {
        if (*placed && dialog->pos() != **placed) {
            contourSettingsPos_ = dialog->pos();
        }
    });
}

void PropertyPanel::buildGeometry(QFormLayout* form, const document::Operation& op,
                                  strategies::GeometryUse use, const Setup& setup) {
    using strategies::GeometryUse;
    const Uuid id = op.id;
    // Contours follow faces or closed loops of edges, chamfers loops of edges, a boundary's
    // contours either; the others use faces.
    const bool edges = use == GeometryUse::FacesOrEdges || use == GeometryUse::Edges ||
                       use == GeometryUse::Contours;
    // A wrapped contour's side is the operation's, for open and closed curves alike, and a
    // boundary's contours have none: no side of their own.
    const bool flips = edges && op.type != "rotary_contour" && use != GeometryUse::Contours;
    auto* list = new QListWidget;
    list->setObjectName(QStringLiteral("operationGeometryList"));
    new RowsFollowWidth(list); // the rows' widgets follow the list's width
    list->setSelectionMode(QAbstractItemView::ExtendedSelection);
    list->setMaximumHeight(edges ? 200 : 110);
    // Its own height, not more: a list that may grow made the tab's form taller than its rows,
    // and the form spread the rows over the tab (Qt 6.8, Windows).
    list->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
    list->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    list->setResizeMode(QListView::Adjust); // rows as wide as the list
    // Contours and chamfers: each face or closed loop runs on its own side, by default the
    // operation's.
    // Edges that make up a whole outline are one row ("Contour"); each row keeps the
    // indices of its geometry items.
    std::vector<bool> grouped(op.geometry.size(), false);
    const Setup frame = document::operationSetup(setup, op); // the operation's WCS
    int contours = 0;
    int faces = 0;
    int singleEdges = 0;
    for (std::size_t k = 0; k < op.geometry.size(); ++k) {
        const document::ShapeRef& ref = op.geometry[k];
        if (grouped[k]) {
            continue;
        }
        QVariantList rows{static_cast<int>(k)};
        QString text;
        bool open = false; // an open contour (DL-0109)
        std::vector<document::ShapeRef> contourEdges;
        if (ref.type == cad::SubShapeType::Edge && ref.contour > 0) {
            // The edges numbered as one contour are one row, open or closed.
            rows.clear();
            for (std::size_t j = 0; j < op.geometry.size(); ++j) {
                const auto& other = op.geometry[j];
                if (other.type == cad::SubShapeType::Edge && other.contour == ref.contour) {
                    rows.push_back(static_cast<int>(j));
                    contourEdges.push_back(other);
                    grouped[j] = true;
                }
            }
            const auto chain = document::contourChain(*doc_, frame, contourEdges, kChainTolerance);
            open = chain && !chain->path.isClosed();
            text = !chain ? tr("Contour %1 (its edges do not join up)").arg(++contours)
                   : open ? tr("Open contour %1").arg(++contours)
                          : tr("Contour %1").arg(++contours);
        } else if (ref.type == cad::SubShapeType::Edge && edges) {
            const std::vector<int> outline = outlineOf(ref.modelId, ref.index);
            std::vector<int> members;
            for (const int index : outline) {
                for (std::size_t j = 0; j < op.geometry.size(); ++j) {
                    const auto& other = op.geometry[j];
                    if (other.type == cad::SubShapeType::Edge && other.contour == 0 &&
                        other.modelId == ref.modelId && other.index == index) {
                        members.push_back(static_cast<int>(j));
                    }
                }
            }
            if (outline.size() > 1 && members.size() == outline.size()) {
                rows.clear();
                for (const int j : members) {
                    rows.push_back(j);
                    grouped[static_cast<std::size_t>(j)] = true;
                }
                text = tr("Contour %1").arg(++contours);
            }
        }
        if (text.isEmpty()) {
            // Numbered in the list (clicking a row shows it in the view).
            text = ref.type == cad::SubShapeType::Face ? tr("Face %1").arg(++faces)
                                                       : tr("Edge %1").arg(++singleEdges);
            grouped[k] = true;
        }
        auto* item = new QListWidgetItem(flips ? QString() : text, list);
        item->setData(Qt::UserRole, rows);
        if (open && use == GeometryUse::Contours) {
            // A boundary encloses an area: generating refuses this one (DL-0109).
            item->setText(tr("%1: open, not a boundary").arg(text));
            item->setForeground(QColor(200, 40, 40));
            item->setToolTip(tr("An open contour does not enclose an area: the machining "
                                "boundary takes closed contours and faces. Remove it"));
        }
        if (!flips) {
            continue;
        }
        // A row is the name and a button that opens the contour's settings (a double-click on
        // the row opens them too): the dock is too narrow to hold them (#117).
        auto* row = new QWidget;
        auto* layout = new QHBoxLayout(row);
        layout->setContentsMargins(4, 1, 10, 1);
        auto* name = new QLabel(text);
        name->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);
        name->setToolTip(text);
        name->setProperty("singleLine", true); // one line per row (see compactPage)
        layout->addWidget(name, 1);
        // Each outline runs on the side it opens to (away from the part) unless the other is
        // chosen; an open contour on its left or right, the side away from the part unless the
        // other is chosen. The view shows the side and the way the tool goes (#117).
        const document::GeometrySide natural = [&] {
            if (open) {
                return document::automaticContourSide(*doc_, frame, contourEdges);
            }
            const auto automatic = document::automaticSide(*doc_, frame, ref);
            return automatic == document::GeometrySide::Default ? document::GeometrySide::Outside
                                                                : automatic;
        }();
        std::vector<int> members;
        for (const QVariant& r : rows) {
            members.push_back(r.toInt());
        }
        auto* settings = new QToolButton;
        settings->setObjectName(QStringLiteral("geometryContourSettings"));
        settings->setText(QString::fromUtf8("⚙")); // a gear
        settings->setAutoRaise(true);
        QFont gear = settings->font();
        if (gear.pointSizeF() > 0) {
            gear.setPointSizeF(gear.pointSizeF() * 1.4);
        }
        settings->setFont(gear);
        settings->setToolTip(open ? tr("Side and extensions of this open contour")
                                  : tr("Side of this contour"));
        layout->addWidget(settings);
        connect(settings, &QToolButton::clicked, this,
                [this, id, members, natural, open, ref, text] {
                    openContourSettings(id, members, natural, open, ref, text);
                });
        item->setSizeHint(QSize(0, row->sizeHint().height()));
        list->setItemWidget(item, row);
    }
    // A double-click on a contour's row opens its settings.
    connect(list, &QListWidget::itemDoubleClicked, this, [list](QListWidgetItem* item) {
        if (QWidget* row = list->itemWidget(item)) {
            if (auto* settings =
                    row->findChild<QToolButton*>(QStringLiteral("geometryContourSettings"))) {
                settings->click();
            }
        }
    });
    // Rows show their faces and edges selected in the view.
    connect(list, &QListWidget::itemSelectionChanged, this, [this, list, op] {
        std::vector<document::ShapeRef> shown;
        for (const QListWidgetItem* item : list->selectedItems()) {
            for (const QVariant& row : item->data(Qt::UserRole).toList()) {
                shown.push_back(op.geometry[static_cast<std::size_t>(row.toInt())]);
            }
        }
        emit highlightShapes(shown);
    });
    QString title;
    QString help;
    switch (use) {
    case GeometryUse::Faces:
        title = tr("Faces");
        help = strategies::isProbingStrategy(op.type)
                   ? tr("The faces to measure: one flat face (a surface), two parallel faces (a "
                        "web or pocket), two at a right angle (a corner) or one cylindrical face "
                        "(a bore or boss). Picking them fills in the nominal values")
                   : tr("The faces to machine");
        break;
    case GeometryUse::Holes:
        title = tr("Holes");
        help = tr("Faces of the holes to machine (an external thread: of the bosses). Only the "
                  "holes selected are machined: with none, the operation is not generated");
        break;
    case GeometryUse::Containment:
        title = tr("Faces");
        help = tr("Faces whose outline is the machining boundary (finishing: between their "
                  "heights unless the heights say otherwise); none = the whole part");
        break;
    case GeometryUse::Contours:
        title = tr("Contours");
        help = tr("Closed chains of edges, or faces by their outer outline, on the part or a "
                  "fixture: together they are the machining boundary, seen along the tool axis. "
                  "One click on an edge takes its whole outline");
        break;
    case GeometryUse::Walls:
        title = tr("Walls");
        help = tr("Ruled wall faces to cut with the side of the tool. A flat face facing up "
                  "(within 45° of the tool axis) is the floor the tool stays above");
        break;
    case GeometryUse::Edges:
        title = tr("Edges");
        help = tr("Edges to chamfer, across the tool axis; one click takes a whole outline. "
                  "Each runs on the side away from the part unless the other is chosen");
        break;
    case GeometryUse::Chains:
        title = tr("Edges");
        help = tr("Edges to trace: edges that meet run on as one chain, open or closed, seen "
                  "from above");
        break;
    case GeometryUse::AnyEdges:
        title = tr("Edges");
        help = tr("Edges to break, flat or not; each click takes one edge");
        break;
    default:
        if (op.type == "rotary_contour") {
            title = tr("Geometry");
            help = tr("Edges to follow around the part, open or closed, or the floor of a slot "
                      "(a face) to cut inside its walls");
            break;
        }
        title = tr("Geometry");
        help = tr("Faces, or loops or runs of edges, to follow. Each runs on the side away from "
                  "the part unless the other is chosen");
        break;
    }
    list->setToolTip(help);
    form->addRow(title, list);

    const bool picking = geometryPick_ == id;
    auto* select = new QPushButton(picking ? tr("Done") : tr("Select"));
    select->setCheckable(true);
    select->setChecked(picking);
    select->setToolTip(use == GeometryUse::Edges
                           ? tr("Click edges in the view to add or remove them (horizontal ones "
                                "only); Done or Esc finishes")
                       : use == GeometryUse::Chains
                           ? tr("Click edges in the view to add or remove them, one at a time; "
                                "Done or Esc finishes")
                       : use == GeometryUse::AnyEdges
                           ? tr("Click edges in the view to add or remove them; Done or Esc "
                                "finishes")
                       : edges ? tr("Click faces or edges in the view to add or remove them; Done "
                                    "or Esc finishes")
                               : tr("Click faces in the view to add or remove them; Done or Esc "
                                    "finishes"));
    auto* remove = new QPushButton(tr("Remove"));
    remove->setToolTip(tr("Remove the items selected in the list"));
    auto* clear = new QPushButton(tr("Clear"));
    auto edit = [this, id](const std::string& label,
                           std::function<void(document::Operation&)> change) {
        commit(label, [&](Project& pr) {
            if (document::Operation* o = pr.findOperation(id)) {
                change(*o);
            }
        });
    };
    connect(select, &QPushButton::clicked, this, [this, id] {
        if (geometryPick_ == id) {
            stopGeometryPick();
            return;
        }
        startGeometryPick(id);
    });
    connect(remove, &QPushButton::clicked, this, [list, edit] {
        std::vector<int> rows;
        for (const QListWidgetItem* item : list->selectedItems()) {
            for (const QVariant& row : item->data(Qt::UserRole).toList()) {
                rows.push_back(row.toInt());
            }
        }
        if (rows.empty()) {
            return;
        }
        std::sort(rows.rbegin(), rows.rend());
        edit("Remove operation geometry", [&](document::Operation& o) {
            for (const int row : rows) {
                o.geometry.erase(o.geometry.begin() + row);
            }
        });
    });
    connect(clear, &QPushButton::clicked, this, [edit] {
        edit("Clear operation geometry", [&](document::Operation& o) { o.geometry.clear(); });
    });
    // Under the list, apart from it.
    auto* buttonsBox = new QWidget;
    buttonsBox->setObjectName(QStringLiteral("geometryButtons"));
    QHBoxLayout* buttons = fieldRow(buttonsBox);
    buttons->setContentsMargins(0, kRowSpacing, 0, 0);
    buttons->addWidget(select);
    buttons->addWidget(remove);
    buttons->addWidget(clear);
    form->addRow(QString(), buttonsBox);
    // While picking: what a click takes (#112).
    if (const std::vector<PickMode> modes = pickModes(op); picking && !modes.empty()) {
        if (std::find(modes.begin(), modes.end(), pickMode_) == modes.end()) {
            pickMode_ = modes.front();
        }
        // One segmented control, one mode checked; Finish, apart from it, while an open
        // contour is being built.
        auto* modeBox = new QWidget;
        modeBox->setObjectName(QStringLiteral("geometryPickModes"));
        auto* column = new QVBoxLayout(modeBox);
        column->setContentsMargins(0, 0, 0, 0);
        column->setSpacing(kRowSpacing);
        auto* segments = new QHBoxLayout;
        segments->setSpacing(0);
        column->addLayout(segments);
        std::size_t place = 0;
        auto* group = new QButtonGroup(list);
        for (const PickMode mode : modes) {
            auto* b = new SegmentButton(place == 0                  ? SegmentButton::Place::First
                                        : place + 1 == modes.size() ? SegmentButton::Place::Last
                                                                    : SegmentButton::Place::Middle);
            b->setChecked(mode == pickMode_);
            switch (mode) {
            case PickMode::Contour:
                b->setText(tr("Closed"));
                b->setObjectName(QStringLiteral("geometryPickContour"));
                b->setToolTip(tr("A click on an edge takes its whole outline, on a face its "
                                 "outline and its holes. Shift-click takes one edge as an open "
                                 "contour"));
                break;
            case PickMode::OpenContour:
                b->setText(tr("Open"));
                b->setObjectName(QStringLiteral("geometryPickOpen"));
                b->setToolTip(tr("Click edges one after another, each joining an end of the "
                                 "last; Enter, a double-click or Finish makes them one contour"));
                break;
            }
            group->addButton(b);
            segments->addWidget(b);
            ++place;
            connect(b, &QToolButton::clicked, this, [this, mode] {
                if (pickMode_ == mode) {
                    return;
                }
                finishOpenContour();
                pickMode_ = mode;
                emit geometryPickingRequested(true); // the outline hover follows the mode
                emit pickPrompt(pickPromptFor(mode));
                refreshLater();
            });
        }
        if (pickMode_ == PickMode::OpenContour && !openChain_.empty()) {
            auto* finish =
                new QPushButton(tr("Finish (%n edge(s))", "", static_cast<int>(openChain_.size())));
            finish->setObjectName(QStringLiteral("geometryFinishContour"));
            finish->setToolTip(tr("Make the edges clicked one open contour (Enter)"));
            connect(finish, &QPushButton::clicked, this, [this] { finishOpenContour(); });
            column->addWidget(finish);
        }
        form->addRow(tr("Contour mode"), modeBox);
    }
    if (use == GeometryUse::Holes) {
        // How picking works, not part of the operation: the holes they add are listed, each to
        // keep or remove.
        const bool bosses = document::picksBosses(op);
        auto* sameSize = new QCheckBox(bosses ? tr("Select all bosses of the same size")
                                              : tr("Select all holes of the same size"));
        sameSize->setObjectName(QStringLiteral("geometrySameSizeHoles"));
        sameSize->setChecked(sameSizeHoles_);
        sameSize->setToolTip(
            tr("Picking one also adds every other of its diameter (within %1) the tool reaches "
               "along its axis in this setup. Each is added to the list, to keep or remove")
                .arg(formatLength(document::kHoleSizeTolerance, unit_)));
        auto* sameZ = new QCheckBox(tr("Only on the same Z level"));
        sameZ->setObjectName(QStringLiteral("geometrySameZHoles"));
        sameZ->setChecked(sameZHoles_);
        sameZ->setEnabled(sameSizeHoles_);
        sameZ->setToolTip(tr("Add only those whose top is at exactly the same Z as the top of the "
                             "one picked"));
        connect(sameSize, &QCheckBox::toggled, this, [this, sameZ](bool on) {
            sameSizeHoles_ = on;
            sameZ->setEnabled(on);
        });
        connect(sameZ, &QCheckBox::toggled, this, [this](bool on) { sameZHoles_ = on; });
        form->addRow(QString(), sameSize);
        form->addRow(QString(), sameZ);
    }
}

void PropertyPanel::startGeometryPick(const Uuid& id) {
    const Setup* owner = nullptr;
    const document::Operation* found = doc_ ? doc_->project().findOperation(id, &owner) : nullptr;
    if (!found || !owner) {
        return;
    }
    // Copies: the commits below replace the project the pointers are into.
    const document::Operation op = *found;
    const Setup setup = *owner;
    cancelPick();
    geometryPick_ = id;
    updatePicking();
    // Faces and edges already selected in the view are added to the list (each once) and no
    // longer selected: from here on each click adds an item or takes one out.
    std::vector<document::ShapeRef> already =
        pickedShapes_ ? pickedShapes_() : std::vector<document::ShapeRef>{};
    if (!already.empty()) {
        emit highlightShapes({});
    }
    std::erase_if(already, [&](const document::ShapeRef& r) { return !accepts(op, setup, r); });
    const std::vector<PickMode> modes = pickModes(op);
    if (!modes.empty() && std::find(modes.begin(), modes.end(), pickMode_) == modes.end()) {
        pickMode_ = modes.front();
    }
    const PickMode mode = modes.empty() ? PickMode::Contour : pickMode_;
    std::vector<document::ShapeRef> geometry = op.geometry;
    std::vector<document::ShapeRef> added;
    std::vector<document::ShapeRef> chain; // Open contour: the edges selected start it
    for (const document::ShapeRef& r : already) {
        if (mode == PickMode::OpenContour && r.type != cad::SubShapeType::Edge) {
            continue; // not what the pick bar takes
        }
        if (mode == PickMode::OpenContour) {
            if (!holds(geometry, r)) {
                chain.push_back(r);
            }
            continue;
        }
        const std::vector<document::ShapeRef> item = clickedItem(op, setup, r, false);
        for (const document::ShapeRef& e : item) {
            if (!holds(geometry, e)) {
                geometry.push_back(e);
                added.push_back(e);
            }
        }
    }
    for (const document::ShapeRef& hole : withSameSizeHoles(op, setup, added, op.geometry)) {
        if (!holds(geometry, hole)) {
            geometry.push_back(hole);
        }
    }
    if (geometry != op.geometry) {
        commit("Pick operation geometry", [&](Project& pr) {
            if (document::Operation* o = pr.findOperation(id)) {
                o->geometry = geometry;
                fillProbeNominals(*doc_, pr, id);
            }
        });
    }
    emit geometryPickingRequested(true);
    emit pickPrompt(modes.empty() ? tr("Click to add or remove geometry; Done or Esc finishes")
                                  : pickPromptFor(mode));
    if (!chain.empty()) {
        if (const Setup* nowOwner = nullptr;
            const document::Operation* now = doc_->project().findOperation(id, &nowOwner)) {
            for (const document::ShapeRef& r : chain) {
                openContourClick(*now, *nowOwner, r);
            }
        }
    }
    refreshLater();
}

void PropertyPanel::pickHolesAfterToolChoice(const Uuid& operationId) {
    if (!doc_ || selection_.kind != Selection::Kind::Operation || selection_.id != operationId ||
        geometryPick_ == operationId) {
        return;
    }
    const document::Operation* op = doc_->project().findOperation(operationId);
    const strategies::StrategyInfo* info = op ? strategies::findStrategy(op->type) : nullptr;
    // Its holes are the next thing a new hole operation needs; one that has them is being
    // edited, and stays where it is.
    if (!info || !op->toolId || !op->geometry.empty() ||
        strategies::geometryUseOf(*info, op->parameters) != strategies::GeometryUse::Holes) {
        return;
    }
    tabChosen_[QStringLiteral("operation")] = QStringLiteral("geometry");
    startGeometryPick(operationId); // as its Select button does; the page is drawn again
}

void PropertyPanel::buildStartPoint(QFormLayout* form, const document::Operation& op) {
    const Uuid id = op.id;
    auto setStart = [this, id](std::optional<document::ShapeRef> point) {
        commit(point ? "Set start point" : "Clear start point", [&](Project& pr) {
            if (document::Operation* o = pr.findOperation(id)) {
                o->startPoint = point;
            }
        });
    };
    QString text = tr("Automatic");
    if (op.startPoint) {
        text = op.startPoint->type == cad::SubShapeType::Vertex
                   ? tr("Vertex %1").arg(op.startPoint->index)
                   : tr("Edge %1").arg(op.startPoint->index);
    }
    auto* label = new QLabel(text);
    label->setObjectName(QStringLiteral("startPointValue"));
    auto* pick = pickButton(QStringLiteral("start"), tr("Pick"));
    pick->setToolTip(op.type == "trace2d"
                         ? tr("Start each chain at its end, or its point, nearest a vertex or a "
                              "vertical edge: the selected one, or the next one you pick")
                         : tr("Start the contour (its lead-in) next to a vertex or a vertical "
                              "edge: the selected one, or the next one you pick"));
    // Back to automatic: only while a point is set (the value says "Automatic" otherwise).
    auto* clear = new QToolButton;
    clear->setObjectName(QStringLiteral("startPointReset"));
    clear->setText(QStringLiteral("✕"));
    clear->setAutoRaise(true);
    clear->setToolTip(tr("Reset to automatic"));
    clear->setAccessibleName(tr("Reset to automatic"));
    clear->setVisible(op.startPoint.has_value());
    connect(pick, &QPushButton::clicked, this, [this, setStart] {
        emit vertexPickingRequested(true);
        withPick(QStringLiteral("start"), std::nullopt,
                 tr("Pick a vertex or a vertical edge for the start point"),
                 [this, setStart](const document::ShapeRef& ref) {
                     emit vertexPickingRequested(false);
                     if (ref.type == cad::SubShapeType::Face) {
                         QMessageBox::information(this, tr("Start point"),
                                                  tr("Pick a vertex or a vertical edge."));
                         return;
                     }
                     setStart(ref);
                 });
    });
    connect(clear, &QToolButton::clicked, this, [setStart] { setStart(std::nullopt); });
    auto* row = fieldRow();
    row->addWidget(label, 1);
    row->addWidget(clear);
    row->addWidget(pick, 1);
    form->addRow(tr("Start point"), row);
}

bool PropertyPanel::accepts(const document::Operation& op, const Setup& setup,
                            const document::ShapeRef& ref) const {
    // Nothing on the stock model: it is not the part (DL-0096).
    if (const auto stock = doc_->stockShape(setup.id); stock && stock->model == ref.modelId) {
        return false;
    }
    const strategies::StrategyInfo* info = strategies::findStrategy(op.type);
    const strategies::GeometryUse use =
        info ? strategies::geometryUseOf(*info, op.parameters) : strategies::GeometryUse::Faces;
    switch (ref.type) {
    case cad::SubShapeType::Face:
        return use != strategies::GeometryUse::Edges && use != strategies::GeometryUse::Chains &&
               use != strategies::GeometryUse::AnyEdges;
    case cad::SubShapeType::Edge: {
        if (use == strategies::GeometryUse::FacesOrEdges ||
            use == strategies::GeometryUse::Chains || use == strategies::GeometryUse::AnyEdges ||
            use == strategies::GeometryUse::Contours) {
            return true; // traces and edge breaks: any edge
        }
        if (use != strategies::GeometryUse::Edges) {
            return false;
        }
        // Chamfers: edges across the tool axis (the operation's Z in the model's coordinates).
        const cad::Model* model = doc_->model(ref.modelId);
        const document::ModelEntry* entry = doc_->project().findModel(ref.modelId);
        if (!model || !entry) {
            return false;
        }
        const Vec3 axis =
            document::modelToWcs(*entry, document::operationSetup(setup, op)).linear().transpose() *
            Vec3::UnitZ();
        return cad::edgeAcross(*model, ref.index, axis);
    }
    default:
        return false;
    }
}

std::vector<document::ShapeRef>
PropertyPanel::withSameSizeHoles(const document::Operation& op, const Setup& setup,
                                 std::vector<document::ShapeRef> refs,
                                 const std::vector<document::ShapeRef>& before) const {
    const strategies::StrategyInfo* info = strategies::findStrategy(op.type);
    if (!sameSizeHoles_ || !doc_ || !info || info->geometry != strategies::GeometryUse::Holes) {
        return refs;
    }
    const auto has = [](const std::vector<document::ShapeRef>& list, const document::ShapeRef& r) {
        return std::any_of(list.begin(), list.end(),
                           [&](const document::ShapeRef& x) { return x.sameShape(r); });
    };
    const Setup frame = document::operationSetup(setup, op);
    const bool bosses = document::picksBosses(op);
    const std::vector<document::ShapeRef> picked = refs;
    for (const document::ShapeRef& r : picked) {
        if (has(before, r)) {
            continue; // not just picked
        }
        // Holes with a face selected already are not added again.
        for (const document::ShapeRef& hole :
             document::sameSizeHoles(*doc_, frame, r, bosses, sameZHoles_, refs)) {
            if (!has(refs, hole)) {
                refs.push_back(hole);
            }
        }
    }
    return refs;
}

bool PropertyPanel::pickingOutlines() const {
    if (!geometryPick_ || !doc_) {
        return false;
    }
    const document::Operation* op = doc_->project().findOperation(*geometryPick_);
    return op && takesEdges(*op);
}

std::vector<int> PropertyPanel::hoverOutline(const Uuid& model, int edgeIndex) {
    const Setup* owner = nullptr;
    const document::Operation* op =
        doc_ && geometryPick_ ? doc_->project().findOperation(*geometryPick_, &owner) : nullptr;
    const std::vector<PickMode> modes = op ? pickModes(*op) : std::vector<PickMode>{};
    if (!op || !owner || modes.empty() || pickMode_ == PickMode::Contour) {
        return edgeIndex > 0 ? outlineOf(model, edgeIndex) : std::vector<int>{};
    }
    // Open contour: what a click would add (#212). A refusal shown for the edge hovered goes when
    // the hover leaves it; other prompts (a click's) stay.
    // The edge the status bar speaks of hovered again (the view hovers it anew after a click):
    // what it says stays.
    const bool spokenOf = edgeIndex > 0 && promptEdge_ == std::pair{model, edgeIndex};
    const auto refuse = [&](const QString& why) {
        if (!spokenOf) {
            hoverRefused_ = true;
            promptEdge_ = std::pair{model, edgeIndex};
            emit pickPrompt(why);
        }
    };
    const auto accept = [&] {
        if (spokenOf) {
            return;
        }
        promptEdge_.reset();
        if (hoverRefused_) {
            hoverRefused_ = false;
            emit pickPrompt(pickPromptFor(PickMode::OpenContour));
        }
    };
    const cad::Model* m = doc_->model(model);
    if (!m || edgeIndex < 1 || edgeIndex > cad::subShapeCount(*m, cad::SubShapeType::Edge)) {
        accept();
        return {};
    }
    const document::ShapeRef ref{model, cad::SubShapeType::Edge, edgeIndex,
                                 cad::signatureOf(*m, cad::SubShapeType::Edge, edgeIndex)};
    if (holds(openChain_, ref) || holds(op->geometry, ref)) {
        accept();
        return {edgeIndex}; // a click takes it off
    }
    const document::OpenContourJoin join = joinOpenChain(*op, *owner, ref);
    if (join.result != cad::OpenChainJoin::Result::Joined) {
        refuse(openChainRefusal(join));
        return {edgeIndex};
    }
    accept();
    std::vector<int> added;
    for (const document::ShapeRef& r : join.chain) {
        if (!holds(openChain_, r)) {
            added.push_back(r.index);
        }
    }
    return added;
}

std::vector<int> PropertyPanel::outlineOf(const Uuid& model, int edgeIndex) const {
    const Setup* owner = nullptr;
    const Uuid opId = geometryPick_ ? *geometryPick_ : selection_.id;
    const document::Operation* op = doc_ ? doc_->project().findOperation(opId, &owner) : nullptr;
    if (!op || !owner) {
        return {edgeIndex};
    }
    // Across the tool axis, or for a wrapped contour around the rotary axis (#274).
    return document::outlineEdges(*doc_, *owner, *op, model, edgeIndex);
}

std::vector<document::ShapeRef> PropertyPanel::clickedItem(const document::Operation& op,
                                                           const Setup& setup,
                                                           const document::ShapeRef& ref,
                                                           bool individual) const {
    if (individual || ref.type != cad::SubShapeType::Edge || !takesEdges(op)) {
        return {ref};
    }
    const cad::Model* model = doc_->model(ref.modelId);
    if (!model) {
        return {ref};
    }
    // Across the tool axis, or for a wrapped contour around the rotary axis (#274).
    std::vector<document::ShapeRef> loop;
    for (const int index : document::outlineEdges(*doc_, setup, op, ref.modelId, ref.index)) {
        loop.push_back({ref.modelId, cad::SubShapeType::Edge, index,
                        cad::signatureOf(*model, cad::SubShapeType::Edge, index)});
    }
    if (loop.empty()) {
        loop.push_back(ref);
    }
    return loop;
}

void PropertyPanel::showGeometryMarks() {
    std::vector<document::ShapeRef> marks;
    std::vector<view::ContourRunMark> runs;
    if (doc_ && !turretOnly_ && selection_.kind == Selection::Kind::Operation) {
        const Setup* owner = nullptr;
        const document::Operation* op = doc_->project().findOperation(selection_.id, &owner);
        const strategies::StrategyInfo* info = op ? strategies::findStrategy(op->type) : nullptr;
        if (info && strategies::selectsGeometry(*info, op->parameters)) {
            marks = op->geometry;
            if (geometryPick_ == op->id) {
                marks.insert(marks.end(), openChain_.begin(), openChain_.end());
            }
            // Each contour's side and direction (#117), from what it holds now.
            if (owner && !op->geometry.empty()) {
                for (document::ContourRun& run : document::contourRuns(*doc_, *owner, *op)) {
                    runs.push_back(
                        {std::move(run.path), run.closed, run.toolRadius, run.axis.normalized()});
                }
            }
        }
    }
    emit markShapes(marks);
    emit contourRunsShown(runs);
    if (geometryPick_ && pickMode_ == PickMode::OpenContour) {
        // The open contour or the geometry may have changed (a click, Undo): what hovering an
        // edge shows is worked out again.
        emit geometryPickingRequested(true);
    }
}

std::vector<PropertyPanel::PickMode> PropertyPanel::pickModes(const document::Operation& op) {
    const strategies::StrategyInfo* info = strategies::findStrategy(op.type);
    if (!info) {
        return {};
    }
    switch (strategies::geometryUseOf(*info, op.parameters)) {
    case strategies::GeometryUse::FacesOrEdges: // 2D and rotary contours
    case strategies::GeometryUse::Edges:        // chamfers
        return {PickMode::Contour, PickMode::OpenContour};
    default:
        return {};
    }
}

QString PropertyPanel::pickPromptFor(PickMode mode) const {
    switch (mode) {
    case PickMode::Contour:
        return tr("Click an edge to add or remove its whole outline, or a face; Shift-click takes "
                  "one edge; Done or Esc finishes");
    case PickMode::OpenContour:
        return openChain_.empty()
                   ? tr("Click the edges of an open contour one after another; Enter, a "
                        "double-click or Finish ends it, Esc drops it")
                   : tr("Open contour: %n edge(s). Click the next edge at one of its ends (an "
                        "end again takes it off); Enter, a double-click or Finish ends it, Esc "
                        "drops it",
                        "", static_cast<int>(openChain_.size()));
    }
    return {};
}

void PropertyPanel::setOpenChain(std::vector<document::ShapeRef> chain) {
    const bool was = !openChain_.empty();
    openChain_ = std::move(chain);
    if (was || !openChain_.empty()) {
        emit openContourPicking(!openChain_.empty());
        showGeometryMarks();
        refreshLater(); // the Finish button
    }
}

void PropertyPanel::openContourClick(const document::Operation& op, const Setup& setup,
                                     const document::ShapeRef& ref) {
    hoverRefused_ = false; // what the click says replaces what the hover said, and stays
    promptEdge_ = std::pair{ref.modelId, ref.index};
    if (ref.type != cad::SubShapeType::Edge) {
        emit pickPrompt(tr("An open contour is made of edges: click an edge"));
        return;
    }
    // An end clicked again: taken off.
    if (!openChain_.empty() &&
        (openChain_.back().sameShape(ref) || openChain_.front().sameShape(ref))) {
        std::vector<document::ShapeRef> chain = openChain_;
        std::erase_if(chain, [&](const document::ShapeRef& r) { return r.sameShape(ref); });
        setOpenChain(std::move(chain));
        emit pickPrompt(pickPromptFor(PickMode::OpenContour));
        return;
    }
    if (holds(openChain_, ref)) {
        emit pickPrompt(tr("Only an end of the open contour can be taken off: click its first "
                           "or last edge"));
        return;
    }
    // An edge of the list: its item is taken out, as in the other modes.
    if (holds(op.geometry, ref)) {
        std::vector<document::ShapeRef> geometry = op.geometry;
        toggleItem(geometry, {ref});
        const Uuid id = op.id;
        commit("Pick operation geometry", [&](Project& pr) {
            if (document::Operation* o = pr.findOperation(id)) {
                o->geometry = geometry;
            }
        });
        return;
    }
    // An edge away from the ends brings the edges between: one step of the open contour.
    document::OpenContourJoin join = joinOpenChain(op, setup, ref);
    if (join.result != cad::OpenChainJoin::Result::Joined) {
        emit pickPrompt(openChainRefusal(join));
        return;
    }
    setOpenChain(std::move(join.chain));
    emit pickPrompt(join.added > 1
                        ? tr("%1 (%n edge(s) added to join the one clicked)", "", join.added - 1)
                              .arg(pickPromptFor(PickMode::OpenContour))
                        : pickPromptFor(PickMode::OpenContour));
}

document::OpenContourJoin PropertyPanel::joinOpenChain(const document::Operation& op,
                                                       const Setup& setup,
                                                       const document::ShapeRef& ref) const {
    using Result = cad::OpenChainJoin::Result;
    const Setup frame = document::operationSetup(setup, op);
    document::OpenContourJoin join =
        document::joinOpenContour(*doc_, frame, openChain_, ref, op.geometry, kChainTolerance);
    if (join.result != Result::Joined) {
        return join;
    }
    // What the contour will be: one open chain across the tool axis.
    const auto chained = document::contourChain(*doc_, frame, join.chain, kChainTolerance);
    if (!chained || chained->path.isClosed()) {
        join.result = chained ? Result::Closes : Result::Invalid;
        join.chain.clear();
        join.added = 0;
    }
    return join;
}

QString PropertyPanel::openChainRefusal(const document::OpenContourJoin& join) const {
    switch (join.result) {
    case cad::OpenChainJoin::Result::Joined:
        return {};
    case cad::OpenChainJoin::Result::Closes:
        return tr("That edge would close the open contour: an open contour stays open (the "
                  "Closed mode picks closed contours)");
    case cad::OpenChainJoin::Result::NoPath:
        return tr("No path of edges joins that edge to an end of the open contour without "
                  "closing it: click another, or Finish (Enter)");
    case cad::OpenChainJoin::Result::Invalid:
        break;
    }
    return openChain_.empty() ? tr("That edge cannot make a contour (it runs along the tool axis): "
                                   "click another")
                              : tr("That edge cannot join the open contour (it is on another model "
                                   "or runs along the tool axis): click another, or Finish "
                                   "(Enter)");
}

void PropertyPanel::finishOpenContour() {
    if (openChain_.empty()) {
        return;
    }
    std::vector<document::ShapeRef> chain = std::move(openChain_);
    setOpenChain({});
    if (!geometryPick_ || !doc_) {
        return;
    }
    const Uuid id = *geometryPick_;
    commit("Add open contour", [&](Project& pr) {
        if (document::Operation* o = pr.findOperation(id)) {
            const int number = nextContour(o->geometry);
            for (document::ShapeRef r : chain) {
                if (!holds(o->geometry, r)) {
                    r.contour = number;
                    r.side = document::GeometrySide::Default;
                    r.reverse = false;
                    r.extendStart = 0.0;
                    r.extendEnd = 0.0;
                    o->geometry.push_back(r);
                }
            }
        }
    });
    if (pickMode_ == PickMode::OpenContour && geometryPick_) {
        emit pickPrompt(pickPromptFor(PickMode::OpenContour));
    }
}

void PropertyPanel::stopGeometryPick() {
    if (geometryPick_) {
        finishOpenContour(); // Done ends an open contour being picked
        geometryPick_.reset();
        updatePicking();
        emit geometryPickingRequested(false);
        emit pickPrompt(QString());
        refreshLater();
    }
}

void PropertyPanel::buildHeights(QFormLayout* form, const document::Operation& op,
                                 const Setup& setup) {
    using document::HeightRef;
    using document::HeightSetting;
    const std::string& type = op.type;
    if (type.rfind("turn_", 0) == 0 || type == "bar_pull" || type == "spindle_transfer") {
        return; // turning works on its own geometry, and a bar pull on the bar's front
    }
    const bool holes = document::isHoleOperation(type);
    const bool topBottom = document::usesTopAndBottom(type);
    const Uuid id = op.id;
    // Every height shows what it is measured from: a Default setting (files of earlier
    // versions) as the value it stands for.
    const document::OperationHeights effective = document::effectiveHeights(op);

    auto label = [&](HeightRef ref) -> QString {
        switch (ref) {
        case HeightRef::Default: // never shown: effectiveHeights() replaces it
        case HeightRef::StockTop:
            return tr("Top of stock");
        case HeightRef::StockBottom:
            return tr("Bottom of stock");
        case HeightRef::PartTop:
            return tr("Top of part");
        case HeightRef::PartBottom:
            return tr("Bottom of part");
        case HeightRef::Geometry:
            return tr("Selected geometry");
        case HeightRef::Origin:
            return tr("WCS zero");
        case HeightRef::Clearance:
            return tr("Clearance height");
        case HeightRef::Retract:
            return tr("Retract height");
        case HeightRef::TopHeight:
            return tr("Top height");
        case HeightRef::Picked:
            return tr("Picked face / edge");
        case HeightRef::HoleTop:
            return tr("Each hole's top");
        case HeightRef::HoleBottom:
            return tr("Each hole's bottom");
        }
        return {};
    };
    struct Row {
        QString name;
        HeightSetting document::OperationHeights::*field;
        std::vector<HeightRef> refs;
        QString help;
    };
    using R = HeightRef;
    std::vector<Row> rows = {
        {tr("Clearance"),
         &document::OperationHeights::clearance,
         {R::Retract, R::StockTop, R::PartTop, R::Origin},
         tr("Safe height for rapid moves between regions and to and from the operation")},
        {tr("Retract"),
         &document::OperationHeights::retract,
         {R::StockTop, R::PartTop, R::Clearance, R::TopHeight, R::Origin},
         strategies::isProbingStrategy(type)
             ? tr("Height the probe rapids to above each touch; below it, it moves only by "
                  "protected moves")
             : tr("Height the tool rapids to between cuts within the operation")},
    };
    if (strategies::isProbingStrategy(type)) {
        // A probe has no feed height: it goes down from the retract height by protected moves.
    } else if (holes) {
        rows.push_back({tr("Feed (R plane)"),
                        &document::OperationHeights::feed,
                        {R::HoleTop, R::Retract, R::TopHeight, R::StockTop, R::PartTop, R::Origin},
                        tr("Where the hole cycles start feeding and retract to between pecks "
                           "(the R plane): above each hole's own top, or one height for all")});
    } else {
        rows.push_back({tr("Feed"),
                        &document::OperationHeights::feed,
                        {R::Retract, R::TopHeight, R::StockTop, R::PartTop, R::Origin},
                        tr("Where the rapid down into the operation's top ends and feeding "
                           "starts; lower levels start just above the level before")});
    }
    if (topBottom) {
        rows.push_back({tr("Top"),
                        &document::OperationHeights::top,
                        {R::StockTop, R::PartTop, R::Geometry, R::Origin},
                        tr("Top of the material the operation cuts")});
        rows.push_back(
            {tr("Bottom"),
             &document::OperationHeights::bottom,
             {R::PartBottom, R::Geometry, R::StockBottom, R::TopHeight, R::PartTop, R::Origin},
             tr("Final depth of the operation")});
    } else if (document::usesHoleBottom(type)) {
        rows.push_back(
            {tr("Bottom"),
             &document::OperationHeights::bottom,
             {R::HoleTop, R::HoleBottom, R::PartBottom, R::StockBottom, R::PartTop, R::Origin},
             type == "threadmill"
                 ? tr("Where the thread ends: measured from each hole's (or boss's) own top or "
                      "bottom, so holes at different heights each get theirs, or one height for "
                      "all. The tool stops at a hole's bottom")
             : type == "tap"
                 ? tr("Where the tap stops: measured from each hole's own top or bottom, so "
                      "holes at different heights each get theirs, or one height for all. The "
                      "tap stops at a hole's bottom")
                 : tr("How deep the tool goes: measured from each hole's own top or bottom, so "
                      "holes at different heights each get theirs, or one height for all. "
                      "Never above a hole's top")});
    }
    const strategies::StrategyInfo* info = strategies::findStrategy(type);
    // 3D roughing and finishing select geometry only while their boundary is faces or contours.
    const bool geometry = info && strategies::selectsGeometry(*info, op.parameters);
    int rowIndex = 0;
    for (Row row : rows) {
        const HeightSetting current = effective.*row.field;
        if (std::find(row.refs.begin(), row.refs.end(), current.from) == row.refs.end() &&
            current.from != R::Picked) {
            row.refs.push_back(current.from); // one the row no longer offers: shown while used
        }
        if (!geometry && current.from != R::Geometry) {
            std::erase(row.refs, R::Geometry); // the operation selects no geometry
        }
        // Last in every list: a picked face or edge. Until the row uses one, choosing it starts
        // the pick, as the Pick button does (#89).
        row.refs.push_back(R::Picked);
        const QString pickId = QStringLiteral("height%1").arg(rowIndex++);
        const bool picking = pending_ && pending_->id == pickId;
        auto* ref = new QComboBox;
        for (const HeightRef r : row.refs) {
            ref->addItem(r == R::Picked && current.from != R::Picked ? tr("Picked face / edge…")
                                                                     : label(r),
                         static_cast<int>(r));
        }
        // While its pick waits, the row shows it chosen; cancelled, the page is rebuilt from the
        // project and shows the reference it kept.
        ref->setCurrentIndex(
            std::max(0, ref->findData(static_cast<int>(picking ? R::Picked : current.from))));
        auto* offset = new LengthSpinBox(current.offset, unit_, -100000.0);
        // Sized by the panel, not by its range, so the row fits the dock.
        offset->setSizePolicy(QSizePolicy::Ignored, offset->sizePolicy().verticalPolicy());
        offset->setMinimumWidth(50);
        // Pick: the selected face or edge, or the next one picked in the view.
        auto* pick = new QToolButton;
        pick->setText(tr("Pick"));
        pick->setCheckable(true);
        pick->setChecked(picking);
        pick->setToolTip(tr("Measure this height from a face or edge: the selected one, or the "
                            "next one you pick (the Z of its centre)"));
        auto* line = fieldRow();
        line->addWidget(ref, 3);
        line->addWidget(offset, 2);
        line->addWidget(pick);
        form->addRow(row.name, line);
        ref->setObjectName(QStringLiteral("heightFrom_") +
                           row.name.toLower().section(QLatin1Char(' '), 0, 0));
        offset->setObjectName(QStringLiteral("heightOffset_") +
                              row.name.toLower().section(QLatin1Char(' '), 0, 0));
        pick->setObjectName(QStringLiteral("heightPick_") +
                            row.name.toLower().section(QLatin1Char(' '), 0, 0));
        if (QWidget* rowLabel = form->labelForField(line)) {
            rowLabel->setToolTip(
                formatToolTip(row.help + tr("\n\nThe offset is added to the reference along the "
                                            "WCS Z."),
                              row.name));
        }
        const auto field = row.field;
        // The offset may be a formula's (issue #191): an offset typed replaces it.
        using H = document::OperationHeights;
        const std::string formulaKey =
            std::string("heights.") + (field == &H::clearance ? "clearance"
                                       : field == &H::retract ? "retract"
                                       : field == &H::feed    ? "feed"
                                       : field == &H::top     ? "top"
                                                              : "bottom");
        enableOperationFormula(offset, op, formulaKey);
        auto apply = [this, id, field, formulaKey](HeightSetting setting, bool typed = false) {
            commit("Change operation heights", [&](Project& pr) {
                if (document::Operation* o = pr.findOperation(id)) {
                    o->heights = document::effectiveHeights(*o); // all of them as shown
                    o->heights.*field = setting;
                    if (typed) {
                        o->formulas.erase(formulaKey);
                    }
                }
            });
        };
        const QString heightName = row.name.toLower();
        // The selected face or edge, or the next one picked in the view, measured with the
        // offset shown now (the page may be rebuilt before the pick: not the widget).
        auto startPick = [this, pickId, heightName, offset, apply] {
            const double off = offset->mm();
            withPick(pickId, std::nullopt,
                     tr("Pick a face or edge for the %1 height").arg(heightName),
                     [off, apply](const document::ShapeRef& shape) {
                         apply({HeightRef::Picked, off, shape});
                     });
        };
        // The reference the setting keeps: what the list shows, but while a pick waits (the list
        // showing "Picked face / edge…") the one the row has.
        auto shownFrom = [ref, current] {
            const auto from = static_cast<HeightRef>(ref->currentData().toInt());
            return from == HeightRef::Picked && current.from != HeightRef::Picked ? current.from
                                                                                  : from;
        };
        connect(ref, &QComboBox::currentIndexChanged, this,
                [this, ref, offset, apply, current, startPick, pickId] {
                    const auto from = static_cast<HeightRef>(ref->currentData().toInt());
                    if (from == HeightRef::Picked && current.from != HeightRef::Picked) {
                        startPick(); // commits now with a face or edge selected, else waits
                        return;
                    }
                    if (pending_ && pending_->id == pickId) {
                        cancelPick(); // another reference chosen while the pick waited
                        if (from == current.from) {
                            return; // the one the row has: nothing changes
                        }
                    }
                    apply({from, offset->mm(),
                           from == HeightRef::Picked ? current.shape
                                                     : std::optional<document::ShapeRef>{}});
                });
        connect(offset, &LengthSpinBox::mmChanged, this, [shownFrom, apply, current](double v) {
            const HeightRef from = shownFrom();
            apply({from, v,
                   from == HeightRef::Picked ? current.shape : std::optional<document::ShapeRef>{}},
                  true);
        });
        connect(pick, &QToolButton::clicked, this, startPick);
        // Hovering the row or editing it emphasises its plane in the view (#195).
        const QString key = row.name.toLower().section(QLatin1Char(' '), 0, 0);
        auto* watch = new HoverWatch(ref, [this, key](bool hover, bool on) {
            QString& state = hover ? heightHovered_ : heightFocused_;
            if (on) {
                state = key;
            } else if (state == key) {
                state.clear();
            }
            showHeightsOverlay();
        });
        watch->watch(ref);
        watch->watch(offset);
        watch->watch(pick);
        if (QWidget* rowLabel = form->labelForField(line)) {
            watch->watch(rowLabel);
        }
        if (current.from == R::Picked) {
            buildHeightChip(form, op, setup, key, field);
        }
    }
}

void PropertyPanel::buildHeightChip(QFormLayout* form, const document::Operation& op,
                                    const Setup& setup, const QString& key,
                                    document::HeightSetting document::OperationHeights::*field) {
    const document::HeightSetting current = document::effectiveHeights(op).*field;
    // The feature as the model has it now: its index there and its Z in the operation's frame.
    std::optional<document::ShapeRef> found;
    double z = 0.0;
    if (current.shape) {
        const document::ModelEntry* entry = doc_->project().findModel(current.shape->modelId);
        const cad::Model* model = entry ? doc_->model(entry->id) : nullptr;
        if (model) {
            try {
                if (const auto index =
                        cad::matchSubShape(*model, current.shape->type, current.shape->signature,
                                           current.shape->index)) {
                    found = *current.shape;
                    found->index = *index;
                    z = (document::modelToWcs(*entry, document::operationSetup(setup, op)) *
                         current.shape->signature.centroid)
                            .z();
                }
            } catch (const Error&) {
            }
        }
    }
    const bool face = !current.shape || current.shape->type == cad::SubShapeType::Face;
    auto* chip = new QFrame;
    chip->setObjectName(QStringLiteral("heightChip_") + key);
    chip->setFrameShape(QFrame::StyledPanel);
    auto* layout = new QHBoxLayout(chip);
    layout->setContentsMargins(4, 0, 0, 0);
    layout->setSpacing(2);
    auto* name = new QToolButton;
    name->setObjectName(QStringLiteral("heightChipName_") + key);
    name->setAutoRaise(true);
    name->setCheckable(true);
    name->setSizePolicy(QSizePolicy::Ignored, name->sizePolicy().verticalPolicy());
    if (found) {
        name->setText(
            tr("%1 · Z %2")
                .arg(face ? tr("Face %1").arg(found->index) : tr("Edge %1").arg(found->index),
                     formatLength(z, unit_, true)));
        name->setToolTip(tr("The %1 the %2 height is measured from. Hover or click to show it in "
                            "the view")
                             .arg(face ? tr("face") : tr("edge"), key));
    } else {
        name->setText(face ? tr("Picked face is missing: pick it again")
                           : tr("Picked edge is missing: pick it again"));
        name->setStyleSheet(QStringLiteral("color: #c0392b;"));
        name->setToolTip(tr("The model no longer has the face or edge this height was picked "
                            "on: pick it again, or clear it with ×"));
        name->setCheckable(false); // nothing to show
    }
    auto* clear = new QToolButton;
    clear->setObjectName(QStringLiteral("heightChipClear_") + key);
    clear->setText(QString::fromUtf8("×"));
    clear->setAutoRaise(true);
    clear->setToolTip(tr("Stop measuring the %1 height from this feature: back to its usual "
                         "reference, with the offset kept")
                          .arg(key));
    layout->addWidget(name, 1);
    layout->addWidget(clear);
    form->addRow(QString(), chip);

    std::vector<document::ShapeRef> shown;
    if (found) {
        shown.push_back(*found);
    }
    name->setChecked(found && chipPinned_ == key);
    if (name->isChecked()) {
        setChipHighlight(shown); // the page was rebuilt with its highlight on
    }
    auto* watch = new HoverWatch(chip, [this, key, shown](bool hover, bool on) {
        if (!hover || !chipPinned_.isEmpty()) {
            return; // a click keeps it highlighted
        }
        setChipHighlight(on ? shown : std::vector<document::ShapeRef>{});
    });
    watch->watch(chip);
    connect(name, &QToolButton::toggled, this, [this, name, key, shown](bool on) {
        if (on) {
            // One chip highlights at a time: the one pinned before lets go.
            for (auto* other : widget()->findChildren<QToolButton*>()) {
                if (other != name && other->isChecked() &&
                    other->objectName().startsWith(QStringLiteral("heightChipName_"))) {
                    const QSignalBlocker block(other);
                    other->setChecked(false);
                }
            }
        } else if (chipPinned_ != key) {
            return; // let go for another chip
        }
        chipPinned_ = on && !shown.empty() ? key : QString();
        setChipHighlight(on ? shown : std::vector<document::ShapeRef>{});
    });
    const Uuid id = op.id;
    connect(clear, &QToolButton::clicked, this, [this, id, field] {
        chipPinned_.clear();
        setChipHighlight({});
        commit("Clear picked height", [&](Project& pr) {
            if (document::Operation* o = pr.findOperation(id)) {
                const double offset = (document::effectiveHeights(*o).*field).offset;
                o->heights = document::effectiveHeights(*o); // all of them as shown
                document::HeightSetting reset = document::defaultHeights(*o).*field;
                reset.offset = offset;
                o->heights.*field = reset;
            }
        });
    });
}

void PropertyPanel::setChipHighlight(const std::vector<document::ShapeRef>& shapes) {
    if (shapes == chipHighlight_) {
        return;
    }
    chipHighlight_ = shapes;
    emit featureHighlighted(isVisible() ? shapes : std::vector<document::ShapeRef>{});
}

void PropertyPanel::showEvent(QShowEvent* event) {
    QScrollArea::showEvent(event);
    showHeightsOverlay();
    emit featureHighlighted(chipHighlight_);
}

void PropertyPanel::hideEvent(QHideEvent* event) {
    QScrollArea::hideEvent(event);
    showHeightsOverlay();
    emit featureHighlighted({});
}

void PropertyPanel::showHeightsOverlay() {
    const QWidget* tab = tabs_ ? tabs_->currentWidget() : nullptr;
    const bool onHeights = isVisible() && tab &&
                           tab->objectName() == QStringLiteral("tab_heights") &&
                           !pending_.has_value();
    emit limitRingsShown(onHeights ? limitRings_ : std::vector<view::LimitRing>{});
    std::vector<view::HeightPlane> planes;
    if (onHeights) {
        const QString& emphasis = heightHovered_.isEmpty() ? heightFocused_ : heightHovered_;
        for (const auto& [key, plane] : heightPlanes_) {
            planes.push_back(plane);
            planes.back().emphasized = key == emphasis;
        }
    }
    emit heightPlanesShown(planes);
}

void PropertyPanel::buildLimits(QFormLayout* form, const document::Operation& op,
                                const Setup& setup) {
    using document::LimitEnd;
    using document::LimitRef;
    using document::LimitSetting;
    if (!document::usesAxialLimits(op.type)) {
        return;
    }
    const Uuid id = op.id;
    // Which way the Front is, and the values the settings come to.
    std::optional<document::AxialLimitValues> values;
    QString problem;
    try {
        values = document::operationLimits(*doc_, setup, op);
    } catch (const Error& e) {
        problem = QString::fromUtf8(e.what());
    }
    const bool lathe = document::machineFor(doc_->project(), setup).isLathe();
    const QString axisName = lathe ? QStringLiteral("Z") : QStringLiteral("X");
    QString frontWay;
    QString backWay;
    if (values) {
        frontWay = (values->frontSign > 0 ? QStringLiteral("+") : QStringLiteral("−")) + axisName;
        backWay = (values->frontSign > 0 ? QStringLiteral("−") : QStringLiteral("+")) + axisName;
    }

    QLabel* title = mutedCaption(tr("Limits along the rotary axis"));
    title->setObjectName(QStringLiteral("limitsTitle"));
    title->setContentsMargins(0, form->rowCount() > 0 ? 6 : 0, 0, 0);
    title->setToolTip(tr("Where along the part the tool may cut. The Back is the end at the "
                         "workholding (the chuck or faceplate), the Front the free end, towards a "
                         "tailstock. Offsets go into the range: a positive one moves a limit "
                         "towards the other, a negative one out past its reference."));
    form->addRow(title);

    auto label = [](LimitRef ref) -> QString {
        switch (ref) {
        case LimitRef::PartFront:
            return tr("Front of part");
        case LimitRef::PartBack:
            return tr("Back of part");
        case LimitRef::StockFront:
            return tr("Front of stock");
        case LimitRef::StockBack:
            return tr("Back of stock");
        case LimitRef::Workholding:
            return tr("Workholding face");
        case LimitRef::Origin:
            return tr("WCS zero");
        case LimitRef::Picked:
            return tr("Picked face / edge");
        }
        return {};
    };
    struct Row {
        QString name;
        QString key;
        LimitSetting document::OperationLimits::*field;
        std::vector<LimitRef> refs;
        QString help;
    };
    using R = LimitRef;
    const std::vector<Row> rows = {
        {frontWay.isEmpty() ? tr("Front") : tr("Front (%1)").arg(frontWay),
         QStringLiteral("front"),
         &document::OperationLimits::front,
         {R::PartFront, R::StockFront, R::PartBack, R::StockBack, R::Origin},
         tr("The free end of the range, away from the workholding (towards a tailstock)")},
        {backWay.isEmpty() ? tr("Back") : tr("Back (%1)").arg(backWay),
         QStringLiteral("back"),
         &document::OperationLimits::back,
         {R::Workholding, R::PartBack, R::StockBack, R::PartFront, R::StockFront, R::Origin},
         tr("The end of the range at the workholding (the chuck or faceplate)")},
    };
    for (Row row : rows) {
        const LimitSetting current = op.limits.*row.field;
        if (std::find(row.refs.begin(), row.refs.end(), current.from) == row.refs.end()) {
            row.refs.push_back(current.from); // a picked face, say: shown while used
        }
        if (!setup.workholding && current.from != R::Workholding) {
            std::erase(row.refs, R::Workholding);
        }
        auto* ref = new QComboBox;
        for (const LimitRef r : row.refs) {
            ref->addItem(label(r), static_cast<int>(r));
        }
        ref->setCurrentIndex(std::max(0, ref->findData(static_cast<int>(current.from))));
        auto* offset = new LengthSpinBox(current.offset, unit_, -100000.0);
        offset->setSizePolicy(QSizePolicy::Ignored, offset->sizePolicy().verticalPolicy());
        offset->setMinimumWidth(50);
        offset->setToolTip(tr("Into the range: positive moves the limit towards the other one, "
                              "negative out past its reference"));
        const QString pickId = QStringLiteral("limit_") + row.key;
        auto* pick = new QToolButton;
        pick->setText(tr("Pick"));
        pick->setCheckable(true);
        pick->setChecked(pending_ && pending_->id == pickId);
        pick->setToolTip(tr("Measure this limit from a face or edge: the selected one, or the "
                            "next one you pick (its centre along the axis)"));
        auto* end = new QComboBox;
        end->addItem(tr("Open"), static_cast<int>(LimitEnd::Open));
        end->addItem(tr("Stop"), static_cast<int>(LimitEnd::Stop));
        end->setItemData(0,
                         tr("What reaches the limit is open there: the tool runs out past it, "
                            "as at the part's ends"),
                         Qt::ToolTipRole);
        end->setItemData(1,
                         tr("The tool's edge, not its centre, stops at the limit: nothing past "
                            "it is cut, by leads, ramps or links either"),
                         Qt::ToolTipRole);
        end->setCurrentIndex(current.end == LimitEnd::Stop ? 1 : 0);
        ref->setObjectName(QStringLiteral("limitFrom_") + row.key);
        offset->setObjectName(QStringLiteral("limitOffset_") + row.key);
        pick->setObjectName(QStringLiteral("limitPick_") + row.key);
        end->setObjectName(QStringLiteral("limitEnd_") + row.key);
        auto* line = fieldRow();
        line->addWidget(ref, 3);
        line->addWidget(offset, 2);
        line->addWidget(pick);
        form->addRow(row.name, line);
        form->addRow(QString(), end);
        if (QWidget* rowLabel = form->labelForField(line)) {
            rowLabel->setToolTip(formatToolTip(
                row.help + tr("\n\nThe offset goes into the range from the reference. Open: the "
                              "tool runs out past the limit. Stop: the tool's edge stays inside "
                              "it."),
                row.name));
        }
        const auto field = row.field;
        // The offset may be a formula's (issue #191): an offset typed replaces it.
        const std::string formulaKey = "limits." + row.key.toStdString();
        enableOperationFormula(offset, op, formulaKey);
        auto apply = [this, id, field, formulaKey](LimitSetting setting, bool typed = false) {
            commit("Change operation limits", [&](Project& pr) {
                if (document::Operation* o = pr.findOperation(id)) {
                    o->limits.*field = setting;
                    if (typed) {
                        o->formulas.erase(formulaKey);
                    }
                }
            });
        };
        auto settingNow = [ref, offset, end, current] {
            const auto from = static_cast<LimitRef>(ref->currentData().toInt());
            return LimitSetting{from, offset->mm(),
                                from == LimitRef::Picked ? current.shape
                                                         : std::optional<document::ShapeRef>{},
                                static_cast<LimitEnd>(end->currentData().toInt())};
        };
        connect(ref, &QComboBox::currentIndexChanged, this,
                [apply, settingNow] { apply(settingNow()); });
        connect(offset, &LengthSpinBox::mmChanged, this,
                [apply, settingNow](double) { apply(settingNow(), true); });
        connect(end, &QComboBox::currentIndexChanged, this,
                [apply, settingNow] { apply(settingNow()); });
        const QString limitName = row.key == QStringLiteral("front") ? tr("Front") : tr("Back");
        connect(pick, &QToolButton::clicked, this, [this, pickId, limitName, offset, end, apply] {
            const double off = offset->mm();
            const auto how = static_cast<LimitEnd>(end->currentData().toInt());
            withPick(pickId, std::nullopt,
                     tr("Pick a face or edge for the %1 limit").arg(limitName),
                     [off, how, apply](const document::ShapeRef& shape) {
                         apply({LimitRef::Picked, off, shape, how});
                     });
        });
    }
    auto* summary = new QLabel;
    summary->setObjectName(QStringLiteral("limitsSummary"));
    summary->setWordWrap(true);
    if (values) {
        summary->setText(tr("Front at %1%2, Back at %1%3")
                             .arg(axisName, formatLength(values->front, unit_, false),
                                  formatLength(values->back, unit_, true)));
    } else {
        summary->setText(problem);
        summary->setStyleSheet(QStringLiteral("color: #e64d40;"));
    }
    form->addRow(QString(), summary);

    // The rings drawn in the view while the Heights tab is open.
    limitRings_.clear();
    if (values) {
        const Transform3 wcsToProject = document::operationSetup(setup, op).wcs.toParent();
        const Vec3 axis = (wcsToProject.linear() * values->axis).normalized();
        double radius = 10.0;
        if (const auto stock = doc_->stockShape(setup.id)) {
            const geom3d::Aabb3 b = stock->bounds();
            for (int i = 0; i < 8; ++i) {
                const Vec3 c((i & 1) ? b.max.x() : b.min.x(), (i & 2) ? b.max.y() : b.min.y(),
                             (i & 4) ? b.max.z() : b.min.z());
                const Vec3 w = wcsToProject.inverse() * c;
                radius = std::max(radius, (w - w.dot(values->axis) * values->axis).norm());
            }
        }
        radius += 3.0;
        // The labels go on each ring's spoke towards the operator (WCS -Y) at the axis' height,
        // below the heights' labels, which are over the part (#272), and part way out: the ring
        // itself reaches the edge of the view as it is fitted. Any way across on an axis along Y.
        Vec3 side = -Vec3::UnitY() + values->axis.y() * values->axis;
        side = side.norm() > 1e-6 ? side.normalized() : values->axis.unitOrthogonal();
        for (const auto& [at, name, stops] :
             {std::tuple{values->front, tr("Front"), values->frontStops},
              std::tuple{values->back, tr("Back"), values->backStops}}) {
            view::LimitRing ring;
            ring.centre = wcsToProject * Vec3(at * values->axis);
            ring.axis = axis;
            ring.radius = radius;
            ring.labelAt = wcsToProject * Vec3(at * values->axis + 0.6 * radius * side);
            // Its position, as the heights show theirs (#272).
            ring.label =
                QStringLiteral("%1 %2").arg(name, formatLength(at, unit_, false)).toStdString();
            ring.stop = stops;
            limitRings_.push_back(std::move(ring));
        }
    }
}

void PropertyPanel::buildHeightProblems(QFormLayout* form, const document::Operation& op,
                                        const Setup& setup) {
    const std::string& type = op.type;
    if (type.rfind("turn_", 0) == 0 || type == "bar_pull" || type == "spindle_transfer") {
        return; // no heights (buildHeights)
    }
    // What the settings come to.
    QString summary;
    try {
        const document::OperationHeightValues hv = document::operationHeights(*doc_, setup, op);
        buildHeightPlanes(op, setup, hv);
        QStringList parts;
        parts << tr("clearance %1").arg(formatLength(hv.clearance, unit_, false))
              << tr("retract %1").arg(formatLength(hv.retract, unit_, false));
        if (hv.feed) {
            parts << tr("feed %1").arg(formatLength(*hv.feed, unit_, false));
        } else if (hv.holeFeed) {
            parts << tr("feed %1 above each hole").arg(formatLength(*hv.holeFeed, unit_, false));
        }
        if (hv.top) {
            parts << tr("top %1").arg(formatLength(*hv.top, unit_, false));
        }
        if (hv.bottom) {
            parts << tr("bottom %1").arg(formatLength(*hv.bottom, unit_, false));
        }
        QStringList lines;
        for (const auto& w : hv.warnings) {
            lines << QString::fromStdString(w);
        }
        summary = lines.join(QStringLiteral("\n"));
    } catch (const Error& e) {
        summary = QString::fromUtf8(e.what());
    }
    // Only what is wrong with the heights (the values are in the fields above).
    if (!summary.isEmpty()) {
        auto* problems = new QLabel(summary);
        problems->setWordWrap(true);
        problems->setStyleSheet(QStringLiteral("color: #c0392b"));
        form->addRow(QString(), problems);
    }
}

void PropertyPanel::buildHeightPlanes(const document::Operation& op, const Setup& setup,
                                      const document::OperationHeightValues& hv) {
    heightPlanes_.clear();
    heightsFromToolpath_ = false;
    // Each height in the colour of the toolpath moves it governs, as the view's colours are set
    // (Preferences): rapids at Clearance, links at Retract, plunges from Feed, cuts from Top,
    // leads down to the Bottom.
    const view::Colors colours = ViewColors::load().sceneColors();
    const std::uint32_t kClearance = colours.rapid;
    const std::uint32_t kRetract = colours.link;
    const std::uint32_t kFeed = colours.plunge;
    const std::uint32_t kTop = colours.cut;
    const std::uint32_t kBottom = colours.lead;
    document::HeightsArea where = document::heightsArea(*doc_, setup, op);
    std::vector<double> cycleFeed; // per hole of a spindle's toolpath: its R plane
    if (where.spindleAxis) {
        // A lathe's spindle drilling: the hole its toolpath drills, at the heights its cycles
        // have (generation found them); none until it is generated.
        heightsFromToolpath_ = true;
        const ToolpathIssues generated =
            toolpathIssues_ ? toolpathIssues_(op.id) : ToolpathIssues{};
        const tooling::Tool* tool =
            op.toolId ? doc_->project().tools.findTool(*op.toolId) : nullptr;
        if (generated.path) {
            const toolpath::Toolpath& path = *generated.path;
            for (const toolpath::Move& m : path.moves) {
                if (m.kind != toolpath::MoveKind::Cycle || m.cycle < 0 ||
                    m.cycle >= static_cast<int>(path.cycles.size())) {
                    continue;
                }
                const toolpath::DrillCycle& c = path.cycles[static_cast<std::size_t>(m.cycle)];
                where.holes.push_back(
                    {m.end.head<2>(), c.topZ, c.bottomZ, tool ? tool->mill.diameter : 0.0});
                cycleFeed.push_back(c.retractZ);
            }
        }
    }
    geom2d::Aabb2 area = where.area;
    if (area.isEmpty()) {
        area.extend(Vec2(-25.0, -25.0)); // nothing to measure: around the WCS zero
        area.extend(Vec2(25.0, 25.0));
    }
    // A little past the area, so a plane at the part's top shows beside its edges.
    const double pad = 2.0 + 0.05 * std::max(area.size().x(), area.size().y());
    const Vec2 lo = area.min - Vec2(pad, pad);
    const Vec2 hi = area.max + Vec2(pad, pad);
    const Transform3 toProject = document::operationSetup(setup, op).wcs.toParent();
    int labelSlot = 0; // labels along the near edge, apart, for heights that are close
    auto plane = [&](const QString& key, const QString& name, double z, std::uint32_t colour) {
        view::HeightPlane p;
        p.outlines.push_back(
            {toProject * Vec3(lo.x(), lo.y(), z), toProject * Vec3(hi.x(), lo.y(), z),
             toProject * Vec3(hi.x(), hi.y(), z), toProject * Vec3(lo.x(), hi.y(), z)});
        const double x = hi.x() + 0.02 * (hi.x() - lo.x());
        const double y = lo.y() + (hi.y() - lo.y()) * (0.1 + 0.2 * labelSlot++);
        p.labelAt = toProject * Vec3(x, y, z);
        p.label = QStringLiteral("%1 %2").arg(name, formatLength(z, unit_, false)).toStdString();
        p.colour = colour;
        heightPlanes_.emplace_back(key, std::move(p));
    };
    // Marks at each hole: a ring a little wider than the hole at `z(hole)`.
    auto marks = [&](const QString& key, const QString& label, auto z, std::uint32_t colour) {
        if (where.holes.empty()) {
            return;
        }
        view::HeightPlane p;
        for (const document::HeightsArea::Hole& h : where.holes) {
            const double r = (h.diameter > 0.0 ? h.diameter / 2.0 : 2.0) + 1.5;
            std::vector<Vec3> ring;
            constexpr int n = 32;
            for (int k = 0; k < n; ++k) {
                const double a = 2.0 * kPi * k / n;
                ring.push_back(toProject * Vec3(h.position.x() + r * std::cos(a),
                                                h.position.y() + r * std::sin(a), z(h)));
            }
            p.outlines.push_back(std::move(ring));
        }
        const document::HeightsArea::Hole& first = where.holes.front();
        const double r = (first.diameter > 0.0 ? first.diameter / 2.0 : 2.0) + 1.5;
        p.labelAt = toProject * Vec3(first.position.x() + r + 1.0, first.position.y(), z(first));
        p.label = label.toStdString();
        p.colour = colour;
        heightPlanes_.emplace_back(key, std::move(p));
    };
    using Hole = document::HeightsArea::Hole;
    plane(QStringLiteral("clearance"), tr("Clearance"), hv.clearance, kClearance);
    plane(QStringLiteral("retract"), tr("Retract"), hv.retract, kRetract);
    // The heights a spindle's cycles have, as generated: one hole, so its values in the labels.
    const auto atHole = [&](const Hole& h) {
        return static_cast<std::size_t>(&h - where.holes.data());
    };
    const auto value = [&](double z) {
        return formatLength(z, unit_, false);
    };
    // A hole operation's heights are at each hole, as generation applies them: a Feed height
    // (the R plane) never below a hole's top; a tap or a thread mill stops at a hole's bottom.
    const bool atHoles =
        document::isHoleOperation(op.type) && !where.spindleAxis && !where.holes.empty();
    const bool toHoleBottom = op.type == "tap" || op.type == "threadmill";
    const auto stopAt = [toHoleBottom](const Hole& h, double z) {
        return toHoleBottom ? std::max(z, h.bottom) : z;
    };
    if (hv.feed && atHoles) {
        const double feed = *hv.feed;
        marks(
            QStringLiteral("feed"), tr("Feed %1 (at least each hole's top)").arg(value(feed)),
            [feed](const Hole& h) { return std::max(feed, h.top); }, kFeed);
    } else if (hv.feed) {
        plane(QStringLiteral("feed"), tr("Feed"), *hv.feed, kFeed);
    } else if (where.spindleAxis && !cycleFeed.empty()) {
        marks(
            QStringLiteral("feed"), tr("Feed (R plane) %1").arg(value(cycleFeed.front())),
            [&](const Hole& h) { return cycleFeed[atHole(h)]; }, kFeed);
    } else if (hv.holeFeed) {
        const double above = *hv.holeFeed;
        marks(
            QStringLiteral("feed"),
            tr("Feed %1 above each hole").arg(formatLength(above, unit_, false)),
            [above](const Hole& h) { return h.top + above; }, kFeed);
    }
    if (hv.top) {
        plane(QStringLiteral("top"), tr("Top"), *hv.top, kTop);
    } else if (where.spindleAxis && !where.holes.empty()) {
        marks(
            QStringLiteral("top"), tr("Hole top %1").arg(value(where.holes.front().top)),
            [](const Hole& h) { return h.top; }, kTop);
    } else if (document::isHoleOperation(op.type)) {
        marks(QStringLiteral("top"), tr("Hole top"), [](const Hole& h) { return h.top; }, kTop);
    }
    if (hv.bottom && atHoles) {
        const double bottom = *hv.bottom;
        marks(
            QStringLiteral("bottom"),
            (toHoleBottom ? tr("Bottom %1 (no deeper than each hole's bottom)") : tr("Bottom %1"))
                .arg(value(bottom)),
            [&stopAt, bottom](const Hole& h) { return stopAt(h, bottom); }, kBottom);
    } else if (hv.bottom) {
        plane(QStringLiteral("bottom"), tr("Bottom"), *hv.bottom, kBottom);
    } else if (where.spindleAxis && !where.holes.empty()) {
        // The cycle's bottom is the Bottom height as applied: no offset to add.
        marks(
            QStringLiteral("bottom"), tr("Bottom %1").arg(value(where.holes.front().bottom)),
            [](const Hole& h) { return h.bottom; }, kBottom);
    } else if (hv.holeBottomFrom) {
        const bool fromTop = *hv.holeBottomFrom == document::HeightRef::HoleTop;
        const double offset = hv.holeBottomOffset;
        marks(
            QStringLiteral("bottom"),
            (fromTop ? tr("Bottom %1 from each hole's top")
                     : tr("Bottom %1 from each hole's bottom"))
                .arg(formatLength(offset, unit_, false)),
            [&stopAt, fromTop, offset](const Hole& h) {
                return stopAt(h, (fromTop ? h.top : h.bottom) + offset);
            },
            kBottom);
    }
}

void PropertyPanel::buildOrientation(QFormLayout* form, const document::Operation& op,
                                     const Setup& setup) {
    const Uuid id = op.id;
    auto edit = [this, id](const std::string& label,
                           std::function<void(document::Operation&)> change) {
        commit(label, [&](Project& pr) {
            if (document::Operation* o = pr.findOperation(id)) {
                change(*o);
            }
        });
    };
    // A rotation of the setup's WCS about its origin, never a move of it (DL-0105): from a
    // pick, or typed as turns.
    const std::optional<document::ToolOrientation>& current = op.orientation;
    const Transform3 wcsFromProject = setup.wcs.toParent().inverse();
    const Vec3 xNow = current ? current->xAxis.normalized() : Vec3(Vec3::UnitX());
    const Vec3 zNow = current ? current->zAxis.normalized() : Vec3(Vec3::UnitZ());
    auto* zFromFace = pickButton(QStringLiteral("opZFace"), tr("Z ⟂ face"));
    zFromFace->setObjectName(QStringLiteral("opZFace"));
    zFromFace->setToolTip(tr("Turns the tool axis to the outward normal of a planar face: the "
                             "selected face, or the next one you pick. The origin stays at the "
                             "setup's WCS origin"));
    connect(zFromFace, &QPushButton::clicked, this, [this, edit, wcsFromProject, xNow] {
        withPick(QStringLiteral("opZFace"), cad::SubShapeType::Face,
                 tr("Pick a planar face for the operation's tool axis"),
                 [this, edit, wcsFromProject, xNow](const document::ShapeRef& ref) {
                     const cad::Model* model = doc_->model(ref.modelId);
                     const document::ModelEntry* entry = doc_->project().findModel(ref.modelId);
                     const auto plane =
                         model && entry ? cad::facePlane(*model, ref.index) : std::nullopt;
                     if (!plane) {
                         QMessageBox::information(this, tr("Tool orientation"),
                                                  tr("The picked face is not planar."));
                         return;
                     }
                     const Transform3 toWcs = wcsFromProject * entry->placement.toParent();
                     const Vec3 nz = (toWcs.linear() * plane->normal).normalized();
                     // Keep X where it was as far as possible.
                     Vec3 x = xNow - xNow.dot(nz) * nz;
                     for (const Vec3& fallback : {Vec3(Vec3::UnitX()), Vec3(Vec3::UnitY())}) {
                         if (x.norm() < 1e-6) {
                             x = fallback - fallback.dot(nz) * nz;
                         }
                     }
                     edit("Orient operation to face", [&](document::Operation& o) {
                         document::ToolOrientation t =
                             o.orientation.value_or(document::ToolOrientation{});
                         t.xAxis = x.normalized();
                         t.zAxis = nz;
                         o.orientation = t;
                     });
                 });
    });
    auto* xFromEdge = pickButton(QStringLiteral("opXEdge"), tr("X ∥ edge"));
    xFromEdge->setObjectName(QStringLiteral("opXEdge"));
    xFromEdge->setToolTip(tr("Turns the operation's +X about the tool axis along a straight "
                             "edge: the selected edge, or the next one you pick; again on the "
                             "same edge reverses X"));
    connect(xFromEdge, &QPushButton::clicked, this, [this, edit, wcsFromProject, xNow, zNow] {
        withPick(QStringLiteral("opXEdge"), cad::SubShapeType::Edge,
                 tr("Pick a straight edge for the operation's X direction"),
                 [this, edit, wcsFromProject, xNow, zNow](const document::ShapeRef& ref) {
                     const document::ModelEntry* entry = doc_->project().findModel(ref.modelId);
                     if (!entry || ref.signature.direction.isZero()) {
                         QMessageBox::information(this, tr("Tool orientation"),
                                                  tr("Pick a straight edge."));
                         return;
                     }
                     Vec3 x = wcsFromProject.linear() * entry->placement.toParent().linear() *
                              ref.signature.direction;
                     x -= x.dot(zNow) * zNow;
                     if (x.norm() < 1e-6) {
                         QMessageBox::information(
                             this, tr("Tool orientation"),
                             tr("Pick a straight edge that is not parallel to the tool axis."));
                         return;
                     }
                     x.normalize();
                     if (std::abs(x.dot(xNow)) > 1.0 - 1e-9) {
                         x = -xNow;
                     } else if (x.dot(xNow) < 0.0) {
                         x = -x;
                     }
                     edit("Orient operation X to edge", [&](document::Operation& o) {
                         document::ToolOrientation t =
                             o.orientation.value_or(document::ToolOrientation{});
                         t.zAxis = zNow;
                         t.xAxis = x;
                         o.orientation = t;
                     });
                 });
    });
    auto* orientRow = fieldRow();
    orientRow->addWidget(zFromFace);
    orientRow->addWidget(xFromEdge);
    form->addRow(tr("Orient from pick"), orientRow);

    // The turns, Tilt about the WCS X, then Lean about the tilted Y, then Spin about the tool
    // axis: they show the orientation a pick gave, and typing one turns it.
    document::OrientationAngles angles;
    try {
        angles = current ? current->angles() : document::OrientationAngles{};
    } catch (const Error&) {
        // degenerate axes: shown as no turn, typing a turn sets them right
    }
    struct Turn {
        const char* name;
        const char* label;
        const char* tip;
        double document::OrientationAngles::*angle;
    };
    static const Turn kTurns[] = {
        {"opTilt", QT_TR_NOOP("Tilt"),
         QT_TR_NOOP("Turns the setup's WCS about its X axis (on a 4th axis about X, the A "
                    "index). Applied first"),
         &document::OrientationAngles::tilt},
        {"opLean", QT_TR_NOOP("Lean"),
         QT_TR_NOOP("Turns the tilted WCS about its Y axis, between -90° and 90°. Applied after "
                    "the tilt"),
         &document::OrientationAngles::lean},
        {"opSpin", QT_TR_NOOP("Spin"),
         QT_TR_NOOP("Turns the operation's X and Y about the tool axis. Applied last"),
         &document::OrientationAngles::spin},
    };
    for (const Turn& turn : kTurns) {
        auto* spin = new UnitSpinBox(Quantity::Angle, degreeText());
        spin->setObjectName(QLatin1String(turn.name));
        spin->setRange(-360.0, 360.0);
        spin->setDecimals(3);
        spin->setKeyboardTracking(false);
        spin->setValue(radToDeg(angles.*turn.angle));
        spin->setToolTip(tr(turn.tip));
        const auto member = turn.angle;
        connect(spin, &QDoubleSpinBox::valueChanged, this, [edit, member](double degrees) {
            edit("Turn operation orientation", [&](document::Operation& o) {
                document::OrientationAngles now;
                int workOffset = 0;
                if (o.orientation) {
                    workOffset = o.orientation->workOffset;
                    try {
                        now = o.orientation->angles();
                    } catch (const Error&) {
                    }
                }
                now.*member = degToRad(degrees);
                o.orientation = document::ToolOrientation::fromAngles(now, workOffset);
            });
        });
        form->addRow(tr(turn.label), spin);
    }
    auto* reset = new QPushButton(tr("Reset orientation"));
    reset->setObjectName(QStringLiteral("opResetOrientation"));
    reset->setEnabled(current.has_value());
    reset->setToolTip(tr("Clears the orientation: the operation uses the setup's WCS again"));
    connect(reset, &QPushButton::clicked, this, [edit] {
        edit("Reset operation orientation", [](document::Operation& o) { o.orientation.reset(); });
    });
    form->addRow(QString(), reset);
    if (!current) {
        return;
    }

    // The setup's: positions are worked out from the setup's work offset through the table
    // centre. Another: a work offset of its own, measured at the setup's WCS origin with the
    // machine indexed to this orientation.
    addWorkOffsetRows(form, doc_->project(), setup, current->workOffset, true, [edit](int n) {
        edit("Change operation work offset", [&](document::Operation& o) {
            if (o.orientation) {
                o.orientation->workOffset = n;
            }
        });
    });

    // What the machine does for it.
    const machine::Machine* onMachine = document::findMachineFor(doc_->project(), setup);
    if (!onMachine) {
        return; // the setup page says why
    }
    const machine::Machine& machine = *onMachine;
    auto* index = new QLabel;
    index->setWordWrap(true);
    if (machine.isLathe()) {
        // A lathe's live tool: C turns the part to the tool (DL-0063).
        const Vec3 z = op.orientation->zAxis.normalized();
        if (std::abs(z.z()) < 1e-6) {
            double c = radToDeg(std::atan2(z.y(), z.x()));
            c = c < 0.0 ? c + 360.0 : c;
            index->setText(tr("C%1°: the part turned to the tool").arg(c, 0, 'f', 3));
        } else {
            index->setText(
                tr("Along the spindle: C by the operation's holes or its Live tool axes"));
        }
        index->setToolTip(tr("Where C stands for this operation"));
        form->addRow(tr("C axis"), index);
        return;
    }
    try {
        const document::OperationIndex ix = document::operationIndex(setup, op, machine);
        QStringList words;
        const double values[] = {ix.angles.a, ix.angles.b, ix.angles.c};
        for (const char letter : machine.rotaryAxes()) {
            words << QStringLiteral("%1%2°")
                         .arg(QLatin1Char(letter))
                         .arg(radToDeg(values[letter - 'A']), 0, 'f', 3);
        }
        index->setText(words.isEmpty() ? tr("No rotary axes: the program turns about Z only")
                                       : words.join(QLatin1Char(' ')));
    } catch (const Error& e) {
        index->setText(qs(e.what()));
        index->setStyleSheet(QStringLiteral("color: #c0392b;"));
    }
    index->setToolTip(tr("The rotary positions the setup's machine indexes to for this "
                         "operation"));
    form->addRow(tr("Indexed to"), index);
}

void PropertyPanel::setTurretStation(int station) {
    turretStation_ = station;
    if (QWidget* page = widget()) {
        if (auto* button =
                page->findChild<QToolButton*>(QStringLiteral("setupStationRow%1").arg(station))) {
            button->setChecked(true);
        }
    }
}

void PropertyPanel::selectTurretStation(int station) {
    setTurretStation(station);
    emit turretStationSelected(station);
}

void PropertyPanel::buildTurretSummary(QFormLayout* form, const Setup& setup,
                                       const machine::Machine& machine) {
    const document::TurretLoad load = document::turretLoad(*doc_, setup, machine);
    const document::Project& p = doc_->project();
    // A line a station that has something on it: its block, its tool.
    QStringList lines;
    std::set<int> numbers;
    for (const document::StationBlock& b : setup.turretBlocks) {
        numbers.insert(b.station);
    }
    for (const document::TurretStation& s : load.stations) {
        numbers.insert(s.station);
    }
    for (const int n : numbers) {
        QStringList what;
        for (const document::StationBlock& b : setup.turretBlocks) {
            if (b.station == n) {
                const document::LatheFitting* f = p.findFitting(b.block);
                what << (f ? qs(f->name) : tr("a block not in the project"));
            }
        }
        for (const document::TurretStation& s : load.stations) {
            if (s.station == n) {
                const tooling::Tool* t = p.tools.findTool(s.tool);
                what << (t ? QStringLiteral("T%1  %2").arg(t->number).arg(qs(t->name))
                           : qs(s.name));
            }
        }
        lines << tr("%1: %2").arg(n).arg(what.join(QStringLiteral(", ")));
    }
    auto* summary = new QLabel(lines.isEmpty() ? tr("Nothing on the stations yet.")
                                               : lines.join(QLatin1Char('\n')));
    summary->setObjectName(QStringLiteral("setupTurretSummary"));
    summary->setWordWrap(true);
    summary->setToolTip(tr("Station: its block, its tool. Set them up in the turret window."));
    form->addRow(summary);
    for (const std::string& problem : load.problems) {
        auto* warn = new QLabel(qs(problem));
        warn->setWordWrap(true);
        warn->setStyleSheet(QStringLiteral("color: #c0392b;"));
        form->addRow(warn);
    }
    auto* open = new QPushButton(tr("Turret setup..."));
    open->setObjectName(QStringLiteral("setupTurretWindow"));
    open->setToolTip(tr("Choose each station's block and tool, and their stickout, in a window "
                        "of its own beside the turret preview: the machine with every block and "
                        "tool where the simulation puts them, the chosen station turned to the "
                        "work."));
    const Uuid id = setup.id;
    connect(open, &QPushButton::clicked, this,
            [this, id] { emit turretWindowRequested(id, turretStation_); });
    form->addRow(open);
}

void PropertyPanel::buildTurret(QFormLayout* form, const Setup& setup,
                                const machine::Machine& machine) {
    if (!turretOnly_) {
        buildTurretSummary(form, setup, machine);
        return;
    }
    const Uuid id = setup.id;
    auto edit = [this, id](const std::string& label,
                           const std::function<void(document::Setup&)>& change) {
        commit(label, [&](Project& pr) {
            if (Setup* s = pr.findSetup(id)) {
                change(*s);
            }
        });
    };
    /// The setup's entry for a tool, added when it has none.
    auto entryOf = [](document::Setup& s, const Uuid& tool) -> document::TurretEntry& {
        const auto it =
            std::find_if(s.turret.begin(), s.turret.end(),
                         [&](const document::TurretEntry& e) { return e.tool == tool; });
        if (it != s.turret.end()) {
            return *it;
        }
        document::TurretEntry entry;
        entry.tool = tool;
        s.turret.push_back(entry);
        return s.turret.back();
    };
    const document::TurretLoad load = document::turretLoad(*doc_, setup, machine);

    // Two lines per tool: the panel is narrow.
    auto* table = new QWidget;
    table->setObjectName(QStringLiteral("setupTurretTable"));
    auto* grid = new QGridLayout(table);
    grid->setContentsMargins(0, 0, 0, 0);
    grid->setHorizontalSpacing(kFieldSpacing);
    grid->setVerticalSpacing(kRowSpacing);
    grid->setColumnStretch(1, 1);
    grid->setColumnStretch(2, 1);
    int row = 0;
    auto* stationHead = new QLabel(tr("Station"));
    stationHead->setToolTip(
        tr("Evenly spaced round the turret, as many as the machine has. A tool's "
           "number is its station: the program calls it by it (T0303 for 3)."));
    auto* blockHead = new QLabel(tr("Block on it"));
    blockHead->setToolTip(tr(
        "The tooling block on the station, from the library. It is drawn on "
        "the turret, checked for collisions, and its tool sits in it. With none, a tool sits where "
        "the machine's turret has such a tool."));
    auto* toolHead = new QLabel(tr("Tool in it"));
    toolHead->setToolTip(
        tr("The tool on the station. Choosing one gives it the station's number, everywhere in "
           "the project; a tool there before takes the chosen tool's old number. A tool no "
           "operation of this setup uses rides along: (no tool) takes it out."));
    grid->addWidget(stationHead, row, 0);
    grid->addWidget(blockHead, row, 1);
    grid->addWidget(toolHead, row, 2);
    ++row;
    const QString lies = tr("Across the spindle (a shank along X), or along it (a bar or a drill)");
    const QString toSpindle =
        tr("From the turret's centre towards the spindle, in the working position: what the "
           "machine's tool setter would say. It starts from the machine's turret sizes.");
    const QString alongZ = tr("From the turret's centre along Z, in the working position. Negative "
                              "is towards the chuck.");

    // What can go on a station: the project's blocks, then the library's. Only the blocks that
    // fit are offered; one already there stays, said.
    enum BlockSource { NoBlock, ProjectBlock, LibraryBlock, ManageBlocks };
    static constexpr int kSourceRole = Qt::UserRole + 1;
    std::vector<document::FittingPackage> library;
    for (document::FittingPackage& pkg : LatheFittingLibrary::load()) {
        const document::LatheFitting* own = doc_->project().findFitting(pkg.fitting.id);
        if (pkg.fitting.kind == document::LatheFitting::Kind::Block &&
            (!own || *own != pkg.fitting)) {
            library.push_back(std::move(pkg));
        }
    }
    using Fits = std::function<bool(const document::LatheFitting&)>;
    using Chosen = std::function<void(document::Setup&, const std::optional<Uuid>&)>;
    const auto fittingBox = [&](int station, const Fits& fits, const std::optional<Uuid>& current,
                                const QString& none, const QString& misfit,
                                const std::function<QString(int)>& leftOut, const QString& label,
                                const Chosen& chosen) {
        auto* box = new QComboBox;
        box->setToolTip(blockHead->toolTip());
        box->addItem(none);
        box->setItemData(0, static_cast<int>(NoBlock), kSourceRole);
        int notFitting = 0;
        for (const document::LatheFitting& f : doc_->project().fittings) {
            if (f.kind != document::LatheFitting::Kind::Block) {
                continue;
            }
            const bool ok = fits(f);
            notFitting += ok ? 0 : 1;
            if (ok || (current && *current == f.id)) {
                box->addItem(ok ? qs(f.name) : misfit.arg(qs(f.name)), qs(f.id.toString()));
                box->setItemData(box->count() - 1, static_cast<int>(ProjectBlock), kSourceRole);
            }
        }
        bool fromLibrary = false;
        for (const document::FittingPackage& pkg : library) {
            if (!fits(pkg.fitting)) {
                ++notFitting;
                continue;
            }
            if (!std::exchange(fromLibrary, true)) {
                // Where the rest come from, said once: each name comes first.
                addListHeading(box, tr("In your library"));
            }
            box->addItem(qs(pkg.fitting.name), qs(pkg.fitting.id.toString()));
            box->setItemData(box->count() - 1, static_cast<int>(LibraryBlock), kSourceRole);
            box->setItemData(box->count() - 1,
                             tr("%1\nIn your library: copied into the project when chosen")
                                 .arg(qs(pkg.fitting.name)),
                             Qt::ToolTipRole);
        }
        if (notFitting > 0) {
            box->insertSeparator(box->count());
            box->addItem(tr("(%n more that do not fit)", nullptr, notFitting));
            box->setItemData(box->count() - 1, static_cast<int>(NoBlock), kSourceRole);
            box->setItemData(box->count() - 1, leftOut(notFitting), Qt::ToolTipRole);
            box->setItemData(box->count() - 1, 0, Qt::UserRole - 1); // disabled
        }
        box->insertSeparator(box->count());
        box->addItem(tr("Manage blocks..."));
        box->setItemData(box->count() - 1, static_cast<int>(ManageBlocks), kSourceRole);
        for (int i = 0; current && i < box->count(); ++i) {
            if (box->itemData(i, kSourceRole).toInt() == ProjectBlock &&
                box->itemData(i).toString() == qs(current->toString())) {
                box->setCurrentIndex(i);
            }
        }
        // Its row is the one chosen, for the turret preview (connected first: called first).
        connect(box, &QComboBox::activated, this,
                [this, station] { selectTurretStation(station); });
        connect(box, &QComboBox::activated, this, [this, id, box, library, label, chosen](int i) {
            const auto source = static_cast<BlockSource>(box->itemData(i, kSourceRole).toInt());
            const auto blockId = Uuid::parse(ss(box->itemData(i).toString()));
            if (source == ManageBlocks) {
                // Once the list is done with its signal: the library rebuilds this page.
                QTimer::singleShot(0, this, [this] { emit manageFittingsRequested(); });
                return;
            }
            std::optional<document::LatheFitting> taken;
            if (source == LibraryBlock && blockId) {
                const auto it = std::find_if(library.begin(), library.end(),
                                             [&](const document::FittingPackage& pkg) {
                                                 return pkg.fitting.id == *blockId;
                                             });
                try {
                    doc_->keepFittingFile(*it);
                } catch (const Error& e) {
                    QMessageBox::warning(this, tr("Turret"), QString::fromUtf8(e.what()));
                    return;
                }
                taken = it->fitting;
            }
            commit(ss(label), [&](Project& p) {
                putFitting(p, taken);
                if (Setup* st = p.findSetup(id)) {
                    chosen(*st, source != NoBlock ? blockId : std::nullopt);
                }
            });
        });
        return box;
    };
    const auto entryAt = [](document::Setup& st, int number) {
        return std::find_if(st.turretBlocks.begin(), st.turretBlocks.end(),
                            [&](const document::StationBlock& b) { return b.station == number; });
    };
    const auto blockBox = [&](int number) {
        QStringList takes;
        for (const std::string& name : machine.lathe->turret.blockMountsAt(number)) {
            takes << qs(name);
        }
        const auto here =
            std::find_if(setup.turretBlocks.begin(), setup.turretBlocks.end(),
                         [&](const document::StationBlock& b) { return b.station == number; });
        auto* box = fittingBox(
            number,
            [&machine, number](const document::LatheFitting& f) {
                return !document::mountMismatch(f, machine, number);
            },
            here != setup.turretBlocks.end() ? std::optional<Uuid>(here->block) : std::nullopt,
            tr("(no block)"), tr("%1 (does not fit this station)"),
            [takes](int n) {
                return tr("%n more blocks that the station does not take: it takes %1", nullptr, n)
                    .arg(takes.join(QStringLiteral(", ")));
            },
            tr("Change a station's block"),
            [entryAt, number](document::Setup& st, const std::optional<Uuid>& blockId) {
                const auto it = entryAt(st, number);
                if (it != st.turretBlocks.end()) {
                    st.turretBlocks.erase(it);
                }
                if (blockId) {
                    st.turretBlocks.push_back({number, *blockId});
                }
            });
        box->setObjectName(QStringLiteral("setupStationBlock%1").arg(number));
        return box;
    };
    // A station's tool: any of the project's tools. Choosing one gives it the station's number;
    // a tool there before takes its old one.
    std::set<Uuid> usedTools;
    for (const document::TurretStation& s : load.stations) {
        if (s.used) {
            usedTools.insert(s.tool);
        }
    }
    const auto toolBox = [&](int number) {
        auto* box = new QComboBox;
        box->setObjectName(QStringLiteral("setupStationTool%1").arg(number));
        box->setToolTip(toolHead->toolTip());
        const auto here =
            std::find_if(load.stations.begin(), load.stations.end(),
                         [&](const document::TurretStation& s) { return s.station == number; });
        const bool holds = here != load.stations.end();
        box->addItem(tr("(no tool)"));
        if (holds && here->used) {
            // An operation of the setup uses it: it goes to another station, not out.
            box->setItemData(0, 0, Qt::UserRole - 1); // disabled
        }
        // A block on the station takes the tools of its kind: live tools in a driven holder,
        // static ones in a static holder (#278). The tool there stays, its problem said.
        const auto blockHere =
            std::find_if(setup.turretBlocks.begin(), setup.turretBlocks.end(),
                         [&](const document::StationBlock& b) { return b.station == number; });
        const document::LatheFitting* block = blockHere != setup.turretBlocks.end()
                                                  ? doc_->project().findFitting(blockHere->block)
                                                  : nullptr;
        int otherKind = 0;
        for (const tooling::Tool& t : doc_->project().tools.tools) {
            const bool there = holds && here->tool == t.id;
            if (block && !there && tooling::isLive(t) != block->driven) {
                ++otherKind;
                continue;
            }
            box->addItem(there && !here->used
                             ? tr("T%1  %2 (not used here)").arg(t.number).arg(qs(t.name))
                             : QStringLiteral("T%1  %2").arg(t.number).arg(qs(t.name)),
                         qs(t.id.toString()));
            if (there) {
                box->setCurrentIndex(box->count() - 1);
            }
        }
        if (otherKind > 0) {
            box->insertSeparator(box->count());
            box->addItem(
                block->driven
                    ? tr("(%n static tools: the block is a driven holder)", nullptr, otherKind)
                    : tr("(%n live tools: the block is a static holder)", nullptr, otherKind));
            box->setItemData(box->count() - 1, 0, Qt::UserRole - 1); // disabled
        }
        const std::optional<Uuid> current = holds ? std::optional<Uuid>(here->tool) : std::nullopt;
        connect(box, &QComboBox::activated, this,
                [this, id, edit, entryOf, box, number, current, usedTools](int i) {
                    selectTurretStation(number);
                    const auto chosen = Uuid::parse(ss(box->itemData(i).toString()));
                    if (!chosen) {
                        if (current && !usedTools.contains(*current)) {
                            edit("Take a tool out of the turret", [&](document::Setup& st) {
                                std::erase_if(st.turret, [&](const document::TurretEntry& e) {
                                    return e.tool == *current;
                                });
                            });
                        }
                        return;
                    }
                    if (current && *current == *chosen) {
                        return;
                    }
                    commit("Put a tool on a station", [&](Project& pr) {
                        tooling::Tool* tool = pr.tools.findTool(*chosen);
                        if (!tool) {
                            return;
                        }
                        const int from = tool->number;
                        for (tooling::Tool& other : pr.tools.tools) {
                            if (other.id != *chosen && other.number == number) {
                                other.number = from;
                            }
                        }
                        tool->number = number;
                        if (!usedTools.contains(*chosen)) {
                            if (Setup* s = pr.findSetup(id)) {
                                (void)entryOf(*s, *chosen); // rides along
                            }
                        }
                    });
                });
        return box;
    };
    const int lastStation =
        std::max(machine.toolCapacity, load.stations.empty() ? 0 : load.stations.back().station);
    auto* rows = new QButtonGroup(table);
    rows->setExclusive(true);
    for (int number = 1; number <= lastStation; ++number) {
        // The station's number chooses its row: the turret preview shows it.
        auto* label = new QToolButton;
        label->setObjectName(QStringLiteral("setupStationRow%1").arg(number));
        label->setText(QString::number(number));
        label->setCheckable(true);
        label->setAutoRaise(true);
        label->setChecked(number == turretStation_);
        label->setToolTip(stationHead->toolTip() + QStringLiteral("\n\n") +
                          tr("Click to see the station in the turret preview."));
        rows->addButton(label, number);
        connect(label, &QToolButton::clicked, this,
                [this, number] { selectTurretStation(number); });
        grid->addWidget(label, row, 0);
        if (number <= machine.toolCapacity) {
            grid->addWidget(blockBox(number), row, 1);
        }
        grid->addWidget(toolBox(number), row, 2);
        ++row;
        for (const document::TurretStation& s : load.stations) {
            if (s.station != number) {
                continue;
            }
            const Uuid tool = s.tool;
            if (s.block) {
                // Through its block: how far it sticks out, and where that leaves the tip.
                // The tool's stickout: from the block's tool mount (on a holder, its mouth: the
                // front face the tool comes out of) to the tip, along the tool.
                const QString stickoutTip =
                    tr("How far the tool's tip stands out beyond the block's tool mount, along "
                       "the tool: for a turning holder, from the face its shank comes out of to "
                       "the tip. The block holds the tool %1 the spindle.")
                        .arg(s.across ? tr("across") : tr("along"));
                auto* stickoutLabel = new QLabel(tr("Stickout"));
                stickoutLabel->setToolTip(stickoutTip);
                grid->addWidget(stickoutLabel, row, 0);
                auto* overhang = new LengthSpinBox(s.overhang, unit_, 0.0, 5000.0);
                overhang->setObjectName(QStringLiteral("setupTurretOverhang"));
                overhang->setToolTip(stickoutTip);
                connect(overhang, &LengthSpinBox::mmChanged, this, [edit, entryOf, tool](double v) {
                    edit("Change a tool's stickout",
                         [&](document::Setup& st) { entryOf(st, tool).overhang = v; });
                });
                grid->addWidget(overhang, row, 1);
                auto* tip = new QLabel(
                    tr("Tip %1, %2")
                        .arg(formatLength(s.tip.x(), unit_), formatLength(s.tip.y(), unit_)));
                tip->setToolTip(tr("From the turret's centre: towards the spindle, and along Z. "
                                   "From the block."));
                grid->addWidget(tip, row, 2);
            } else {
                auto* liesBox = new QComboBox;
                liesBox->addItem(tr("Across"));
                liesBox->addItem(tr("Along"));
                liesBox->setCurrentIndex(s.across ? 0 : 1);
                liesBox->setToolTip(lies);
                connect(liesBox, &QComboBox::activated, this, [edit, entryOf, tool](int index) {
                    edit("Change how a tool lies in the turret",
                         [&](document::Setup& st) { entryOf(st, tool).across = index == 0; });
                });
                grid->addWidget(liesBox, row, 0);
                auto tipBox = [&](int column, double value, bool towardsSpindle,
                                  const QString& tip) {
                    auto* box = new LengthSpinBox(value, unit_, -5000.0, 5000.0);
                    box->setToolTip(tip);
                    const Vec2 from = s.tip;
                    connect(box, &LengthSpinBox::mmChanged, this,
                            [edit, entryOf, tool, from, towardsSpindle](double v) {
                                edit("Change a tool's tip in the turret", [&](document::Setup& st) {
                                    document::TurretEntry& e = entryOf(st, tool);
                                    Vec2 now = e.tip.value_or(from);
                                    (towardsSpindle ? now.x() : now.y()) = v;
                                    e.tip = now;
                                });
                            });
                    grid->addWidget(box, row, column);
                };
                tipBox(1, s.tip.x(), true, toSpindle);
                tipBox(2, s.tip.y(), false, alongZ);
            }
            ++row;
            if (s.used && (s.tipSet || s.acrossSet)) {
                auto* reset = new QPushButton(tr("Reset"));
                reset->setObjectName(QStringLiteral("setupTurretReset"));
                reset->setToolTip(tr("Back to where the machine's turret or its block has such a "
                                     "tool"));
                connect(reset, &QPushButton::clicked, this, [edit, tool] {
                    edit("Change a tool's place in the turret", [&](document::Setup& st) {
                        std::erase_if(st.turret, [&](const document::TurretEntry& e) {
                            return e.tool == tool;
                        });
                    });
                });
                grid->addWidget(reset, row, 2);
                ++row;
            }
        }
    }
    form->addRow(table);
    for (const std::string& problem : load.problems) {
        auto* warn = new QLabel(qs(problem));
        warn->setWordWrap(true);
        warn->setStyleSheet(QStringLiteral("color: #c0392b;"));
        form->addRow(QString(), warn);
    }
    // A tool that rides along: in the turret, without an operation here.
    auto* add = new QComboBox;
    add->setObjectName(QStringLiteral("setupTurretAdd"));
    add->addItem(tr("Put another tool in the turret..."));
    for (const tooling::Tool& t : doc_->project().tools.tools) {
        const bool inTurret =
            std::any_of(load.stations.begin(), load.stations.end(),
                        [&](const document::TurretStation& s) { return s.tool == t.id; });
        if (!inTurret) {
            add->addItem(QStringLiteral("T%1  %2").arg(t.number).arg(qs(t.name)),
                         qs(t.id.toString()));
        }
    }
    add->setToolTip(tr("A tool that stays in the turret while this setup runs although none of "
                       "its operations uses it, such as a long boring bar or a drill: it is drawn "
                       "on the turret and checked for collisions as the turret moves and "
                       "indexes. Take it out again with its Take out button."));
    connect(add, &QComboBox::activated, this, [edit, entryOf, add](int index) {
        if (index > 0) {
            const auto tool = Uuid::parse(ss(add->itemData(index).toString()));
            if (tool) {
                edit("Add a tool to the turret",
                     [&](document::Setup& st) { (void)entryOf(st, *tool); });
            }
        }
    });
    form->addRow(QString(), add);

    if (machine.lathe->subSpindle) {
        auto* spindle = new QComboBox;
        spindle->setObjectName(QStringLiteral("setupSpindle"));
        spindle->addItem(tr("Main spindle"));
        spindle->addItem(tr("Sub-spindle"));
        spindle->setCurrentIndex(document::onSubSpindle(setup) ? 1 : 0);
        spindle->setToolTip(
            tr("Which spindle holds the work. On the sub-spindle the setup's Z runs "
               "towards the main spindle: set its WCS turned round. Simulated and "
               "checked; no post writes it yet, so posting it is refused."));
        connect(spindle, &QComboBox::activated, this, [edit](int index) {
            edit("Change spindle", [&](document::Setup& st) {
                document::SetupPlacement p = st.placement.value_or(document::SetupPlacement{});
                p.carrier = index == 1 ? "C2" : "C";
                st.placement = p;
            });
        });
        form->addRow(tr("Spindle"), spindle);
    }
    auto* along = new LengthSpinBox(setup.placement ? setup.placement->offset.z() : 0.0, unit_,
                                    -5000.0, 5000.0);
    along->setObjectName(QStringLiteral("setupWorkAlong"));
    along->setToolTip(tr("Moves the work along the spindle from where its chuck holds it: its held "
                         "end at the nose with a chuck of the setup's own, or in the machine's "
                         "chuck by its grip"));
    connect(along, &LengthSpinBox::mmChanged, this, [edit](double v) {
        edit("Move the work along the spindle", [&](document::Setup& st) {
            document::SetupPlacement p = st.placement.value_or(document::SetupPlacement{});
            if (p.carrier.empty()) {
                p.carrier = "C";
            }
            p.offset.z() = v;
            st.placement = p;
        });
    });
    form->addRow(tr("Work along the spindle"), along);
}

void PropertyPanel::buildPost(QFormLayout* form, const Setup& setup,
                              const machine::Machine& machine) {
    const Project& project = doc_->project();
    const Uuid setupId = setup.id;
    QStringList problems;

    // The choices (PostChoices): the machine's default, the posts for its kinematics, a post
    // file (copied into the project).
    constexpr int kAddFile = -1;
    const std::vector<PostEntry> entries = postEntries(project, setup, machine, &problems);
    auto* box = new QComboBox;
    box->setToolTip(tr("The post processor that writes the setup's program for its machine's "
                       "control (Setup > Post Process shows it with its options)"));
    for (std::size_t i = 0; i < entries.size(); ++i) {
        if (i == 0 || entries[i].kind != entries[i - 1].kind) {
            if (const QString heading = postKindHeading(entries[i].kind); !heading.isEmpty()) {
                addListHeading(box, heading);
            } else if (i > 0) {
                box->insertSeparator(box->count());
            }
        }
        box->addItem(entries[i].label, static_cast<int>(i));
    }
    box->insertSeparator(box->count());
    box->addItem(tr("Add a post file..."), kAddFile);
    const int current = box->findData(currentPostEntry(entries, setup));
    box->setCurrentIndex(current);

    // The post the setup uses now: option values belong to it, and are dropped with it.
    std::string currentId;
    try {
        currentId = document::postFor(project, setup, machine).manifest().id;
    } catch (const Error&) {
        // shown below with the options
    }
    // Stores a choice (a project copy of a library post or file first, replacing one with the
    // same id).
    auto choose = [this, setupId,
                   currentId](std::optional<document::PostChoice> choice, const std::string& postId,
                              std::optional<document::ProjectPost> copy, const std::string& label) {
        commit(label, [&](Project& p) {
            if (copy) {
                addProjectPost(p, *copy);
            }
            if (Setup* s = p.findSetup(setupId)) {
                s->post = choice;
                if (postId != currentId) {
                    s->postOptions = Json::object();
                }
            }
        });
    };
    connect(box, &QComboBox::currentIndexChanged, this,
            [this, box, current, entries, choose](int row) {
                const int index = box->itemData(row).toInt();
                if (index != kAddFile) {
                    const PostEntry& entry = entries.at(static_cast<std::size_t>(index));
                    std::optional<document::ProjectPost> copy;
                    if (entry.library) {
                        copy = projectCopy(*entry.library);
                    }
                    choose(postChoiceOf(entry), entry.id, copy, "Change post");
                    return;
                }
                // A post file: checked by loading it, then copied into the project.
                const QSignalBlocker block(box);
                box->setCurrentIndex(current);
                const QString path = QFileDialog::getOpenFileName(
                    this, tr("Add a post file"), QString(), tr("Post processors (*.js)"));
                if (path.isEmpty()) {
                    return;
                }
                try {
                    const std::filesystem::path file(path.toStdU16String());
                    const std::u8string name = file.filename().u8string();
                    document::ProjectPost copy{std::string(name.begin(), name.end()),
                                               readFileBytes(file)};
                    CancelToken cancel;
                    const post::PostScript loaded =
                        post::PostScript::load(copy.source, copy.file, cancel);
                    choose(document::PostChoice{loaded.manifest().id, true}, loaded.manifest().id,
                           copy, "Add post " + loaded.manifest().name);
                } catch (const Error& e) {
                    QMessageBox::warning(this, tr("Add a post file"),
                                         tr("The post was not added:\n\n%1").arg(qs(e.what())));
                }
            });
    auto* configure = new QPushButton(tr("Configure..."));
    configure->setToolTip(tr("Choose the post and set its options for this setup"));
    connect(configure, &QPushButton::clicked, this,
            [this, setupId] { emit postSettingsRequested(setupId); });
    // Under the list, as wide as it (as Place on machine): beside it, the two did not fit a
    // narrow dock with a scroll bar.
    form->addRow(tr("Post"), box);
    form->addRow(QString(), configure);

    // A project copy the library has a newer version of.
    if (setup.post && setup.post->inProject) {
        for (const auto& entry : PostLibrary::load()) {
            if (entry.post.manifest().id != setup.post->id) {
                continue;
            }
            const document::ProjectPost copy = projectCopy(entry);
            if (std::ranges::find(project.posts, copy) == project.posts.end()) {
                auto* update = new QPushButton(tr("Update from library"));
                update->setToolTip(tr("Replace the project's copy of the post with the one in the "
                                      "post library (%1)")
                                       .arg(qs(entry.file.filename().string())));
                const std::string id = entry.post.manifest().id;
                connect(update, &QPushButton::clicked, this, [this, copy, id] {
                    commit("Update post " + id, [&](Project& p) { addProjectPost(p, copy); });
                });
                form->addRow(QString(), update);
            }
            break;
        }
    }

    // The post's options are set with Configure (the Post Process dialog); a post that cannot be
    // resolved says why here.
    if (currentId.empty()) {
        try {
            (void)document::postFor(project, setup, machine);
        } catch (const Error& e) {
            problems << qs(e.what());
        }
    }
    if (!problems.isEmpty()) {
        auto* warn = new QLabel(problems.join(QLatin1Char('\n')));
        warn->setWordWrap(true);
        warn->setStyleSheet(QStringLiteral("color: #c0392b;"));
        form->addRow(QString(), warn);
    }
}

void PropertyPanel::buildPostOptions(QFormLayout* form, const document::Operation& op,
                                     const Setup& setup) {
    const Project& project = doc_->project();
    std::optional<post::PostScript> chosen;
    try {
        chosen = document::postFor(project, setup, document::machineFor(project, setup));
    } catch (const Error&) {
        return; // the setup page says why
    }
    const std::string opId = op.id.toString();
    const Json none = Json::object();
    const Json& operations =
        setup.postOptions.is_object() && setup.postOptions.contains("operations")
            ? setup.postOptions.at("operations")
            : none;
    const Json& values =
        operations.is_object() && operations.contains(opId) ? operations.at(opId) : none;
    bool heading = false;
    for (const post::PostOption& option : chosen->options()) {
        if (option.scope != post::PostOption::Scope::Operation ||
            (!option.holeOperations && document::isHoleOperation(op.type))) {
            continue;
        }
        if (!heading) {
            addHeading(form, tr("%1 options").arg(qs(chosen->manifest().name)));
            heading = true;
        }
        const std::string optionId = option.id;
        const Uuid setupId = setup.id;
        QWidget* editor =
            postOptionEditor(option, postOptionValue(values, option),
                             [this, setupId, opId, optionId](const Json& v) {
                                 commit("Change post option " + optionId, [&](Project& p) {
                                     if (Setup* s = p.findSetup(setupId)) {
                                         s->postOptions["operations"][opId][optionId] = v;
                                     }
                                 });
                             });
        editor->setObjectName(QStringLiteral("postOption_") + qs(optionId));
        form->addRow(qs(option.label), editor);
    }
}

void PropertyPanel::buildOperation(const document::Operation& op, const Setup& setup) {
    const Project& p = doc_->project();
    const Uuid id = op.id;
    auto edit = [this, id](const std::string& label,
                           std::function<void(document::Operation&)> change) {
        commit(label, [&](Project& pr) {
            if (document::Operation* o = pr.findOperation(id)) {
                change(*o);
            }
        });
    };

    QFormLayout* form = newForm(tr("Operation in %1").arg(qs(setup.name)));
    // At the top, where it cannot be missed: why the toolpath could not be generated, or its
    // warnings (refreshToolpathIssues).
    issuesBox_ = new QLabel;
    issuesBox_->setObjectName(QStringLiteral("toolpathIssues"));
    issuesBox_->setWordWrap(true);
    issuesBox_->setTextInteractionFlags(Qt::TextSelectableByMouse | Qt::LinksAccessibleByMouse);
    issuesBox_->setTextFormat(Qt::RichText);
    connect(issuesBox_, &QLabel::linkActivated, this, [this](const QString& link) {
        // "hit:<index>": a fixture hit, shown in the simulation.
        if (link.startsWith(QStringLiteral("hit:"))) {
            bool ok = false;
            const int index = link.mid(4).toInt(&ok);
            if (ok) {
                emit fixtureHitRequested(issuesOperation_, index);
            }
        }
    });
    pageLayout_->insertWidget(1, issuesBox_);
    issuesOperation_ = op.id;
    refreshToolpathIssues();
    auto* name = new QLineEdit(qs(op.name));
    connect(name, &QLineEdit::editingFinished, this, [edit, name] {
        edit("Rename operation", [&](document::Operation& o) { o.name = ss(name->text()); });
    });
    name->setToolTip(tr("The operation's name in the project tree; the posted program names "
                        "the operation with it in a comment"));
    form->addRow(tr("Name"), name);

    auto* comment = new QLineEdit(qs(op.comment));
    comment->setToolTip(tr("A note of your own about this operation, kept with the project"));
    connect(comment, &QLineEdit::editingFinished, this, [edit, comment] {
        edit("Edit comment", [&](document::Operation& o) { o.comment = ss(comment->text()); });
    });
    form->addRow(tr("Comment"), comment);

    // A G-code insert's page is its own (issue #247): no type to change into a cutting one.
    const bool insert = document::isNcInsert(op.type);
    auto* type = new QComboBox;
    for (const auto& [typeId, label] : operationTypes()) {
        if (document::isNcInsert(ss(typeId))) {
            continue;
        }
        type->addItem(label, typeId);
        if (const auto* s = strategies::findStrategy(ss(typeId))) {
            type->setItemData(type->count() - 1,
                              formatToolTip(trStrategy(s->description), trStrategy(s->label)),
                              Qt::ToolTipRole);
        }
    }
    if (type->findData(qs(op.type)) < 0) {
        type->addItem(qs(op.type), qs(op.type));
    }
    type->setCurrentIndex(type->findData(qs(op.type)));
    connect(type, &QComboBox::currentIndexChanged, this, [edit, type] {
        edit("Change operation type",
             [&](document::Operation& o) { o.type = ss(type->currentData().toString()); });
    });
    if (const auto* s = strategies::findStrategy(op.type)) {
        type->setToolTip(formatToolTip(trStrategy(s->description), trStrategy(s->label)));
    }
    if (insert) {
        delete type;
    } else {
        form->addRow(tr("Type"), type);
    }

    auto* enabled = new QCheckBox(tr("Enabled"));
    enabled->setChecked(op.enabled);
    enabled->setToolTip(tr("Disabled operations generate no toolpath and are left out of the "
                           "simulation and the posted program"));
    connect(enabled, &QCheckBox::toggled, this, [edit](bool on) {
        edit(on ? "Enable operation" : "Disable operation",
             [&](document::Operation& o) { o.enabled = on; });
    });
    form->addRow(QString(), enabled);
    if (insert) {
        buildInsert(form, op);
        return;
    }

    // The rest on tabs: what cuts and how fast, what is cut, the tool's axis, the heights and the
    // strategy's own parameters.
    addTabs(QStringLiteral("operation"));
    // A transfer to the sub-spindle has no tool (ADR-0007).
    const bool toolless = op.type == "spindle_transfer";
    QFormLayout* cutting =
        toolless ? addTab(QStringLiteral("cutting"), tr("Transfer"),
                          tr("Where the sub-spindle takes the part"))
                 : addTab(QStringLiteral("cutting"), tr("Cutting"),
                          tr("The tool, its cutting preset, and the speeds and feeds this "
                             "operation cuts at"));
    QFormLayout* geometry = addTab(QStringLiteral("geometry"), tr("Geometry"),
                                   tr("The faces and edges the operation cuts"));
    QFormLayout* orientation =
        addTab(QStringLiteral("orientation"), tr("Orientation"),
               tr("The tool axis, its origin and work offset, and the rotary positions"));
    QFormLayout* heights = addTab(QStringLiteral("heights"), tr("Heights"),
                                  tr("Clearance, retract and feed heights, top and bottom"));
    QFormLayout* settings = addTab(QStringLiteral("settings"), tr("Settings"),
                                   tr("The strategy's own parameters, and the post's options "
                                      "for the operation"));

    const bool probingOperation = strategies::isProbingStrategy(op.type);
    // The project's tools only, the operation's kind of tool (see toolSuitsOperation); the
    // first entry opens the tool library window, where a library's tool is copied into the
    // project for the operation.
    auto* tool = new QComboBox;
    tool->setObjectName(QStringLiteral("operationTool"));
    tool->addItem(tr("Select from library…"));
    tool->setItemData(0,
                      tr("Opens the tool library: a tool chosen there is copied into the "
                         "project, and the operation uses it"),
                      Qt::ToolTipRole);
    tool->insertSeparator(1);
    tool->addItem(tr("(none)"));
    const int noTool = tool->count() - 1;
    for (const auto& t : p.tools.tools) {
        if (toolSuitsOperation(op.type, t) || (op.toolId && t.id == *op.toolId)) {
            tool->addItem(QStringLiteral("T%1  %2").arg(t.number).arg(qs(t.name)),
                          qs(t.id.toString()));
        }
    }
    const int shownTool =
        op.toolId ? std::max(noTool, tool->findData(qs(op.toolId->toString()))) : noTool;
    tool->setCurrentIndex(shownTool);
    tool->setToolTip(tr("The tool that cuts this operation, among the project's tools. Select "
                        "from library… copies one from a tool library into the project"));
    connect(tool, &QComboBox::currentIndexChanged, this, [this, id, tool, shownTool](int index) {
        if (index == 0) {
            // The library window decides; the list shows the operation's tool meanwhile (once
            // it is done with its signal).
            {
                const QSignalBlocker block(tool);
                tool->setCurrentIndex(shownTool);
            }
            QMetaObject::invokeMethod(
                this, [this, id] { emit libraryToolRequested(id); }, Qt::QueuedConnection);
            return;
        }
        const auto tid = Uuid::parse(ss(tool->currentData().toString()));
        // The commit draws the page again: the list and this connection may be gone after it.
        PropertyPanel* const self = this;
        const Uuid opId = id;
        commit("Change tool", [&](Project& pr) {
            if (document::Operation* o = pr.findOperation(opId)) {
                // The tool's first preset until another is chosen.
                if (const tooling::Tool* t = tid ? pr.tools.findTool(*tid) : nullptr) {
                    document::assignTool(*o, *t);
                } else {
                    o->toolId = tid;
                    o->presetId.reset();
                }
            }
        });
        // A new hole operation's holes are picked next (#182).
        if (tid) {
            self->pickHolesAfterToolChoice(opId);
        }
    });
    if (toolless) {
        tool->deleteLater();
    } else {
        cutting->addRow(tr("Tool"), withFullName(tool));
    }

    auto* preset = new QComboBox;
    preset->setPlaceholderText(tr("Choose a preset"));
    const tooling::Tool* selectedTool = op.toolId ? p.tools.findTool(*op.toolId) : nullptr;
    // A probe cuts nothing: its feeds are the operation's parameters, below.
    if (selectedTool && !probingOperation) {
        for (const auto& pr : selectedTool->presets) {
            preset->addItem(qs(pr.name), qs(pr.id.toString()));
        }
    }
    preset->setCurrentIndex(op.presetId ? preset->findData(qs(op.presetId->toString())) : -1);
    preset->setEnabled(selectedTool != nullptr);
    preset->setToolTip(tr("The tool's cutting data for a material or process: speeds and feeds, "
                          "and the depths of cut every strategy steps by. The values below "
                          "change it for this operation only"));
    connect(preset, &QComboBox::currentIndexChanged, this, [edit, preset] {
        const auto pid = Uuid::parse(ss(preset->currentData().toString()));
        edit("Change cutting preset", [&](document::Operation& o) { o.presetId = pid; });
    });
    if (toolless) {
        preset->deleteLater();
        buildTransferPickOff(cutting, op, setup);
    } else if (probingOperation) {
        delete preset; // never shown
    } else {
        cutting->addRow(tr("Cutting preset"), preset);
    }
    if (selectedTool && op.presetId && !probingOperation) {
        if (const auto* toolPreset = selectedTool->findPreset(*op.presetId)) {
            buildPresetOverrides(cutting, op, *toolPreset, *selectedTool);
        }
    }

    const strategies::StrategyInfo* info = strategies::findStrategy(op.type);
    // A lathe's spindle drills on its axis, with nothing to select; a live tool goes to holes.
    const machine::Machine* onMachine = document::findMachineFor(p, setup);
    const bool onLathe = onMachine && onMachine->isLathe();
    const bool liveTool = onLathe && document::liveDrive(p, op);
    // A machining boundary's faces come under its kind, with the strategy's parameters below.
    const bool boundary = info && info->geometry == strategies::GeometryUse::Containment;
    if (info && !boundary && info->geometry != strategies::GeometryUse::None &&
        !(document::isHoleOperation(op.type) && onLathe && !liveTool)) {
        buildGeometry(geometry, op, info->geometry, setup);
    }
    if (op.type == "contour2d" || op.type == "trace2d") {
        buildStartPoint(geometry, op);
    }
    if (!onLathe || liveTool) {
        buildOrientation(orientation, op, setup);
    }
    buildHeights(heights, op, setup);

    // A turning operation's spindle settings go under the cutting speed (#266): Constant
    // surface speed with its Spindle limit, or the Spindle speed it turns at; without a preset,
    // at the end. At a constant rpm the cutting speed does not count, so it is not shown.
    int spindleRow = -1;
    for (int row = 0; row < cutting->rowCount(); ++row) {
        const QLayoutItem* field = cutting->itemAt(row, QFormLayout::FieldRole);
        if (field && field->widget() &&
            field->widget()->objectName() == QLatin1String("cuttingSpeed")) {
            spindleRow = row + 1;
        }
    }
    if (spindleRow > 0 && info && info->find("spindle_rpm") &&
        !strategies::constantSurfaceSpeed(op.type, op.parameters)) {
        cutting->setRowVisible(spindleRow - 1, false);
    }
    // At a constant rpm the cutting speed is the Spindle speed's at a diameter, shown with it
    // (#291): typing one sets the Spindle speed to the whole rpm it comes to, and the field shows
    // what that rpm gives back. Only the Spindle speed is stored, and it is what the output
    // turns at (ADR-0004).
    const auto constantRpmCuttingSpeed = [&](const strategies::ParamDef& rpmDef) -> QWidget* {
        int rpm = 0;
        double diameter = 0.0;
        QString problem;
        try {
            rpm = strategies::ParamReader(*info, op.parameters).integer("spindle_rpm");
            CancelToken never;
            diameter = document::constantRpmDiameter(*doc_, setup, op, never);
        } catch (const Error& e) {
            problem = QString::fromUtf8(e.what());
        }
        auto* speed = new UnitSpinBox(Quantity::SurfaceSpeed, surfaceSpeedUnitText(unit_));
        speed->setObjectName(QStringLiteral("turningCuttingSpeedValue"));
        speed->setDecimals(1);
        speed->setKeyboardTracking(false);
        QLabel* why = nullptr;
        if (problem.isEmpty()) {
            // mm/s at the diameter for an rpm, and back.
            const auto atRpm = [diameter](double n) {
                return n / 60.0 * kPi * diameter;
            };
            speed->setRange(0.0, surfaceSpeedIn(atRpm(rpmDef.max), unit_));
            speed->setValue(surfaceSpeedIn(atRpm(rpm), unit_));
            const int lowest = static_cast<int>(rpmDef.min);
            const int highest = static_cast<int>(rpmDef.max);
            const QPointer<UnitSpinBox> box(speed);
            connect(speed, &QDoubleSpinBox::valueChanged, this,
                    [this, box, diameter, lowest, highest, unit = unit_, id = op.id](double v) {
                        const double n =
                            surfaceSpeedToMmPerSecond(v, unit) * 60.0 / (kPi * diameter);
                        const int whole =
                            std::clamp(static_cast<int>(std::lround(n)), lowest, highest);
                        commit("Change spindle_rpm", [&](Project& pr) {
                            if (document::Operation* o = pr.findOperation(id)) {
                                o->parameters["spindle_rpm"] = whole;
                                o->formulas.erase("spindle_rpm"); // a value typed replaces it
                            }
                        });
                        // The page is drawn again; until then the field shows that rpm's speed.
                        if (box) {
                            const QSignalBlocker quiet(box);
                            box->setValue(surfaceSpeedIn(whole / 60.0 * kPi * diameter, unit));
                        }
                    });
        } else {
            speed->setEnabled(false);
            speed->setSpecialValueText(tr("None"));
            speed->setValue(speed->minimum());
            why = mutedCaption(problem);
            why->setObjectName(QStringLiteral("turningCuttingSpeedProblem"));
            why->setTextInteractionFlags(Qt::TextSelectableByMouse);
            why->setWordWrap(true);
        }
        speed->setToolTip(op.type == "turn_thread"
                              ? tr("The cutting speed at the thread's major diameter at the "
                                   "Spindle speed: cutting speed = π × diameter × rpm. Typing one "
                                   "sets the Spindle speed to the whole rpm it gives.")
                              : tr("The cutting speed at the stock's diameter at the Spindle "
                                   "speed: cutting speed = π × diameter × rpm. Typing one sets the "
                                   "Spindle speed to the whole rpm it gives."));
        auto* row = new QWidget;
        row->setObjectName(QStringLiteral("turningCuttingSpeed"));
        auto* layout = new QHBoxLayout(row);
        layout->setContentsMargins(0, 0, 0, 0);
        layout->setSpacing(kFieldSpacing);
        layout->addWidget(speed, 1);
        if (why) {
            layout->addWidget(why, 1); // why there is no cutting speed
        }
        return row;
    };

    // Strategy parameters, generated from the strategy's parameter descriptors: those that
    // matter with the others' values (a ramp angle only for ramp entries, say), on the tab they
    // belong to (a hole cycle with the speeds and feeds, a breakthrough with the heights).
    if (info) {
        for (const strategies::ParamDef& def : info->params) {
            if (!info->applies(def, op.parameters)) {
                continue;
            }
            if ((def.key == "live_axes" || def.key == "live_c") && !liveTool) {
                continue; // a mill's tool always turns, and it has its axes; a static tool none
            }
            // A breakthrough goes past through holes' bottoms only while the Bottom height is
            // measured from them (document::applyHoleBottom).
            if (def.key == "breakthrough" && document::usesHoleBottom(op.type) &&
                document::effectiveHeights(op).bottom.from != document::HeightRef::HoleBottom) {
                continue;
            }
            QFormLayout* tab = def.place == strategies::ParamPlace::Cutting    ? cutting
                               : def.place == strategies::ParamPlace::Heights  ? heights
                               : def.place == strategies::ParamPlace::Geometry ? geometry
                                                                               : settings;
            const std::string key = def.key;
            const Json* current = op.parameters.contains(key) ? &op.parameters.at(key) : nullptr;
            // A number may be a formula's (issue #191): a value typed replaces it.
            const std::optional<FieldFormula> formula = operationFormula(op, key);
            QWidget* editor = createParamEditor(
                def, current, unit_,
                [edit, key](const Json& v) {
                    edit("Change " + key, [&](document::Operation& o) {
                        o.parameters[key] = v;
                        o.formulas.erase(key);
                    });
                },
                selectedTool, formula ? &*formula : nullptr);
            editor->setObjectName(QStringLiteral("param_") + QString::fromStdString(key));
            if (tab == cutting && key == "spindle_rpm") {
                QWidget* speed = constantRpmCuttingSpeed(def);
                if (spindleRow >= 0) {
                    cutting->insertRow(spindleRow++, tr("Cutting speed"), speed);
                } else {
                    cutting->addRow(tr("Cutting speed"), speed);
                }
            }
            if (tab == cutting && spindleRow >= 0 &&
                (key == "css" || key == "max_rpm" || key == "spindle_rpm")) {
                cutting->insertRow(spindleRow++, trStrategy(def.label), editor);
            } else {
                tab->addRow(trStrategy(def.label), editor);
            }
            if (boundary && key == strategies::kBoundaryKey &&
                strategies::selectsGeometry(*info, op.parameters)) {
                buildGeometry(geometry, op, strategies::geometryUseOf(*info, op.parameters), setup);
            }
            if (boundary && key == strategies::kBoundaryKey &&
                strategies::ParamReader(*info, op.parameters).choice(key) == "sketch") {
                // Which sketch: its closed profiles are the boundary (DL-0105).
                auto* choose = new QComboBox();
                choose->setObjectName(QStringLiteral("boundarySketch"));
                choose->addItem(tr("(choose a sketch)"), QString());
                for (const document::Sketch& sk : p.sketches) {
                    choose->addItem(qs(sk.name), QString::fromStdString(sk.id.toString()));
                    if (op.boundarySketch == sk.id) {
                        choose->setCurrentIndex(choose->count() - 1);
                    }
                }
                choose->setToolTip(tr("The sketch whose closed profiles are the machining "
                                      "boundary. New Sketch (in the Setup menu, or the project "
                                      "tree's menu) draws one, on a face picked in the view."));
                connect(choose, &QComboBox::activated, this, [edit, choose](int) {
                    const auto sketchId =
                        Uuid::parse(choose->currentData().toString().toStdString());
                    edit("Choose boundary sketch",
                         [&](document::Operation& o) { o.boundarySketch = sketchId; });
                });
                geometry->addRow(tr("Sketch"), choose);
            }
            if (key == strategies::kMultipleStepDownsKey &&
                strategies::ParamReader(*info, op.parameters).flag(key)) {
                buildStepDown(settings, op, selectedTool);
            }
        }
    }
    buildHeightProblems(heights, op, setup);
    buildLimits(heights, op, setup);
    buildPostOptions(settings, op, setup);
    if (tabs_) {
        // The limits' rings and the heights' planes show with the Heights tab (#195).
        connect(tabs_, &QTabWidget::currentChanged, this, [this] { showHeightsOverlay(); });
    }

    finishTabs();
}

void PropertyPanel::buildStepDown(QFormLayout* form, const document::Operation& op,
                                  const tooling::Tool* tool) {
    // The step down is the cutting preset's axial depth (ap) until the operation changes it.
    const tooling::CuttingPreset* preset =
        tool && op.presetId ? tool->findPreset(*op.presetId) : nullptr;
    if (!preset) {
        form->addRow(tr("Step down"), new QLabel(tr("Choose a cutting preset")));
        return;
    }
    const double presetValue = preset->axialDepth;
    auto* s = new LengthSpinBox(op.presetOverrides.axialDepth.value_or(presetValue), unit_, 0.0);
    s->setObjectName(QStringLiteral("param_step_down"));
    s->setToolTip(tr("Depth of each level, from the cutting preset's axial depth (ap) until "
                     "changed here for this operation"));
    const Uuid id = op.id;
    connect(s, &LengthSpinBox::mmChanged, this, [this, id, presetValue](double v) {
        commit("Change step down", [&](Project& pr) {
            if (document::Operation* o = pr.findOperation(id)) {
                o->presetOverrides.axialDepth =
                    std::abs(v - presetValue) <= 1e-9 * std::max(1.0, std::abs(presetValue))
                        ? std::nullopt
                        : std::optional(v);
                o->formulas.erase("preset_overrides.axial_depth"); // a value typed replaces it
            }
        });
    });
    enableOperationFormula(s, op, "preset_overrides.axial_depth");
    form->addRow(tr("Step down"), s);
}

void PropertyPanel::buildTransferPickOff(QFormLayout* form, const document::Operation& op,
                                         const Setup& setup) {
    // Where Z2 takes the part, and by how much of it: what the grip and the setups give.
    const Project& p = doc_->project();
    QString text;
    try {
        const machine::Machine& machine = document::machineFor(p, setup);
        const Setup* target = document::transferTarget(p, setup);
        if (!machine.lathe || !machine.lathe->subSpindle) {
            text = tr("The machine has no sub-spindle");
        } else if (!target) {
            text = tr("No setup on the sub-spindle takes its stock from this one");
        } else {
            CancelToken cancel;
            const double grip = document::transferGrip(op, machine);
            const auto z2 = document::pickOffZ2(*doc_, setup, *target, machine, cancel);
            const QString gripText =
                tr("grip %1%2")
                    .arg(formatLength(grip, unit_))
                    .arg(strategies::ParamReader(*strategies::findStrategy(op.type), op.parameters)
                                     .number("grip") > 0.0
                             ? QString()
                             : tr(", the machine's"));
            text = z2 ? tr("Z2 %1 (%2), for setup '%3'")
                            .arg(formatLength(*z2, unit_), gripText, qs(target->name))
                      : tr("The part does not line up with setup '%1'").arg(qs(target->name));
        }
    } catch (const Error& e) {
        text = qs(e.what());
    }
    auto* label = new QLabel(text);
    label->setWordWrap(true);
    label->setObjectName(QStringLiteral("transferPickOff"));
    label->setToolTip(tr("Where the sub-spindle takes the part: Z2 in the machine's own, from the "
                         "grip and where the two setups put the part"));
    form->addRow(tr("Takes the part at"), label);
}

void PropertyPanel::refreshToolpathIssues() {
    if (heightsFromToolpath_ && doc_) {
        // A spindle's rings follow its toolpath: built again with it.
        const Setup* owner = nullptr;
        if (const document::Operation* op = doc_->project().findOperation(issuesOperation_, &owner);
            op && owner) {
            try {
                buildHeightPlanes(*op, *owner, document::operationHeights(*doc_, *owner, *op));
            } catch (const Error&) {
                heightPlanes_.clear();
            }
            showHeightsOverlay();
        }
    }
    if (!issuesBox_) {
        return;
    }
    const ToolpathIssues issues =
        toolpathIssues_ ? toolpathIssues_(issuesOperation_) : ToolpathIssues{};
    const bool error = !issues.error.isEmpty();
    const bool contact = std::any_of(issues.fixtureHits.begin(), issues.fixtureHits.end(),
                                     [](const toolpath::FixtureHit& h) { return h.contact; });
    if (!error && issues.warnings.isEmpty() && issues.fixtureHits.empty()) {
        issuesBox_->hide();
        return;
    }
    QString text;
    if (error) {
        text = QStringLiteral("<b>%1</b><br>%2")
                   .arg(tr("No toolpath").toHtmlEscaped(), issues.error.toHtmlEscaped());
    } else {
        if (!issues.fixtureHits.empty()) {
            // Where it reaches the fixtures or workholding (DL-0106): what to do about it, then
            // each place, a link that takes the simulation there.
            const QString bodies =
                QString::fromStdString(document::fixtureHitBodies(issues.fixtureHits, contact));
            text += QStringLiteral("<b>%1</b>")
                        .arg((contact ? tr("Runs into %1: not posted").arg(bodies)
                                      : tr("Closer to %1 than its clearance").arg(bodies))
                                 .toHtmlEscaped());
            for (const std::string& m : document::fixtureHitMessages(issues.fixtureHits, unit_)) {
                text += QStringLiteral("<br>") + QString::fromStdString(m).toHtmlEscaped();
            }
            constexpr std::size_t kListed = 20;
            const std::size_t n = issues.fixtureHits.size();
            for (std::size_t i = 0; i < std::min(n, kListed); ++i) {
                text += QStringLiteral("<br>• <a href=\"hit:%1\">%2</a>")
                            .arg(i)
                            .arg(QString::fromStdString(
                                     document::fixtureHitLine(issues.fixtureHits[i], unit_))
                                     .toHtmlEscaped());
            }
            if (n > kListed) {
                text += QStringLiteral("<br>") +
                        tr("and %n more", nullptr, static_cast<int>(n - kListed)).toHtmlEscaped();
            }
            text += QStringLiteral("<br><i>%1</i>")
                        .arg(tr("Click a place to see it in the simulation.").toHtmlEscaped());
        }
        if (!issues.warnings.isEmpty()) {
            if (!text.isEmpty()) {
                text += QStringLiteral("<br><br>");
            }
            text += QStringLiteral("<b>%1</b>")
                        .arg(tr("%n warning(s)", nullptr, static_cast<int>(issues.warnings.size()))
                                 .toHtmlEscaped());
            for (const QString& w : issues.warnings) {
                text += QStringLiteral("<br>• ") + w.toHtmlEscaped();
            }
        }
    }
    issuesBox_->setText(text);
    issuesBox_->setProperty("severity",
                            error || contact ? QStringLiteral("error") : QStringLiteral("warning"));
    // Light and dark themes alike: a tinted box with a strong border, text in the theme's colour.
    issuesBox_->setStyleSheet(
        error || contact
            ? QStringLiteral("QLabel { background: rgba(215, 60, 50, 40); border: 1px solid "
                             "rgb(215, 60, 50); border-radius: 4px; padding: 6px; }")
            : QStringLiteral("QLabel { background: rgba(240, 170, 40, 45); border: 1px solid "
                             "rgb(225, 150, 20); border-radius: 4px; padding: 6px; }"));
    issuesBox_->show();
}

bool PropertyPanel::toolSuitsOperation(const std::string& operationType, const tooling::Tool& t) {
    // Turning operations take turning tools, the others milling tools; probing operations
    // probes, and only they do (DL-0090); a bar pull a puller, and only it (DL-0091).
    const bool turningOperation = operationType.rfind("turn_", 0) == 0;
    const bool probingOperation = strategies::isProbingStrategy(operationType);
    const bool puller = t.type == tooling::ToolType::BarPuller;
    return operationType == "bar_pull"
               ? puller
               : !puller && tooling::isTurningTool(t.type) == turningOperation &&
                     (t.type == tooling::ToolType::Probe) == probingOperation;
}

} // namespace ocam::gui
