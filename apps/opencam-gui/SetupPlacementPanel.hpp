// SPDX-FileCopyrightText: OxCAM contributors
// SPDX-License-Identifier: GPL-3.0-or-later
//
// Places a setup's work on its machine (DL-0037, DL-0102), in the main window: the panel takes
// the place of the properties and the main view shows the machine at machine zero with the work
// (the part, stock, fixtures and workholding) where the placement puts it. A click on the machine
// mounts the work there: on a face, its centre; on a circle or arc, its centre; on a vertex or an
// edge, that point. The work is seated on what was clicked: its up (its workholding's, else the
// WCS Z) out of the face, the circle's plane or the face the point lies on, and the axis carrying
// that part carries it. A click on the work picks the mounting point. Offsets and rotations are
// typed on top, the rotation relative to the seat.

#pragma once

#include <ocam/cad/SubShape.hpp>
#include <ocam/document/Document.hpp>
#include <ocam/foundation/Units.hpp>
#include <ocam/machine/Model.hpp>

#include <QWidget>
#include <array>
#include <memory>
#include <optional>
#include <string>
#include <vector>

class QCheckBox;
class QComboBox;
class QDoubleSpinBox;
class QLabel;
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

signals:
    /// Done (`apply`: keep the placement) or Cancel.
    void finished(bool apply);

private:
    /// Poses the setup's workholding and puts its bodies after the others.
    void addWorkholding();
    void refresh();
    void updateScene();
    void fieldsEdited();
    void mountPointChosen();
    void clicked(int index, double x, double y, double z);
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

    OcctView* view_ = nullptr;
    QLabel* note_ = nullptr;
    QLabel* mountedOn_ = nullptr;
    QLabel* status_ = nullptr;
    QLabel* problem_ = nullptr;
    QCheckBox* showStock_ = nullptr;
    QComboBox* mountPoint_ = nullptr;
    QWidget* boxRow_ = nullptr;
    std::array<QComboBox*, 3> box_{};
    QLabel* workPoint_ = nullptr;
    std::array<LengthSpinBox*, 3> offset_{};
    std::array<QDoubleSpinBox*, 3> rotation_{};
};

} // namespace ocam::gui
