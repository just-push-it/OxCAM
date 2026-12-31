// SPDX-FileCopyrightText: OxCAM contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <ocam/document/Project.hpp>

#include <QIcon>
#include <QTimer>
#include <QTreeWidget>
#include <functional>
#include <optional>
#include <vector>

namespace ocam::gui {

/// A run time as the project tree shows it: m:ss, or h:mm:ss from an hour.
QString formatRunTime(double seconds);

namespace test {
class ProjectTreeProbe;
}

/// What is selected in the project tree: the current item, and with several operations selected
/// (#140) all of them.
struct Selection {
    /// A Folder is one of a setup's folders of operations (#194). Inspection: the project's
    /// inspection plan (DL-0124), with a nil id.
    enum class Kind { None, Project, Model, Tool, Setup, Operation, Sketch, Folder, Inspection };

    Selection() = default;
    Selection(Kind k, const Uuid& current, std::vector<Uuid> all = {})
        : kind(k), id(current), ids(std::move(all)) {}

    Kind kind = Kind::None;
    Uuid id; ///< The current item.
    /// Every item selected, of `kind`, in the tree's order (`id` among them); empty: `id` alone.
    std::vector<Uuid> ids;

    /// The items selected: `ids`, or `id` alone.
    std::vector<Uuid> all() const {
        if (!ids.empty()) {
            return ids;
        }
        return kind == Kind::None ? std::vector<Uuid>{} : std::vector<Uuid>{id};
    }
    /// More than one item is selected.
    bool several() const noexcept { return ids.size() > 1; }

    bool operator==(const Selection&) const = default;
};

/// Project outline: models, tools, setups with their operations in folders (#194), the
/// inspection plan, and sketches.
/// Rebuilt from the Project value after every change; selection and expansion survive rebuilds.
class ProjectTree : public QTreeWidget {
    Q_OBJECT
    friend class test::ProjectTreeProbe;

public:
    explicit ProjectTree(QWidget* parent = nullptr);

    /// An item is being dragged in the tree (its drop will move it).
    bool dragging() const noexcept { return dragging_; }

    /// The toolpath state of an operation, shown as an icon in front of its name.
    /// WaitingForStock: to be generated again on the in-process stock before it, once the
    /// operations before it have their toolpaths (#200).
    enum class OperationState { None, Generating, Ready, Warning, Error, WaitingForStock };
    void setOperationState(std::function<OperationState(const Uuid&)> state);
    /// The in-process stock state of an operation (#251), drawn into its toolpath state's icon
    /// when the toolpath is ready: a filled check once its stock is computed, an outlined one
    /// while it is not (Waiting, NotComputed, Failed: not simulated, its entry has an error),
    /// with a turning arc while it is being computed.
    /// Unknown (a disabled operation, no stock): the icon as the toolpath state alone gives it.
    /// A setup's line shows how many of its operations' stocks are ready while any is computed
    /// or waits ("· stock 1/3").
    enum class StockState { Unknown, NotComputed, Waiting, Computing, Ready, Failed };
    void setStockState(std::function<StockState(const Uuid&)> state);
    /// What an operation's line shows of its toolpath: the estimated run time after its name
    /// ("3D Rough (1:12)"), and a rich tooltip on hover.
    struct OperationInfo {
        std::optional<double> seconds; ///< Unset while it has no toolpath.
        QString tooltip;               ///< Rich text.
    };
    void setOperationInfo(std::function<OperationInfo(const Uuid&)> info);
    /// What a setup's total adds to its operations' times: the tool changes of its program
    /// (document::toolChangeEstimate, over the operations that have a toolpath) (#172).
    struct SetupInfo {
        int toolChanges = 0;
        double toolChangeTime = 0.0; ///< [s] each
    };
    void setSetupInfo(std::function<SetupInfo(const Uuid&)> info);

    /// Whether a model is hidden in the 3D view: the eye in front of its name shows it (#570).
    void setModelHidden(std::function<bool(const Uuid&)> hidden);
    /// Whether a mouse press (at a global position) or release, not yet handled by the tree, is
    /// one on a model's eye.
    bool isEyeClick(bool press, Qt::MouseButton button, const QPointF& globalPos) const;

    void rebuild(const document::Project& project);
    /// Updates the operations' icons, times and tooltips only (after a toolpath finished
    /// generating).
    void refreshStates();
    Selection selection() const;
    /// Selects the item, or with `ids` all of those (of its kind), `id` current.
    void select(const Selection& selection);
    /// Operations and setups can be dragged to a new place (off while simulating).
    void setReorderEnabled(bool enabled);
    /// Edits an item's name in its line (F2, Rename; #322): the editor holds `name` alone (the
    /// line may show more, as an operation's time), all of it selected. Enter or leaving the
    /// editor asks for the rename (renameRequested) when the name changed; Esc does not.
    void editName(const Selection& item, const QString& name);

signals:
    void currentSelectionChanged(const ocam::gui::Selection& selection);
    /// Right-click on an item (which becomes current) or on a group ("models", "tools",
    /// "setups", with an empty selection), at a global position.
    void contextMenuRequested(const ocam::gui::Selection& selection, const QString& group,
                              const QPoint& globalPos);
    /// Operations (in program order) were dropped in a setup: in front of the operation or
    /// folder `before`, or when unset at the end of `folder` (unset: of the setup's top level).
    /// The tree itself does not change.
    void operationsMoveRequested(const std::vector<ocam::Uuid>& operations, const ocam::Uuid& setup,
                                 const std::optional<ocam::Uuid>& before,
                                 const std::optional<ocam::Uuid>& folder);
    /// A folder was dropped in a setup, as operationsMoveRequested places operations (#194).
    void folderMoveRequested(const ocam::Uuid& folder, const ocam::Uuid& setup,
                             const std::optional<ocam::Uuid>& before,
                             const std::optional<ocam::Uuid>& parent);
    /// An item's name was edited in its line (editName): `name` is trimmed, not empty and not
    /// the name it had. The tree itself does not change.
    void renameRequested(const ocam::gui::Selection& item, const QString& name);
    /// A setup was dropped in front of position `index` of the setups (counted before the move;
    /// the count appends).
    void setupMoveRequested(const ocam::Uuid& setup, int index);
    /// A setup's line was double-clicked (not its arrow, which still expands and collapses it).
    /// The setup is current already: the first click selected it.
    void setupDoubleClicked(const ocam::Uuid& setup);
    /// A sketch's line was double-clicked (it is current already).
    void sketchDoubleClicked(const ocam::Uuid& sketch);
    /// An operation's line was double-clicked (it is current already): the view is to turn to
    /// it (#448).
    void operationDoubleClicked(const ocam::Uuid& operation);
    /// The eye on a model's line was clicked (#570). The selection stays as it was.
    void modelEyeClicked(const ocam::Uuid& model);

protected:
    void dragMoveEvent(QDragMoveEvent* event) override;
    void dropEvent(QDropEvent* event) override;
    /// On a setup's line: setupDoubleClicked() instead of expanding or collapsing it; on a
    /// sketch's or an operation's, sketchDoubleClicked() or operationDoubleClicked().
    void mouseDoubleClickEvent(QMouseEvent* event) override;
    void startDrag(Qt::DropActions actions) override;
    /// A press on a model's eye is modelEyeClicked() and nothing else: no selection, no drag.
    void mousePressEvent(QMouseEvent* event) override;
    void mouseMoveEvent(QMouseEvent* event) override;
    void mouseReleaseEvent(QMouseEvent* event) override;

private:
    /// Where a drop at `pos` puts what is dragged, or nothing where it cannot go.
    struct DropTarget {
        Selection::Kind kind = Selection::Kind::None; ///< What is dragged.
        std::vector<Uuid> items;                      ///< Dragged, in the tree's order.
        Uuid setup;                 ///< Operations, a folder: the setup they go to.
        std::optional<Uuid> before; ///< Operations, a folder: in front of this item.
        std::optional<Uuid> folder; ///< Without `before`: at the end of this folder (or setup).
        int index = 0;              ///< A setup: its new place.
    };
    std::optional<DropTarget> dropTarget(const QPoint& pos, DropIndicatorPosition where) const;
    /// Asks for the move of a drop, once the drop has finished.
    void requestDrop(const DropTarget& target);
    /// The total time of the operations under an item (in folders too); false when none has one.
    static bool totalSeconds(const QTreeWidgetItem* item, double& total);
    /// Keeps the selection to items of one kind, the current item's, and to several only of
    /// operations.
    void trimSelection();
    /// The line of a selection, or nullptr.
    QTreeWidgetItem* findItem(const Selection& selection) const;
    /// The model whose eye is at a viewport position.
    std::optional<Uuid> eyeAt(const QPoint& pos) const;
    /// Where the eye of a model's line is (viewport pixels).
    QRect eyeRect(const QTreeWidgetItem* item) const;
    /// Takes a left press on a model's eye; false for any other.
    bool pressEye(QMouseEvent* event);
    QIcon stateIcon(OperationState state, StockState stock) const;
    /// An operation's line: true for a G-code insert (#247). The other roles are in
    /// ProjectTree.cpp, below this one.
    static constexpr int kInsertRole = Qt::UserRole + 5;
    /// An operation's line keeps the stock state its icon shows (StockState as an int). It once
    /// shared kInsertRole's value: every operation with a computed stock then read as an insert.
    static constexpr int kStockRole = Qt::UserRole + 6;
    /// The icons; with `withInfo` the times and tooltips too (not on every turn of the
    /// "generating" icons).
    void updateStates(bool withInfo);

    std::function<OperationState(const Uuid&)> state_;
    std::function<StockState(const Uuid&)> stock_;
    std::function<OperationInfo(const Uuid&)> info_;
    std::function<SetupInfo(const Uuid&)> setupInfo_;
    std::function<bool(const Uuid&)> modelHidden_;
    bool eyePressed_ = false; ///< The left button went down on an eye and is not up yet.
    QTimer* spin_ = nullptr;  ///< Turns the "generating" and "stock computing" icons.
    int spinStep_ = 0;

    QTreeWidgetItem* addItem(QTreeWidgetItem* parent, const QString& text, Selection::Kind kind,
                             const Uuid& id, const QString& detail = {});
    bool dragging_ = false;
    bool trimming_ = false;
    Selection renaming_; ///< The item whose name editName() edits.
    QString renameFrom_; ///< Its name when the edit began.
    Selection emitted_;  ///< The selection last announced.
};

} // namespace ocam::gui
