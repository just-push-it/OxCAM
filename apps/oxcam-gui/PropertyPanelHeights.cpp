// SPDX-FileCopyrightText: OxCAM contributors
// SPDX-License-Identifier: GPL-3.0-or-later
//
// The Properties panel's heights, limits and orientation of an operation.

#include "ComboLists.hpp"
#include "FoldSection.hpp"
#include "LatheFittingsDialog.hpp"
#include "MachineLibrary.hpp"
#include "ParamEditors.hpp"
#include "PostChoices.hpp"
#include "PostLibrary.hpp"
#include "PropertyPanel.hpp"
#include "PropertyPanelInternal.hpp"
#include "ToolLibraries.hpp"
#include "ToolTips.hpp"
#include "Units.hpp"
#include "ViewColors.hpp"
#include "WorkholdingLibrary.hpp"

#include <ocam/cad/Features.hpp>
#include <ocam/cad/SubShape.hpp>
#include <ocam/document/Commands.hpp>
#include <ocam/document/Generate.hpp>
#include <ocam/document/Patterns.hpp>
#include <ocam/document/PostSetup.hpp>
#include <ocam/document/Workholding.hpp>
#include <ocam/foundation/Error.hpp>
#include <ocam/strategies/Common.hpp>
#include <ocam/strategies/Probing.hpp>
#include <ocam/strategies/Turning.hpp>

#include <QComboBox>
#include <QDoubleSpinBox>
#include <QEvent>
#include <QFormLayout>
#include <QFrame>
#include <QHBoxLayout>
#include <QHideEvent>
#include <QLabel>
#include <QMessageBox>
#include <QPushButton>
#include <QShowEvent>
#include <QSignalBlocker>
#include <QToolButton>
#include <algorithm>
#include <functional>
#include <tuple>
#include <utility>
#include <vector>

namespace ocam::gui {

namespace {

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

} // namespace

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
        {tr("Retract"), &document::OperationHeights::retract,
         topBottom || document::usesHoleTop(type)
             ? std::vector<HeightRef>{R::StockTop, R::PartTop, R::Clearance, R::TopHeight,
                                      R::Origin}
             : std::vector<HeightRef>{R::StockTop, R::PartTop, R::Clearance, R::Origin},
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
                        {R::TopHeight, R::HoleTop, R::Retract, R::StockTop, R::PartTop, R::Origin},
                        tr("Where the hole cycles start feeding and retract to between pecks "
                           "(the R plane): above each hole's own top, or one height for all")});
    } else {
        rows.push_back(
            {tr("Feed"), &document::OperationHeights::feed,
             topBottom ? std::vector<HeightRef>{R::Retract, R::TopHeight, R::StockTop, R::PartTop,
                                                R::Origin}
                       : std::vector<HeightRef>{R::Retract, R::StockTop, R::PartTop, R::Origin},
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
    } else if (type == "bore") {
        rows.push_back({tr("Top"),
                        &document::OperationHeights::top,
                        {R::Geometry, R::StockTop, R::PartTop, R::Origin},
                        tr("Top of the holes: the highest of the selected holes, or one height "
                           "you set. A Feed height measured from it is above every step of the "
                           "holes")});
    } else if (document::usesHoleTop(type)) {
        rows.push_back({tr("Top"),
                        &document::OperationHeights::top,
                        {R::HoleTop, R::Geometry, R::StockTop, R::PartTop, R::Origin},
                        tr("Top of the holes: each hole's own, or one height for all")});
    }
    if (document::usesHoleBottom(type)) {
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
        auto* offset = operationLength(current.offset, unit_, -100000.0);
        // Sized by the panel, not by its range, so the row fits the dock.
        offset->setSizePolicy(QSizePolicy::Ignored, offset->sizePolicy().verticalPolicy());
        offset->setMinimumWidth(50);
        // Pick: the next face or edge picked in the view.
        auto* pick = new QToolButton;
        pick->setText(tr("Pick"));
        pick->setCheckable(true);
        pick->setChecked(picking);
        pick->setToolTip(tr("Measure this height from the face or edge you pick next (the Z of its "
                            "centre)"));
        // The reference across the row, the offset and Pick under it: side by side they cut the
        // reference's name short in the dock (#372).
        auto* line = fieldRow();
        line->addWidget(offset, 1);
        line->addWidget(pick);
        form->addRow(row.name, ref);
        form->addRow(QString(), line);
        ref->setObjectName(QStringLiteral("heightFrom_") +
                           row.name.toLower().section(QLatin1Char(' '), 0, 0));
        offset->setObjectName(QStringLiteral("heightOffset_") +
                              row.name.toLower().section(QLatin1Char(' '), 0, 0));
        pick->setObjectName(QStringLiteral("heightPick_") +
                            row.name.toLower().section(QLatin1Char(' '), 0, 0));
        if (QWidget* rowLabel = form->labelForField(ref)) {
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
        // Not typed: the offset stored when it runs, not the one this page was built with (a
        // typed offset is committed before the page is rebuilt).
        auto apply = [this, id, field, formulaKey](HeightSetting setting, bool typed = false) {
            commit("Change operation heights", [&](Project& pr) {
                if (document::Operation* o = pr.findOperation(id)) {
                    o->heights = document::effectiveHeights(*o); // all of them as shown
                    if (!typed) {
                        setting.offset = (o->heights.*field).offset;
                    }
                    o->heights.*field = setting;
                    if (typed) {
                        o->formulas.erase(formulaKey);
                    }
                }
            });
        };
        const QString heightName = row.name.toLower();
        // The next face or edge picked in the view, with the row's stored
        // offset (apply takes it when the pick is made).
        auto startPick = [this, pickId, heightName, apply] {
            withPick(pickId, std::nullopt,
                     tr("Pick a face or edge for the %1 height").arg(heightName),
                     [apply](const document::ShapeRef& shape) {
                         apply({HeightRef::Picked, 0.0, shape});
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
                [this, ref, apply, current, startPick, pickId] {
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
                    apply({from, current.offset,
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
        if (QWidget* rowLabel = form->labelForField(ref)) {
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
    showHighlights();
}

void PropertyPanel::showHighlights() {
    std::vector<document::ShapeRef> shapes;
    if (isVisible()) {
        shapes = chipHighlight_;
        shapes.insert(shapes.end(), geometryRows_.begin(), geometryRows_.end());
    }
    emit featureHighlighted(shapes);
}

void PropertyPanel::showEvent(QShowEvent* event) {
    QScrollArea::showEvent(event);
    showHeightsOverlay();
    showHighlights();
    emit dimensionsShown(dimensions_);
}

void PropertyPanel::hideEvent(QHideEvent* event) {
    QScrollArea::hideEvent(event);
    showHeightsOverlay();
    emit featureHighlighted({});
    emit dimensionsShown({});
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

    // Under a heading that folds, as the Collisions rows and the Settings tab's groups (#372).
    form =
        addFoldGroup(form, QStringLiteral("limits"), tr("Limits along the rotary axis"),
                     tr("Where along the part the tool may cut. The Back is the end at the "
                        "workholding (the chuck or faceplate), the Front the free end, towards a "
                        "tailstock. Offsets go into the range: a positive one moves a limit "
                        "towards the other, a negative one out past its reference."));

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
        auto* offset = operationLength(current.offset, unit_, -100000.0);
        offset->setSizePolicy(QSizePolicy::Ignored, offset->sizePolicy().verticalPolicy());
        offset->setMinimumWidth(50);
        offset->setToolTip(tr("Into the range: positive moves the limit towards the other one, "
                              "negative out past its reference"));
        const QString pickId = QStringLiteral("limit_") + row.key;
        auto* pick = new QToolButton;
        pick->setText(tr("Pick"));
        pick->setCheckable(true);
        pick->setChecked(pending_ && pending_->id == pickId);
        pick->setToolTip(tr("Measure this limit from the face or edge you pick next (its centre "
                            "along the axis)"));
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
        // As a height's: the reference across the row, the offset and Pick under it (#372).
        auto* line = fieldRow();
        line->addWidget(offset, 1);
        line->addWidget(pick);
        form->addRow(row.name, ref);
        form->addRow(QString(), line);
        form->addRow(QString(), end);
        if (QWidget* rowLabel = form->labelForField(ref)) {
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
        // Not typed: the offset stored when it runs, as a height's.
        auto apply = [this, id, field, formulaKey](LimitSetting setting, bool typed = false) {
            commit("Change operation limits", [&](Project& pr) {
                if (document::Operation* o = pr.findOperation(id)) {
                    if (!typed) {
                        setting.offset = (o->limits.*field).offset;
                    }
                    o->limits.*field = setting;
                    if (typed) {
                        o->formulas.erase(formulaKey);
                    }
                }
            });
        };
        // The setting with what the row shows; the offset is the one typed, else apply takes the
        // stored one (the field shows it rounded).
        auto settingNow = [ref, end, current](double typedOffset) {
            const auto from = static_cast<LimitRef>(ref->currentData().toInt());
            return LimitSetting{from, typedOffset,
                                from == LimitRef::Picked ? current.shape
                                                         : std::optional<document::ShapeRef>{},
                                static_cast<LimitEnd>(end->currentData().toInt())};
        };
        connect(ref, &QComboBox::currentIndexChanged, this,
                [apply, settingNow, current] { apply(settingNow(current.offset)); });
        connect(offset, &LengthSpinBox::mmChanged, this,
                [apply, settingNow](double v) { apply(settingNow(v), true); });
        connect(end, &QComboBox::currentIndexChanged, this,
                [apply, settingNow, current] { apply(settingNow(current.offset)); });
        const QString limitName = row.key == QStringLiteral("front") ? tr("Front") : tr("Back");
        connect(pick, &QToolButton::clicked, this, [this, pickId, limitName, end, apply] {
            const auto how = static_cast<LimitEnd>(end->currentData().toInt());
            withPick(pickId, std::nullopt,
                     tr("Pick a face or edge for the %1 limit").arg(limitName),
                     [how, apply](const document::ShapeRef& shape) {
                         apply({LimitRef::Picked, 0.0, shape, how});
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
        const double offset = document::effectiveHeights(op).top.offset;
        marks(
            QStringLiteral("top"), tr("Hole top"),
            [offset](const Hole& h) { return h.top + offset; }, kTop);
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
                return stopAt(h, (fromTop ? h.top - h.segments : h.bottom) + offset);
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
    zFromFace->setToolTip(tr("Turns the tool axis to the outward normal of the planar face you "
                             "pick next. The origin stays at the setup's WCS origin"));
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
    xFromEdge->setToolTip(tr("Turns the operation's +X about the tool axis along the straight "
                             "edge you pick next; again on the same edge reverses X"));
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
        const char* key; ///< Its formula's (#345).
        const char* label;
        const char* tip;
        double document::OrientationAngles::*angle;
    };
    static const Turn kTurns[] = {
        {"opTilt", "orientation.tilt", QT_TR_NOOP("Tilt"),
         QT_TR_NOOP("Turns the setup's WCS about its X axis (on a 4th axis about X, the A "
                    "index). Applied first"),
         &document::OrientationAngles::tilt},
        {"opLean", "orientation.lean", QT_TR_NOOP("Lean"),
         QT_TR_NOOP("Turns the tilted WCS about its Y axis, between -90° and 90°. Applied after "
                    "the tilt"),
         &document::OrientationAngles::lean},
        {"opSpin", "orientation.spin", QT_TR_NOOP("Spin"),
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
        // A formula of a turn gives the operation an orientation of its own, as a typed one.
        enableOperationFormula(spin, op, turn.key, {}, [](document::Operation& o) {
            if (!o.orientation) {
                o.orientation = document::ToolOrientation{};
            }
        });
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
        index->setToolTip(tr("C position for this operation"));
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

} // namespace ocam::gui
