// SPDX-FileCopyrightText: OxCAM contributors
// SPDX-License-Identifier: GPL-3.0-or-later
//
// The Properties panel's geometry of an operation: what it machines, and picking it in the
// view.

#include "Appearance.hpp"
#include "FieldFormulas.hpp"
#include "FoldSection.hpp"
#include "LatheFittingsDialog.hpp"
#include "MachineLibrary.hpp"
#include "ParamEditors.hpp"
#include "PostChoices.hpp"
#include "PropertyPanel.hpp"
#include "PropertyPanelInternal.hpp"
#include "ToolLibraries.hpp"
#include "Units.hpp"
#include "WorkholdingLibrary.hpp"

#include <ocam/cad/Features.hpp>
#include <ocam/cad/SubShape.hpp>
#include <ocam/document/Commands.hpp>
#include <ocam/document/Formulas.hpp>
#include <ocam/document/Generate.hpp>
#include <ocam/document/HoleSelection.hpp>
#include <ocam/document/ModelPlacement.hpp>
#include <ocam/document/Patterns.hpp>
#include <ocam/document/PostSetup.hpp>
#include <ocam/document/Wcs.hpp>
#include <ocam/document/Workholding.hpp>
#include <ocam/foundation/Error.hpp>
#include <ocam/strategies/Common.hpp>
#include <ocam/strategies/Probing.hpp>

#include <QButtonGroup>
#include <QCheckBox>
#include <QDialog>
#include <QDialogButtonBox>
#include <QEvent>
#include <QFont>
#include <QFormLayout>
#include <QGuiApplication>
#include <QHBoxLayout>
#include <QLabel>
#include <QListWidget>
#include <QMessageBox>
#include <QPainter>
#include <QPainterPath>
#include <QPointer>
#include <QPushButton>
#include <QStyleOptionToolButton>
#include <QStylePainter>
#include <QTimer>
#include <QToolButton>
#include <QVBoxLayout>
#include <algorithm>
#include <functional>
#include <map>
#include <memory>
#include <utility>
#include <vector>

namespace ocam::gui {

namespace {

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

} // namespace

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
    // The extensions' formulas (#345), the contour's by its number: set with the rest on OK.
    struct PendingFormulas {
        std::map<std::string, std::optional<std::string>> formulas;
        FieldFormula::NewVariables variables;
        std::function<void()> show; ///< Puts the values they give in the fields.
    };
    auto pending = std::make_shared<PendingFormulas>();
    const auto takeFormula = [this, id, pending](LengthSpinBox* box, const std::string& key) {
        const document::Operation* o = doc_ ? doc_->project().findOperation(id) : nullptr;
        if (!o || !document::findOperationField(doc_->project(), *o, key)) {
            return; // a contour of an earlier file, without a number
        }
        const auto it = o->formulas.find(key);
        const QString problem = it == o->formulas.end()
                                    ? QString()
                                    : formulaProblemOf(document::operationFormulaProblems(
                                                           doc_->project(), *o, false,
                                                           document::formulaGeometry(*doc_)),
                                                       key);
        auto variables = [this, id]() -> std::vector<tooling::FormulaVariable> {
            const document::Operation* now = doc_ ? doc_->project().findOperation(id) : nullptr;
            return now ? document::operationVariables(doc_->project(), *now,
                                                      document::formulaGeometry(*doc_))
                       : std::vector<tooling::FormulaVariable>{};
        };
        box->enableFormulas(editorFormulaField(
            [this] { return doc_; }, unit_, it == o->formulas.end() ? nullptr : &it->second,
            problem, std::move(variables),
            [pending, key](const std::optional<std::string>& formula,
                           const FieldFormula::NewVariables& made) {
                pending->formulas[key] = formula;
                pending->variables.insert(pending->variables.end(), made.begin(), made.end());
                if (pending->show) {
                    pending->show();
                }
            }));
    };
    if (open) {
        // How far the cut runs on past its ends.
        start = new LengthSpinBox(ref.extendStart, unit_, 0.0, 10000.0);
        start->setDecimals(unit_ == LengthUnit::Inch ? 3 : 2);
        start->setObjectName(QStringLiteral("geometryExtendStart"));
        start->setToolTip(tr("How far the cut runs on past the end it starts from, along the "
                             "contour"));
        form->addRow(tr("Extend start"), start);
        takeFormula(start, "contour." + std::to_string(ref.contour) + ".extend_start");
        end = new LengthSpinBox(ref.extendEnd, unit_, 0.0, 10000.0);
        end->setDecimals(unit_ == LengthUnit::Inch ? 3 : 2);
        end->setObjectName(QStringLiteral("geometryExtendEnd"));
        end->setToolTip(tr("How far the cut runs on past the end it stops at, along the "
                           "contour"));
        form->addRow(tr("Extend end"), end);
        takeFormula(end, "contour." + std::to_string(ref.contour) + ".extend_end");
        // The values the formulas entered give, as OK will set them.
        // (By a weak pointer: what it shows from owns it.)
        pending->show = [this, id, state = std::weak_ptr<PendingFormulas>(pending),
                         start = QPointer<LengthSpinBox>(start), end = QPointer<LengthSpinBox>(end),
                         contour = ref.contour] {
            const std::shared_ptr<PendingFormulas> held = state.lock();
            if (!held || !doc_ || !start || !end) {
                return;
            }
            Project project = doc_->project();
            try {
                makeVariables(project, held->variables);
            } catch (const Error&) {
                // A value no longer a number: the field that asked for it says so.
            }
            document::Operation* o = project.findOperation(id);
            if (!o) {
                return;
            }
            // The values typed, which a field without a formula keeps.
            for (document::ShapeRef& r : o->geometry) {
                if (r.contour == contour && r.type == cad::SubShapeType::Edge) {
                    r.extendStart = start->mm();
                    r.extendEnd = end->mm();
                }
            }
            for (const auto& [key, formula] : held->formulas) {
                if (formula) {
                    o->formulas[key] = *formula;
                } else {
                    o->formulas.erase(key);
                }
            }
            (void)document::applyOperationFormulas(project, document::formulaGeometry(*doc_));
            for (const document::ShapeRef& r : project.findOperation(id)->geometry) {
                if (r.contour == contour && r.type == cad::SubShapeType::Edge) {
                    start->setMm(r.extendStart);
                    end->setMm(r.extendEnd);
                    break;
                }
            }
        };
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
    connect(dialog, &QDialog::accepted, this,
            [this, id, shapes, other, side, start, end, reverse, pending] {
                const document::GeometrySide stored =
                    side->isChecked() ? other : document::GeometrySide::Default;
                const double extendStart = start ? start->mm() : 0.0;
                const double extendEnd = end ? end->mm() : 0.0;
                const bool keepReverse = reverse && reverse->isChecked();
                const bool openContour = start != nullptr;
                // After the event loop has set a formula its field took as OK took the focus from
                // it.
                QTimer::singleShot(0, this, [=, this] {
                    commit("Contour settings", [&](Project& pr) {
                        if (document::Operation* o = pr.findOperation(id)) {
                            if (openContour) {
                                makeVariables(pr, pending->variables);
                                o = pr.findOperation(id);
                                for (const auto& [key, formula] : pending->formulas) {
                                    if (formula) {
                                        o->formulas[key] = *formula;
                                    } else {
                                        o->formulas.erase(key);
                                    }
                                }
                            }
                            for (document::ShapeRef& r : o->geometry) {
                                if (std::any_of(shapes.begin(), shapes.end(),
                                                [&r](const document::ShapeRef& s) {
                                                    return s.sameShape(r);
                                                })) {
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

} // namespace ocam::gui
