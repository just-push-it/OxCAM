// SPDX-FileCopyrightText: OxCAM contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#include "SetupPlacementPanel.hpp"

#include "FieldFormulas.hpp"
#include "OcctView.hpp"
#include "Units.hpp"

#include <ocam/cad/Tessellation.hpp>
#include <ocam/document/Formulas.hpp>
#include <ocam/document/Generate.hpp>
#include <ocam/document/MachineImport.hpp>
#include <ocam/document/PostSetup.hpp>
#include <ocam/document/Simulate.hpp>
#include <ocam/document/Wcs.hpp>
#include <ocam/document/Workholding.hpp>
#include <ocam/foundation/Error.hpp>
#include <ocam/geom3d/Bvh.hpp>

#include <QApplication>
#include <QCheckBox>
#include <QComboBox>
#include <QDoubleSpinBox>
#include <QFormLayout>
#include <QGridLayout>
#include <QGuiApplication>
#include <QHBoxLayout>
#include <QLabel>
#include <QPushButton>
#include <QToolButton>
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

constexpr const char* kAxisKeys[] = {"x", "y", "z"};

/// The formula keys of a placement's offset and rotation along axis `k`.
std::string offsetKey(std::size_t k) {
    return std::string("placement_offset_") + kAxisKeys[k];
}
std::string rotationKey(std::size_t k) {
    return std::string("placement_rotation_") + kAxisKeys[k];
}

bool placementKey(const std::string& key) {
    return key.starts_with("placement_offset_") || key.starts_with("placement_rotation_");
}

/// `axis` (either sense) pointing out of `part`'s body at `point` (model frame at machine zero):
/// away from the centre of its box, a faceplate's face standing out of the rotary head.
Vec3 outOfPart(const machine::ModelPart& part, const Vec3& point, const Vec3& axis) {
    if (!part.geometry || part.geometry->isEmpty()) {
        return axis;
    }
    const Vec3 centre = part.placement() * part.geometry->bounds().center();
    return (point - centre).dot(axis) < 0.0 ? Vec3(-axis) : axis;
}

/// The axis of the round face of a mesh part at `point` (model frame at machine zero): only
/// where the surface there runs along the axis (a cylinder's wall), not a flat face whose
/// region runs into fillets.
std::optional<geom3d::AxisLine> roundWallAt(const machine::ModelPart& part, const Vec3& point) {
    const auto round = machine::axisAtPoint(part, point);
    const auto n = machine::normalAtPoint(part, point);
    if (!round || !n || std::abs(n->normalized().dot(round->direction.normalized())) > 0.1) {
        return std::nullopt;
    }
    return round;
}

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
    if (placement_) {
        for (const auto& [key, formula] : setup_.formulas) {
            if (placementKey(key)) {
                formulas_[key] = formula;
            }
        }
    }
    shown_ = edited();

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
    // The stock as prepared for a dovetail, or its box when that cannot be made: the
    // placement needs where the stock is either way.
    auto stock = document::stockMeshInWcs(doc, setup_);
    if (!stock) {
        stock = document::stockMeshInWcs(doc, setup_, false);
    }
    if (stock) {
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
    form_ = form;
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
    // A picked point: as the WCS origin's, a Pick button and what was picked.
    pointRow_ = new QWidget;
    auto* pointLayout = new QHBoxLayout(pointRow_);
    pointLayout->setContentsMargins(0, 0, 0, 0);
    pick_ = new QPushButton(tr("Pick"));
    pick_->setObjectName(QStringLiteral("placementPick"));
    pick_->setCheckable(true);
    pick_->setToolTip(tr("Hides the machine: click a circular edge (its centre), a face (its "
                         "centre) or a corner of the work"));
    workPoint_ = new QLabel;
    workPoint_->setWordWrap(true);
    pointLayout->addWidget(pick_);
    pointLayout->addWidget(workPoint_, 1);
    form->addRow(tr("Point"), pointRow_);
    // A box point: as the WCS origin's, the level and the 3 x 3 position seen from above, or a
    // click on the box drawn around the work.
    boxRow_ = new QWidget;
    auto* boxLayout = new QHBoxLayout(boxRow_);
    boxLayout->setContentsMargins(0, 0, 0, 0);
    boxLevel_ = new QComboBox;
    boxLevel_->addItem(tr("Top"), 2);
    boxLevel_->addItem(tr("Middle"), 1);
    boxLevel_->addItem(tr("Bottom"), 0);
    connect(boxLevel_, &QComboBox::currentIndexChanged, this, [this] {
        if (!loading_) {
            const auto b = current().mountBox;
            chooseBoxPoint({b[0], b[1], boxLevel_->currentData().toInt()});
        }
    });
    auto* grid = new QGridLayout;
    grid->setSpacing(2);
    const char* arrows[3][3] = {{"↖", "↑", "↗"}, {"←", "•", "→"}, {"↙", "↓", "↘"}};
    const char* yNames[3] = {QT_TR_NOOP("back"), "", QT_TR_NOOP("front")};
    const char* xNames[3] = {QT_TR_NOOP("left"), "", QT_TR_NOOP("right")};
    for (int row = 0; row < 3; ++row) {
        for (int col = 0; col < 3; ++col) {
            auto* b = new QToolButton;
            b->setText(QString::fromUtf8(arrows[row][col]));
            b->setFixedSize(28, 24);
            b->setCheckable(true);
            const int ix = col;     // 0 = stock X min (left)
            const int iy = 2 - row; // 2 = stock Y max (back)
            const QString where =
                row == 1 && col == 1
                    ? tr("centre")
                    : QStringLiteral("%1 %2").arg(tr(yNames[row]), tr(xNames[col])).trimmed();
            b->setToolTip(tr("The point at the %1 of the box, seen from above").arg(where));
            connect(b, &QToolButton::clicked, this,
                    [this, ix, iy] { chooseBoxPoint({ix, iy, current().mountBox[2]}); });
            grid->addWidget(b, row, col);
            boxGrid_[static_cast<std::size_t>(ix + 3 * iy)] = b;
        }
    }
    boxPick_ = new QPushButton(tr("Pick"));
    boxPick_->setObjectName(QStringLiteral("placementBoxPick"));
    boxPick_->setCheckable(true);
    boxPick_->setToolTip(tr("Hides the machine and draws the box: click one of its points"));
    boxLayout->addWidget(boxLevel_);
    boxLayout->addLayout(grid);
    boxLayout->addWidget(boxPick_);
    boxLayout->addStretch(1);
    form->addRow(tr("Box point"), boxRow_);
    connect(pick_, &QPushButton::clicked, this, [this] { setPickingWork(!pickingWork_); });
    connect(boxPick_, &QPushButton::clicked, this, [this] { setPickingWork(!pickingWork_); });

    // Offset and rotation: a section each, an axis a line, or dragged with the handle.
    const char* axisNames[] = {"X", "Y", "Z"};
    form->addRow(new QLabel(QStringLiteral("<b>%1</b>").arg(tr("Offset"))));
    for (std::size_t k = 0; k < 3; ++k) {
        offset_[k] = new LengthSpinBox(0.0, unit_);
        offset_[k]->setToolTip(tr("Moves the work along the machine's %1 axis from where it is "
                                  "mounted")
                                   .arg(QLatin1String(axisNames[k])));
        connect(offset_[k], &LengthSpinBox::mmChanged, this, [this, k] { fieldEdited(false, k); });
        form->addRow(QLatin1String(axisNames[k]), offset_[k]);
    }
    form->addRow(new QLabel(QStringLiteral("<b>%1</b>").arg(tr("Rotation"))));
    for (std::size_t k = 0; k < 3; ++k) {
        rotation_[k] = new UnitSpinBox(Quantity::Angle, degreeText());
        rotation_[k]->setRange(-360.0, 360.0);
        rotation_[k]->setDecimals(3);
        rotation_[k]->setKeyboardTracking(false);
        rotation_[k]->setToolTip(tr("Turns the work about its own %1 axis, before it is seated "
                                    "on what it is mounted on (Z: spins it on the face)")
                                     .arg(QLatin1String(axisNames[k])));
        connect(rotation_[k], &QDoubleSpinBox::valueChanged, this,
                [this, k] { fieldEdited(true, k); });
        form->addRow(QLatin1String(axisNames[k]), rotation_[k]);
    }
    layout->addLayout(form);

    showHandle_ = new QCheckBox(tr("Drag handle"));
    showHandle_->setObjectName(QStringLiteral("placementHandle"));
    showHandle_->setChecked(true);
    showHandle_->setToolTip(tr("Drag the arrows to move the work along them, the rings to turn "
                               "it about them; the offset and rotation follow"));
    layout->addWidget(showHandle_);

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

    // The work's up: its workholding's, else the stock's Z (the stock's bottom on the face).
    workUp_ = document::workUp(doc, setup_);

    connect(done, &QPushButton::clicked, this, [this] { emit finished(true); });
    connect(cancel, &QPushButton::clicked, this, [this] { emit finished(false); });
    connect(useDefault, &QPushButton::clicked, this, [this] {
        placement_.reset();
        formulas_.clear(); // no fields of its own
        newVariables_.clear();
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
    connect(view_, &OcctView::machineHandleDragged, this, &SetupPlacementPanel::handleDragged);
    connect(showHandle_, &QCheckBox::toggled, this, &SetupPlacementPanel::updateScene);
    refresh();
    opened_ = edited();
}

SetupPlacementPanel::~SetupPlacementPanel() = default;

void SetupPlacementPanel::commitTyping() {
    const QWidget* focus = QApplication::focusWidget();
    for (std::size_t k = 0; k < 3; ++k) {
        for (UnitSpinBox* box : {static_cast<UnitSpinBox*>(offset_[k]), rotation_[k]}) {
            if (focus && (focus == box || box->isAncestorOf(focus))) {
                box->commitTyped();
                return;
            }
        }
    }
}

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

void SetupPlacementPanel::restore(Edited e) {
    placement_ = std::move(e.placement);
    formulas_ = std::move(e.formulas);
    newVariables_ = std::move(e.newVariables);
    dragStart_.reset();
    restoring_ = true;
    refresh();
    restoring_ = false;
    emit historyChanged();
}

void SetupPlacementPanel::undo() {
    if (undo_.empty()) {
        return;
    }
    redo_.push_back(edited());
    Edited back = std::move(undo_.back());
    undo_.pop_back();
    restore(std::move(back));
}

void SetupPlacementPanel::redo() {
    if (redo_.empty()) {
        return;
    }
    undo_.push_back(edited());
    Edited forward = std::move(redo_.back());
    redo_.pop_back();
    restore(std::move(forward));
}

void SetupPlacementPanel::evaluateFormulas() {
    formulaProblems_.clear();
    if (formulas_.empty() || !placement_) {
        return;
    }
    // The project as Done would make it: the setup as edited, the variables asked for made.
    document::Project project = doc_->project();
    try {
        makeVariables(project, newVariables_);
    } catch (const Error&) {
        // One made since it asked: the project's is the one read.
    }
    document::Setup s = setup_;
    s.placement = placement_;
    std::erase_if(s.formulas, [](const auto& f) { return placementKey(f.first); });
    s.formulas.insert(formulas_.begin(), formulas_.end());
    if (document::Setup* in = project.findSetup(s.id)) {
        *in = s;
    }
    const std::vector<tooling::FormulaProblem> problems =
        document::applySetupFormulas(project, s, document::formulaGeometry(*doc_));
    for (const auto& [key, formula] : formulas_) {
        if (const QString problem = formulaProblemOf(problems, key); !problem.isEmpty()) {
            formulaProblems_[key] = problem;
        }
    }
    if (s.placement) {
        placement_->offset = s.placement->offset;
        placement_->rotation = s.placement->rotation;
    }
}

void SetupPlacementPanel::formulaEntered(const std::string& key,
                                         const std::optional<std::string>& formula,
                                         const FieldFormula::NewVariables& variables) {
    if (formula) {
        if (!placement_) {
            placement_ = current(); // a placement of its own, as a value typed makes it
        }
        formulas_[key] = *formula;
    } else {
        formulas_.erase(key);
    }
    newVariables_.insert(newVariables_.end(), variables.begin(), variables.end());
    refresh();
}

void SetupPlacementPanel::enableFormulaFields() {
    const auto doc = [this] {
        return doc_;
    };
    // The setup's variables, the placement's as edited among them.
    const auto variables = [this]() -> std::vector<tooling::FormulaVariable> {
        document::Project project = doc_->project();
        document::Setup s = setup_;
        s.placement = placement_ ? placement_ : std::optional(current());
        if (document::Setup* in = project.findSetup(s.id)) {
            *in = s;
        }
        return document::setupVariables(project, s, document::formulaGeometry(*doc_));
    };
    for (std::size_t k = 0; k < 3; ++k) {
        const std::array<std::pair<UnitSpinBox*, std::string>, 2> fields{
            {{offset_[k], offsetKey(k)}, {rotation_[k], rotationKey(k)}}};
        for (const auto& field : fields) {
            UnitSpinBox* box = field.first;
            const std::string key = field.second;
            const auto formula = formulas_.find(key);
            const auto problem = formulaProblems_.find(key);
            box->enableFormulas(editorFormulaField(
                doc, unit_, formula == formulas_.end() ? nullptr : &formula->second,
                problem == formulaProblems_.end() ? QString() : problem->second, variables,
                [this, key](const std::optional<std::string>& f,
                            const FieldFormula::NewVariables& made) {
                    formulaEntered(key, f, made);
                }));
        }
    }
}

void SetupPlacementPanel::refresh() {
    // The values the formulas give with the placement as it now is.
    evaluateFormulas();
    // A change since last shown is an undo step; a drag is one step, once let go.
    if (!restoring_ && !dragStart_ && edited() != shown_) {
        undo_.push_back(shown_);
        redo_.clear();
        emit historyChanged();
    }
    if (!dragStart_) {
        shown_ = edited();
    }
    loading_ = true;
    const document::SetupPlacement p = current();
    for (std::size_t k = 0; k < 3; ++k) {
        offset_[k]->setMm(p.offset[static_cast<int>(k)]);
        rotation_[k]->setValue(p.rotation[static_cast<int>(k)]);
    }
    enableFormulaFields();
    boxLevel_->setCurrentIndex(std::max(0, boxLevel_->findData(std::clamp(p.mountBox[2], 0, 2))));
    for (std::size_t k = 0; k < boxGrid_.size(); ++k) {
        boxGrid_[k]->setChecked(static_cast<int>(k) == p.mountBox[0] + 3 * p.mountBox[1]);
    }
    // The default placement puts the project origin there: shown as the point it is.
    const MountPoint shown = !placement_ ? MountPoint::Picked : p.mountPoint;
    mountPoint_->setCurrentIndex(std::max(0, mountPoint_->findData(static_cast<int>(shown))));
    const bool onBox = shown == MountPoint::WorkholdingBox || shown == MountPoint::StockBox ||
                       shown == MountPoint::PartBox;
    // The rows with their labels.
    form_->setRowVisible(boxRow_, onBox);
    form_->setRowVisible(pointRow_, shown == MountPoint::Picked);
    pick_->setChecked(pickingWork_);
    boxPick_->setChecked(pickingWork_);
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

void SetupPlacementPanel::fieldEdited(bool rotation, std::size_t axis) {
    if (loading_) {
        return;
    }
    // The field typed in alone: the others keep their formulas and their values unrounded.
    document::SetupPlacement p = current();
    const int a = static_cast<int>(axis);
    if (rotation) {
        p.rotation[a] = rotation_[axis]->value();
        formulas_.erase(rotationKey(axis)); // a value typed replaces its formula
    } else {
        p.offset[a] = offset_[axis]->mm();
        formulas_.erase(offsetKey(axis));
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
    // A point to pick, or a box point to see: on the work, the machine hidden.
    pickingWork_ = chosen != MountPoint::WcsOrigin && chosen != MountPoint::WorkholdingDatum;
    if (pickingWork_) {
        note_->setText(chosen == MountPoint::Picked
                           ? tr("Click the point of the work it is mounted by.")
                           : tr("Click the point of the box it is mounted by, or choose it "
                                "above."));
        fitted_ = false; // frames the work
    }
    refresh();
}

void SetupPlacementPanel::setPickingWork(bool on) {
    if (pickingWork_ == on) {
        refresh();
        return;
    }
    pickingWork_ = on;
    if (on) {
        const MountPoint m = current().mountPoint;
        note_->setText(m == MountPoint::Picked || !placement_
                           ? tr("Click the point of the work it is mounted by.")
                           : tr("Click the point of the box it is mounted by."));
        fitted_ = false; // frames the work
    } else {
        note_->setText(tr("Click a face, an edge or a point of the machine to mount the work "
                          "there."));
        fitted_ = false; // frames the machine and the work again
    }
    refresh();
}

void SetupPlacementPanel::handleDragged(const Transform3& move, bool finished) {
    if (!dragStart_) {
        dragStart_ = current();
    }
    // The turn snaps to 10 degree steps, 1 degree with Shift held, about the handle's centre;
    // the handle's own move is kept.
    const double snap = degToRad(
        QGuiApplication::queryKeyboardModifiers().testFlag(Qt::ShiftModifier) ? 1.0 : 10.0);
    const Vec3 centre = dragStart_->target + dragStart_->offset;
    const Eigen::AngleAxisd turn(move.linear());
    const double angle = std::round(turn.angle() / snap) * snap;
    const Transform3 snapped(Eigen::Translation3d(move * centre) *
                             Eigen::AngleAxisd(angle, turn.axis()) * Eigen::Translation3d(-centre));
    document::SetupPlacement p = document::movedPlacement(*dragStart_, snapped);
    // Round numbers: whole degrees, and lengths to 0.1 mm (0.01 in).
    const double step = unit_ == LengthUnit::Inch ? 0.254 : 0.1;
    for (int k = 0; k < 3; ++k) {
        p.rotation[k] = std::round(p.rotation[k]);
        p.offset[k] = std::round(p.offset[k] / step) * step;
        if (std::abs(p.rotation[k]) < 1e-9) {
            p.rotation[k] = 0.0;
        }
    }
    // A value dragged to replaces its field's formula, as a value typed does.
    for (std::size_t k = 0; k < 3; ++k) {
        const int a = static_cast<int>(k);
        if (std::abs(p.offset[a] - dragStart_->offset[a]) > 1e-12) {
            formulas_.erase(offsetKey(k));
        }
        if (std::abs(p.rotation[a] - dragStart_->rotation[a]) > 1e-12) {
            formulas_.erase(rotationKey(k));
        }
    }
    placement_ = p;
    if (finished) {
        dragStart_.reset();
    }
    refresh();
}

void SetupPlacementPanel::chooseBoxPoint(const std::array<int, 3>& at) {
    document::SetupPlacement p = current();
    p.mountBox = at;
    placement_ = p;
    refresh();
}

std::vector<Vec3> SetupPlacementPanel::boxPoints() const {
    if (!placement_) {
        return {};
    }
    document::OriginFrom from;
    switch (placement_->mountPoint) {
    case MountPoint::WorkholdingBox:
        from = document::OriginFrom::FixtureBox;
        break;
    case MountPoint::StockBox:
        from = document::OriginFrom::StockBox;
        break;
    case MountPoint::PartBox:
        from = document::OriginFrom::PartBox;
        break;
    default:
        return {};
    }
    std::vector<Vec3> out;
    try {
        document::Setup s = setup_;
        s.placement = placement_;
        // Along the stock's axes (DL-0103), as withPlacedWorkholding works the point out.
        const Mat3 axes = document::stockAxesOf(s);
        const geom3d::Aabb3 box = document::workBox(*doc_, s, from, axes);
        if (box.isEmpty()) {
            return {};
        }
        const Transform3 toWcs = setup_.wcs.toParent().inverse();
        for (int z = 0; z < 3; ++z) {
            for (int y = 0; y < 3; ++y) {
                for (int x = 0; x < 3; ++x) {
                    const int at[3] = {x, y, z};
                    Vec3 along;
                    for (int k = 0; k < 3; ++k) {
                        along[k] = at[k] == 0   ? box.min[k]
                                   : at[k] == 2 ? box.max[k]
                                                : 0.5 * (box.min[k] + box.max[k]);
                    }
                    out.push_back(toWcs * (axes * along));
                }
            }
        }
    } catch (const Error&) {
        return {}; // the problem line says why
    }
    return out;
}

void SetupPlacementPanel::updateScene() {
    const document::Setup placed = placedSetup();
    const machine::WorkMount mount = document::workMount(placed, machine_);
    OcctView::MachineScene scene;
    scene.solids = solids_;
    scene.pickable = true;
    for (std::size_t i = 0; i < parts_->size(); ++i) {
        const machine::ModelPart& p = (*parts_)[i];
        if (i < machineParts_) {
            scene.placements.push_back(p.placement());
            // Picking on the work: the machine out of the way.
            scene.hidden.push_back(!p.shown || pickingWork_);
        } else {
            scene.placements.push_back(mount.wcs);
            scene.hidden.push_back(i == stockPart_ && !showStock_->isChecked());
        }
        scene.highlighted.push_back(false);
    }
    geom3d::Aabb3 all;
    geom3d::Aabb3 work;
    for (std::size_t i = 0; i < parts_->size(); ++i) {
        const auto& p = (*parts_)[i];
        if (p.geometry && !scene.hidden[i]) {
            const geom3d::Aabb3 b = geom3d::transformed(p.geometry->bounds(), scene.placements[i]);
            all.extend(b);
            if (i >= machineParts_) {
                work.extend(b);
            }
        }
    }
    // Picking a box point: the box drawn around the work, its 27 points as markers to click.
    markers_ = pickingWork_ ? boxPoints() : std::vector<Vec3>{};
    markerParts_ = parts_->size();
    if (markers_.empty()) {
        scene.parts = parts_;
    } else {
        auto shown = std::make_shared<std::vector<machine::ModelPart>>(*parts_);
        const Vec3 lo = markers_.front();
        const Vec3 hi = markers_.back();
        const double half = std::clamp(0.025 * (hi - lo).norm(), 0.75, 6.0);
        const std::array<int, 3> chosen = current().mountBox;
        const int chosenIndex = chosen[0] + 3 * chosen[1] + 9 * chosen[2];
        for (std::size_t k = 0; k < markers_.size(); ++k) {
            machine::Component cube;
            cube.shape = machine::Component::Shape::Box;
            cube.min = markers_[k] - Vec3::Constant(half);
            cube.max = markers_[k] + Vec3::Constant(half);
            machine::ModelPart marker;
            marker.name = ss(tr("a point of the box"));
            marker.colour = 0x2E86DE;
            marker.geometry = std::make_shared<const geom3d::Mesh>(machine::componentMesh(cube));
            shown->push_back(std::move(marker));
            scene.placements.push_back(mount.wcs);
            scene.hidden.push_back(false);
            scene.highlighted.push_back(static_cast<int>(k) == chosenIndex);
        }
        scene.parts = shown;
        // The box's 12 edges: between corners differing along one axis.
        auto corner = [&](int x, int y, int z) {
            return mount.wcs * markers_[static_cast<std::size_t>(2 * x + 6 * y + 18 * z)];
        };
        for (int a = 0; a < 2; ++a) {
            for (int b = 0; b < 2; ++b) {
                scene.lines.push_back({corner(0, a, b), corner(1, a, b), false, 0x2E86DE});
                scene.lines.push_back({corner(a, 0, b), corner(a, 1, b), false, 0x2E86DE});
                scene.lines.push_back({corner(a, b, 0), corner(a, b, 1), false, 0x2E86DE});
            }
        }
    }
    const double length = all.isEmpty() ? 400.0 : std::max(200.0, 0.6 * all.size().norm());
    for (const machine::ModelAxis& a : model_.axes) {
        if (!pickingWork_ && a.rotary() && a.direction.norm() > 1e-9) {
            const Vec3 d = a.direction.normalized() * length;
            scene.lines.push_back({a.pivot - d, a.pivot + d, false});
        }
    }
    scene.frames = {mount.wcs};
    if (!pickingWork_ && showHandle_->isChecked()) {
        // At the mounted point, along the work's axes as mounted.
        const document::SetupPlacement shownPlacement = current();
        Transform3 handle = Transform3::Identity();
        handle.linear() = document::placementTurn(shownPlacement);
        handle.translation() = shownPlacement.target + shownPlacement.offset;
        scene.handle = handle;
    }
    view_->setMachine(scene);
    if (!fitted_) {
        // Opened: everything. Picking on the work: the work (the machine is hidden). Back from
        // it: the work with what is around it, where it is mounted.
        geom3d::Aabb3 box = all;
        if (framedOnce_ && !pickingWork_ && !work.isEmpty()) {
            const Vec3 half = (0.5 * work.size()).cwiseMax(Vec3::Constant(50.0)) * 2.5;
            box = geom3d::Aabb3();
            box.extend(work.center() - half);
            box.extend(work.center() + half);
        }
        if (box.isEmpty()) {
            view_->fitAll();
        } else {
            view_->fitBox(box);
        }
        fitted_ = true;
        framedOnce_ = true;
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
            // Its plane: the flat face it bounds square to its axis, else its axis out of the
            // part's body.
            const Vec3 axis = outOfPart(part, point, (toModel * exact->direction).normalized());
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
    } else if (const auto round = roundWallAt(part, point)) {
        // A mesh (a part imported from STL): a round face, seated across its axis at the point
        // of the axis nearest the click.
        const Vec3 axis = outOfPart(part, point, round->direction.normalized());
        p.target = round->point + (point - round->point).dot(axis) * axis;
        normal = axis;
        what = tr("the axis of a round face of '%1'").arg(on);
    } else if (const auto face = machine::faceAtPoint(part, point)) {
        // A mesh's flat face: its centre, or where the rotary axis turning it meets it.
        const Vec3 n = face->normal.normalized();
        std::string axisName;
        const auto line = machine::rotaryLineOf(model_, part.carrier, &axisName);
        const bool acrossAxis = line && std::abs(line->direction.normalized().dot(n)) > 1.0 - 1e-3;
        p.target = acrossAxis ? machine::snapOnPart(model_, part, point, machine::Snap::AxisOnFace)
                              : face->centre;
        normal = n;
        what = acrossAxis ? tr("the %1 axis on a face of '%2'").arg(qs(axisName), on)
                          : tr("the centre of a face of '%1'").arg(on);
    } else {
        p.target = machine::snapOnPart(model_, part, point, machine::Snap::Point);
        what = tr("a point of '%1'").arg(on);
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
    if (index < 0) {
        return;
    }
    const std::size_t i = static_cast<std::size_t>(index);
    if (i >= markerParts_ && i - markerParts_ < markers_.size()) {
        // A point of the box.
        const int k = static_cast<int>(i - markerParts_);
        exactPick_.reset();
        pickingWork_ = false;
        fitted_ = false; // frames the machine and the work again
        note_->setText(tr("Click a face, an edge or a point of the machine to mount the work "
                          "there."));
        chooseBoxPoint({k % 3, (k / 3) % 3, k / 9});
        return;
    }
    if (i >= parts_->size()) {
        return;
    }
    if (pickingWork_ && i >= machineParts_ && !markers_.empty()) {
        exactPick_.reset();
        note_->setText(tr("Click one of the points drawn on the box."));
        return;
    }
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
            using Kind = cad::SubShapeGeometry::Kind;
            const QString of = qs(part.name);
            p.workPointOn =
                ss(!exact                        ? tr("a point of %1").arg(of)
                   : exact->kind == Kind::Point  ? tr("a corner of %1").arg(of)
                   : exact->kind == Kind::Circle ? tr("the centre of a circle of %1").arg(of)
                   : exact->kind == Kind::Line   ? tr("the middle of an edge of %1").arg(of)
                   : exact->kind == Kind::Plane  ? tr("the centre of a face of %1").arg(of)
                   : exact->hasAxis()            ? tr("a point on the axis of %1").arg(of)
                                                 : tr("a point of %1").arg(of));
            placement_ = p;
            if (pickingWork_) {
                pickingWork_ = false; // the machine back, to mount it
                fitted_ = false;
            }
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
