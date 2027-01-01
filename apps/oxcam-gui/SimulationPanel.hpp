// SPDX-FileCopyrightText: OxCAM contributors
// SPDX-License-Identifier: GPL-3.0-or-later
//
// Simulation dock: runs the stock simulation of a setup in the background and plays it back
// (operation checkpoints plus a move slider), with the part comparison colour map, the tool,
// statistics, the list of collisions and the machine moving with its axes (DL-0037).
//
// The playback controls stay at the top; what is shown, the machine, the stock's figures and the
// collisions are sections below them that fold away and scroll.

#pragma once

#include "OcctView.hpp"

#include <ocam/document/Simulate.hpp>
#include <ocam/machine/Model.hpp>

#include <QElapsedTimer>
#include <QStringList>
#include <QThread>
#include <QWidget>
#include <atomic>
#include <deque>
#include <functional>
#include <map>
#include <memory>
#include <mutex>
#include <optional>
#include <set>
#include <string>
#include <vector>

class QCheckBox;
class QColor;
class QComboBox;
class QDoubleSpinBox;
class QLabel;
class QListWidget;
class QProgressBar;
class QPushButton;
class QSlider;
class QTimer;
class QToolButton;

namespace ocam::gui {

class InFlightSimulations;
struct PartialSlot;
class UnitSpinBox;
class FoldSection;
struct StockSourceContext;

namespace test {
class SimulationPanelProbe;
}

class SimulationPanel : public QWidget {
    Q_OBJECT
    friend class test::SimulationPanelProbe;

public:
    using SnapshotFn = std::function<std::shared_ptr<const document::Document>()>;
    /// Up-to-date generated toolpaths of a setup's operations (by operation id), so the
    /// simulation does not generate them again.
    using ToolpathsFn = std::function<std::map<Uuid, std::shared_ptr<const toolpath::Toolpath>>(
        const document::Document&, const Uuid& setupId)>;

    SimulationPanel(OcctView* view, SnapshotFn snapshot, ToolpathsFn toolpaths,
                    QWidget* parent = nullptr);
    ~SimulationPanel() override;

    /// Simulates a setup of the current document (replacing any shown simulation), or only up to
    /// and including `lastOperation`. With `startAt`, the simulation shows that operation after
    /// `startMove` of its moves when done (0: its start, the stock as the operations before it
    /// left it), else the end.
    void simulate(const Uuid& setupId, std::optional<Uuid> lastOperation = std::nullopt,
                  std::optional<Uuid> startAt = std::nullopt, std::size_t startMove = 0);
    /// Shows the in-process stock after an operation (and everything before it) once it is
    /// computed (#238): from a simulation still valid for it, or the background computation's
    /// operations done so far (#240). It never starts or restarts a computation: the setup, when
    /// still to be done, only goes first in the background queue. The stock shows even with the
    /// dock hidden until stopPreview().
    void previewOperation(const Uuid& setupId, const Uuid& operationId);
    void stopPreview();
    bool previewing() const noexcept { return previewActive_; }
    /// The setup that the Simulate button runs.
    void setCurrentSetup(const std::optional<Uuid>& setupId);
    /// Works out the in-process stock of every setup of the document in the background, in
    /// program order, until each is complete (#240): one setup at a time, from the local
    /// simulation cache when it has it, going on from its operations whose stock did not change
    /// (#198) and publishing each operation as it is done. `waiting`: setups whose toolpaths are
    /// still being generated; they and the setups whose stock comes from them start once called
    /// again without them, so generation comes first. A computation still valid goes on; one the
    /// document changed under is stopped (markStale) and goes on from what it had done. A
    /// simulation the user asks for comes first; one of a setup being worked out is waited for.
    void computeInBackground(const std::set<Uuid>& waiting);
    /// True while the in-process stock of a setup is being worked out or waits to be.
    bool computingInBackground() const noexcept {
        return prepareRunning_ || !prepareQueue_.empty();
    }
    /// The in-process stock preview waits for its operation's stock, which is being worked out.
    bool previewWaiting() const;
    /// Where an operation's in-process stock has got (#251): computed (in a simulation kept
    /// here, or complete in the local cache), being computed now (the first one not computed of
    /// the setup being worked out), waiting (its setup is queued, waits for its toolpaths or is
    /// being worked out), not computed (and not to be, as things are: a computation failed), or
    /// failed (its entry in the simulation has an error, so it was not simulated: not ready).
    enum class StockProgress { NotComputed, Waiting, Computing, Ready, Failed };
    /// Of every enabled operation of the document's setups (an operation in a pattern folder is
    /// ready once its last instance is). stockProgressChanged() says when it may have changed.
    std::map<Uuid, StockProgress> stockProgress() const;
    /// The document changed: the shown simulation may no longer match it, and a background
    /// computation it invalidates stops.
    void markStale();
    /// The setup's toolpaths are being generated again (Regenerate Toolpaths): forgets its
    /// simulations and those of the setups whose stock comes from it, and empties the local
    /// cache. Their key is the toolpaths' input keys, which do not change between builds, so
    /// they would replay the toolpaths generated before. Simulations already running are not
    /// kept when done.
    void forgetSimulations(const Uuid& setupId);
    /// Removes the simulation from the view and ends the preview (the dock's Close). The
    /// in-process stock computed in the background goes on: a simulation the user waits for
    /// that is one of its setups stays computing for the background.
    void closeSimulation();
    /// Another document opens: closeSimulation(), and everything worked out in the background
    /// for this one is dropped (its computation stops).
    void closeDocument();
    /// Shows the end of the last operation with the comparison colours.
    void showFinal();
    /// Shows the stock after `move` moves of operation `op` (clamped).
    void showPosition(int op, std::size_t move);

    /// Unit of the lengths and volumes shown.
    void setDisplayUnit(LengthUnit unit);
    /// The colour of uncut material; the stock shown now is drawn again in it.
    void setStockColour(const QColor& colour);
    /// The simulation dock was shown or hidden: the simulation leaves the 3D view (kept) or comes
    /// back. Previews keep showing either way.
    void setDockShown(bool shown);

    /// True while the simulation or a playback frame is being computed.
    bool busy() const noexcept { return simRunning_ || frameRunning_; }

    /// While suppressed (picking geometry) the simulated stock leaves the view.
    void setSuppressed(bool suppressed);

signals:
    void simulationFinished(bool success);
    /// Close was pressed: leave simulation mode.
    void closed();
    /// The in-process stock preview is (non-empty text, for the view) or is no longer being
    /// computed (empty).
    void previewBusyChanged(const QString& text);
    /// An operation's stock was computed, or a computation started, stopped or was queued:
    /// stockProgress() may give something else.
    void stockProgressChanged();

protected:
    /// Playback keys while the simulation shows (Space, the arrow keys), unless the focus is
    /// somewhere that takes them (text, lists, the slider, menus).
    bool eventFilter(QObject* watched, QEvent* event) override;
    /// A change of theme: the drawn pictures and coloured texts follow it.
    void changeEvent(QEvent* event) override;

private:
    /// A playback position: `move` moves of operation `op` done, and `fraction` of the next.
    struct Position {
        int op = 0;
        std::size_t move = 0;
        double fraction = 0.0;
        /// The machine between operations (lathes DL-0067, mills DL-0099): seconds into the
        /// moves before this operation's first, when not negative.
        double between = -1.0;
        bool operator==(const Position&) const = default;
    };

    template <typename Work, typename Done>
    void runInBackground(Work work, Done done,
                         QThread::Priority priority = QThread::InheritPriority);

    void cancelSimulation();
    /// Makes `sim` the simulation shown (`error` when there is none). `showEnd`: playback shows
    /// its end (else the caller shows a position).
    void simulationDone(std::shared_ptr<const document::SetupSimulation> sim, const QString& error,
                        bool showEnd = true);
    void rebuildControls();
    void operationChanged(int index);
    void sliderChanged(int value);
    void togglePlay();
    void step(int direction);
    /// One move forward or back (crossing into the neighbouring operation), paused.
    void stepMove(int direction);
    void playTick();
    /// A place where playback pauses with Stop on collision: the position after the move that
    /// collides (or the operation's first move, for a collision in the machine's moves before it)
    /// and the collisions there, as the list names them.
    struct CollisionStop {
        int op = 0;
        std::size_t move = 0; ///< Moves done, as the slider shows it.
        double time = 0.0;    ///< Machine time into the operation [s].
        QStringList names;
        std::vector<int> rows; ///< Their rows in the collision list.
    };
    /// Per simulation: the stops in playback order.
    std::vector<CollisionStop> stops_;
    /// The stop playback paused at, which playing on from it passes.
    std::optional<std::size_t> passedStop_;
    /// The first stop from (op0, t0) (inclusive) to (op1, t1) after the stop passed, if any.
    std::optional<std::size_t> nextStop(int op0, double t0, int op1, double t1) const;
    void pauseAtStop(std::size_t index);
    void clearStop();
    /// Starts a stock frame for `at`, or the slider position.
    void requestFrame(std::optional<Position> at = std::nullopt);
    void startFrame(Position target);
    std::size_t movesOf(int op) const;
    /// Machine time of an operation [s] and the position at time `t` into it.
    double durationOf(int op) const;
    Position positionAt(int op, double t) const;
    /// The tool tip and axis at a position (WCS), interpolated within the move.
    std::pair<Vec3, Vec3> toolPose(const Position& at) const;
    /// The machine at a position: the scene of its parts and the project frame in the view
    /// (nullopt where the machine has no position); `axes` gets the axis positions (machines with
    /// their own model). With the machine hidden, its frame in the view alone (`shown` false).
    struct MachineAt {
        bool shown = false; ///< The machine is drawn: `scene` and `modelMoves` hold it.
        bool fixed = false; ///< Drawn in its own frame, the work placed on it (Machine fixed).
        OcctView::MachineScene scene;
        Transform3 viewFromProject = Transform3::Identity();
        Transform3 viewFromMachine = Transform3::Identity(); ///< The machine's frame in the view.
        std::map<Uuid, Transform3> modelMoves;               ///< A lathe's tailstock on its way in.
    };
    std::optional<MachineAt> machineAt(const Position& at, QString* axes) const;
    /// The same on a lathe with a layout: the axes come from the turret's working tool.
    std::optional<MachineAt> latheMachineAt(const Position& at, QString* axes) const;
    /// How long the machine takes between operations before this one [s].
    double betweenDuration(int op) const;
    /// A mill between operations (DL-0099): the machine's axes at the position, and whether the
    /// last operation's tool is still in the spindle; nullopt elsewhere.
    std::optional<machine::AxisPosition> millBetween(const Position& at, bool* oldTool) const;
    /// The tool in the spindle at a position: the operation's, or the one before it's until the
    /// tool change between them.
    std::shared_ptr<const sim::ToolShape> toolAt(const Position& at) const;
    /// Puts the playback clock at the slider position. At an operation's start that is its first
    /// move: the machine's moves before it show when playback runs into it from the one before.
    void syncPlayTime();
    /// The position shown with playback paused: where playback paused in the machine's moves
    /// between operations, else the slider's.
    Position shownPosition() const;
    /// What the machine does at a position in its moves between operations (`between` set): the
    /// tool change, the index or the approach.
    QString betweenText(const Position& at) const;
    void updateMoveLabel();
    void updateStatus();
    /// A status that is one plain text (updateStatus writes the simulation's).
    void setStatus(const QString& text);
    /// The play button shows play or pause.
    void setPlaying(bool playing);
    /// Draws the buttons' pictures and the coloured texts in the current theme's colours.
    void applyTheme();
    /// The collisions section shows with their number, or not at all when there are none.
    void updateCollisionsSection();
    /// A line of the stock's figures: what it is and its value (`alert`: drawn as a problem).
    struct StatRow {
        QString label;
        QString value;
        bool alert = false;
    };
    std::vector<StatRow> statRows_;
    void showStats();

    /// The machine's parts from this index on are the tools in a lathe's turret (toggled with the
    /// Tool box, not listed with the machine's parts).
    std::size_t toolPartsFrom_ = 0;
    OcctView* view_;
    SnapshotFn snapshot_;
    ToolpathsFn toolpaths_;
    /// simulationInputKey of `sim_`: simulating an unchanged setup again reuses it.
    std::string simKey_;
    LengthUnit unit_ = LengthUnit::Millimeter;
    bool sceneShown_ = false; // the dock starts hidden
    bool dockShown_ = false;
    bool suppressed_ = false;
    bool previewActive_ = false;
    std::optional<Uuid> previewOperation_;
    Uuid previewSetup_; ///< The setup of previewOperation_.
    /// Where in sim_ the preview's stock is, when it is ready (#238): only that frame (the end of
    /// an operation, or the initial stock for a disabled operation before any enabled one) goes
    /// into the view while the dock is hidden. Unset: nothing is ready for it, no stock shows.
    std::optional<Position> previewAt_;
    /// What the simulation puts in the view now: nothing, the end of an operation for the preview,
    /// or a playback frame (the dock shown).
    enum class ViewFrame { None, Preview, Playback };
    ViewFrame viewFrame_ = ViewFrame::None;
    std::optional<Uuid> viewOperation_; ///< ViewFrame::Preview: the operation whose stock it is.
    /// Takes the simulated stock out of the view (the initial stock does not come back while the
    /// in-process stock is on, view::Scene::setInProcessStock).
    void clearViewFrame();
    /// Whether a frame of `sim` at `at` may go into the view: any while the dock shows; for the
    /// preview, the end of its operation when it is ready.
    bool frameWanted(const document::SetupSimulation* sim, const Position& at) const;
    /// Shows the preview's stock from the best simulation that has it as the document gives it
    /// (a whole one first, then the operations done so far of one being worked out; only whole
    /// ones while the dock shows, or with `wholeOnly`). False when none has it yet. A simulation
    /// whose later operations changed still has the stock of those before them (#238).
    bool showPreviewStock(bool wholeOnly = false);
    /// A simulation of the setup changed (a whole one done, operations done so far): the
    /// preview's stock shows when it was waiting for it, or from the whole one instead of one
    /// done so far.
    void updatePreviewStock(const Uuid& setupId);
    /// The operation whose start the simulation asked for shows when done (simulate()).
    std::optional<Uuid> startAt_;
    std::size_t startMove_ = 0;            ///< With startAt_: how many of its moves to show done.
    std::optional<Uuid> simLastOperation_; ///< The `lastOperation` sim_ was computed with.
    void updateSceneShown();
    void updatePreviewBusy();
    QString previewBusyText_;

    std::shared_ptr<const document::SetupSimulation> sim_;
    /// sim_ has only the operations done so far of a simulation being worked out (#240).
    bool simPartial_ = false;
    /// sim_ was forgotten (forgetSimulations): it replayed toolpaths generated again since, and
    /// the preview no longer takes stock from it.
    bool simForgotten_ = false;
    /// Recent simulations, latest first: going back to a setup (or an operation it reaches)
    /// shows its simulation at once while nothing it depends on changed.
    struct Recent {
        Uuid setupId;
        std::optional<Uuid> lastOperation; ///< As simulated (nullopt: the whole setup).
        std::string key;                   ///< simulationInputKey when simulated.
        std::shared_ptr<const document::SetupSimulation> sim;
    };
    std::deque<Recent> recent_;
    /// Per setup, the epoch its simulations were last forgotten at (forgetSimulations).
    std::map<Uuid, std::uint64_t> forgottenAt_;
    /// Whether the setup's simulations were forgotten after `epoch` (a result begun then is of
    /// the old toolpaths).
    bool forgottenSince(const Uuid& setupId, std::uint64_t epoch) const;
    /// Whole-setup simulations being worked out (the user's, preparations, and the setups a
    /// stock comes from), so each is worked out once.
    std::shared_ptr<InFlightSimulations> inFlight_;
    /// Options of a simulation of the setup on the GUI's toolpaths, with the setups its stock
    /// comes from taken from recent_, the cache or the simulations in flight. `context` collects
    /// the ones worked out on the way (rememberSources when done).
    document::SimulationOptions
    simulationOptions(const std::shared_ptr<const document::Document>& doc,
                      const document::Setup& setup, std::optional<Uuid> lastOperation,
                      std::shared_ptr<StockSourceContext>& context) const;
    void rememberSources(StockSourceContext& context);
    static constexpr std::size_t kRecent = 6;
    // Background in-process stock (computeInBackground): the setups still to do, the one running
    // and its cancel token and progress. When the user asks for the setup being worked out, the
    // panel takes it over (adopted) and shows it when it is done.
    std::deque<Uuid> prepareQueue_;
    /// Setups whose toolpaths are being generated: they wait (computeInBackground).
    std::set<Uuid> prepareWaiting_;
    /// Per setup, the operations done so far of its latest background computation, until it is
    /// whole (#240): shown as each is done, and what a computation stopped goes on from.
    std::map<Uuid, std::shared_ptr<const document::SetupSimulation>> partials_;
    /// Per setup, the key of its last whole simulation (remember), kept when recent_ lets the
    /// simulation go: it is complete, and read back from the local cache when the preview asks
    /// for it (not worked out again by the background).
    std::map<Uuid, std::string> completed_;
    /// Per setup, the operations whose entry in that whole simulation has an error (not
    /// simulated): stockProgress() never counts their stock as ready (#251).
    std::map<Uuid, std::set<Uuid>> completedFailed_;
    /// Per setup, its stock keys (stockInputKeys) and the whole key they were worked out with
    /// (wholeKey, from the same inputs): stockProgress() asks on every change, and working them
    /// out hashes a longer text for each step (#251).
    mutable std::map<Uuid, std::pair<std::string, std::vector<std::string>>> stockKeys_;
    /// Where the running computation leaves its operations done so far, taken every
    /// prepareTimer_ tick (takePartial).
    std::shared_ptr<PartialSlot> prepareSlot_;
    std::uint64_t prepareEpoch_ = 0; ///< simulationEpoch when the running computation began.
    QTimer* prepareTimer_ = nullptr;
    void takePartial();
    /// Fills the background queue again: every setup of the document in program order that is
    /// not complete and not being worked out, the preview's first when it is to be done.
    void queueSetups();
    /// The current key of a setup's whole simulation (what hasValidWhole compares).
    std::string wholeKey(const document::Document& doc, const document::Setup& setup) const;
    /// Stops the running background computation when the document no longer gives its key.
    void stopInvalidPrepare();
    /// The ray spacing changed (resolutionMm_): every stock is another one, worked out again.
    void resolutionChanged();
    /// A background computation's progress, written on its thread and read on the GUI's: how far
    /// it is, and the stage it is at (the operation it simulates, #281).
    struct RunProgress {
        std::atomic<double> fraction{0.0};
        std::mutex mutex;
        std::string stage;
        std::string currentStage() {
            std::lock_guard lock(mutex);
            return stage;
        }
    };
    bool prepareRunning_ = false;
    Uuid prepareSetup_;
    std::string prepareKey_;
    std::shared_ptr<CancelToken> prepareCancel_;
    std::shared_ptr<RunProgress> prepareProgress_;
    bool prepareAdopted_ = false;
    Transform3 prepareWcs_ = Transform3::Identity();
    void startNextPrepare();
    /// The recent whole simulation of the setup, when still valid.
    bool hasValidWhole(const document::Document& doc, const document::Setup& setup) const;
    void remember(Recent entry);
    /// Makes a recent simulation of `setup` that is still valid the current one: the one
    /// computed up to `lastOperation`. False when there is none.
    bool showRecent(const document::Document& doc, const document::Setup& setup,
                    const std::optional<Uuid>& lastOperation);
    Transform3 wcsToProject_ = Transform3::Identity();
    bool stale_ = false;

    // Background work.
    std::vector<QThread*> threads_;
    bool simRunning_ = false;
    // The setup and input key of the simulation running (or the preparation waited for): asking
    // for the same simulation again waits for it instead of starting over.
    Uuid simRunSetup_;
    std::string simRunKey_;
    std::shared_ptr<CancelToken> simCancel_;
    std::shared_ptr<RunProgress> simProgress_;
    /// What the status says while it runs ("Simulating <setup>…"), above the stage it is at.
    QString simStatus_;
    QString simStage_;
    /// The operations done so far of the user's simulation running (not one adopted from the
    /// background, which publishes to partials_): what stockProgress() counts as computed while
    /// it runs (#251).
    std::shared_ptr<const document::SetupSimulation> simSofar_;
    bool frameRunning_ = false;
    std::optional<Position> pending_;
    int frameCount_ = 0;
    struct Cached {
        Position at;
        std::shared_ptr<const sim::Stock> stock;
        std::shared_ptr<const sim::LatheStock> lathe; ///< Turning: the axisymmetric stock.
    };
    std::optional<Cached> cached_;
    /// The stock mesh, updated incrementally by consecutive frames (one frame at a time).
    std::shared_ptr<sim::StockDisplay> display_;
    sim::Rgb stockColour_ = sim::kStockColour;
    /// A display of the simulated stock with the current options (cut marks start afresh).
    /// What every simulation is asked with: the ray spacing, and what the stock display needs.
    document::SimulationOptions baseOptions() const;
    std::shared_ptr<sim::StockDisplay> makeDisplay() const;
    std::optional<Position> lastFrame_; ///< The frame `display_` shows (or is computing).
    bool lastCompare_ = false;
    /// Per operation index: which earlier operation last cut each Z ray (see
    /// sim::DisplayOptions::cutBy), filled in by frames as they need it.
    std::map<int, std::shared_ptr<const std::vector<std::uint8_t>>> cutBase_;
    void updateLegend();
    /// Per operation: the machine time at the start of each move (moves + 1 entries, the last
    /// is the operation's duration) and the tool tip before each move.
    std::vector<std::vector<double>> startTimes_;
    std::vector<std::vector<Vec3>> startTips_;
    /// Per operation: its tool's number in the project when simulated (-1 without one), for
    /// naming the tool change before it.
    std::vector<int> toolNumbers_;
    double playTime_ = 0.0; ///< Machine time into the current operation [s].
    Position playAt_;
    QElapsedTimer playClock_;

    QPushButton* runButton_ = nullptr;
    QPushButton* cancelButton_ = nullptr;
    QPushButton* closeButton_ = nullptr;
    QProgressBar* progress_ = nullptr;
    QLabel* status_ = nullptr;
    QComboBox* opCombo_ = nullptr;
    QSlider* slider_ = nullptr;
    QLabel* moveLabel_ = nullptr;
    QToolButton* previousOperation_ = nullptr;
    QToolButton* nextOperation_ = nullptr;
    QToolButton* stepBack_ = nullptr;
    QToolButton* stepForward_ = nullptr;
    QPushButton* playButton_ = nullptr;
    QComboBox* speedCombo_ = nullptr;
    QCheckBox* stopOnCollision_ = nullptr;
    /// Playback running into the next operation shows the machine's moves between them: the
    /// retract, the tool change and the index (kept between sessions).
    QCheckBox* showBetween_ = nullptr;
    QLabel* stopLabel_ = nullptr; ///< The collision playback stopped at.
    UnitSpinBox* resolution_ = nullptr;
    double resolutionMm_ = 0.0; ///< Ray spacing for new simulations; 0 = automatic.
    QCheckBox* showTool_ = nullptr;
    QCheckBox* showPart_ = nullptr;
    QCheckBox* showFixtures_ = nullptr;
    /// Which toolpaths show over the simulated stock: none, all of them, or the trail.
    enum class PathsShown { None = 0, All = 1, Trail = 2 };
    QComboBox* pathsCombo_ = nullptr;
    PathsShown pathsShown() const;
    /// Trail: how much of the path behind the tool shows [mm along the path]; 0 = all of the
    /// current operation's path done so far.
    UnitSpinBox* trailLength_ = nullptr;
    double trailLengthMm_ = 50.0;
    /// The path the tool has come along in the current operation up to `at`, the last
    /// trailLengthMm_ of it (nullptr when there is none).
    std::shared_ptr<const toolpath::Toolpath> trailAt(const Position& at) const;
    /// Per operation: the path length at the start of each move (moves + 1 entries) [mm].
    std::vector<std::vector<double>> startLengths_;
    QCheckBox* compare_ = nullptr;
    QCheckBox* showMachine_ = nullptr;
    QCheckBox* machineFixed_ = nullptr;
    QCheckBox* showEnclosure_ = nullptr; ///< Draws the parts marked enclosure.
    QLabel* axes_ = nullptr;
    /// The simulated machine's model and what is drawn of it (its parts and components).
    machine::MachineModel machineModel_;
    std::shared_ptr<const std::vector<machine::ModelPart>> machineParts_;
    /// The machine's parts with a check box each: shown in the view or not.
    QListWidget* partList_ = nullptr;
    /// Shown or hidden for this session, by machine id and part name (else the part's default).
    std::map<std::string, std::map<std::string, bool>> partShown_;
    bool partShown(const machine::ModelPart& part) const;
    void rebuildPartList();
    bool fitMachine_ = false; ///< Fit the view when the machine next shows.
    /// With fitMachine_: a new simulation, seen from the machine's standard view first.
    bool standMachine_ = false;
    QLabel* legend_ = nullptr;
    QLabel* stats_ = nullptr;
    QListWidget* collisions_ = nullptr;
    FoldSection* collisionsSection_ = nullptr;
    FoldSection* machineSection_ = nullptr;
    QTimer* playTimer_ = nullptr;
    QTimer* progressTimer_ = nullptr;
    std::optional<Uuid> lastSetup_;
};

} // namespace ocam::gui
