// SPDX-FileCopyrightText: OxCAM contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#include "Probes.hpp"

#include "AgentLink.hpp"
#include "CuttingPresetDialog.hpp"
#include "DocumentProbe.hpp"
#include "ImportReportDialog.hpp"
#include "LatheFittingsDialog.hpp"
#include "MachineLengthBox.hpp"
#include "MachineLibraryDialog.hpp"
#include "MachinePartsImportDialog.hpp"
#include "MainWindow.hpp"
#include "OcctView.hpp"
#include "PostEditor.hpp"
#include "PostsDialog.hpp"
#include "ProjectTree.hpp"
#include "PropertyPanel.hpp"
#include "SetupPlacementPanel.hpp"
#include "SetupSheetsDialog.hpp"
#include "SimulationPanel.hpp"
#include "SketchEditor.hpp"
#include "ToolLibraryDialog.hpp"
#include "ToolProfileView.hpp"
#include "TurretPreview.hpp"
#include "Units.hpp"
#include "WorkholdingLengths.hpp"
#include "WorkholdingLibraryDialog.hpp"
#include "WorkholdingSetupDialog.hpp"
#include "WorkholdingWizard.hpp"

#include <ocam/document/PostSetup.hpp>
#include <ocam/view/ToolpathPrs.hpp>

#include <AIS_AnimationCamera.hxx>
#include <AIS_DisplayMode.hxx>
#include <AIS_ManipulatorOwner.hxx>
#include <AIS_Point.hxx>
#include <AIS_ViewCube.hxx>
#include <Bnd_Box.hxx>
#include <Graphic3d_Camera.hxx>
#include <NCollection_List.hxx>
#include <PrsDim_AngleDimension.hxx>
#include <PrsDim_DiameterDimension.hxx>
#include <PrsDim_LengthDimension.hxx>
#include <PrsDim_RadiusDimension.hxx>
#include <QAbstractButton>
#include <QApplication>
#include <QCheckBox>
#include <QComboBox>
#include <QCoreApplication>
#include <QDialog>
#include <QDir>
#include <QDoubleSpinBox>
#include <QEventLoop>
#include <QFile>
#include <QFormLayout>
#include <QGroupBox>
#include <QHeaderView>
#include <QInputDialog>
#include <QKeyEvent>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QLocalServer>
#include <QLocalSocket>
#include <QMessageBox>
#include <QMouseEvent>
#include <QPainter>
#include <QPushButton>
#include <QScrollArea>
#include <QScrollBar>
#include <QSettings>
#include <QSignalBlocker>
#include <QSlider>
#include <QSpinBox>
#include <QTabWidget>
#include <QTableWidget>
#include <QTextBrowser>
#include <QTextCursor>
#include <QThread>
#include <QTimer>
#include <QToolButton>
#include <QTreeWidget>
#include <QTreeWidgetItemIterator>
#include <StdSelect_ViewerSelector3d.hxx>
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <functional>
#include <map>
#include <numbers>
#include <type_traits>

namespace ocam::gui::test {
namespace {

std::string ss(const QString& text) {
    return text.toStdString();
}

QString rowText(const QTreeWidgetItem* item, int columns) {
    QStringList parts;
    for (int c = 0; c < columns; ++c) {
        parts << item->text(c);
    }
    return parts.join(QStringLiteral(" | "));
}

/// The native handle OCCT is given for a widget's window (as OcctView gives it).
template <typename Drawable = Aspect_Drawable> Drawable drawable(WId id) {
    if constexpr (std::is_pointer_v<Drawable>) {
        return reinterpret_cast<Drawable>(id);
    } else {
        return static_cast<Drawable>(id);
    }
}

} // namespace

QImage grabWithView(QWidget& widget, OcctView& view) {
    QImage image = widget.grab().toImage();
    const QString file = QDir::temp().filePath(
        QStringLiteral("oxcam-view-%1.png").arg(QCoreApplication::applicationPid()));
    if (OcctViewProbe(view).dumpImage(file)) {
        const QImage shown(file);
        QPainter painter(&image);
        const QPoint at = view.mapTo(&widget, QPoint(0, 0));
        painter.drawImage(QRectF(at.x(), at.y(), view.width(), view.height()), shown);
        QFile::remove(file);
    }
    return image;
}

void setLibraryFolder(const QString& key, const QString& folder) {
    QSettings settings;
    if (folder.isEmpty()) {
        settings.remove(key);
    } else {
        settings.setValue(key, folder);
    }
}

// -- AgentLink --------------------------------------------------------------------------------

QMessageBox* AgentLinkProbe::question() const {
    return l_.question_ && l_.question_->isVisible() ? l_.question_.data() : nullptr;
}

void AgentLinkProbe::answer(bool allow) {
    QMessageBox* box = question();
    if (!box) {
        return;
    }
    for (QAbstractButton* button : box->buttons()) {
        const auto role = box->buttonRole(button);
        if ((allow && role == QMessageBox::AcceptRole) ||
            (!allow && role == QMessageBox::RejectRole)) {
            button->click();
            return;
        }
    }
}

int AgentLinkProbe::connected() const {
    return static_cast<int>(l_.sessions_.size());
}

int AgentLinkProbe::closing() const {
    return static_cast<int>(l_.closing_.size());
}

bool AgentLinkProbe::listening() const {
    return l_.server_ && l_.server_->isListening();
}

bool AgentLinkProbe::indicatorShown() const {
    return !l_.indicator_->isHidden();
}

QString AgentLinkProbe::indicatorText() const {
    return l_.indicatorText_->text();
}

void AgentLinkProbe::clickDisconnect() {
    l_.disconnect_->click();
}

QString AgentLinkProbe::questionText() const {
    QMessageBox* box = question();
    return box ? box->text() + QLatin1Char('\n') + box->informativeText() : QString();
}

bool AgentLinkProbe::defaultIsDontAllow() const {
    QMessageBox* box = question();
    return box && box->defaultButton() &&
           box->buttonRole(box->defaultButton()) == QMessageBox::RejectRole;
}

bool AgentLinkProbe::escapeIsDontAllow() const {
    QMessageBox* box = question();
    auto* escape = box ? qobject_cast<QAbstractButton*>(box->escapeButton()) : nullptr;
    return escape && box->buttonRole(escape) == QMessageBox::RejectRole;
}

void AgentLinkProbe::setPromptWait(int ms) {
    l_.promptWaitMs_ = ms;
}

qintptr AgentLinkProbe::firstConnection() const {
    return l_.sessions_.empty() || !l_.sessions_.front()->socket
               ? qintptr{-1}
               : l_.sessions_.front()->socket->socketDescriptor();
}

std::string AgentLinkProbe::endpointName() const {
    return l_.name_;
}

// -- OcctView ---------------------------------------------------------------------------------

QPoint OcctViewProbe::widgetPoint(const Vec3& point) {
    v_.ensureViewer();
    int x = 0, y = 0;
    v_.view_->Convert(point.x(), point.y(), point.z(), x, y);
    const qreal ratio = v_.devicePixelRatioF();
    return QPoint(qRound(x / ratio), qRound(y / ratio));
}

Vec3 OcctViewProbe::viewDirection() const {
    if (!v_.view_) {
        return Vec3::Zero();
    }
    const gp_Dir d = v_.view_->Camera()->Direction();
    return Vec3(d.X(), d.Y(), d.Z());
}

Vec3 OcctViewProbe::viewUp() const {
    if (!v_.view_) {
        return Vec3::Zero();
    }
    const gp_Dir u = v_.view_->Camera()->Up();
    return Vec3(u.X(), u.Y(), u.Z());
}

Vec3 OcctViewProbe::viewCentre() const {
    if (!v_.view_) {
        return Vec3::Zero();
    }
    const gp_Pnt c = v_.view_->Camera()->Center();
    return Vec3(c.X(), c.Y(), c.Z());
}

double OcctViewProbe::viewScale() const {
    return v_.view_ ? v_.view_->Camera()->Scale() : 0.0;
}

double OcctViewProbe::cameraAspect() const {
    return v_.view_ ? v_.view_->Camera()->Aspect() : 0.0;
}

bool OcctViewProbe::turning() const {
    return !v_.ViewAnimation()->IsStopped();
}

QTimer& OcctViewProbe::redrawAfterResize() {
    return v_.redrawAfterResize_;
}

void OcctViewProbe::setViewCentreAndScale(const Vec3& centre, double scale) {
    v_.ensureViewer();
    v_.view_->Camera()->SetCenter(gp_Pnt(centre.x(), centre.y(), centre.z()));
    v_.view_->Camera()->SetScale(scale);
    v_.requestRedraw();
}

QString OcctViewProbe::cubeAxes() const {
    const auto* cube = dynamic_cast<const AIS_ViewCube*>(v_.viewCube_.get());
    if (!cube) {
        return {};
    }
    QStringList names;
    for (const Prs3d_DatumParts part :
         {Prs3d_DatumParts_XAxis, Prs3d_DatumParts_YAxis, Prs3d_DatumParts_ZAxis}) {
        names << QString::fromUtf8(cube->AxisLabel(part).ToCString());
    }
    return names.join(QLatin1Char(' '));
}

Mat3 OcctViewProbe::cubeAxesInView() const {
    const gp_Trsf t = v_.viewCube_->LocalTransformation();
    Mat3 m;
    for (int r = 0; r < 3; ++r) {
        for (int c = 0; c < 3; ++c) {
            m(r, c) = t.Value(r + 1, c + 1);
        }
    }
    return m;
}

bool OcctViewProbe::dumpImage(const QString& path) {
    v_.ensureViewer();
    v_.view_->Redraw();
    return v_.view_->Dump(path.toUtf8().constData());
}

bool OcctViewProbe::drawsIntoItsWindow() const {
    return !v_.window_ || v_.window_->NativeHandle() == drawable(v_.internalWinId());
}

QString OcctViewProbe::pickAt(const QPoint& position, bool toggle) {
    v_.ensureViewer();
    v_.view_->Redraw();
    const NCollection_Vec2<int> p = v_.devicePoint(QPointF(position));
    v_.context_->MoveTo(p.x(), p.y(), v_.view_, false);
    v_.context_->SelectDetected(toggle ? AIS_SelectionScheme_XOR : AIS_SelectionScheme_Replace);
    v_.context_->InitSelected();
    if (v_.emitMachinePick(v_.context_)) {
        return QStringLiteral("machine part");
    }
    if (!v_.context_->MoreSelected() || !v_.context_->HasSelectedShape()) {
        return {};
    }
    return v_.describeSelected(v_.context_);
}

int OcctViewProbe::hoverAt(const QPoint& position) {
    v_.ensureViewer();
    v_.UpdateMousePosition(v_.devicePoint(QPointF(position)), Aspect_VKeyMouse_NONE,
                           Aspect_VKeyFlags_NONE, false);
    v_.FlushViewEvents(v_.context_, v_.view_, true);
    return static_cast<int>(v_.hoverOwners_.size());
}

std::size_t OcctViewProbe::markedShapes() const {
    return v_.scene_ ? v_.scene_->markedShapesShown() : 0;
}

std::size_t OcctViewProbe::highlightedShapes() const {
    return v_.scene_ ? view::test::SceneProbe(*v_.scene_).highlightedShapes() : 0;
}

std::vector<view::HeightPlane> OcctViewProbe::heightPlanes() const {
    return v_.scene_ ? view::test::SceneProbe(*v_.scene_).heightPlanes()
                     : std::vector<view::HeightPlane>{};
}

std::size_t OcctViewProbe::heightPresentationsDisplayed() const {
    return v_.scene_ ? view::test::SceneProbe(*v_.scene_).heightPresentationsDisplayed() : 0;
}

std::vector<view::Dimension> OcctViewProbe::dimensions() const {
    return v_.scene_ ? view::test::SceneProbe(*v_.scene_).dimensions()
                     : std::vector<view::Dimension>{};
}

std::vector<std::string> OcctViewProbe::dimensionsDisplayed() const {
    return v_.scene_ ? view::test::SceneProbe(*v_.scene_).dimensionsDisplayed()
                     : std::vector<std::string>{};
}

std::optional<std::vector<view::LimitRing>> OcctViewProbe::limitRings() const {
    if (!v_.scene_) {
        return std::nullopt;
    }
    return view::test::SceneProbe(*v_.scene_).limitRings();
}

std::size_t OcctViewProbe::contourRuns() const {
    return v_.scene_ ? v_.scene_->contourRunsShown() : 0;
}

std::vector<view::ContourRunMark> OcctViewProbe::contourRunMarks() const {
    return v_.scene_ ? v_.scene_->contourRuns() : std::vector<view::ContourRunMark>{};
}

void OcctViewProbe::setLastClick(bool shift, bool second) {
    v_.lastClickShift_ = shift;
    v_.lastClickDouble_ = second;
}

bool OcctViewProbe::handleShown() const {
    return v_.scene_ && v_.scene_->hasHandle();
}

bool OcctViewProbe::dragHandleWithMouse(const QPoint& centre, bool turn, int steps, int stride) {
    v_.ensureViewer();
    v_.view_->Redraw();
    auto flush = [&] {
        v_.FlushViewEvents(v_.context_, v_.view_, true);
    };
    const AIS_ManipulatorMode want = turn ? AIS_MM_Rotation : AIS_MM_Translation;
    std::optional<QPoint> found;
    for (int r = 8; r <= 220 && !found; r += 3) {
        for (int a = 0; a < 360 && !found; a += 7) {
            const double t = a * std::numbers::pi / 180.0;
            const QPoint at(centre.x() + static_cast<int>(r * std::cos(t)),
                            centre.y() + static_cast<int>(r * std::sin(t)));
            v_.UpdateMousePosition(v_.devicePoint(QPointF(at)), Aspect_VKeyMouse_NONE,
                                   Aspect_VKeyFlags_NONE, false);
            flush();
            const auto owner = occ::down_cast<AIS_ManipulatorOwner>(v_.context_->DetectedOwner());
            if (owner && owner->Mode() == want) {
                found = at;
            }
        }
    }
    if (!found) {
        return false;
    }
    // Pressed there, moved across (square to the way to the centre: along a ring), let go.
    QPointF at(*found);
    const QPointF out = QPointF(*found - centre);
    const double len = std::max(1.0, std::hypot(out.x(), out.y()));
    const QPointF along = turn ? QPointF(-out.y() / len, out.x() / len) : QPointF(out / len);
    v_.UpdateMouseButtons(v_.devicePoint(at), Aspect_VKeyMouse_LeftButton, Aspect_VKeyFlags_NONE,
                          false);
    flush();
    for (int i = 0; i < steps; ++i) {
        at += along * stride;
        v_.UpdateMousePosition(v_.devicePoint(at), Aspect_VKeyMouse_LeftButton,
                               Aspect_VKeyFlags_NONE, false);
        flush();
        QCoreApplication::processEvents();
    }
    v_.UpdateMouseButtons(v_.devicePoint(at), Aspect_VKeyMouse_NONE, Aspect_VKeyFlags_NONE, false);
    flush();
    QCoreApplication::processEvents();
    // And the cursor moved on, over the handle made again.
    v_.UpdateMousePosition(v_.devicePoint(QPointF(centre)), Aspect_VKeyMouse_NONE,
                           Aspect_VKeyFlags_NONE, false);
    flush();
    QCoreApplication::processEvents();
    return true;
}

Vec3 OcctViewProbe::orbitUp() const {
    return v_.orbitUp();
}

void OcctViewProbe::pressLeft(const QPoint& position) {
    v_.ensureViewer();
    v_.UpdateMouseButtons(v_.devicePoint(QPointF(position)), Aspect_VKeyMouse_LeftButton,
                          Aspect_VKeyFlags_NONE, false);
    v_.FlushViewEvents(v_.context_, v_.view_, true);
}

void OcctViewProbe::moveLeft(const QPoint& position) {
    v_.UpdateMousePosition(v_.devicePoint(QPointF(position)), Aspect_VKeyMouse_LeftButton,
                           Aspect_VKeyFlags_NONE, false);
    v_.FlushViewEvents(v_.context_, v_.view_, true);
}

void OcctViewProbe::releaseLeft(const QPoint& position) {
    v_.UpdateMouseButtons(v_.devicePoint(QPointF(position)), Aspect_VKeyMouse_NONE,
                          Aspect_VKeyFlags_NONE, false);
    v_.FlushViewEvents(v_.context_, v_.view_, true);
}

Vec3 OcctViewProbe::orbitCentre() const {
    const gp_Pnt& c = v_.orbit_.centre;
    return Vec3(c.X(), c.Y(), c.Z());
}

std::optional<Vec3> OcctViewProbe::orbitMarker() const {
    if (!v_.myAnchorPointPrs1 || !v_.myAnchorPointPrs1->HasInteractiveContext()) {
        return std::nullopt;
    }
    const gp_XYZ at = v_.myAnchorPointPrs1->LocalTransformation().TranslationPart();
    return Vec3(at.X(), at.Y(), at.Z());
}

std::optional<Vec3> OcctViewProbe::surfacePoint(const QPoint& position) {
    v_.ensureViewer();
    const NCollection_Vec2<int> p = v_.devicePoint(QPointF(position));
    const occ::handle<StdSelect_ViewerSelector3d>& selector = v_.context_->MainSelector();
    selector->Pick(p.x(), p.y(), v_.view_);
    v_.ResetPreviousMoveTo();
    for (int i = 1; i <= selector->NbPicked(); ++i) {
        const occ::handle<SelectMgr_EntityOwner> owner = selector->Picked(i);
        if (owner.IsNull() || !owner->HasSelectable() ||
            !owner->Selectable()->TransformPersistence().IsNull()) {
            continue; // the view cube
        }
        const gp_Pnt at = selector->PickedPoint(i);
        return Vec3(at.X(), at.Y(), at.Z());
    }
    return std::nullopt;
}

std::optional<std::pair<Vec3, Vec3>> OcctViewProbe::shownBox() const {
    if (!v_.view_) {
        return std::nullopt;
    }
    const Bnd_Box box = v_.view_->View()->MinMaxValues(false);
    if (box.IsVoid()) {
        return std::nullopt;
    }
    double x0 = 0.0, y0 = 0.0, z0 = 0.0, x1 = 0.0, y1 = 0.0, z1 = 0.0;
    box.Get(x0, y0, z0, x1, y1, z1);
    return std::pair(Vec3(x0, y0, z0), Vec3(x1, y1, z1));
}

std::pair<Vec3, Vec3> OcctViewProbe::sightLine(const QPoint& position) {
    v_.ensureViewer();
    const NCollection_Vec2<int> p = v_.devicePoint(QPointF(position));
    double x = 0.0, y = 0.0, z = 0.0, dx = 0.0, dy = 0.0, dz = 0.0;
    v_.view_->ConvertWithProj(p.x(), p.y(), x, y, z, dx, dy, dz);
    return {Vec3(x, y, z), Vec3(dx, dy, dz).normalized()};
}

bool OcctViewProbe::simulationShown() const {
    return v_.simulating_;
}

bool OcctViewProbe::showsModel(const Uuid& id) const {
    return v_.scene_ && v_.scene_->models().contains(id);
}

bool OcctViewProbe::showsAsStock(const Uuid& id) const {
    if (!v_.scene_) {
        return false;
    }
    const auto it = v_.scene_->models().find(id);
    return it != v_.scene_->models().end() && it->second.stock;
}

bool OcctViewProbe::drawsModel(const Uuid& id) const {
    if (!v_.scene_) {
        return false;
    }
    const auto it = v_.scene_->models().find(id);
    return it != v_.scene_->models().end() && v_.context_->IsDisplayed(it->second.ais);
}

int OcctViewProbe::jawFloors(const Uuid& id) const {
    if (!drawsModel(id)) {
        return -1;
    }
    const auto& floors = v_.scene_->models().at(id).jawFloors;
    return floors ? static_cast<int>(floors->size()) : -1;
}

bool OcctViewProbe::drawsStockOverlay() const {
    return v_.scene_ && v_.scene_->stockOverlayShown();
}

bool OcctViewProbe::drawsStockOutline() const {
    return v_.scene_ && view::test::SceneProbe(*v_.scene_).stockOutlined();
}

int OcctViewProbe::toolpathsDrawn() const {
    if (!v_.context_) {
        return 0;
    }
    NCollection_List<occ::handle<AIS_InteractiveObject>> shown;
    v_.context_->DisplayedObjects(shown);
    int count = 0;
    for (const occ::handle<AIS_InteractiveObject>& object : shown) {
        count += object->IsKind(STANDARD_TYPE(view::ToolpathPrs)) ? 1 : 0;
    }
    return count;
}

// -- MainWindow -------------------------------------------------------------------------------

OcctView* MainWindowProbe::view() const {
    return w_.view_;
}

ProjectTree* MainWindowProbe::tree() const {
    return w_.tree_;
}

const document::Document* MainWindowProbe::document() const {
    return w_.doc_.get();
}

bool MainWindowProbe::toolpathsBusy() const {
    return w_.jobRunning_ || !w_.jobs_.empty();
}

std::optional<Uuid> MainWindowProbe::generatingOperation() const {
    return w_.jobRunning_ ? std::optional<Uuid>(w_.runningJob_.operationId) : std::nullopt;
}

const void* MainWindowProbe::generatingJob() const {
    // Each job gets its own cancel token, made before the last one's is released.
    return w_.jobRunning_ ? static_cast<const void*>(w_.jobCancel_.get()) : nullptr;
}

std::shared_ptr<const toolpath::Toolpath> MainWindowProbe::toolpath(const Uuid& operationId) const {
    const auto it = w_.toolpaths_.find(operationId);
    return it == w_.toolpaths_.end() ? nullptr : it->second.path;
}

int MainWindowProbe::operationState(const Uuid& operationId) const {
    return static_cast<int>(w_.toolpathState(operationId));
}

bool MainWindowProbe::simulationBusy() const {
    return w_.simPanel_->busy();
}

SimulationPanel* MainWindowProbe::simulationPanel() const {
    return w_.simPanel_;
}

bool MainWindowProbe::simulationMode() const {
    return w_.simulationMode_;
}

void MainWindowProbe::selectFirstSetup() {
    if (w_.doc_ && !w_.doc_->project().setups.empty()) {
        w_.tree_->select({Selection::Kind::Setup, w_.doc_->project().setups.front().id});
    }
}

void MainWindowProbe::selectLastSetup() {
    if (w_.doc_ && !w_.doc_->project().setups.empty()) {
        w_.tree_->select({Selection::Kind::Setup, w_.doc_->project().setups.back().id});
    }
}

void MainWindowProbe::selectOperation(int index) {
    if (w_.doc_ && !w_.doc_->project().setups.empty()) {
        const auto& ops = w_.doc_->project().setups.front().operations;
        if (!ops.empty()) {
            const auto& op = ops[static_cast<std::size_t>(
                std::clamp(index, 0, static_cast<int>(ops.size()) - 1))];
            w_.tree_->select({Selection::Kind::Operation, op.id});
        }
    }
}

void MainWindowProbe::selectSetup(const Uuid& id) {
    w_.tree_->select({Selection::Kind::Setup, id});
}

void MainWindowProbe::regenerateToolpaths(const Uuid& setupId) {
    w_.regenerateToolpaths(setupId);
}

void MainWindowProbe::selectOperationById(const Uuid& id) {
    w_.tree_->select({Selection::Kind::Operation, id});
}

void MainWindowProbe::insertSnippet(const document::Snippet& snippet) {
    w_.insertSnippet(snippet);
}

PropertyPanel* MainWindowProbe::propertyPanel() const {
    return w_.panel_;
}

void MainWindowProbe::chooseLibraryTool(const Uuid& operationId) {
    w_.chooseLibraryTool(operationId);
}

void MainWindowProbe::selectProject() {
    w_.tree_->select({Selection::Kind::Project, w_.doc_->project().id});
}

void MainWindowProbe::selectModel(const Uuid& id) {
    w_.tree_->select({Selection::Kind::Model, id});
}

bool MainWindowProbe::importInBackground(const QString& path) {
    QEventLoop loop;
    bool done = false;
    const QMetaObject::Connection finished =
        QObject::connect(&w_, &MainWindow::loadFinished, &loop, [&](bool success) {
            done = success;
            loop.quit();
        });
    QTimer::singleShot(120000, &loop, &QEventLoop::quit);
    w_.importStep(path);
    loop.exec();
    QObject::disconnect(finished);
    return done;
}

bool MainWindowProbe::holdsLock() const {
    return w_.lock_ && w_.lock_->held();
}

AgentLink& MainWindowProbe::agentLink() const {
    return *w_.agentLink_;
}

void MainWindowProbe::setSimulationMode(bool on) {
    w_.setSimulationMode(on);
}

void MainWindowProbe::renameFirstOperation(const std::string& name) {
    ::ocam::test::edit(*w_.doc_).modify("Rename operation", [&](document::Project& p) {
        p.setups.front().operations.front().name = name;
    });
}

bool MainWindowProbe::contextMenu(QMenu& menu, const Selection& selection) {
    return w_.fillContextMenu(menu, selection, QString());
}

bool MainWindowProbe::groupMenu(QMenu& menu, const QString& group) {
    return w_.fillContextMenu(menu, Selection{}, group);
}

void MainWindowProbe::modify(const std::string& label,
                             const std::function<void(document::Project&)>& change) {
    ::ocam::test::edit(*w_.doc_).modify(label, change);
}

void MainWindowProbe::saveAs(const std::filesystem::path& path) {
    w_.doc_->save(path);
}

bool MainWindowProbe::save() {
    return w_.save();
}

void MainWindowProbe::undo() {
    w_.undo_->trigger();
}

void MainWindowProbe::redo() {
    w_.redo_->trigger();
}

PostsDialog* MainWindowProbe::openPosts() {
    auto* dialog = new PostsDialog(w_.postsHooks(), &w_);
    dialog->setAttribute(Qt::WA_DeleteOnClose);
    dialog->show();
    return dialog;
}

void MainWindowProbe::setUpdates(std::optional<UpdateIdentity> identity, UpdateSystem system) {
    w_.updateIdentity_ = std::move(identity);
    w_.updateSystem_ = std::move(system);
}

void MainWindowProbe::offerRelease(const UpdateCheck::Release& release) {
    w_.offerRelease(release);
}

void MainWindowProbe::newDocument() {
    w_.setDocument(w_.newDocument());
}

SketchEditor* MainWindowProbe::newSketch() {
    w_.newSketch();
    return w_.sketching_;
}

void SketchEditorProbe::draw(const std::string& tool, const std::vector<Vec2>& clicks) {
    using T = SketchEditor::Tool;
    const T t = tool == "point"       ? T::Point
                : tool == "line"      ? T::Line
                : tool == "rectangle" ? T::Rectangle
                : tool == "circle"    ? T::Circle
                : tool == "arc"       ? T::Arc
                                      : T::Select;
    e_.setTool(t);
    for (const Vec2& at : clicks) {
        e_.move(at);
        e_.press(at, false);
        e_.release(at);
    }
    e_.setTool(T::Select);
}

void SketchEditorProbe::click(const Vec2& at, bool shift) {
    e_.move(at);
    e_.press(at, shift);
    e_.release(at);
}

void SketchEditorProbe::drag(const Vec2& from, const Vec2& to) {
    e_.move(from);
    e_.press(from, false);
    for (int i = 1; i <= 5; ++i) {
        e_.move(from + (to - from) * (i / 5.0));
    }
    e_.release(to);
}

void SketchEditorProbe::relation(sketch::ConstraintKind kind) {
    e_.addRelation(kind);
}

void SketchEditorProbe::dimension(double value, std::optional<sketch::ConstraintKind> kind) {
    e_.addDimension(kind, value);
}

void SketchEditorProbe::undo() {
    e_.undo();
}

void SketchEditorProbe::redo() {
    e_.redo();
}

const document::Sketch& SketchEditorProbe::sketch() const {
    return e_.sketch();
}

const document::SketchStatus& SketchEditorProbe::status() const {
    return e_.status();
}

QString SketchEditorProbe::statusText() const {
    return e_.statusLine_->text();
}

void SketchEditorProbe::finish(bool apply) {
    emit e_.finished(apply);
}

SetupPlacementPanel* MainWindowProbe::placeOnMachine(std::optional<Uuid> setupId) {
    return w_.startPlacement(setupId);
}

WorkholdingSetupDialog* MainWindowProbe::setUpWorkholding(std::optional<Uuid> setupId) {
    WorkholdingSetupDialog* dialog = w_.workholdingDialog(setupId);
    if (dialog) {
        dialog->show();
    }
    return dialog;
}

// -- MachineLibraryDialog ---------------------------------------------------------------------

QImage MachineLibraryDialogProbe::snapshot() {
    return d_.preview_ ? grabWithView(d_, *d_.preview_) : d_.grab().toImage();
}

void MachineLibraryDialogProbe::jogPreview(const std::string& axis, double value) {
    d_.updatePreview();
    if (const auto it = d_.jog_.find(axis); it != d_.jog_.end()) {
        // A linear axis's slider moves in steps of 1 mm or 0.01 in.
        const double step = machine::isRotaryAxis(axis) ? 1.0 : d_.jogSteps_.at(axis);
        it->second->setValue(static_cast<int>(std::lround(value / step)));
    }
    d_.updatePreview();
}

void MachineLibraryDialogProbe::showModelSection() {
    if (d_.scroll_ && d_.modelBox_) {
        d_.scroll_->ensureWidgetVisible(d_.modelBox_, 0, 0);
        d_.scroll_->verticalScrollBar()->setValue(d_.modelBox_->y());
    }
}

void MachineLibraryDialogProbe::showAxesSection() {
    if (d_.scroll_ && d_.axesBox_) {
        d_.scroll_->verticalScrollBar()->setValue(
            d_.axesBox_->mapTo(d_.scroll_->widget(), QPoint(0, 0)).y());
        d_.scroll_->horizontalScrollBar()->setValue(0);
    }
}

void MachineLibraryDialogProbe::selectPartByName(const std::string& name) {
    for (int r = 0; r < d_.parts_->rowCount(); ++r) {
        if (d_.parts_->item(r, 0) && ss(d_.parts_->item(r, 0)->text()) == name) {
            d_.selectScenePart(r);
            return;
        }
    }
    for (int r = 0; r < d_.components_->rowCount(); ++r) {
        if (d_.components_->item(r, 0) && ss(d_.components_->item(r, 0)->text()) == name) {
            d_.selectScenePart(static_cast<int>(d_.partData_.size()) + r);
            return;
        }
    }
}

std::string MachineLibraryDialogProbe::selectedPartName() const {
    const std::vector<int> rows = d_.selectedPartRows();
    if (!rows.empty() && d_.parts_->item(rows.front(), 0)) {
        return ss(d_.parts_->item(rows.front(), 0)->text());
    }
    for (const QModelIndex& index : d_.components_->selectionModel()->selectedIndexes()) {
        if (const QTableWidgetItem* item = d_.components_->item(index.row(), 0)) {
            return ss(item->text());
        }
    }
    return {};
}

std::string MachineLibraryDialogProbe::pickPreview(const QPoint& position) {
    d_.updatePreview();
    d_.parts_->clearSelection();
    d_.components_->clearSelection();
    OcctViewProbe(*d_.preview_).pickAt(position);
    d_.updatePreview(); // the picked part in the highlight colour
    return selectedPartName();
}

std::string MachineLibraryDialogProbe::pickAxisAt(const std::string& axis, const Vec3& point) {
    // The axis name is the first column's list (MachineLibraryDialog.cpp, kAxisName).
    constexpr int kAxisName = 0;
    for (int r = 0; r < d_.modelAxes_->rowCount(); ++r) {
        const auto* name = qobject_cast<const QComboBox*>(d_.modelAxes_->cellWidget(r, kAxisName));
        if (name && name->currentData().toString().toStdString() == axis) {
            d_.modelAxes_->setCurrentCell(r, kAxisName);
            break;
        }
    }
    d_.startAxisPick(MachineLibraryDialog::AxisPick::Face);
    d_.updatePreview();
    OcctViewProbe view(*d_.preview_);
    view.pickAt(view.widgetPoint(point));
    d_.updatePreview();
    return ss(d_.pickNote_->text());
}

std::string MachineLibraryDialogProbe::pickGaugeAt(const Vec3& round, const Vec3& seat) {
    d_.startGaugePick();
    d_.updatePreview();
    OcctViewProbe view(*d_.preview_);
    view.pickAt(view.widgetPoint(round));
    // The seat faces down: look from below at what is shown.
    d_.preview_->snapView(V3d_Zneg, false);
    const MachineLibraryDialog::AxisPick step = d_.axisPick_;
    d_.isolateSelected();
    d_.axisPick_ = step;
    d_.updatePreview();
    view.pickAt(view.widgetPoint(seat));
    d_.updatePreview();
    return ss(d_.pickNote_->text());
}

QSize MachineLibraryDialogProbe::previewSize() const {
    return d_.preview_->size();
}

void MachineLibraryDialogProbe::chooseStanding(const QString& up, const QString& front) {
    d_.standUp_->setCurrentIndex(std::max(0, d_.standUp_->findText(up)));
    d_.standFront_->setCurrentIndex(std::max(0, d_.standFront_->findText(front)));
}

std::string MachineLibraryDialogProbe::standingReport() {
    d_.updatePreview();
    const OcctViewProbe view(*d_.preview_);
    const Vec3 up = view.viewUp();
    const machine::Machine m = d_.editedMachine();
    const auto name = [](machine::AxisSense a) {
        return QString::fromLatin1(machine::toString(a).data(),
                                   static_cast<qsizetype>(machine::toString(a).size()));
    };
    return QStringLiteral("stands: %1 up, front %2; preview up (%3, %4, %5); cube axes right, "
                          "back, up: %6%7")
        .arg(name(m.standing().up), name(m.standing().front))
        .arg(up.x(), 0, 'f', 2)
        .arg(up.y(), 0, 'f', 2)
        .arg(up.z(), 0, 'f', 2)
        .arg(view.cubeAxes(), m.orientation ? QString() : QStringLiteral(" (as its kinematics)"))
        .toStdString();
}

std::string MachineLibraryDialogProbe::chooseUnit(const QString& unit) {
    const auto choose = [&](const QString& name) {
        d_.unitBox_->setCurrentIndex(std::max(
            0, d_.unitBox_->findText(QStringLiteral("(%1)").arg(name), Qt::MatchEndsWith)));
    };
    const auto same = [&](const machine::Machine& before) {
        machine::Machine now = d_.editedMachine();
        now.unit = before.unit; // the one thing that changes
        return now == before;
    };
    const machine::Machine before = d_.editedMachine();
    const QString other =
        unit == QStringLiteral("in") ? QStringLiteral("mm") : QStringLiteral("in");
    choose(unit);
    bool unchanged = same(before);
    choose(other);
    unchanged = unchanged && same(before);
    choose(unit);
    unchanged = unchanged && same(before);
    // The Motion Preview sliders were made again: shown once the events are handled.
    QCoreApplication::processEvents();
    const machine::Machine after = d_.editedMachine();
    QString xMax;
    for (int r = 0; r < d_.axes_->rowCount(); ++r) {
        if (d_.axes_->item(r, 0) && d_.axes_->item(r, 0)->text() == QStringLiteral("X")) {
            xMax = d_.axes_->item(r, 2)->text();
        }
    }
    return QStringLiteral("unit: %1; machine unchanged: %2; X max %3; rapid %4; gauge point %5 "
                          "%6 %7; mesh tolerance %8; axes title: %9")
        .arg(QString::fromLatin1(toString(after.unit).data()),
             unchanged ? QStringLiteral("yes") : QStringLiteral("NO"), xMax, d_.rapid_->text(),
             d_.spindlePoint_[0]->text(), d_.spindlePoint_[1]->text(), d_.spindlePoint_[2]->text(),
             d_.meshTolerance_->text(), d_.axesBox_->title())
        .toStdString();
}

std::string MachineLibraryDialogProbe::toggleContinuous(const QString& axis) {
    int row = -1;
    for (int r = 0; r < d_.axes_->rowCount(); ++r) {
        if (d_.axes_->item(r, 0) && d_.axes_->item(r, 0)->text() == axis) {
            row = r;
        }
    }
    if (row < 0) {
        return "no " + axis.toStdString() + " axis";
    }
    const auto state = [&] {
        const auto cell = [&](int column) {
            const QTableWidgetItem* item = d_.axes_->item(row, column);
            if (!item) {
                return QStringLiteral("none");
            }
            return QStringLiteral("\"%1\"%2")
                .arg(item->text(), (item->flags() & Qt::ItemIsEditable)
                                       ? QStringLiteral(" editable")
                                       : QString());
        };
        const machine::Machine m = d_.editedMachine();
        const machine::Axis* a = m.axis(axis.toStdString());
        return QStringLiteral("min %1, max %2, continuous %3")
            .arg(cell(1), cell(2),
                 a && a->continuous ? QStringLiteral("yes") : QStringLiteral("no"));
    };
    // As a click on the box does: the item's check state changes.
    const auto click = [&] {
        QTableWidgetItem* box = d_.axes_->item(row, 4);
        box->setCheckState(box->checkState() == Qt::Checked ? Qt::Unchecked : Qt::Checked);
        QCoreApplication::processEvents();
    };
    const QString before = state();
    click();
    const QString unticked = state();
    click();
    const QString ticked = state();
    return QStringLiteral("before: %1; unticked: %2; ticked: %3")
        .arg(before, unticked, ticked)
        .toStdString();
}

std::string MachineLibraryDialogProbe::addAxisInInches(const QString& axis) {
    // The Axes table's own button (the machine model has one too): beside the table.
    QPushButton* add = nullptr;
    for (QPushButton* button : d_.axes_->parentWidget()->findChildren<QPushButton*>()) {
        if (button->text() == QStringLiteral("Add axis")) {
            add = button;
        }
    }
    if (!add || !add->isEnabled()) {
        return "no Add axis button to click";
    }
    add->click();
    const int row = d_.axes_->rowCount() - 1;
    d_.axes_->item(row, 0)->setText(axis); // typed: the row takes the axis's cells
    d_.unitBox_->setCurrentIndex(
        std::max(0, d_.unitBox_->findText(QStringLiteral("(in)"), Qt::MatchEndsWith)));
    QCoreApplication::processEvents();
    const QTableWidgetItem* turns = d_.axes_->item(row, 4);
    const machine::Machine m = d_.editedMachine();
    const machine::Axis* a = m.axis(axis.toStdString());
    return QStringLiteral("%1: min \"%2\", max \"%3\", continuous box %4; saved %5 %6")
        .arg(axis, d_.axes_->item(row, 1)->text(), d_.axes_->item(row, 2)->text(),
             turns && (turns->flags() & Qt::ItemIsUserCheckable) ? QStringLiteral("yes")
                                                                 : QStringLiteral("no"),
             a ? QString::number(a->min) : QStringLiteral("none"),
             a ? QString::number(a->max) : QStringLiteral("none"))
        .toStdString();
}

// -- LatheFittingsDialog ----------------------------------------------------------------------

QImage LatheFittingsDialogProbe::snapshot() {
    return grabWithView(d_, *d_.preview_);
}

// -- WorkholdingLibraryDialog -----------------------------------------------------------------

QImage WorkholdingLibraryDialogProbe::snapshot() {
    return grabWithView(d_, *d_.preview_);
}

void WorkholdingLibraryDialogProbe::newFromParts(const std::string& name,
                                                 std::vector<document::SolidPart> parts) {
    WorkholdingLibraryDialog::Item item;
    item.package.workholding.name = name;
    d_.newFromPackage(std::move(item.package));
    d_.addParts(std::move(parts));
}

namespace {

QString listRowText(const QTreeWidgetItem* item) {
    const QTreeWidgetItem* parent = item->parent();
    return parent ? listRowText(parent) + QStringLiteral(" > ") + item->text(0) : item->text(0);
}

} // namespace

QStringList WorkholdingLibraryDialogProbe::listRows() const {
    QStringList rows;
    for (QTreeWidgetItemIterator it(d_.list_); *it; ++it) {
        rows << listRowText(*it);
    }
    return rows;
}

QString WorkholdingLibraryDialogProbe::selectedRow() const {
    const QList<QTreeWidgetItem*> selected = d_.list_->selectedItems();
    return selected.size() == 1 && selected.front() == d_.list_->currentItem()
               ? listRowText(selected.front())
               : QString();
}

bool WorkholdingLibraryDialogProbe::clickRow(const QString& row) {
    for (QTreeWidgetItemIterator it(d_.list_); *it; ++it) {
        if (listRowText(*it) != row) {
            continue;
        }
        d_.list_->scrollToItem(*it);
        QWidget* viewport = d_.list_->viewport();
        const QPointF at = QRectF(d_.list_->visualItemRect(*it)).center();
        const QPointF global = viewport->mapToGlobal(at);
        QMouseEvent press(QEvent::MouseButtonPress, at, global, Qt::LeftButton, Qt::LeftButton,
                          Qt::NoModifier);
        QApplication::sendEvent(viewport, &press);
        QMouseEvent release(QEvent::MouseButtonRelease, at, global, Qt::LeftButton, Qt::NoButton,
                            Qt::NoModifier);
        QApplication::sendEvent(viewport, &release);
        return true;
    }
    return false;
}

void WorkholdingLibraryDialogProbe::rename(const QString& name) {
    d_.name_->setText(name);
    emit d_.name_->textEdited(name);
}

void WorkholdingLibraryDialogProbe::setTrialStock(const std::optional<Vec3>& size) {
    if (size) {
        for (int k = 0; k < 3; ++k) {
            const QSignalBlocker block(d_.trialSize_[k]);
            setMm(d_.trialSize_[k], (*size)[k]);
        }
    }
    d_.trial_->setChecked(size.has_value());
    d_.updatePreview();
}

std::string WorkholdingLibraryDialogProbe::pickDatum(const std::string& partName,
                                                     cad::SubShapeType type, int index) {
    const std::vector<document::WorkholdingPart> parts = d_.editedParts();
    const auto it =
        std::find_if(parts.begin(), parts.end(),
                     [&](const document::WorkholdingPart& p) { return p.name == partName; });
    if (it == parts.end()) {
        return {};
    }
    const cad::Model* model = d_.modelOf(it->sha256);
    if (!model) {
        return {};
    }
    document::WorkholdingDatum d = document::pickedDatum("", *it, *model, type, index);
    d.name = d_.uniqueDatumName(it->name + " datum");
    const std::string name = d.name;
    d_.addDatum(d);
    return name;
}

void WorkholdingLibraryDialogProbe::jog(const std::string& member, double travel) {
    if (const auto it = d_.jog_.find(member); it != d_.jog_.end()) {
        it->second->setValue(static_cast<int>(std::round(travel * 10.0)));
    }
}

QString WorkholdingLibraryDialogProbe::issuesText() const {
    return d_.issues_->text();
}

QString WorkholdingLibraryDialogProbe::pickUp(const std::string& partName, cad::SubShapeType type,
                                              int index) {
    const std::vector<document::WorkholdingPart> parts = d_.editedParts();
    const auto it =
        std::find_if(parts.begin(), parts.end(),
                     [&](const document::WorkholdingPart& p) { return p.name == partName; });
    const cad::Model* model = it == parts.end() ? nullptr : d_.modelOf(it->sha256);
    if (!model) {
        return WorkholdingLibraryDialog::tr("No part '%1'.").arg(QString::fromStdString(partName));
    }
    const QString note = d_.applyUpPick(*it, *model, type, index, false);
    d_.pickNote_->setText(note);
    return note;
}

QString WorkholdingLibraryDialogProbe::upWarningText() const {
    return d_.seatUp_ ? d_.upWarning_->text() : QString();
}

QTableWidget* WorkholdingLibraryDialogProbe::membersTable() const {
    return d_.members_;
}

QTableWidget* WorkholdingLibraryDialogProbe::holdingsTable() const {
    return d_.holdings_;
}

QString WorkholdingLibraryDialogProbe::openingText() const {
    return d_.openingValue_->text();
}

void WorkholdingLibraryDialogProbe::setType(document::FixtureType type) {
    d_.type_->setCurrentIndex(d_.type_->findData(static_cast<int>(type)));
}

QString WorkholdingLibraryDialogProbe::typeNote() const {
    return d_.typeNote_->text();
}

QStringList WorkholdingLibraryDialogProbe::shownSections() const {
    QStringList out;
    for (const QGroupBox* box : {d_.holdsBox_, d_.sizeBox_, d_.pinsBox_, d_.machineBox_}) {
        if (box->isVisible()) {
            out << box->title();
        }
    }
    return out;
}

bool WorkholdingLibraryDialogProbe::gripDepthShown() const {
    return d_.gripDepth_->isVisible();
}

bool WorkholdingLibraryDialogProbe::canSave() const {
    return d_.save_->isEnabled();
}

void WorkholdingLibraryDialogProbe::discard() {
    d_.dirty_ = false;
}

QStringList WorkholdingLibraryDialogProbe::roleLabels() const {
    QStringList out;
    for (const auto& row : d_.roles_) {
        if (row.column >= 0 && row.row->isVisible()) {
            out << row.label->text();
        }
    }
    return out;
}

QString WorkholdingLibraryDialogProbe::pickRole(const QString& label, const std::string& partName,
                                                cad::SubShapeType type, int index) {
    const auto row = std::find_if(d_.roles_.begin(), d_.roles_.end(),
                                  [&](const auto& r) { return r.label->text() == label; });
    const std::vector<document::WorkholdingPart> parts = d_.editedParts();
    const auto part =
        std::find_if(parts.begin(), parts.end(),
                     [&](const document::WorkholdingPart& p) { return p.name == partName; });
    const cad::Model* model = part == parts.end() ? nullptr : d_.modelOf(part->sha256);
    if (row == d_.roles_.end() || !model) {
        return {};
    }
    row->pick->click();
    const QString note = d_.pickedForRole(*part, *model, type, index);
    d_.pickNote_->setText(note);
    return note;
}

QString WorkholdingLibraryDialogProbe::pickPin(const std::string& partName, cad::SubShapeType type,
                                               int index) {
    const std::vector<document::WorkholdingPart> parts = d_.editedParts();
    const auto part =
        std::find_if(parts.begin(), parts.end(),
                     [&](const document::WorkholdingPart& p) { return p.name == partName; });
    if (part == parts.end()) {
        return {};
    }
    if (!d_.pickPins_->isChecked()) {
        d_.pickPins_->click();
    }
    const QString note = d_.pickedPin(*part, type, index);
    d_.pickNote_->setText(note);
    return note;
}

QString WorkholdingLibraryDialogProbe::asReadText() const {
    return d_.asRead_->text();
}

QString WorkholdingLibraryDialogProbe::resultText() const {
    return d_.result_->text();
}

// -- WorkholdingWizard ------------------------------------------------------------------------

bool WorkholdingWizardProbe::clickPart(const std::string& partName) {
    const document::WorkholdingPart* part = d_.partByName(partName);
    if (!part ||
        d_.steps_[static_cast<std::size_t>(d_.current_)].ask != WorkholdingWizard::Ask::Parts) {
        return false;
    }
    d_.answerPart(*part);
    return true;
}

bool WorkholdingWizardProbe::clickShape(const std::string& partName, cad::SubShapeType type,
                                        int index) {
    using Ask = WorkholdingWizard::Ask;
    const document::WorkholdingPart* part = d_.partByName(partName);
    const Ask ask = d_.steps_[static_cast<std::size_t>(d_.current_)].ask;
    if (!part || (ask != Ask::Face && ask != Ask::Edge)) {
        return false;
    }
    d_.answerShape(*part, type, index);
    return d_.answered(d_.steps_[static_cast<std::size_t>(d_.current_)]);
}

bool WorkholdingWizardProbe::removePart(const std::string& partName) {
    const document::WorkholdingPart* part = d_.partByName(partName);
    if (!part || d_.start_.workholding.parts.size() < 2) {
        return false;
    }
    d_.removeParts({part->id});
    return true;
}

bool WorkholdingWizardProbe::mergeParts(const std::vector<std::string>& partNames) {
    std::vector<Uuid> ids;
    for (const std::string& name : partNames) {
        const document::WorkholdingPart* part = d_.partByName(name);
        if (!part) {
            return false;
        }
        ids.push_back(part->id);
    }
    const std::size_t before = d_.start_.workholding.parts.size();
    d_.mergeParts(ids);
    return d_.start_.workholding.parts.size() + ids.size() - 1 == before;
}

std::vector<std::string> WorkholdingWizardProbe::partNames() const {
    std::vector<std::string> out;
    for (const document::WorkholdingPart& p : d_.start_.workholding.parts) {
        out.push_back(p.name);
    }
    return out;
}

const cad::Model* WorkholdingWizardProbe::partModel(const std::string& partName) const {
    const document::WorkholdingPart* part = d_.partByName(partName);
    return part ? d_.modelOf(*part) : nullptr;
}

void WorkholdingWizardProbe::setTrialStock(const std::optional<Vec3>& size) {
    if (size) {
        for (int k = 0; k < 3; ++k) {
            const QSignalBlocker block(d_.trialSize_[k]);
            setMm(d_.trialSize_[k], (*size)[k]);
        }
    }
    d_.trial_->setChecked(size.has_value()); // rebuilds
    d_.rebuild();
}

QString WorkholdingWizardProbe::stepTitle() const {
    return d_.steps_[static_cast<std::size_t>(d_.current_)].title;
}

QString WorkholdingWizardProbe::problemText() const {
    return d_.problem_->text();
}

QDoubleSpinBox* WorkholdingWizardProbe::largestOpening() const {
    return d_.maxOpening_;
}

QDoubleSpinBox* WorkholdingWizardProbe::gripDepth() const {
    return d_.gripDepth_;
}

QDoubleSpinBox* WorkholdingWizardProbe::tenonDepth() const {
    return d_.tenonDepth_;
}

QString WorkholdingWizardProbe::openingText() const {
    return d_.openingValue_->text();
}

QImage WorkholdingWizardProbe::snapshot() {
    return grabWithView(d_, *d_.view_);
}

// -- WorkholdingSetupDialog -------------------------------------------------------------------

QStringList WorkholdingSetupDialogProbe::holdingRows() const {
    QStringList out;
    for (int i = 0; i < d_.holdings_->topLevelItemCount(); ++i) {
        out << rowText(d_.holdings_->topLevelItem(i), 3);
    }
    return out;
}

QStringList WorkholdingSetupDialogProbe::jawRows() const {
    QStringList out;
    if (!d_.jawsBox_->isHidden()) {
        for (int i = 0; i < d_.jaws_->topLevelItemCount(); ++i) {
            out << rowText(d_.jaws_->topLevelItem(i), 3);
        }
    }
    return out;
}

QStringList WorkholdingSetupDialogProbe::copyRows() const {
    QStringList out;
    for (int i = 0; i < d_.copies_->topLevelItemCount(); ++i) {
        out << rowText(d_.copies_->topLevelItem(i), 3);
    }
    return out;
}

bool WorkholdingSetupDialogProbe::chooseHolding(const QString& name) {
    for (int i = 0; i < d_.holdings_->topLevelItemCount(); ++i) {
        if (d_.holdings_->topLevelItem(i)->text(0) == name) {
            d_.holdings_->setCurrentItem(d_.holdings_->topLevelItem(i));
            return true;
        }
    }
    return false;
}

bool WorkholdingSetupDialogProbe::chooseJaws(const QString& name) {
    for (int i = 0; i < d_.jaws_->topLevelItemCount(); ++i) {
        if (d_.jaws_->topLevelItem(i)->text(0) == name) {
            d_.jaws_->setCurrentItem(d_.jaws_->topLevelItem(i));
            return true;
        }
    }
    return false;
}

QString WorkholdingSetupDialogProbe::problemText() const {
    return d_.problem_->text();
}

OcctView& WorkholdingSetupDialogProbe::preview() {
    return *d_.preview_;
}

std::optional<int> WorkholdingSetupDialogProbe::refusedStop() const {
    return d_.refusedStop_;
}

const std::vector<document::SoftJawReliefRow>& WorkholdingSetupDialogProbe::reliefs() const {
    for (int k = 0; k < 6000 && !d_.reliefWork_.empty(); ++k) {
        QThread::msleep(10);
        QApplication::processEvents();
    }
    return d_.reliefRows_;
}

std::vector<document::SoftJawReliefRow>
WorkholdingSetupDialogProbe::reliefsAfterEdit(const std::vector<document::SoftJawReliefRow>& rows,
                                              const std::function<void()>& edit) {
    const auto mouse = [&](QEvent::Type type, Qt::MouseButtons down) {
        const QPointF at(1, 1);
        QMouseEvent event(type, at, d_.mapToGlobal(at), Qt::LeftButton, down, Qt::NoModifier);
        QApplication::sendEvent(&d_, &event);
    };
    mouse(QEvent::MouseButtonPress, Qt::LeftButton);
    d_.reliefsFound(rows);
    edit();
    mouse(QEvent::MouseButtonRelease, Qt::NoButton);
    d_.showReliefs();
    return d_.reliefRows_;
}

bool WorkholdingSetupDialogProbe::removeRelief(int row) {
    auto* remove =
        qobject_cast<QToolButton*>(d_.reliefs_->itemWidget(d_.reliefs_->topLevelItem(row), 3));
    if (remove) {
        remove->click();
    }
    return remove != nullptr;
}

QImage WorkholdingSetupDialogProbe::snapshot() {
    return grabWithView(d_, *d_.preview_);
}

// -- SetupPlacementPanel ----------------------------------------------------------------------

std::string SetupPlacementPanelProbe::clickMachine(const Vec3& pointAtZero) {
    p_.updateScene();
    OcctViewProbe view(*p_.view_);
    view.pickAt(view.widgetPoint(pointAtZero));
    return ss(p_.note_->text());
}

std::string SetupPlacementPanelProbe::clickWork(const Vec3& pointWcs) {
    p_.updateScene();
    p_.frame(true); // as a user zooms in on a small part
    const machine::WorkMount mount = document::workMount(p_.placedSetup(), p_.machine_);
    OcctViewProbe view(*p_.view_);
    view.pickAt(view.widgetPoint(mount.wcs * pointWcs));
    p_.frame(false);
    return ss(p_.note_->text());
}

std::string SetupPlacementPanelProbe::pickStockBoxPoint(int k) {
    p_.mountPoint_->setCurrentIndex(
        p_.mountPoint_->findData(static_cast<int>(document::MountPoint::StockBox)));
    p_.updateScene();
    const bool hidden = p_.pickingWork_;
    const std::size_t drawn = p_.markers_.size();
    if (k < 0 || static_cast<std::size_t>(k) >= drawn) {
        return "no such box point (" + std::to_string(drawn) + " drawn)";
    }
    const machine::WorkMount mount = document::workMount(p_.placedSetup(), p_.machine_);
    p_.frame(true);
    OcctViewProbe view(*p_.view_);
    view.pickAt(view.widgetPoint(mount.wcs * p_.markers_[static_cast<std::size_t>(k)]));
    const auto b = p_.current().mountBox;
    return std::string("machine hidden: ") + (hidden ? "yes" : "no") + ", " +
           std::to_string(drawn) + " points drawn, chosen (" + std::to_string(b[0]) + ", " +
           std::to_string(b[1]) + ", " + std::to_string(b[2]) +
           "), machine back: " + (p_.pickingWork_ ? "no" : "yes");
}

std::string SetupPlacementPanelProbe::dragHandle() {
    p_.updateScene();
    const bool shown = OcctViewProbe(*p_.view_).handleShown();
    const document::SetupPlacement before = p_.current();
    const Vec3 at = before.target + before.offset;
    const Vec3 up = document::placementTurn(before) * Vec3::UnitZ();
    const Transform3 move(Eigen::Translation3d(Vec3(10, 0, 0) + at) *
                          Eigen::AngleAxisd(33.0 * std::numbers::pi / 180.0, up) *
                          Eigen::Translation3d(-at));
    p_.handleDragged(move, false);
    p_.handleDragged(move, true);
    const document::SetupPlacement after = p_.current();
    char text[160];
    std::snprintf(text, sizeof text, "handle shown: %s, turned %.1f deg, moved %.1f mm",
                  shown ? "yes" : "no", after.rotation.z() - before.rotation.z(),
                  after.offset.x() - before.offset.x());
    return text;
}

std::string SetupPlacementPanelProbe::dragHandleWithMouse(bool turn) {
    p_.updateScene();
    const document::SetupPlacement before = p_.current();
    OcctViewProbe view(*p_.view_);
    const QPoint centre = view.widgetPoint(before.target + before.offset);
    if (!view.dragHandleWithMouse(centre, turn)) {
        return turn ? "no ring of the handle found" : "no arrow of the handle found";
    }
    // Again, on the handle where the first drag left it.
    const document::SetupPlacement between = p_.current();
    if (!view.dragHandleWithMouse(view.widgetPoint(between.target + between.offset), turn)) {
        return "the handle is gone after a drag";
    }
    const document::SetupPlacement after = p_.current();
    const bool turned = (after.rotation - before.rotation).norm() > 1e-9;
    const bool moved = (after.offset - before.offset).norm() > 1e-9;
    return std::string("dragged, ") + (turned ? "turned" : "not turned") + ", " +
           (moved ? "moved" : "not moved") +
           ", handle shown: " + (view.handleShown() ? "yes" : "no");
}

std::string SetupPlacementPanelProbe::turnAndShift() const {
    const document::SetupPlacement p = p_.current();
    char text[96];
    std::snprintf(text, sizeof text, "rotation %.1f deg, offset %.1f mm", p.rotation.z() + 0.0,
                  p.offset.x() + 0.0);
    return text;
}

std::string SetupPlacementPanelProbe::statusText() const {
    const machine::WorkMount mount = document::workMount(p_.placedSetup(), p_.machine_);
    const Vec3 o = mount.wcs.translation();
    auto c = [](double x) {
        return std::abs(x) < 5e-4 ? 0.0 : x;
    };
    return ss(
        QStringLiteral("On %1. %2 The WCS origin is at (%3, %4, %5 mm), carried by %6.")
            .arg(p_.mountedOn_->text(), p_.problem_->text())
            .arg(c(o.x()), 0, 'f', 3)
            .arg(c(o.y()), 0, 'f', 3)
            .arg(c(o.z()), 0, 'f', 3)
            .arg(mount.carrier.empty()
                     ? QStringLiteral("the machine base")
                     : QStringLiteral("the %1 axis").arg(QString::fromStdString(mount.carrier))));
}

QImage SetupPlacementPanelProbe::snapshot() {
    return grabWithView(*p_.window(), *p_.view_);
}

UnitSpinBox* SetupPlacementPanelProbe::offsetField(int axis) const {
    return p_.offset_[static_cast<std::size_t>(axis)];
}

// -- MachinePartsImportDialog -----------------------------------------------------------------

void MachinePartsImportDialogProbe::setLevel(int level) {
    d_.level_->setCurrentIndex(std::max(0, d_.level_->findData(level)));
    d_.applyLevel();
}

// -- TurretPreview ----------------------------------------------------------------------------

OcctView* TurretPreviewProbe::view() const {
    return d_.view_;
}

int TurretPreviewProbe::station() const {
    return d_.station_;
}

void TurretPreviewProbe::setAtWork(bool atWork) {
    d_.atBox_->setCurrentIndex(atWork ? 0 : 1);
}

QString TurretPreviewProbe::note() const {
    return d_.note_->text();
}

std::vector<std::string> TurretPreviewProbe::highlightedParts() const {
    std::vector<std::string> out;
    for (std::size_t i = 0; d_.parts_ && i < d_.parts_->size(); ++i) {
        if (d_.highlighted(i)) {
            out.push_back((*d_.parts_)[i].name);
        }
    }
    return out;
}

std::vector<std::string> TurretPreviewProbe::shownParts() const {
    std::vector<std::string> out;
    for (std::size_t i = 0; d_.parts_ && i < d_.parts_->size(); ++i) {
        if (d_.drawn(i)) {
            out.push_back((*d_.parts_)[i].name);
        }
    }
    return out;
}

std::vector<std::pair<std::string, std::uint32_t>> TurretPreviewProbe::partColours() const {
    std::vector<std::pair<std::string, std::uint32_t>> out;
    for (std::size_t i = 0; d_.parts_ && i < d_.parts_->size(); ++i) {
        out.emplace_back((*d_.parts_)[i].name, (*d_.parts_)[i].colour);
    }
    return out;
}

const machine::AxisPosition& TurretPreviewProbe::position() const {
    return d_.position_;
}

std::optional<Vec3> TurretPreviewProbe::tipNow() const {
    const auto it = d_.held_.find(d_.station_);
    if (!d_.machine_ || it == d_.held_.end() || it->second.tool.empty()) {
        return std::nullopt;
    }
    // The tip goes with the slides, as latheAxes moves it.
    machine::AxisPosition slides;
    slides.linear = d_.position_.linear;
    const machine::MachineModel& model = d_.model_;
    const Vec3 moved =
        machine::poseAt(model, slides).carried(model, model.spindleCarrier).translation();
    const Vec3 still = machine::poseAt(model, machine::AxisPosition{})
                           .carried(model, model.spindleCarrier)
                           .translation();
    return Vec3(it->second.tip + moved - still);
}

std::optional<Vec3> TurretPreviewProbe::workPoint() const {
    const auto it = d_.held_.find(d_.station_);
    const std::optional<Vec3>& at =
        it != d_.held_.end() && !it->second.across ? d_.workCentre_ : d_.workEdge_;
    if (!d_.machine_ || !at) {
        return std::nullopt;
    }
    return Vec3(machine::poseAt(d_.model_, d_.position_).carried(d_.model_, d_.mount_.carrier) *
                d_.mount_.wcs * *at);
}

// -- SimulationPanel --------------------------------------------------------------------------

void SimulationPanelProbe::play() {
    if (!d_.playTimer_->isActive()) {
        d_.togglePlay();
    }
}

void SimulationPanelProbe::pause() {
    if (d_.playTimer_->isActive()) {
        d_.togglePlay();
    }
}

bool SimulationPanelProbe::playing() const {
    return d_.playTimer_->isActive();
}

std::pair<int, std::size_t> SimulationPanelProbe::position() const {
    return {d_.opCombo_->currentIndex(),
            static_cast<std::size_t>(std::max(0, d_.slider_->value()))};
}

bool SimulationPanelProbe::atEnd() const {
    const int last = d_.opCombo_->count() - 1;
    return d_.opCombo_->currentIndex() == last &&
           static_cast<std::size_t>(std::max(0, d_.slider_->value())) >= d_.movesOf(last);
}

std::vector<int> SimulationPanelProbe::selectedCollisionRows() const {
    std::vector<int> rows;
    for (const QModelIndex& index : d_.collisions_->selectionModel()->selectedIndexes()) {
        rows.push_back(index.row());
    }
    std::sort(rows.begin(), rows.end());
    return rows;
}

int SimulationPanelProbe::frameCount() const {
    return d_.frameCount_;
}

void SimulationPanelProbe::resetFrameCount() {
    d_.frameCount_ = 0;
}

void SimulationPanelProbe::setTrailLengthMm(double mm) {
    d_.trailLength_->setValue(mm / (d_.unit_ == LengthUnit::Inch ? 25.4 : 1.0));
}

void SimulationPanelProbe::setResolutionMm(double mm) {
    d_.resolutionMm_ = mm;
    {
        const QSignalBlocker block(d_.resolution_);
        d_.resolution_->setValue(mm / (d_.unit_ == LengthUnit::Inch ? 25.4 : 1.0));
    }
    d_.resolutionChanged(); // as the field does: the stock is worked out again at it
}

double SimulationPanelProbe::simulationProgress() const {
    if (d_.simRunning_ && d_.simProgress_) {
        return d_.simProgress_->fraction.load();
    }
    return d_.prepareRunning_ && d_.prepareProgress_ ? d_.prepareProgress_->fraction.load() : 0.0;
}

bool SimulationPanelProbe::simulating() const {
    return d_.simRunning_;
}

bool SimulationPanelProbe::computingStock() const {
    return d_.simRunning_ || d_.computingInBackground() || !d_.prepareWaiting_.empty();
}

bool SimulationPanelProbe::backgroundRunning() const {
    return d_.prepareRunning_;
}

std::optional<Uuid> SimulationPanelProbe::backgroundSetup() const {
    return d_.prepareRunning_ ? std::optional<Uuid>(d_.prepareSetup_) : std::nullopt;
}

std::size_t SimulationPanelProbe::operationsReady(const Uuid& setupId) const {
    auto doc = d_.snapshot_ ? d_.snapshot_() : nullptr;
    const document::Setup* setup = doc ? doc->project().findSetup(setupId) : nullptr;
    if (!setup) {
        return 0;
    }
    const std::vector<std::string> keys = document::stockInputKeys(*doc, *setup, d_.baseOptions());
    // The leading operations of a simulation whose stock is what the document gives.
    const auto ready = [&](const document::SetupSimulation& s) {
        std::size_t n = 0;
        if (s.setupId != setupId || keys.empty() || s.initialKey != keys.front()) {
            return n;
        }
        while (n < s.operations.size() && n + 1 < keys.size() &&
               s.operations[n].inputKey == keys[n + 1]) {
            ++n;
        }
        return n;
    };
    std::size_t best = 0;
    for (const auto& r : d_.recent_) {
        best = std::max(best, ready(*r.sim));
    }
    if (const auto it = d_.partials_.find(setupId); it != d_.partials_.end() && it->second) {
        best = std::max(best, ready(*it->second));
    }
    return best;
}

std::optional<Uuid> SimulationPanelProbe::previewReady() const {
    return d_.previewAt_ ? d_.previewOperation_ : std::nullopt;
}

QString SimulationPanelProbe::busyText() const {
    return d_.previewBusyText_;
}

bool SimulationPanelProbe::suppressed() const {
    return d_.suppressed_;
}

std::optional<Uuid> SimulationPanelProbe::previewShown() const {
    return d_.viewFrame_ == SimulationPanel::ViewFrame::Preview ? d_.viewOperation_ : std::nullopt;
}

bool SimulationPanelProbe::playbackShown() const {
    return d_.viewFrame_ == SimulationPanel::ViewFrame::Playback;
}

void SimulationPanelProbe::setMachineFixed(bool fixed) {
    {
        const QSignalBlocker block(d_.machineFixed_);
        d_.machineFixed_->setChecked(fixed);
    }
    d_.requestFrame();
}

void SimulationPanelProbe::setMachineShown(bool shown) {
    d_.showMachine_->setChecked(shown);
}

void SimulationPanelProbe::setStopOnCollision(bool on) {
    const QSignalBlocker block(d_.stopOnCollision_);
    d_.stopOnCollision_->setChecked(on);
}

void SimulationPanelProbe::setFastestSpeed() {
    const QSignalBlocker block(d_.speedCombo_);
    d_.speedCombo_->setCurrentIndex(d_.speedCombo_->count() - 1);
}

std::string SimulationPanelProbe::stopText() const {
    return d_.stopLabel_->isHidden() ? std::string() : d_.stopLabel_->text().toStdString();
}

std::map<std::pair<int, std::size_t>, std::size_t>
SimulationPanelProbe::collisionPositions() const {
    std::map<std::pair<int, std::size_t>, std::size_t> at;
    if (!d_.sim_) {
        return {};
    }
    for (std::size_t i = 0; i < d_.sim_->operations.size(); ++i) {
        const auto& op = d_.sim_->operations[i];
        const auto add = [&](const auto& c) {
            ++at[{static_cast<int>(i), c.during.empty()
                                           ? std::min(c.firstMove + 1, op.toolpath.moves.size())
                                           : std::size_t{0}}];
        };
        for (const auto& c : op.collisions) {
            add(c);
        }
        for (const auto& c : op.machineCollisions) {
            add(c);
        }
        for (const auto& c : op.fixtureCollisions) {
            add(c);
        }
    }
    return at;
}

SimulationPanelProbe::Shown SimulationPanelProbe::shown() const {
    Shown out;
    if (!d_.sim_ || d_.sim_->operations.empty()) {
        return out;
    }
    const SimulationPanel::Position at =
        d_.playTimer_->isActive() ? d_.playAt_ : d_.shownPosition();
    out.op = at.op;
    out.move = at.move;
    out.fraction = at.fraction;
    out.between = at.between;
    if (const auto tool = d_.toolAt(at)) {
        for (std::size_t k = 0; k < d_.sim_->operations.size(); ++k) {
            if (d_.sim_->operations[k].tool == tool) {
                out.toolOp = static_cast<int>(k);
                break;
            }
        }
    }
    out.label = d_.moveLabel_->text().toStdString();
    return out;
}

std::size_t SimulationPanelProbe::moves(int op) const {
    return d_.movesOf(op);
}

void SimulationPanelProbe::setSpeed(double speed) {
    int best = 0;
    for (int i = 1; i < d_.speedCombo_->count(); ++i) {
        if (std::abs(d_.speedCombo_->itemData(i).toDouble() - speed) <
            std::abs(d_.speedCombo_->itemData(best).toDouble() - speed)) {
            best = i;
        }
    }
    const QSignalBlocker block(d_.speedCombo_);
    d_.speedCombo_->setCurrentIndex(best);
}

bool SimulationPanelProbe::hasSimulation() const {
    return static_cast<bool>(d_.sim_);
}

void SimulationPanelProbe::setMachinePartShown(const std::string& name, bool shown) {
    if (!d_.sim_ || !d_.sim_->machine) {
        return;
    }
    d_.partShown_[d_.sim_->machine->id][name] = shown;
    d_.rebuildPartList();
    d_.requestFrame();
}

SimulationPanelProbe::Between SimulationPanelProbe::showBetween(double seconds) {
    Between out;
    const int op = d_.opCombo_->currentIndex();
    if (!d_.sim_ || op < 0) {
        return out;
    }
    out.duration = d_.betweenDuration(op);
    SimulationPanel::Position at{op, 0, 0.0, std::clamp(seconds, 0.0, out.duration)};
    out.tip = d_.toolPose(at).first;
    d_.millBetween(at, &out.oldTool);
    QString axes;
    d_.machineAt(at, &axes);
    out.axes = axes.toStdString();
    d_.requestFrame(at);
    return out;
}

// -- CuttingPresetDialog ----------------------------------------------------------------------

Uuid CuttingPresetDialogProbe::currentPresetId() const {
    const tooling::CuttingPreset* preset = d_.current();
    return preset ? preset->id : Uuid();
}

void CuttingPresetDialogProbe::setCuttingSpeed(double value) {
    d_.surfaceSpeed_->setValue(value);
}

// -- ToolLibraryDialog ------------------------------------------------------------------------

void ToolLibraryDialogProbe::showHolderTab() {
    d_.lists_->setCurrentIndex(1);
}

QComboBox* ToolLibraryDialogProbe::typeFilter() const {
    return d_.filterType_;
}

QComboBox* ToolLibraryDialogProbe::typeField() const {
    return d_.type_;
}

const tooling::Tool* ToolLibraryDialogProbe::currentTool() const {
    return d_.currentTool();
}

QMenu* ToolLibraryDialogProbe::newToolMenu() const {
    for (const QPushButton* button : d_.findChildren<QPushButton*>()) {
        if (button->text() == ToolLibraryDialog::tr("New Tool")) {
            return button->menu();
        }
    }
    return nullptr;
}

ToolProfileView& ToolLibraryDialogProbe::preview() {
    return *d_.preview_;
}

QStringList ToolLibraryDialogProbe::holderChoices() const {
    QStringList texts;
    for (int i = 0; i < d_.holder_->count(); ++i) {
        if (!d_.holder_->itemText(i).isEmpty()) { // a separator has none
            texts << d_.holder_->itemText(i);
        }
    }
    return texts;
}

bool ToolLibraryDialogProbe::pickHolderChoice(const QString& text) {
    const int index = d_.holder_->findText(text);
    if (index < 0) {
        return false;
    }
    d_.holder_->setCurrentIndex(index);
    return true;
}

bool ToolLibraryDialogProbe::selectHoldersNamed(const QStringList& names) {
    d_.holderTable_->clearSelection();
    for (const QString& name : names) {
        int row = -1;
        for (int i = 0; i < static_cast<int>(d_.lib_.holders.size()); ++i) {
            if (QString::fromStdString(d_.lib_.holders[static_cast<std::size_t>(i)].name) == name) {
                row = i;
                break;
            }
        }
        if (row < 0 || row >= d_.holderTable_->rowCount()) {
            return false;
        }
        d_.holderTable_->selectionModel()->select(d_.holderTable_->model()->index(row, 0),
                                                  QItemSelectionModel::Select |
                                                      QItemSelectionModel::Rows);
    }
    return true;
}

QPushButton* ToolLibraryDialogProbe::copyHoldersButton() const {
    return d_.copyHoldersToProject_;
}

void ToolLibraryDialogProbe::setHolderSearch(const QString& text) {
    d_.holderFilterText_->setText(text);
}

QStringList ToolLibraryDialogProbe::shownHolderNames() const {
    QStringList names;
    for (int r = 0; r < d_.holderTable_->rowCount(); ++r) {
        if (!d_.holderTable_->isRowHidden(r)) {
            names << d_.holderTable_->item(r, 0)->text();
        }
    }
    return names;
}

QStringList ToolLibraryDialogProbe::holderNames() const {
    QStringList names;
    for (const tooling::Holder& h : d_.lib_.holders) {
        names << QString::fromStdString(h.name);
    }
    return names;
}

QString ToolLibraryDialogProbe::currentHolderName() const {
    const tooling::Holder* h = d_.currentHolder();
    return h ? QString::fromStdString(h->name) : QString();
}

void ToolLibraryDialogProbe::addMillingHolder() {
    d_.addHolder();
}

void ToolLibraryDialogProbe::deleteSelectedHolders() {
    d_.deleteHolders();
}

void ToolLibraryDialogProbe::duplicateCurrentHolder() {
    d_.duplicateHolder();
}

QStringList ToolLibraryDialogProbe::selectedHolderNames() const {
    QStringList names;
    for (const tooling::Holder& h : d_.selectedHolders()) {
        names << QString::fromStdString(h.name);
    }
    return names;
}

std::vector<int> ToolProfileViewProbe::highlighted() const {
    return v_.highlighted_;
}

double ToolProfileViewProbe::gauge() const {
    return v_.gauge_;
}

QImage ToolProfileViewProbe::render() const {
    return v_.grab().toImage();
}

QPoint ToolProfileViewProbe::widgetPoint(const Vec2& point) const {
    return v_.toWidget_.map(QPointF(point.x(), point.y() + v_.holderBase_)).toPoint();
}

void ToolProfileViewProbe::click(const QPoint& at) {
    QMouseEvent press(QEvent::MouseButtonPress, QPointF(at), v_.mapToGlobal(QPointF(at)),
                      Qt::LeftButton, Qt::LeftButton, Qt::NoModifier);
    QCoreApplication::sendEvent(&v_, &press);
}

bool ToolLibraryDialogProbe::selectToolNumber(int number) {
    for (int i = 0; i < static_cast<int>(d_.lib_.tools.size()); ++i) {
        const int row = d_.rowOfTool(i);
        if (d_.lib_.tools[static_cast<std::size_t>(i)].number == number && row >= 0 &&
            !d_.table_->isRowHidden(row)) {
            d_.selectTool(i);
            return true;
        }
    }
    return false;
}

QStringList ToolLibraryDialogProbe::toolLines() const {
    QStringList lines;
    for (int r = 0; r < d_.table_->rowCount(); ++r) {
        if (!d_.table_->isRowHidden(r)) {
            lines << QStringLiteral("T%1  %2").arg(d_.table_->item(r, 0)->text(),
                                                   d_.table_->item(r, 1)->text());
        }
    }
    return lines;
}

bool ToolLibraryDialogProbe::highlightPreset(int row) {
    const tooling::Tool* t = d_.currentTool();
    if (!t || row < 0 || row >= static_cast<int>(t->presets.size()) ||
        row >= d_.presets_->count()) {
        return false;
    }
    d_.presets_->setCurrentRow(row, QItemSelectionModel::ClearAndSelect);
    return true;
}

bool ToolLibraryDialogProbe::currentToolInSight() const {
    const QTableWidgetItem* cell = d_.table_->item(d_.rowOfTool(d_.current_), 0);
    return cell && cell->isSelected() && !d_.table_->isRowHidden(cell->row()) &&
           d_.table_->viewport()->rect().contains(d_.table_->visualItemRect(cell));
}

QString ToolLibraryDialogProbe::currentToolName() const {
    const tooling::Tool* t = d_.currentTool();
    return t ? QString::fromStdString(t->name) : QString();
}

Uuid ToolLibraryDialogProbe::currentToolId() const {
    const tooling::Tool* t = d_.currentTool();
    return t ? t->id : Uuid{};
}

Uuid ImportReportDialogProbe::toolOf(const QTreeWidgetItem* row) const {
    const auto* detail = d_.noteOf(row);
    return detail ? detail->note.tool : Uuid{};
}

void ToolLibraryDialogProbe::setCurrentNumber(int number) {
    d_.number_->setValue(number);
}

bool ToolLibraryDialogProbe::foldersShown() const {
    return d_.folders_ && d_.folders_->isVisible();
}

QStringList ToolLibraryDialogProbe::folderLines() const {
    QStringList lines;
    if (!d_.folders_) {
        return lines;
    }
    for (QTreeWidgetItemIterator it(d_.folders_); *it; ++it) {
        int depth = 0;
        for (const QTreeWidgetItem* p = (*it)->parent(); p; p = p->parent()) {
            ++depth;
        }
        lines << QString(2 * depth, QLatin1Char(' ')) + (*it)->text(0);
    }
    return lines;
}

bool ToolLibraryDialogProbe::selectToolNamed(const QString& name) {
    for (int i = 0; i < static_cast<int>(d_.lib_.tools.size()); ++i) {
        const int row = d_.rowOfTool(i);
        if (QString::fromStdString(d_.lib_.tools[static_cast<std::size_t>(i)].name) == name &&
            row >= 0 && !d_.table_->isRowHidden(row)) {
            d_.selectTool(i);
            return true;
        }
    }
    return false;
}

bool ToolLibraryDialogProbe::selectFirstShown() {
    for (int r = 0; r < d_.table_->rowCount(); ++r) {
        if (!d_.table_->isRowHidden(r)) {
            d_.table_->selectRow(r);
            return true;
        }
    }
    return false;
}

// -- PropertyPanel ----------------------------------------------------------------------------

QDialog* PropertyPanelProbe::contourSettings() const {
    return d_.contourSettings_.data();
}

std::optional<QPoint> PropertyPanelProbe::contourSettingsPos() const {
    return d_.contourSettingsPos_;
}

int PropertyPanelProbe::turretStation() const {
    return d_.turretStation_;
}

namespace {

/// What a widget shows, to name it in a message.
QString describeWidget(const QWidget* w) {
    QString text;
    if (const auto* label = qobject_cast<const QLabel*>(w)) {
        text = label->text();
    } else if (const auto* button = qobject_cast<const QAbstractButton*>(w)) {
        text = button->text();
    } else if (const auto* combo = qobject_cast<const QComboBox*>(w)) {
        text = combo->currentText();
    }
    QString out = QString::fromLatin1(w->metaObject()->className());
    if (!w->objectName().isEmpty()) {
        out += QLatin1Char('#') + w->objectName();
    }
    if (!text.isEmpty()) {
        out += QStringLiteral(" '%1'").arg(text.left(40));
    }
    return out;
}

/// The page of a scroll area wider than its viewport: how wide, and the innermost widgets whose
/// own minimum width, where they start, reaches past the right edge.
QString overflowOf(QScrollArea& area, const QString& where) {
    QWidget* page = area.widget();
    const int view = area.viewport()->width();
    if (!page || area.horizontalScrollBar()->maximum() <= 0) {
        return {};
    }
    QStringList past;
    const std::function<void(QWidget*)> walk = [&](QWidget* parent) {
        for (QObject* child : parent->children()) {
            auto* w = qobject_cast<QWidget*>(child);
            if (!w || !w->isVisible() || w->isWindow()) {
                continue;
            }
            const int left = w->mapTo(page, QPoint(0, 0)).x();
            const int needs =
                w->minimumWidth() > 0 ? w->minimumWidth() : w->minimumSizeHint().width();
            if (left + needs <= view) {
                continue;
            }
            // A box whose children reach past the edge: name those rather than the box.
            const auto before = past.size();
            walk(w);
            if (past.size() == before && past.size() < 10) {
                past << QStringLiteral("%1 at %2 needs %3")
                            .arg(describeWidget(w))
                            .arg(left)
                            .arg(needs);
            }
        }
    };
    walk(page);
    // No widget too wide on its own: the form rows whose label, gap and fields together reach
    // farthest right (the page's margin then takes it past the edge), the widest first.
    if (past.isEmpty()) {
        std::vector<std::pair<int, QString>> rows;
        for (QFormLayout* form : page->findChildren<QFormLayout*>()) {
            QWidget* owner = form->parentWidget();
            if (!owner || !owner->isVisible()) {
                continue;
            }
            for (int row = 0; row < form->rowCount(); ++row) {
                QLayoutItem* field = form->itemAt(row, QFormLayout::FieldRole);
                if (!field) {
                    field = form->itemAt(row, QFormLayout::SpanningRole);
                }
                if (!field || field->isEmpty()) {
                    continue;
                }
                const int left = owner->mapTo(page, field->geometry().topLeft()).x();
                QLayoutItem* label = form->itemAt(row, QFormLayout::LabelRole);
                QWidget* named = label && label->widget() ? label->widget() : field->widget();
                rows.emplace_back(left + field->minimumSize().width(),
                                  named ? describeWidget(named)
                                        : QStringLiteral("row %1").arg(row));
            }
        }
        std::sort(rows.begin(), rows.end(),
                  [](const auto& a, const auto& b) { return a.first > b.first; });
        for (std::size_t k = 0; k < rows.size() && k < 3; ++k) {
            past << QStringLiteral("row %1 reaches %2").arg(rows[k].second).arg(rows[k].first);
        }
    }
    return QStringLiteral("%1: %2 px wide in %3 px; past the edge: %4")
        .arg(where)
        .arg(page->width())
        .arg(view)
        .arg(past.join(QStringLiteral("; ")));
}

void settleEvents() {
    for (int k = 0; k < 6; ++k) {
        QCoreApplication::processEvents();
    }
}

} // namespace

QStringList PropertyPanelProbe::widthProblems() {
    // Folded sections open (the page is built again with them open).
    for (int round = 0; round < 3; ++round) {
        bool opened = false;
        if (QWidget* page = d_.widget()) {
            for (auto* head : page->findChildren<QToolButton*>()) {
                if (head->objectName().startsWith(QStringLiteral("sectionHead_")) &&
                    head->isCheckable() && !head->isChecked()) {
                    head->click();
                    opened = true;
                }
            }
        }
        settleEvents();
        if (!opened) {
            break;
        }
    }
    QStringList problems;
    if (QString p = overflowOf(d_, QStringLiteral("page")); !p.isEmpty()) {
        problems << p;
    }
    if (QTabWidget* tabs = d_.tabs_) {
        const int shown = tabs->currentIndex();
        for (int i = 0; i < tabs->count(); ++i) {
            tabs->setCurrentIndex(i);
            settleEvents();
            if (auto* area = qobject_cast<QScrollArea*>(tabs->widget(i))) {
                if (QString p = overflowOf(*area, QStringLiteral("tab ") + tabs->tabText(i));
                    !p.isEmpty()) {
                    problems << p;
                }
            }
        }
        tabs->setCurrentIndex(shown);
        settleEvents();
    }
    return problems;
}

QComboBox* PropertyPanelProbe::heightFrom(const QString& row) const {
    QWidget* page = d_.widget();
    return page ? page->findChild<QComboBox*>(QStringLiteral("heightFrom_") + row) : nullptr;
}

QToolButton* PropertyPanelProbe::heightPick(const QString& row) const {
    QWidget* page = d_.widget();
    return page ? page->findChild<QToolButton*>(QStringLiteral("heightPick_") + row) : nullptr;
}

void PropertyPanelProbe::startAlignPick(const Uuid& modelId) {
    d_.startAlignPick(modelId);
}

QString PropertyPanelProbe::pendingPick() const {
    return d_.pending_ ? d_.pending_->id : QString();
}

void PropertyPanelProbe::startGeometryPick(const Uuid& operation) {
    d_.startGeometryPick(operation);
}

std::optional<Uuid> PropertyPanelProbe::geometryPicking() const {
    return d_.geometryPick_;
}

QStringList PropertyPanelProbe::geometryTabProblems() const {
    // Apart: at least this many pixels between rows and between buttons side by side.
    constexpr int kApart = 4;
    QStringList problems;
    QWidget* page = d_.widget();
    const auto shown = [page]<typename T>(const QString& name, T*) -> T* {
        if (!page) {
            return nullptr;
        }
        for (T* w : page->findChildren<T*>(name)) {
            if (w->isVisible()) {
                return w;
            }
        }
        return nullptr;
    };
    // A widget's rectangle in the page's coordinates.
    const auto at = [page](const QWidget* w) {
        return QRect(w->mapTo(page, QPoint(0, 0)), w->size());
    };
    auto* list = shown(QStringLiteral("operationGeometryList"), static_cast<QListWidget*>(nullptr));
    if (!list) {
        return {QStringLiteral("no geometry list shown")};
    }
    // The rows of the list's form, one under another, apart.
    QWidget* tab = list->parentWidget();
    const auto* form = tab ? tab->findChild<QFormLayout*>(QStringLiteral("tabForm")) : nullptr;
    if (!form) {
        return {QStringLiteral("the geometry list is not on a tab")};
    }
    int above = -1;
    QString aboveName;
    for (int row = 0; row < form->rowCount(); ++row) {
        QRect field;
        QString name;
        for (const auto role :
             {QFormLayout::LabelRole, QFormLayout::FieldRole, QFormLayout::SpanningRole}) {
            QLayoutItem* item = form->itemAt(row, role);
            if (!item || item->isEmpty()) {
                continue;
            }
            field = field.united(item->geometry());
            if (QWidget* w = item->widget(); w && name.isEmpty()) {
                name = describeWidget(w);
            }
        }
        if (field.isEmpty()) {
            continue;
        }
        if (above >= 0 && field.top() - above < kApart) {
            problems << QStringLiteral("row %1 (%2) is %3 px under the row above (%4)")
                            .arg(row)
                            .arg(name)
                            .arg(field.top() - above)
                            .arg(aboveName);
        }
        above = field.bottom() + 1;
        aboveName = name;
    }
    // Select, Remove and Clear: under the list, apart from it and from each other.
    auto* buttons = shown(QStringLiteral("geometryButtons"), static_cast<QWidget*>(nullptr));
    if (!buttons) {
        problems << QStringLiteral("no Select, Remove and Clear row");
    } else {
        QList<QPushButton*> row = buttons->findChildren<QPushButton*>();
        std::sort(row.begin(), row.end(),
                  [](const QPushButton* a, const QPushButton* b) { return a->x() < b->x(); });
        if (row.size() != 3) {
            problems << QStringLiteral("%1 buttons under the list, not 3").arg(row.size());
        }
        for (int k = 1; k < row.size(); ++k) {
            const int gap = at(row[k]).left() - at(row[k - 1]).right() - 1;
            if (gap < kApart) {
                problems << QStringLiteral("%1 and %2 are %3 px apart")
                                .arg(row[k - 1]->text(), row[k]->text())
                                .arg(gap);
            }
        }
        if (!row.isEmpty()) {
            const int gap = at(row.front()).top() - at(list).bottom() - 1;
            if (gap < kApart) {
                problems << QStringLiteral("the buttons are %1 px under the list").arg(gap);
            }
        }
    }
    // Closed and Open: one segmented control, touching, on one line; Finish under it, apart.
    auto* closed = shown(QStringLiteral("geometryPickContour"), static_cast<QToolButton*>(nullptr));
    auto* open = shown(QStringLiteral("geometryPickOpen"), static_cast<QToolButton*>(nullptr));
    if (closed && open) {
        if (at(open).left() != at(closed).right() + 1 || at(open).top() != at(closed).top()) {
            problems << QStringLiteral("Closed and Open are not one segmented control");
        }
        if (auto* finish = shown(QStringLiteral("geometryFinishContour"),
                                 static_cast<QPushButton*>(nullptr))) {
            const int gap = at(finish).top() - at(open).bottom() - 1;
            if (gap < kApart) {
                problems << QStringLiteral("Finish is %1 px under Closed and Open").arg(gap);
            }
        }
    }
    // The start point: its value once, Pick, and a reset only while a point is set.
    if (auto* value = shown(QStringLiteral("startPointValue"), static_cast<QLabel*>(nullptr))) {
        const QString automatic =
            QCoreApplication::translate("ocam::gui::PropertyPanel", "Automatic");
        const bool set = value->text() != automatic;
        const QString autoText = QCoreApplication::translate("ocam::gui::PropertyPanel", "Auto");
        for (auto* b : page->findChildren<QAbstractButton*>()) {
            if (b->isVisible() && b->text() == autoText) {
                problems << QStringLiteral("a button still says Auto");
            }
        }
        auto* reset = shown(QStringLiteral("startPointReset"), static_cast<QToolButton*>(nullptr));
        if (set != (reset != nullptr)) {
            problems << QStringLiteral("the start point is %1 and its reset is %2")
                            .arg(value->text(),
                                 reset ? QStringLiteral("shown") : QStringLiteral("hidden"));
        }
    }
    return problems;
}

void PropertyPanelProbe::setStartPoint(const Uuid& id,
                                       const std::optional<document::ShapeRef>& point) {
    d_.commit(point ? "Set start point" : "Clear start point", [&](document::Project& p) {
        if (document::Operation* o = p.findOperation(id)) {
            o->startPoint = point;
        }
    });
}

QString PropertyPanelProbe::tappingFeed() const {
    const auto* label = d_.findChild<QLabel*>(QStringLiteral("tappingFeed"));
    return label ? label->text() : QString();
}

QDoubleSpinBox* PropertyPanelProbe::turningCuttingSpeed() const {
    return d_.findChild<QDoubleSpinBox*>(QStringLiteral("turningCuttingSpeedValue"));
}

QStringList PropertyPanelProbe::cuttingRows() const {
    QStringList rows;
    const auto* tab = d_.findChild<QWidget*>(QStringLiteral("tab_cutting"));
    const auto* form = tab ? tab->findChild<QFormLayout*>(QStringLiteral("tabForm")) : nullptr;
    if (!form) {
        return rows;
    }
    for (int row = 0; row < form->rowCount(); ++row) {
        if (!form->isRowVisible(row)) {
            continue; // what the page does not show
        }
        const QLayoutItem* label = form->itemAt(row, QFormLayout::LabelRole);
        const QLayoutItem* field = form->itemAt(row, QFormLayout::FieldRole);
        if (!field) {
            field = form->itemAt(row, QFormLayout::SpanningRole);
        }
        const auto* text = label ? qobject_cast<const QLabel*>(label->widget()) : nullptr;
        QString entry = text ? text->text() : QString();
        if (field && field->widget() && !field->widget()->objectName().isEmpty()) {
            entry += QLatin1Char('=') + field->widget()->objectName();
        }
        rows << entry;
    }
    return rows;
}

QComboBox* PropertyPanelProbe::coolant() const {
    return d_.findChild<QComboBox*>(QStringLiteral("operationCoolant"));
}

QString PropertyPanelProbe::coolantProblem() const {
    const auto* label = d_.findChild<QLabel*>(QStringLiteral("operationCoolantProblem"));
    return label ? label->text() : QString();
}

bool PropertyPanelProbe::presetResetShown() const {
    return d_.findChild<QPushButton*>(QStringLiteral("presetReset")) != nullptr;
}

bool PropertyPanelProbe::resetToPreset() {
    auto* reset = d_.findChild<QPushButton*>(QStringLiteral("presetReset"));
    if (!reset) {
        return false;
    }
    reset->click();
    return true;
}

std::optional<QPoint> ProjectTreeProbe::setupPoint(const Uuid& id) {
    QTreeWidgetItem* item = t_.findItem({Selection::Kind::Setup, id, {}});
    if (!item) {
        return std::nullopt;
    }
    t_.scrollToItem(item);
    const QRect line = t_.visualItemRect(item);
    return QPoint(line.left() + 12, line.center().y());
}

bool ProjectTreeProbe::setupExpanded(const Uuid& id) const {
    const QTreeWidgetItem* item = t_.findItem({Selection::Kind::Setup, id, {}});
    return item && item->isExpanded();
}

namespace {

void sendMouse(QWidget* target, QEvent::Type type, const QPoint& point, Qt::MouseButtons buttons,
               Qt::KeyboardModifiers modifiers = Qt::NoModifier) {
    const QPointF local(point);
    QMouseEvent event(type, local, target->mapToGlobal(local), Qt::LeftButton, buttons, modifiers);
    QCoreApplication::sendEvent(target, &event);
}

} // namespace

std::optional<QPoint> ProjectTreeProbe::itemPoint(int kind, const Uuid& id) {
    QTreeWidgetItem* item = t_.findItem({static_cast<Selection::Kind>(kind), id, {}});
    if (!item) {
        return std::nullopt;
    }
    t_.scrollToItem(item);
    const QRect line = t_.visualItemRect(item);
    // Past a model's eye, which a click would toggle.
    const int name = item->data(0, Qt::UserRole).toInt() == static_cast<int>(Selection::Kind::Model)
                         ? t_.eyeRect(item).width()
                         : 0;
    return QPoint(line.left() + name + 12, line.center().y());
}

std::optional<QPoint> ProjectTreeProbe::eyePoint(const Uuid& model) {
    QTreeWidgetItem* item = t_.findItem({Selection::Kind::Model, model, {}});
    if (!item) {
        return std::nullopt;
    }
    t_.scrollToItem(item);
    return t_.eyeRect(item).center();
}

void ProjectTreeProbe::click(const QPoint& point, Qt::KeyboardModifiers modifiers) {
    QWidget* viewport = t_.viewport();
    sendMouse(viewport, QEvent::MouseButtonPress, point, Qt::LeftButton, modifiers);
    sendMouse(viewport, QEvent::MouseButtonRelease, point, Qt::NoButton, modifiers);
}

bool ProjectTreeProbe::dropAt(const QPoint& point, int where) {
    const ProjectTree::DropIndicatorPosition position = where == 0   ? ProjectTree::AboveItem
                                                        : where == 1 ? ProjectTree::BelowItem
                                                                     : ProjectTree::OnItem;
    const auto target = t_.dropTarget(point, position);
    if (target) {
        t_.requestDrop(*target);
    }
    return target.has_value();
}

QStringList ProjectTreeProbe::toolLines(const Uuid& anyTool) const {
    QStringList lines;
    const QTreeWidgetItem* tool = t_.findItem({Selection::Kind::Tool, anyTool, {}});
    if (const QTreeWidgetItem* group = tool ? tool->parent() : nullptr) {
        for (int i = 0; i < group->childCount(); ++i) {
            lines << group->child(i)->text(0);
        }
    }
    return lines;
}

int ProjectTreeProbe::stockState(const Uuid& operation) const {
    const QTreeWidgetItem* item = t_.findItem({Selection::Kind::Operation, operation, {}});
    return item ? item->data(0, ProjectTree::kStockRole).toInt() : -1;
}

bool ProjectTreeProbe::readsAsInsert(const Uuid& operation) const {
    const QTreeWidgetItem* item = t_.findItem({Selection::Kind::Operation, operation, {}});
    return item && item->data(0, ProjectTree::kInsertRole).toBool();
}

QString ProjectTreeProbe::itemText(int kind, const Uuid& id) const {
    const QTreeWidgetItem* item = t_.findItem({static_cast<Selection::Kind>(kind), id, {}});
    return item ? item->text(0) : QString();
}

QString ProjectTreeProbe::itemToolTip(int kind, const Uuid& id) const {
    const QTreeWidgetItem* item = t_.findItem({static_cast<Selection::Kind>(kind), id, {}});
    return item ? item->toolTip(0) : QString();
}

QLineEdit* ProjectTreeProbe::nameEditor(int kind, const Uuid& id) const {
    QTreeWidgetItem* item = t_.findItem({static_cast<Selection::Kind>(kind), id, {}});
    return item ? qobject_cast<QLineEdit*>(t_.itemWidget(item, 0)) : nullptr;
}

void ToolLibraryDialogProbe::clickHeader(int column) {
    QHeaderView* header = d_.table_->horizontalHeader();
    const QPoint point(header->sectionViewportPosition(column) + header->sectionSize(column) / 2,
                       header->height() / 2);
    sendMouse(header->viewport(), QEvent::MouseButtonPress, point, Qt::LeftButton);
    sendMouse(header->viewport(), QEvent::MouseButtonRelease, point, Qt::NoButton);
}

void ProjectTreeProbe::doubleClick(const QPoint& point) {
    click(point);
    QWidget* viewport = t_.viewport();
    sendMouse(viewport, QEvent::MouseButtonDblClick, point, Qt::LeftButton);
    sendMouse(viewport, QEvent::MouseButtonRelease, point, Qt::NoButton);
}

QString UnitSpinBoxProbe::selectedText() const {
    return b_.lineEdit()->selectedText();
}

// -- Libraries > Posts -----------------------------------------------------------------------

QStringList PostsDialogProbe::groups() const {
    QStringList out;
    for (int i = 0; i < d_.list_->topLevelItemCount(); ++i) {
        out << d_.list_->topLevelItem(i)->text(0);
    }
    return out;
}

QStringList PostsDialogProbe::rows(const QString& group) const {
    QStringList out;
    for (int i = 0; i < d_.list_->topLevelItemCount(); ++i) {
        const QTreeWidgetItem* top = d_.list_->topLevelItem(i);
        if (!top->text(0).startsWith(group)) {
            continue;
        }
        for (int k = 0; k < top->childCount(); ++k) {
            out << top->child(k)->text(1) + QLatin1Char('|') + top->child(k)->text(0);
        }
    }
    return out;
}

bool PostsDialogProbe::select(const QString& group, const std::string& id) {
    for (int i = 0; i < d_.list_->topLevelItemCount(); ++i) {
        QTreeWidgetItem* top = d_.list_->topLevelItem(i);
        if (!top->text(0).startsWith(group)) {
            continue;
        }
        for (int k = 0; k < top->childCount(); ++k) {
            if (top->child(k)->text(1) == QString::fromStdString(id)) {
                d_.list_->setCurrentItem(top->child(k));
                return true;
            }
        }
    }
    return false;
}

QString PostsDialogProbe::details() const {
    return d_.details_->toPlainText();
}

std::filesystem::path PostsDialogProbe::selectedFile() const {
    const PostsDialog::Row* row = d_.selected();
    return row ? row->file : std::filesystem::path();
}

bool SetupSheetsDialogProbe::selectFile(const std::filesystem::path& file) {
    for (QTreeWidgetItemIterator it(d_.list_); *it; ++it) {
        const QVariant index = (*it)->data(0, Qt::UserRole);
        if (index.isValid() && d_.rows_[static_cast<std::size_t>(index.toInt())].file == file) {
            d_.list_->setCurrentItem(*it);
            return true;
        }
    }
    return false;
}

void SetupSheetsDialogProbe::copySelected() {
    QTimer answer; // the name prompt: OK with the name it proposes
    answer.setInterval(50);
    QObject::connect(&answer, &QTimer::timeout, [] {
        if (auto* prompt = qobject_cast<QInputDialog*>(QApplication::activeModalWidget())) {
            prompt->accept();
        }
    });
    answer.start();
    d_.copySelected();
}

QStringList PostsDialogProbe::machinesUsing(const std::string& id) const {
    return d_.machinesUsing(id);
}

bool PostsDialogProbe::copySelected(const std::string& id, const std::string& name, QString* why) {
    const PostsDialog::Row* row = d_.selected();
    if (!row) {
        *why = QStringLiteral("nothing selected");
        return false;
    }
    const PostsDialog::Row source = *row;
    return d_.copyToMine(source, id, name, why).has_value();
}

bool PostsDialogProbe::renameSelected(const std::string& id, const std::string& name,
                                      bool updateMachines, QString* why) {
    const PostsDialog::Row* row = d_.selected();
    if (!row) {
        *why = QStringLiteral("nothing selected");
        return false;
    }
    const PostsDialog::Row source = *row;
    return d_.renameMine(source, id, name, updateMachines, why);
}

bool PostsDialogProbe::deleteSelected(QString* why) {
    const PostsDialog::Row* row = d_.selected();
    if (!row) {
        *why = QStringLiteral("nothing selected");
        return false;
    }
    const PostsDialog::Row source = *row;
    return d_.deleteMine(source, why);
}

bool PostsDialogProbe::updateSelectedFromLibrary(QString* why) {
    const PostsDialog::Row* row = d_.selected();
    if (!row) {
        *why = QStringLiteral("nothing selected");
        return false;
    }
    const PostsDialog::Row source = *row;
    return d_.updateFromLibrary(source, why);
}

PostEditor* PostsDialogProbe::editSelected() {
    const PostsDialog::Row* row = d_.selected();
    return row ? d_.openEditor(*row) : nullptr;
}

bool PostsDialogProbe::createPost(const std::string& id, const std::string& name, bool lathe,
                                  QString* why) {
    return d_.createPost(id, name, lathe, why).has_value();
}

void PostsDialogProbe::reload() {
    d_.reload();
}

bool PostsDialogProbe::updateOffered() const {
    return !d_.update_->isHidden() && d_.update_->isEnabled();
}

bool PostsDialogProbe::saveToMineOffered() const {
    return !d_.saveToMine_->isHidden() && d_.saveToMine_->isEnabled();
}

bool PostsDialogProbe::optionsShown() const {
    return !d_.optionsBox_->isHidden();
}

Json PostsDialogProbe::optionValues() const {
    return d_.options_->values();
}

QWidget* PostsDialogProbe::optionField(const QString& label) const {
    auto* form = qobject_cast<QFormLayout*>(d_.options_->layout());
    if (!form) {
        return nullptr;
    }
    for (int row = 0; row < form->rowCount(); ++row) {
        const QLayoutItem* name = form->itemAt(row, QFormLayout::LabelRole);
        const QLayoutItem* field = form->itemAt(row, QFormLayout::FieldRole);
        const auto* text = name ? qobject_cast<QLabel*>(name->widget()) : nullptr;
        if (text && field && text->text() == label) {
            return field->widget();
        }
    }
    return nullptr;
}

QString PostsDialogProbe::optionSource(const QString& label) const {
    QWidget* field = optionField(label);
    const auto* source = field ? field->findChild<QLabel*>() : nullptr;
    return source ? source->text() : QString();
}

bool PostsDialogProbe::setOption(const QString& label, bool on) {
    QWidget* field = optionField(label);
    auto* box = field ? field->findChild<QCheckBox*>() : nullptr;
    if (!box) {
        return false;
    }
    box->setChecked(on);
    return true;
}

bool PostsDialogProbe::saveDefaults(QString* why) {
    return d_.saveDefaults(why);
}

bool PostsDialogProbe::usePostDefaults(QString* why) {
    return d_.usePostDefaults(why);
}

bool PostsDialogProbe::postDefaultsOffered() const {
    return d_.postDefaults_->isEnabled();
}

QString PostEditorProbe::text() const {
    return e_.text_->toPlainText();
}

void PostEditorProbe::setText(const QString& text) {
    QTextCursor cursor(e_.text_->document());
    cursor.select(QTextCursor::Document);
    cursor.insertText(text);
}

bool PostEditorProbe::save() {
    return e_.save();
}

bool PostEditorProbe::readOnly() const {
    return e_.readOnly_ && e_.text_->isReadOnly();
}

QString PostEditorProbe::status() const {
    return e_.status_->text();
}

int PostEditorProbe::errorLine() const {
    return e_.text_->errorLine();
}

bool PostEditorProbe::reloadOffered() const {
    return !e_.reloadBar_->isHidden();
}

void PostEditorProbe::reload() {
    e_.reload();
}

bool PostEditorProbe::offersCopy() const {
    return e_.findChild<QPushButton*>(QStringLiteral("postEditorEditCopy")) != nullptr;
}

void PostEditorProbe::returnInFind(const QString& text) {
    e_.showFind(false);
    e_.findText_->setText(text);
    // Sent to the field as a key press is: what it does not take goes on to the window.
    QKeyEvent press(QEvent::KeyPress, Qt::Key_Return, Qt::NoModifier);
    QCoreApplication::sendEvent(e_.findText_, &press);
    QKeyEvent release(QEvent::KeyRelease, Qt::Key_Return, Qt::NoModifier);
    QCoreApplication::sendEvent(e_.findText_, &release);
}

} // namespace ocam::gui::test

namespace ocam::view::test {

std::size_t SceneProbe::heightPresentationsDisplayed() const {
    return static_cast<std::size_t>(
        std::count_if(s_.heightPrs_.begin(), s_.heightPrs_.end(),
                      [&](const auto& prs) { return s_.context_->IsDisplayed(prs); }));
}

std::vector<std::string> SceneProbe::dimensionsDisplayed() const {
    std::vector<std::string> out;
    for (const auto& prs : s_.dimensionPrs_) {
        if (!s_.context_->IsDisplayed(prs)) {
            continue;
        }
        out.emplace_back(occ::down_cast<PrsDim_LengthDimension>(prs)     ? "length"
                         : occ::down_cast<PrsDim_DiameterDimension>(prs) ? "diameter"
                         : occ::down_cast<PrsDim_RadiusDimension>(prs)   ? "radius"
                         : occ::down_cast<PrsDim_AngleDimension>(prs)    ? "angle"
                                                                         : "other");
    }
    return out;
}

bool SceneProbe::stockOutlined() const {
    return s_.stock_ && s_.context_->IsDisplayed(s_.stock_) &&
           s_.stock_->DisplayMode() == AIS_WireFrame;
}

std::size_t SceneProbe::highlightedShapes() const {
    std::size_t n = 0;
    for (const auto& [id, mark] : s_.highlightPrs_) {
        n += mark.second;
    }
    return n;
}

} // namespace ocam::view::test
