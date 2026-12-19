// SPDX-FileCopyrightText: OxCAM contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#include "PropertyPanel.hpp"

#include "ComboLists.hpp"
#include "FoldSection.hpp"
#include "LatheFittingsDialog.hpp"
#include "ParamEditors.hpp"
#include "PostChoices.hpp"
#include "PropertyPanelInternal.hpp"
#include "ToolLibraries.hpp"
#include "ToolTips.hpp"
#include "Units.hpp"

#include <ocam/cad/SubShape.hpp>
#include <ocam/document/Commands.hpp>
#include <ocam/document/Folders.hpp>
#include <ocam/document/Formulas.hpp>
#include <ocam/document/Generate.hpp>
#include <ocam/document/ModelPlacement.hpp>
#include <ocam/document/PostSetup.hpp>
#include <ocam/document/Wcs.hpp>
#include <ocam/document/Workholding.hpp>
#include <ocam/foundation/Error.hpp>
#include <ocam/strategies/Common.hpp>

#include <QCheckBox>
#include <QComboBox>
#include <QDoubleSpinBox>
#include <QEvent>
#include <QFont>
#include <QFormLayout>
#include <QFrame>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QMessageBox>
#include <QMouseEvent>
#include <QPointer>
#include <QPushButton>
#include <QScrollBar>
#include <QSettings>
#include <QSpinBox>
#include <QStyleOptionToolButton>
#include <QStylePainter>
#include <QTabWidget>
#include <QTimer>
#include <QToolButton>
#include <QToolTip>
#include <QVBoxLayout>
#include <algorithm>
#include <functional>
#include <map>
#include <memory>
#include <utility>
#include <vector>

namespace ocam::gui {

namespace {

/// A form of the panel's pages, sections and tabs, with the panel's spacing.
void spaceForm(QFormLayout* form) {
    form->setHorizontalSpacing(kFieldSpacing);
    form->setVerticalSpacing(kRowSpacing);
}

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
    // A tab with headings that fold (addFoldGroup) is one list in groups: its fields line up
    // down the tab, as wide as its widest label beside a field.
    const auto foldedTab = [](const QLabel* label) -> const QWidget* {
        for (const QWidget* w = label->parentWidget(); w; w = w->parentWidget()) {
            if (w->objectName().startsWith(QStringLiteral("tab_"))) {
                for (const QWidget* head : w->findChildren<QWidget*>()) {
                    if (head->objectName().startsWith(QStringLiteral("groupHead_"))) {
                        return w;
                    }
                }
                return nullptr;
            }
        }
        return nullptr;
    };
    std::map<const QWidget*, int> tabWidth;
    for (const QLabel* label : beside) {
        if (const QWidget* tab = foldedTab(label)) {
            tabWidth[tab] = std::max(tabWidth[tab], label->sizeHint().width());
        }
    }
    for (QLabel* label : beside) {
        int width = std::max(common, label->minimumWidth());
        if (const QWidget* tab = foldedTab(label)) {
            width = std::max(width, tabWidth[tab]);
        }
        label->setMinimumWidth(width);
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

FieldFormula
PropertyPanel::formulaField(const std::string& key, const std::string* shown,
                            const QString& problem,
                            std::function<std::vector<tooling::FormulaVariable>()> listed,
                            std::function<bool(Project&, const std::optional<std::string>&)> put) {
    FieldFormula f;
    f.unit = unit_;
    if (shown) {
        f.formula = qs(*shown);
        f.problem = problem;
    }
    f.variables = std::move(listed);
    f.set = [this, key, put](const std::optional<std::string>& formula) {
        commit(formula ? "Set formula of " + key : "Remove formula of " + key,
               [&](Project& pr) { (void)put(pr, formula); });
    };
    // A variable the formula uses that the project does not have (issue #302): made with it.
    f.create = [this, key, put](const std::string& formula,
                                const FieldFormula::NewVariables& variables) {
        commit("Set formula of " + key, [&](Project& pr) {
            Project made = pr;
            for (const auto& [name, value] : variables) {
                const std::string checked = document::checkProjectVariableName(made, name);
                if (!document::projectVariableValue(value, made.displayUnit)) {
                    throw Error(ErrorCode::InvalidArgument, "'" + value + "' is not a number");
                }
                made.variables.push_back({checked, value, {}});
            }
            if (put(made, formula)) {
                pr = std::move(made); // nothing made for a field gone since it asked
            }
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

namespace {

/// "Division by zero (at character 4)", the problem of field `key` among `problems`.
QString problemOf(const std::vector<tooling::FormulaProblem>& problems, const std::string& key) {
    for (const tooling::FormulaProblem& problem : problems) {
        if (problem.field == key) {
            return PropertyPanel::tr("%1 (at character %2)")
                .arg(qs(problem.message))
                .arg(static_cast<qulonglong>(problem.position + 1));
        }
    }
    return {};
}

} // namespace

std::optional<FieldFormula> PropertyPanel::operationFormula(const document::Operation& op,
                                                            const std::string& key,
                                                            std::vector<std::string> siblings) {
    if (!doc_ || !document::findOperationField(doc_->project(), op, key)) {
        return std::nullopt;
    }
    const auto it = op.formulas.find(key);
    QString problem;
    if (it != op.formulas.end()) {
        // Its own problem only: the preset's formulas are the preset editor's.
        problem = problemOf(document::operationFormulaProblems(doc_->project(), op, false,
                                                               document::formulaGeometry(*doc_)),
                            key);
    }
    const Uuid id = op.id;
    // The values when the list is shown: the page may be older than the project.
    auto variables = [this, id]() -> std::vector<tooling::FormulaVariable> {
        if (!doc_) {
            return {};
        }
        const document::Operation* o = doc_->project().findOperation(id);
        return o ? document::operationVariables(doc_->project(), *o,
                                                document::formulaGeometry(*doc_))
                 : std::vector<tooling::FormulaVariable>{};
    };
    auto put = [id, key, siblings](Project& pr, const std::optional<std::string>& formula) {
        document::Operation* o = pr.findOperation(id);
        if (!o) {
            return false;
        }
        if (formula) {
            for (const std::string& other : siblings) {
                o->formulas.erase(other); // one value, one formula
            }
            o->formulas[key] = *formula;
        } else {
            o->formulas.erase(key);
        }
        return true;
    };
    return formulaField(key, it == op.formulas.end() ? nullptr : &it->second, problem,
                        std::move(variables), std::move(put));
}

void PropertyPanel::enableOperationFormula(UnitSpinBox* box, const document::Operation& op,
                                           const std::string& key,
                                           std::vector<std::string> siblings) {
    if (std::optional<FieldFormula> f = operationFormula(op, key, std::move(siblings))) {
        box->enableFormulas(std::move(*f));
    }
}

void PropertyPanel::enableSetupFormula(UnitSpinBox* box, const Setup& setup, const std::string& key,
                                       std::function<void(Setup&)> prepare) {
    if (!doc_ || (!prepare && !document::findSetupField(doc_->project(), setup, key))) {
        return;
    }
    const auto it = setup.formulas.find(key);
    const QString problem =
        it == setup.formulas.end()
            ? QString()
            : problemOf(document::setupFormulaProblems(doc_->project(), setup,
                                                       document::formulaGeometry(*doc_)),
                        key);
    const Uuid id = setup.id;
    auto variables = [this, id]() -> std::vector<tooling::FormulaVariable> {
        const Setup* s = doc_ ? doc_->project().findSetup(id) : nullptr;
        return s ? document::setupVariables(doc_->project(), *s, document::formulaGeometry(*doc_))
                 : std::vector<tooling::FormulaVariable>{};
    };
    auto put = [id, key, prepare](Project& pr, const std::optional<std::string>& formula) {
        Setup* s = pr.findSetup(id);
        if (!s) {
            return false;
        }
        if (formula) {
            if (prepare) {
                prepare(*s);
            }
            s->formulas[key] = *formula;
        } else {
            s->formulas.erase(key);
        }
        return true;
    };
    box->enableFormulas(formulaField(key, it == setup.formulas.end() ? nullptr : &it->second,
                                     problem, std::move(variables), std::move(put)));
}

void PropertyPanel::enableVariableFormula(UnitSpinBox* box, const std::string& name) {
    if (!doc_) {
        return;
    }
    const Project& p = doc_->project();
    const auto v = std::find_if(p.variables.begin(), p.variables.end(),
                                [&](const auto& pv) { return pv.name == name; });
    if (v == p.variables.end()) {
        return;
    }
    const QString problem =
        v->formula.empty()
            ? QString()
            : problemOf(document::variableFormulaProblems(p, document::formulaGeometry(*doc_)),
                        name);
    // The project scope's, but for the variable itself.
    auto variables = [this, name]() -> std::vector<tooling::FormulaVariable> {
        if (!doc_) {
            return {};
        }
        std::vector<tooling::FormulaVariable> out =
            document::projectScopeVariables(doc_->project(), document::formulaGeometry(*doc_));
        std::erase_if(out, [&](const tooling::FormulaVariable& o) { return o.name == name; });
        return out;
    };
    auto put = [name](Project& pr, const std::optional<std::string>& formula) {
        const auto it = std::find_if(pr.variables.begin(), pr.variables.end(),
                                     [&](const auto& pv) { return pv.name == name; });
        if (it == pr.variables.end()) {
            return false;
        }
        it->formula = formula.value_or(std::string());
        return true;
    };
    box->enableFormulas(formulaField(name, v->formula.empty() ? nullptr : &v->formula, problem,
                                     std::move(variables), std::move(put)));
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

QFormLayout* PropertyPanel::addFoldGroup(QFormLayout* form, const QString& id, const QString& title,
                                         const QString& tip) {
    const QString settingsKey = QStringLiteral("operationGroups/") + id;
    const bool shown = QSettings().value(settingsKey, true).toBool();
    auto* box = new QWidget;
    box->setObjectName(QStringLiteral("group_") + id);
    auto* layout = new QVBoxLayout(box);
    layout->setContentsMargins(0, form->rowCount() > 0 ? 4 : 0, 0, 0);
    layout->setSpacing(2);
    layout->addWidget(new Rule(box));
    auto* head = new SectionHead;
    head->setObjectName(QStringLiteral("groupHead_") + id);
    head->setText(title);
    head->setToolTip(tip);
    head->setCheckable(true);
    head->setChecked(shown);
    head->setArrowType(shown ? Qt::DownArrow : Qt::RightArrow);
    head->setToolButtonStyle(Qt::ToolButtonTextBesideIcon);
    head->setAutoRaise(true);
    head->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Fixed);
    head->setMinimumWidth(0);
    QFont bold = head->font();
    bold.setBold(true);
    head->setFont(bold);
    auto* body = new QWidget;
    auto* rows = new QFormLayout(body);
    // Its rows line up with the tab's others (compactPage gives the labels one width).
    rows->setContentsMargins(0, 2, 0, 4);
    rows->setProperty("pageRows", true);
    spaceForm(rows);
    body->setVisible(shown);
    connect(head, &QToolButton::toggled, this, [settingsKey, head, body](bool on) {
        QSettings().setValue(settingsKey, on);
        head->setArrowType(on ? Qt::DownArrow : Qt::RightArrow);
        body->setVisible(on);
    });
    layout->addWidget(head);
    layout->addWidget(body);
    form->addRow(box);
    return rows;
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

} // namespace ocam::gui
