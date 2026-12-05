// SPDX-FileCopyrightText: OxCAM contributors
// SPDX-License-Identifier: GPL-3.0-or-later
//
// The sketch mode (DL-0105): a boundary sketch drawn and constrained on its plane, in the 3D
// view's place. Points, lines, rectangles, circles and arcs snap to the sketch's points and to the
// reference outlines (the model's flat faces seen on the plane); lines drawn nearly level or
// upright get a horizontal or vertical relation. Relations and dimensions apply to the selection.
// Every change is solved at once (libs/sketch, ADR-0011); entities that can still move are drawn
// blue, held ones in the text colour, conflicting constraints red, and the closed profiles (the
// machining boundary) are shaded. Its own undo steps; finishing hands the sketch back to the
// window, which stores it as one undo step of the project.

#pragma once

#include <ocam/document/Sketch.hpp>
#include <ocam/foundation/Units.hpp>
#include <ocam/geom2d/Polyline.hpp>

#include <QWidget>
#include <array>
#include <optional>
#include <set>
#include <vector>

class QLabel;
class QToolBar;
class QAction;

namespace ocam::gui {

namespace test {
class SketchEditorProbe;
}

class SketchCanvas;

class SketchEditor : public QWidget {
    Q_OBJECT
    friend class test::SketchEditorProbe;
    friend class SketchCanvas;

public:
    /// `reference`: outlines to draw and snap to, in the sketch's coordinates.
    SketchEditor(document::Sketch sketch, LengthUnit unit, std::vector<geom2d::Polyline> reference,
                 QWidget* parent = nullptr);

    const document::Sketch& sketch() const noexcept { return sketch_; }
    const document::SketchStatus& status() const noexcept { return status_; }
    /// Whether the sketch differs from the one the editor was opened with.
    bool changed() const noexcept { return !(sketch_ == history_.front()); }

    bool canUndo() const noexcept { return at_ > 0; }
    bool canRedo() const noexcept { return at_ + 1 < history_.size(); }
    void undo();
    void redo();

signals:
    /// Finish (apply) or Cancel was chosen.
    void finished(bool apply);
    void historyChanged();

protected:
    void keyPressEvent(QKeyEvent* event) override;

private:
    enum class Tool { Select, Point, Line, Rectangle, Circle, Arc };

    // The model.
    void commit(document::Sketch next);
    void setTool(Tool tool);
    void cancelDrawing();
    void deleteSelection();
    void toggleConstruction();
    /// Adds a relation of `kind` to the selection (in the order it was selected), or says in the
    /// status line what to select.
    void addRelation(sketch::ConstraintKind kind);
    /// A dimension of the selection: the one that fits it (Length of a line, Diameter of a
    /// circle, Radius of an arc, Distance of two points or a point and a line, Angle of two
    /// lines), or `kind` when given. `value` (mm or radians) skips asking for it.
    void addDimension(std::optional<sketch::ConstraintKind> kind = std::nullopt,
                      std::optional<double> value = std::nullopt);
    /// Asks for a new value of a dimension.
    void editDimension(int constraintId);
    /// The value a dimension of `kind` on `refs` measures now.
    double measure(sketch::ConstraintKind kind, const std::array<int, 3>& refs) const;
    /// A dimension as its label shows it, in the display unit.
    QString dimensionText(const document::SketchConstraint& c) const;
    void showStatus();
    void say(const QString& text);

    // Pointer input, in sketch coordinates (the canvas converts; the probe calls them too).
    void press(const Vec2& at, bool shift, bool right = false);
    void move(const Vec2& at);
    void release(const Vec2& at);
    void doubleClick(const Vec2& at);

    // Picking, in sketch coordinates within `pickRadius()` of `at`.
    double pickRadius() const;
    std::optional<int> pointNear(const Vec2& at, int except = 0) const;
    std::optional<int> shapeNear(const Vec2& at) const;
    std::optional<Vec2> referenceVertexNear(const Vec2& at) const;
    /// Where a click lands: an existing point (its id) or a position (snapped to a reference
    /// vertex).
    struct Snap {
        std::optional<int> point;
        Vec2 at = Vec2::Zero();
    };
    Snap snap(const Vec2& at) const;
    /// The point a click makes: the snapped one, or a new point there.
    static int pointFor(document::Sketch& s, const Snap& snap);

    document::Sketch sketch_;
    document::SketchStatus status_;
    LengthUnit unit_;
    std::vector<geom2d::Polyline> reference_;
    std::vector<document::Sketch> history_;
    std::size_t at_ = 0;

    Tool tool_ = Tool::Select;
    std::vector<int> selected_; ///< Entity ids, in the order picked.
    std::set<int> selectedConstraints_;
    std::vector<Snap> clicks_;     ///< Of the shape being drawn.
    std::optional<int> chainFrom_; ///< Line tool: the point the next line starts at.
    std::optional<int> chainStart_;
    Vec2 cursor_ = Vec2::Zero();
    std::optional<int> dragging_; ///< A point being dragged.
    bool dragMoved_ = false;
    QString message_;

    SketchCanvas* canvas_ = nullptr;
    QLabel* statusLine_ = nullptr;
    QToolBar* bar_ = nullptr;
    std::vector<std::pair<Tool, QAction*>> toolActions_;
};

} // namespace ocam::gui
