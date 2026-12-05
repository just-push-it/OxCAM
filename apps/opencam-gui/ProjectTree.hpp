// SPDX-FileCopyrightText: OxCAM contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <ocam/document/Project.hpp>

#include <QIcon>
#include <QTimer>
#include <QTreeWidget>
#include <functional>
#include <optional>

namespace ocam::gui {

/// A run time as the project tree shows it: m:ss, or h:mm:ss from an hour.
QString formatRunTime(double seconds);

namespace test {
class ProjectTreeProbe;
}

struct Selection {
    enum class Kind { None, Project, Model, Tool, Setup, Operation, Sketch };
    Kind kind = Kind::None;
    Uuid id;

    bool operator==(const Selection&) const = default;
};

/// Project outline: models, tools, setups and their operations, and sketches. Rebuilt from the
/// Project value after every change; selection and expansion survive rebuilds.
class ProjectTree : public QTreeWidget {
    Q_OBJECT
    friend class test::ProjectTreeProbe;

public:
    explicit ProjectTree(QWidget* parent = nullptr);

    /// An item is being dragged in the tree (its drop will move it).
    bool dragging() const noexcept { return dragging_; }

    /// The toolpath state of an operation, shown as an icon in front of its name.
    enum class OperationState { None, Generating, Ready, Warning, Error };
    void setOperationState(std::function<OperationState(const Uuid&)> state);
    /// What an operation's line shows of its toolpath: the estimated run time after its name
    /// ("3D Rough (1:12)"), and a rich tooltip on hover.
    struct OperationInfo {
        std::optional<double> seconds; ///< Unset while it has no toolpath.
        QString tooltip;               ///< Rich text.
    };
    void setOperationInfo(std::function<OperationInfo(const Uuid&)> info);

    void rebuild(const document::Project& project);
    /// Updates the operations' icons, times and tooltips only (after a toolpath finished
    /// generating).
    void refreshStates();
    Selection selection() const;
    void select(const Selection& selection);
    /// Operations can be dragged to a new place (off while simulating).
    void setReorderEnabled(bool enabled);

signals:
    void currentSelectionChanged(const ocam::gui::Selection& selection);
    /// Right-click on an item (which becomes current) or on a group ("models", "tools",
    /// "setups", with an empty selection), at a global position.
    void contextMenuRequested(const ocam::gui::Selection& selection, const QString& group,
                              const QPoint& globalPos);
    /// An operation was dropped in front of position `index` of a setup's operations (counted
    /// before the move; the setup's count appends). The tree itself does not change.
    void operationMoveRequested(const ocam::Uuid& operation, const ocam::Uuid& setup, int index);
    /// A setup's line was double-clicked (not its arrow, which still expands and collapses it).
    /// The setup is current already: the first click selected it.
    void setupDoubleClicked(const ocam::Uuid& setup);
    /// A sketch's line was double-clicked (it is current already).
    void sketchDoubleClicked(const ocam::Uuid& sketch);

protected:
    void dropEvent(QDropEvent* event) override;
    /// On a setup's line: setupDoubleClicked() instead of expanding or collapsing it.
    void mouseDoubleClickEvent(QMouseEvent* event) override;
    void startDrag(Qt::DropActions actions) override;

private:
    /// The line of a selection, or nullptr.
    QTreeWidgetItem* findItem(const Selection& selection) const;
    QIcon stateIcon(OperationState state) const;
    /// The icons; with `withInfo` the times and tooltips too (not on every turn of the
    /// "generating" icons).
    void updateStates(bool withInfo);

    std::function<OperationState(const Uuid&)> state_;
    std::function<OperationInfo(const Uuid&)> info_;
    QTimer* spin_ = nullptr; ///< Turns the "generating" icons.
    int spinStep_ = 0;

    QTreeWidgetItem* addItem(QTreeWidgetItem* parent, const QString& text, Selection::Kind kind,
                             const Uuid& id, const QString& detail = {});
    bool dragging_ = false;
};

} // namespace ocam::gui
