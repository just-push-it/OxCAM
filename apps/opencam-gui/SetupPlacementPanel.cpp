// SPDX-FileCopyrightText: OxCAM contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#include "SetupPlacementPanel.hpp"

#include "OcctView.hpp"
#include "Units.hpp"

#include <ocam/cad/Tessellation.hpp>
#include <ocam/document/Generate.hpp>
#include <ocam/document/MachineImport.hpp>
#include <ocam/document/PostSetup.hpp>
#include <ocam/document/Simulate.hpp>
#include <ocam/document/Workholding.hpp>
#include <ocam/foundation/Error.hpp>
#include <ocam/geom3d/Bvh.hpp>

#include <QCheckBox>
#include <QComboBox>
#include <QDoubleSpinBox>
#include <QFormLayout>
#include <QHBoxLayout>
#include <QLabel>
#include <QPushButton>
#include <QVBoxLayout>
#include <cmath>

namespace ocam::gui {
namespace {

QString qs(const std::string& s) {
    return QString::fromStdString(s);
}

std::string ss(const QString& s) {
    return s.trimmed().toStdString();
}

constexpr std::uint32_t kPartColour = 0xD9A659;
constexpr std::uint32_t kStockColour = 0xE8D9B8;
constexpr std::uint32_t kFixtureColour = 0x6B809E;

using document::MountPoint;

} // namespace

SetupPlacementPanel::SetupPlacementPanel(const document::Document& doc, const Uuid& setupId,
                                         LengthUnit unit, OcctView* view, QWidget* parent)
    : QWidget(parent), unit_(unit), view_(view) {
    doc_ = &doc;
    const document::Project& project = doc.project();
    if (const document::Setup* s = project.findSetup(setupId)) {
        setup_ = *s;
    }
    machine_ = document::machineFor(project, setup_);
    model_ = machine::effectiveModel(machine_);
    placement_ = setup_.placement;

    // The machine at machine zero (STEP parts as their exact geometry), then the work in the
    // WCS (the part, fixtures and workholding exact, the stock as its mesh).
    parts_ = std::make_shared<std::vector<machine::ModelPart>>(model_.parts);
    for (const machine::ModelPart& p : model_.parts) {
        cad::Model solid;
        try {
            solid = document::partModel(p);
        } catch (const Error&) {
            // Its mesh is shown and picked instead.
        }
        solids_.push_back(solid);
    }
    for (auto& p : machine::componentParts(machine_, model_)) {
        parts_->push_back(std::move(p));
        solids_.emplace_back();
    }
    machineParts_ = parts_->size();
    auto addWork = [&](std::string name, const cad::Model& solid, geom3d::Mesh mesh,
                       std::uint32_t colour) {
        if (mesh.isEmpty()) {
            return;
        }
        machine::ModelPart p;
        p.name = std::move(name);
        p.colour = colour;
        p.geometry = std::make_shared<const geom3d::Mesh>(std::move(mesh));
        parts_->push_back(std::move(p));
        solids_.push_back(solid);
    };
    auto addBody = [&](std::string name, const cad::Model& model, const Transform3& toWcs,
                       std::uint32_t colour) {
        try {
            const cad::Model inWcs = cad::transformed(model, toWcs);
            addWork(std::move(name), inWcs, cad::tessellate(inWcs, {0.1, 0.35}), colour);
        } catch (const Error&) {
            // Shown without it.
        }
    };
    bool hasPart = false;
    if (setup_.modelId) {
        const document::ModelEntry* entry = project.findModel(*setup_.modelId);
        const cad::Model* model = doc.model(*setup_.modelId);
        if (entry && model) {
            addBody(ss(tr("the part")), *model, document::modelToWcs(*entry, setup_), kPartColour);
            hasPart = parts_->size() > machineParts_;
        }
    }
    stockPart_ = parts_->size();
    if (auto stock = document::stockMeshInWcs(doc, setup_)) {
        addWork(ss(tr("the stock")), {}, std::move(*stock), kStockColour);
    } else {
        stockPart_ = parts_->size() + 1;
    }
    for (const Uuid& id : setup_.fixtures) {
        const document::ModelEntry* entry = project.findModel(id);
        const cad::Model* model = doc.model(id);
        if (entry && model) {
            addBody(entry->name, *model, document::modelToWcs(*entry, setup_), kFixtureColour);
        }
    }
    workholdingParts_ = parts_->size();
    addWorkholding();

    auto* layout = new QVBoxLayout(this);
    auto* title = new QLabel(tr("<b>Place %1 on %2</b>").arg(qs(setup_.name), qs(machine_.name)));
    title->setWordWrap(true);
    layout->addWidget(title);
    note_ =
        new QLabel(tr("Click a face, an edge or a point of the machine to mount the work there. "
                      "Click the work to pick its mounting point."));
    note_->setObjectName(QStringLiteral("placementNote"));
    note_->setWordWrap(true);
    layout->addWidget(note_);

    auto* form = new QFormLayout;
    mountedOn_ = new QLabel;
    mountedOn_->setObjectName(QStringLiteral("placementMountedOn"));
    mountedOn_->setWordWrap(true);
    form->addRow(tr("Mounted on"), mountedOn_);

    mountPoint_ = new QComboBox;
    mountPoint_->setObjectName(QStringLiteral("placementMountPoint"));
    mountPoint_->addItem(tr("WCS origin"), static_cast<int>(MountPoint::WcsOrigin));
    if (setup_.workholding) {
        mountPoint_->addItem(tr("Workholding mounting datum"),
                             static_cast<int>(MountPoint::WorkholdingDatum));
    }
    mountPoint_->addItem(tr("Selected point"), static_cast<int>(MountPoint::Picked));
    if (setup_.workholding || !setup_.fixtures.empty()) {
        mountPoint_->addItem(tr("Workholding box point"),
                             static_cast<int>(MountPoint::WorkholdingBox));
    }
    mountPoint_->addItem(tr("Stock box point"), static_cast<int>(MountPoint::StockBox));
    if (hasPart) {
        mountPoint_->addItem(tr("Part box point"), static_cast<int>(MountPoint::PartBox));
    }
    mountPoint_->setToolTip(tr("The point of the work put where you click on the machine"));
    form->addRow(tr("Mounting point"), mountPoint_);
    boxRow_ = new QWidget;
    auto* boxLayout = new QHBoxLayout(boxRow_);
    boxLayout->setContentsMargins(0, 0, 0, 0);
    const char* axes[] = {"X", "Y", "Z"};
    for (std::size_t k = 0; k < 3; ++k) {
        box_[k] = new QComboBox;
        box_[k]->addItem(tr("%1 min").arg(QLatin1String(axes[k])), 0);
        box_[k]->addItem(tr("%1 centre").arg(QLatin1String(axes[k])), 1);
        box_[k]->addItem(tr("%1 max").arg(QLatin1String(axes[k])), 2);
        box_[k]->setToolTip(tr("Along the WCS %1 axis").arg(QLatin1String(axes[k])));
        boxLayout->addWidget(box_[k]);
        connect(box_[k], &QComboBox::currentIndexChanged, this, &SetupPlacementPanel::fieldsEdited);
    }
    form->addRow(QString(), boxRow_);
    workPoint_ = new QLabel;
    workPoint_->setWordWrap(true);
    form->addRow(QString(), workPoint_);

    auto lengths = [&](std::array<LengthSpinBox*, 3>& spins) {
        auto* row = new QHBoxLayout;
        for (std::size_t k = 0; k < 3; ++k) {
            spins[k] = new LengthSpinBox(0.0, unit_);
            row->addWidget(spins[k]);
            connect(spins[k], &LengthSpinBox::mmChanged, this, &SetupPlacementPanel::fieldsEdited);
        }
        return row;
    };
    form->addRow(tr("Offset X Y Z"), lengths(offset_));
    auto* rotationRow = new QHBoxLayout;
    for (std::size_t k = 0; k < 3; ++k) {
        rotation_[k] = new QDoubleSpinBox;
        rotation_[k]->setRange(-360.0, 360.0);
        rotation_[k]->setDecimals(3);
        rotation_[k]->setSuffix(QStringLiteral("°"));
        rotation_[k]->setKeyboardTracking(false);
        rotationRow->addWidget(rotation_[k]);
        connect(rotation_[k], &QDoubleSpinBox::valueChanged, this,
                &SetupPlacementPanel::fieldsEdited);
    }
    form->addRow(tr("Rotation X Y Z"), rotationRow);
    layout->addLayout(form);

    showStock_ = new QCheckBox(tr("Show the stock"));
    showStock_->setChecked(!hasPart);
    layout->addWidget(showStock_);
    auto* frameRow = new QHBoxLayout;
    auto* frameWork = new QPushButton(tr("Frame the work"));
    auto* frameAll = new QPushButton(tr("Frame all"));
    frameRow->addWidget(frameWork);
    frameRow->addWidget(frameAll);
    frameRow->addStretch(1);
    layout->addLayout(frameRow);
    status_ = new QLabel;
    status_->setWordWrap(true);
    layout->addWidget(status_);
    problem_ = new QLabel;
    problem_->setWordWrap(true);
    problem_->setStyleSheet(QStringLiteral("color: #c0392b;"));
    layout->addWidget(problem_);
    layout->addStretch(1);

    auto* buttons = new QHBoxLayout;
    auto* useDefault = new QPushButton(tr("Default"));
    useDefault->setToolTip(tr("No placement of its own: the part's origin at the table centre, on "
                              "the end of the table chain, upright"));
    auto* cancel = new QPushButton(tr("Cancel"));
    cancel->setObjectName(QStringLiteral("placementCancel"));
    auto* done = new QPushButton(tr("Done"));
    done->setObjectName(QStringLiteral("placementDone"));
    done->setDefault(true);
    buttons->addWidget(useDefault);
    buttons->addStretch(1);
    buttons->addWidget(cancel);
    buttons->addWidget(done);
    layout->addLayout(buttons);

    // The work's up: its workholding's, else the WCS Z (the stock's bottom on the face).
    workUp_ = setup_.wcs.toParent().linear() * Vec3::UnitZ();
    try {
        if (const auto pose = document::shownWorkholdingPose(doc, setup_)) {
            workUp_ = setup_.wcs.toParent().linear() * pose->templateToWcs.linear().col(2);
        }
    } catch (const Error&) {
        // The WCS Z.
    }
    workUp_.normalize();

    connect(done, &QPushButton::clicked, this, [this] { emit finished(true); });
    connect(cancel, &QPushButton::clicked, this, [this] { emit finished(false); });
    connect(useDefault, &QPushButton::clicked, this, [this] {
        placement_.reset();
        refresh();
    });
    connect(mountPoint_, &QComboBox::currentIndexChanged, this,
            &SetupPlacementPanel::mountPointChosen);
    connect(frameWork, &QPushButton::clicked, this, [this] { frame(true); });
    connect(frameAll, &QPushButton::clicked, this, [this] { frame(false); });
    connect(showStock_, &QCheckBox::toggled, this, &SetupPlacementPanel::updateScene);
    connect(view_, &OcctView::machineShapeClicked, this,
            [this](int index, int type, int subIndex, double, double, double) {
                exactPick_ = ExactPick{index, static_cast<cad::SubShapeType>(type), subIndex};
            });
    connect(view_, &OcctView::machinePartClicked, this, &SetupPlacementPanel::clicked);
    refresh();
}

SetupPlacementPanel::~SetupPlacementPanel() = default;

document::SetupPlacement SetupPlacementPanel::current() const {
    return placement_ ? *placement_ : document::defaultPlacement(machine_);
}

void SetupPlacementPanel::addWorkholding() {
    // A new list: the view keeps the one it was given.
    auto parts = std::make_shared<std::vector<machine::ModelPart>>(
        parts_->begin(), parts_->begin() + static_cast<std::ptrdiff_t>(workholdingParts_));
    solids_.resize(workholdingParts_);
    try {
        if (const auto pose = document::shownWorkholdingPose(*doc_, setup_)) {
            for (const document::PosedPart& body : pose->parts) {
                const cad::Model* model = document::posedPartModel(*doc_, body);
                if (!model) {
                    continue;
                }
                try {
                    const cad::Model inWcs = cad::transformed(*model, body.toWcs);
                    geom3d::Mesh mesh = cad::tessellate(inWcs, {0.1, 0.35});
                    if (mesh.isEmpty()) {
                        continue;
                    }
                    machine::ModelPart part;
                    part.name = body.name;
                    part.colour = kFixtureColour;
                    part.geometry = std::make_shared<const geom3d::Mesh>(std::move(mesh));
                    parts->push_back(std::move(part));
                    solids_.push_back(inWcs);
                } catch (const Error&) {
                    // Shown without it.
                }
            }
        }
    } catch (const Error&) {
        // Shown without it.
    }
    parts_ = std::move(parts);
}

document::Setup SetupPlacementPanel::placedSetup() const {
    document::Setup s = setup_;
    s.placement = placement_;
    try {
        return document::withPlacedWorkholding(*doc_, s);
    } catch (const Error&) {
        return s; // the problem line says why
    }
}

Vec3 SetupPlacementPanel::upOnMachine(const document::SetupPlacement& p) const {
    return document::placementTurn(p) * workUp_;
}

void SetupPlacementPanel::refresh() {
    loading_ = true;
    const document::SetupPlacement p = current();
    for (std::size_t k = 0; k < 3; ++k) {
        offset_[k]->setMm(p.offset[static_cast<int>(k)]);
        rotation_[k]->setValue(p.rotation[static_cast<int>(k)]);
        box_[k]->setCurrentIndex(std::clamp(p.mountBox[k], 0, 2));
    }
    // The default placement puts the project origin there: shown as the point it is.
    const MountPoint shown = !placement_ ? MountPoint::Picked : p.mountPoint;
    mountPoint_->setCurrentIndex(std::max(0, mountPoint_->findData(static_cast<int>(shown))));
    const bool onBox = shown == MountPoint::WorkholdingBox || shown == MountPoint::StockBox ||
                       shown == MountPoint::PartBox;
    boxRow_->setVisible(onBox);
    workPoint_->setVisible(shown == MountPoint::Picked);
    workPoint_->setText(!placement_              ? tr("The project origin")
                        : !p.workPointOn.empty() ? tr("On %1").arg(qs(p.workPointOn))
                        : p.workPoint            ? tr("Typed")
                                                 : tr("Click a point of the work"));
    const QString carrier =
        p.carrier.empty() ? QString() : tr(" (turns with the %1 axis)").arg(qs(p.carrier));
    mountedOn_->setText(!placement_          ? tr("The table centre (default)")
                        : p.targetOn.empty() ? tr("Typed%1").arg(carrier)
                                             : tr("%1%2").arg(qs(p.targetOn), carrier));
    status_->setText(placement_ ? QString()
                                : tr("Default placement (none of its own): the part's origin at "
                                     "the table centre, upright."));
    loading_ = false;
    updateScene();
}

void SetupPlacementPanel::fieldsEdited() {
    if (loading_) {
        return;
    }
    document::SetupPlacement p = current();
    for (std::size_t k = 0; k < 3; ++k) {
        p.offset[static_cast<int>(k)] = offset_[k]->mm();
        p.rotation[static_cast<int>(k)] = rotation_[k]->value();
        p.mountBox[k] = box_[k]->currentData().toInt();
    }
    placement_ = p;
    refresh();
}

void SetupPlacementPanel::mountPointChosen() {
    if (loading_) {
        return;
    }
    document::SetupPlacement p = current();
    const auto chosen = static_cast<MountPoint>(mountPoint_->currentData().toInt());
    if (!placement_ && chosen == MountPoint::Picked) {
        return; // the default's project origin
    }
    p.mountPoint = chosen;
    if (chosen != MountPoint::Picked) {
        p.workPoint.reset();
        p.workPointOn.clear();
    }
    placement_ = p;
    refresh();
}

void SetupPlacementPanel::updateScene() {
    const document::Setup placed = placedSetup();
    const machine::WorkMount mount = document::workMount(placed, machine_);
    OcctView::MachineScene scene;
    scene.parts = parts_;
    scene.solids = solids_;
    scene.pickable = true;
    for (std::size_t i = 0; i < parts_->size(); ++i) {
        const machine::ModelPart& p = (*parts_)[i];
        if (i < machineParts_) {
            scene.placements.push_back(p.placement());
            scene.hidden.push_back(!p.shown);
        } else {
            scene.placements.push_back(mount.wcs);
            scene.hidden.push_back(i == stockPart_ && !showStock_->isChecked());
        }
        scene.highlighted.push_back(false);
    }
    geom3d::Aabb3 all;
    for (std::size_t i = 0; i < parts_->size(); ++i) {
        const auto& p = (*parts_)[i];
        if (p.geometry && !scene.hidden[i]) {
            all.extend(geom3d::transformed(p.geometry->bounds(), scene.placements[i]));
        }
    }
    const double length = all.isEmpty() ? 400.0 : std::max(200.0, 0.6 * all.size().norm());
    for (const machine::ModelAxis& a : model_.axes) {
        if (a.rotary() && a.direction.norm() > 1e-9) {
            const Vec3 d = a.direction.normalized() * length;
            scene.lines.push_back({a.pivot - d, a.pivot + d, false});
        }
    }
    scene.frames = {mount.wcs};
    view_->setMachine(scene);
    if (!fitted_) {
        if (all.isEmpty()) {
            view_->fitAll();
        } else {
            view_->fitBox(all);
        }
        fitted_ = true;
    }
    std::string problem = document::placementProblem(placed, machine_);
    if (problem.empty() && placement_ && placement_->resolvedFromWork()) {
        try {
            document::Setup s = setup_;
            s.placement = placement_;
            (void)document::withPlacedWorkholding(*doc_, s);
        } catch (const Error& e) {
            problem = e.what();
        }
    }
    problem_->setText(qs(problem));
}

std::optional<Vec3> SetupPlacementPanel::planeAround(std::size_t index, cad::SubShapeType type,
                                                     int subIndex, const Vec3& towards) const {
    const cad::Model& solid = solids_[index];
    const Mat3 toModel = (*parts_)[index].placement().linear();
    std::optional<Vec3> best;
    for (const int f : cad::facesAround(solid, type, subIndex)) {
        const cad::SubShapeGeometry g = cad::subShapeGeometry(solid, cad::SubShapeType::Face, f);
        if (g.kind != cad::SubShapeGeometry::Kind::Plane) {
            continue;
        }
        const Vec3 n = (toModel * g.direction).normalized();
        if (!best || n.dot(towards) > best->dot(towards) + 1e-9) {
            best = n;
        }
    }
    return best;
}

void SetupPlacementPanel::clickedMachine(
    std::size_t index, const Vec3& point, const std::optional<cad::SubShapeGeometry>& exact,
    const std::optional<std::pair<cad::SubShapeType, int>>& sub) {
    using Kind = cad::SubShapeGeometry::Kind;
    const machine::ModelPart& part = (*parts_)[index];
    document::SetupPlacement p = current();
    if (!placement_) {
        p.mountPoint = MountPoint::WcsOrigin; // not the default's project origin
        p.workPoint.reset();
    }
    const Vec3 up = upOnMachine(p);
    std::optional<Vec3> normal;
    QString what;
    const QString on = qs(part.name);
    if (exact) {
        const Mat3 toModel = part.placement().linear();
        const bool flat = exact->kind == Kind::Plane;
        const bool onAxis = exact->hasAxis();
        const bool atPoint = exact->kind == Kind::Point || exact->kind == Kind::Line;
        // A face square to the rotary axis that turns it (a rotary table's top, a faceplate):
        // where that axis meets it.
        bool acrossAxis = false;
        std::string axisName;
        if (flat) {
            const auto line = machine::rotaryLineOf(model_, part.carrier, &axisName);
            acrossAxis = line && std::abs(line->direction.normalized().dot(
                                     (toModel * exact->direction).normalized())) > 1.0 - 1e-6;
        }
        p.target = document::snapOnShape(model_, part, *exact, point,
                                         acrossAxis                  ? machine::Snap::AxisOnFace
                                         : flat || onAxis || atPoint ? machine::Snap::FaceCentre
                                                                     : machine::Snap::Point);
        if (flat) {
            normal = (toModel * exact->direction).normalized();
            what = acrossAxis ? tr("the %1 axis on a face of '%2'").arg(qs(axisName), on)
                              : tr("the centre of a face of '%1'").arg(on);
        } else if (onAxis) {
            // Its plane: the flat face it bounds square to its axis, else its axis the way the
            // work's up points.
            Vec3 axis = (toModel * exact->direction).normalized();
            if (axis.dot(up) < 0.0) {
                axis = -axis;
            }
            normal = axis;
            if (sub) {
                if (const auto plane = planeAround(index, sub->first, sub->second, axis);
                    plane && std::abs(plane->dot(axis)) > 1.0 - 1e-6) {
                    normal = *plane;
                }
            }
            what = exact->kind == Kind::Circle ? tr("the centre of a circle of '%1'").arg(on)
                                               : tr("the axis of a round face of '%1'").arg(on);
        } else if (atPoint) {
            if (sub) {
                normal = planeAround(index, sub->first, sub->second, up);
            }
            what = exact->kind == Kind::Point ? tr("a corner of '%1'").arg(on)
                                              : tr("the middle of an edge of '%1'").arg(on);
        } else {
            what = tr("a point of '%1'").arg(on);
        }
    } else {
        try {
            p.target = machine::snapOnPart(model_, part, point, machine::Snap::FaceCentre);
            what = tr("the centre of a face of '%1'").arg(on);
        } catch (const Error&) {
            p.target = machine::snapOnPart(model_, part, point, machine::Snap::Point);
            what = tr("a point of '%1'").arg(on);
        }
    }
    p.carrier = part.carrier;
    p.targetOn = ss(what);
    if (normal) {
        // Seated: the work's up (the placement's rotation applied) out of the face.
        document::SetupPlacement unseated = p;
        unseated.seat = Vec3::Zero();
        p.seat = document::seatAngles(upOnMachine(unseated), *normal);
    }
    placement_ = p;
    note_->setText(normal ? tr("Mounted on %1, seated on it.").arg(what)
                          : tr("Mounted on %1.").arg(what));
}

void SetupPlacementPanel::clicked(int index, double x, double y, double z) {
    if (index < 0 || index >= static_cast<int>(parts_->size())) {
        return;
    }
    const std::size_t i = static_cast<std::size_t>(index);
    const machine::ModelPart& part = (*parts_)[i];
    const Vec3 point(x, y, z);
    // The exact geometry under the click, for bodies drawn as B-rep (their own coordinates).
    std::optional<cad::SubShapeGeometry> exact;
    std::optional<std::pair<cad::SubShapeType, int>> sub;
    const auto pick = exactPick_;
    exactPick_.reset();
    try {
        if (pick && pick->index == index && i < solids_.size() && !solids_[i].isNull()) {
            exact = cad::subShapeGeometry(solids_[i], pick->type, pick->subIndex);
            sub = std::pair{pick->type, pick->subIndex};
        }
        if (i < machineParts_) {
            clickedMachine(i, point, exact, sub);
        } else {
            // A point of the work, in the WCS: the work moves to put it where it is mounted.
            document::SetupPlacement p = current();
            const machine::WorkMount mount = document::workMount(placedSetup(), machine_);
            const Vec3 atWcs = mount.wcs.inverse() * point;
            machine::ModelPart inWcs = part; // its mesh is in the WCS
            const Vec3 chosen =
                exact
                    ? document::snapOnShape(model_, inWcs, *exact, atWcs, machine::Snap::FaceCentre)
                    : machine::snapOnPart(model_, inWcs, atWcs, machine::Snap::Point);
            p.workPoint = setup_.wcs.toParent() * chosen;
            p.mountPoint = MountPoint::Picked;
            p.workPointOn = ss(exact ? tr("the centre of a face of %1").arg(qs(part.name))
                                     : tr("a point of %1").arg(qs(part.name)));
            placement_ = p;
            note_->setText(tr("Mounting point: %1. Click where it goes on the machine.")
                               .arg(qs(p.workPointOn)));
        }
    } catch (const Error& e) {
        note_->setText(qs(e.what()));
        return;
    }
    refresh();
}

void SetupPlacementPanel::frame(bool work) {
    const machine::WorkMount mount = document::workMount(placedSetup(), machine_);
    geom3d::Aabb3 box;
    for (std::size_t i = work ? machineParts_ : 0; i < parts_->size(); ++i) {
        const machine::ModelPart& p = (*parts_)[i];
        const bool onWork = i >= machineParts_;
        const bool hidden = onWork ? i == stockPart_ && !showStock_->isChecked() : !p.shown;
        if (p.geometry && !hidden) {
            box.extend(
                geom3d::transformed(p.geometry->bounds(), onWork ? mount.wcs : p.placement()));
        }
    }
    if (box.isEmpty()) {
        view_->fitAll();
    } else {
        view_->fitBox(box);
    }
}

} // namespace ocam::gui
