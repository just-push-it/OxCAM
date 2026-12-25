// SPDX-FileCopyrightText: OxCAM contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#include "ProjectTree.hpp"

#include <ocam/document/Folders.hpp>
#include <ocam/document/Patterns.hpp>
#include <ocam/document/PostSetup.hpp>
#include <ocam/document/Snippets.hpp>
#include <ocam/tooling/Tool.hpp>

#include <QDropEvent>
#include <QHeaderView>
#include <QKeyEvent>
#include <QLineEdit>
#include <QMouseEvent>
#include <QPainter>
#include <QPainterPath>
#include <QPixmap>
#include <QScopeGuard>
#include <QSet>
#include <QStyle>
#include <QStyledItemDelegate>
#include <algorithm>
#include <cmath>
#include <vector>

namespace ocam::gui {
namespace {

constexpr int kKindRole = Qt::UserRole;
constexpr int kIdRole = Qt::UserRole + 1;
constexpr int kGroupRole = Qt::UserRole + 2;
constexpr int kNameRole = Qt::UserRole + 3; ///< An operation's or setup's name, without its time.
constexpr int kSecondsRole = Qt::UserRole + 4; ///< An operation's estimated time [s], when known.
// ProjectTree::kInsertRole and kStockRole (in the header) come after these.

QString qs(const std::string& s) {
    return QString::fromStdString(s);
}

/// A G-code insert's icon (issue #247), while it has no problem: a sheet of program lines.
QIcon insertIcon() {
    constexpr int kSize = 16;
    QPixmap pixmap(kSize, kSize);
    pixmap.fill(Qt::transparent);
    QPainter p(&pixmap);
    p.setRenderHint(QPainter::Antialiasing);
    const QColor colour(110, 120, 200);
    p.setPen(QPen(colour, 1.2));
    p.setBrush(QColor(110, 120, 200, 40));
    p.drawRoundedRect(QRectF(2.5, 1.5, 11.0, 13.0), 1.5, 1.5);
    p.setPen(QPen(colour, 1.4, Qt::SolidLine, Qt::RoundCap));
    for (int i = 0; i < 3; ++i) {
        const double y = 5.0 + i * 3.0;
        p.drawLine(QPointF(5.0, y), QPointF(i == 1 ? 9.0 : 11.0, y));
    }
    return QIcon(pixmap);
}

/// A pattern folder's icon (#220): a grid of squares for a linear pattern, dots round a circle
/// for a circular one, the first instance filled.
QIcon patternIcon(document::PatternKind kind, const QColor& colour) {
    constexpr int kSize = 16;
    QPixmap pixmap(kSize, kSize);
    pixmap.fill(Qt::transparent);
    QPainter p(&pixmap);
    p.setRenderHint(QPainter::Antialiasing);
    p.setPen(QPen(colour, 1.2));
    if (kind == document::PatternKind::Linear) {
        for (int i = 0; i < 2; ++i) {
            for (int j = 0; j < 2; ++j) {
                p.setBrush(i == 0 && j == 1 ? QBrush(colour) : QBrush(Qt::NoBrush));
                p.drawRect(QRectF(1.5 + i * 7.5, 1.5 + j * 7.5, 5.0, 5.0));
            }
        }
    } else {
        for (int i = 0; i < 6; ++i) {
            const double a = i * kPi / 3.0;
            p.setBrush(i == 0 ? QBrush(colour) : QBrush(Qt::NoBrush));
            p.drawEllipse(QPointF(8.0 + 5.2 * std::cos(a), 8.0 - 5.2 * std::sin(a)), 1.9, 1.9);
        }
    }
    return QIcon(pixmap);
}

/// The eye on a model's line (#570): open while the 3D view shows the model, faint and crossed
/// out while it is hidden.
QIcon eyeIcon(bool hidden, QColor colour, qreal ratio) {
    constexpr int kSize = 16;
    QPixmap pixmap(QSize(kSize, kSize) * ratio);
    pixmap.setDevicePixelRatio(ratio);
    pixmap.fill(Qt::transparent);
    QPainter p(&pixmap);
    p.setRenderHint(QPainter::Antialiasing);
    if (hidden) {
        colour.setAlphaF(0.55F);
    }
    QPainterPath eye(QPointF(1.5, 8.0));
    eye.quadTo(QPointF(8.0, 0.5), QPointF(14.5, 8.0));
    eye.quadTo(QPointF(8.0, 15.5), QPointF(1.5, 8.0));
    if (hidden) {
        eye.moveTo(3.0, 13.5);
        eye.lineTo(13.0, 2.5);
    }
    p.setPen(QPen(colour, 1.3, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
    p.drawPath(eye);
    if (!hidden) {
        p.setPen(Qt::NoPen);
        p.setBrush(colour);
        p.drawEllipse(QPointF(8.0, 8.0), 2.3, 2.3);
    }
    p.end();
    QIcon icon(pixmap);
    icon.addPixmap(pixmap, QIcon::Selected); // as drawn: the style would tint it
    return icon;
}

/// A short length in a tool's unit: 0.5" or 12.7mm.
QString shortLength(double mm, LengthUnit unit) {
    return unit == LengthUnit::Inch ? QString::number(mm / 25.4, 'g', 4) + QStringLiteral("\"")
                                    : QString::number(mm, 'g', 4) + QStringLiteral("mm");
}

/// Ø0.5", R0.01", 4FL for milling tools; R0.8mm for inserts.
QString toolDetail(const tooling::Tool& t) {
    QStringList parts;
    if (tooling::isTurningTool(t.type)) {
        if (t.insert.noseRadius > 0.0) {
            parts << QStringLiteral("R") + shortLength(t.insert.noseRadius, t.unit);
        }
    } else {
        parts << QStringLiteral("Ø") + shortLength(t.mill.diameter, t.unit);
        if (t.mill.cornerRadius > 0.0) {
            parts << QStringLiteral("R") + shortLength(t.mill.cornerRadius, t.unit);
        }
        if (t.mill.flutes > 0) {
            parts << QStringLiteral("%1FL").arg(t.mill.flutes);
        }
    }
    return parts.join(QStringLiteral(", "));
}

Selection::Kind kindOf(const QTreeWidgetItem* item) {
    return static_cast<Selection::Kind>(item->data(0, kKindRole).toInt());
}

std::optional<Uuid> idOf(const QTreeWidgetItem* item) {
    return Uuid::parse(item->data(0, kIdRole).toString().toStdString());
}

QString itemKey(const QTreeWidgetItem* item) {
    const QString group = item->data(0, kGroupRole).toString();
    return group.isEmpty() ? item->data(0, kIdRole).toString() : group;
}

/// The operations under an item (in folders too), and those of them turned off (struck out).
void countOperations(const QTreeWidgetItem* item, int& count, int& off) {
    for (int i = 0; i < item->childCount(); ++i) {
        const QTreeWidgetItem* child = item->child(i);
        if (kindOf(child) == Selection::Kind::Folder) {
            countOperations(child, count, off);
        } else if (kindOf(child) == Selection::Kind::Operation) {
            ++count;
            off += child->font(0).strikeOut() ? 1 : 0;
        }
    }
}

/// The in-process stock of the operations under an item (in folders too) that have one (#251):
/// how many, how many are ready, and whether any is being computed or waits to be.
void countStock(const QTreeWidgetItem* item, int stockRole, int& total, int& ready, bool& active) {
    using StockState = ProjectTree::StockState;
    for (int i = 0; i < item->childCount(); ++i) {
        const QTreeWidgetItem* child = item->child(i);
        if (kindOf(child) == Selection::Kind::Folder) {
            countStock(child, stockRole, total, ready, active);
            continue;
        }
        if (kindOf(child) != Selection::Kind::Operation) {
            continue;
        }
        const auto stock = static_cast<StockState>(child->data(0, stockRole).toInt());
        if (stock == StockState::Unknown) {
            continue;
        }
        ++total;
        ready += stock == StockState::Ready ? 1 : 0;
        active = active || stock == StockState::Computing || stock == StockState::Waiting;
    }
}

/// The setup line an item is in (itself for a setup), or nullptr.
QTreeWidgetItem* setupOf(QTreeWidgetItem* item) {
    while (item && kindOf(item) != Selection::Kind::Setup) {
        item = item->parent();
    }
    return item;
}

/// Whether `item` is `ancestor` or lies under it.
bool isUnder(const QTreeWidgetItem* item, const QTreeWidgetItem* ancestor) {
    for (; item; item = item->parent()) {
        if (item == ancestor) {
            return true;
        }
    }
    return false;
}

/// The editor of a name in its line (#322). It shows the name it is given, not the line's text
/// (an operation's time, a setup's total), and hands the text typed back to `commit` instead of
/// writing it into the line: the rename is a command, and the tree is rebuilt after it.
/// It also draws the eye in front of a model's name (#570), in the text's colour of the moment.
class NameDelegate : public QStyledItemDelegate {
public:
    NameDelegate(QObject* parent, std::function<QString()> name,
                 std::function<void(const QString&)> commit,
                 std::function<bool(const Uuid&)> modelHidden)
        : QStyledItemDelegate(parent), name_(std::move(name)), commit_(std::move(commit)),
          modelHidden_(std::move(modelHidden)) {}

    QWidget* createEditor(QWidget* parent, const QStyleOptionViewItem& /*option*/,
                          const QModelIndex& /*index*/) const override {
        return new QLineEdit(parent);
    }

    void setEditorData(QWidget* editor, const QModelIndex& /*index*/) const override {
        // Once: the line's icon and time change while it is edited (a toolpath generating), and
        // each change would put the name back over what was typed.
        if (editor->property(kFilled).toBool()) {
            return;
        }
        editor->setProperty(kFilled, true);
        auto* line = static_cast<QLineEdit*>(editor);
        line->setText(name_());
        line->selectAll();
    }

    void setModelData(QWidget* editor, QAbstractItemModel* /*model*/,
                      const QModelIndex& /*index*/) const override {
        commit_(static_cast<QLineEdit*>(editor)->text());
    }

protected:
    void initStyleOption(QStyleOptionViewItem* option, const QModelIndex& index) const override {
        QStyledItemDelegate::initStyleOption(option, index);
        if (static_cast<Selection::Kind>(index.data(kKindRole).toInt()) != Selection::Kind::Model) {
            return;
        }
        const auto id = Uuid::parse(index.data(kIdRole).toString().toStdString());
        const QStyle::State state = option->state;
        const auto group = !state.testFlag(QStyle::State_Enabled) ? QPalette::Disabled
                           : state.testFlag(QStyle::State_Active) ? QPalette::Active
                                                                  : QPalette::Inactive;
        const auto role =
            state.testFlag(QStyle::State_Selected) ? QPalette::HighlightedText : QPalette::Text;
        option->features |= QStyleOptionViewItem::HasDecoration;
        option->icon = eyeIcon(id && modelHidden_(*id), option->palette.color(group, role),
                               option->widget ? option->widget->devicePixelRatioF() : 1.0);
    }

    bool eventFilter(QObject* object, QEvent* event) override {
        // Esc and Enter are the editor's, not the window's shortcuts (cancel a pick, end a
        // contour).
        if (event->type() == QEvent::ShortcutOverride) {
            const int key = static_cast<QKeyEvent*>(event)->key();
            if (key == Qt::Key_Escape || key == Qt::Key_Return || key == Qt::Key_Enter) {
                event->accept();
                return true;
            }
        }
        // Tab ends the edit as Enter does; it would go on to edit the next line's name.
        if (event->type() == QEvent::KeyPress) {
            const int key = static_cast<QKeyEvent*>(event)->key();
            if (auto* editor = qobject_cast<QWidget*>(object);
                editor && (key == Qt::Key_Tab || key == Qt::Key_Backtab)) {
                emit commitData(editor);
                emit closeEditor(editor, QAbstractItemDelegate::NoHint);
                return true;
            }
        }
        return QStyledItemDelegate::eventFilter(object, event);
    }

private:
    static constexpr const char* kFilled = "ocamNameFilled";
    std::function<QString()> name_;
    std::function<void(const QString&)> commit_;
    std::function<bool(const Uuid&)> modelHidden_;
};

} // namespace

QString formatRunTime(double seconds) {
    const long total = std::lround(std::max(0.0, seconds));
    const long h = total / 3600;
    const long m = (total / 60) % 60;
    const long s = total % 60;
    return h > 0 ? QStringLiteral("%1:%2:%3")
                       .arg(h)
                       .arg(m, 2, 10, QLatin1Char('0'))
                       .arg(s, 2, 10, QLatin1Char('0'))
                 : QStringLiteral("%1:%2").arg(m).arg(s, 2, 10, QLatin1Char('0'));
}

ProjectTree::ProjectTree(QWidget* parent) : QTreeWidget(parent) {
    setHeaderLabels({tr("Item"), tr("Details")});
    header()->setSectionResizeMode(0, QHeaderView::ResizeToContents);
    // Several operations can be selected, in one setup or across setups (#140); other items one
    // at a time (trimSelection).
    setSelectionMode(QAbstractItemView::ExtendedSelection);
    // Operations and folders drag between operations and folders, or onto a folder or a setup
    // (its end); setups between setups. The item flags set in addItem() and rebuild() decide what
    // can be dragged, dropTarget() where it can go.
    setDragDropMode(QAbstractItemView::InternalMove);
    setDefaultDropAction(Qt::MoveAction);
    setDropIndicatorShown(true);
    invisibleRootItem()->setFlags(Qt::ItemIsEnabled);
    // Names are edited in their line by editName() alone (F2, Rename; #322), never by a click or
    // a key of the tree's own.
    setEditTriggers(QAbstractItemView::NoEditTriggers);
    setItemDelegateForColumn(
        0, new NameDelegate(
               this, [this] { return renameFrom_; },
               [this](const QString& text) {
                   const QString name = text.trimmed();
                   if (name.isEmpty() || name == renameFrom_) {
                       return;
                   }
                   // Once the editor has closed: the rename rebuilds the tree, the edited line
                   // with it.
                   QMetaObject::invokeMethod(
                       this, [this, item = renaming_, name] { emit renameRequested(item, name); },
                       Qt::QueuedConnection);
               },
               [this](const Uuid& model) { return modelHidden_ && modelHidden_(model); }));
    setContextMenuPolicy(Qt::CustomContextMenu);
    connect(this, &QWidget::customContextMenuRequested, this, [this](const QPoint& pos) {
        QTreeWidgetItem* item = itemAt(pos);
        if (!item) {
            return;
        }
        const QString group = item->data(0, kGroupRole).toString();
        if (group.isEmpty()) {
            // On one of several selected items the menu is for all of them.
            if (item->isSelected()) {
                setCurrentItem(item, 0, QItemSelectionModel::NoUpdate);
            } else {
                setCurrentItem(item);
            }
        }
        emit contextMenuRequested(group.isEmpty() ? selection() : Selection{}, group,
                                  viewport()->mapToGlobal(pos));
    });
    const auto announce = [this] {
        if (trimming_) {
            return;
        }
        trimSelection();
        const Selection now = selection();
        if (now != emitted_) {
            emitted_ = now;
            emit currentSelectionChanged(now);
        }
    };
    connect(this, &QTreeWidget::currentItemChanged, this, announce);
    connect(this, &QTreeWidget::itemSelectionChanged, this, announce);
    spin_ = new QTimer(this);
    spin_->setInterval(90);
    connect(spin_, &QTimer::timeout, this, [this] {
        ++spinStep_;
        updateStates(false);
    });
}

void ProjectTree::setOperationState(std::function<OperationState(const Uuid&)> state) {
    state_ = std::move(state);
}

void ProjectTree::setStockState(std::function<StockState(const Uuid&)> state) {
    stock_ = std::move(state);
}

void ProjectTree::setModelHidden(std::function<bool(const Uuid&)> hidden) {
    modelHidden_ = std::move(hidden);
}

void ProjectTree::setOperationInfo(std::function<OperationInfo(const Uuid&)> info) {
    info_ = std::move(info);
}

void ProjectTree::setSetupInfo(std::function<SetupInfo(const Uuid&)> info) {
    setupInfo_ = std::move(info);
}

QIcon ProjectTree::stateIcon(OperationState state, StockState stock) const {
    constexpr int kSize = 16;
    QPixmap pixmap(kSize, kSize);
    pixmap.fill(Qt::transparent);
    QPainter p(&pixmap);
    p.setRenderHint(QPainter::Antialiasing);
    const QRectF box(1.5, 1.5, kSize - 3.0, kSize - 3.0);
    switch (state) {
    case OperationState::Ready: {
        const QColor green(60, 170, 90);
        const QPolygonF check({QPointF(4.5, 8.2), QPointF(7.0, 10.8), QPointF(11.5, 5.2)});
        if (stock == StockState::Unknown || stock == StockState::Ready) {
            // Done: the toolpath, and its in-process stock when it has one.
            p.setPen(Qt::NoPen);
            p.setBrush(green);
            p.drawEllipse(box);
            p.setPen(QPen(Qt::white, 1.8, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
            p.drawPolyline(check);
            break;
        }
        // The toolpath is ready, its in-process stock is not (#251): the check is not filled, so
        // it differs by its fill, not its hue. Being computed, a short thick arc turns round a
        // faint ring (not the blue spinner of generation, which has no check).
        const QRectF ring = box.adjusted(0.6, 0.6, -0.6, -0.6);
        p.setBrush(Qt::NoBrush);
        if (stock == StockState::Computing) {
            QColor faint = green;
            faint.setAlphaF(0.4F);
            p.setPen(QPen(faint, 1.2));
            p.drawEllipse(ring);
            p.setPen(QPen(green, 2.4, Qt::SolidLine, Qt::FlatCap));
            p.drawArc(ring, -spinStep_ * 30 * 16, 110 * 16);
        } else {
            p.setPen(QPen(green, 1.3));
            p.drawEllipse(ring);
        }
        p.setPen(QPen(green, 1.8, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
        p.drawPolyline(check);
        break;
    }
    case OperationState::Warning: {
        QPainterPath triangle;
        triangle.moveTo(8.0, 1.5);
        triangle.lineTo(14.8, 14.0);
        triangle.lineTo(1.2, 14.0);
        triangle.closeSubpath();
        p.setPen(Qt::NoPen);
        p.setBrush(QColor(240, 170, 40));
        p.drawPath(triangle);
        p.setPen(QPen(QColor(40, 30, 10), 1.8, Qt::SolidLine, Qt::RoundCap));
        p.drawLine(QPointF(8.0, 5.8), QPointF(8.0, 9.6));
        p.drawPoint(QPointF(8.0, 12.0));
        break;
    }
    case OperationState::Error:
        p.setPen(Qt::NoPen);
        p.setBrush(QColor(215, 60, 50));
        p.drawEllipse(box);
        p.setPen(QPen(Qt::white, 1.8, Qt::SolidLine, Qt::RoundCap));
        p.drawLine(QPointF(5.3, 5.3), QPointF(10.7, 10.7));
        p.drawLine(QPointF(10.7, 5.3), QPointF(5.3, 10.7));
        break;
    case OperationState::WaitingForStock: {
        // An hourglass: it waits for the operations before it.
        QPainterPath glass;
        glass.moveTo(3.5, 2.0);
        glass.lineTo(12.5, 2.0);
        glass.lineTo(8.0, 8.0);
        glass.lineTo(12.5, 14.0);
        glass.lineTo(3.5, 14.0);
        glass.lineTo(8.0, 8.0);
        glass.closeSubpath();
        p.setPen(QPen(QColor(80, 150, 240), 1.4, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
        p.setBrush(Qt::NoBrush);
        p.drawPath(glass);
        p.setPen(Qt::NoPen);
        p.setBrush(QColor(80, 150, 240));
        p.drawPolygon(QPolygonF({QPointF(5.5, 13.0), QPointF(10.5, 13.0), QPointF(8.0, 10.0)}));
        break;
    }
    case OperationState::Generating:
        p.setPen(QPen(QColor(80, 150, 240), 2.2, Qt::SolidLine, Qt::RoundCap));
        p.drawArc(box.adjusted(1, 1, -1, -1), -spinStep_ * 30 * 16, 270 * 16);
        break;
    case OperationState::None:
        p.setPen(QPen(QColor(140, 140, 140), 1.4));
        p.setBrush(Qt::NoBrush);
        p.drawEllipse(box.adjusted(1, 1, -1, -1));
        break;
    }
    return QIcon(pixmap);
}

void ProjectTree::refreshStates() {
    updateStates(true);
}

void ProjectTree::updateStates(bool withInfo) {
    static_assert(kStockRole != kInsertRole && kInsertRole > kSecondsRole);
    bool spinning = false;
    for (QTreeWidgetItemIterator it(this); *it; ++it) {
        if (static_cast<Selection::Kind>((*it)->data(0, kKindRole).toInt()) !=
            Selection::Kind::Operation) {
            continue;
        }
        const auto id = Uuid::parse((*it)->data(0, kIdRole).toString().toStdString());
        const OperationState state = state_ && id ? state_(*id) : OperationState::None;
        const StockState stock = stock_ && id ? stock_(*id) : StockState::Unknown;
        // An insert shows what it is, until it has a problem to show.
        const bool plainInsert = (*it)->data(0, kInsertRole).toBool() &&
                                 (state == OperationState::Ready || state == OperationState::None ||
                                  state == OperationState::WaitingForStock);
        // Turning: the generating spinner, and the arc of a stock being computed under a ready
        // toolpath's check (the only icon that shows it).
        spinning =
            spinning || state == OperationState::Generating ||
            (!plainInsert && state == OperationState::Ready && stock == StockState::Computing);
        (*it)->setData(0, kStockRole, static_cast<int>(stock));
        (*it)->setIcon(0, plainInsert ? insertIcon() : stateIcon(state, stock));
        if (id && info_ && withInfo) {
            const OperationInfo info = info_(*id);
            const QString name = (*it)->data(0, kNameRole).toString();
            (*it)->setData(0, kSecondsRole, info.seconds ? QVariant(*info.seconds) : QVariant());
            (*it)->setText(
                0, info.seconds ? QStringLiteral("%1 (%2)").arg(name, formatRunTime(*info.seconds))
                                : name);
            (*it)->setToolTip(0, info.tooltip);
            (*it)->setToolTip(1, info.tooltip);
        }
    }
    if (withInfo) {
        // A setup: the total of its operations' times ("OP1 - In Vise (1:39)"), of those that
        // have a toolpath, and of its program's tool changes (#172). A folder: its operations'
        // (#194).
        for (QTreeWidgetItemIterator it(this); *it; ++it) {
            const auto kind = static_cast<Selection::Kind>((*it)->data(0, kKindRole).toInt());
            if (kind != Selection::Kind::Setup && kind != Selection::Kind::Folder) {
                continue;
            }
            double total = 0.0;
            const bool any = totalSeconds(*it, total);
            const QString name = (*it)->data(0, kNameRole).toString();
            if (kind == Selection::Kind::Folder) {
                int count = 0;
                int off = 0;
                countOperations(*it, count, off);
                (*it)->setText(0, any ? QStringLiteral("%1 (%2)").arg(name, formatRunTime(total))
                                      : name);
                QString tip = tr("%n operations", nullptr, count);
                if (off > 0) {
                    tip += QLatin1Char('\n') + tr("Turned off: %n", nullptr, off);
                }
                if (any) {
                    tip = tr("Estimated run time of the folder's operations: %1")
                              .arg(formatRunTime(total)) +
                          QLatin1Char('\n') + tip;
                }
                (*it)->setToolTip(0, tip);
                continue;
            }
            const double operations = total;
            SetupInfo setup;
            if (const auto id = idOf(*it); id && setupInfo_ && any) {
                setup = setupInfo_(*id);
            }
            const double changes = setup.toolChanges * setup.toolChangeTime;
            const bool withChanges = setup.toolChanges > 0 && setup.toolChangeTime > 0.0;
            if (withChanges) {
                total += changes;
            }
            QString text = any ? QStringLiteral("%1 (%2)").arg(name, formatRunTime(total)) : name;
            // How far its in-process stock has got while it is computed or waits (#251); nothing
            // once complete.
            int stockTotal = 0;
            int stockReady = 0;
            bool stockActive = false;
            countStock(*it, kStockRole, stockTotal, stockReady, stockActive);
            if (stockActive && stockReady < stockTotal) {
                text += QStringLiteral(" · ") + tr("stock %1/%2").arg(stockReady).arg(stockTotal);
            }
            (*it)->setText(0, text);
            QString tip;
            if (any && withChanges) {
                tip = tr("Estimated run time of the setup: %1").arg(formatRunTime(total)) +
                      QLatin1Char('\n') + tr("Operations: %1").arg(formatRunTime(operations)) +
                      QLatin1Char('\n') +
                      tr("Tool changes: %1 × %2 = %3")
                          .arg(setup.toolChanges)
                          .arg(formatRunTime(setup.toolChangeTime), formatRunTime(changes));
            } else if (any) {
                tip = tr("Estimated run time of the setup's operations: %1")
                          .arg(formatRunTime(total));
            }
            if (stockActive && stockReady < stockTotal) {
                tip += (tip.isEmpty() ? QString() : QStringLiteral("\n")) +
                       tr("In-process stock: %1 of %2 operations ready")
                           .arg(stockReady)
                           .arg(stockTotal);
            }
            (*it)->setToolTip(0, tip);
        }
    }
    if (spinning && !spin_->isActive()) {
        spin_->start();
    } else if (!spinning) {
        spin_->stop();
    }
}

bool ProjectTree::totalSeconds(const QTreeWidgetItem* item, double& total) {
    bool any = false;
    for (int i = 0; i < item->childCount(); ++i) {
        const QTreeWidgetItem* child = item->child(i);
        if (kindOf(child) == Selection::Kind::Folder) {
            any = totalSeconds(child, total) || any;
            continue;
        }
        const QVariant seconds = child->data(0, kSecondsRole);
        if (seconds.isValid()) {
            total += seconds.toDouble();
            any = true;
        }
    }
    return any;
}

QTreeWidgetItem* ProjectTree::addItem(QTreeWidgetItem* parent, const QString& text,
                                      Selection::Kind kind, const Uuid& id, const QString& detail) {
    auto* item = new QTreeWidgetItem(parent, {text, detail});
    Qt::ItemFlags flags = Qt::ItemIsSelectable | Qt::ItemIsEnabled;
    if (kind != Selection::Kind::Tool) {
        flags |= Qt::ItemIsEditable; // its name, by editName()
    }
    if (kind == Selection::Kind::Operation) {
        flags |= Qt::ItemIsDragEnabled;
    } else if (kind == Selection::Kind::Setup || kind == Selection::Kind::Folder) {
        flags |= Qt::ItemIsDragEnabled | Qt::ItemIsDropEnabled;
    }
    item->setFlags(flags);
    item->setData(0, kKindRole, static_cast<int>(kind));
    item->setData(0, kIdRole, QString::fromStdString(id.toString()));
    return item;
}

void ProjectTree::rebuild(const document::Project& project) {
    const Selection previous = selection();
    QSet<QString> expanded;
    QSet<QString> known;
    for (QTreeWidgetItemIterator it(this); *it; ++it) {
        known.insert(itemKey(*it));
        if ((*it)->isExpanded()) {
            expanded.insert(itemKey(*it));
        }
    }
    const bool firstBuild = topLevelItemCount() == 0;

    const QSignalBlocker block(this);
    clear();
    auto* root = new QTreeWidgetItem(this, {qs(project.name), tr("project")});
    root->setFlags(Qt::ItemIsSelectable | Qt::ItemIsEnabled | Qt::ItemIsEditable);
    root->setData(0, kKindRole, static_cast<int>(Selection::Kind::Project));
    root->setData(0, kIdRole, QString::fromStdString(project.id.toString()));

    auto group = [&](const QString& name, const QString& key, std::size_t count) {
        auto* g = new QTreeWidgetItem(root, {name, QString::number(count)});
        g->setData(0, kKindRole, static_cast<int>(Selection::Kind::None));
        g->setData(0, kGroupRole, key);
        g->setFlags(Qt::ItemIsEnabled);
        return g;
    };

    auto* models = group(tr("Models"), QStringLiteral("models"), project.models.size());
    for (const auto& m : project.models) {
        QStringList holding;
        QStringList stockOf;
        for (const auto& s : project.setups) {
            if (std::find(s.fixtures.begin(), s.fixtures.end(), m.id) != s.fixtures.end()) {
                holding << qs(s.name);
            }
            if (s.stock.kind == document::StockKind::Model && s.stock.model == m.id) {
                stockOf << qs(s.name);
            }
        }
        QStringList detail;
        if (!stockOf.isEmpty()) {
            detail << tr("stock: %1").arg(stockOf.join(QStringLiteral(", ")));
        }
        if (!holding.isEmpty()) {
            detail << tr("fixture: %1").arg(holding.join(QStringLiteral(", ")));
        }
        addItem(models, qs(m.name), Selection::Kind::Model, m.id,
                detail.join(QStringLiteral("; ")));
    }

    auto* tools = group(tr("Tools"), QStringLiteral("tools"), project.tools.tools.size());
    // By number, then name, as a machine's tool table lists them; the project keeps its order.
    std::vector<const tooling::Tool*> byNumber;
    for (const auto& t : project.tools.tools) {
        byNumber.push_back(&t);
    }
    std::stable_sort(byNumber.begin(), byNumber.end(),
                     [](const tooling::Tool* a, const tooling::Tool* b) {
                         if (a->number != b->number) {
                             return a->number < b->number;
                         }
                         return QString::localeAwareCompare(qs(a->name), qs(b->name)) < 0;
                     });
    for (const tooling::Tool* t : byNumber) {
        addItem(tools, QStringLiteral("T%1  %2").arg(t->number).arg(qs(t->name)),
                Selection::Kind::Tool, t->id, toolDetail(*t));
    }

    auto* setups = group(tr("Setups"), QStringLiteral("setups"), project.setups.size());
    setups->setFlags(Qt::ItemIsEnabled | Qt::ItemIsDropEnabled); // setups go between setups
    for (const auto& s : project.setups) {
        auto* setupItem = addItem(setups, qs(s.name), Selection::Kind::Setup, s.id,
                                  qs(document::workOffsetName(project, s, s.workOffset)));
        setupItem->setData(0, kNameRole, qs(s.name));
        // Its operations in their order, in their folders (#194).
        std::function<void(QTreeWidgetItem*, const std::vector<document::SetupItem>&)> fill =
            [&](QTreeWidgetItem* parent, const std::vector<document::SetupItem>& items) {
                for (const document::SetupItem& item : items) {
                    if (item.isFolder) {
                        const document::OperationFolder* folder = document::findFolder(s, item.id);
                        const QString name = folder ? qs(folder->name) : QString();
                        // A pattern folder says its pattern (#220): "Circular 6 × 60°".
                        const bool pattern = folder && folder->pattern;
                        auto* folderItem =
                            addItem(parent, name, Selection::Kind::Folder, item.id,
                                    pattern ? qs(document::patternSummary(*folder->pattern,
                                                                          project.displayUnit))
                                            : tr("folder"));
                        folderItem->setData(0, kNameRole, name);
                        folderItem->setIcon(0, pattern
                                                   ? patternIcon(folder->pattern->kind,
                                                                 palette().color(QPalette::Text))
                                                   : style()->standardIcon(QStyle::SP_DirIcon));
                        fill(folderItem, item.items);
                        int count = 0;
                        int off = 0;
                        countOperations(folderItem, count, off);
                        if (count > 0 && off == count) {
                            QFont f = folderItem->font(0);
                            f.setStrikeOut(true);
                            folderItem->setFont(0, f);
                        }
                        continue;
                    }
                    const auto op =
                        std::find_if(s.operations.begin(), s.operations.end(),
                                     [&](const document::Operation& o) { return o.id == item.id; });
                    if (op == s.operations.end()) {
                        continue;
                    }
                    QString detail;
                    if (document::isNcInsert(op->type)) {
                        // What it puts into the program, in one line (DL-0122).
                        detail = qs(document::insertSummary(project, *op));
                    } else if (op->toolId) {
                        if (const auto* tool = project.tools.findTool(*op->toolId)) {
                            detail = QStringLiteral("T%1").arg(tool->number);
                        }
                    }
                    auto* opItem =
                        addItem(parent, qs(op->name), Selection::Kind::Operation, op->id, detail);
                    opItem->setData(0, kNameRole, qs(op->name));
                    opItem->setData(0, kInsertRole, document::isNcInsert(op->type));
                    if (!op->enabled) {
                        QFont f = opItem->font(0);
                        f.setStrikeOut(true);
                        opItem->setFont(0, f);
                    }
                }
            };
        fill(setupItem, document::setupTree(s));
    }

    // The inspection plan (DL-0124): always there, where a plan is started.
    addItem(root, tr("Inspection"), Selection::Kind::Inspection, Uuid());

    // Boundary sketches (DL-0105), shown once there is one: New Sketch is in the menus.
    if (!project.sketches.empty()) {
        auto* sketches = group(tr("Sketches"), QStringLiteral("sketches"), project.sketches.size());
        for (const auto& s : project.sketches) {
            QStringList users;
            for (const auto& setup : project.setups) {
                for (const auto& op : setup.operations) {
                    if (op.boundarySketch == s.id) {
                        users << qs(op.name);
                    }
                }
            }
            addItem(sketches, qs(s.name), Selection::Kind::Sketch, s.id,
                    users.join(QStringLiteral(", ")));
        }
    }

    for (QTreeWidgetItemIterator it(this); *it; ++it) {
        // A new folder shows what is in it.
        const bool newFolder =
            kindOf(*it) == Selection::Kind::Folder && !known.contains(itemKey(*it));
        (*it)->setExpanded(firstBuild || newFolder || expanded.contains(itemKey(*it)));
    }
    refreshStates();
    select(previous);
    emitted_ = selection();
}

void ProjectTree::editName(const Selection& item, const QString& name) {
    QTreeWidgetItem* line = findItem(item);
    if (!line) {
        return;
    }
    renaming_ = Selection{item.kind, item.id};
    renameFrom_ = name;
    scrollToItem(line);
    editItem(line, 0);
}

void ProjectTree::setReorderEnabled(bool enabled) {
    setDragDropMode(enabled ? QAbstractItemView::InternalMove : QAbstractItemView::NoDragDrop);
}

void ProjectTree::startDrag(Qt::DropActions actions) {
    dragging_ = true;
    const auto done = qScopeGuard([this] { dragging_ = false; });
    QTreeWidget::startDrag(actions);
}

std::optional<ProjectTree::DropTarget> ProjectTree::dropTarget(const QPoint& pos,
                                                               DropIndicatorPosition where) const {
    QTreeWidgetItem* target = itemAt(pos);
    const Selection dragged = selection();
    if (!target || dragged.kind == Selection::Kind::None ||
        !target->data(0, kGroupRole).toString().isEmpty()) {
        return std::nullopt;
    }
    DropTarget t;
    t.kind = dragged.kind;
    t.items = dragged.all();
    if (dragged.kind == Selection::Kind::Operation || dragged.kind == Selection::Kind::Folder) {
        // Above or below an operation or a folder (in its folder or setup), or onto a folder or
        // a setup (its end); never among the setups (#194).
        QTreeWidgetItem* container = nullptr;
        int row = 0;
        const Selection::Kind on = kindOf(target);
        if ((on == Selection::Kind::Operation || on == Selection::Kind::Folder) &&
            (where == AboveItem || where == BelowItem)) {
            container = target->parent();
            row = container->indexOfChild(target) + (where == BelowItem ? 1 : 0);
        } else if ((on == Selection::Kind::Setup || on == Selection::Kind::Folder) &&
                   where == OnItem) {
            container = target;
            row = target->childCount();
        } else {
            return std::nullopt;
        }
        QTreeWidgetItem* setupItem = setupOf(container);
        const auto setup = setupItem ? idOf(setupItem) : std::nullopt;
        if (!setup) {
            return std::nullopt;
        }
        // A folder never goes into itself or a folder in it.
        if (dragged.kind == Selection::Kind::Folder) {
            if (QTreeWidgetItem* folder = findItem(dragged); folder && isUnder(container, folder)) {
                return std::nullopt;
            }
        }
        t.setup = *setup;
        if (kindOf(container) == Selection::Kind::Folder) {
            t.folder = idOf(container);
        }
        // In front of the first item from there on that does not move itself.
        for (int i = row; i < container->childCount(); ++i) {
            if (!container->child(i)->isSelected()) {
                t.before = idOf(container->child(i));
                break;
            }
        }
        return t;
    }
    if (dragged.kind == Selection::Kind::Setup) {
        // Above or below another setup; never into one.
        if (kindOf(target) != Selection::Kind::Setup ||
            (where != AboveItem && where != BelowItem)) {
            return std::nullopt;
        }
        t.index = target->parent()->indexOfChild(target) + (where == BelowItem ? 1 : 0);
        return t;
    }
    return std::nullopt;
}

void ProjectTree::dragMoveEvent(QDragMoveEvent* event) {
    // The view works out the place under the pointer; the indicator shows only where
    // dropTarget() says what is dragged can go.
    setDropIndicatorShown(true);
    QTreeWidget::dragMoveEvent(event);
    if (event->isAccepted() &&
        dropTarget(event->position().toPoint(), dropIndicatorPosition()).has_value()) {
        return;
    }
    event->ignore();
    setDropIndicatorShown(false);
    viewport()->update();
}

void ProjectTree::dropEvent(QDropEvent* event) {
    // The document moves what was dropped (one undo step) and the tree is rebuilt from it, so the
    // view does not move any items itself.
    const std::optional<DropTarget> target =
        dropTarget(event->position().toPoint(), dropIndicatorPosition());
    event->setDropAction(Qt::IgnoreAction);
    event->accept();
    stopAutoScroll();
    setState(NoState);
    setDropIndicatorShown(true);
    viewport()->update();
    if (target) {
        requestDrop(*target);
    }
}

void ProjectTree::requestDrop(const DropTarget& target) {
    // Emitted after the drop has finished: the document change rebuilds this tree.
    QMetaObject::invokeMethod(
        this,
        [this, t = target] {
            if (t.kind == Selection::Kind::Operation) {
                emit operationsMoveRequested(t.items, t.setup, t.before, t.folder);
            } else if (t.kind == Selection::Kind::Folder && !t.items.empty()) {
                emit folderMoveRequested(t.items.front(), t.setup, t.before, t.folder);
            } else if (!t.items.empty()) {
                emit setupMoveRequested(t.items.front(), t.index);
            }
        },
        Qt::QueuedConnection);
}

QRect ProjectTree::eyeRect(const QTreeWidgetItem* item) const {
    QStyleOptionViewItem option;
    initViewItemOption(&option);
    const int margin = style()->pixelMetric(QStyle::PM_FocusFrameHMargin, &option, this) + 1;
    QRect rect = visualItemRect(item);
    rect.setWidth(option.decorationSize.width() + 2 * margin);
    return rect;
}

std::optional<Uuid> ProjectTree::eyeAt(const QPoint& pos) const {
    const QTreeWidgetItem* item = itemAt(pos);
    if (!item || kindOf(item) != Selection::Kind::Model || !eyeRect(item).contains(pos)) {
        return std::nullopt;
    }
    return idOf(item);
}

bool ProjectTree::isEyeClick(bool press, Qt::MouseButton button, const QPointF& globalPos) const {
    if (button != Qt::LeftButton) {
        return false;
    }
    return press ? eyeAt(viewport()->mapFromGlobal(globalPos).toPoint()).has_value() : eyePressed_;
}

bool ProjectTree::pressEye(QMouseEvent* event) {
    const std::optional<Uuid> model =
        event->button() == Qt::LeftButton ? eyeAt(event->position().toPoint()) : std::nullopt;
    if (!model) {
        return false;
    }
    eyePressed_ = true;
    event->accept();
    emit modelEyeClicked(*model);
    return true;
}

void ProjectTree::mousePressEvent(QMouseEvent* event) {
    if (!pressEye(event)) {
        QTreeWidget::mousePressEvent(event);
    }
}

void ProjectTree::mouseMoveEvent(QMouseEvent* event) {
    if (!eyePressed_) {
        QTreeWidget::mouseMoveEvent(event);
    }
}

void ProjectTree::mouseReleaseEvent(QMouseEvent* event) {
    if (eyePressed_ && event->button() == Qt::LeftButton) {
        eyePressed_ = false;
        event->accept();
        return;
    }
    QTreeWidget::mouseReleaseEvent(event);
}

void ProjectTree::mouseDoubleClickEvent(QMouseEvent* event) {
    if (pressEye(event)) {
        return; // two quick clicks: hidden and shown again
    }
    const QPoint pos = event->position().toPoint();
    QTreeWidgetItem* item = event->button() == Qt::LeftButton ? itemAt(pos) : nullptr;
    // The arrow sits in the indentation, left of the line itself; there the double-click still
    // expands and collapses as the tree does.
    if (item && item->data(0, kGroupRole).toString().isEmpty() &&
        static_cast<Selection::Kind>(item->data(0, kKindRole).toInt()) == Selection::Kind::Setup &&
        pos.x() >= visualItemRect(item).left()) {
        if (const auto id = Uuid::parse(item->data(0, kIdRole).toString().toStdString())) {
            event->accept();
            emit setupDoubleClicked(*id);
            return;
        }
    }
    if (item && item->data(0, kGroupRole).toString().isEmpty() &&
        static_cast<Selection::Kind>(item->data(0, kKindRole).toInt()) == Selection::Kind::Sketch) {
        if (const auto id = Uuid::parse(item->data(0, kIdRole).toString().toStdString())) {
            event->accept();
            emit sketchDoubleClicked(*id);
            return;
        }
    }
    if (item && item->data(0, kGroupRole).toString().isEmpty() &&
        static_cast<Selection::Kind>(item->data(0, kKindRole).toInt()) ==
            Selection::Kind::Operation) {
        if (const auto id = Uuid::parse(item->data(0, kIdRole).toString().toStdString())) {
            event->accept();
            emit operationDoubleClicked(*id);
            return;
        }
    }
    QTreeWidget::mouseDoubleClickEvent(event);
}

Selection ProjectTree::selection() const {
    std::vector<QTreeWidgetItem*> selected;
    for (QTreeWidgetItemIterator it(const_cast<ProjectTree*>(this),
                                    QTreeWidgetItemIterator::Selected);
         *it; ++it) {
        if ((*it)->data(0, kGroupRole).toString().isEmpty() &&
            kindOf(*it) != Selection::Kind::None) {
            selected.push_back(*it);
        }
    }
    if (selected.empty()) {
        return {};
    }
    QTreeWidgetItem* current = currentItem();
    QTreeWidgetItem* main = current && std::ranges::find(selected, current) != selected.end()
                                ? current
                                : selected.front();
    Selection s;
    s.kind = kindOf(main);
    const auto id = idOf(main);
    if (!id) {
        return {};
    }
    s.id = *id;
    std::vector<Uuid> ids;
    for (QTreeWidgetItem* item : selected) {
        if (kindOf(item) == s.kind) {
            if (const auto other = idOf(item)) {
                ids.push_back(*other);
            }
        }
    }
    if (ids.size() > 1) {
        s.ids = std::move(ids);
    }
    return s;
}

void ProjectTree::trimSelection() {
    QTreeWidgetItem* current = currentItem();
    const QList<QTreeWidgetItem*> selected = selectedItems();
    if (selected.size() < 2) {
        return;
    }
    QTreeWidgetItem* main = current && current->isSelected() ? current : selected.front();
    const bool operations = kindOf(main) == Selection::Kind::Operation;
    trimming_ = true;
    for (QTreeWidgetItem* item : selected) {
        if (item != main && (!operations || kindOf(item) != Selection::Kind::Operation)) {
            item->setSelected(false);
        }
    }
    trimming_ = false;
}

QTreeWidgetItem* ProjectTree::findItem(const Selection& wanted) const {
    if (wanted.kind == Selection::Kind::None) {
        return nullptr;
    }
    const QString id = QString::fromStdString(wanted.id.toString());
    for (QTreeWidgetItemIterator it(const_cast<ProjectTree*>(this)); *it; ++it) {
        if ((*it)->data(0, kIdRole).toString() == id &&
            static_cast<Selection::Kind>((*it)->data(0, kKindRole).toInt()) == wanted.kind) {
            return *it;
        }
    }
    return nullptr;
}

void ProjectTree::select(const Selection& wanted) {
    QTreeWidgetItem* item = findItem(wanted);
    if (wanted.ids.size() < 2) {
        if (item) {
            setCurrentItem(item);
        }
        return;
    }
    std::vector<QTreeWidgetItem*> items;
    for (const Uuid& id : wanted.ids) {
        if (QTreeWidgetItem* other = findItem({wanted.kind, id, {}})) {
            items.push_back(other);
        }
    }
    if (!item && !items.empty()) {
        item = items.front();
    }
    if (!item) {
        return;
    }
    {
        const QSignalBlocker block(this);
        clearSelection();
        setCurrentItem(item, 0, QItemSelectionModel::NoUpdate);
        for (QTreeWidgetItem* other : items) {
            other->setSelected(true);
        }
        item->setSelected(true);
    }
    const Selection now = selection();
    if (now != emitted_ && !signalsBlocked()) {
        emitted_ = now;
        emit currentSelectionChanged(now);
    }
}

} // namespace ocam::gui
