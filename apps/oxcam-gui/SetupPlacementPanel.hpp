// SPDX-FileCopyrightText: OxCAM contributors
// SPDX-License-Identifier: GPL-3.0-or-later
//
// Places a setup's work on its machine (DL-0037, DL-0102), in the main window: the panel takes
// the place of the properties and the main view shows the machine at machine zero with the work
// (the part, stock, fixtures and workholding) where the placement puts it. A click on the machine
// mounts the work there: on a face, its centre; on a circle or arc, its centre; on a vertex or an
// edge, that point. The work is seated on what was clicked: its up (its workholding's, else the
// WCS Z) out of the face, the circle's plane or the face the point lies on, and the axis carrying
// that part carries it. Picking the mounting point hides the machine: a click on the work picks a
// point of it, or a click on one of the points drawn on the chosen box picks that point. Offsets
// and rotations are typed on top, the rotation relative to the seat.

#pragma once

#include "Units.hpp"

#include <ocam/cad/SubShape.hpp>
#include <ocam/document/Document.hpp>
#include <ocam/foundation/Units.hpp>
#include <ocam/machine/Model.hpp>

#include <QWidget>
#include <array>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <vector>

class QCheckBox;
class QComboBox;
class QDoubleSpinBox;
class QFormLayout;
class QLabel;
class QPushButton;
class QToolButton;
class QWidget;

namespace ocam::gui {

class LengthSpinBox;
class OcctView;

namespace test {
class SetupPlacementPanelProbe;
}

class SetupPlacementPanel : public QWidget {
    Q_OBJECT
    friend class test::SetupPlacementPanelProbe;

public:
    /// Shows the machine and the work in `view` (the main window's) until the panel goes.
    SetupPlacementPanel(const document::Document& doc, const Uuid& setupId, LengthUnit unit,
                        OcctView* view, QWidget* parent = nullptr);
    ~SetupPlacementPanel() override;

    const Uuid& setupId() const noexcept { return setup_.id; }
    /// The placement as edited; unset = none of its own (the default placement).
    const std::optional<document::SetupPlacement>& placement() const noexcept { return placement_; }
    /// The formulas of its offsets and rotations as edited (placement_offset_x … and
    /// placement_rotation_x …, DL-0126, #345), and the project variables they asked for (name,
    /// value), to make with them.
    const std::map<std::string, std::string>& formulas() const noexcept { return formulas_; }
    const FieldFormula::NewVariables& newVariables() const noexcept { return newVariables_; }

    /// Whether the placement differs from the one the panel was opened with.
    bool changed() const {
        return placement_ != opened_.placement || formulas_ != opened_.formulas;
    }
    /// Takes what is typed in the focused field, as leaving it does.
    void commitTyping();

    /// The panel's own undo history (until Done or Cancel): each change to the placement (a
    /// click, a field, a drag) is a step.
    bool canUndo() const noexcept { return !undo_.empty(); }
    bool canRedo() const noexcept { return !redo_.empty(); }
    void undo();
    void redo();

signals:
    /// Done (`apply`: keep the placement) or Cancel.
    void finished(bool apply);
    /// canUndo or canRedo changed.
    void historyChanged();

private:
    /// Poses the setup's workholding and puts its bodies after the others.
    void addWorkholding();
    void refresh();
    void updateScene();
    /// A value typed in an offset (or rotation) field of the axis.
    void fieldEdited(bool rotation, std::size_t axis);
    void mountPointChosen();
    void clicked(int index, double x, double y, double z);
    /// Picking the mounting point on the work (the machine hidden), or mounting on the machine.
    void setPickingWork(bool on);
    /// The chosen box's 27 points (min, centre, max per WCS axis; index x + 3 y + 9 z), WCS;
    /// empty when the mounting point is not a box point or the box cannot be found.
    std::vector<Vec3> boxPoints() const;
    /// The handle dragged by `move` (machine model frame) since the drag started.
    void handleDragged(const Transform3& move, bool finished);
    /// Sets the box point (per WCS axis 0 min, 1 centre, 2 max).
    void chooseBoxPoint(const std::array<int, 3>& at);
    /// A click on the machine part `index` (exact geometry `exact` when it has it).
    void clickedMachine(std::size_t index, const Vec3& point,
                        const std::optional<cad::SubShapeGeometry>& exact,
                        const std::optional<std::pair<cad::SubShapeType, int>>& sub);
    /// The outward normal (model frame at machine zero) of the plane a vertex or edge lies on:
    /// of its flat faces, the one nearest `towards`; nullopt without one.
    std::optional<Vec3> planeAround(std::size_t index, cad::SubShapeType type, int subIndex,
                                    const Vec3& towards) const;
    /// Fits the view to the work (`work`) or to everything shown.
    void frame(bool work);
    document::SetupPlacement current() const;
    /// Works the placement's formulas out on the project with the setup as edited, into the
    /// placement (a value whose formula cannot be worked out stays), and their problems.
    void evaluateFormulas();
    /// Lets the offset and rotation fields take formulas, with their problems as they are now.
    void enableFormulaFields();
    /// A formula typed in field `key` (nullopt: removed), with the variables it asked for.
    void formulaEntered(const std::string& key, const std::optional<std::string>& formula,
                        const FieldFormula::NewVariables& variables);
    document::Setup placedSetup() const;
    /// The work's up on the machine (model frame) as `p` turns it.
    Vec3 upOnMachine(const document::SetupPlacement& p) const;

    const document::Document* doc_ = nullptr;
    document::Setup setup_;
    machine::Machine machine_;
    machine::MachineModel model_;
    LengthUnit unit_;
    std::optional<document::SetupPlacement> placement_;
    /// The work's up in the project frame: its workholding's, else the WCS Z.
    Vec3 workUp_ = Vec3::UnitZ();
    /// The machine's parts at machine zero, then the work's meshes in the WCS.
    std::shared_ptr<std::vector<machine::ModelPart>> parts_;
    /// Per part, its exact geometry (null for meshes): machine STEP parts in their own
    /// coordinates, the work's bodies in the WCS.
    std::vector<cad::Model> solids_;
    struct ExactPick {
        int index = -1;
        cad::SubShapeType type = cad::SubShapeType::Face;
        int subIndex = 0;
    };
    std::optional<ExactPick> exactPick_; ///< The sub-shape under the last click on a B-rep.
    std::size_t workholdingParts_ = 0;   ///< Index of the workholding's first body among parts_.
    std::size_t machineParts_ = 0;
    std::size_t stockPart_ = 0; ///< Index of the stock among parts_ (== size when none).
    bool fitted_ = false;
    bool loading_ = false;
    bool pickingWork_ = false;
    std::map<std::string, std::string> formulas_;    ///< formulas()
    FieldFormula::NewVariables newVariables_;        ///< newVariables()
    std::map<std::string, QString> formulaProblems_; ///< By field key, as last worked out.
    /// What an undo step takes back: the placement, its formulas and the variables they asked for.
    struct Edited {
        std::optional<document::SetupPlacement> placement;
        std::map<std::string, std::string> formulas;
        FieldFormula::NewVariables newVariables;
        bool operator==(const Edited&) const = default;
    };
    Edited edited() const { return {placement_, formulas_, newVariables_}; }
    void restore(Edited e);
    /// Undo history: the states before (undo_) and after (redo_) the one shown; `shown_` is the
    /// state last shown, to tell a change.
    std::vector<Edited> undo_;
    std::vector<Edited> redo_;
    Edited shown_;
    Edited opened_; ///< As first shown.
    bool restoring_ = false;
    /// The placement when the handle's drag started.
    std::optional<document::SetupPlacement> dragStart_;
    bool framedOnce_ = false; ///< The view was framed (first on everything).
    /// Index of the first box point marker in the shown parts (after parts_); its 27 points.
    std::size_t markerParts_ = 0;
    std::vector<Vec3> markers_;

    OcctView* view_ = nullptr;
    QLabel* note_ = nullptr;
    QLabel* mountedOn_ = nullptr;
    QLabel* status_ = nullptr;
    QLabel* problem_ = nullptr;
    QCheckBox* showStock_ = nullptr;
    QCheckBox* showHandle_ = nullptr;
    QFormLayout* form_ = nullptr;
    QComboBox* mountPoint_ = nullptr;
    QWidget* pointRow_ = nullptr;
    QPushButton* pick_ = nullptr;
    QLabel* workPoint_ = nullptr;
    QWidget* boxRow_ = nullptr;
    QComboBox* boxLevel_ = nullptr;
    std::array<QToolButton*, 9> boxGrid_{};
    QPushButton* boxPick_ = nullptr;
    std::array<LengthSpinBox*, 3> offset_{};
    std::array<UnitSpinBox*, 3> rotation_{};
};

} // namespace ocam::gui
