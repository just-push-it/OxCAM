// SPDX-FileCopyrightText: OxCAM contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include "AppUpdate.hpp"
#include "Commands.hpp"
#include "PostsDialog.hpp"
#include "ProjectTree.hpp"
#include "UpdateCheck.hpp"
#include "UpdateSystem.hpp"

#include <ocam/document/Document.hpp>
#include <ocam/document/ProjectLock.hpp>
#include <ocam/toolpath/Toolpath.hpp>

#include <QEvent>
#include <QMainWindow>
#include <QPointF>
#include <QPointer>
#include <QStringList>
#include <array>
#include <deque>
#include <filesystem>
#include <functional>
#include <map>
#include <memory>
#include <optional>
#include <set>
#include <string>
#include <utility>
#include <vector>

class QAction;
class QDockWidget;
class QStackedWidget;
class QHBoxLayout;
class QMenu;
class QLabel;
class QThread;
class QTimer;

namespace ocam::gui {

class AgentLink;
class OcctView;
class PropertyPanel;
class SetupPlacementPanel;
class SketchEditor;
class WorkholdingSetupDialog;
class SimulationPanel;
class TurretWindow;
class ToolpathDataDialog;

namespace test {
class MainWindowProbe;
}

class MainWindow : public QMainWindow {
    Q_OBJECT
    friend class test::MainWindowProbe;

public:
    explicit MainWindow(QWidget* parent = nullptr);
    ~MainWindow() override;

    /// Opens a project (.ocam) or a tool library (.ocamtools), or imports a STEP model into the
    /// current project. Long work runs on a worker thread; loadFinished() reports the outcome.
    void openFile(const QString& path);
    /// Whether the system has asked this window to open a file. macOS does that with an event
    /// (QFileOpenEvent) for a double-click in the Finder, where other systems start the program
    /// with the file as its argument.
    bool askedToOpenFile() const noexcept { return askedToOpenFile_; }

    /// Posts the current setup and shows the program (Setup > Post Process).
    void postProcessSetup();
    /// Posts only the toolpaths selected in the project tree, of one setup, as a complete
    /// program (Post Selected, #140). Those turned off are not posted.
    void postSelected();

    /// The setup's post and its option values (the setup page's Configure button); true when
    /// the user saved them.
    bool configurePost(const Uuid& setupId, bool forPosting = false);

    /// Simulates the current setup and shows the result (Setup > Simulate).
    void simulateCurrentSetup();
    /// Shows the simulation of the operation's setup at one of its toolpath's fixture hits
    /// (DL-0106): playback at the end of the hit's first move. Simulates the setup first when it
    /// has no simulation of its current state.
    void showFixtureHit(const Uuid& operationId, int index);

    /// The start hub (new, open, recent projects, tips); runs the chosen action.
    void showStartHub();
    /// Asks GitHub for a newer release when checks at startup are on and the last check is a
    /// day old (oxcam-gui calls it once at startup). A newer release shows in the status bar
    /// and the start hub.
    void checkForUpdatesIfDue();
    /// Says once that these operation types' saved defaults machined outside their machining
    /// boundary, which is gone, so new ones start with none (configureApplication, #409).
    void showDroppedBoundaryDefaults(const std::vector<std::string>& types);
    /// The machine library; with a current setup, offers to use a machine for it.
    void showMachineLibrary();
    /// The workholding library; with a current setup, offers to use a vise for it.
    void showWorkholdingLibrary();
    void showFittingsLibrary();
    void showSnippetLibrary();
    /// Libraries > Posts (#262).
    void showPostsLibrary();
    void exportSetupSheet();
    /// Places a setup's work on its machine (the current setup when unset), in this window: the
    /// placement panel takes the properties' place and the view shows the machine until Done
    /// (the change committed) or Cancel.
    void placeOnMachine(std::optional<Uuid> setupId = std::nullopt);
    /// Sets up a setup's workholding (the current setup when unset): what holds the stock, its
    /// jaws, the project's copies; modal, taken on OK.
    void setUpWorkholding(std::optional<Uuid> setupId = std::nullopt);
    /// Edit > Preferences, on one of its pages.
    void showPreferences(int page = 0);

    /// The commands users bind keys to and pin to the toolbar.
    const CommandRegistry& commands() const noexcept { return commands_; }

signals:
    void loadFinished(bool success);

protected:
    void closeEvent(QCloseEvent* event) override;
    /// Watches the application's mouse clicks for clickOutsideView, and for the files the system
    /// asks to open.
    bool eventFilter(QObject* watched, QEvent* event) override;

private:
    /// A click in this window or one of its dialogs, menus or docks outside the 3D view (#275):
    /// pressing outside the view and the property panel ends picking an operation's geometry as
    /// Done does, and once the click is handled (what it does may use the view's selection) the
    /// view's selection is cleared, and so is the geometry list's unless the click was in the list
    /// or a contour's settings (#665). Clicks in the view, or in a menu it opens, change nothing;
    /// nor does opening a menu, the right button's included, only choosing one of its actions.
    /// `at` is the global position.
    void clickOutsideView(QWidget* target, bool press, Qt::MouseButton button, const QPointF& at);
    bool viewClearPosted_ = false; ///< A clear of the view's selection is queued.
    /// A click as clickOutsideView's filter saw it: a copy passed on to a parent has the same.
    struct ClickSeen {
        QEvent::Type type = QEvent::None;
        QPointF at;
        quint64 time = 0;
    };
    /// The last click seen and the widget clicked, to tell a click passed on to the widget's
    /// parents from a new one.
    ClickSeen lastClick_;
    QPointer<QWidget> lastClickTarget_;
    /// The files the system asked to open that wait for their turn: for a dialog to close, or for
    /// the user to finish or cancel a sketch or a placement.
    QStringList filesToOpen_;
    bool askedToOpenFile_ = false;
    void openNextFile();
    QString selectionText_; ///< The status bar's description of the view's selection.
    /// Starts placeOnMachine and returns its panel (nullptr when the setup cannot be placed).
    SetupPlacementPanel* startPlacement(std::optional<Uuid> setupId);
    /// Ends placeOnMachine: `apply` commits the placement; the properties and the view come back.
    /// False when the project refuses it (said in a message): the panel stays open.
    bool endPlacement(bool apply);
    /// Puts the placement as edited in the project (one undo step); false when it is refused.
    bool storePlacement();
    /// Undo and Redo while placing: the placement panel's own steps.
    void updatePlacementUndo();
    /// A new boundary sketch (DL-0105), on the planar face picked in the view or else on the
    /// current setup's XY plane, opened in the sketch mode.
    void newSketch();
    /// The sketch mode (SketchEditor) in the view's place, for a sketch of the project.
    SketchEditor* editSketch(const Uuid& sketchId);
    /// Ends the sketch mode: `apply` stores the sketch (one undo step). False when the project
    /// refuses it (said in a message): the editor stays open.
    bool endSketch(bool apply);
    /// Puts the sketch as edited in the project; false when it is refused.
    bool storeSketch();
    /// Undo and Redo while sketching: the editor's own steps.
    void updateSketchUndo();
    /// The dialog of setUpWorkholding, not yet shown (nullptr when the setup cannot have one): it
    /// deletes itself when closed, and OK commits what it holds.
    WorkholdingSetupDialog* workholdingDialog(std::optional<Uuid> setupId);
    void createActions();
    void setDocument(std::unique_ptr<document::Document> doc);
    void scheduleRefresh();
    void refresh();
    void refreshView();
    /// The current setup's vise closes on what earlier setups left (DL-0150): works that out in the
    /// background once their toolpaths are there, then draws the vise where it closes.
    void closeViseOnCarriedStock();
    void updateTitle();

    void newProject();
    void openProjectDialog();
    void importStepDialog();
    /// Imports a STEP model; with `fixtureFor`, as a fixture of that setup.
    void importStep(const QString& path, std::optional<Uuid> fixtureFor = std::nullopt);
    /// Asks for a STEP file and imports it as a fixture of `setupId` (default: the current
    /// setup).
    void importFixtureDialog(std::optional<Uuid> setupId = std::nullopt);
    void openProject(const QString& path);
    bool save();
    bool saveAs();
    /// Asks where to save the project; empty when cancelled.
    QString askSavePath();
    bool saveTo(const QString& path);
    /// Asks about unsaved changes, those of an open sketch or placement among them; false keeps
    /// the project. Save finishes the sketch or placement; after Discard it stays open until the
    /// project is replaced.
    bool maybeSave();

    void addSetup();
    /// `kind`: a G-code insert's (its "kind" parameter); "snippet" chooses one from the library.
    void addOperation(const QString& type, const QString& name, const QString& kind = {});
    /// Adds a G-code insert from a snippet chosen in the library (issue #247).
    void insertFromSnippet();
    /// Adds a G-code insert of `snippet` to the current setup, copying the snippet into the
    /// project if it has none of that id.
    void insertSnippet(const document::Snippet& snippet);
    /// The add-operation submenus; `toolTips` shows what each operation is for (not in
    /// right-click menus).
    void populateOperationMenu(QMenu* menu, bool toolTips = false);
    /// The "add operation" commands, by group (2D, holes, 3D, multi-axis, turning).
    void createOperationActions();
    std::vector<std::vector<QAction*>> operationActions_;
    /// The operations of one group as menu actions.
    void addOperationActions(QMenu* menu, std::size_t group);
    void createToolBar();
    /// The toolbar's pinned commands, from the settings (hidden when there are none).
    void updatePinnedSection();
    QHBoxLayout* pinnedRow_ = nullptr;
    std::vector<QAction*> pinnedSection_;
    CommandRegistry commands_;
    QAction* simulateAction_ = nullptr;
    QAction* postAction_ = nullptr;
    QAction* postSelectedAction_ = nullptr;
    QAction* copyAction_ = nullptr;
    QAction* pasteAction_ = nullptr;
    QAction* deleteAction_ = nullptr;
    QAction* renameAction_ = nullptr;
    /// Simulation mode (the simulation dock is open): editing actions and the property panel
    /// are locked so the program cannot change under the simulation.
    void setSimulationMode(bool on);
    bool simulationMode_ = false;
    /// Models hidden in the 3D view by their eye in the tree (#570). View only: kept while the
    /// project is open, never saved.
    std::set<Uuid> hiddenModels_;
    void toggleModelShown(const Uuid& model);
    bool workholdingPickable_ = false; ///< The workholding's parts take picks (a WCS origin).
    /// The selected operation the view last saw, and its orientation then (#129): turning it
    /// turns the view; selecting another does not (#448).
    std::optional<Uuid> orientedOperation_;
    std::optional<document::ToolOrientation> orientedTurns_;
    /// The next refreshView() turns the view to the selected operation (a double-click, #448).
    bool orientRequested_ = false;
    std::vector<QAction*> editActions_;
    std::vector<QWidget*> editWidgets_;
    QLabel* simulationBanner_ = nullptr;
    /// Help > Check for Updates, and the check at startup.
    UpdateCheck* updates_ = nullptr;
    /// "OxCAM x.y.z is available" in the status bar, hidden until a check finds one.
    QLabel* updateBanner_ = nullptr;
    void showNewerRelease(const UpdateCheck::Release& release);
    /// Help > Check for Updates: checks now and says what it found.
    void checkForUpdatesNow();
    /// Offers a newer release: to install it when this copy was installed by the installer and
    /// the release can be checked, else to open its page.
    void offerRelease(const UpdateCheck::Release& release);
    bool updateCheckPending_ = false;
    std::optional<UpdateIdentity> updateIdentity_ = updateIdentity();
    UpdateSystem updateSystem_ = updateSystem();
    void deleteSelected();
    /// Posts a setup, or with `only` just those of its operations (#140), and shows the program.
    void postProcess(const Uuid& setupId, const std::vector<Uuid>& only);
    /// The operations selected in the project tree, in program order, or a selected folder's
    /// (none when other items are).
    std::vector<Uuid> selectedOperations() const;
    /// Moves operations (in program order) to a setup, in front of the operation or folder
    /// `before`, or at the end of `folder` (unset: of the setup), as one undo step (#140, #194).
    void moveOperations(const std::vector<Uuid>& operations, const Uuid& setup,
                        const std::optional<Uuid>& before, const std::optional<Uuid>& folder);
    /// Folders of operations (#194): moved as moveOperations moves operations; a new empty one
    /// (in `parent`, in front of `before`); one holding operations; a copy; deleted, asking
    /// whether its operations go too.
    void moveFolder(const Uuid& folder, const Uuid& setup, const std::optional<Uuid>& before,
                    const std::optional<Uuid>& parent);
    /// With `pattern` (folder.add's), a pattern folder (#220): its page sets the pattern.
    void newFolder(const Uuid& setup, const std::optional<Uuid>& parent,
                   const std::optional<Uuid>& before, const Json& pattern = Json());
    void groupInFolder(const Uuid& setup, const std::vector<Uuid>& operations,
                       const Json& pattern = Json());
    /// Makes a folder a pattern folder (a linear pattern to start from) or a plain one again.
    void setFolderPattern(const Uuid& folder, bool pattern);
    void duplicateFolder(const Uuid& folder);
    void deleteFolder(const Uuid& folder);
    /// Copies the selected operations to the clipboard, and pastes them after the selected one or
    /// at the end of the selected setup (#140).
    void copySelected();
    void pasteOperations();
    void setOperationsEnabled(const std::vector<Uuid>& operations, bool on);
    void duplicateOperations(const std::vector<Uuid>& operations);
    /// Generates the operations' toolpaths again (not looked up in the cache).
    void regenerateOperations(const std::vector<Uuid>& operations);
    /// Runs project edits as one undo step (commands::runBatch); a refusal is shown and changes
    /// nothing. Returns the batch's result, null when refused.
    Json runBatch(const std::string& label, const Json& commands);
    /// Shows what the edits' results say in "notes" (operations turned off by a move).
    void showNotes(const QString& title, const Json& results);
    /// Runs an edit of the command layer (ADR-0010) as one undo step labelled `label`; a refusal
    /// is shown and changes nothing. Returns the command's result, null when refused.
    Json runCommand(const std::string& label, std::string_view command, const Json& args);
    /// A change of the project's fields, run as the commands that make it
    /// (commands::applyChange); a refusal is shown and changes nothing (false).
    bool changeProject(const std::string& label,
                       const std::function<void(document::Project&)>& change);
    /// What Libraries > Posts reads and changes of the project.
    PostsDialog::ProjectHooks postsHooks();
    void showContextMenu(const Selection& selection, const QString& group, const QPoint& pos);
    /// The project tree's menu for an item or a group; false when there is none.
    bool fillContextMenu(QMenu& menu, const Selection& selection, const QString& group);
    void renameSelected();
    /// Renames an item of the project tree, as one undo step "Rename".
    void renameItem(const Selection& item, const QString& name);
    void duplicateSetup(const Uuid& setupId);
    void duplicateOperation(const Uuid& operationId);
    void regenerateToolpaths(const Uuid& setupId);
    void updateRecentMenu();
    /// The view's colours from the preferences.
    void applyColors();
    /// A new empty document in the preferred unit.
    std::unique_ptr<document::Document> newDocument() const;
    void editToolLibrary(const std::filesystem::path& file);
    void openToolLibraryFile(const QString& path);
    /// The tool library window on the default library.
    void showToolLibraries();
    /// Libraries > Tool Libraries: the tool library window on the project's tools (on the
    /// default library while simulating).
    void openToolLibraries();
    /// The tool library window, showing the project's tools (`project`) or a library file (the
    /// default when none is given). With `forOperation`, the window's Select button copies the
    /// selected tools into the project and has the operation use the first that suits it, then
    /// closes the window. With `project` and `toolOf`, that operation's tool and cutting preset
    /// are selected.
    void openToolLibraryWindow(bool project, const std::optional<std::filesystem::path>& file,
                               const std::optional<Uuid>& forOperation = std::nullopt,
                               const std::optional<Uuid>& toolOf = std::nullopt);
    /// The operation's tool picker asked for a tool from a library.
    void chooseLibraryTool(const Uuid& operationId);
    /// The button beside the operation's tool picker: edits the project's copy of its tool.
    void editOperationTool(const Uuid& operationId);
    /// Shows the in-process stock after the selected operation (View > In-Process Stock).
    void updateStockPreview();
    void editProjectTools();

    /// Runs `work` on a thread of its own and `done` on the GUI thread afterwards; `cancel`
    /// stops the work. The window cancels what still runs as it closes and waits for it.
    template <typename Work, typename Done>
    void runInBackground(std::shared_ptr<CancelToken> cancel, Work work, Done done);

    // Toolpaths: generated in the background, cached by input key.
    void updateToolpaths();
    void startNextToolpathJob();
    void refreshToolpathDisplay();
    /// The project tree's line for an operation: its estimated time and its tooltip (type, tool,
    /// time, moves, warnings or why it has no toolpath).
    ProjectTree::OperationInfo operationInfo(const Uuid& operationId) const;
    ProjectTree::OperationState toolpathState(const Uuid& operationId) const;
    /// The in-process stock state of each enabled operation (#251), as the simulation panel last
    /// said (refreshStockStates); the tree's icons and tooltips show it.
    std::map<Uuid, ProjectTree::StockState> stockStates_;
    /// Takes the stock states from the simulation panel, and refreshes the tree when they
    /// changed.
    void refreshStockStates();
    /// The earlier operations of its setup an operation waits for (#200): it depends on the
    /// in-process stock before it (document::dependsOnStockBefore) and their toolpaths are
    /// still to come. Empty when it does not wait.
    std::vector<const document::Operation*> waitsFor(const Uuid& operationId) const;
    /// An operation's moves in a window of their own (its right-click menu).
    void showToolpathData(const Uuid& operationId);
    /// Brings the open toolpath data windows up to date with the operations' toolpaths.
    void refreshToolpathData();

    /// Setup that the current selection belongs to (or the first setup).
    std::optional<Uuid> currentSetupId() const;

    struct ToolpathEntry {
        std::string key;
        std::shared_ptr<const toolpath::Toolpath> path;
        /// The holder warning among the path's (document::holderWarning, as it was handed out):
        /// the blocks are not among the key's inputs, so it is brought up to date on a path kept.
        std::optional<std::string> holder;
        /// The path's lengths and times at the rapid rate `statsRapidRate` (the setup's machine's
        /// when worked out; again when the machine's changes).
        mutable std::optional<toolpath::Stats> stats;
        mutable double statsRapidRate = 0.0;
        QString error;
        bool pending = false;
    };
    /// Brings the holder warning on `entry`'s path up to date with the blocks as they are now
    /// (the blocks are not among the key's inputs). True when it changed.
    bool refreshHolderWarning(ToolpathEntry& entry, const document::Setup& setup,
                              const document::Operation& op);
    struct ToolpathJob {
        Uuid operationId;
        Uuid setupId;
        std::string key;
    };
    std::map<Uuid, ToolpathEntry> toolpaths_;
    std::map<Uuid, QPointer<ToolpathDataDialog>> toolpathData_;
    std::deque<ToolpathJob> jobs_;
    bool jobRunning_ = false;
    bool closingVise_ = false; ///< closeViseOnCarriedStock is at work.
    ToolpathJob runningJob_;
    std::shared_ptr<CancelToken> jobCancel_;

    std::unique_ptr<document::Document> doc_;
    /// part.ocam.lock while the document's file is open here (ADR-0010 section 3): oxcam-cli
    /// does not edit it behind this window's back.
    std::unique_ptr<document::ProjectLock> lock_;
    /// "Also open in another OxCAM", kept in the status bar while it is so (a passing message
    /// would be replaced by "Opened" at once).
    QLabel* lockWarning_ = nullptr;
    /// Holds the lock of the document's file (none for a document not saved yet).
    void holdLock();
    int listener_ = 0;
    bool refreshPending_ = false;
    std::shared_ptr<CancelToken> loadCancel_;
    bool loadingProject_ = false; ///< What loadCancel_ stops is a project, not a STEP import.
    /// The threads runInBackground started that have not finished, each with what cancels it.
    std::vector<std::pair<QThread*, std::shared_ptr<CancelToken>>> background_;

    OcctView* view_ = nullptr;
    ProjectTree* tree_ = nullptr;
    PropertyPanel* panel_ = nullptr;
    QDockWidget* panelDock_ = nullptr;
    SetupPlacementPanel* placing_ = nullptr; ///< While placing a setup on its machine.
    QStackedWidget* centre_ = nullptr;       ///< The view, or the sketch mode in its place.
    SketchEditor* sketching_ = nullptr;      ///< While editing a sketch.
    Uuid sketchId_;
    SimulationPanel* simPanel_ = nullptr;
    QDockWidget* simDock_ = nullptr;
    /// The current setup's machine and turret, beside the setup page (its turret section's
    /// Turret preview shows it).
    TurretWindow* turretWindow_ = nullptr;
    QAction* undo_ = nullptr;
    QAction* redo_ = nullptr;
    QMenu* recentMenu_ = nullptr;
    /// What AI agents attached to this window act on (ADR-0010 section 5), and their link.
    class AgentWindow;
    std::unique_ptr<AgentWindow> agentWindow_;
    AgentLink* agentLink_ = nullptr;
    /// Toolpaths shown in the view: 0 = every operation of the setup, 1 = the selected
    /// operation only, 2 = none.
    int toolpathMode_ = 0;
    /// No toolpath is shown while a pick waits in the view (#196), whatever toolpathMode_ says.
    bool toolpathsHeldOff_ = false;
    /// The View > Toolpaths modes, also shown as the toolbar's Toolpath Display section.
    std::array<QAction*, 3> toolpathModeActions_{};
    QAction* previewAction_ = nullptr;
    QAction* showStockAction_ = nullptr;
    QAction* transparentStockAction_ = nullptr;
    QTimer* previewTimer_ = nullptr;
};

} // namespace ocam::gui
