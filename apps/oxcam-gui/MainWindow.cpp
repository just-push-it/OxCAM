// SPDX-FileCopyrightText: OxCAM contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#include "MainWindow.hpp"

#include "AgentLink.hpp"
#include "BugReportDialog.hpp"
#include "BuildInfo.hpp"
#include "FieldFormulas.hpp"
#include "LatheFittingsDialog.hpp"
#include "MachineLibrary.hpp"
#include "MachineLibraryDialog.hpp"
#include "OcctView.hpp"
#include "OperationDefaults.hpp"
#include "PostDialog.hpp"
#include "PostLibrary.hpp"
#include "PostProcessDialog.hpp"
#include "PreferencesDialog.hpp"
#include "PropertyPanel.hpp"
#include "SetupPlacementPanel.hpp"
#include "SetupSheetExport.hpp"
#include "SetupSheetsDialog.hpp"
#include "SimulationPanel.hpp"
#include "SketchEditor.hpp"
#include "SnippetLibraryDialog.hpp"
#include "StartHub.hpp"
#include "ToolLibraries.hpp"
#include "ToolLibrariesDialog.hpp"
#include "ToolLibraryDialog.hpp"
#include "ToolTips.hpp"
#include "ToolpathDataDialog.hpp"
#include "Translations.hpp"
#include "TurretPreview.hpp"
#include "TurretWindow.hpp"
#include "Units.hpp"
#include "ViewColors.hpp"
#include "WaitCursor.hpp"
#include "WorkholdingLibraryDialog.hpp"
#include "WorkholdingSetupDialog.hpp"

#include <ocam/cad/Features.hpp>
#include <ocam/cad/Section.hpp>
#include <ocam/cad/SubShape.hpp>
#include <ocam/document/Commands.hpp>
#include <ocam/document/FixtureHits.hpp>
#include <ocam/document/Folders.hpp>
#include <ocam/document/Generate.hpp>
#include <ocam/document/GeometryIds.hpp>
#include <ocam/document/Patterns.hpp>
#include <ocam/document/PostSetup.hpp>
#include <ocam/document/ProjectIo.hpp>
#include <ocam/document/Snippets.hpp>
#include <ocam/document/ToolpathCache.hpp>
#include <ocam/document/Workholding.hpp>
#include <ocam/foundation/Error.hpp>
#include <ocam/foundation/Release.hpp>
#include <ocam/foundation/Version.hpp>
#include <ocam/strategies/Common.hpp>
#include <ocam/view/ProjectScene.hpp>

#include <fmt/format.h>

#include <QAction>
#include <QActionGroup>
#include <QApplication>
#include <QBuffer>
#include <QClipboard>
#include <QCloseEvent>
#include <QDesktopServices>
#include <QDir>
#include <QDockWidget>
#include <QFileDialog>
#include <QFileInfo>
#include <QFileOpenEvent>
#include <QHBoxLayout>
#include <QLabel>
#include <QMenu>
#include <QMenuBar>
#include <QMessageBox>
#include <QMimeData>
#include <QMouseEvent>
#include <QPainter>
#include <QProgressDialog>
#include <QPushButton>
#include <QScopeGuard>
#include <QSettings>
#include <QStackedWidget>
#include <QStatusBar>
#include <QThread>
#include <QTimer>
#include <QToolBar>
#include <QToolButton>
#include <QUrl>
#include <QVBoxLayout>
#include <algorithm>
#include <atomic>
#include <cmath>
#include <mutex>
#include <set>
#include <string>
#include <string_view>
#include <tuple>
#include <utility>

namespace ocam::gui {
namespace {

/// The setup a folder of operations is in (#194), or nullptr.
const document::Setup* setupOfFolder(const document::Project& p, const Uuid& folder) {
    for (const document::Setup& s : p.setups) {
        if (document::findFolder(s, folder)) {
            return &s;
        }
    }
    return nullptr;
}

/// Transparency of the simulated stock with View > Transparent Stock: enough to see the part
/// inside, solid enough to see where stock is left.
constexpr double kStockTransparency = 0.55;

QString version() {
    return QString::fromUtf8(kVersionString.data(), static_cast<int>(kVersionString.size()));
}

std::filesystem::path toPath(const QString& s) {
    return std::filesystem::path(s.toStdU16String());
}

QString fromPath(const std::filesystem::path& p) {
    return QString::fromStdU16String(p.u16string());
}

std::filesystem::path fromUtf8(const std::string& s) {
    return std::filesystem::path(std::u8string(s.begin(), s.end()));
}

/// What a background job is doing, written on its thread and read on the GUI thread.
class SharedStage {
public:
    void set(std::string_view stage) {
        const std::scoped_lock lock(mutex_);
        stage_ = stage;
    }
    std::string get() const {
        const std::scoped_lock lock(mutex_);
        return stage_;
    }

private:
    mutable std::mutex mutex_;
    std::string stage_;
};

/// The fraction done and the stage (the post's phase: generating, solving, posting; #268).
class StagedProgress final : public ProgressSink {
public:
    StagedProgress(std::shared_ptr<std::atomic<double>> value, std::shared_ptr<SharedStage> stage)
        : value_(std::move(value)), stage_(std::move(stage)) {}
    void report(double fraction, std::string_view stage) override {
        value_->store(fraction);
        if (!stage.empty()) {
            stage_->set(stage);
        }
    }

private:
    std::shared_ptr<std::atomic<double>> value_;
    std::shared_ptr<SharedStage> stage_;
};

/// Whether the setup is on a lathe: its menus offer no pattern folders (DL-0121).
bool isLatheSetup(const document::Project& project, const Uuid& setupId) {
    const document::Setup* setup = project.findSetup(setupId);
    const machine::Machine* m = setup ? document::findMachineFor(project, *setup) : nullptr;
    return m && m->isLathe();
}

} // namespace

/// The window as AI agents see it (agent::AttachedWindow): its project, selection and picture.
/// Called on the GUI thread only.
class MainWindow::AgentWindow final : public agent::AttachedWindow {
public:
    explicit AgentWindow(MainWindow& window) : w_(window) {}

    document::Document& document() override { return *w_.doc_; }

    std::string editBlocked() override {
        if (w_.simulationMode_) {
            return "the simulation is open in OxCAM's window: the project cannot change until the "
                   "user closes it";
        }
        // A dialog edits a copy of the project and applies it when the user closes it: an
        // agent's edit meanwhile would be lost, or pull the project from under the dialog.
        if (const QWidget* dialog = QApplication::activeModalWidget()) {
            const QString title = dialog->windowTitle();
            return (title.isEmpty() ? QStringLiteral("a dialog")
                                    : QStringLiteral("the dialog \"%1\"").arg(title))
                       .toStdString() +
                   " is open in OxCAM's window: the project cannot change until the user closes "
                   "it";
        }
        if (QApplication::activePopupWidget()) {
            return "a menu is open in OxCAM's window: the project cannot change until the user "
                   "closes it";
        }
        if (w_.loadCancel_) {
            return "OxCAM's window is opening or importing a file: try again when it is done";
        }
        if (w_.tree_->dragging()) {
            return "the user is dragging an item in OxCAM's project tree: try again when they "
                   "drop it";
        }
        return {};
    }

    void save(const std::optional<std::string>& path, bool ignoreLock) override {
        std::filesystem::path target;
        if (path) {
            target = fromUtf8(*path);
        } else if (w_.doc_->path()) {
            target = *w_.doc_->path();
        } else {
            throw Error(ErrorCode::InvalidArgument,
                        "the project in OxCAM's window has no file yet: give save a path");
        }
        // This window's own lock is no obstacle; another OxCAM's is.
        document::checkLockForWrite(target, ignoreLock);
        w_.doc_->save(target);
        w_.holdLock();
        RecentProjects::add(fromPath(target));
        w_.updateTitle();
        w_.statusBar()->showMessage(
            tr("Saved %1 (AI agent)").arg(QFileInfo(fromPath(target)).fileName()));
    }

    agent::WindowSelection selection() override {
        agent::WindowSelection s;
        const Selection item = w_.tree_->selection();
        switch (item.kind) {
        case Selection::Kind::None:
            break;
        case Selection::Kind::Project:
            s.kind = "project";
            break;
        case Selection::Kind::Model:
            s.kind = "model";
            break;
        case Selection::Kind::Tool:
            s.kind = "tool";
            break;
        case Selection::Kind::Setup:
            s.kind = "setup";
            break;
        case Selection::Kind::Operation:
            s.kind = "operation";
            break;
        case Selection::Kind::Sketch:
            s.kind = "sketch";
            break;
        case Selection::Kind::Folder:
            s.kind = "folder";
            break;
        case Selection::Kind::Inspection:
            s.kind = "inspection";
            break;
        }
        s.id = item.id;
        if (item.several()) {
            s.ids = item.ids;
        }
        for (const auto& picked : w_.view_->selectedShapes()) {
            s.shapes.push_back({picked.model, picked.type, picked.index});
        }
        return s;
    }

    void select(const agent::WindowSelection& s) override {
        Selection item;
        if (s.kind == "project") {
            item.kind = Selection::Kind::Project;
        } else if (s.kind == "model") {
            item.kind = Selection::Kind::Model;
        } else if (s.kind == "tool") {
            item.kind = Selection::Kind::Tool;
        } else if (s.kind == "setup") {
            item.kind = Selection::Kind::Setup;
        } else if (s.kind == "operation") {
            item.kind = Selection::Kind::Operation;
        } else if (s.kind == "sketch") {
            item.kind = Selection::Kind::Sketch;
        } else if (s.kind == "folder") {
            item.kind = Selection::Kind::Folder;
        } else if (s.kind == "inspection") {
            item.kind = Selection::Kind::Inspection;
        }
        item.id = s.id;
        if (item.kind != Selection::Kind::None) {
            w_.tree_->select(item);
        } else {
            w_.tree_->setCurrentItem(nullptr); // no item given: none selected
            w_.tree_->clearSelection();
        }
        std::vector<OcctView::PickedShape> picked;
        for (const auto& shape : s.shapes) {
            picked.push_back({shape.model, shape.type, shape.index});
        }
        w_.view_->selectShapes(picked);
    }

    bool allowWrite(const std::string& what, const std::filesystem::path& path) override {
        QMessageBox box(QMessageBox::Warning, tr("AI agent"),
                        tr("An AI agent asks to write %1 outside the project's folder:")
                            .arg(QString::fromStdString(what)),
                        QMessageBox::NoButton, &w_);
        box.setObjectName(QStringLiteral("agentWrite"));
        box.setTextFormat(Qt::PlainText); // the path is the agent's: never markup
        box.setInformativeText(fromPath(path));
        QPushButton* allow = box.addButton(tr("Allow"), QMessageBox::AcceptRole);
        QPushButton* deny = box.addButton(tr("Don't Allow"), QMessageBox::RejectRole);
        box.setDefaultButton(deny);
        box.setEscapeButton(deny);
        box.exec();
        return box.clickedButton() == allow;
    }

    std::filesystem::path postLibraryFolder() override { return PostLibrary::folder(); }

    std::vector<std::uint8_t> screenshot(bool viewOnly) override {
        QImage picture = w_.view_->picture();
        if (picture.isNull()) {
            throw Error(ErrorCode::Internal, "OxCAM could not draw its 3D view for the screenshot");
        }
        if (!viewOnly) {
            // The window, with the 3D view (a native window grab() does not see) drawn in.
            QImage window = w_.grab().toImage();
            QPainter painter(&window);
            const QPoint at = w_.view_->mapTo(&w_, QPoint(0, 0));
            painter.drawImage(QRectF(at.x(), at.y(), w_.view_->width(), w_.view_->height()),
                              picture);
            painter.end();
            picture = window;
        }
        // A screen of any size gives a picture an agent can take.
        constexpr int kLargest = 4096;
        if (picture.width() > kLargest || picture.height() > kLargest) {
            picture =
                picture.scaled(kLargest, kLargest, Qt::KeepAspectRatio, Qt::SmoothTransformation);
        }
        QByteArray bytes;
        QBuffer buffer(&bytes);
        buffer.open(QIODevice::WriteOnly);
        if (!picture.save(&buffer, "PNG")) {
            throw Error(ErrorCode::Internal, "could not encode the screenshot as PNG");
        }
        return std::vector<std::uint8_t>(bytes.begin(), bytes.end());
    }

private:
    MainWindow& w_;
};

MainWindow::MainWindow(QWidget* parent) : QMainWindow(parent), commands_(this) {
    resize(1400, 860);

    view_ = new OcctView(this);
    // Clicks outside the view end geometry picking and clear the view's selection (#275).
    qApp->installEventFilter(this);
    centre_ = new QStackedWidget(this);
    centre_->addWidget(view_);
    setCentralWidget(centre_);

    tree_ = new ProjectTree(this);
    auto* treeDock = new QDockWidget(tr("Project"), this);
    treeDock->setObjectName(QStringLiteral("projectDock"));
    treeDock->setWidget(tree_);
    addDockWidget(Qt::LeftDockWidgetArea, treeDock);

    panel_ = new PropertyPanel(this);
    auto* panelDock = new QDockWidget(tr("Properties"), this);
    panelDock->setObjectName(QStringLiteral("propertiesDock"));
    panelDock->setWidget(panel_);
    panelDock_ = panelDock;
    addDockWidget(Qt::RightDockWidgetArea, panelDock);

    simPanel_ = new SimulationPanel(
        view_,
        [this]() -> std::shared_ptr<const document::Document> {
            return doc_ ? std::make_shared<const document::Document>(doc_->snapshot()) : nullptr;
        },
        [this](const document::Document& doc, const Uuid& setupId) {
            // Toolpaths shown in the view whose inputs are unchanged.
            std::map<Uuid, std::shared_ptr<const toolpath::Toolpath>> paths;
            if (const document::Setup* setup = doc.project().findSetup(setupId)) {
                for (const auto& op : setup->operations) {
                    const auto it = toolpaths_.find(op.id);
                    if (it != toolpaths_.end() && it->second.path &&
                        it->second.key == document::toolpathInputKey(doc, *setup, op)) {
                        paths.emplace(op.id, it->second.path);
                    }
                }
            }
            return paths;
        },
        this);
    simDock_ = new QDockWidget(tr("Simulation"), this);
    simDock_->setObjectName(QStringLiteral("simulationDock"));
    simDock_->setWidget(simPanel_);
    addDockWidget(Qt::RightDockWidgetArea, simDock_);
    simDock_->hide();
    // Hiding the simulation dock brings the model and toolpaths back; showing it restores the
    // simulated stock.
    connect(simDock_, &QDockWidget::visibilityChanged, this, [this](bool visible) {
        simPanel_->setDockShown(visible);
        setSimulationMode(visible);
    });
    // The simulation's Close leaves simulation mode.
    connect(simPanel_, &SimulationPanel::closed, simDock_, &QDockWidget::hide);

    // A lathe setup's turret in a window of its own, opened from the setup page's turret
    // section: its stations' table beside the turret preview. It follows the project.
    turretWindow_ = new TurretWindow(this);
    turretWindow_->hide();
    connect(panel_, &PropertyPanel::turretWindowRequested, this,
            [this](const Uuid& setupId, int station) {
                turretWindow_->setDocument(doc_.get());
                turretWindow_->showSetup(setupId, station);
            });
    connect(turretWindow_->panel(), &PropertyPanel::manageFittingsRequested, this,
            &MainWindow::showFittingsLibrary);
    connect(turretWindow_->panel(), &PropertyPanel::editProjectToolsRequested, this,
            &MainWindow::editProjectTools);
    connect(turretWindow_->panel(), &PropertyPanel::libraryToolRequested, this,
            &MainWindow::chooseLibraryTool);

    connect(tree_, &ProjectTree::currentSelectionChanged, this, [this](const Selection& s) {
        panel_->showSelection(s);
        refreshView();
        updateStockPreview();
    });
    tree_->setModelHidden([this](const Uuid& model) { return hiddenModels_.contains(model); });
    connect(tree_, &ProjectTree::modelEyeClicked, this, &MainWindow::toggleModelShown);
    connect(tree_, &ProjectTree::operationDoubleClicked, this, [this] {
        orientRequested_ = true;
        refreshView();
    });
    simulationBanner_ = new QLabel(tr("  Simulation: the program is locked; close the simulation "
                                      "to edit it  "));
    simulationBanner_->setStyleSheet(
        QStringLiteral("background: palette(highlight); color: palette(highlighted-text);"));
    simulationBanner_->hide();
    statusBar()->addPermanentWidget(simulationBanner_);
    updates_ = new UpdateCheck(this);
    updateBanner_ = new QLabel;
    updateBanner_->setTextFormat(Qt::RichText);
    updateBanner_->setOpenExternalLinks(true);
    updateBanner_->hide();
    statusBar()->addPermanentWidget(updateBanner_);
    connect(updates_, &UpdateCheck::newerReleaseFound, this, &MainWindow::showNewerRelease);
    if (const auto newer = UpdateCheck::knownNewer()) {
        showNewerRelease(*newer);
    }
    agentWindow_ = std::make_unique<AgentWindow>(*this);
    agentLink_ = new AgentLink(this, *agentWindow_);
    statusBar()->addPermanentWidget(agentLink_->indicator());
    connect(agentLink_, &AgentLink::message, this,
            [this](const QString& text) { statusBar()->showMessage(text, 8000); });
    // While a pick waits the in-process stock is hidden, so the part can be picked (#150): by the
    // pick state, not the prompt, which also carries messages with no pick waiting.
    connect(panel_, &PropertyPanel::pickingChanged, simPanel_, &SimulationPanel::setSuppressed);
    // Nor any other stock (#225): the stock box or stock models would take its place otherwise.
    // A pick that may land on a stock model (a height, an alignment) keeps the stock models.
    connect(panel_, &PropertyPanel::pickingChanged, this,
            [this](bool on) { view_->setPicking(on, on && panel_->pickTakesStock()); });
    // So are the toolpaths and their marks (#196); they come back by View > Toolpaths after.
    connect(panel_, &PropertyPanel::pickingChanged, this, [this](bool on) {
        toolpathsHeldOff_ = on;
        refreshToolpathDisplay();
    });
    // After edits the preview follows once things settle.
    previewTimer_ = new QTimer(this);
    previewTimer_->setSingleShot(true);
    previewTimer_->setInterval(400);
    connect(previewTimer_, &QTimer::timeout, this, &MainWindow::updateStockPreview);
    // The view says when the in-process stock it shows is still being worked out.
    connect(simPanel_, &SimulationPanel::previewBusyChanged, view_, &OcctView::setBusyText);
    // The tree shows how far each operation's in-process stock has got (#251), as each is done.
    connect(simPanel_, &SimulationPanel::stockProgressChanged, this,
            &MainWindow::refreshStockStates);
    connect(simPanel_, &SimulationPanel::simulationFinished, this, [this](bool) {
        if (simPanel_->previewing()) {
            statusBar()->clearMessage();
        }
    });
    connect(tree_, &ProjectTree::contextMenuRequested, this, &MainWindow::showContextMenu);
    connect(tree_, &ProjectTree::sketchDoubleClicked, this,
            [this](const Uuid& id) { (void)editSketch(id); });
    // A double-click on a setup shows its isometric view, as Alt+7 does with it current.
    connect(tree_, &ProjectTree::setupDoubleClicked, this, [this](const Uuid& id) {
        // Selecting it applies its frame to the view at once (refreshView()), so the view below
        // is taken in its axes; the first click of the double-click has done this already.
        tree_->select({Selection::Kind::Setup, id});
        if (currentSetupId() != id) {
            return;
        }
        if (const Command* isometric = commands_.find(QStringLiteral("view.isometric"))) {
            isometric->action->trigger();
        }
    });
    connect(tree_, &ProjectTree::operationsMoveRequested, this, &MainWindow::moveOperations);
    connect(tree_, &ProjectTree::folderMoveRequested, this, &MainWindow::moveFolder);
    connect(tree_, &ProjectTree::renameRequested, this, &MainWindow::renameItem);
    connect(tree_, &ProjectTree::setupMoveRequested, this, [this](const Uuid& id, int index) {
        if (simulationMode_) {
            return;
        }
        const auto& setups = doc_->project().setups;
        const auto it = std::find_if(setups.begin(), setups.end(),
                                     [&](const document::Setup& st) { return st.id == id; });
        if (it == setups.end()) {
            return;
        }
        const auto at = static_cast<int>(it - setups.begin());
        if (index == at || index == at + 1) {
            return; // dropped where it already was
        }
        // In front of `index` counted before the move: its place once it has left its own.
        runCommand("Move setup", "setup.move",
                   Json{{"setup", id.toString()}, {"index", index > at ? index - 1 : index}});
        tree_->rebuild(doc_->project());
        tree_->select({Selection::Kind::Setup, id, {}});
    });
    tree_->setOperationState([this](const Uuid& id) { return toolpathState(id); });
    tree_->setOperationInfo([this](const Uuid& id) { return operationInfo(id); });
    // Shown whether In-Process is on or not: the stock is computed in the background either way.
    tree_->setStockState([this](const Uuid& id) {
        const auto it = stockStates_.find(id);
        return it == stockStates_.end() ? ProjectTree::StockState::Unknown : it->second;
    });
    tree_->setSetupInfo([this](const Uuid& id) {
        ProjectTree::SetupInfo info;
        const document::Setup* setup = doc_ ? doc_->project().findSetup(id) : nullptr;
        if (!setup) {
            return info;
        }
        // The operations the setup's total has a time of: those with a toolpath.
        const document::ToolChangeEstimate changes =
            document::toolChangeEstimate(*doc_, *setup, [this](const document::Operation& op) {
                const auto it = toolpaths_.find(op.id);
                return it != toolpaths_.end() && !it->second.pending &&
                       it->second.error.isEmpty() && it->second.path &&
                       !it->second.path->moves.empty();
            });
        info.toolChanges = changes.count;
        info.toolChangeTime = changes.each;
        return info;
    });
    panel_->setToolpathIssuesProvider([this](const Uuid& id) {
        PropertyPanel::ToolpathIssues issues;
        const auto it = toolpaths_.find(id);
        if (it == toolpaths_.end() || it->second.pending) {
            return issues;
        }
        issues.error = it->second.error;
        if (it->second.path) {
            for (const auto& w : it->second.path->warnings) {
                issues.warnings << QString::fromStdString(w);
            }
            issues.fixtureHits = it->second.path->fixtureHits;
            issues.path = it->second.path;
        }
        return issues;
    });
    connect(panel_, &PropertyPanel::fixtureHitRequested, this, &MainWindow::showFixtureHit);
    connect(panel_, &PropertyPanel::editProjectToolsRequested, this, &MainWindow::editProjectTools);
    connect(panel_, &PropertyPanel::editSketchRequested, this,
            [this](const Uuid& id) { (void)editSketch(id); });
    connect(panel_, &PropertyPanel::libraryToolRequested, this, &MainWindow::chooseLibraryTool);
    connect(panel_, &PropertyPanel::editToolRequested, this, &MainWindow::editOperationTool);
    connect(panel_, &PropertyPanel::manageMachinesRequested, this, &MainWindow::showMachineLibrary);
    connect(panel_, &PropertyPanel::manageWorkholdingRequested, this,
            &MainWindow::showWorkholdingLibrary);
    connect(panel_, &PropertyPanel::manageFittingsRequested, this,
            &MainWindow::showFittingsLibrary);
    connect(panel_, &PropertyPanel::placeOnMachineRequested, this,
            [this](const Uuid& setupId) { placeOnMachine(setupId); });
    connect(panel_, &PropertyPanel::workholdingSetupRequested, this,
            [this](const Uuid& setupId) { setUpWorkholding(setupId); });
    connect(panel_, &PropertyPanel::postSettingsRequested, this,
            [this](const Uuid& setupId) { configurePost(setupId); });
    connect(view_, &OcctView::selectionChanged, this, [this](const QString& text) {
        selectionText_ = text;
        statusBar()->showMessage(text);
        // May finish a "pick then apply" action; Shift picks single edges.
        panel_->viewSelectionChanged(view_->lastClickWithShift(), view_->lastClickWasDouble());
    });
    connect(panel_, &PropertyPanel::limitRingsShown, this,
            [this](const std::vector<view::LimitRing>& rings) { view_->setLimitRings(rings); });
    connect(panel_, &PropertyPanel::heightPlanesShown, view_, &OcctView::setHeightPlanes);
    connect(panel_, &PropertyPanel::dimensionsShown, view_, &OcctView::setDimensions);
    connect(panel_, &PropertyPanel::featureHighlighted, this,
            [this](const std::vector<document::ShapeRef>& shapes) {
                std::vector<OcctView::PickedShape> shown;
                for (const auto& s : shapes) {
                    shown.push_back({s.modelId, s.type, s.index});
                }
                view_->highlightShapes(shown);
            });
    connect(panel_, &PropertyPanel::highlightShapes, this,
            [this](const std::vector<document::ShapeRef>& shapes) {
                std::vector<OcctView::PickedShape> picked;
                for (const auto& s : shapes) {
                    picked.push_back({s.modelId, s.type, s.index});
                }
                view_->selectShapes(picked);
            });
    connect(panel_, &PropertyPanel::markShapes, this,
            [this](const std::vector<document::ShapeRef>& shapes) {
                std::vector<OcctView::PickedShape> marked;
                for (const auto& s : shapes) {
                    marked.push_back({s.modelId, s.type, s.index});
                }
                view_->markShapes(marked);
            });
    connect(panel_, &PropertyPanel::contourRunsShown, view_, &OcctView::setContourRuns);
    connect(panel_, &PropertyPanel::geometryPickingRequested, this, [this](bool on) {
        // Contours: hovering an edge shows its whole outline, or what it adds to an open one.
        view_->setOutlineHover(on && panel_->pickingOutlines()
                                   ? OcctView::OutlineFn([this](const Uuid& model, int edge) {
                                         return panel_->hoverOutline(model, edge);
                                     })
                                   : OcctView::OutlineFn());
    });
    connect(panel_, &PropertyPanel::vertexPickingRequested, view_, &OcctView::setVertexPicking);
    connect(panel_, &PropertyPanel::workholdingPickingRequested, this, [this](bool on) {
        workholdingPickable_ = on;
        refreshView();
    });
    panel_->setViewPicksProvider([this] {
        std::vector<PropertyPanel::ViewPick> picks;
        for (const auto& picked : view_->selectedShapes()) {
            picks.push_back({picked.model, picked.type, picked.index});
        }
        return picks;
    });
    // A contour's settings open against the 3D view's left edge, inside this window (#149).
    panel_->setDialogAreaProvider([this] {
        return PropertyPanel::DialogArea{QRect(view_->mapToGlobal(QPoint(0, 0)), view_->size()),
                                         geometry()};
    });
    connect(panel_, &PropertyPanel::pickPrompt, this, [this](const QString& prompt) {
        if (prompt.isEmpty()) {
            statusBar()->clearMessage();
        } else {
            statusBar()->showMessage(prompt);
        }
    });
    auto* cancelPick = new QAction(this);
    cancelPick->setShortcut(QKeySequence(Qt::Key_Escape));
    connect(cancelPick, &QAction::triggered, panel_, &PropertyPanel::cancelPick);
    addAction(cancelPick);
    // Enter ends an open contour being picked (#112); only then, so it takes no other Enter.
    auto* finishContour = new QAction(this);
    finishContour->setShortcuts({QKeySequence(Qt::Key_Return), QKeySequence(Qt::Key_Enter)});
    finishContour->setEnabled(false);
    connect(finishContour, &QAction::triggered, panel_, &PropertyPanel::finishOpenContour);
    connect(panel_, &PropertyPanel::openContourPicking, finishContour, &QAction::setEnabled);
    addAction(finishContour);
    panel_->setPickedShapesProvider([this] {
        std::vector<document::ShapeRef> refs;
        for (const auto& picked : view_->selectedShapes()) {
            if (const cad::Model* m = doc_->model(picked.model)) {
                refs.push_back({picked.model, picked.type, picked.index,
                                cad::signatureOf(*m, picked.type, picked.index)});
            }
        }
        return refs;
    });

    const QSettings settings;

    toolpathMode_ = settings.value(QStringLiteral("toolpathDisplay"), 0).toInt();
    applyColors();
    createActions();
    setDocument(newDocument());
    statusBar()->showMessage(tr("Import a STEP model (File > Import STEP) or open a project."));
}

template <typename Work, typename Done>
void MainWindow::runInBackground(std::shared_ptr<CancelToken> cancel, Work work, Done done) {
    QThread* worker = QThread::create(std::move(work));
    background_.emplace_back(worker, std::move(cancel));
    connect(worker, &QThread::finished, this, [this, worker, done = std::move(done)] {
        std::erase_if(background_, [worker](const auto& b) { return b.first == worker; });
        worker->deleteLater();
        done();
    });
    worker->start();
}

MainWindow::~MainWindow() {
    // Agents' sessions end before the project they act on.
    delete agentLink_;
    agentLink_ = nullptr;
    // QWidget's destructor may still close the window, hiding the simulation dock after this
    // class's members are gone: its handler must not run then.
    disconnect(simDock_, nullptr, this, nullptr);
    // Likewise the Properties panel: hidden then, it takes its height planes, rings and chip
    // highlight off the view, which may be gone by then too.
    disconnect(panel_, nullptr, this, nullptr);
    disconnect(panel_, nullptr, view_, nullptr);
    if (loadCancel_) {
        loadCancel_->requestCancel();
    }
    if (jobCancel_) {
        jobCancel_->requestCancel();
    }
    // Work still running (a toolpath being generated, a file being read) stops, and the window
    // waits for it: it must not outlive the program's statics (OCCT's thread pool), nor run
    // its `done` on a window that is gone.
    for (const auto& [worker, cancel] : background_) {
        if (cancel) {
            cancel->requestCancel();
        }
    }
    for (const auto& [worker, cancel] : background_) {
        disconnect(worker, nullptr, this, nullptr);
        worker->wait();
        delete worker;
    }
    background_.clear();
    if (doc_) {
        doc_->removeListener(listener_);
    }
}

void MainWindow::createActions() {
    // Every command has a stable id: the user binds keys to it and pins it to the toolbar
    // (Edit > Preferences).
    auto command = [this](const char* id, const QString& category, const QString& label,
                          QAction* action) {
        return commands_.add(QString::fromLatin1(id), category, label, action);
    };
    const QString fileCategory = tr("File");
    QMenu* file = menuBar()->addMenu(tr("&File"));
    command("file.new", fileCategory, tr("New Project"),
            file->addAction(tr("&New Project"), QKeySequence::New, this, &MainWindow::newProject));
    command("file.open", fileCategory, tr("Open Project"),
            file->addAction(tr("&Open Project"), QKeySequence::Open, this,
                            &MainWindow::openProjectDialog));
    recentMenu_ = file->addMenu(tr("Open &Recent"));
    connect(recentMenu_, &QMenu::aboutToShow, this, &MainWindow::updateRecentMenu);
    command("file.save", fileCategory, tr("Save"),
            file->addAction(tr("&Save"), QKeySequence::Save, this, &MainWindow::save));
    command("file.saveAs", fileCategory, tr("Save As"),
            file->addAction(tr("Save &As"), QKeySequence::SaveAs, this, &MainWindow::saveAs));
    file->addSeparator();
    editActions_.push_back(
        command("file.importStep", fileCategory, tr("Import STEP"),
                file->addAction(tr("&Import STEP"), QKeySequence(QStringLiteral("Ctrl+I")), this,
                                &MainWindow::importStepDialog)));
    editActions_.push_back(
        command("file.importFixture", fileCategory, tr("Import Fixture"),
                file->addAction(tr("Import &Fixture"), this, [this] { importFixtureDialog(); })));
    file->addSeparator();
    command("file.exportSetupSheet", fileCategory, tr("Export Setup Sheet"),
            file->addAction(tr("&Export Setup Sheet"), this, &MainWindow::exportSetupSheet));
    file->addSeparator();
    QAction* startHub =
        command("file.startHub", fileCategory, tr("Start Hub"),
                file->addAction(tr("Start &Hub"), QKeySequence(QStringLiteral("Ctrl+Shift+H")),
                                this, &MainWindow::showStartHub));
    file->addSeparator();
    command("file.exit", fileCategory, tr("Exit"),
            file->addAction(tr("E&xit"), QKeySequence::Quit, this, &QWidget::close));

    const QString editCategory = tr("Edit");
    QMenu* edit = menuBar()->addMenu(tr("&Edit"));
    undo_ = command("edit.undo", editCategory, tr("Undo"),
                    edit->addAction(tr("&Undo"), QKeySequence::Undo, this, [this] {
                        // Placing a setup or sketching: their own steps.
                        if (placing_) {
                            placing_->undo();
                        } else if (sketching_) {
                            sketching_->undo();
                        } else {
                            doc_->undo();
                        }
                    }));
    redo_ = command("edit.redo", editCategory, tr("Redo"),
                    edit->addAction(tr("&Redo"), QKeySequence::Redo, this, [this] {
                        if (placing_) {
                            placing_->redo();
                        } else if (sketching_) {
                            sketching_->redo();
                        } else {
                            doc_->redo();
                        }
                    }));
    edit->addSeparator();
    copyAction_ =
        command("edit.copy", editCategory, tr("Copy"),
                edit->addAction(tr("&Copy"), QKeySequence::Copy, this, &MainWindow::copySelected));
    pasteAction_ = command(
        "edit.paste", editCategory, tr("Paste"),
        edit->addAction(tr("&Paste"), QKeySequence::Paste, this, &MainWindow::pasteOperations));
    editActions_.push_back(pasteAction_);
    deleteAction_ = command(
        "edit.delete", editCategory, tr("Delete"),
        edit->addAction(tr("&Delete"), QKeySequence::Delete, this, &MainWindow::deleteSelected));
    editActions_.push_back(deleteAction_);
    renameAction_ = command("edit.rename", editCategory, tr("Rename"),
                            edit->addAction(tr("Re&name"), QKeySequence(QStringLiteral("F2")), this,
                                            &MainWindow::renameSelected));
    editActions_.push_back(renameAction_);
    edit->addSeparator();
    command("edit.preferences", editCategory, tr("Preferences"),
            edit->addAction(tr("&Preferences"), QKeySequence::Preferences, this,
                            [this] { showPreferences(); }));

    const QString setupCategory = tr("Setup");
    QMenu* setup = menuBar()->addMenu(tr("&Setup"));
    editActions_.push_back(
        command("setup.add", setupCategory, tr("Add Setup"),
                setup->addAction(tr("Add &Setup"), this, &MainWindow::addSetup)));
    simulateAction_ = command("setup.simulate", setupCategory, tr("Simulate"),
                              setup->addAction(tr("Si&mulate"), QKeySequence(QStringLiteral("F5")),
                                               this, &MainWindow::simulateCurrentSetup));
    postAction_ =
        command("setup.post", setupCategory, tr("Post Process"),
                setup->addAction(tr("&Post Process"), QKeySequence(QStringLiteral("Ctrl+P")), this,
                                 &MainWindow::postProcessSetup));
    postSelectedAction_ =
        command("setup.postSelected", setupCategory, tr("Post Selected"),
                setup->addAction(tr("Post Se&lected"), this, &MainWindow::postSelected));
    editActions_.push_back(command("setup.regenerate", setupCategory, tr("Regenerate Toolpaths"),
                                   setup->addAction(tr("&Regenerate Toolpaths"), this, [this] {
                                       if (const auto id = currentSetupId()) {
                                           regenerateToolpaths(*id);
                                       }
                                   })));
    editActions_.push_back(
        command("sketch.new", setupCategory, tr("New Sketch"),
                setup->addAction(tr("New S&ketch"), this, &MainWindow::newSketch)));
    setup->addSeparator();
    createOperationActions();
    QMenu* addOperationMenu = setup->addMenu(tr("Add &Operation"));
    populateOperationMenu(addOperationMenu, true);
    editActions_.push_back(addOperationMenu->menuAction());

    // The command ids keep their "tools." prefix: keys and toolbar buttons are bound to them.
    const QString librariesCategory = tr("Libraries");
    QMenu* libraries = menuBar()->addMenu(tr("&Libraries"));
    // One window for the project's tools and the libraries' (#257): on the project's tools.
    command("tools.toolLibraries", librariesCategory, tr("Tool Libraries"),
            libraries->addAction(tr("&Tool Libraries"), this, &MainWindow::openToolLibraries));
    // In no menu: the project tree's Tools and the property pages open it too.
    editActions_.push_back(command("tools.projectTools", librariesCategory, tr("Project Tools"),
                                   new QAction(tr("Project Tools"), this)));
    connect(editActions_.back(), &QAction::triggered, this, &MainWindow::editProjectTools);
    libraries->addSeparator();
    command("tools.machineLibrary", librariesCategory, tr("Machine Library"),
            libraries->addAction(tr("&Machine Library"), this, &MainWindow::showMachineLibrary));
    command("tools.postLibrary", librariesCategory, tr("Posts"),
            libraries->addAction(tr("&Posts"), this, &MainWindow::showPostsLibrary));
    command("tools.setupSheetLibrary", librariesCategory, tr("Setup Sheets"),
            libraries->addAction(tr("Set&up Sheets"), this, [this] {
                SetupSheetsDialog dialog(this);
                dialog.exec();
            }));
    command("tools.workholdingLibrary", librariesCategory, tr("Workholding Library"),
            libraries->addAction(tr("&Workholding Library"), this,
                                 &MainWindow::showWorkholdingLibrary));
    command("tools.fittingsLibrary", librariesCategory, tr("Turret Blocks and Tailstock Centres"),
            libraries->addAction(tr("Turret &Blocks and Tailstock Centres"), this,
                                 &MainWindow::showFittingsLibrary));
    libraries->addSeparator();
    command("tools.snippetLibrary", librariesCategory, tr("Snippet Library"),
            libraries->addAction(tr("&Snippet Library"), this, &MainWindow::showSnippetLibrary));

    const QString viewCategory = tr("View");
    QMenu* viewMenu = menuBar()->addMenu(tr("&View"));
    viewMenu->addAction(command("view.simulation", viewCategory, tr("Simulation Panel"),
                                simDock_->toggleViewAction()));
    viewMenu->addSeparator();
    QAction* fit = viewMenu->addAction(tr("&Fit All"), this, [this] { view_->fitAll(); });
    // F, or Alt + 0 (main row or keypad) like the standard views below.
    fit->setShortcuts(
        {QKeySequence(QStringLiteral("F")),
         QKeySequence(QKeyCombination(Qt::AltModifier, Qt::Key_0)),
         QKeySequence(QKeyCombination(Qt::AltModifier | Qt::KeypadModifier, Qt::Key_0))});
    command("view.fitAll", viewCategory, tr("Fit All"), fit);
    // Standard views in the current setup's frame: the view cube, or Alt + a digit (main row or
    // keypad).
    QMenu* standardViews = viewMenu->addMenu(tr("Standard &Views"));
    const struct {
        const char* id;
        Qt::Key key;
        V3d_TypeOfOrientation orientation;
        const char* name;
        /// The isometric views look from the side the current setup's machine says (DL-0107):
        /// 0 its isometric view, 1 its rear one, -1 `orientation`.
        int isometric = -1;
    } views[] = {
        {"view.top", Qt::Key_1, V3d_Zpos, QT_TR_NOOP("Top")},
        {"view.front", Qt::Key_2, V3d_Yneg, QT_TR_NOOP("Front")},
        {"view.right", Qt::Key_3, V3d_Xpos, QT_TR_NOOP("Right")},
        {"view.bottom", Qt::Key_4, V3d_Zneg, QT_TR_NOOP("Bottom")},
        {"view.back", Qt::Key_5, V3d_Ypos, QT_TR_NOOP("Back")},
        {"view.left", Qt::Key_6, V3d_Xneg, QT_TR_NOOP("Left")},
        {"view.isometric", Qt::Key_7, V3d_XposYnegZpos, QT_TR_NOOP("Isometric"), 0},
        {"view.rearIsometric", Qt::Key_8, V3d_XnegYposZpos, QT_TR_NOOP("Rear isometric"), 1},
    };
    for (const auto& v : views) {
        const V3d_TypeOfOrientation o = v.orientation;
        const int isometric = v.isometric;
        const QString name = tr(v.name);
        QAction* a = standardViews->addAction(name, this, [this, o, isometric, name] {
            view_->snapView(isometric < 0 ? o : view_->isometricView(isometric == 1));
            statusBar()->showMessage(tr("%1 view").arg(name), 2000);
        });
        a->setShortcuts(
            {QKeySequence(QKeyCombination(Qt::AltModifier, v.key)),
             QKeySequence(QKeyCombination(Qt::AltModifier | Qt::KeypadModifier, v.key))});
        // One key can step through the views (Edit > Preferences > Keyboard Shortcuts).
        commands_.add(QString::fromLatin1(v.id), viewCategory, tr("%1 View").arg(name), a,
                      QStringLiteral("views"));
    }
    viewMenu->addSeparator();
    // Show, In-Process, Transparent (#179): Show is the master switch, off no stock is drawn;
    // In-Process only chooses which stock Show draws: the initial one or the one after the
    // selected operation. View only: hidden stock is still generated against and simulated.
    showStockAction_ = viewMenu->addAction(tr("Show Stoc&k"));
    showStockAction_->setCheckable(true);
    showStockAction_->setShortcut(QKeySequence(QStringLiteral("Ctrl+Shift+K")));
    showStockAction_->setToolTip(
        formatToolTip(tr("Show the setup's stock: the initial stock, or with In-Process on the "
                         "stock after the selected operation. Hidden, no stock is drawn and it "
                         "takes no picks: they reach the part inside a stock model"),
                      tr("Show Stock")));
    showStockAction_->setChecked(QSettings().value(QStringLiteral("showStock"), true).toBool());
    view_->setStockShown(showStockAction_->isChecked());
    connect(showStockAction_, &QAction::toggled, this, [this](bool on) {
        QSettings().setValue(QStringLiteral("showStock"), on);
        view_->setStockShown(on);
        updateStockPreview(); // the in-process stock follows Show
    });
    command("view.showStock", viewCategory, tr("Show Stock"), showStockAction_);
    // The selected model's eye in the tree (#570), for a key of the user's.
    auto* showModel = new QAction(tr("Show or Hide Model"), this);
    connect(showModel, &QAction::triggered, this, [this] {
        const Selection s = tree_->selection();
        if (s.kind == Selection::Kind::Model && tree_->isEnabled()) {
            toggleModelShown(s.id);
        }
    });
    command("view.showModel", viewCategory, tr("Show or Hide Model"), showModel);
    previewAction_ =
        viewMenu->addAction(tr("In-Process &Stock"), this, [this] { updateStockPreview(); });
    previewAction_->setCheckable(true);
    previewAction_->setShortcut(QKeySequence(QStringLiteral("Ctrl+Shift+P")));
    previewAction_->setToolTip(
        formatToolTip(tr("With Show on, show the stock after the selected operation and the ones "
                         "before it (simulated as needed) in place of the initial stock"),
                      tr("In-Process Stock")));
    previewAction_->setChecked(QSettings().value(QStringLiteral("stockPreview"), false).toBool());
    connect(previewAction_, &QAction::toggled, this,
            [](bool on) { QSettings().setValue(QStringLiteral("stockPreview"), on); });
    command("view.inProcessStock", viewCategory, tr("In-Process Stock"), previewAction_);
    transparentStockAction_ = viewMenu->addAction(tr("&Transparent Stock"));
    transparentStockAction_->setCheckable(true);
    transparentStockAction_->setToolTip(
        formatToolTip(tr("See through the simulated stock"), tr("Transparent Stock")));
    transparentStockAction_->setChecked(
        QSettings().value(QStringLiteral("transparentStock"), false).toBool());
    view_->setStockTransparency(transparentStockAction_->isChecked() ? kStockTransparency : 0.0);
    connect(transparentStockAction_, &QAction::toggled, this, [this](bool on) {
        QSettings().setValue(QStringLiteral("transparentStock"), on);
        view_->setStockTransparency(on ? kStockTransparency : 0.0);
    });
    command("view.transparentStock", viewCategory, tr("Transparent Stock"),
            transparentStockAction_);
    // While a pick waits no stock is drawn (#225), unless this shows the initial stock's outline.
    QAction* pickOutline = viewMenu->addAction(tr("Stock &Outline While Picking"));
    pickOutline->setCheckable(true);
    pickOutline->setToolTip(
        formatToolTip(tr("While a pick waits in the view, draw the outline of the setup's initial "
                         "stock (with Show on). Off, no stock is drawn while picking"),
                      tr("Stock Outline While Picking")));
    pickOutline->setChecked(
        QSettings().value(QStringLiteral("stockOutlineWhilePicking"), false).toBool());
    view_->setPickOutline(pickOutline->isChecked());
    connect(pickOutline, &QAction::toggled, this, [this](bool on) {
        QSettings().setValue(QStringLiteral("stockOutlineWhilePicking"), on);
        view_->setPickOutline(on);
    });
    command("view.stockOutlineWhilePicking", viewCategory, tr("Stock Outline While Picking"),
            pickOutline);
    QMenu* pathsMenu = viewMenu->addMenu(tr("&Toolpaths"));
    auto* pathsGroup = new QActionGroup(this);
    const struct {
        const char* id;
        const char* text;
    } pathModes[] = {{"view.toolpaths.all", QT_TR_NOOP("All Operations of the Setup")},
                     {"view.toolpaths.selected", QT_TR_NOOP("Selected Operation Only")},
                     {"view.toolpaths.hidden", QT_TR_NOOP("Hidden")}};
    for (int mode = 0; mode < 3; ++mode) {
        QAction* a = pathsMenu->addAction(tr(pathModes[mode].text), this, [this, mode] {
            toolpathMode_ = mode;
            QSettings().setValue(QStringLiteral("toolpathDisplay"), mode);
            refreshToolpathDisplay();
        });
        a->setCheckable(true);
        a->setChecked(mode == toolpathMode_);
        pathsGroup->addAction(a);
        toolpathModeActions_[mode] = a;
        // One key can toggle the toolpaths, or step through the modes.
        commands_.add(QString::fromLatin1(pathModes[mode].id), viewCategory,
                      tr("Toolpaths: %1").arg(tr(pathModes[mode].text)), a,
                      QStringLiteral("toolpaths"));
    }

    QMenu* help = menuBar()->addMenu(tr("&Help"));
    help->addAction(startHub);
    command("help.documentation", tr("Help"), tr("Documentation"),
            help->addAction(tr("&Documentation"), this, [] {
                QDesktopServices::openUrl(documentationUrl(kVersionString, buildInfo()));
            }));
    command("help.reportBug", tr("Help"), tr("Report a Bug"),
            help->addAction(tr("&Report a Bug..."), this, [this] {
                const document::Project& project = doc_->project();
                const auto id = currentSetupId();
                BugReportDialog(bugReportLines(project, id ? project.findSetup(*id) : nullptr),
                                this)
                    .exec();
            }));
    command("help.checkForUpdates", tr("Help"), tr("Check for Updates"),
            help->addAction(tr("Check for &Updates..."), this, &MainWindow::checkForUpdatesNow));
    command("help.about", tr("Help"), tr("About OxCAM"),
            help->addAction(tr("&About OxCAM"), this, [this] {
                QMessageBox::about(this, tr("About OxCAM"),
                                   tr("<b>OxCAM</b> %1<br>Clean-room open-source CAM.<br>"
                                      "Licensed under GPL-3.0-or-later.")
                                       .arg(version()));
            }));

    // What the commands do: the tooltips of their toolbar buttons (Simulate, pinned commands).
    const std::pair<const char*, const char*> tips[] = {
        {"file.new", QT_TR_NOOP("Start a new, empty project")},
        {"file.open", QT_TR_NOOP("Open a saved project (.ocam)")},
        {"file.save", QT_TR_NOOP("Save the project")},
        {"file.saveAs", QT_TR_NOOP("Save the project under a new name")},
        {"file.importStep", QT_TR_NOOP("Import a STEP model into the project")},
        {"file.startHub", QT_TR_NOOP("New and recent projects, STEP import, tips and what is new")},
        {"help.checkForUpdates",
         UpdateCheck::storePage().isEmpty()
             ? QT_TR_NOOP("Ask GitHub whether a newer release of OxCAM is out")
             : QT_TR_NOOP("Open OxCAM's page in the Microsoft Store")},
        {"edit.undo", QT_TR_NOOP("Undo the last change")},
        {"edit.redo", QT_TR_NOOP("Redo the change undone last")},
        {"edit.delete", QT_TR_NOOP("Delete the items selected in the project tree")},
        {"edit.copy", QT_TR_NOOP("Copy the toolpaths or the folder selected in the project tree")},
        {"edit.paste", QT_TR_NOOP("Paste what was copied: after the selected toolpath, at the end "
                                  "of the selected folder, or at the end of the selected setup")},
        {"edit.rename", QT_TR_NOOP("Rename the item selected in the project tree")},
        {"edit.preferences", QT_TR_NOOP("Units, language, keyboard shortcuts, toolbar buttons and "
                                        "the starting values of new operations")},
        {"setup.add", QT_TR_NOOP("Add a setup: a work coordinate system, stock and machine for a "
                                 "set of operations")},
        {"setup.simulate", QT_TR_NOOP("Simulate the current setup on its stock: material "
                                      "removal, gouges and machine collisions")},
        {"setup.post", QT_TR_NOOP("Choose the post and its options, then post process the "
                                  "current setup into an NC program for its machine")},
        {"setup.postSelected", QT_TR_NOOP("Post only the toolpaths selected in the project tree, "
                                          "of one setup, as a complete program; those turned "
                                          "off are not posted")},
        {"setup.regenerate", QT_TR_NOOP("Generate the toolpaths of the current setup again")},
        {"sketch.new", QT_TR_NOOP("Draw a boundary sketch: on the flat face picked in the view, "
                                  "or on the current setup's XY plane")},
        {"tools.toolLibraries", QT_TR_NOOP("The project's tools and your tool libraries: edit "
                                           "them, copy tools and holders into the project and "
                                           "choose the default library")},
        {"tools.projectTools", QT_TR_NOOP("Edit the tools this project uses")},
        {"tools.snippetLibrary",
         QT_TR_NOOP("Your G-code templates for G-code inserts: new, edit, delete, duplicate, "
                    "import and export")},
        {"tools.postLibrary",
         QT_TR_NOOP("The post processors: built in, your own and the project's; copy, rename, "
                    "delete, import, export and edit their JavaScript")},
        {"tools.machineLibrary", QT_TR_NOOP("Your machine definitions: kinematics, travel, "
                                            "spindle, feeds and collision parts")},
        {"tools.workholdingLibrary",
         QT_TR_NOOP("Your workholding (vises, chucks and their jaws, collets, fixture plates and "
                    "dovetails): bodies from STEP files, the moving members and their range, for "
                    "the setups to hold the stock in")},
        {"view.simulation", QT_TR_NOOP("Show or hide the simulation panel")},
        {"view.fitAll", QT_TR_NOOP("Fit the whole model in the view")},
    };
    for (const auto& [id, tip] : tips) {
        if (const Command* c = commands_.find(QString::fromLatin1(id))) {
            c->action->setToolTip(formatToolTip(tr(tip), c->label));
        }
    }
    commands_.applyShortcuts(); // keys commands share step through them
    createToolBar();
}

namespace {
struct OperationEntry {
    const char* type;
    const char* label; ///< In menus.
    const char* name;  ///< Of the new operation.
    /// A G-code insert's kind (issue #247): its "kind" parameter, and its own command.
    const char* kind = nullptr;
};
struct OperationGroup {
    const char* title;
    const char* tip; ///< What the group's operations are for.
    std::vector<OperationEntry> entries;
};
const std::vector<OperationGroup>& operationGroups() {
    static const std::vector<OperationGroup> groups = {
        {QT_TRANSLATE_NOOP("ocam::gui::MainWindow", "2D"),
         QT_TRANSLATE_NOOP(
             "ocam::gui::MainWindow",
             "Machining from above: facing, pockets, contours, chamfers, traces along edges, "
             "plunge roughing, and bores and threads milled on a helix"),
         {{"facing", QT_TRANSLATE_NOOP("ocam::gui::MainWindow", "Facing"),
           QT_TRANSLATE_NOOP("ocam::gui::MainWindow", "Facing")},
          {"pocket2d", QT_TRANSLATE_NOOP("ocam::gui::MainWindow", "2D pocket"),
           QT_TRANSLATE_NOOP("ocam::gui::MainWindow", "Pocket")},
          {"contour2d", QT_TRANSLATE_NOOP("ocam::gui::MainWindow", "2D contour"),
           QT_TRANSLATE_NOOP("ocam::gui::MainWindow", "Contour")},
          {"chamfer2d", QT_TRANSLATE_NOOP("ocam::gui::MainWindow", "Chamfer"),
           QT_TRANSLATE_NOOP("ocam::gui::MainWindow", "Chamfer")},
          {"trace2d", QT_TRANSLATE_NOOP("ocam::gui::MainWindow", "2D trace"),
           QT_TRANSLATE_NOOP("ocam::gui::MainWindow", "Trace")},
          {"plunge_rough", QT_TRANSLATE_NOOP("ocam::gui::MainWindow", "Plunge roughing"),
           QT_TRANSLATE_NOOP("ocam::gui::MainWindow", "Plunge rough")},
          // They go around the hole on a helix or a circle: milling, not a cycle along the
          // tool's axis.
          {"bore", QT_TRANSLATE_NOOP("ocam::gui::MainWindow", "Bore"),
           QT_TRANSLATE_NOOP("ocam::gui::MainWindow", "Bore")},
          {"threadmill", QT_TRANSLATE_NOOP("ocam::gui::MainWindow", "Thread milling"),
           QT_TRANSLATE_NOOP("ocam::gui::MainWindow", "Thread mill")},
          {"backbore_interpolated",
           QT_TRANSLATE_NOOP("ocam::gui::MainWindow", "Back bore (interpolated)"),
           QT_TRANSLATE_NOOP("ocam::gui::MainWindow", "Interpolated back bore")}}},
        {QT_TRANSLATE_NOOP("ocam::gui::MainWindow", "Holes"),
         QT_TRANSLATE_NOOP(
             "ocam::gui::MainWindow",
             "Cycles that cut along the tool's axis: drilling, pecking, reaming and boring "
             "cycles, tapping, and back boring and chamfering"),
         {{"drill", QT_TRANSLATE_NOOP("ocam::gui::MainWindow", "Drilling"),
           QT_TRANSLATE_NOOP("ocam::gui::MainWindow", "Drill")},
          {"tap", QT_TRANSLATE_NOOP("ocam::gui::MainWindow", "Tapping"),
           QT_TRANSLATE_NOOP("ocam::gui::MainWindow", "Tap")},
          {"backbore", QT_TRANSLATE_NOOP("ocam::gui::MainWindow", "Back boring"),
           QT_TRANSLATE_NOOP("ocam::gui::MainWindow", "Back bore")}}},
        {QT_TRANSLATE_NOOP("ocam::gui::MainWindow", "3D"),
         QT_TRANSLATE_NOOP("ocam::gui::MainWindow",
                           "Machining 3D surfaces: roughing, then parallel, contour, waterline, "
                           "flat area, steep and shallow, and pencil finishing"),
         {{"zlevel_rough", QT_TRANSLATE_NOOP("ocam::gui::MainWindow", "3D roughing"),
           QT_TRANSLATE_NOOP("ocam::gui::MainWindow", "3D rough")},
          {"parallel3d", QT_TRANSLATE_NOOP("ocam::gui::MainWindow", "3D parallel finishing"),
           QT_TRANSLATE_NOOP("ocam::gui::MainWindow", "Parallel finish")},
          {"contour3d", QT_TRANSLATE_NOOP("ocam::gui::MainWindow", "3D contour finishing"),
           QT_TRANSLATE_NOOP("ocam::gui::MainWindow", "Contour finish")},
          {"waterline3d", QT_TRANSLATE_NOOP("ocam::gui::MainWindow", "3D waterline finishing"),
           QT_TRANSLATE_NOOP("ocam::gui::MainWindow", "Waterline")},
          {"flat3d", QT_TRANSLATE_NOOP("ocam::gui::MainWindow", "3D flat area finishing"),
           QT_TRANSLATE_NOOP("ocam::gui::MainWindow", "Flat areas")},
          {"steep_shallow3d",
           QT_TRANSLATE_NOOP("ocam::gui::MainWindow", "3D steep and shallow finishing"),
           QT_TRANSLATE_NOOP("ocam::gui::MainWindow", "Steep and shallow")},
          {"pencil3d", QT_TRANSLATE_NOOP("ocam::gui::MainWindow", "3D pencil finishing"),
           QT_TRANSLATE_NOOP("ocam::gui::MainWindow", "Pencil")},
          {"edgebreak3d", QT_TRANSLATE_NOOP("ocam::gui::MainWindow", "3D edge break"),
           QT_TRANSLATE_NOOP("ocam::gui::MainWindow", "Edge break")}}},
        {QT_TRANSLATE_NOOP("ocam::gui::MainWindow", "Multi-axis"),
         QT_TRANSLATE_NOOP("ocam::gui::MainWindow",
                           "Wrapped pockets and contours on the 4th axis or a lathe's C axis, and "
                           "simultaneous 5-axis finishing and swarf"),
         {{"rotary_pocket", QT_TRANSLATE_NOOP("ocam::gui::MainWindow", "Wrapped pocket"),
           QT_TRANSLATE_NOOP("ocam::gui::MainWindow", "Wrapped pocket")},
          {"rotary_contour", QT_TRANSLATE_NOOP("ocam::gui::MainWindow", "Wrapped contour"),
           QT_TRANSLATE_NOOP("ocam::gui::MainWindow", "Wrapped contour")},
          {"multiaxis_finish", QT_TRANSLATE_NOOP("ocam::gui::MainWindow", "5-axis finishing"),
           QT_TRANSLATE_NOOP("ocam::gui::MainWindow", "5-axis finish")},
          {"swarf5x", QT_TRANSLATE_NOOP("ocam::gui::MainWindow", "5-axis swarf"),
           QT_TRANSLATE_NOOP("ocam::gui::MainWindow", "Swarf")}}},
        {QT_TRANSLATE_NOOP("ocam::gui::MainWindow", "Turning"),
         QT_TRANSLATE_NOOP(
             "ocam::gui::MainWindow",
             "Lathe operations: facing, roughing, finishing, grooving, threading and parting off, "
             "pulling the bar, and drilling, tapping and reaming on the spindle axis"),
         {{"turn_face", QT_TRANSLATE_NOOP("ocam::gui::MainWindow", "Face"),
           QT_TRANSLATE_NOOP("ocam::gui::MainWindow", "Face")},
          {"turn_rough", QT_TRANSLATE_NOOP("ocam::gui::MainWindow", "Rough"),
           QT_TRANSLATE_NOOP("ocam::gui::MainWindow", "Rough turn")},
          {"turn_finish", QT_TRANSLATE_NOOP("ocam::gui::MainWindow", "Finish"),
           QT_TRANSLATE_NOOP("ocam::gui::MainWindow", "Finish turn")},
          {"turn_groove", QT_TRANSLATE_NOOP("ocam::gui::MainWindow", "Groove"),
           QT_TRANSLATE_NOOP("ocam::gui::MainWindow", "Groove")},
          {"turn_thread", QT_TRANSLATE_NOOP("ocam::gui::MainWindow", "Thread"),
           QT_TRANSLATE_NOOP("ocam::gui::MainWindow", "Thread")},
          {"turn_partoff", QT_TRANSLATE_NOOP("ocam::gui::MainWindow", "Part off"),
           QT_TRANSLATE_NOOP("ocam::gui::MainWindow", "Part off")},
          {"bar_pull", QT_TRANSLATE_NOOP("ocam::gui::MainWindow", "Bar pull"),
           QT_TRANSLATE_NOOP("ocam::gui::MainWindow", "Bar pull")},
          {"spindle_transfer", QT_TRANSLATE_NOOP("ocam::gui::MainWindow", "Sub-spindle transfer"),
           QT_TRANSLATE_NOOP("ocam::gui::MainWindow", "Transfer")},
          {"turn_soft_jaws", QT_TRANSLATE_NOOP("ocam::gui::MainWindow", "Bore soft jaws"),
           QT_TRANSLATE_NOOP("ocam::gui::MainWindow", "Bore soft jaws")}}},
        // Probing with a spindle probe (DL-0090).
        {QT_TRANSLATE_NOOP("ocam::gui::MainWindow", "Probing"),
         QT_TRANSLATE_NOOP("ocam::gui::MainWindow",
                           "A spindle probe: set a work offset from a surface, web, pocket, bore, "
                           "boss or corner, or check a feature against the model"),
         {{"probe_surface", QT_TRANSLATE_NOOP("ocam::gui::MainWindow", "Surface"),
           QT_TRANSLATE_NOOP("ocam::gui::MainWindow", "Probe surface")},
          {"probe_width", QT_TRANSLATE_NOOP("ocam::gui::MainWindow", "Web or pocket width"),
           QT_TRANSLATE_NOOP("ocam::gui::MainWindow", "Probe width")},
          {"probe_circle", QT_TRANSLATE_NOOP("ocam::gui::MainWindow", "Bore or boss centre"),
           QT_TRANSLATE_NOOP("ocam::gui::MainWindow", "Probe bore")},
          {"probe_corner", QT_TRANSLATE_NOOP("ocam::gui::MainWindow", "Outside or inside corner"),
           QT_TRANSLATE_NOOP("ocam::gui::MainWindow", "Probe corner")},
          {"probe_check", QT_TRANSLATE_NOOP("ocam::gui::MainWindow", "Feature check"),
           QT_TRANSLATE_NOOP("ocam::gui::MainWindow", "Feature check")}}},
        // G-code put into the program between operations (issue #247, DL-0122).
        {QT_TRANSLATE_NOOP("ocam::gui::MainWindow", "G-code"),
         QT_TRANSLATE_NOOP("ocam::gui::MainWindow",
                           "Put something into the program between two operations: a stop, a "
                           "dwell, a message, your own G-code, or a snippet from your library"),
         {{"nc_insert", QT_TRANSLATE_NOOP("ocam::gui::MainWindow", "Optional stop (M01)"),
           QT_TRANSLATE_NOOP("ocam::gui::MainWindow", "Optional stop"), "optional_stop"},
          {"nc_insert", QT_TRANSLATE_NOOP("ocam::gui::MainWindow", "Program stop (M00)"),
           QT_TRANSLATE_NOOP("ocam::gui::MainWindow", "Program stop"), "stop"},
          {"nc_insert", QT_TRANSLATE_NOOP("ocam::gui::MainWindow", "Dwell"),
           QT_TRANSLATE_NOOP("ocam::gui::MainWindow", "Dwell"), "dwell"},
          {"nc_insert", QT_TRANSLATE_NOOP("ocam::gui::MainWindow", "Comment or message"),
           QT_TRANSLATE_NOOP("ocam::gui::MainWindow", "Message"), "comment"},
          {"nc_insert", QT_TRANSLATE_NOOP("ocam::gui::MainWindow", "Raw G-code"),
           QT_TRANSLATE_NOOP("ocam::gui::MainWindow", "G-code"), "raw"},
          {"nc_insert", QT_TRANSLATE_NOOP("ocam::gui::MainWindow", "From snippet…"),
           QT_TRANSLATE_NOOP("ocam::gui::MainWindow", "Snippet"), "snippet"}}},
    };
    return groups;
}
} // namespace

void MainWindow::createOperationActions() {
    // One action per operation type, shared by the menus, the toolbar and the context menus, so
    // a key binding or a pin applies everywhere.
    for (std::size_t g = 0; g < operationGroups().size(); ++g) {
        const OperationGroup& group = operationGroups()[g];
        std::vector<QAction*>& actions = operationActions_.emplace_back();
        for (const OperationEntry& e : group.entries) {
            const QString type = QString::fromLatin1(e.type);
            const QString name = tr(e.name);
            const QString kind = e.kind ? QString::fromLatin1(e.kind) : QString();
            auto* a = new QAction(tr(e.label), this);
            a->setIconText(name); // on a pinned toolbar button
            // What the operation is for: in the menus, on a pinned button.
            const strategies::StrategyInfo* info = strategies::findStrategy(e.type);
            a->setToolTip(
                formatToolTip(info ? trStrategy(info->description) : QString(), tr(e.label)));
            connect(a, &QAction::triggered, this,
                    [this, type, name, kind] { addOperation(type, name, kind); });
            commands_.add(QStringLiteral("operation.") + type +
                              (kind.isEmpty() ? QString() : QLatin1Char('.') + kind),
                          tr("Add Operation: %1").arg(tr(group.title)), tr(e.label), a);
            actions.push_back(a);
            editActions_.push_back(a); // locked while simulating
        }
    }
}

void MainWindow::addOperationActions(QMenu* menu, std::size_t group) {
    for (QAction* a : operationActions_[group]) {
        menu->addAction(a);
    }
    // A lathe drills on its spindle axis with the same operations as a mill (DL-0043).
    if (std::string_view(operationGroups()[group].entries.front().type) != "turn_face") {
        return;
    }
    menu->addSeparator();
    for (std::size_t g = 0; g < operationGroups().size(); ++g) {
        const auto& entries = operationGroups()[g].entries;
        for (std::size_t k = 0; k < entries.size(); ++k) {
            const std::string_view type = entries[k].type;
            if (type == "drill" || type == "tap" || type == "bore") {
                menu->addAction(operationActions_[g][k]);
            }
        }
    }
}

void MainWindow::populateOperationMenu(QMenu* addOp, bool toolTips) {
    for (std::size_t g = 0; g < operationGroups().size(); ++g) {
        QMenu* menu = addOp->addMenu(tr(operationGroups()[g].title));
        menu->setToolTipsVisible(toolTips);
        addOperationActions(menu, g);
    }
}

void MainWindow::createToolBar() {
    // Sections with a caption under their buttons: toolpaths, simulation, stock display, and
    // the commands the user pinned.
    QToolBar* bar = addToolBar(tr("Main"));
    bar->setObjectName(QStringLiteral("mainToolBar"));
    bar->setMovable(false);
    // Checked toggles show a solid highlight, not the style's dotted pattern.
    bar->setStyleSheet(QStringLiteral(
        "QToolButton { padding: 4px 10px; border: none; border-radius: 5px; }"
        "QToolButton:hover { background: palette(midlight); }"
        "QToolButton:pressed { background: palette(mid); }"
        "QToolButton:checked { background: palette(highlight); color: palette(highlighted-text); }"
        "QToolButton::menu-indicator { image: none; }"));
    // Returns the row the buttons are in and the section's toolbar entries (box, separator).
    auto section = [&](const QString& title, const std::vector<QWidget*>& buttons) {
        auto* box = new QWidget(bar);
        auto* column = new QVBoxLayout(box);
        column->setContentsMargins(6, 3, 6, 1);
        column->setSpacing(1);
        auto* row = new QHBoxLayout;
        row->setSpacing(2);
        for (QWidget* w : buttons) {
            w->setMinimumHeight(30);
            row->addWidget(w);
        }
        column->addLayout(row);
        auto* caption = new QLabel(title, box);
        caption->setAlignment(Qt::AlignCenter);
        caption->setStyleSheet(QStringLiteral("color: palette(placeholder-text); font-size: 8pt;"));
        column->addWidget(caption);
        QAction* entry = bar->addWidget(box);
        QAction* separator = bar->addSeparator();
        return std::tuple{row, entry, separator};
    };
    auto actionButton = [&](QAction* action) {
        auto* button = new QToolButton(bar);
        button->setDefaultAction(action); // follows the action, checked state included
        return button;
    };
    std::vector<QWidget*> toolpathButtons;
    for (std::size_t g = 0; g < operationGroups().size(); ++g) {
        auto* button = new QToolButton(bar);
        button->setText(tr(operationGroups()[g].title) + QStringLiteral(" ▾"));
        button->setToolTip(
            formatToolTip(tr(operationGroups()[g].tip), tr(operationGroups()[g].title)));
        button->setPopupMode(QToolButton::InstantPopup);
        auto* menu = new QMenu(button);
        menu->setToolTipsVisible(true); // what each operation is for
        addOperationActions(menu, g);
        button->setMenu(menu);
        toolpathButtons.push_back(button);
        editWidgets_.push_back(button); // locked while simulating
    }
    section(tr("Toolpaths"), toolpathButtons);
    section(tr("Simulation"), {actionButton(simulateAction_)});
    showStockAction_->setIconText(tr("Show"));
    previewAction_->setIconText(tr("In-Process"));
    transparentStockAction_->setIconText(tr("Transparent"));
    section(tr("Stock"), {actionButton(showStockAction_), actionButton(previewAction_),
                          actionButton(transparentStockAction_)});
    // The View > Toolpaths modes: which operations' toolpaths the view draws.
    const char* const modeNames[] = {QT_TR_NOOP("All"), QT_TR_NOOP("Selected"),
                                     QT_TR_NOOP("Hidden")};
    const char* const modeTips[] = {
        QT_TR_NOOP("Show the toolpaths of every operation in the setup"),
        QT_TR_NOOP("Show the toolpath of the selected operation only"),
        QT_TR_NOOP("Hide all toolpaths")};
    std::vector<QWidget*> modeButtons;
    for (std::size_t mode = 0; mode < toolpathModeActions_.size(); ++mode) {
        QAction* a = toolpathModeActions_[mode];
        a->setIconText(tr(modeNames[mode]));
        a->setToolTip(formatToolTip(tr(modeTips[mode]), a->text()));
        modeButtons.push_back(actionButton(a));
    }
    section(tr("Toolpath Display"), modeButtons);
    const auto [row, entry, separator] = section(tr("Pinned"), {});
    pinnedRow_ = row;
    pinnedSection_ = {entry, separator};
    updatePinnedSection();
}

void MainWindow::updatePinnedSection() {
    while (QLayoutItem* item = pinnedRow_->takeAt(0)) {
        delete item->widget();
        delete item;
    }
    for (const QString& id : pinnedCommands()) {
        if (const Command* c = commands_.find(id)) {
            auto* button = new QToolButton;
            button->setDefaultAction(c->action);
            button->setMinimumHeight(30);
            pinnedRow_->addWidget(button);
        }
    }
    const bool any = pinnedRow_->count() > 0;
    for (QAction* a : pinnedSection_) {
        a->setVisible(any);
    }
}

void MainWindow::setDocument(std::unique_ptr<document::Document> doc) {
    if (placing_) {
        endPlacement(false);
    }
    if (sketching_) {
        endSketch(false);
    }
    if (doc_) {
        doc_->removeListener(listener_);
    }
    if (jobCancel_) {
        jobCancel_->requestCancel();
    }
    jobs_.clear();
    toolpaths_.clear();
    simPanel_->closeDocument();
    // Another document leaves simulation mode: the simulation shown was of the one before.
    simDock_->hide();
    setSimulationMode(false);
    doc_ = std::move(doc);
    listener_ = doc_->addListener([this] {
        simPanel_->markStale();
        scheduleRefresh();
        if (simPanel_->previewing() && previewTimer_) {
            previewTimer_->start(); // follow the edit with the preview
        }
    });
    panel_->setDocument(doc_.get());
    turretWindow_->setDocument(doc_.get());
    holdLock();
    tree_->clear(); // a new document starts with a fully expanded tree
    hiddenModels_.clear();
    view_->setModels({});
    refresh();
}

void MainWindow::holdLock() {
    const std::optional<std::filesystem::path>& path = doc_->path();
    if (agentLink_) {
        agentLink_->setProject(path); // agents find the window by its project
    }
    if (!path) {
        lock_.reset();
    } else if (!lock_ || lock_->project() != *path || !lock_->held()) {
        lock_.reset(); // the old file's first
        lock_ = std::make_unique<document::ProjectLock>(*path);
    }
    if (!lockWarning_) {
        lockWarning_ = new QLabel(this);
        statusBar()->addPermanentWidget(lockWarning_);
        lockWarning_->hide();
    }
    // Another OxCAM has it open: its lock stays its own. Said in the status bar for as long as
    // it is so, not in a dialog: opening goes on as it always has.
    const std::optional<document::LockOwner> other =
        lock_ ? lock_->heldBy() : std::optional<document::LockOwner>();
    if (other) {
        lockWarning_->setText(tr("%1 is also open in another OxCAM (process %2 on %3): saving "
                                 "here may overwrite its changes.")
                                  .arg(fromPath(path->filename()))
                                  .arg(other->pid)
                                  .arg(QString::fromStdString(other->computer)));
        lockWarning_->show();
    } else {
        lockWarning_->hide();
    }
}

void MainWindow::scheduleRefresh() {
    // Changes often come from widgets inside the panel that a refresh rebuilds, so refresh on
    // the next event loop iteration rather than inside their signal handlers.
    if (!refreshPending_) {
        refreshPending_ = true;
        QTimer::singleShot(0, this, [this] {
            refreshPending_ = false;
            refresh();
        });
    }
}

void MainWindow::refresh() {
    if (placing_ && !doc_->project().findSetup(placing_->setupId())) {
        endPlacement(false); // the setup it places is gone
        return;
    }
    if (sketching_ && !doc_->project().findSketch(sketchId_)) {
        endSketch(false); // the sketch it edits is gone
        return;
    }
    updateToolpaths();
    tree_->rebuild(doc_->project());
    panel_->showSelection(tree_->selection());
    turretWindow_->refresh();
    refreshView();
    undo_->setEnabled(doc_->canUndo() && !simulationMode_ && !placing_ && !sketching_);
    undo_->setText(doc_->canUndo() ? tr("&Undo %1").arg(QString::fromStdString(doc_->undoLabel()))
                                   : tr("&Undo"));
    redo_->setEnabled(doc_->canRedo() && !simulationMode_ && !placing_ && !sketching_);
    redo_->setText(doc_->canRedo() ? tr("&Redo %1").arg(QString::fromStdString(doc_->redoLabel()))
                                   : tr("&Redo"));
    updatePlacementUndo(); // placing: its own steps
    updateSketchUndo();
    updateTitle();
}

void MainWindow::toggleModelShown(const Uuid& model) {
    if (hiddenModels_.erase(model) == 0) {
        hiddenModels_.insert(model);
    }
    tree_->viewport()->update();
    refreshView();
}

void MainWindow::closeViseOnCarriedStock() {
    const std::optional<Uuid> id = currentSetupId();
    const document::Setup* setup = id ? doc_->project().findSetup(*id) : nullptr;
    if (closingVise_ || !setup || !document::closesOnCarriedStock(doc_->project(), *setup)) {
        return;
    }
    // Their toolpaths come first, each its own job.
    for (const document::Setup* source : document::stockSources(doc_->project(), *setup)) {
        if ((jobRunning_ && runningJob_.setupId == source->id) ||
            std::ranges::any_of(jobs_,
                                [&](const ToolpathJob& j) { return j.setupId == source->id; })) {
            return;
        }
    }
    if (!document::waitsForCarriedStock(*doc_, *setup)) {
        return;
    }
    closingVise_ = true;
    auto snapshot = std::make_shared<const document::Document>(doc_->snapshot());
    auto known = std::make_shared<bool>(false);
    auto cancel = std::make_shared<CancelToken>(); // when the window closes
    runInBackground(
        cancel,
        [snapshot, known, cancel, setupId = *id] {
            try {
                const document::Setup* s = snapshot->project().findSetup(setupId);
                document::workOutCarriedStock(*snapshot, *s, *cancel);
                *known = !document::waitsForCarriedStock(*snapshot, *s);
            } catch (const std::exception&) {
                // the setup's page says why it cannot be placed
            }
        },
        [this, known] {
            closingVise_ = false;
            if (*known && doc_) {
                if (!panel_->isAncestorOf(QApplication::focusWidget())) { // not under an edit
                    panel_->showSelection(tree_->selection());
                }
                refreshView();
            }
        });
}

void MainWindow::refreshView() {
    const bool orientRequested = std::exchange(orientRequested_, false);
    if (placing_) {
        return; // the view shows the machine
    }
    // The scene render() draws too (libs/view): a model's page shows every model, to place it
    // against any other (DL-0096), and the selected operation's own tool axis shows beside the
    // setup's WCS triad.
    view::ProjectSceneOptions options;
    options.setup = currentSetupId();
    const Selection selected = tree_->selection();
    options.allModels = selected.kind == Selection::Kind::Model;
    if (selected.kind == Selection::Kind::Operation) {
        options.operation = selected.id;
    }
    options.workholdingPickable = workholdingPickable_;
    options.onlyKeptStock = true; // closeViseOnCarriedStock() draws it again when it is known
    closeViseOnCarriedStock();
    view::ProjectScene scene = view::projectScene(*doc_, options);
    for (view::SceneModel& m : scene.models) {
        if (!hiddenModels_.contains(m.of ? m.of->model : m.id)) {
            continue;
        }
        // The setup's stock is Show Stock's to show or hide: hidden as a model, it takes no picks.
        if (scene.stock && scene.stock->model == m.id) {
            m.selectable = false;
        } else {
            m.hidden = true;
        }
    }
    const document::Setup* setup =
        options.setup ? doc_->project().findSetup(*options.setup) : nullptr;
    view_->setModels(scene.models);
    simPanel_->setCurrentSetup(setup ? std::optional(setup->id) : std::nullopt);
    view_->setStock(scene.stock, scene.stockLeft);
    view_->setWcs(scene.wcs);
    view_->setToolAxis(scene.toolAxis, tr("Tool axis"));
    // Standard views and the view cube follow the current setup's WCS, and how its machine stands
    // (DL-0077). Another machine's standing turns the view to it.
    const bool turned = view_->setReferenceFrame(scene.frame, scene.standing, scene.isometric);
    const document::Operation* op = selected.kind == Selection::Kind::Operation
                                        ? doc_->project().findOperation(selected.id)
                                        : nullptr;
    if (simulationMode_) {
        if (turned) {
            view_->snapView(view_->isometricView());
        }
    } else if (op) {
        // A double-click on an operation, or turning the selected one, turns the view to its tool
        // axis (#129): the machine's isometric view in the operation's own axes, the setup's
        // without an orientation. Selecting another operation (#448), editing or regenerating
        // one leaves the view where it is.
        const bool turnedOperation =
            orientedOperation_ == op->id && orientedTurns_ != op->orientation;
        orientedOperation_ = op->id;
        orientedTurns_ = op->orientation;
        if (orientRequested || turnedOperation || turned) {
            Mat3 axes = scene.frame;
            if (scene.toolAxis) {
                try {
                    axes = scene.toolAxis->normalized().toParent().linear();
                } catch (const Error&) {
                    // an invalid orientation keeps the setup's axes
                }
            }
            view_->snapIsometric(axes);
        }
    } else {
        orientedOperation_.reset();
        orientedTurns_.reset();
        if (turned) {
            view_->snapView(view_->isometricView());
        }
    }
    view_->setDisplayUnit(doc_->project().displayUnit);
    simPanel_->setDisplayUnit(doc_->project().displayUnit);
    refreshToolpathDisplay();
}

void MainWindow::updateToolpaths() {
    const document::Project& project = doc_->project();
    std::set<Uuid> live;
    bool holdersChanged = false;
    for (const auto& setup : project.setups) {
        for (const auto& op : setup.operations) {
            if (!op.enabled) {
                continue;
            }
            live.insert(op.id);
            const std::string key = document::toolpathInputKey(*doc_, setup, op);
            ToolpathEntry& entry = toolpaths_[op.id];
            if (entry.key == key) {
                // A block changed (its kind, its name) leaves the key: its warning is said anew.
                if (!entry.pending) {
                    holdersChanged = refreshHolderWarning(entry, setup, op) || holdersChanged;
                }
                continue;
            }
            entry = ToolpathEntry{key, nullptr, std::nullopt, std::nullopt, 0.0, QString(), true};
            std::erase_if(jobs_, [&](const ToolpathJob& j) { return j.operationId == op.id; });
            jobs_.push_back({op.id, setup.id, key});
        }
    }
    std::erase_if(toolpaths_, [&](const auto& item) { return !live.contains(item.first); });
    // In setup order (#200): an operation that works on the stock before it is generated after
    // the operations before it, each on the stock the ones before it leave.
    std::map<Uuid, std::size_t> order;
    for (const auto& setup : project.setups) {
        for (const auto& op : setup.operations) {
            order.emplace(op.id, order.size());
        }
    }
    std::stable_sort(jobs_.begin(), jobs_.end(), [&](const ToolpathJob& a, const ToolpathJob& b) {
        return order[a.operationId] < order[b.operationId];
    });
    if (jobRunning_ && jobCancel_) {
        auto it = toolpaths_.find(runningJob_.operationId);
        if (it == toolpaths_.end() || it->second.key != runningJob_.key) {
            jobCancel_->requestCancel(); // its inputs changed: the result would be stale
        }
    }
    startNextToolpathJob();
    refreshToolpathData();
    if (holdersChanged) {
        panel_->refreshToolpathIssues();
        tree_->refreshStates();
    }
}

bool MainWindow::refreshHolderWarning(ToolpathEntry& entry, const document::Setup& setup,
                                      const document::Operation& op) {
    auto holder = document::holderWarning(doc_->project(), setup, op);
    if (!entry.path || holder == entry.holder) {
        return false;
    }
    auto path = std::make_shared<toolpath::Toolpath>(*entry.path);
    if (entry.holder) {
        std::erase(path->warnings, *entry.holder);
    }
    if (holder) {
        path->warnings.push_back(*holder);
    }
    entry.path = std::move(path);
    entry.holder = std::move(holder);
    return true;
}

void MainWindow::startNextToolpathJob() {
    if (doc_) {
        // Every setup's in-process stock is worked out in the background until it is complete
        // (#240), after opening and after every change. Generation comes first: a setup whose
        // toolpaths are being generated waits for them.
        std::set<Uuid> waiting;
        for (const ToolpathJob& j : jobs_) {
            waiting.insert(j.setupId);
        }
        if (jobRunning_) {
            waiting.insert(runningJob_.setupId);
        }
        simPanel_->computeInBackground(waiting);
    }
    if (jobRunning_ || jobs_.empty()) {
        return;
    }
    // The first job that does not wait for the stock (they are in setup order, so one waits only
    // for jobs ahead of it).
    auto next = std::find_if(jobs_.begin(), jobs_.end(),
                             [&](const ToolpathJob& j) { return waitsFor(j.operationId).empty(); });
    if (next == jobs_.end()) {
        next = jobs_.begin();
    }
    runningJob_ = *next;
    jobs_.erase(next);
    jobRunning_ = true;
    tree_->refreshStates(); // the next one generates, those after it still wait
    auto cancel = std::make_shared<CancelToken>();
    jobCancel_ = cancel;

    struct Result {
        std::shared_ptr<const toolpath::Toolpath> path;
        std::optional<toolpath::Stats> stats;
        double statsRapidRate = 0.0;
        std::optional<std::string> holder;
        QString error;
    };
    auto result = std::make_shared<Result>();
    auto snapshot = std::make_shared<const document::Document>(doc_->snapshot());
    const ToolpathJob job = runningJob_;
    runInBackground(
        cancel,
        [result, snapshot, job, cancel] {
            try {
                const document::Setup* setup = snapshot->project().findSetup(job.setupId);
                const document::Operation* op = snapshot->project().findOperation(job.operationId);
                if (!setup || !op) {
                    return;
                }
                NullProgress progress;
                // The snapshot shares the document's cache: toolpaths saved with the project
                // or generated before come back at once.
                result->path = document::cachedToolpath(*snapshot, *setup, *op, *cancel, progress);
                result->holder = document::holderWarning(snapshot->project(), *setup, *op);
                // Rapids at the rate of the setup's machine, where it says one.
                if (result->path) {
                    const toolpath::MachineLimits limits =
                        document::machineLimitsFor(snapshot->project(), *setup);
                    result->stats = toolpath::computeStats(*result->path, limits);
                    result->statsRapidRate = limits.rapidRate;
                }
            } catch (const OperationCancelled&) {
                // superseded
            } catch (const std::exception& e) {
                result->error = QString::fromUtf8(e.what());
            }
        },
        [this, result, job] {
            jobRunning_ = false;
            auto it = toolpaths_.find(job.operationId);
            if (it != toolpaths_.end() && it->second.key == job.key) {
                it->second.pending = false;
                it->second.path = result->path;
                it->second.holder = result->holder;
                // The blocks as they are now, not as the job's snapshot had them.
                const document::Setup* owner = nullptr;
                if (const document::Operation* op =
                        doc_->project().findOperation(job.operationId, &owner);
                    op && owner) {
                    (void)refreshHolderWarning(it->second, *owner, *op);
                }
                it->second.stats = result->stats;
                it->second.statsRapidRate = result->statsRapidRate;
                it->second.error = result->error;
                refreshToolpathDisplay();
                panel_->refreshToolpathIssues();
                tree_->refreshStates();
                refreshToolpathData();
            }
            startNextToolpathJob();
            closeViseOnCarriedStock();
        });
}

void MainWindow::refreshToolpathDisplay() {
    if (placing_) {
        return; // the view shows the machine
    }
    std::vector<OcctView::ToolpathView> views;
    const auto setupId = currentSetupId();
    const document::Setup* setup = setupId ? doc_->project().findSetup(*setupId) : nullptr;
    if (setup && !toolpathsHeldOff_) {
        const Selection selected = tree_->selection();
        // The selected operations, or a selected folder's (#194).
        const std::vector<Uuid> chosen = selectedOperations();
        const Transform3 wcsToProject = setup->wcs.toParent();
        for (const auto& op : setup->operations) {
            auto it = toolpaths_.find(op.id);
            const bool isSelected = std::find(chosen.begin(), chosen.end(), op.id) != chosen.end();
            if (toolpathMode_ == 2 || (toolpathMode_ == 1 && !isSelected)) {
                continue;
            }
            if (op.enabled && it != toolpaths_.end() && it->second.path) {
                const bool emphasized = isSelected;
                // In a pattern folder (#220): its copies at the other instances, fainter.
                std::vector<Transform3> copies;
                if (!document::enclosingPatterns(*setup, op).empty()) {
                    try {
                        for (const document::MachiningStep& step :
                             document::patternCopies(*doc_, *setup, op)) {
                            if (!step.original()) {
                                copies.push_back(step.transform);
                            }
                        }
                    } catch (const Error&) {
                        copies.clear(); // its toolpath says why (generating refuses)
                    }
                }
                views.push_back({op.id, it->second.path, wcsToProject, emphasized, copies});
            }
        }
    }
    view_->setToolpaths(views);
}

void MainWindow::refreshStockStates() {
    std::map<Uuid, ProjectTree::StockState> states;
    if (doc_) {
        using Progress = SimulationPanel::StockProgress;
        using State = ProjectTree::StockState;
        for (const auto& [id, progress] : simPanel_->stockProgress()) {
            states[id] = progress == Progress::Ready       ? State::Ready
                         : progress == Progress::Computing ? State::Computing
                         : progress == Progress::Waiting   ? State::Waiting
                         : progress == Progress::Failed    ? State::Failed
                                                           : State::NotComputed;
        }
    }
    if (states == stockStates_) {
        return;
    }
    stockStates_ = std::move(states);
    tree_->refreshStates();
}

ProjectTree::OperationState MainWindow::toolpathState(const Uuid& operationId) const {
    using State = ProjectTree::OperationState;
    auto it = toolpaths_.find(operationId);
    if (it == toolpaths_.end()) {
        return State::None; // disabled or not generated
    }
    if (it->second.pending) {
        // The job running now; one queued to replace it (its inputs changed) may wait.
        const bool running = jobRunning_ && runningJob_.operationId == operationId &&
                             runningJob_.key == it->second.key;
        return !running && !waitsFor(operationId).empty() ? State::WaitingForStock
                                                          : State::Generating;
    }
    if (!it->second.error.isEmpty()) {
        return State::Error;
    }
    if (!it->second.path) {
        return State::None;
    }
    // A contact with the fixtures or workholding is not posted (DL-0106): an error, though the
    // toolpath shows; closer than the clearance a warning.
    if (it->second.path->hasFixtureContact()) {
        return State::Error;
    }
    return it->second.path->warnings.empty() && it->second.path->fixtureHits.empty()
               ? State::Ready
               : State::Warning;
}

std::vector<const document::Operation*> MainWindow::waitsFor(const Uuid& operationId) const {
    std::vector<const document::Operation*> out;
    const document::Setup* owner = nullptr;
    const document::Operation* op = doc_->project().findOperation(operationId, &owner);
    if (!op || !owner || !document::dependsOnStockBefore(*doc_, *owner, *op)) {
        return out;
    }
    for (const document::Operation& other : owner->operations) {
        if (other.id == operationId) {
            break;
        }
        const auto it = toolpaths_.find(other.id);
        if (other.enabled && it != toolpaths_.end() && it->second.pending) {
            out.push_back(&other);
        }
    }
    return out;
}

ProjectTree::OperationInfo MainWindow::operationInfo(const Uuid& operationId) const {
    ProjectTree::OperationInfo info;
    const document::Project& p = doc_->project();
    const document::Setup* owner = nullptr;
    const document::Operation* op = p.findOperation(operationId, &owner);
    if (!op) {
        return info;
    }
    const auto row = [](const QString& label, const QString& value) {
        return QStringLiteral("<tr><td style='padding-right:10px'><b>%1</b></td><td>%2</td></tr>")
            .arg(label.toHtmlEscaped(), value.toHtmlEscaped());
    };
    QString rows;
    const strategies::StrategyInfo* strategy = strategies::findStrategy(op->type);
    rows +=
        row(tr("Type"), strategy ? trStrategy(strategy->label) : QString::fromStdString(op->type));
    if (const tooling::Tool* tool = op->toolId ? p.tools.findTool(*op->toolId) : nullptr) {
        rows += row(
            tr("Tool"),
            QStringLiteral("T%1  %2").arg(tool->number).arg(QString::fromStdString(tool->name)));
        if (const tooling::CuttingPreset* preset =
                op->presetId ? tool->findPreset(*op->presetId) : nullptr) {
            rows += row(tr("Cutting preset"), QString::fromStdString(preset->name));
        }
    }
    QString notes;
    const auto it = toolpaths_.find(operationId);
    if (!op->enabled || it == toolpaths_.end()) {
        rows += row(tr("Toolpath"), tr("Disabled: no toolpath"));
    } else if (it->second.pending &&
               toolpathState(operationId) == ProjectTree::OperationState::WaitingForStock) {
        // Named: the operations whose toolpaths the stock it works on waits for (#200).
        QStringList names;
        for (const document::Operation* before : waitsFor(operationId)) {
            names << QString::fromStdString(before->name);
        }
        rows += row(tr("Toolpath"), tr("Waiting for the in-process stock"));
        notes += QStringLiteral("<p>%1</p>")
                     .arg(tr("Generated again once %1 %2 generated: it works on the stock they "
                             "leave.")
                              .arg(names.join(QStringLiteral(", ")),
                                   names.size() == 1 ? tr("is") : tr("are"))
                              .toHtmlEscaped());
    } else if (it->second.pending) {
        rows += row(tr("Toolpath"), tr("Generating…"));
    } else if (!it->second.error.isEmpty()) {
        rows += row(tr("Toolpath"), tr("Not generated"));
        notes += QStringLiteral("<p style='color:#c0392b'>⚠ %1</p>")
                     .arg(it->second.error.toHtmlEscaped());
    } else if (const auto& path = it->second.path) {
        // Rapids at the rate of the setup's machine, where it says one.
        const toolpath::MachineLimits limits =
            owner ? document::machineLimitsFor(p, *owner) : toolpath::MachineLimits{};
        if (!it->second.stats || it->second.statsRapidRate != limits.rapidRate) {
            it->second.stats = toolpath::computeStats(*path, limits);
            it->second.statsRapidRate = limits.rapidRate;
        }
        const toolpath::Stats& stats = *it->second.stats;
        // In a pattern folder it is machined at every instance (DL-0121): the tree's times
        // count them all.
        const std::size_t times = owner ? document::timesMachined(*doc_, *owner, *op) : 1;
        info.seconds = stats.totalTime * static_cast<double>(times);
        if (times > 1) {
            rows += row(tr("Estimated time"), tr("%1 × %2 = %3")
                                                  .arg(formatRunTime(stats.totalTime))
                                                  .arg(times)
                                                  .arg(formatRunTime(*info.seconds)));
            rows += row(tr("Machined"), tr("%n time(s), at each instance of its pattern", nullptr,
                                           static_cast<int>(times)));
        } else {
            rows += row(tr("Estimated time"), formatRunTime(stats.totalTime));
        }
        rows += row(tr("Moves"), QString::number(stats.moveCount));
        rows += row(tr("Feed length"), formatLength(stats.cutLength, p.displayUnit));
        rows += row(tr("Rapid length"), formatLength(stats.rapidLength, p.displayUnit));
        if (!path->warnings.empty()) {
            notes += QStringLiteral("<p><b>%1</b></p><ul style='margin-left:-20px'>")
                         .arg(tr("Warnings").toHtmlEscaped());
            for (const auto& w : path->warnings) {
                notes +=
                    QStringLiteral("<li>%1</li>").arg(QString::fromStdString(w).toHtmlEscaped());
            }
            notes += QStringLiteral("</ul>");
        }
        if (!path->fixtureHits.empty()) {
            // Where it reaches the workholding or the part (DL-0106, DL-0114): the places are
            // listed in its page.
            const bool contact = path->hasFixtureContact();
            const QString bodies =
                QString::fromStdString(document::fixtureHitBodies(path->fixtureHits, contact));
            notes +=
                QStringLiteral("<p><b>%1</b></p><ul style='margin-left:-20px'>")
                    .arg((contact ? tr("Runs into %1").arg(bodies) : tr("Close to %1").arg(bodies))
                             .toHtmlEscaped());
            for (const std::string& m :
                 document::fixtureHitMessages(path->fixtureHits, p.displayUnit)) {
                notes +=
                    QStringLiteral("<li>%1</li>").arg(QString::fromStdString(m).toHtmlEscaped());
            }
            notes += QStringLiteral("</ul>");
        }
    }
    // Its in-process stock (#251): where the background computation has got.
    if (const auto stock = stockStates_.find(operationId);
        stock != stockStates_.end() && owner && op->enabled) {
        using State = ProjectTree::StockState;
        QString text;
        switch (stock->second) {
        case State::Ready:
            text = tr("Ready");
            break;
        case State::Computing:
            text = tr("Computing…");
            break;
        case State::Waiting: {
            // Its place among the setup's operations that are simulated.
            int place = 0;
            int count = 0;
            for (const document::Operation& o : owner->operations) {
                if (stockStates_.contains(o.id)) {
                    ++count;
                    place = o.id == operationId ? count : place;
                }
            }
            text = tr("Waiting (operation %1 of %2)").arg(place).arg(count);
            break;
        }
        case State::Failed:
            text = tr("Not simulated (see the simulation)");
            break;
        case State::NotComputed:
        case State::Unknown:
            text = tr("Not computed");
            break;
        }
        rows += row(tr("In-process stock"), text);
    }
    info.tooltip = QStringLiteral("<p><b>%1</b></p><table>%2</table>%3")
                       .arg(QString::fromStdString(op->name).toHtmlEscaped(), rows, notes);
    return info;
}

void MainWindow::showToolpathData(const Uuid& operationId) {
    QPointer<ToolpathDataDialog>& window = toolpathData_[operationId];
    if (!window) {
        window = new ToolpathDataDialog(this);
    }
    QPointer<ToolpathDataDialog> shown = window; // the refresh may tidy the map
    refreshToolpathData();
    if (shown) {
        shown->show();
        shown->raise();
        shown->activateWindow();
    }
}

void MainWindow::refreshToolpathData() {
    for (auto it = toolpathData_.begin(); it != toolpathData_.end();) {
        ToolpathDataDialog* window = it->second;
        const document::Operation* op = window ? doc_->project().findOperation(it->first) : nullptr;
        if (!op) {
            if (window) {
                window->close(); // the operation is gone (deleted, or another project opened)
            }
            it = toolpathData_.erase(it);
            continue;
        }
        window->setOperationName(QString::fromStdString(op->name));
        const auto entry = toolpaths_.find(op->id);
        if (!op->enabled) {
            window->showMessage(tr("This operation is disabled, so it has no toolpath. Turn on "
                                   "Enabled in its right-click menu to generate one."));
        } else if (entry == toolpaths_.end() || entry->second.pending) {
            window->showMessage(
                tr("Generating the toolpath… Its moves show here when it is done."));
        } else if (!entry->second.error.isEmpty()) {
            window->showMessage(tr("This operation has no toolpath, because it could not be "
                                   "generated:\n\n%1")
                                    .arg(entry->second.error));
        } else if (!entry->second.path) {
            window->showMessage(tr("This operation has no toolpath yet. Use Regenerate Toolpath "
                                   "in its right-click menu."));
        } else if (entry->second.path->isEmpty()) {
            QString text = tr("This operation's toolpath has no moves.");
            for (const auto& w : entry->second.path->warnings) {
                text += QStringLiteral("\n• ") + QString::fromStdString(w);
            }
            window->showMessage(text);
        } else {
            window->showPath(entry->second.path, doc_->project().displayUnit);
        }
        ++it;
    }
}

void MainWindow::updateTitle() {
    const QString name = doc_->path() ? QFileInfo(fromPath(*doc_->path())).fileName()
                                      : QString::fromStdString(doc_->project().name);
    setWindowTitle(
        QStringLiteral("%1%2 - OxCAM %3")
            .arg(name, doc_->isModified() ? QStringLiteral(" *") : QString(), version()));
}

std::optional<Uuid> MainWindow::currentSetupId() const {
    const Selection s = tree_->selection();
    const document::Project& p = doc_->project();
    if (s.kind == Selection::Kind::Setup && p.findSetup(s.id)) {
        return s.id;
    }
    if (s.kind == Selection::Kind::Operation) {
        const document::Setup* owner = nullptr;
        if (p.findOperation(s.id, &owner)) {
            return owner->id;
        }
    }
    if (s.kind == Selection::Kind::Folder) {
        if (const document::Setup* owner = setupOfFolder(p, s.id)) {
            return owner->id;
        }
    }
    if (!p.setups.empty()) {
        return p.setups.front().id;
    }
    return std::nullopt;
}

void MainWindow::openFile(const QString& path) {
    if (path.endsWith(QStringLiteral(".ocam"), Qt::CaseInsensitive)) {
        openProject(path);
    } else if (path.endsWith(QStringLiteral(".ocamtools"), Qt::CaseInsensitive)) {
        openToolLibraryFile(path);
    } else {
        importStep(path);
    }
}

void MainWindow::openNextFile() {
    if (filesToOpen_.isEmpty()) {
        return;
    }
    if (QWidget* dialog = QApplication::activeModalWidget()) {
        // The start hub asks what to open: this is the answer. Any other dialog may be editing
        // the project, so the file waits until it closes (eventFilter).
        if (auto* hub = qobject_cast<StartHub*>(dialog)) {
            hub->reject();
        }
        return;
    }
    if (placing_ || sketching_) {
        return; // it is not in the project yet: endPlacement and endSketch go on from here
    }
    const QString path = filesToOpen_.takeFirst();
    if (!filesToOpen_.isEmpty()) {
        QTimer::singleShot(0, this, &MainWindow::openNextFile);
    }
    if (isMinimized()) {
        showNormal();
    }
    raise();
    activateWindow();
    if (path.endsWith(QStringLiteral(".ocam"), Qt::CaseInsensitive)) {
        std::error_code error;
        if (doc_->path() && std::filesystem::equivalent(*doc_->path(), toPath(path), error)) {
            // It is open here already, and stays: not replaced by one still loading.
            if (loadCancel_ && loadingProject_) {
                loadCancel_->requestCancel();
                loadCancel_.reset();
                statusBar()->clearMessage();
            }
            return;
        }
        if (!maybeSave()) {
            return;
        }
    }
    openFile(path);
}

void MainWindow::openToolLibraryFile(const QString& path) {
    const std::filesystem::path file(QFileInfo(path).absoluteFilePath().toStdU16String());
    try {
        tooling::loadToolLibrary(file);
    } catch (const Error& e) {
        QMessageBox::warning(this, tr("Tool Libraries"), QString::fromUtf8(e.what()));
        emit loadFinished(false);
        return;
    }
    // Listed as Import does, and shown once the window is up.
    ToolLibraries::add(file);
    QTimer::singleShot(0, this, [this, file] { editToolLibrary(file); });
    emit loadFinished(true);
}

std::unique_ptr<document::Document> MainWindow::newDocument() const {
    document::Project project;
    project.displayUnit = preferredUnit();
    return std::make_unique<document::Document>(std::move(project));
}

void MainWindow::newProject() {
    if (maybeSave()) {
        setDocument(newDocument());
    }
}

void MainWindow::openProjectDialog() {
    if (!maybeSave()) {
        return;
    }
    const QString path = QFileDialog::getOpenFileName(this, tr("Open project"), QString(),
                                                      tr("OxCAM projects (*.ocam)"));
    if (!path.isEmpty()) {
        openProject(path);
    }
}

void MainWindow::importStepDialog() {
    const QString path = QFileDialog::getOpenFileName(this, tr("Import STEP model"), QString(),
                                                      tr("STEP files (*.step *.stp *.STEP *.STP)"));
    if (!path.isEmpty()) {
        importStep(path);
    }
}

void MainWindow::importFixtureDialog(std::optional<Uuid> setupId) {
    if (!setupId) {
        setupId = currentSetupId();
    }
    const document::Setup* setup = setupId ? doc_->project().findSetup(*setupId) : nullptr;
    if (!setup) {
        QMessageBox::information(this, tr("Import fixture"),
                                 tr("Add a setup first: a fixture holds the part in a setup."));
        return;
    }
    const QString path = QFileDialog::getOpenFileName(
        this, tr("Import fixture into %1").arg(QString::fromStdString(setup->name)), QString(),
        tr("STEP files (*.step *.stp *.STEP *.STP)"));
    if (!path.isEmpty()) {
        importStep(path, setup->id);
    }
}

void MainWindow::importStep(const QString& path, std::optional<Uuid> fixtureFor) {
    if (loadCancel_) {
        loadCancel_->requestCancel();
    }
    auto cancel = std::make_shared<CancelToken>();
    loadCancel_ = cancel;
    loadingProject_ = false;
    statusBar()->showMessage(tr("Importing %1...").arg(QFileInfo(path).fileName()));
    QApplication::setOverrideCursor(kWaitCursor);

    struct Result {
        std::optional<document::ImportedModel> model;
        QString error;
    };
    auto result = std::make_shared<Result>();
    const std::filesystem::path file = toPath(path);
    runInBackground(
        cancel,
        [result, file, cancel] {
            try {
                NullProgress progress;
                result->model = document::importModelFile(file, *cancel, progress);
            } catch (const std::exception& e) {
                result->error = QString::fromUtf8(e.what());
            }
        },
        [this, result, cancel, path, fixtureFor] {
            QApplication::restoreOverrideCursor();
            if (loadCancel_ != cancel) {
                return; // superseded
            }
            loadCancel_.reset();
            if (!result->model) {
                statusBar()->showMessage(tr("Import failed"));
                QMessageBox::warning(this, tr("Import failed"),
                                     tr("Could not import %1:\n%2").arg(path, result->error));
                emit loadFinished(false);
                return;
            }
            // Imported in the background: the commands take the file from the document.
            doc_->keepImported(std::move(*result->model));
            const std::string pathText = path.toStdString();
            if (fixtureFor && doc_->project().findSetup(*fixtureFor)) {
                if (runCommand({}, "model.import",
                               Json{{"path", pathText}, {"fixture_of", fixtureFor->toString()}})
                        .is_null()) {
                    emit loadFinished(false);
                    return;
                }
                refresh();
                statusBar()->showMessage(
                    tr("Imported fixture %1 into %2")
                        .arg(QFileInfo(path).fileName(),
                             QString::fromStdString(doc_->project().findSetup(*fixtureFor)->name)));
                emit loadFinished(true);
                return;
            }
            const Json model = runCommand({}, "model.import", Json{{"path", pathText}});
            if (model.is_null()) {
                emit loadFinished(false);
                return;
            }
            if (doc_->project().setups.empty()) {
                runCommand({}, "setup.add", Json{{"model", model.at("id")}});
            }
            refresh();
            view_->fitAll();
            statusBar()->showMessage(tr("Imported %1").arg(QFileInfo(path).fileName()));
            emit loadFinished(true);
        });
}

void MainWindow::openProject(const QString& path) {
    if (loadCancel_) {
        loadCancel_->requestCancel();
    }
    auto cancel = std::make_shared<CancelToken>();
    loadCancel_ = cancel;
    loadingProject_ = true;
    statusBar()->showMessage(tr("Opening %1...").arg(QFileInfo(path).fileName()));
    QApplication::setOverrideCursor(kWaitCursor);

    struct Result {
        std::unique_ptr<document::Document> doc;
        QString error;
    };
    auto result = std::make_shared<Result>();
    const std::filesystem::path file = toPath(path);
    runInBackground(
        cancel,
        [result, file, cancel] {
            try {
                NullProgress progress;
                result->doc = std::make_unique<document::Document>(
                    document::Document::open(file, *cancel, progress));
            } catch (const std::exception& e) {
                result->error = QString::fromUtf8(e.what());
            }
        },
        [this, result, cancel, path] {
            QApplication::restoreOverrideCursor();
            if (loadCancel_ != cancel) {
                return;
            }
            loadCancel_.reset();
            if (!result->doc) {
                statusBar()->showMessage(tr("Open failed"));
                QMessageBox::warning(this, tr("Open failed"),
                                     tr("Could not open %1:\n%2").arg(path, result->error));
                emit loadFinished(false);
                return;
            }
            setDocument(std::move(result->doc));
            view_->fitAll();
            RecentProjects::add(path);
            statusBar()->showMessage(tr("Opened %1").arg(QFileInfo(path).fileName()));
            // What reading an older file changed that the user should check, said once
            // (DL-0097): not blocking the window.
            if (const auto& notes = doc_->openNotes(); !notes.empty()) {
                QStringList lines;
                for (const std::string& n : notes) {
                    lines << QString::fromStdString(n);
                }
                // The notes on drilling cycles and on parallel finishing say on their own what
                // changed.
                const bool alone =
                    std::all_of(notes.begin(), notes.end(), [&](const std::string& n) {
                        return n == doc_->drillCycleNote() || n == doc_->parallelNote();
                    });
                auto* box =
                    new QMessageBox(QMessageBox::Warning, tr("Check these operations"),
                                    alone ? lines.join(QStringLiteral("\n\n"))
                                          : tr("Opening %1 changed what these operations cut:")
                                                .arg(QFileInfo(path).fileName()),
                                    QMessageBox::Ok, this);
                box->setObjectName(QStringLiteral("openNotes"));
                if (!alone) {
                    box->setInformativeText(lines.join(QStringLiteral("\n\n")));
                }
                box->setAttribute(Qt::WA_DeleteOnClose);
                box->open();
            }
            emit loadFinished(true);
        });
}

bool MainWindow::save() {
    panel_->commitTyping(); // Ctrl+S with the focus in a field: what is typed is saved too
    if (!doc_->path()) {
        return saveAs();
    }
    try {
        doc_->save(*doc_->path());
        holdLock();
        RecentProjects::add(fromPath(*doc_->path()));
        statusBar()->showMessage(tr("Saved"));
        return true;
    } catch (const Error& e) {
        QMessageBox::warning(this, tr("Save failed"), QString::fromUtf8(e.what()));
        return false;
    }
}

bool MainWindow::saveAs() {
    panel_->commitTyping();
    const QString path = askSavePath();
    return !path.isEmpty() && saveTo(path);
}

QString MainWindow::askSavePath() {
    QString path = QFileDialog::getSaveFileName(this, tr("Save project"),
                                                QString::fromStdString(doc_->project().name) +
                                                    QStringLiteral(".ocam"),
                                                tr("OxCAM projects (*.ocam)"));
    if (!path.isEmpty() && !path.endsWith(QStringLiteral(".ocam"), Qt::CaseInsensitive)) {
        path += QStringLiteral(".ocam");
    }
    return path;
}

bool MainWindow::saveTo(const QString& path) {
    try {
        doc_->save(toPath(path));
        holdLock();
        RecentProjects::add(path);
        statusBar()->showMessage(tr("Saved %1").arg(QFileInfo(path).fileName()));
        return true;
    } catch (const Error& e) {
        QMessageBox::warning(this, tr("Save failed"), QString::fromUtf8(e.what()));
        return false;
    }
}

bool MainWindow::maybeSave() {
    if (doc_ && panel_) {
        panel_->commitTyping();
    }
    if (placing_) {
        placing_->commitTyping();
    }
    // What is edited in an open placement or sketch is not in the project yet.
    const bool placed = placing_ && placing_->changed();
    const bool sketched = sketching_ && sketching_->changed();
    if (!doc_ || (!doc_->isModified() && !placed && !sketched)) {
        return true;
    }
    const auto answer = QMessageBox::question(
        this, tr("Unsaved changes"),
        tr("Save changes to %1?").arg(QString::fromStdString(doc_->project().name)),
        QMessageBox::Save | QMessageBox::Discard | QMessageBox::Cancel);
    if (answer != QMessageBox::Save) {
        return answer == QMessageBox::Discard;
    }
    // The file first: cancelling there leaves the placement or sketch open, as it was.
    QString path;
    if (!doc_->path()) {
        path = askSavePath();
        if (path.isEmpty()) {
            return false;
        }
    }
    if ((placed && !endPlacement(true)) || (sketched && !endSketch(true))) {
        return false;
    }
    return path.isEmpty() ? save() : saveTo(path);
}

void MainWindow::simulateCurrentSetup() {
    const auto setupId = currentSetupId();
    if (!setupId) {
        statusBar()->showMessage(tr("Add a setup to simulate."));
        return;
    }
    // With one of the setup's operations selected, the simulation opens at its start.
    std::optional<Uuid> startAt;
    const Selection selected = tree_->selection();
    const document::Setup* owner = nullptr;
    if (selected.kind == Selection::Kind::Operation &&
        doc_->project().findOperation(selected.id, &owner) && owner && owner->id == *setupId) {
        startAt = selected.id;
    }
    // A folder's: at its first (#194).
    if (const std::vector<Uuid> ops = selectedOperations();
        selected.kind == Selection::Kind::Folder && !ops.empty()) {
        startAt = ops.front();
    }
    simDock_->show();
    simDock_->raise();
    simPanel_->simulate(*setupId, std::nullopt, startAt);
}

void MainWindow::showFixtureHit(const Uuid& operationId, int index) {
    const document::Setup* owner = nullptr;
    if (!doc_->project().findOperation(operationId, &owner) || !owner) {
        return;
    }
    const auto it = toolpaths_.find(operationId);
    if (it == toolpaths_.end() || !it->second.path || index < 0 ||
        static_cast<std::size_t>(index) >= it->second.path->fixtureHits.size()) {
        return;
    }
    // The simulation plays the toolpath with its canned cycles expanded and as the control
    // compensates it: the hit's move there.
    toolpath::Toolpath played = toolpath::expandCycles(*it->second.path);
    const document::Operation* op = doc_->project().findOperation(operationId);
    if (const tooling::Tool* tool =
            op->toolId ? doc_->project().tools.findTool(*op->toolId) : nullptr) {
        played = document::millCutPath(played, *tool);
    }
    const std::size_t move = played.fixtureHits[static_cast<std::size_t>(index)].firstMove;
    simDock_->show();
    simDock_->raise();
    simPanel_->simulate(owner->id, std::nullopt, operationId, move + 1);
}

void MainWindow::closeEvent(QCloseEvent* event) {
    if (maybeSave()) {
        filesToOpen_.clear(); // one that waited for a sketch or placement that Save finished
        event->accept();
    } else {
        event->ignore();
    }
}

bool MainWindow::eventFilter(QObject* watched, QEvent* event) {
    const QEvent::Type type = event->type();
    if (type == QEvent::FileOpen) {
        const QString file = static_cast<const QFileOpenEvent*>(event)->file();
        if (!file.isEmpty()) {
            askedToOpenFile_ = true;
            filesToOpen_ << file;
            openNextFile();
        }
        return true;
    }
    if (type == QEvent::WindowUnblocked && watched == this && !filesToOpen_.isEmpty()) {
        QTimer::singleShot(0, this, &MainWindow::openNextFile); // once the dialog is done
    }
    if ((type == QEvent::MouseButtonPress || type == QEvent::MouseButtonDblClick ||
         type == QEvent::MouseButtonRelease) &&
        watched->isWidgetType()) {
        auto* target = static_cast<QWidget*>(watched);
        const auto* mouse = static_cast<const QMouseEvent*>(event);
        // A click a widget ignores goes on to its parents as a copy of the event (same type,
        // place and time): only the widget clicked says where the click is.
        const ClickSeen seen{type, mouse->globalPosition(), mouse->timestamp()};
        const bool passedOn = lastClickTarget_ && seen.type == lastClick_.type &&
                              seen.at == lastClick_.at && seen.time == lastClick_.time &&
                              target->isAncestorOf(lastClickTarget_);
        if (!passedOn) {
            lastClick_ = seen;
            lastClickTarget_ = target;
            clickOutsideView(target, type != QEvent::MouseButtonRelease, mouse->button(), seen.at);
        }
    }
    return QMainWindow::eventFilter(watched, event);
}

void MainWindow::clickOutsideView(QWidget* target, bool press, Qt::MouseButton button,
                                  const QPointF& at) {
    if (!view_ || !panel_) {
        return;
    }
    // In `area`, or in a menu, popup or dialog opened from it (parents across windows).
    const auto within = [target](const QWidget* area) {
        for (const QWidget* w = target; w; w = w->parentWidget()) {
            if (w == area) {
                return true;
            }
        }
        return false;
    };
    if (!within(this) || within(view_)) {
        return; // another window's, or the view's own (orbit, pan, pick, its menu)
    }
    if (target == tree_->viewport() && tree_->isEyeClick(press, button, at)) {
        return; // a model shown or hidden (#570): the pick and what is selected stay
    }
    if (press) {
        // The property panel's own clicks (Done, Finish, the pick modes) leave picking on.
        if (!within(panel_)) {
            panel_->stopGeometryPick();
        }
        return;
    }
    // Opening a menu is no choice yet: a menu's action may use the selection. The release of
    // the click that opens a menu goes to that menu, over none of its actions, or (a context
    // menu that opens on the release) is the right button's.
    if (qobject_cast<QMenuBar*>(target) || button == Qt::RightButton || viewClearPosted_) {
        return;
    }
    if (auto* menu = qobject_cast<QMenu*>(target)) {
        const QAction* action = menu->actionAt(menu->mapFromGlobal(at.toPoint()));
        if (!action || action->menu() || action->isSeparator() || !action->isEnabled()) {
            return;
        }
    }
    viewClearPosted_ = true;
    QTimer::singleShot(0, this, [this] {
        viewClearPosted_ = false;
        if (!view_->selectedShapes().empty()) {
            view_->selectShapes({});
            // Its description goes too; a prompt or what the click said stays.
            if (statusBar()->currentMessage() == selectionText_) {
                statusBar()->clearMessage();
            }
        }
    });
}

void MainWindow::addSetup() {
    const document::Project& p = doc_->project();
    std::optional<Uuid> modelId;
    const Selection s = tree_->selection();
    if (s.kind == Selection::Kind::Model) {
        modelId = s.id;
    } else if (!p.models.empty()) {
        modelId = p.models.front().id;
    }
    const Json added =
        runCommand({}, "setup.add", Json{{"model", modelId ? modelId->toString() : std::string()}});
    if (added.is_null()) {
        return;
    }
    tree_->rebuild(doc_->project());
    tree_->select({Selection::Kind::Setup, *Uuid::parse(added.at("id").get<std::string>())});
}

void MainWindow::addOperation(const QString& type, const QString& name, const QString& kind) {
    if (kind == QStringLiteral("snippet")) {
        insertFromSnippet(); // the snippet chosen names it
        return;
    }
    std::optional<Uuid> setupId = currentSetupId();
    if (!setupId) {
        addSetup();
        setupId = currentSetupId();
        if (!setupId) {
            return;
        }
    }
    // The user's own starting values for this type (Edit > Preferences > Operation Defaults); an
    // insert's kind.
    Json parameters = operationDefaults(type.toStdString());
    if (!kind.isEmpty()) {
        parameters["kind"] = kind.toStdString();
    }
    const Json added = runCommand("Add " + name.toStdString(), "operation.add",
                                  Json{{"setup", setupId->toString()},
                                       {"type", type.toStdString()},
                                       {"name", name.toStdString()},
                                       {"parameters", parameters}});
    if (added.is_null()) {
        return;
    }
    tree_->rebuild(doc_->project());
    tree_->select({Selection::Kind::Operation, *Uuid::parse(added.at("id").get<std::string>())});
}

void MainWindow::insertFromSnippet() {
    SnippetLibraryDialog dialog(SnippetLibraryDialog::Mode::Choose, this);
    if (dialog.exec() != QDialog::Accepted || !dialog.chosen()) {
        return;
    }
    insertSnippet(*dialog.chosen());
}

void MainWindow::insertSnippet(const document::Snippet& snippet) {
    std::optional<Uuid> setupId = currentSetupId();
    if (!setupId) {
        addSetup();
        setupId = currentSetupId();
        if (!setupId) {
            return;
        }
    }
    // The project keeps its own copy (DL-0122): added the first time, and left as it is after,
    // when the project's copy is another version (its insert's page offers the library's).
    Json commands = Json::array();
    if (!doc_->project().findSnippet(snippet.id)) {
        commands.push_back(Json{{"command", "snippet.add"},
                                {"args", Json{{"fields", document::toJson(snippet)}}}});
    }
    commands.push_back(Json{{"command", "operation.add"},
                            {"args", Json{{"setup", setupId->toString()},
                                          {"type", std::string(document::kNcInsertType)},
                                          {"name", snippet.name},
                                          {"parameters", Json{{"kind", "snippet"},
                                                              {"snippet", snippet.id},
                                                              {"values", Json::object()}}}}}});
    const Json done = runBatch("Add " + snippet.name, commands);
    if (!done.is_object() || !done.contains("results") || done.at("results").empty() ||
        !done.at("results").back().contains("id")) {
        return;
    }
    tree_->rebuild(doc_->project());
    tree_->select({Selection::Kind::Operation,
                   *Uuid::parse(done.at("results").back().at("id").get<std::string>())});
}

void MainWindow::showSnippetLibrary() {
    SnippetLibraryDialog dialog(SnippetLibraryDialog::Mode::Edit, this);
    dialog.exec();
    panel_->showSelection(tree_->selection()); // an insert's page offers a newer library copy
}

PostsDialog::ProjectHooks MainWindow::postsHooks() {
    PostsDialog::ProjectHooks hooks;
    hooks.project = [this]() -> const document::Project* {
        return doc_ ? &doc_->project() : nullptr;
    };
    hooks.change = [this](const std::string& label,
                          const std::function<void(document::Project&)>& change) {
        return !simulationMode_ && changeProject(label, change);
    };
    hooks.locked = [this] {
        return simulationMode_;
    };
    return hooks;
}

void MainWindow::exportSetupSheet() {
    panel_->commitTyping(); // a field still being typed in (the part) is on the sheet too
    const QString written = gui::exportSetupSheet(this, *doc_);
    if (!written.isEmpty()) {
        statusBar()->showMessage(tr("Exported %1").arg(QDir::toNativeSeparators(written)));
    }
}

void MainWindow::showPostsLibrary() {
    PostsDialog dialog(postsHooks(), this);
    dialog.exec();
    panel_->showSelection(tree_->selection()); // the setup page lists the posts
}

void MainWindow::deleteSelected() {
    const Selection s = tree_->selection();
    const document::Project& p = doc_->project();
    switch (s.kind) {
    case Selection::Kind::Operation: {
        if (!s.several()) {
            runCommand("Delete operation", "operation.remove",
                       Json{{"operation", s.id.toString()}});
            break;
        }
        Json commands = Json::array();
        for (const Uuid& id : s.all()) {
            commands.push_back(Json{{"command", "operation.remove"},
                                    {"args", Json{{"operation", id.toString()}}}});
        }
        (void)runBatch(fmt::format("Delete {} operations", commands.size()), commands);
        break;
    }
    case Selection::Kind::Setup:
        runCommand("Delete setup", "setup.remove", Json{{"setup", s.id.toString()}});
        break;
    case Selection::Kind::Folder:
        deleteFolder(s.id);
        break;
    case Selection::Kind::Sketch:
        runCommand("Delete sketch", "sketch.remove", Json{{"sketch", s.id.toString()}});
        break;
    case Selection::Kind::Tool: {
        const bool used =
            std::any_of(p.setups.begin(), p.setups.end(), [&](const document::Setup& st) {
                return std::any_of(st.operations.begin(), st.operations.end(),
                                   [&](const document::Operation& o) { return o.toolId == s.id; });
            });
        if (used && QMessageBox::question(this, tr("Delete tool"),
                                          tr("Operations use this tool. Delete it anyway?")) !=
                        QMessageBox::Yes) {
            return;
        }
        // Its operations are left without a tool (and say so), not with a missing one.
        runCommand("Delete tool", "tool.remove", Json{{"tool", s.id.toString()}});
        break;
    }
    case Selection::Kind::Model:
        if (QMessageBox::question(this, tr("Remove model"),
                                  tr("Remove this model from the project? Setups and operations "
                                     "that use it lose it too.")) == QMessageBox::Yes) {
            runCommand({}, "model.remove", Json{{"model", s.id.toString()}}); // "Remove <name>"
        }
        break;
    default:
        break;
    }
}

void MainWindow::postProcessSetup() {
    const auto setupId = currentSetupId();
    if (!setupId) {
        QMessageBox::information(this, tr("Post process"),
                                 tr("Add a setup with operations first."));
        return;
    }
    postProcess(*setupId, {});
}

void MainWindow::postSelected() {
    const std::vector<Uuid> ids = selectedOperations();
    const document::Project& p = doc_->project();
    if (ids.empty()) {
        QMessageBox::information(this, tr("Post Selected"),
                                 tr("Select the toolpaths to post in the project tree first."));
        return;
    }
    // One program is one setup's, as Post Process posts it.
    std::vector<Uuid> setups;
    bool anyOn = false;
    for (const Uuid& id : ids) {
        const document::Setup* owner = nullptr;
        if (const document::Operation* op = p.findOperation(id, &owner)) {
            anyOn = anyOn || op->enabled;
            if (std::find(setups.begin(), setups.end(), owner->id) == setups.end()) {
                setups.push_back(owner->id);
            }
        }
    }
    if (setups.size() > 1) {
        QMessageBox::information(
            this, tr("Post Selected"),
            tr("The selected toolpaths are in %1 setups. A program is one setup's: select "
               "toolpaths of one setup to post them.")
                .arg(setups.size()));
        return;
    }
    if (!anyOn) {
        QMessageBox::information(this, tr("Post Selected"),
                                 tr("The selected toolpaths are turned off, and toolpaths turned "
                                    "off are not posted. Turn on the ones to post."));
        return;
    }
    postProcess(setups.front(), ids);
}

void MainWindow::postProcess(const Uuid& setupId, const std::vector<Uuid>& only) {
    // Choose the post and set its options first; they are stored with the setup (one undo step)
    // so the project posts the same anywhere.
    if (!configurePost(setupId, true)) {
        return;
    }
    const document::Setup* setup = doc_->project().findSetup(setupId);
    if (!setup) {
        return;
    }
    // A program of some of the setup's toolpaths says so in its name (#140).
    const QString name =
        QString::fromStdString(doc_->project().name + "_" + setup->name +
                               (only.empty() ? std::string() : std::string("_partial")))
            .replace(QLatin1Char(' '), QLatin1Char('_'));
    statusBar()->showMessage(tr("Post processing %1...").arg(QString::fromStdString(setup->name)));

    struct Result {
        document::PostOutput output;
        QString error;
        bool cancelled = false;
    };
    auto result = std::make_shared<Result>();
    auto snapshot = std::make_shared<const document::Document>(doc_->snapshot());
    const Uuid id = setupId;
    const machine::Machine machine = document::machineFor(doc_->project(), *setup);
    // Operations whose toolpaths are not generated yet are generated first: that can take a
    // while, so the progress shows what it does (#268) and the post can be cancelled.
    auto cancel = std::make_shared<CancelToken>();
    auto fraction = std::make_shared<std::atomic<double>>(0.0);
    auto stage = std::make_shared<SharedStage>();
    auto* progressDialog =
        new QProgressDialog(tr("Post processing %1...").arg(QString::fromStdString(setup->name)),
                            tr("Cancel"), 0, 1000, this);
    progressDialog->setWindowTitle(tr("Post process"));
    progressDialog->setWindowModality(Qt::WindowModal);
    progressDialog->setMinimumDuration(300);
    progressDialog->setAutoClose(false);
    progressDialog->setAutoReset(false);
    progressDialog->setValue(0); // shows after the minimum duration unless finished by then
    auto* poll = new QTimer(progressDialog);
    connect(poll, &QTimer::timeout, progressDialog, [progressDialog, fraction, stage] {
        if (const std::string now = stage->get(); !now.empty()) {
            const QString text = QString::fromStdString(now) + QStringLiteral("…");
            if (progressDialog->labelText() != text) {
                progressDialog->setLabelText(text);
            }
        }
        progressDialog->setValue(static_cast<int>(1000.0 * fraction->load()));
    });
    poll->start(100);
    // Cancel hides the dialog; it stays hidden (no more progress) until the post stops.
    connect(progressDialog, &QProgressDialog::canceled, this, [cancel, poll] {
        cancel->requestCancel();
        poll->stop();
    });
    runInBackground(
        cancel,
        [result, snapshot, id, machine, cancel, fraction, stage, only,
         postLibrary = PostLibrary::folder()] {
            try {
                StagedProgress progress(fraction, stage);
                // The setup's post and option values.
                result->output = document::postSetup(*snapshot, id, machine, *cancel, progress,
                                                     only, postLibrary);
            } catch (const OperationCancelled&) {
                result->cancelled = true;
            } catch (const std::exception& e) {
                result->error = QString::fromUtf8(e.what());
            }
        },
        [this, result, name, progressDialog, poll] {
            // Closed now, its timers stopped, so that nothing shows it again during the program
            // dialog's own loop. Deleted later, never here: a window-modal progress dialog runs
            // the event loop inside setValue, so this can run inside its poll's setValue, which
            // would go on with a deleted dialog.
            poll->stop();
            QObject::disconnect(progressDialog, &QProgressDialog::canceled, nullptr, nullptr);
            progressDialog->cancel(); // hides it and stops its own timer to show itself
            progressDialog->hide();
            progressDialog->deleteLater();
            if (result->cancelled) {
                statusBar()->showMessage(tr("Post processing cancelled"));
                return;
            }
            const document::PostOutput& out = result->output;
            if (!result->error.isEmpty() || !out.ok()) {
                QStringList errors;
                for (const auto& e : out.errors) {
                    errors << QString::fromStdString(e);
                }
                if (!result->error.isEmpty()) {
                    errors << result->error;
                }
                statusBar()->showMessage(tr("Post processing failed"));
                QMessageBox::warning(
                    this, tr("Post process"),
                    tr("The program was not posted:\n\n%1").arg(errors.join(QLatin1Char('\n'))));
                return;
            }
            QStringList warnings;
            for (const auto& w : out.warnings) {
                warnings << QString::fromStdString(w);
            }
            statusBar()->showMessage(tr("Posted %1").arg(name));
            PostDialog dialog(QString::fromStdString(out.gcode), warnings, name,
                              QString::fromStdString(out.extension), this);
            dialog.exec();
        });
}

bool MainWindow::configurePost(const Uuid& setupId, bool forPosting) {
    const document::Setup* setup = doc_->project().findSetup(setupId);
    if (!setup) {
        return false;
    }
    if (const std::string problem = document::machineProblem(doc_->project(), *setup);
        !problem.empty()) {
        QMessageBox::warning(this, tr("Post process"), QString::fromStdString(problem));
        return false;
    }
    PostProcessDialog settings(
        doc_->project(), setupId,
        forPosting ? PostProcessDialog::Mode::Post : PostProcessDialog::Mode::Configure, this);
    if (settings.exec() != QDialog::Accepted) {
        return false;
    }
    // The setup may have gone while the dialog was open.
    const document::Setup* still = doc_->project().findSetup(setupId);
    if (!still) {
        return false;
    }
    document::Project changed = doc_->project();
    if (settings.apply(changed)) {
        const std::string setupName = still->name;
        changeProject("Post settings of " + setupName,
                      [&](document::Project& p) { settings.apply(p); });
    }
    return true;
}

void MainWindow::updateStockPreview() {
    const Selection s = tree_->selection();
    const document::Setup* owner = nullptr;
    // Show off: no stock, the in-process one included (#179).
    const bool on = previewAction_ && previewAction_->isChecked() && showStockAction_ &&
                    showStockAction_->isChecked() && doc_ && s.kind == Selection::Kind::Operation &&
                    doc_->project().findOperation(s.id, &owner) && owner;
    // On, the in-process stock or none while it is computed, never the initial stock (#238).
    view_->setInProcessStock(on);
    if (!on) {
        simPanel_->stopPreview();
        return;
    }
    simPanel_->previewOperation(owner->id, s.id);
    if (simPanel_->previewWaiting()) {
        statusBar()->showMessage(
            tr("Simulating the stock up to %1…")
                .arg(QString::fromStdString(doc_->project().findOperation(s.id)->name)));
    }
}

void MainWindow::showToolLibraries() {
    openToolLibraryWindow(false, std::nullopt);
}

void MainWindow::openToolLibraries() {
    // On the project's tools, which tools and holders are copied to; while simulating, when
    // they cannot be edited, on the default library.
    openToolLibraryWindow(true, std::nullopt);
}

void MainWindow::editToolLibrary(const std::filesystem::path& file) {
    openToolLibraryWindow(false, file);
}

void MainWindow::chooseLibraryTool(const Uuid& operationId) {
    openToolLibraryWindow(false, std::nullopt, operationId);
}

void MainWindow::editOperationTool(const Uuid& operationId) {
    openToolLibraryWindow(true, std::nullopt, std::nullopt, operationId);
}

void MainWindow::openToolLibraryWindow(bool project,
                                       const std::optional<std::filesystem::path>& file,
                                       const std::optional<Uuid>& forOperation,
                                       const std::optional<Uuid>& toolOf) {
    ToolLibrariesDialog::ProjectHooks hooks;
    QPointer<ToolLibrariesDialog> window;
    bool toolChosen = false; // the operation got a tool from the library
    // While simulating the program cannot change: the project's tools are not listed.
    if (!simulationMode_) {
        hooks.tools = [this] {
            return doc_->project().tools;
        };
        hooks.apply = [this](const tooling::ToolLibrary& edited) {
            return changeProject("Edit project tools",
                                 [&](document::Project& p) { p.tools = edited; });
        };
        hooks.copy = [this, forOperation, &window,
                      &toolChosen](const std::vector<tooling::Tool>& tools,
                                   const std::vector<tooling::Holder>& holders,
                                   const std::optional<Uuid>& preset) {
            QString chosen;
            QString presetName;    // the highlighted preset the operation uses
            QString missing;       // the highlighted preset the project's tool lacks
            bool fallback = false; // the operation took the tool's first preset instead
            int holdersAdded = 0;  // those the project did not have
            const bool changed =
                changeProject(forOperation    ? "Use library tool"
                              : tools.empty() ? "Add holders to project"
                                              : "Add tools to project",
                              [&](document::Project& p) {
                                  for (const auto& h : holders) {
                                      if (!p.tools.findHolder(h.id)) {
                                          p.tools.holders.push_back(h);
                                          ++holdersAdded;
                                      }
                                  }
                                  for (const auto& t : tools) {
                                      if (p.tools.findTool(t.id)) {
                                          continue;
                                      }
                                      tooling::Tool copy = t;
                                      copy.folder.clear(); // folders organize a library
                                      // A library tool with no number (0), or with one the project
                                      // has, gets the next free one.
                                      if (const auto* clash = p.tools.findToolByNumber(copy.number);
                                          copy.number < 1 || (clash && clash->id != copy.id)) {
                                          copy.number = p.tools.nextFreeNumber();
                                      }
                                      p.tools.tools.push_back(std::move(copy));
                                  }
                                  document::Operation* op =
                                      forOperation ? p.findOperation(*forOperation) : nullptr;
                                  if (!op) {
                                      return;
                                  }
                                  for (const auto& picked : tools) {
                                      // The project's tool of that id: the copy, or the one the
                                      // project already had (which it keeps).
                                      const tooling::Tool* t = p.tools.findTool(picked.id);
                                      if (!t || !PropertyPanel::toolSuitsOperation(op->type, *t)) {
                                          continue;
                                      }
                                      // The tool's first preset until another is chosen.
                                      document::assignTool(*op, p.tools, *t);
                                      chosen = QString::fromStdString(t->name);
                                      // The preset highlighted in the library, when it is this
                                      // tool's and the project's tool has it (#181). A project that
                                      // had the tool keeps its own presets: without that one, the
                                      // first stays.
                                      const tooling::CuttingPreset* highlighted =
                                          preset ? picked.findPreset(*preset) : nullptr;
                                      const QString name =
                                          highlighted && !highlighted->name.empty()
                                              ? QString::fromStdString(highlighted->name)
                                              : tr("(unnamed)");
                                      if (highlighted && t->findPreset(*preset)) {
                                          op->presetId = *preset;
                                          presetName = name;
                                      } else if (highlighted) {
                                          missing = name;
                                          fallback = !t->presets.empty();
                                      }
                                      break;
                                  }
                              });
            if (!changed) {
                return; // refused, with a message saying why: nothing was added
            }
            if (forOperation) {
                QString message;
                if (chosen.isEmpty()) {
                    message = tr("Added %n tool(s) to the project; none suits this operation",
                                 nullptr, static_cast<int>(tools.size()));
                } else if (!missing.isEmpty() && fallback) {
                    message = tr("The operation uses %1 now, with its first cutting preset: the "
                                 "project's %1 has no preset \"%2\"")
                                  .arg(chosen, missing);
                } else if (!missing.isEmpty()) {
                    message = tr("The operation uses %1 now; the project's %1 has no cutting "
                                 "preset \"%2\"")
                                  .arg(chosen, missing);
                } else if (!presetName.isEmpty()) {
                    message = tr("The operation uses %1 now, with the cutting preset \"%2\"")
                                  .arg(chosen, presetName);
                } else {
                    message = tr("The operation uses %1 now").arg(chosen);
                }
                statusBar()->showMessage(message);
                toolChosen = toolChosen || !chosen.isEmpty();
                if (!chosen.isEmpty() && window) {
                    QMetaObject::invokeMethod(window, &QDialog::reject, Qt::QueuedConnection);
                }
            } else if (tools.empty()) {
                const int present = static_cast<int>(holders.size()) - holdersAdded;
                statusBar()->showMessage(
                    present > 0 ? tr("Added %n holder(s) to the project; %1 it had already",
                                     nullptr, holdersAdded)
                                      .arg(present)
                                : tr("Added %n holder(s) to the project", nullptr, holdersAdded));
            } else {
                statusBar()->showMessage(
                    tr("Added %n tool(s) to the project", nullptr, static_cast<int>(tools.size())));
            }
        };
        hooks.choose = forOperation.has_value();
    }
    ToolLibrariesDialog dialog(std::move(hooks), this);
    window = &dialog;
    if (project && !simulationMode_) {
        dialog.selectProject();
        const document::Operation* op = toolOf ? doc_->project().findOperation(*toolOf) : nullptr;
        if (op && op->toolId) {
            dialog.selectTool(*op->toolId, op->presetId);
        }
    } else {
        dialog.selectLibrary(file);
    }
    dialog.exec();
    panel_->showSelection(tree_->selection()); // the project's tools in the tool pickers
    if (forOperation && toolChosen) {
        panel_->pickHolesAfterToolChoice(*forOperation); // a new hole operation's holes next
    }
}

void MainWindow::setSimulationMode(bool on) {
    if (on && placing_) {
        endPlacement(false);
    }
    // While simulating the program cannot change: what is played back stays what was simulated.
    simulationMode_ = on;
    panel_->setEnabled(!on);
    turretWindow_->panel()->setEnabled(!on);
    tree_->setReorderEnabled(!on);
    for (QAction* a : editActions_) {
        a->setEnabled(!on);
    }
    for (QWidget* w : editWidgets_) {
        w->setEnabled(!on);
    }
    undo_->setEnabled(!on && doc_ && doc_->canUndo());
    redo_->setEnabled(!on && doc_ && doc_->canRedo());
    simulationBanner_->setVisible(on);
}

void MainWindow::showContextMenu(const Selection& selection, const QString& group,
                                 const QPoint& pos) {
    if (simulationMode_) {
        statusBar()->showMessage(tr("Close the simulation to edit the program."), 4000);
        return;
    }
    QMenu menu(this);
    if (fillContextMenu(menu, selection, group)) {
        menu.exec(pos);
    }
}

bool MainWindow::fillContextMenu(QMenu& menu, const Selection& selection, const QString& group) {
    const document::Project& p = doc_->project();
    if (group == QStringLiteral("setups")) {
        menu.addAction(tr("Add Setup"), this, &MainWindow::addSetup);
    } else if (group == QStringLiteral("sketches")) {
        menu.addAction(tr("New Sketch"), this, &MainWindow::newSketch);
    } else if (group == QStringLiteral("models")) {
        menu.addAction(tr("Import STEP"), this, &MainWindow::importStepDialog);
        menu.addAction(tr("Import Fixture"), this, [this] { importFixtureDialog(); });
    } else if (group == QStringLiteral("tools")) {
        menu.addAction(tr("Project Tools"), this, &MainWindow::editProjectTools);
        menu.addAction(tr("Tool Libraries"), this, &MainWindow::showToolLibraries);
    } else {
        switch (selection.kind) {
        case Selection::Kind::Project:
            menu.addAction(tr("Add Setup"), this, &MainWindow::addSetup);
            menu.addAction(tr("New Sketch"), this, &MainWindow::newSketch);
            menu.addAction(tr("Rename"), this, &MainWindow::renameSelected);
            break;
        case Selection::Kind::Sketch: {
            const Uuid id = selection.id;
            menu.addAction(tr("Edit Sketch"), this, [this, id] { (void)editSketch(id); });
            menu.addAction(renameAction_);
            menu.addSeparator();
            menu.addAction(deleteAction_);
            break;
        }
        case Selection::Kind::Model:
            menu.addAction(tr("Add Setup for This Model"), this, &MainWindow::addSetup);
            menu.addAction(tr("Rename"), this, &MainWindow::renameSelected);
            menu.addSeparator();
            menu.addAction(tr("Remove"), this, &MainWindow::deleteSelected);
            break;
        case Selection::Kind::Tool:
            menu.addAction(tr("Edit Project Tools"), this, &MainWindow::editProjectTools);
            menu.addSeparator();
            menu.addAction(tr("Delete"), this, &MainWindow::deleteSelected);
            break;
        case Selection::Kind::Setup: {
            const Uuid id = selection.id;
            populateOperationMenu(menu.addMenu(tr("Add Operation")));
            menu.addAction(tr("New Folder"), this, [this, id] { newFolder(id, {}, {}); })
                ->setObjectName(QStringLiteral("newFolder"));
            // Patterns are for mills (DL-0121).
            if (!isLatheSetup(p, id)) {
                menu.addAction(tr("New Pattern Folder"), this,
                               [this, id] { newFolder(id, {}, {}, Json{{"type", "linear"}}); })
                    ->setObjectName(QStringLiteral("newPatternFolder"));
            }
            menu.addAction(tr("Import Fixture"), this, [this, id] { importFixtureDialog(id); });
            menu.addSeparator();
            // The commands themselves, so the menu shows the user's shortcuts.
            menu.addAction(simulateAction_);
            menu.addAction(postAction_);
            menu.addAction(tr("Regenerate Toolpaths"), this,
                           [this, id] { regenerateToolpaths(id); });
            menu.addSeparator();
            menu.addAction(tr("Machine"), this, &MainWindow::showMachineLibrary);
            menu.addAction(tr("Workholding"), this, &MainWindow::showWorkholdingLibrary);
            menu.addAction(renameAction_);
            menu.addAction(tr("Duplicate"), this, [this, id] { duplicateSetup(id); });
            menu.addAction(pasteAction_);
            menu.addSeparator();
            menu.addAction(deleteAction_);
            break;
        }
        case Selection::Kind::Operation: {
            const Uuid id = selection.id;
            const document::Setup* owner = nullptr;
            const document::Operation* op = p.findOperation(id, &owner);
            if (!op) {
                return false;
            }
            // With several selected, what applies to all of them (#140).
            const std::vector<Uuid> ids = selectedOperations();
            const bool several = ids.size() > 1;
            const bool allOn = std::all_of(ids.begin(), ids.end(), [&](const Uuid& o) {
                const document::Operation* each = p.findOperation(o);
                return each && each->enabled;
            });
            QAction* enabled = menu.addAction(tr("Enabled"));
            enabled->setCheckable(true);
            enabled->setChecked(several ? allOn : op->enabled);
            enabled->setObjectName(QStringLiteral("operationEnabled"));
            connect(enabled, &QAction::toggled, this,
                    [this, ids](bool on) { setOperationsEnabled(ids, on); });
            menu.addAction(several ? tr("Regenerate Toolpaths") : tr("Regenerate Toolpath"), this,
                           [this, ids] { regenerateOperations(ids); });
            if (!several) {
                menu.addAction(tr("Show Toolpath Data"), this, [this, id] { showToolpathData(id); })
                    ->setObjectName(QStringLiteral("showToolpathData"));
            }
            menu.addSeparator();
            if (!several) {
                menu.addAction(renameAction_);
            }
            menu.addAction(tr("Duplicate"), this, [this, ids] { duplicateOperations(ids); });
            menu.addAction(copyAction_);
            menu.addAction(pasteAction_);
            // Folders (#194): an empty one after it, or one holding the selected operations.
            const Uuid setupId = owner->id;
            const std::optional<Uuid> container = document::containerOf(*owner, id);
            const std::optional<Uuid> after = document::itemAfter(*owner, id);
            menu.addAction(
                    tr("New Folder"), this,
                    [this, setupId, container, after] { newFolder(setupId, container, after); })
                ->setObjectName(QStringLiteral("newFolder"));
            menu.addAction(tr("Group in Folder"), this,
                           [this, setupId, ids] { groupInFolder(setupId, ids); })
                ->setObjectName(QStringLiteral("groupInFolder"));
            // A pattern of them (#220): machined at every instance; its page sets the pattern.
            if (!isLatheSetup(p, setupId)) {
                menu.addAction(tr("Group in Pattern"), this,
                               [this, setupId, ids] {
                                   groupInFolder(setupId, ids, Json{{"type", "linear"}});
                               })
                    ->setObjectName(QStringLiteral("groupInPattern"));
            }
            menu.addSeparator();
            menu.addAction(simulateAction_);
            menu.addAction(postSelectedAction_);
            menu.addSeparator();
            menu.addAction(deleteAction_);
            break;
        }
        case Selection::Kind::Folder: {
            // What the operations' menu offers, for all of the folder's operations (#194).
            const Uuid id = selection.id;
            const document::Setup* owner = setupOfFolder(p, id);
            if (!owner) {
                return false;
            }
            const Uuid setupId = owner->id;
            const std::vector<Uuid> ids = document::folderOperations(*owner, id);
            const bool allOn = std::all_of(ids.begin(), ids.end(), [&](const Uuid& o) {
                const document::Operation* each = p.findOperation(o);
                return each && each->enabled;
            });
            QAction* enabled = menu.addAction(tr("Enabled"));
            enabled->setCheckable(true);
            enabled->setChecked(!ids.empty() && allOn);
            enabled->setEnabled(!ids.empty());
            enabled->setObjectName(QStringLiteral("folderEnabled"));
            connect(enabled, &QAction::toggled, this,
                    [this, ids](bool on) { setOperationsEnabled(ids, on); });
            menu.addAction(tr("Regenerate Toolpaths"), this,
                           [this, ids] { regenerateOperations(ids); })
                ->setEnabled(!ids.empty());
            menu.addSeparator();
            menu.addAction(tr("New Folder"), this,
                           [this, setupId, id] { newFolder(setupId, id, {}); })
                ->setObjectName(QStringLiteral("newFolder"));
            const document::OperationFolder* folder = document::findFolder(*owner, id);
            const bool isPattern = folder && folder->pattern;
            if (isPattern || !isLatheSetup(p, setupId)) {
                menu.addAction(isPattern ? tr("Make Plain Folder") : tr("Make Pattern"), this,
                               [this, id, isPattern] { setFolderPattern(id, !isPattern); })
                    ->setObjectName(QStringLiteral("folderPattern"));
            }
            menu.addAction(renameAction_);
            menu.addAction(tr("Duplicate"), this, [this, id] { duplicateFolder(id); })
                ->setObjectName(QStringLiteral("duplicateFolder"));
            menu.addAction(copyAction_);
            menu.addAction(pasteAction_);
            menu.addSeparator();
            menu.addAction(simulateAction_);
            // Post: as Post Selected with exactly the folder's operations.
            QAction* post = menu.addAction(tr("Post"), this, &MainWindow::postSelected);
            post->setObjectName(QStringLiteral("folderPost"));
            post->setEnabled(!ids.empty());
            menu.addSeparator();
            menu.addAction(deleteAction_);
            break;
        }
        case Selection::Kind::Inspection: // its page has its commands
        case Selection::Kind::None:
            return false;
        }
    }
    return true;
}

void MainWindow::renameSelected() {
    const Selection s = tree_->selection();
    const document::Project& p = doc_->project();
    QString current;
    switch (s.kind) {
    case Selection::Kind::Project:
        current = QString::fromStdString(p.name);
        break;
    case Selection::Kind::Model:
        if (const auto* m = p.findModel(s.id)) {
            current = QString::fromStdString(m->name);
        }
        break;
    case Selection::Kind::Setup:
        if (const auto* st = p.findSetup(s.id)) {
            current = QString::fromStdString(st->name);
        }
        break;
    case Selection::Kind::Operation:
        if (const auto* op = p.findOperation(s.id)) {
            current = QString::fromStdString(op->name);
        }
        break;
    case Selection::Kind::Sketch:
        if (const auto* sk = p.findSketch(s.id)) {
            current = QString::fromStdString(sk->name);
        }
        break;
    case Selection::Kind::Folder:
        if (const document::Setup* owner = setupOfFolder(p, s.id)) {
            current = QString::fromStdString(document::findFolder(*owner, s.id)->name);
        }
        break;
    default:
        return;
    }
    // In its line, as a file manager does (#322); the tree asks for the rename once it is typed.
    tree_->editName({s.kind, s.id}, current);
}

void MainWindow::renameItem(const Selection& s, const QString& name) {
    if (simulationMode_) {
        return; // the project is locked while simulating
    }
    const std::string n = name.toStdString();
    switch (s.kind) {
    case Selection::Kind::Project:
        runCommand("Rename", "project.set", Json{{"name", n}});
        break;
    case Selection::Kind::Model:
        runCommand("Rename", "model.set", Json{{"model", s.id.toString()}, {"name", n}});
        break;
    case Selection::Kind::Setup:
        runCommand("Rename", "setup.set", Json{{"setup", s.id.toString()}, {"name", n}});
        break;
    case Selection::Kind::Operation:
        runCommand("Rename", "operation.set", Json{{"operation", s.id.toString()}, {"name", n}});
        break;
    case Selection::Kind::Sketch:
        runCommand("Rename", "sketch.set", Json{{"sketch", s.id.toString()}, {"name", n}});
        break;
    case Selection::Kind::Folder:
        runCommand("Rename", "folder.rename", Json{{"folder", s.id.toString()}, {"name", n}});
        break;
    default:
        break;
    }
}

bool MainWindow::changeProject(const std::string& label,
                               const std::function<void(document::Project&)>& change) {
    try {
        document::commands::applyChange(*doc_, label, change);
        return true;
    } catch (const Error& e) {
        QMessageBox::warning(this, QString::fromStdString(label), QString::fromUtf8(e.what()));
        return false;
    }
}

Json MainWindow::runCommand(const std::string& label, std::string_view command, const Json& args) {
    try {
        return document::commands::run(*doc_, command, args, label);
    } catch (const Error& e) {
        QMessageBox::warning(this,
                             QString::fromStdString(label.empty() ? std::string(command) : label),
                             QString::fromUtf8(e.what()));
        return Json();
    }
}

void MainWindow::duplicateSetup(const Uuid& setupId) {
    const Json copy =
        runCommand("Duplicate setup", "setup.duplicate", Json{{"setup", setupId.toString()}});
    if (copy.is_null()) {
        return;
    }
    tree_->rebuild(doc_->project());
    tree_->select({Selection::Kind::Setup, *Uuid::parse(copy.at("id").get<std::string>())});
}

void MainWindow::duplicateOperation(const Uuid& operationId) {
    const Json copy = runCommand("Duplicate operation", "operation.duplicate",
                                 Json{{"operation", operationId.toString()}});
    if (copy.is_null()) {
        return;
    }
    tree_->rebuild(doc_->project());
    tree_->select({Selection::Kind::Operation, *Uuid::parse(copy.at("id").get<std::string>())});
}

namespace {

/// The clipboard's form of copied operations (#140): {"project": id, "operations": [{"setup":
/// id, "operation": project-file operation, "post_options": values}]}.
const QString kOperationsMime = QStringLiteral("application/x-oxcam-operations+json");

} // namespace

std::vector<Uuid> MainWindow::selectedOperations() const {
    const Selection s = tree_->selection();
    if (s.kind == Selection::Kind::Folder) {
        // A folder's (#194).
        const document::Setup* owner = setupOfFolder(doc_->project(), s.id);
        return owner ? document::folderOperations(*owner, s.id) : std::vector<Uuid>{};
    }
    if (s.kind != Selection::Kind::Operation) {
        return {};
    }
    const std::vector<Uuid> chosen = s.all();
    std::vector<Uuid> ordered;
    for (const auto& setup : doc_->project().setups) {
        for (const auto& op : setup.operations) {
            if (std::find(chosen.begin(), chosen.end(), op.id) != chosen.end()) {
                ordered.push_back(op.id);
            }
        }
    }
    return ordered;
}

Json MainWindow::runBatch(const std::string& label, const Json& commands) {
    try {
        return document::commands::runBatch(*doc_, commands, label);
    } catch (const Error& e) {
        QMessageBox::warning(this, QString::fromStdString(label), QString::fromUtf8(e.what()));
        return Json();
    }
}

void MainWindow::showNotes(const QString& title, const Json& results) {
    QStringList notes;
    if (results.is_object() && results.contains("results")) {
        for (const Json& r : results.at("results")) {
            if (r.is_object() && r.contains("notes")) {
                for (const Json& n : r.at("notes")) {
                    notes << QString::fromStdString(n.get<std::string>());
                }
            }
        }
    }
    if (!notes.isEmpty()) {
        QMessageBox::information(this, title, notes.join(QStringLiteral("\n\n")));
    }
}

void MainWindow::moveOperations(const std::vector<Uuid>& operations, const Uuid& setupId,
                                const std::optional<Uuid>& before,
                                const std::optional<Uuid>& folder) {
    const document::Project& p = doc_->project();
    if (simulationMode_ || !p.findSetup(setupId) || operations.empty()) {
        return;
    }
    std::vector<Uuid> ordered;
    for (const auto& setup : p.setups) {
        for (const auto& op : setup.operations) {
            if (std::find(operations.begin(), operations.end(), op.id) != operations.end()) {
                ordered.push_back(op.id);
            }
        }
    }
    // In front of `before` one after the other, or each at the end of the folder (or setup).
    // Dropped where they already are, nothing changes and no undo step is made.
    Json commands = Json::array();
    for (const Uuid& id : ordered) {
        Json args{{"operation", id.toString()}, {"setup", setupId.toString()}};
        if (before) {
            args["before"] = before->toString();
        } else {
            args["folder"] = folder ? folder->toString() : std::string();
        }
        commands.push_back(Json{{"command", "operation.move"}, {"args", args}});
    }
    const Json result = runBatch(
        ordered.size() == 1 ? "Move operation" : fmt::format("Move {} operations", ordered.size()),
        commands);
    if (result.is_null()) {
        return;
    }
    tree_->rebuild(doc_->project());
    tree_->select({Selection::Kind::Operation, ordered.front(), ordered});
    showNotes(tr("Move"), result);
}

void MainWindow::moveFolder(const Uuid& folderId, const Uuid& setupId,
                            const std::optional<Uuid>& before, const std::optional<Uuid>& parent) {
    if (simulationMode_ || !doc_->project().findSetup(setupId)) {
        return;
    }
    Json args{{"folder", folderId.toString()}, {"setup", setupId.toString()}};
    if (before) {
        args["before"] = before->toString();
    } else {
        args["parent"] = parent ? parent->toString() : std::string();
    }
    const Json result =
        runBatch("Move folder", Json::array({Json{{"command", "folder.move"}, {"args", args}}}));
    if (result.is_null()) {
        return;
    }
    tree_->rebuild(doc_->project());
    tree_->select({Selection::Kind::Folder, folderId});
    showNotes(tr("Move"), result);
}

void MainWindow::newFolder(const Uuid& setupId, const std::optional<Uuid>& parent,
                           const std::optional<Uuid>& before, const Json& pattern) {
    Json args{{"setup", setupId.toString()}};
    if (!pattern.is_null()) {
        args["name"] = tr("Pattern").toStdString();
        args["pattern"] = pattern;
    }
    if (parent) {
        args["parent"] = parent->toString();
    }
    if (before) {
        args["before"] = before->toString();
    }
    const Json added =
        runCommand(pattern.is_null() ? "New folder" : "New pattern folder", "folder.add", args);
    if (added.is_null()) {
        return;
    }
    tree_->rebuild(doc_->project());
    if (const auto id = Uuid::parse(added.value("id", std::string()))) {
        tree_->select({Selection::Kind::Folder, *id});
    }
}

void MainWindow::groupInFolder(const Uuid& setupId, const std::vector<Uuid>& operations,
                               const Json& pattern) {
    Json ids = Json::array();
    for (const Uuid& id : operations) {
        ids.push_back(id.toString());
    }
    Json args{{"setup", setupId.toString()}, {"operations", ids}};
    if (!pattern.is_null()) {
        args["name"] = tr("Pattern").toStdString();
        args["pattern"] = pattern;
    }
    const Json added =
        runCommand(pattern.is_null() ? "Group in folder" : "Group in pattern", "folder.add", args);
    if (added.is_null()) {
        return;
    }
    tree_->rebuild(doc_->project());
    if (const auto id = Uuid::parse(added.value("id", std::string()))) {
        tree_->select({Selection::Kind::Folder, *id});
    }
}

void MainWindow::setFolderPattern(const Uuid& folderId, bool pattern) {
    const Json args{{"folder", folderId.toString()},
                    {"pattern", pattern ? Json{{"type", "linear"}} : Json::object()}};
    if (runCommand(pattern ? "Make pattern" : "Make plain folder", "folder.set", args).is_null()) {
        return;
    }
    tree_->rebuild(doc_->project());
    tree_->select({Selection::Kind::Folder, folderId});
}

void MainWindow::duplicateFolder(const Uuid& folderId) {
    const Json copy =
        runCommand("Duplicate folder", "folder.duplicate", Json{{"folder", folderId.toString()}});
    if (copy.is_null()) {
        return;
    }
    tree_->rebuild(doc_->project());
    if (const auto id = Uuid::parse(copy.value("id", std::string()))) {
        tree_->select({Selection::Kind::Folder, *id});
    }
}

void MainWindow::deleteFolder(const Uuid& folderId) {
    const document::Setup* owner = setupOfFolder(doc_->project(), folderId);
    if (!owner) {
        return;
    }
    const std::size_t count = document::folderOperations(*owner, folderId).size();
    std::string what = "keep";
    if (count > 0 || owner->folders.size() > 1) {
        // Its operations go with it, or move up to where it was (#194).
        QMessageBox box(QMessageBox::Question, tr("Delete folder"),
                        tr("Delete the folder's %n operations too, or keep them where the folder "
                           "was?",
                           nullptr, static_cast<int>(count)),
                        QMessageBox::Cancel, this);
        QPushButton* deleteAll =
            box.addButton(tr("Delete Operations"), QMessageBox::DestructiveRole);
        QPushButton* keep = box.addButton(tr("Keep Operations"), QMessageBox::AcceptRole);
        deleteAll->setObjectName(QStringLiteral("deleteOperations"));
        keep->setObjectName(QStringLiteral("keepOperations"));
        box.setDefaultButton(keep);
        box.exec();
        if (box.clickedButton() == deleteAll) {
            what = "delete";
        } else if (box.clickedButton() != keep) {
            return;
        }
    }
    runCommand("Delete folder", "folder.remove",
               Json{{"folder", folderId.toString()}, {"operations", what}});
}

void MainWindow::copySelected() {
    const std::vector<Uuid> ids = selectedOperations();
    const Selection selected = tree_->selection();
    const document::Project& p = doc_->project();
    // A folder goes with its folders and operations (#194).
    Json folders = Json::array();
    if (selected.kind == Selection::Kind::Folder) {
        if (const document::Setup* owner = setupOfFolder(p, selected.id)) {
            const Json all = document::setupToJson(*owner).value("folders", Json::array());
            for (const Uuid& f : document::folderAndInner(*owner, selected.id)) {
                for (const Json& fj : all) {
                    if (fj.value("id", std::string()) == f.toString()) {
                        folders.push_back(Json{{"setup", owner->id.toString()}, {"folder", fj}});
                    }
                }
            }
        }
    }
    if (ids.empty() && folders.empty()) {
        statusBar()->showMessage(tr("Select the toolpaths to copy in the project tree."), 4000);
        return;
    }
    Json items = Json::array();
    for (const Uuid& id : ids) {
        const document::Setup* owner = nullptr;
        const document::Operation* op = p.findOperation(id, &owner);
        if (!op) {
            continue;
        }
        Json item{{"setup", owner->id.toString()}, {"operation", document::operationToJson(*op)}};
        const Json& options = owner->postOptions;
        if (options.is_object() && options.contains("operations") &&
            options.at("operations").contains(id.toString())) {
            item["post_options"] = options.at("operations").at(id.toString());
        }
        items.push_back(std::move(item));
    }
    auto* mime = new QMimeData;
    Json copied{{"project", p.id.toString()}, {"operations", items}};
    if (!folders.empty()) {
        copied["folders"] = folders;
    }
    mime->setData(kOperationsMime, QByteArray::fromStdString(copied.dump()));
    QGuiApplication::clipboard()->setMimeData(mime);
    statusBar()->showMessage(tr("Copied %n toolpaths", nullptr, static_cast<int>(items.size())),
                             4000);
}

void MainWindow::pasteOperations() {
    if (simulationMode_) {
        return;
    }
    const QMimeData* mime = QGuiApplication::clipboard()->mimeData();
    if (!mime || !mime->hasFormat(kOperationsMime)) {
        statusBar()->showMessage(tr("Nothing to paste: copy toolpaths first."), 4000);
        return;
    }
    Json copied;
    try {
        copied = Json::parse(mime->data(kOperationsMime).toStdString());
    } catch (const std::exception&) {
        return;
    }
    const document::Project& p = doc_->project();
    if (!copied.is_object() || copied.value("project", std::string()) != p.id.toString()) {
        QMessageBox::information(this, tr("Paste"),
                                 tr("The toolpaths were copied from another project: they can be "
                                    "pasted only into the project they come from."));
        return;
    }
    // After the selected toolpath (in its folder), at the end of the selected folder (#194), or
    // at the end of the selected setup.
    const Selection s = tree_->selection();
    std::optional<Uuid> setupId;
    std::optional<Uuid> before;
    std::optional<Uuid> folder;
    if (s.kind == Selection::Kind::Operation) {
        const document::Setup* owner = nullptr;
        if (p.findOperation(s.id, &owner)) {
            setupId = owner->id;
            before = document::itemAfter(*owner, s.id);
            folder = document::containerOf(*owner, s.id);
        }
    } else if (s.kind == Selection::Kind::Folder) {
        if (const document::Setup* owner = setupOfFolder(p, s.id)) {
            setupId = owner->id;
            folder = s.id;
        }
    } else {
        setupId = currentSetupId();
    }
    if (!setupId) {
        QMessageBox::information(this, tr("Paste"), tr("Add a setup to paste the toolpaths in."));
        return;
    }
    // One paste per run of toolpaths copied from one setup, in their order, as one undo step.
    Json commands = Json::array();
    for (const Json& item : copied.value("operations", Json::array())) {
        const std::string from = item.value("setup", std::string());
        if (commands.empty() || commands.back()["args"]["from_setup"] != from) {
            Json args{{"setup", setupId->toString()},
                      {"from_setup", from},
                      {"operations", Json::array()},
                      {"post_options", Json::object()}};
            if (before) {
                args["before"] = before->toString();
            } else {
                args["folder"] = folder ? folder->toString() : std::string();
            }
            commands.push_back(Json{{"command", "operation.paste"}, {"args", args}});
        }
        Json& args = commands.back()["args"];
        args["operations"].push_back(item.at("operation"));
        if (item.contains("post_options")) {
            args["post_options"][item.at("operation").value("id", std::string())] =
                item.at("post_options");
        }
    }
    // A copied folder: its folders go with the paste of its setup's operations (#194).
    const Json copiedFolders = copied.value("folders", Json::array());
    if (!copiedFolders.empty()) {
        const std::string from = copiedFolders.front().value("setup", std::string());
        auto paste = std::find_if(commands.begin(), commands.end(),
                                  [&](const Json& c) { return c["args"]["from_setup"] == from; });
        if (paste == commands.end()) {
            Json args{{"setup", setupId->toString()},
                      {"from_setup", from},
                      {"operations", Json::array()}};
            if (before) {
                args["before"] = before->toString();
            } else {
                args["folder"] = folder ? folder->toString() : std::string();
            }
            commands.push_back(Json{{"command", "operation.paste"}, {"args", args}});
            paste = std::prev(commands.end());
        }
        Json list = Json::array();
        for (const Json& f : copiedFolders) {
            list.push_back(f.at("folder"));
        }
        (*paste)["args"]["folders"] = list;
    }
    if (commands.empty()) {
        return;
    }
    const Json result =
        runBatch(copiedFolders.empty() ? "Paste operations" : "Paste folder", commands);
    if (result.is_null()) {
        return;
    }
    std::vector<Uuid> pasted;
    std::optional<Uuid> pastedFolder;
    for (const Json& r : result.at("results")) {
        for (const Json& op : r.value("operations", Json::array())) {
            if (const auto id = Uuid::parse(op.value("id", std::string()))) {
                pasted.push_back(*id);
            }
        }
        for (const Json& f : r.value("folders", Json::array())) {
            if (!pastedFolder) {
                pastedFolder = Uuid::parse(f.get<std::string>());
            }
        }
    }
    tree_->rebuild(doc_->project());
    if (pastedFolder) {
        tree_->select({Selection::Kind::Folder, *pastedFolder});
    } else if (!pasted.empty()) {
        tree_->select({Selection::Kind::Operation, pasted.front(),
                       pasted.size() > 1 ? pasted : std::vector<Uuid>{}});
    }
    statusBar()->showMessage(tr("Pasted %n toolpaths", nullptr, static_cast<int>(pasted.size())),
                             4000);
    showNotes(tr("Paste"), result);
}

void MainWindow::setOperationsEnabled(const std::vector<Uuid>& operations, bool on) {
    Json commands = Json::array();
    for (const Uuid& id : operations) {
        const document::Operation* op = doc_->project().findOperation(id);
        if (op && op->enabled != on) {
            commands.push_back(Json{{"command", "operation.set"},
                                    {"args", Json{{"operation", id.toString()}, {"enabled", on}}}});
        }
    }
    if (commands.empty()) {
        return;
    }
    const char* what = on ? "Enable" : "Disable";
    (void)runBatch(commands.size() == 1 ? fmt::format("{} operation", what)
                                        : fmt::format("{} {} operations", what, commands.size()),
                   commands);
}

void MainWindow::duplicateOperations(const std::vector<Uuid>& operations) {
    if (operations.size() == 1) {
        duplicateOperation(operations.front());
        return;
    }
    Json commands = Json::array();
    for (const Uuid& id : operations) {
        commands.push_back(
            Json{{"command", "operation.duplicate"}, {"args", Json{{"operation", id.toString()}}}});
    }
    const Json result =
        runBatch(fmt::format("Duplicate {} operations", operations.size()), commands);
    if (result.is_null()) {
        return;
    }
    std::vector<Uuid> copies;
    for (const Json& r : result.at("results")) {
        if (const auto id = Uuid::parse(r.value("id", std::string()))) {
            copies.push_back(*id);
        }
    }
    tree_->rebuild(doc_->project());
    if (!copies.empty()) {
        tree_->select({Selection::Kind::Operation, copies.front(), copies});
    }
}

void MainWindow::regenerateOperations(const std::vector<Uuid>& operations) {
    std::set<Uuid> setups;
    for (const Uuid& id : operations) {
        const document::Setup* owner = nullptr;
        if (doc_->project().findOperation(id, &owner)) {
            setups.insert(owner->id);
        }
        // Generated again, not looked up (regenerateToolpaths).
        doc_->toolpathCache().forget(id);
        toolpaths_.erase(id);
    }
    for (const Uuid& setupId : setups) {
        simPanel_->forgetSimulations(setupId);
    }
    updateToolpaths();
    refreshToolpathDisplay();
    tree_->rebuild(doc_->project());
}

void MainWindow::regenerateToolpaths(const Uuid& setupId) {
    if (const document::Setup* s = doc_->project().findSetup(setupId)) {
        for (const auto& op : s->operations) {
            // Generated again, not looked up: the document's cache (and the one saved with the
            // project) holds the toolpath under the same key, and handed it back unchanged.
            doc_->toolpathCache().forget(op.id);
            toolpaths_.erase(op.id);
        }
        // So are the simulations, kept under the same keys: they replayed the old toolpaths.
        simPanel_->forgetSimulations(setupId);
    }
    updateToolpaths();
    refreshToolpathDisplay();
    tree_->rebuild(doc_->project());
}

void MainWindow::updateRecentMenu() {
    recentMenu_->clear();
    const QStringList recent = RecentProjects::list();
    for (const QString& path : recent) {
        QAction* a = recentMenu_->addAction(QFileInfo(path).fileName(), this, [this, path] {
            if (maybeSave()) {
                openProject(path);
            }
        });
        a->setToolTip(path);
        a->setEnabled(QFileInfo::exists(path));
    }
    if (recent.isEmpty()) {
        recentMenu_->addAction(tr("(none)"))->setEnabled(false);
    } else {
        recentMenu_->addSeparator();
        recentMenu_->addAction(tr("Clear List"), this,
                               [] { QSettings().remove(QStringLiteral("recentProjects")); });
    }
}

void MainWindow::showPreferences(int page) {
    PreferencesDialog dialog(commands_, this);
    dialog.showPage(static_cast<PreferencesDialog::Page>(page));
    // Opens on the type of the selected operation.
    const Selection s = tree_->selection();
    if (const document::Operation* op =
            s.kind == Selection::Kind::Operation ? doc_->project().findOperation(s.id) : nullptr) {
        dialog.showOperationType(op->type);
    }
    if (dialog.exec() == QDialog::Accepted) {
        applyColors();
        agentLink_->applySettings();
        commands_.applyShortcuts();
        updatePinnedSection();
        panel_->showSelection(tree_->selection());
    }
}

void MainWindow::applyColors() {
    const ViewColors colors = ViewColors::load();
    view_->setColors(colors);
    simPanel_->setStockColour(colors.stock);
}

void MainWindow::showStartHub() {
    StartHub hub(this);
    // The check at startup may answer while the hub is open.
    connect(updates_, &UpdateCheck::newerReleaseFound, &hub, &StartHub::showNewerRelease);
    hub.exec();
    switch (hub.action()) {
    case StartHub::Action::NewProject:
        newProject();
        break;
    case StartHub::Action::OpenProject:
        openProjectDialog();
        break;
    case StartHub::Action::ImportStep:
        if (maybeSave()) {
            setDocument(newDocument());
            importStepDialog();
        }
        break;
    case StartHub::Action::OpenRecent:
        if (maybeSave()) {
            openProject(hub.path());
        }
        break;
    case StartHub::Action::ToolLibraries:
        showToolLibraries();
        break;
    case StartHub::Action::MachineLibrary:
        showMachineLibrary();
        break;
    case StartHub::Action::None:
        break;
    }
}

void MainWindow::showDroppedBoundaryDefaults(const std::vector<std::string>& types) {
    if (types.empty()) {
        return;
    }
    QStringList names;
    for (const std::string& type : types) {
        const strategies::StrategyInfo* info = strategies::findStrategy(type);
        names << (info ? trStrategy(info->label) : QString::fromStdString(type));
    }
    auto* box = new QMessageBox(
        QMessageBox::Warning, tr("Check these operation defaults"),
        tr("Machining outside the machining boundary is no longer offered. New operations of "
           "these types start with no machining boundary:"),
        QMessageBox::Ok, this);
    box->setObjectName(QStringLiteral("droppedBoundaryDefaults"));
    box->setInformativeText(names.join(QStringLiteral("\n")));
    box->setAttribute(Qt::WA_DeleteOnClose);
    box->open();
}

void MainWindow::checkForUpdatesIfDue() {
    updates_->checkIfDue();
}

void MainWindow::showNewerRelease(const UpdateCheck::Release& release) {
    updateBanner_->setText(tr("<a href=\"%1\">OxCAM %2 is available</a>")
                               .arg(release.url.toHtmlEscaped(), release.version.toHtmlEscaped()));
    updateBanner_->setToolTip(tr("Open the release's page on GitHub to download it"));
    updateBanner_->show();
}

void MainWindow::offerRelease(const UpdateCheck::Release& release) {
    const QString found = tr("OxCAM %1 is available; you have %2.").arg(release.version, version());
    const auto files = AppUpdate::filesOf(release);
    if (updateIdentity_ && files && updateSystem_.installed()) {
        const auto answer = QMessageBox::question(
            this, tr("Check for Updates"),
            found + QStringLiteral("\n\n") +
                tr("Download and install it? OxCAM closes and starts again."));
        if (answer == QMessageBox::Yes) {
            (new AppUpdate(
                 *files, *updateIdentity_, updateSystem_, [this] { return maybeSave(); }, this))
                ->start();
        }
        return;
    }
    const auto answer = QMessageBox::question(this, tr("Check for Updates"),
                                              found + QStringLiteral("\n\n") +
                                                  tr("Open its page on GitHub to download it?"));
    if (answer == QMessageBox::Yes) {
        QDesktopServices::openUrl(QUrl(release.url));
    }
}

void MainWindow::checkForUpdatesNow() {
    if (const QString store = UpdateCheck::storePage(); !store.isEmpty()) {
        QDesktopServices::openUrl(QUrl(store));
        return;
    }
    // One request at a time: asking again before its answer has been shown does nothing.
    if (updateCheckPending_) {
        return;
    }
    updateCheckPending_ = true;
    // One answer for this request: the connection goes with it.
    auto* context = new QObject(this);
    connect(
        updates_, &UpdateCheck::finished, context,
        [this, context](const std::optional<UpdateCheck::Release>& newest, const QString& error) {
            context->deleteLater();
            // Allows another check once the answer below has been closed.
            const auto done = qScopeGuard([this] { updateCheckPending_ = false; });
            if (!newest) {
                QMessageBox::warning(
                    this, tr("Check for Updates"),
                    tr("Could not find out whether a newer release is out: %1<br><br>"
                       "The releases are listed on <a href=\"%2\">GitHub</a>.")
                        .arg(error.toHtmlEscaped(), UpdateCheck::releasesPage()));
                return;
            }
            if (isNewerRelease(newest->version.toStdString(), kVersionString)) {
                offerRelease(*newest);
                return;
            }
            QMessageBox::information(
                this, tr("Check for Updates"),
                tr("You have the newest release of OxCAM (%1).").arg(version()));
        });
    updates_->checkNow();
}

void MainWindow::showMachineLibrary() {
    MachineLibraryDialog dialog(this);
    const auto setupId = currentSetupId();
    const document::Setup* setup = setupId ? doc_->project().findSetup(*setupId) : nullptr;
    if (setup) {
        const Uuid id = setup->id;
        dialog.setUseHandler(QString::fromStdString(setup->name), [this,
                                                                   id](const machine::Machine& m) {
            // The machine's copy is the project's own (phase 5); the setup's choice a command.
            changeProject("Use machine " + m.name, [&](document::Project& p) {
                if (!machine::builtinMachine(m.id) || p.findMachine(m.id)) {
                    auto it = std::find_if(p.machines.begin(), p.machines.end(),
                                           [&](const machine::Machine& x) { return x.id == m.id; });
                    if (it == p.machines.end()) {
                        p.machines.push_back(m);
                    } else {
                        *it = m;
                    }
                }
                if (document::Setup* s = p.findSetup(id)) {
                    s->machine = m.id;
                }
            });
        });
        if (const machine::Machine* m = document::findMachineFor(doc_->project(), *setup)) {
            dialog.selectMachine(m->id);
        }
    }
    dialog.exec();
    panel_->showSelection(tree_->selection()); // the machine list may have changed
}

void MainWindow::placeOnMachine(std::optional<Uuid> setupId) {
    (void)startPlacement(setupId);
}

SetupPlacementPanel* MainWindow::startPlacement(std::optional<Uuid> setupId) {
    if (!setupId) {
        setupId = currentSetupId();
    }
    const document::Setup* setup = setupId ? doc_->project().findSetup(*setupId) : nullptr;
    if (!setup) {
        return nullptr;
    }
    if (const std::string problem = document::machineProblem(doc_->project(), *setup);
        !problem.empty()) {
        QMessageBox::warning(this, tr("Place on machine"), QString::fromStdString(problem));
        return nullptr;
    }
    if (placing_) {
        endPlacement(false);
    }
    simDock_->hide();
    // The machine in the view, at machine zero, and the panel in the properties' place.
    view_->setModels({});
    view_->setStock(std::nullopt);
    view_->setWcs(std::nullopt);
    view_->setToolAxis(std::nullopt);
    view_->setToolpaths({});
    if (const machine::Machine* m = document::findMachineFor(doc_->project(), *setup)) {
        view_->setReferenceFrame(Mat3::Identity(), m->standing().worldAxes(),
                                 m->standing().isometric);
    }
    placing_ = new SetupPlacementPanel(*doc_, setup->id, doc_->project().displayUnit, view_);
    panel_->hide();
    panelDock_->setWidget(placing_);
    panelDock_->setWindowTitle(tr("Place on machine"));
    panelDock_->show();
    tree_->setEnabled(false);
    for (QAction* a : editActions_) {
        a->setEnabled(false);
    }
    connect(placing_, &SetupPlacementPanel::historyChanged, this, &MainWindow::updatePlacementUndo);
    updatePlacementUndo();
    connect(placing_, &SetupPlacementPanel::finished, this, &MainWindow::endPlacement,
            Qt::QueuedConnection);
    return placing_;
}

void MainWindow::updatePlacementUndo() {
    if (!placing_) {
        return;
    }
    undo_->setEnabled(placing_->canUndo());
    undo_->setText(tr("&Undo placement change"));
    redo_->setEnabled(placing_->canRedo());
    redo_->setText(tr("&Redo placement change"));
}

bool MainWindow::endPlacement(bool apply) {
    if (!placing_) {
        return true;
    }
    if (apply && !storePlacement()) {
        return false;
    }
    SetupPlacementPanel* panel = placing_;
    placing_ = nullptr;
    panelDock_->setWidget(panel_);
    panelDock_->setWindowTitle(tr("Properties"));
    panel_->show();
    panel->deleteLater();
    tree_->setEnabled(true);
    for (QAction* a : editActions_) {
        a->setEnabled(!simulationMode_);
    }
    QTimer::singleShot(0, this, &MainWindow::openNextFile); // a file that waited for this
    view_->setMachine(std::nullopt);
    if (doc_) {
        refresh();
    }
    return true;
}

bool MainWindow::storePlacement() {
    const Uuid id = placing_->setupId();
    const auto placement = placing_->placement();
    const std::map<std::string, std::string> formulas = placing_->formulas();
    const FieldFormula::NewVariables variables = placing_->newVariables();
    // The placement's formulas (DL-0126, #345): the panel's in place of the setup's.
    const auto placementKey = [](const std::string& key) {
        return key.starts_with("placement_offset_") || key.starts_with("placement_rotation_");
    };
    const bool changed = [&] {
        const document::Setup* s = doc_ ? doc_->project().findSetup(id) : nullptr;
        if (!s) {
            return false;
        }
        std::map<std::string, std::string> had;
        for (const auto& [key, formula] : s->formulas) {
            if (placementKey(key)) {
                had[key] = formula;
            }
        }
        return s->placement != placement || had != formulas;
    }();
    return !changed || changeProject("Place setup on machine", [&](document::Project& p) {
        if (document::Setup* s = p.findSetup(id)) {
            s->placement = placement;
            std::erase_if(s->formulas, [&](const auto& f) { return placementKey(f.first); });
            s->formulas.insert(formulas.begin(), formulas.end());
        }
        // The variables its formulas asked for, the ones the project has not made since.
        makeVariables(p, variables);
    });
}

void MainWindow::newSketch() {
    if (!doc_ || placing_ || sketching_) {
        return;
    }
    const document::Project& p = doc_->project();
    Json args = Json::object();
    for (const auto& [modelId, face] : view_->selectedFaces()) {
        const cad::Model* model = doc_->model(modelId);
        const document::ModelEntry* entry = p.findModel(modelId);
        if (model && entry && cad::facePlane(*model, face)) {
            args["face"] = document::geometryId(p, *entry, document::GeometryKind::Face, face);
            break;
        }
    }
    if (!args.contains("face")) {
        if (const auto setupId = currentSetupId()) {
            if (const document::Setup* s = p.findSetup(*setupId)) {
                const auto v = [](const Vec3& q) {
                    return Json::array({q.x(), q.y(), q.z()});
                };
                args["fields"] = Json{{"plane",
                                       {{"origin", v(s->wcs.origin)},
                                        {"x_axis", v(s->wcs.xAxis)},
                                        {"z_axis", v(s->wcs.zAxis)}}}};
            }
        }
    }
    const Json added = runCommand("New sketch", "sketch.add", args);
    if (added.is_object() && added.contains("id")) {
        if (const auto id = Uuid::parse(added.at("id").get<std::string>())) {
            tree_->select({Selection::Kind::Sketch, *id});
            (void)editSketch(*id);
        }
    }
}

SketchEditor* MainWindow::editSketch(const Uuid& sketchId) {
    if (!doc_) {
        return nullptr;
    }
    const document::Sketch* found = doc_->project().findSketch(sketchId);
    if (!found) {
        return nullptr;
    }
    if (placing_) {
        endPlacement(false);
    }
    if (sketching_) {
        endSketch(false);
    }
    document::Sketch sketch = *found;
    // Where its plane is now: on the face it follows.
    try {
        const Transform3 plane = document::sketchPlane(*doc_, sketch);
        sketch.origin = plane.translation();
        sketch.xAxis = plane.linear().col(0);
        sketch.normal = plane.linear().col(2);
    } catch (const Error& e) {
        statusBar()->showMessage(QString::fromUtf8(e.what()), 8000);
    }
    // The models' flat faces seen on the plane: to draw against and snap to.
    const Transform3 toSketch = sketch.toProject().inverse();
    std::vector<geom2d::Polyline> reference;
    for (const document::ModelEntry& entry : doc_->project().models) {
        const cad::Model* model = doc_->model(entry.id);
        if (!model) {
            continue;
        }
        const Transform3 toFrame = toSketch * entry.placement.toParent();
        const Vec3 axis = entry.placement.toParent().linear().transpose() * sketch.normal;
        try {
            for (const cad::PlanarFace& face : cad::findPlanarFaces(*model, axis.normalized())) {
                const cad::FaceOutline outline = cad::faceOutline(*model, face.face, toFrame);
                for (const geom2d::Region& r : outline.regions) {
                    reference.push_back(r.outer);
                    reference.insert(reference.end(), r.holes.begin(), r.holes.end());
                }
            }
        } catch (const Error&) {
            // A face that cannot be outlined is left out of the reference.
        }
    }
    simDock_->hide();
    sketchId_ = sketchId;
    sketching_ = new SketchEditor(std::move(sketch), doc_->project().displayUnit,
                                  std::move(reference), centre_);
    centre_->addWidget(sketching_);
    centre_->setCurrentWidget(sketching_);
    tree_->setEnabled(false);
    for (QAction* a : editActions_) {
        a->setEnabled(false);
    }
    connect(sketching_, &SketchEditor::historyChanged, this, &MainWindow::updateSketchUndo);
    connect(sketching_, &SketchEditor::finished, this, &MainWindow::endSketch,
            Qt::QueuedConnection);
    updateSketchUndo();
    sketching_->setFocus();
    return sketching_;
}

void MainWindow::updateSketchUndo() {
    if (!sketching_) {
        return;
    }
    undo_->setEnabled(sketching_->canUndo());
    undo_->setText(tr("&Undo sketch change"));
    redo_->setEnabled(sketching_->canRedo());
    redo_->setText(tr("&Redo sketch change"));
}

bool MainWindow::endSketch(bool apply) {
    if (!sketching_) {
        return true;
    }
    if (apply && !storeSketch()) {
        return false;
    }
    SketchEditor* editor = sketching_;
    sketching_ = nullptr;
    centre_->setCurrentWidget(view_);
    centre_->removeWidget(editor);
    editor->hide();
    editor->deleteLater();
    tree_->setEnabled(true);
    for (QAction* a : editActions_) {
        a->setEnabled(!simulationMode_);
    }
    QTimer::singleShot(0, this, &MainWindow::openNextFile); // a file that waited for this
    if (doc_) {
        refresh();
    }
    return true;
}

bool MainWindow::storeSketch() {
    const document::Sketch* stored = doc_ ? doc_->project().findSketch(sketchId_) : nullptr;
    if (!stored || sketching_->sketch() == *stored) {
        return true;
    }
    Json fields = document::sketchToJson(sketching_->sketch());
    fields.erase("id");
    return !runCommand("Edit sketch " + stored->name, "sketch.set",
                       Json{{"sketch", sketchId_.toString()}, {"fields", std::move(fields)}})
                .is_null();
}

void MainWindow::setUpWorkholding(std::optional<Uuid> setupId) {
    if (WorkholdingSetupDialog* dialog = workholdingDialog(setupId)) {
        dialog->exec();
    }
}

WorkholdingSetupDialog* MainWindow::workholdingDialog(std::optional<Uuid> setupId) {
    if (!setupId) {
        setupId = currentSetupId();
    }
    const document::Setup* setup = setupId ? doc_->project().findSetup(*setupId) : nullptr;
    if (!setup) {
        return nullptr;
    }
    // A setup keeping its source's workholding (DL-0101): set up where it is its own, at the
    // start of a chain of setups keeping it.
    const document::Setup* own = setup;
    while (const document::Setup* source = document::workholdingSource(doc_->project(), *own)) {
        own = source;
    }
    if (own != setup) {
        statusBar()->showMessage(
            tr("Setup '%1' keeps the workholding of setup '%2': setting it up there")
                .arg(QString::fromStdString(setup->name), QString::fromStdString(own->name)),
            8000);
        setup = own;
    }
    auto* dialog = new WorkholdingSetupDialog(*doc_, setup->id, doc_->project().displayUnit, this);
    dialog->setAttribute(Qt::WA_DeleteOnClose);
    connect(dialog, &QDialog::accepted, this, [this, dialog] {
        try {
            int broken = 0;
            doc_->transaction("Set up workholding", [&] {
                if (const document::Document* from = dialog->softJawsFrom()) {
                    // The soft jaws as they were generated there, then what was set after.
                    doc_->takeWorkholding(*from, dialog->setupId());
                    const Json made =
                        document::commands::run(*doc_, "setup.generate_soft_jaws",
                                                Json{{"setup", dialog->setupId().toString()}});
                    broken = static_cast<int>(made.value("broken", Json::array()).size());
                }
                doc_->takeWorkholding(dialog->edited(), dialog->setupId());
            });
            if (broken > 0) {
                QMessageBox::warning(
                    this, tr("Soft jaws"),
                    tr("The soft jaws have other faces now, and %n face(s), edge(s) or point(s) "
                       "picked on them could not be found again. Pick them again in the "
                       "operations and setups that show a problem.",
                       nullptr, broken));
            }
        } catch (const Error& e) {
            QMessageBox::warning(this, tr("Workholding"), QString::fromUtf8(e.what()));
        }
    });
    return dialog;
}

void MainWindow::showFittingsLibrary() {
    LatheFittingsDialog dialog(this);
    dialog.exec();
    // The setup page lists what the library has.
    refresh();
}

void MainWindow::showWorkholdingLibrary() {
    WorkholdingLibraryDialog dialog(this);
    const auto setupId = currentSetupId();
    const document::Setup* setup = setupId ? doc_->project().findSetup(*setupId) : nullptr;
    if (setup) {
        const Uuid id = setup->id;
        dialog.setUseHandler(
            QString::fromStdString(setup->name),
            [this, id](const document::WorkholdingPackage& pkg) {
                QApplication::setOverrideCursor(kWaitCursor);
                try {
                    CancelToken cancel;
                    NullProgress progress;
                    doc_->useWorkholding(
                        pkg, document::importWorkholdingBodies(pkg, cancel, progress), id);
                    QApplication::restoreOverrideCursor();
                } catch (const Error& e) {
                    QApplication::restoreOverrideCursor();
                    QMessageBox::warning(this, tr("Workholding"), QString::fromUtf8(e.what()));
                }
            });
        if (setup->workholding) {
            dialog.selectTemplate(setup->workholding->templateId);
        }
    }
    dialog.exec();
    panel_->showSelection(tree_->selection()); // the library may have changed
}

void MainWindow::editProjectTools() {
    openToolLibraryWindow(true, std::nullopt);
}

} // namespace ocam::gui
