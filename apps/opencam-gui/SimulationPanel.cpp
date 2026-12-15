// SPDX-FileCopyrightText: OxCAM contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#include "SimulationPanel.hpp"

#include "AppStyle.hpp"
#include "Appearance.hpp"
#include "FoldSection.hpp"
#include "OcctView.hpp"
#include "Units.hpp"

#include <ocam/document/LatheMachine.hpp>
#include <ocam/document/Patterns.hpp>
#include <ocam/document/SimulationCache.hpp>
#include <ocam/foundation/Error.hpp>
#include <ocam/foundation/Json.hpp>
#include <ocam/machine/Turret.hpp>
#include <ocam/sim/LatheMachine.hpp>
#include <ocam/sim/MachineCheck.hpp>
#include <ocam/toolpath/Toolpath.hpp>
#include <ocam/view/SimulationFrame.hpp>

// Qt's `emit` macro clashes with a TBB function of that name.
#pragma push_macro("emit")
#undef emit
#include <tbb/task_arena.h>
#pragma pop_macro("emit")

#include <QAbstractItemView>
#include <QAbstractSlider>
#include <QAbstractSpinBox>
#include <QApplication>
#include <QCheckBox>
#include <QColor>
#include <QComboBox>
#include <QDoubleSpinBox>
#include <QGridLayout>
#include <QHBoxLayout>
#include <QIcon>
#include <QItemSelectionModel>
#include <QKeyEvent>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QMenu>
#include <QPainter>
#include <QPainterPath>
#include <QPixmap>
#include <QPlainTextEdit>
#include <QProgressBar>
#include <QPushButton>
#include <QScopeGuard>
#include <QScrollArea>
#include <QSettings>
#include <QSlider>
#include <QStandardPaths>
#include <QTextEdit>
#include <QThread>
#include <QTimer>
#include <QToolButton>
#include <QVBoxLayout>
#include <algorithm>
#include <chrono>
#include <cmath>
#include <condition_variable>
#include <cstdlib>
#include <filesystem>
#include <mutex>
#include <numbers>
#include <set>
#include <tuple>

namespace ocam::gui {
namespace {

/// The local simulation cache (ADR-0003): whole-setup simulations by input key, on this machine
/// only (never in a project). OXCAM_SIMULATION_CACHE sets another folder; "none" turns the
/// cache off (the GUI tests).
std::filesystem::path simulationCacheDir() {
    if (const char* dir = std::getenv("OXCAM_SIMULATION_CACHE"); dir && *dir) {
        return std::string_view(dir) == "none" ? std::filesystem::path()
                                               : std::filesystem::path(dir);
    }
    const QString base = QStandardPaths::writableLocation(QStandardPaths::CacheLocation);
    if (base.isEmpty()) {
        return {};
    }
    return std::filesystem::path(base.toStdU16String()) / "simulations";
}

/// Raised when toolpaths are generated again (forgetSimulations): simulations begun before are
/// of the old toolpaths, and are neither kept nor written to the cache.
std::atomic<std::uint64_t> simulationEpoch{0};
/// Held while a simulation is written to the cache and while the cache is emptied, so a write
/// checked against the epoch cannot land after the cache was emptied.
std::mutex simulationCacheMutex;

/// The cache's size limit: the least recently used simulations go beyond it.
constexpr std::uintmax_t kSimulationCacheBytes = 4ULL * 1024 * 1024 * 1024;

std::filesystem::path simulationCacheFile(const std::string& key) {
    const std::filesystem::path dir = simulationCacheDir();
    return dir.empty() ? dir : dir / (key + ".oxsim");
}

/// A whole setup's simulation: read from the cache file when it holds this key, else simulated
/// and written there (`file` empty: no cache) unless the toolpaths were generated again since
/// `epoch`. Runs on a worker thread.
std::shared_ptr<const document::SetupSimulation>
simulateOrRead(const document::Document& doc, const Uuid& setupId,
               const document::SimulationOptions& options, const std::string& key,
               const std::filesystem::path& file, std::uint64_t epoch, CancelToken& cancel,
               ProgressSink& progress) {
    namespace fs = std::filesystem;
    const document::Setup* setup = doc.project().findSetup(setupId);
    std::error_code ec;
    if (!file.empty() && setup && fs::exists(file, ec)) {
        try {
            if (auto read = document::decodeSimulation(readFileBytes(file), key, doc, *setup)) {
                fs::last_write_time(file, fs::file_time_type::clock::now(), ec); // recently used
                progress.report(1.0, "Read");
                return std::make_shared<const document::SetupSimulation>(std::move(*read));
            }
        } catch (const std::exception&) {
            // unreadable: simulated again and written over
        }
    }
    auto sim = std::make_shared<const document::SetupSimulation>(
        document::simulateSetup(doc, setupId, options, cancel, progress));
    if (!file.empty()) {
        const std::scoped_lock lock(simulationCacheMutex);
        if (simulationEpoch.load() == epoch) {
            try {
                fs::create_directories(file.parent_path(), ec);
                writeFileAtomic(file, document::encodeSimulation(*sim, key));
            } catch (const std::exception&) {
                // a full disk or a read-only folder: just not cached
            }
        }
    }
    return sim;
}

} // namespace

/// Whole-setup simulations being worked out, by input key: a second request for one waits for
/// it (showing its progress) instead of working it out again. When the one working it out stops
/// (cancelled or failed), a request waiting works it out itself. Thread-safe.
class InFlightSimulations {
public:
    using Result = std::shared_ptr<const document::SetupSimulation>;
    using Compute = std::function<Result(CancelToken&, ProgressSink&)>;

    /// The runs in flight are no longer joined: a run asked for from now on starts afresh
    /// (those running finish for whoever already waits on them).
    void forgetAll() {
        std::lock_guard lock(mutex_);
        entries_.clear();
    }

    /// Runs `compute` for `key`, or waits for the run of it begun in the same epoch
    /// (simulationEpoch at the caller's start): a run begun before the toolpaths were
    /// generated again is never joined, even when it registers after forgetAll().
    Result run(const std::string& inputKey, std::uint64_t epoch, const Compute& compute,
               CancelToken& cancel, ProgressSink& progress) {
        const std::string key = inputKey + '#' + std::to_string(epoch);
        for (;;) {
            std::shared_ptr<Entry> entry;
            bool mine = false;
            {
                std::lock_guard lock(mutex_);
                auto& slot = entries_[key];
                if (!slot) {
                    slot = std::make_shared<Entry>();
                    mine = true;
                }
                entry = slot;
            }
            if (mine) {
                Forward forward(progress, entry->progress);
                Result result;
                try {
                    result = compute(cancel, forward);
                } catch (...) {
                    finish(key, entry, nullptr);
                    throw;
                }
                finish(key, entry, result);
                return result;
            }
            std::unique_lock lock(entry->mutex);
            while (!entry->done) {
                entry->changed.wait_for(lock, std::chrono::milliseconds(50));
                progress.report(entry->progress.load(), "Simulating");
                cancel.throwIfCancelled();
            }
            if (entry->result) {
                return entry->result;
            }
        }
    }

private:
    struct Entry {
        std::mutex mutex;
        std::condition_variable changed;
        bool done = false;
        Result result;
        std::atomic<double> progress{0.0};
    };
    /// Reports to the caller's progress and to the entry's, for those waiting.
    class Forward final : public ProgressSink {
    public:
        Forward(ProgressSink& parent, std::atomic<double>& value)
            : parent_(parent), value_(value) {}
        void report(double fraction, std::string_view stage) override {
            value_.store(fraction);
            parent_.report(fraction, stage);
        }

    private:
        ProgressSink& parent_;
        std::atomic<double>& value_;
    };
    void finish(const std::string& key, const std::shared_ptr<Entry>& entry, Result result) {
        {
            std::lock_guard lock(mutex_);
            if (auto it = entries_.find(key); it != entries_.end() && it->second == entry) {
                entries_.erase(it);
            }
        }
        std::lock_guard lock(entry->mutex);
        entry->done = true;
        entry->result = std::move(result);
        entry->changed.notify_all();
    }

    std::mutex mutex_;
    std::map<std::string, std::shared_ptr<Entry>> entries_;
};

/// Where a background computation leaves its operations done so far (#240), for the GUI thread
/// to take (SimulationPanel::takePartial). Thread-safe.
struct PartialSlot {
    std::mutex mutex;
    std::shared_ptr<const document::SetupSimulation> latest;
};

namespace {

using ToolpathMap = std::map<Uuid, std::shared_ptr<const toolpath::Toolpath>>;

std::function<std::optional<toolpath::Toolpath>(const document::Operation&)>
toolpathsFrom(ToolpathMap paths) {
    return [paths = std::move(paths)](
               const document::Operation& op) -> std::optional<toolpath::Toolpath> {
        const auto it = paths.find(op.id);
        if (it == paths.end() || !it->second) {
            return std::nullopt;
        }
        return *it->second;
    };
}

} // namespace

/// What a simulation needs of the setups its stock comes from, gathered on the GUI thread:
/// their recent whole simulations and the GUI's toolpaths. `simulated` collects the ones worked
/// out on the way.
struct StockSourceContext {
    std::uint64_t epoch = 0; ///< simulationEpoch when the simulation began
    std::shared_ptr<const document::Document> doc;
    std::shared_ptr<InFlightSimulations> inFlight;
    std::vector<std::pair<std::string, std::shared_ptr<const document::SetupSimulation>>> recent;
    std::map<Uuid, ToolpathMap> toolpaths;
    std::mutex mutex;
    std::vector<std::tuple<Uuid, std::string, std::shared_ptr<const document::SetupSimulation>>>
        simulated;
};

namespace {

/// A setup whose stock comes from an earlier one gets that setup's whole simulation: a recent
/// one, else from the cache or the simulations in flight, else simulated (and cached).
void useStockSources(document::SimulationOptions& options,
                     const std::shared_ptr<StockSourceContext>& context) {
    document::SimulationOptions base = options;
    base.toolpathFor = nullptr;
    base.sourceSimulation = nullptr;
    options.sourceSimulation = [context, base](const document::Setup& source, CancelToken& cancel,
                                               ProgressSink& progress) {
        document::SimulationOptions o = document::sourceOptions(base);
        if (const auto it = context->toolpaths.find(source.id); it != context->toolpaths.end()) {
            o.toolpathFor = toolpathsFrom(it->second);
        }
        useStockSources(o, context);
        const std::string key = document::simulationInputKey(*context->doc, source, o);
        for (const auto& [k, sim] : context->recent) {
            if (k == key) {
                return sim;
            }
        }
        auto sim = context->inFlight->run(
            key, context->epoch,
            [&](CancelToken& c, ProgressSink& p) {
                return simulateOrRead(*context->doc, source.id, o, key, simulationCacheFile(key),
                                      context->epoch, c, p);
            },
            cancel, progress);
        std::lock_guard lock(context->mutex);
        context->simulated.emplace_back(source.id, key, sim);
        return sim;
    };
}

/// Removes the least recently used cached simulations beyond the size limit.
void trimSimulationCache() {
    namespace fs = std::filesystem;
    const fs::path dir = simulationCacheDir();
    std::error_code ec;
    if (dir.empty() || !fs::is_directory(dir, ec)) {
        return;
    }
    std::vector<std::tuple<fs::file_time_type, std::uintmax_t, fs::path>> files;
    for (const auto& entry : fs::directory_iterator(dir, ec)) {
        if (entry.path().extension() == ".oxsim") {
            files.emplace_back(entry.last_write_time(ec), entry.file_size(ec), entry.path());
        }
    }
    std::sort(files.begin(), files.end(),
              [](const auto& a, const auto& b) { return std::get<0>(a) > std::get<0>(b); });
    std::uintmax_t total = 0;
    for (const auto& [time, size, path] : files) {
        total += size;
        if (total > kSimulationCacheBytes) {
            fs::remove(path, ec);
        }
    }
}

template <typename Run> class AtomicProgress final : public ProgressSink {
public:
    explicit AtomicProgress(std::shared_ptr<Run> value) : value_(std::move(value)) {}
    void report(double fraction, std::string_view stage) override {
        value_->fraction.store(fraction);
        if (!stage.empty()) {
            std::lock_guard lock(value_->mutex);
            value_->stage = stage;
        }
    }

private:
    std::shared_ptr<Run> value_;
};

/// A legend entry: the colour and what it stands for. The colour stays with the first word; a
/// long name breaks at its spaces rather than widen the panel.
QString legendEntry(const sim::Rgb& c, const QString& name) {
    return QStringLiteral(
               "<span style='background-color:rgb(%1,%2,%3)'>&nbsp;&nbsp;&nbsp;</span>&nbsp;%4")
        .arg(c[0])
        .arg(c[1])
        .arg(c[2])
        .arg(name.toHtmlEscaped());
}

/// On an item of the collision list: true when it is an operation that was not simulated (its
/// error), not a collision.
constexpr int kNotSimulatedRole = Qt::UserRole + 2;

/// The colour of a problem (a collision, a gouge) in text, readable on the theme's background.
QColor problemColour() {
    return currentTheme().dark ? QColor(255, 112, 112) : QColor(200, 40, 40);
}

/// The pictures on the playback buttons. They are drawn, not characters: the characters for them
/// come out as coloured emoji on some systems and as empty boxes on others.
enum class Glyph { Play, Pause, Move, Operation };

/// A playback picture in a 16 pixel box, pointing forwards or backwards.
QIcon glyphIcon(Glyph glyph, bool backwards, const QColor& colour, const QColor& disabledColour) {
    QPainterPath path;
    const auto triangle = [&path](double from, double to) {
        path.moveTo(from, 3.5);
        path.lineTo(to, 8.0);
        path.lineTo(from, 12.5);
        path.closeSubpath();
    };
    switch (glyph) {
    case Glyph::Play:
        triangle(4.5, 12.5);
        break;
    case Glyph::Pause:
        path.addRect(4.0, 3.5, 3.0, 9.0);
        path.addRect(9.0, 3.5, 3.0, 9.0);
        break;
    case Glyph::Move: // one move on: an arrow up to a bar
        triangle(3.5, 10.5);
        path.addRect(11.0, 3.5, 1.75, 9.0);
        break;
    case Glyph::Operation: // a whole operation on: two arrows up to a bar
        triangle(1.5, 7.0);
        triangle(7.0, 12.5);
        path.addRect(13.0, 3.5, 1.75, 9.0);
        break;
    }
    QIcon icon;
    const qreal ratio = qApp->devicePixelRatio();
    for (const auto& [mode, fill] :
         {std::pair{QIcon::Normal, colour}, std::pair{QIcon::Disabled, disabledColour}}) {
        QPixmap pixmap(QSize(16, 16) * ratio);
        pixmap.setDevicePixelRatio(ratio);
        pixmap.fill(Qt::transparent);
        QPainter painter(&pixmap);
        painter.setRenderHint(QPainter::Antialiasing);
        if (backwards) {
            painter.translate(16.0, 0.0);
            painter.scale(-1.0, 1.0);
        }
        painter.fillPath(path, fill);
        painter.end();
        icon.addPixmap(pixmap, mode);
    }
    return icon;
}

/// The axis positions as one text that breaks between axes only: an axis stays with its value.
QString axisReadout(QStringList axes) {
    for (QString& axis : axes) {
        // Every space but the one inside a colouring tag.
        axis.replace(QLatin1Char(' '), QStringLiteral("&nbsp;"));
        axis.replace(QStringLiteral("<span&nbsp;"), QStringLiteral("<span "));
    }
    return axes.join(QStringLiteral("&nbsp;&nbsp; "));
}

} // namespace

template <typename Work, typename Done>
void SimulationPanel::runInBackground(Work work, Done done, QThread::Priority priority) {
    QThread* worker = QThread::create(std::move(work));
    threads_.push_back(worker);
    connect(worker, &QThread::finished, this, [this, worker, done = std::move(done)] {
        std::erase(threads_, worker);
        worker->deleteLater();
        done();
    });
    worker->start(priority);
}

SimulationPanel::SimulationPanel(OcctView* view, SnapshotFn snapshot, ToolpathsFn toolpaths,
                                 QWidget* parent)
    : QWidget(parent), view_(view), snapshot_(std::move(snapshot)),
      toolpaths_(std::move(toolpaths)), inFlight_(std::make_shared<InFlightSimulations>()) {
    auto* layout = new QVBoxLayout(this);

    // Simulate turns into Cancel while a simulation runs; the bar under it shows only then.
    auto* runRow = new QHBoxLayout;
    runButton_ = new QPushButton(tr("Simulate"), this);
    runButton_->setToolTip(tr("Simulate the current setup (F5)"));
    cancelButton_ = new QPushButton(tr("Cancel"), this);
    cancelButton_->setToolTip(tr("Stop the simulation that is running"));
    closeButton_ = new QPushButton(tr("Close"), this);
    closeButton_->setToolTip(tr("Remove the simulation from the view"));
    runRow->addWidget(runButton_);
    runRow->addWidget(cancelButton_);
    runRow->addStretch(1);
    runRow->addWidget(closeButton_);
    layout->addLayout(runRow);

    progress_ = new QProgressBar(this);
    progress_->setRange(0, 1000);
    progress_->setTextVisible(false);
    progress_->setMaximumHeight(6);
    layout->addWidget(progress_);
    status_ = new QLabel(this);
    status_->setWordWrap(true);
    layout->addWidget(status_);

    // Playback: the operation between the buttons to the one before and after it, the moves of
    // it on the slider, then stepping and playing.
    auto* operationRow = new QHBoxLayout;
    operationRow->setSpacing(4);
    previousOperation_ = new QToolButton(this);
    previousOperation_->setToolTip(tr("Previous operation (Up: straight to its start)"));
    opCombo_ = new QComboBox(this);
    opCombo_->setToolTip(tr("The operation shown"));
    // A long operation name does not set the panel's width.
    opCombo_->setSizeAdjustPolicy(QComboBox::AdjustToMinimumContentsLengthWithIcon);
    opCombo_->setMinimumContentsLength(12);
    nextOperation_ = new QToolButton(this);
    nextOperation_->setToolTip(tr("Next operation (Down: straight to its start)"));
    operationRow->addWidget(previousOperation_);
    operationRow->addWidget(opCombo_, 1);
    operationRow->addWidget(nextOperation_);
    layout->addLayout(operationRow);

    slider_ = new QSlider(Qt::Horizontal, this);
    slider_->setToolTip(tr("The moves of the operation done"));
    layout->addWidget(slider_);
    moveLabel_ = mutedCaption(QString(), this);
    layout->addWidget(moveLabel_);

    auto* playRow = new QHBoxLayout;
    playRow->setSpacing(4);
    stepBack_ = new QToolButton(this);
    stepBack_->setToolTip(tr("Previous move (Left)"));
    stepBack_->setAutoRepeat(true);
    playButton_ = new QPushButton(this);
    playButton_->setToolTip(tr("Play / pause (Space)"));
    setPrimaryButton(playButton_);
    stepForward_ = new QToolButton(this);
    stepForward_->setToolTip(tr("Next move (Right)"));
    stepForward_->setAutoRepeat(true);
    speedCombo_ = new QComboBox(this);
    for (const double speed : {0.25, 0.5, 1.0, 2.0, 5.0, 10.0, 25.0, 100.0, 500.0}) {
        speedCombo_->addItem(tr("%1×").arg(speed), speed);
    }
    // The last speed chosen stays for the next session.
    const int savedSpeed = speedCombo_->findData(
        QSettings().value(QStringLiteral("simulationSpeed"), 10.0).toDouble());
    speedCombo_->setCurrentIndex(savedSpeed >= 0 ? savedSpeed : speedCombo_->findData(10.0));
    connect(speedCombo_, &QComboBox::currentIndexChanged, this, [this] {
        QSettings().setValue(QStringLiteral("simulationSpeed"), speedCombo_->currentData());
    });
    speedCombo_->setToolTip(tr("Playback speed against machine time (programmed feeds; rapids "
                               "at 10 m/min)"));
    const int rowHeight = opCombo_->sizeHint().height();
    for (QToolButton* button : {previousOperation_, nextOperation_, stepBack_, stepForward_}) {
        button->setIconSize(QSize(16, 16));
        button->setFixedSize(rowHeight + 4, rowHeight);
    }
    playButton_->setIconSize(QSize(16, 16));
    playButton_->setFixedSize(2 * rowHeight + 8, rowHeight);
    connect(stepBack_, &QToolButton::clicked, this, [this] { stepMove(-1); });
    connect(stepForward_, &QToolButton::clicked, this, [this] { stepMove(1); });
    playRow->addWidget(stepBack_);
    playRow->addWidget(playButton_);
    playRow->addWidget(stepForward_);
    playRow->addStretch(1);
    playRow->addWidget(mutedCaption(tr("Speed"), this));
    playRow->addWidget(speedCombo_);
    layout->addLayout(playRow);
    // Pausing at each collision, so finding one needs no scrubbing (kept between sessions).
    stopOnCollision_ = new QCheckBox(tr("Stop on collision"), this);
    stopOnCollision_->setObjectName(QStringLiteral("simulationStopOnCollision"));
    stopOnCollision_->setToolTip(tr("Pause playback at each move where the simulation found a "
                                    "collision, with the collision named; play goes on to the "
                                    "next one"));
    stopOnCollision_->setChecked(
        QSettings().value(QStringLiteral("simulationStopOnCollision"), false).toBool());
    connect(stopOnCollision_, &QCheckBox::toggled, this,
            [](bool on) { QSettings().setValue(QStringLiteral("simulationStopOnCollision"), on); });
    layout->addWidget(stopOnCollision_);
    showBetween_ = new QCheckBox(tr("Show tool changes and indexing between operations"), this);
    showBetween_->setObjectName(QStringLiteral("simulationShowBetween"));
    showBetween_->setToolTip(tr("Playback running from one operation into the next shows the "
                                "retract, the tool change and the index between them. Play from "
                                "an operation's start begins at its first move"));
    showBetween_->setChecked(
        QSettings().value(QStringLiteral("simulationShowBetween"), true).toBool());
    connect(showBetween_, &QCheckBox::toggled, this,
            [](bool on) { QSettings().setValue(QStringLiteral("simulationShowBetween"), on); });
    layout->addWidget(showBetween_);
    stopLabel_ = new QLabel(this);
    stopLabel_->setWordWrap(true);
    stopLabel_->hide();
    layout->addWidget(stopLabel_);

    // Below the playback controls: sections that fold away, scrolling when the panel is short.
    auto* scroll = new QScrollArea(this);
    scroll->setFrameShape(QFrame::NoFrame);
    scroll->setWidgetResizable(true);
    scroll->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    auto* content = new QWidget(scroll);
    auto* sections = new QVBoxLayout(content);
    sections->setContentsMargins(0, 0, 0, 0);
    scroll->setWidget(content);
    layout->addWidget(scroll, 1);

    // The collisions found, first: there only when there are some.
    collisionsSection_ =
        new FoldSection(QStringLiteral("simulationSection/collisions"), tr("Collisions"), this);
    collisions_ = new QListWidget(this);
    collisions_->setToolTip(tr("Double-click a collision to show the simulation there"));
    collisions_->setWordWrap(true);
    collisions_->setResizeMode(QListView::Adjust);
    collisions_->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    collisions_->setSizeAdjustPolicy(QAbstractScrollArea::AdjustToContents);
    collisions_->setMaximumHeight(170);
    collisionsSection_->body()->addWidget(collisions_);
    sections->addWidget(collisionsSection_);

    // What shows in the view with the stock.
    auto* showSection = new FoldSection(QStringLiteral("simulationSection/show"), tr("Show"), this);
    showTool_ = new QCheckBox(tr("Tool"), this);
    showTool_->setChecked(true);
    showPart_ = new QCheckBox(tr("Part"), this);
    showPart_->setChecked(false);
    showFixtures_ = new QCheckBox(tr("Workholding"), this);
    showFixtures_->setToolTip(tr("Show the setup's fixtures and vise"));
    showFixtures_->setChecked(true);
    showPart_->setToolTip(tr("Show the part: see-through over the stock (inside a transparent "
                             "stock as it is)"));
    compare_ = new QCheckBox(tr("Compare"), this);
    compare_->setToolTip(tr("Colour the stock by its deviation from the part"));
    compare_->setChecked(true);
    auto* showGrid = new QGridLayout;
    showGrid->addWidget(showTool_, 0, 0);
    showGrid->addWidget(showPart_, 0, 1);
    showGrid->addWidget(showFixtures_, 1, 0);
    showGrid->addWidget(compare_, 1, 1);
    showSection->body()->addLayout(showGrid);

    // The toolpaths over the stock: none, all, or only the trail behind the tool (then with the
    // trail's length beside it).
    auto* pathsRow = new QHBoxLayout;
    pathsRow->addWidget(mutedCaption(tr("Paths"), this));
    pathsCombo_ = new QComboBox(this);
    pathsCombo_->setObjectName(QStringLiteral("simulationPaths"));
    pathsCombo_->addItem(tr("None"), static_cast<int>(PathsShown::None));
    pathsCombo_->addItem(tr("All"), static_cast<int>(PathsShown::All));
    pathsCombo_->addItem(tr("Trail"), static_cast<int>(PathsShown::Trail));
    pathsCombo_->setToolTip(tr("Toolpaths shown over the simulated stock: none, all of them, or "
                               "only the trail: the path the tool has just come along"));
    const int savedPaths =
        pathsCombo_->findData(QSettings().value(QStringLiteral("simulationPaths"), 0).toInt());
    pathsCombo_->setCurrentIndex(std::max(0, savedPaths));
    trailLength_ = new UnitSpinBox(Quantity::Length, lengthUnitText(LengthUnit::Millimeter), this);
    trailLength_->setObjectName(QStringLiteral("simulationTrailLength"));
    trailLength_->setSpecialValueText(tr("All of the operation"));
    trailLength_->setKeyboardTracking(false);
    trailLength_->setToolTip(tr("How much of the path behind the tool the trail shows, measured "
                                "along the path (rapids included). At 0 it shows all of the "
                                "operation's path cut so far."));
    trailLengthMm_ =
        std::max(0.0, QSettings().value(QStringLiteral("simulationTrailLength"), 50.0).toDouble());
    pathsRow->addWidget(pathsCombo_);
    pathsRow->addWidget(trailLength_, 1);
    showSection->body()->addLayout(pathsRow);
    sections->addWidget(showSection);
    connect(pathsCombo_, &QComboBox::currentIndexChanged, this, [this] {
        QSettings().setValue(QStringLiteral("simulationPaths"), pathsCombo_->currentData());
        trailLength_->setEnabled(sim_ && !simRunning_ && pathsShown() == PathsShown::Trail);
        trailLength_->setVisible(pathsShown() == PathsShown::Trail);
        requestFrame(lastFrame_);
    });
    connect(trailLength_, &QDoubleSpinBox::valueChanged, this, [this](double v) {
        trailLengthMm_ = v * (unit_ == LengthUnit::Inch ? 25.4 : 1.0);
        QSettings().setValue(QStringLiteral("simulationTrailLength"), trailLengthMm_);
        requestFrame(lastFrame_);
    });

    // The machine moving with its axes: there when the setup has a machine with a model.
    machineSection_ =
        new FoldSection(QStringLiteral("simulationSection/machine"), tr("Machine"), this);
    showMachine_ = new QCheckBox(tr("Machine"), this);
    showMachine_->setToolTip(tr("Show the machine moving with its axes"));
    showMachine_->setChecked(QSettings().value(QStringLiteral("simulationMachine"), true).toBool());
    machineFixed_ = new QCheckBox(tr("Machine fixed"), this);
    machineFixed_->setToolTip(tr("Keep the machine still and move the part with the table, as on "
                                 "the machine (off: the part stays still and the machine moves "
                                 "around it)"));
    machineFixed_->setChecked(
        QSettings().value(QStringLiteral("simulationMachineFixed"), true).toBool());
    showEnclosure_ = new QCheckBox(tr("Enclosure"), this);
    showEnclosure_->setObjectName(QStringLiteral("simulationEnclosure"));
    showEnclosure_->setToolTip(tr("Show the machine's enclosure (its walls, sheet metal and way "
                                  "covers, as the machine library marks them); off: the rest of "
                                  "the machine without it. It is still checked for collisions."));
    showEnclosure_->setChecked(
        QSettings().value(QStringLiteral("simulationEnclosure"), true).toBool());
    auto* machineGrid = new QGridLayout;
    machineGrid->addWidget(showMachine_, 0, 0);
    machineGrid->addWidget(showEnclosure_, 0, 1);
    machineGrid->addWidget(machineFixed_, 1, 0, 1, 2);
    machineSection_->body()->addLayout(machineGrid);
    axes_ = new QLabel(this);
    axes_->setTextFormat(Qt::RichText);
    axes_->setToolTip(tr("Machine axis positions (from the machine model), red beyond their "
                         "travel"));
    axes_->setWordWrap(true);
    machineSection_->body()->addWidget(axes_);
    partList_ = new QListWidget(this);
    partList_->setToolTip(tr("Machine parts shown in the view (for this session; the machine "
                             "library sets the defaults). Hidden parts are still checked for "
                             "collisions."));
    partList_->setMaximumHeight(130);
    partList_->hide();
    machineSection_->body()->addWidget(partList_);
    sections->addWidget(machineSection_);
    connect(partList_, &QListWidget::itemChanged, this, [this](QListWidgetItem* item) {
        if (!sim_ || !sim_->machine) {
            return;
        }
        partShown_[sim_->machine->id][item->data(Qt::UserRole).toString().toStdString()] =
            item->checkState() == Qt::Checked;
        requestFrame();
    });

    // The stock: its colours, its figures at the position shown, and its ray spacing (kept
    // between sessions).
    auto* stockSection =
        new FoldSection(QStringLiteral("simulationSection/stock"), tr("Stock"), this);
    legend_ = new QLabel(this);
    legend_->setTextFormat(Qt::RichText);
    legend_->setWordWrap(true);
    stockSection->body()->addWidget(legend_);
    stats_ = new QLabel(this);
    stats_->setWordWrap(true);
    stats_->setTextInteractionFlags(Qt::TextSelectableByMouse);
    stockSection->body()->addWidget(stats_);
    auto* resolutionRow = new QHBoxLayout;
    resolutionRow->addWidget(mutedCaption(tr("Resolution"), this));
    resolution_ = new UnitSpinBox(Quantity::Length, lengthUnitText(LengthUnit::Millimeter), this);
    resolution_->setObjectName(QStringLiteral("simResolution"));
    resolution_->setSpecialValueText(tr("Auto"));
    resolution_->setKeyboardTracking(false);
    resolution_->setToolTip(tr("Ray spacing of the simulated stock. Auto is about 1/800 of the "
                               "stock's size; finer shows walls more smoothly and takes longer. "
                               "Simulate again to apply."));
    resolutionMm_ =
        std::max(0.0, QSettings().value(QStringLiteral("simResolution"), 0.0).toDouble());
    resolutionRow->addWidget(resolution_, 1);
    stockSection->body()->addLayout(resolutionRow);
    sections->addWidget(stockSection);
    sections->addStretch(1);
    setDisplayUnit(unit_);
    connect(resolution_, &QDoubleSpinBox::valueChanged, this, [this](double v) {
        resolutionMm_ = v * (unit_ == LengthUnit::Inch ? 25.4 : 1.0);
        QSettings().setValue(QStringLiteral("simResolution"), resolutionMm_);
        resolutionChanged();
    });

    playTimer_ = new QTimer(this);
    playTimer_->setInterval(16); // the tool moves every display frame
    progressTimer_ = new QTimer(this);
    progressTimer_->setInterval(100);

    connect(runButton_, &QPushButton::clicked, this, [this] {
        if (lastSetup_) {
            simulate(*lastSetup_);
        }
    });
    connect(cancelButton_, &QPushButton::clicked, this, &SimulationPanel::cancelSimulation);
    connect(closeButton_, &QPushButton::clicked, this, [this] {
        closeSimulation();
        emit closed();
    });
    connect(opCombo_, &QComboBox::currentIndexChanged, this, &SimulationPanel::operationChanged);
    connect(slider_, &QSlider::valueChanged, this, &SimulationPanel::sliderChanged);
    connect(playButton_, &QPushButton::clicked, this, &SimulationPanel::togglePlay);
    connect(previousOperation_, &QToolButton::clicked, this, [this] { step(-1); });
    connect(nextOperation_, &QToolButton::clicked, this, [this] { step(1); });
    connect(showTool_, &QCheckBox::toggled, this, [this] { requestFrame(); });
    connect(showPart_, &QCheckBox::toggled, this, [this] { requestFrame(); });
    connect(showFixtures_, &QCheckBox::toggled, this, [this] { requestFrame(); });
    connect(showMachine_, &QCheckBox::toggled, this, [this](bool on) {
        QSettings().setValue(QStringLiteral("simulationMachine"), on);
        fitMachine_ = on;
        rebuildControls();
        requestFrame();
    });
    connect(showEnclosure_, &QCheckBox::toggled, this, [this](bool on) {
        QSettings().setValue(QStringLiteral("simulationEnclosure"), on);
        requestFrame();
    });
    connect(machineFixed_, &QCheckBox::toggled, this, [this](bool on) {
        QSettings().setValue(QStringLiteral("simulationMachineFixed"), on);
        requestFrame();
    });
    connect(compare_, &QCheckBox::toggled, this, [this] {
        cached_.reset(); // cached frames carry no comparison
        requestFrame();
    });
    connect(collisions_, &QListWidget::itemActivated, this, [this](QListWidgetItem* item) {
        const int op = item->data(Qt::UserRole).toInt();
        const auto move = item->data(Qt::UserRole + 1).toULongLong();
        playTimer_->stop();
        setPlaying(false);
        opCombo_->setCurrentIndex(op);
        slider_->setValue(static_cast<int>(std::min<std::size_t>(move + 1, movesOf(op))));
    });
    connect(playTimer_, &QTimer::timeout, this, &SimulationPanel::playTick);
    connect(progressTimer_, &QTimer::timeout, this, [this] {
        if (simProgress_) {
            progress_->setValue(static_cast<int>(simProgress_->fraction.load() * 1000.0));
            // What it is at, under what it is simulating: it moves on while an operation is
            // simulated (#281).
            const QString stage = QString::fromStdString(simProgress_->currentStage());
            if (simRunning_ && !stage.isEmpty() && stage != simStage_) {
                simStage_ = stage;
                setStatus(simStatus_ + QLatin1Char('\n') + stage);
            }
        }
        updatePreviewBusy();
    });
    // The background computation's operations done so far, and its progress for the preview.
    prepareTimer_ = new QTimer(this);
    prepareTimer_->setInterval(100);
    connect(prepareTimer_, &QTimer::timeout, this, [this] {
        takePartial();
        updatePreviewBusy();
    });
    applyTheme();
    updateCollisionsSection();
    updateStatus();
    rebuildControls();
    // The sections keep the width their widgets need: the panel does not get narrower than that.
    scroll->setMinimumWidth(content->minimumSizeHint().width() +
                            style()->pixelMetric(QStyle::PM_ScrollBarExtent));
    // The playback keys work wherever the focus is in the window (the 3D view, the panel).
    qApp->installEventFilter(this);
}

bool SimulationPanel::eventFilter(QObject* watched, QEvent* event) {
    if (event->type() != QEvent::KeyPress || !sim_ || !dockShown_ || suppressed_ || simRunning_ ||
        !isVisible()) {
        return QWidget::eventFilter(watched, event);
    }
    auto* key = static_cast<QKeyEvent*>(event);
    if (key->modifiers() & ~Qt::KeypadModifier) {
        return QWidget::eventFilter(watched, event);
    }
    // Only in the main window and this panel (its dock may float), and not where the keys
    // already mean something: text, lists and menus anywhere, and outside this panel also combo
    // boxes and sliders (the panel's own operation, speed and move controls take the keys).
    auto* target = qobject_cast<QWidget*>(watched);
    if (!target || (target->window() != window() && target->window() != view_->window())) {
        return QWidget::eventFilter(watched, event);
    }
    const bool inPanel = isAncestorOf(target) || target == this;
    if (inPanel && dynamic_cast<FoldSection*>(target->parentWidget()) &&
        qobject_cast<QToolButton*>(target)) {
        return QWidget::eventFilter(watched, event); // a section's title: Space folds it
    }
    for (QWidget* w = target; w; w = w->parentWidget()) {
        if (qobject_cast<QLineEdit*>(w) || qobject_cast<QAbstractSpinBox*>(w) ||
            qobject_cast<QTextEdit*>(w) || qobject_cast<QPlainTextEdit*>(w) ||
            qobject_cast<QAbstractItemView*>(w) || qobject_cast<QMenu*>(w) ||
            (!inPanel && (qobject_cast<QComboBox*>(w) || qobject_cast<QAbstractSlider*>(w)))) {
            return QWidget::eventFilter(watched, event);
        }
    }
    switch (key->key()) {
    case Qt::Key_Space:
        if (!key->isAutoRepeat()) {
            togglePlay();
        }
        return true;
    case Qt::Key_Left:
        stepMove(-1);
        return true;
    case Qt::Key_Right:
        stepMove(1);
        return true;
    case Qt::Key_Up:
    case Qt::Key_Down:
        // Down the operation list (as the project tree lists them) to the next operation's start
        // (the last one's end), up to the previous one's start (the first one's), playing on if
        // playing.
        if (!key->isAutoRepeat()) {
            const int op = std::max(0, opCombo_->currentIndex());
            const int to = key->key() == Qt::Key_Down ? op + 1 : op - 1;
            if (to >= 0 && to < opCombo_->count()) {
                opCombo_->setCurrentIndex(to);
                slider_->setValue(0);
            } else {
                slider_->setValue(to < 0 ? 0 : static_cast<int>(movesOf(op)));
            }
        }
        return true;
    default:
        return QWidget::eventFilter(watched, event);
    }
}

SimulationPanel::~SimulationPanel() {
    if (simCancel_) {
        simCancel_->requestCancel();
    }
    if (prepareCancel_) {
        prepareCancel_->requestCancel(); // closing does not wait for a background simulation
    }
    for (QThread* t : threads_) {
        disconnect(t, nullptr, this, nullptr);
        t->wait();
        t->deleteLater();
    }
}

void SimulationPanel::simulate(const Uuid& setupId, std::optional<Uuid> lastOperation,
                               std::optional<Uuid> startAt, std::size_t startMove) {
    // A simulation of a setup computes its stock too (stockProgress).
    const auto changed = qScopeGuard([this] { emit stockProgressChanged(); });
    lastSetup_ = setupId;
    startAt_ = startAt;
    startMove_ = startAt ? startMove : 0;
    auto doc = snapshot_();
    if (!doc) {
        return;
    }
    const document::Setup* setup = doc->project().findSetup(setupId);
    if (!setup) {
        return;
    }
    document::SimulationOptions options = baseOptions();
    options.lastOperation = lastOperation;
    const std::string key = document::simulationInputKey(*doc, *setup, options);
    if (simRunning_ && simRunSetup_ == setupId && simRunKey_ == key) {
        // The same simulation is running (another operation of the setup was picked meanwhile):
        // it goes on, and shows the operation picked last when done.
        return;
    }
    if (prepareAdopted_) {
        // Waiting for a preparation: it goes on in the background, no longer shown when done.
        prepareAdopted_ = false;
        simRunning_ = false;
        simCancel_.reset();
        progressTimer_->stop();
    }
    cancelSimulation();
    simSofar_.reset(); // of the run cancelled
    playTimer_->stop();
    setPlaying(false);
    stale_ = false;
    // Nothing that affects the result changed: show the simulation already computed (this
    // setup's, even after looking at another).
    if (showRecent(*doc, *setup, lastOperation)) {
        return;
    }
    if (prepareRunning_ && !lastOperation && prepareSetup_ == setupId && prepareKey_ == key) {
        // Being prepared: wait for it instead of starting it again.
        prepareAdopted_ = true;
        prepareWcs_ = setup->wcs.toParent();
        simRunning_ = true;
        simRunSetup_ = setupId;
        simRunKey_ = key;
        simCancel_ = prepareCancel_;
        simProgress_ = prepareProgress_;
        progressTimer_->start();
        simStatus_ = tr("Simulating %1…").arg(QString::fromStdString(setup->name));
        simStage_.clear();
        setStatus(simStatus_);
        rebuildControls();
        updatePreviewBusy();
        return;
    }
    const std::vector<const document::Setup*> sources =
        document::stockSources(doc->project(), *setup);
    const bool prepareNeeded =
        std::any_of(sources.begin(), sources.end(),
                    [&](const document::Setup* s) { return s->id == prepareSetup_; });
    if (prepareRunning_ && prepareCancel_ && !prepareNeeded) {
        // The user's simulation comes first; the preparation runs again afterwards. One of a
        // setup this stock comes from goes on: the simulation waits for it.
        prepareQueue_.push_front(prepareSetup_);
        prepareCancel_->requestCancel();
    }
    simRunning_ = true;
    simRunSetup_ = setupId;
    simRunKey_ = key;
    simSofar_.reset();
    auto cancel = std::make_shared<CancelToken>();
    simCancel_ = cancel;
    simProgress_ = std::make_shared<RunProgress>();
    progress_->setValue(0);
    progressTimer_->start();
    simStatus_ = tr("Simulating %1…").arg(QString::fromStdString(setup->name));
    simStage_.clear();
    setStatus(simStatus_);
    rebuildControls();
    updatePreviewBusy();

    struct Result {
        std::shared_ptr<const document::SetupSimulation> sim;
        QString error;
    };
    auto result = std::make_shared<Result>();
    auto progressValue = simProgress_;
    const Transform3 wcsToProject = setup->wcs.toParent();
    std::shared_ptr<StockSourceContext> context;
    options = simulationOptions(doc, *setup, lastOperation, context);
    // Each operation as it is done, for the project tree (#251): the GUI takes the latest at once
    // (a queued call, dropped if the panel is gone), while this run is still the one shown.
    auto slot = std::make_shared<PartialSlot>();
    options.operationDone = [this, slot, cancel](const document::SetupSimulation& sofar) {
        auto copy = std::make_shared<const document::SetupSimulation>(sofar);
        {
            const std::scoped_lock lock(slot->mutex);
            slot->latest = std::move(copy);
        }
        QMetaObject::invokeMethod(
            this,
            [this, slot, cancel] {
                if (cancel != simCancel_ || !simRunning_ || cancel->isCancelled()) {
                    return; // superseded, or done
                }
                std::shared_ptr<const document::SetupSimulation> latest;
                {
                    const std::scoped_lock lock(slot->mutex);
                    latest = slot->latest;
                }
                if (latest && latest != simSofar_) {
                    simSofar_ = std::move(latest);
                    emit stockProgressChanged();
                }
            },
            Qt::QueuedConnection);
    };
    // A whole setup's simulation is kept in the local cache for the next time.
    const std::filesystem::path cacheFile =
        lastOperation ? std::filesystem::path() : simulationCacheFile(key);
    runInBackground(
        [doc, setupId, options, cancel, result, progressValue, key, cacheFile, inFlight = inFlight_,
         whole = !lastOperation, epoch = context->epoch] {
            try {
                AtomicProgress progress(progressValue);
                auto compute = [&](CancelToken& c, ProgressSink& p) {
                    return simulateOrRead(*doc, setupId, options, key, cacheFile, epoch, c, p);
                };
                result->sim = whole ? inFlight->run(key, epoch, compute, *cancel, progress)
                                    : compute(*cancel, progress);
            } catch (const OperationCancelled&) {
                // superseded or cancelled
            } catch (const std::exception& e) {
                result->error = QString::fromUtf8(e.what());
            }
        },
        [this, result, cancel, wcsToProject, key, lastOperation, setupId, context] {
            rememberSources(*context);
            if (cancel != simCancel_) {
                return; // superseded by a newer run
            }
            if (forgottenSince(setupId, context->epoch)) {
                result->sim.reset(); // of toolpaths generated again since
            }
            if (result->sim) {
                remember({setupId, lastOperation, key, result->sim});
            }
            simRunning_ = false;
            simSofar_.reset();
            progressTimer_->stop();
            updatePreviewBusy();
            wcsToProject_ = wcsToProject;
            simKey_ = result->sim ? key : std::string();
            simLastOperation_ = lastOperation;
            simulationDone(result->sim, cancel->isCancelled() ? tr("Cancelled.") : result->error);
            // A failed simulation leaves sim_ as it was: its stock is not the operation's.
            if (result->sim) {
                updatePreviewStock(setupId);
            }
            trimSimulationCache();
            startNextPrepare();
        });
}

document::SimulationOptions
SimulationPanel::simulationOptions(const std::shared_ptr<const document::Document>& doc,
                                   const document::Setup& setup, std::optional<Uuid> lastOperation,
                                   std::shared_ptr<StockSourceContext>& context) const {
    document::SimulationOptions options = baseOptions();
    options.lastOperation = lastOperation;
    if (toolpaths_) {
        options.toolpathFor = toolpathsFrom(toolpaths_(*doc, setup.id));
    }
    // The setup's recent simulation that goes furthest with its stock unchanged (a preview up to
    // an earlier operation included): what has not changed since is not simulated again (#198).
    std::vector<std::shared_ptr<const document::SetupSimulation>> earlier;
    for (const Recent& r : recent_) {
        if (r.setupId == setup.id) {
            earlier.push_back(r.sim);
        }
    }
    // And the operations a background computation stopped part way had done (#240).
    if (const auto it = partials_.find(setup.id); it != partials_.end() && it->second) {
        earlier.push_back(it->second);
    }
    options.resumeFrom = document::bestResumeFrom(*doc, setup, options, earlier);
    context = std::make_shared<StockSourceContext>();
    context->epoch = simulationEpoch.load();
    context->doc = doc;
    context->inFlight = inFlight_;
    const std::vector<const document::Setup*> sources =
        document::stockSources(doc->project(), setup);
    if (!sources.empty()) {
        for (const Recent& r : recent_) {
            if (!r.lastOperation) {
                context->recent.emplace_back(r.key, r.sim);
            }
        }
        if (toolpaths_) {
            for (const document::Setup* s : sources) {
                context->toolpaths[s->id] = toolpaths_(*doc, s->id);
            }
        }
        useStockSources(options, context);
    }
    return options;
}

void SimulationPanel::rememberSources(StockSourceContext& context) {
    std::lock_guard lock(context.mutex);
    if (context.epoch != simulationEpoch.load()) {
        context.simulated.clear(); // begun before toolpaths were generated again
        return;
    }
    for (auto& [setupId, key, sim] : context.simulated) {
        if (sim) {
            remember({setupId, std::nullopt, key, sim});
        }
    }
    context.simulated.clear();
}

void SimulationPanel::computeInBackground(const std::set<Uuid>& waiting) {
    prepareWaiting_ = waiting;
    stopInvalidPrepare();
    queueSetups();
    startNextPrepare();
    updatePreviewBusy();
}

std::string SimulationPanel::wholeKey(const document::Document& doc,
                                      const document::Setup& setup) const {
    return document::simulationInputKey(doc, setup, baseOptions());
}

bool SimulationPanel::hasValidWhole(const document::Document& doc,
                                    const document::Setup& setup) const {
    const std::string key = wholeKey(doc, setup);
    return std::any_of(recent_.begin(), recent_.end(), [&](const Recent& r) {
        return r.setupId == setup.id && !r.lastOperation && r.key == key;
    });
}

std::map<Uuid, SimulationPanel::StockProgress> SimulationPanel::stockProgress() const {
    std::map<Uuid, StockProgress> out;
    auto doc = snapshot_ ? snapshot_() : nullptr;
    if (!doc) {
        return out;
    }
    const document::SimulationOptions options = baseOptions();
    for (const document::Setup& setup : doc->project().setups) {
        // The setup's steps as simulated (an operation at each instance of its patterns), and
        // the keys of the stocks after them: a simulation has a step's stock while its entry
        // there has the step's key (the keys cover every step before it too).
        std::vector<document::MachiningStep> steps = document::machiningSteps(*doc, setup);
        std::erase_if(steps, [&](const document::MachiningStep& s) {
            return !setup.operations[s.operation].enabled;
        });
        if (steps.empty()) {
            continue;
        }
        // How many steps (from the first) have their stock computed.
        std::size_t done = 0;
        // Operations not simulated (their entry has an error) among those: never ready.
        std::set<Uuid> failed;
        const auto addFailed = [&](const document::SetupSimulation& s, std::size_t count) {
            for (std::size_t i = 0; i < std::min(count, s.operations.size()); ++i) {
                if (!s.operations[i].error.empty()) {
                    failed.insert(s.operations[i].operationId);
                }
            }
        };
        // Complete: a whole simulation kept here, or in the local cache.
        const std::string whole = wholeKey(*doc, setup);
        const auto completed = completed_.find(setup.id);
        const auto recentWhole = std::find_if(recent_.begin(), recent_.end(), [&](const Recent& r) {
            return r.setupId == setup.id && !r.lastOperation && r.key == whole;
        });
        const bool complete = (completed != completed_.end() && completed->second == whole) ||
                              recentWhole != recent_.end();
        // The stock keys are only compared while the setup is not complete. They come from the
        // same inputs as its whole key: kept while that is unchanged.
        const std::vector<std::string>* keysPtr = nullptr;
        if (!complete) {
            auto& cached = stockKeys_[setup.id];
            if (cached.first != whole || cached.second.empty()) {
                cached = {whole, document::stockInputKeys(*doc, setup, options)};
            }
            keysPtr = &cached.second;
        }
        if (complete) {
            done = steps.size();
            if (recentWhole != recent_.end()) {
                addFailed(*recentWhole->sim, steps.size());
            } else if (const auto f = completedFailed_.find(setup.id);
                       f != completedFailed_.end()) {
                failed = f->second;
            }
        } else if (keysPtr->size() == steps.size() + 1) {
            const std::vector<std::string>& keys = *keysPtr;
            const auto validSteps = [&](const document::SetupSimulation& s) {
                if (s.setupId != setup.id || s.initialKey != keys.front()) {
                    return std::size_t{0};
                }
                for (std::size_t n = std::min(s.operations.size(), steps.size()); n > 0; --n) {
                    if (s.operations[n - 1].inputKey == keys[n]) {
                        return n;
                    }
                }
                return std::size_t{0};
            };
            // The simulation that has the most steps' stock gives which of them failed.
            const document::SetupSimulation* best = nullptr;
            const auto consider = [&](const document::SetupSimulation& s) {
                if (const std::size_t n = validSteps(s); n > done) {
                    done = n;
                    best = &s;
                }
            };
            for (const Recent& r : recent_) {
                if (r.setupId == setup.id) {
                    consider(*r.sim);
                }
            }
            if (sim_ && !simForgotten_) {
                consider(*sim_);
            }
            if (const auto it = partials_.find(setup.id); it != partials_.end() && it->second) {
                consider(*it->second);
            }
            if (simRunning_ && simSofar_ && simSofar_->setupId == setup.id) {
                consider(*simSofar_);
            }
            if (best) {
                addFailed(*best, done);
            }
        }
        // Being worked out now, or to be.
        const bool running = (prepareRunning_ && prepareSetup_ == setup.id) ||
                             (simRunning_ && simRunSetup_ == setup.id);
        bool toDo = running || std::find(prepareQueue_.begin(), prepareQueue_.end(), setup.id) !=
                                   prepareQueue_.end();
        if (!toDo && !prepareWaiting_.empty()) {
            const std::vector<const document::Setup*> sources =
                document::stockSources(doc->project(), setup);
            toDo = prepareWaiting_.contains(setup.id) ||
                   std::any_of(sources.begin(), sources.end(), [&](const document::Setup* s) {
                       return prepareWaiting_.contains(s->id);
                   });
        }
        for (std::size_t k = 0; k < steps.size(); ++k) {
            const Uuid& id = setup.operations[steps[k].operation].id;
            // An operation's last step decides (it comes last in `steps`).
            out[id] = k < done               ? StockProgress::Ready
                      : running && k == done ? StockProgress::Computing
                      : running || toDo      ? StockProgress::Waiting
                                             : StockProgress::NotComputed;
        }
        // An operation is computing while any of its steps is (pattern instances).
        if (running && done < steps.size()) {
            out[setup.operations[steps[done].operation].id] = StockProgress::Computing;
        }
        // Not simulated: its stock is not ready, however far the steps after it have got.
        for (const Uuid& id : failed) {
            if (const auto it = out.find(id); it != out.end()) {
                it->second = StockProgress::Failed;
            }
        }
    }
    // The keys of setups gone.
    std::erase_if(stockKeys_, [&](const auto& k) { return !doc->project().findSetup(k.first); });
    return out;
}

void SimulationPanel::queueSetups() {
    auto doc = snapshot_ ? snapshot_() : nullptr;
    if (!doc) {
        prepareQueue_.clear();
        return;
    }
    // Program order: a later setup's stock may come from an earlier one.
    std::deque<Uuid> queue;
    for (const document::Setup& setup : doc->project().setups) {
        if (setup.operations.empty() || hasValidWhole(*doc, setup)) {
            continue; // nothing to simulate, or complete
        }
        if (const auto it = completed_.find(setup.id);
            it != completed_.end() && it->second == wholeKey(*doc, setup) &&
            !(previewActive_ && !previewAt_ && previewSetup_ == setup.id)) {
            continue; // complete, in the local cache (read back when the preview asks for it)
        }
        if (prepareRunning_ && prepareSetup_ == setup.id && prepareKey_ == wholeKey(*doc, setup) &&
            !prepareCancel_->isCancelled()) {
            continue; // being worked out, and still valid
        }
        queue.push_back(setup.id);
    }
    // The setup of an operation whose stock the preview waits for goes first.
    if (previewActive_ && !previewAt_) {
        if (const auto it = std::find(queue.begin(), queue.end(), previewSetup_);
            it != queue.end()) {
            queue.erase(it);
            queue.push_front(previewSetup_);
        }
    }
    prepareQueue_ = std::move(queue);
}

void SimulationPanel::stopInvalidPrepare() {
    if (!prepareRunning_ || prepareAdopted_ || !prepareCancel_ || prepareCancel_->isCancelled()) {
        return;
    }
    auto doc = snapshot_ ? snapshot_() : nullptr;
    const document::Setup* setup = doc ? doc->project().findSetup(prepareSetup_) : nullptr;
    if (!setup || wholeKey(*doc, *setup) != prepareKey_) {
        // The document changed under it: it stops, and its operations done so far (partials_)
        // are what it goes on from when it starts again.
        prepareCancel_->requestCancel();
    }
}

void SimulationPanel::resolutionChanged() {
    markStale();
    queueSetups();
    startNextPrepare();
    updatePreviewBusy();
}

void SimulationPanel::takePartial() {
    if (!prepareSlot_) {
        return;
    }
    std::shared_ptr<const document::SetupSimulation> latest;
    {
        const std::scoped_lock lock(prepareSlot_->mutex);
        latest = prepareSlot_->latest;
    }
    if (!latest || forgottenSince(prepareSetup_, prepareEpoch_)) {
        return; // none yet, or of toolpaths generated again since
    }
    auto& kept = partials_[prepareSetup_];
    if (kept == latest) {
        return;
    }
    kept = std::move(latest);
    updatePreviewStock(prepareSetup_);
    emit stockProgressChanged();
}

void SimulationPanel::startNextPrepare() {
    // Called after every computation and change of the queue: whatever it starts or not.
    const auto changed = qScopeGuard([this] { emit stockProgressChanged(); });
    if (simRunning_ || prepareRunning_) {
        return;
    }
    auto doc = snapshot_ ? snapshot_() : nullptr;
    if (!doc) {
        prepareQueue_.clear();
        return;
    }
    while (!prepareQueue_.empty()) {
        const Uuid setupId = prepareQueue_.front();
        prepareQueue_.pop_front();
        const document::Setup* setup = doc->project().findSetup(setupId);
        if (!setup || setup->operations.empty() || hasValidWhole(*doc, *setup)) {
            continue; // gone, nothing to simulate, or already worked out
        }
        // Its toolpaths, or those of a setup its stock comes from, are being generated: it is
        // queued again once they are (computeInBackground), so generation comes first.
        const std::vector<const document::Setup*> sources =
            document::stockSources(doc->project(), *setup);
        if (prepareWaiting_.contains(setupId) ||
            std::any_of(sources.begin(), sources.end(), [&](const document::Setup* s) {
                return prepareWaiting_.contains(s->id);
            })) {
            continue;
        }
        std::shared_ptr<StockSourceContext> context;
        document::SimulationOptions options = simulationOptions(doc, *setup, std::nullopt, context);
        // Each operation as it is done (#240): the preview shows it at once.
        auto slot = std::make_shared<PartialSlot>();
        // The GUI takes it at once (a queued call, dropped if the panel is gone), not at the next
        // tick of prepareTimer_.
        options.operationDone = [this, slot](const document::SetupSimulation& sofar) {
            auto copy = std::make_shared<const document::SetupSimulation>(sofar);
            {
                const std::scoped_lock lock(slot->mutex);
                slot->latest = std::move(copy);
            }
            QMetaObject::invokeMethod(this, [this] { takePartial(); }, Qt::QueuedConnection);
        };
        const std::string key = document::simulationInputKey(*doc, *setup, options);
        prepareRunning_ = true;
        prepareSetup_ = setupId;
        prepareKey_ = key;
        prepareAdopted_ = false;
        prepareSlot_ = slot;
        prepareEpoch_ = context->epoch;
        auto cancel = std::make_shared<CancelToken>();
        prepareCancel_ = cancel;
        prepareProgress_ = std::make_shared<RunProgress>();
        auto progressValue = prepareProgress_;
        struct Result {
            std::shared_ptr<const document::SetupSimulation> sim;
        };
        auto result = std::make_shared<Result>();
        const std::filesystem::path cacheFile = simulationCacheFile(key);
        prepareTimer_->start();
        runInBackground(
            [doc, setupId, options, cancel, result, progressValue, key, cacheFile,
             inFlight = inFlight_, epoch = context->epoch] {
                // Below generation (#240): its parallel work runs in an arena of low priority,
                // so a toolpath the user waits for gets the threads first.
                tbb::task_arena arena(tbb::task_arena::automatic, 1,
                                      tbb::task_arena::priority::low);
                arena.execute([&] {
                    try {
                        AtomicProgress progress(progressValue);
                        result->sim = inFlight->run(
                            key, epoch,
                            [&](CancelToken& c, ProgressSink& p) {
                                return simulateOrRead(*doc, setupId, options, key, cacheFile, epoch,
                                                      c, p);
                            },
                            *cancel, progress);
                    } catch (const std::exception&) {
                        // cancelled or failed: shown, if asked for, by its own simulation
                    }
                });
            },
            [this, result, cancel, key, setupId, context] {
                rememberSources(*context);
                if (cancel != prepareCancel_) {
                    return; // the document was closed meanwhile
                }
                takePartial(); // the last operations done
                prepareRunning_ = false;
                prepareTimer_->stop();
                prepareSlot_.reset();
                if (forgottenSince(setupId, context->epoch)) {
                    result->sim.reset(); // of toolpaths generated again since
                }
                if (result->sim) {
                    remember({setupId, std::nullopt, key, result->sim});
                    partials_.erase(setupId);
                }
                if (prepareAdopted_) {
                    // The user asked for this setup meanwhile: show it as their simulation.
                    prepareAdopted_ = false;
                    simRunning_ = false;
                    progressTimer_->stop();
                    wcsToProject_ = prepareWcs_;
                    simKey_ = result->sim ? key : std::string();
                    simLastOperation_.reset();
                    simulationDone(result->sim,
                                   cancel->isCancelled() ? tr("Cancelled.") : QString());
                }
                if (result->sim) {
                    updatePreviewStock(setupId);
                }
                updatePreviewBusy();
                trimSimulationCache();
                startNextPrepare();
            },
            QThread::LowPriority);
        updatePreviewBusy();
        return;
    }
    updatePreviewBusy();
}

void SimulationPanel::setCurrentSetup(const std::optional<Uuid>& setupId) {
    lastSetup_ = setupId;
    runButton_->setEnabled(!simRunning_ && lastSetup_.has_value());
}

void SimulationPanel::cancelSimulation() {
    if (simRunning_ && simCancel_) {
        simCancel_->requestCancel();
    }
}

void SimulationPanel::simulationDone(std::shared_ptr<const document::SetupSimulation> sim,
                                     const QString& error, bool showEnd) {
    if (!sim) {
        setStatus(error.isEmpty() ? tr("Simulation failed.") : error);
        progress_->setValue(0);
        rebuildControls();
        emit simulationFinished(false);
        return;
    }
    // Names are not among a simulation's inputs (#239): one kept from before a rename shows the
    // names the project has now.
    if (auto doc = snapshot_()) {
        sim = document::withCurrentNames(*doc, std::move(sim));
    }
    fitMachine_ = !sim_ || sim_->setupId != sim->setupId;
    standMachine_ = fitMachine_;
    sim_ = std::move(sim);
    simPartial_ = false;
    simForgotten_ = false;
    previewAt_.reset(); // a position in the simulation before (showPreviewStock sets it again)
    machineModel_ = {};
    machineParts_.reset();
    if (sim_->machine) {
        machineModel_ = machine::effectiveModel(*sim_->machine);
        // A lathe's blocks and tools ride on the turret, listed with the machine's parts (as the
        // turret preview has them).
        document::LatheMachineParts all =
            document::latheMachineParts(*sim_->machine, machineModel_, sim_->turretBlocks,
                                        sim_->turretTools, sim_->machineChuck);
        auto parts = std::make_shared<std::vector<machine::ModelPart>>(std::move(all.parts));
        toolPartsFrom_ = all.toolsFrom;
        if (!machineModel_.empty() && !parts->empty()) {
            machineParts_ = std::move(parts);
        }
    }
    rebuildPartList();
    cached_.reset();
    display_ = makeDisplay();
    lastFrame_.reset();
    cutBase_.clear();
    updateLegend();
    startTimes_.clear();
    startTips_.clear();
    startLengths_.clear();
    // The tool numbers, for naming the tool changes between operations.
    toolNumbers_.assign(sim_->operations.size(), -1);
    if (const auto doc = snapshot_ ? snapshot_() : nullptr) {
        if (const document::Setup* setup = doc->project().findSetup(sim_->setupId)) {
            for (std::size_t i = 0; i < sim_->operations.size(); ++i) {
                for (const document::Operation& o : setup->operations) {
                    if (o.id != sim_->operations[i].operationId || !o.toolId) {
                        continue;
                    }
                    if (const tooling::Tool* tool = doc->project().tools.findTool(*o.toolId)) {
                        toolNumbers_[i] = tool->number;
                    }
                }
            }
        }
    }
    for (const auto& op : sim_->operations) {
        // How far along the path each move starts, for the trail.
        std::vector<double> lengths{0.0};
        Vec3 at = op.toolpath.start;
        for (const toolpath::Move& m : op.toolpath.moves) {
            double length = 0.0;
            if (m.isArc()) {
                const std::vector<Vec3> points = toolpath::sampleArc(at, m, 0.01);
                for (std::size_t k = 1; k < points.size(); ++k) {
                    length += (points[k] - points[k - 1]).norm();
                }
            } else if (m.kind != toolpath::MoveKind::Dwell) {
                length = (m.end - at).norm();
            }
            lengths.push_back(lengths.back() + length);
            if (m.kind != toolpath::MoveKind::Dwell) {
                at = m.end;
            }
        }
        startLengths_.push_back(std::move(lengths));
        const std::vector<double> durations = toolpath::moveDurations(op.toolpath);
        // A lathe's machine moves between operations before the first move.
        double first = 0.0;
        if (op.latheMotion) {
            for (const machine::LatheStep& step : op.latheMotion->steps) {
                first += step.duration;
            }
        }
        if (op.millMotion) {
            first += op.millMotion->duration();
        }
        std::vector<double> times{first};
        for (std::size_t k = 0; k < durations.size(); ++k) {
            times.push_back(times.back() + durations[k]);
        }
        startTimes_.push_back(std::move(times));
        startTips_.push_back(view::moveStarts(op.toolpath));
    }
    progress_->setValue(1000);
    collisions_->clear();
    clearStop();
    stops_.clear();
    passedStop_.reset();
    // Where Stop on collision pauses: after the move that collides, or at the operation's first
    // move for a collision in the machine's moves before it. Collisions at one place share a stop.
    const auto addStop = [&](std::size_t op, const auto& c, QListWidgetItem* item) {
        if (op >= startTimes_.size()) {
            return;
        }
        const auto& times = startTimes_[op];
        const std::size_t move = c.during.empty() ? std::min(c.firstMove + 1, times.size() - 1) : 0;
        const int row = collisions_->row(item);
        for (CollisionStop& s : stops_) {
            if (s.op == static_cast<int>(op) && s.move == move) {
                s.names.push_back(item->text());
                s.rows.push_back(row);
                return;
            }
        }
        stops_.push_back({static_cast<int>(op), move, times[move], {item->text()}, {row}});
    };
    for (std::size_t i = 0; i < sim_->operations.size(); ++i) {
        const auto& op = sim_->operations[i];
        for (const auto& c : op.collisions) {
            const QString kind = QString::fromUtf8(
                sim::toString(c.kind).data(), static_cast<qsizetype>(sim::toString(c.kind).size()));
            auto* item = new QListWidgetItem(
                c.during.empty() ? tr("%1: %2 collision, moves %3–%4")
                                       .arg(QString::fromStdString(op.name), kind)
                                       .arg(c.firstMove + 1)
                                       .arg(c.lastMove + 1)
                                 : tr("%1: %2 collision, in %3 before its first move")
                                       .arg(QString::fromStdString(op.name), kind,
                                            QString::fromStdString(c.during)),
                collisions_);
            item->setData(Qt::UserRole, static_cast<int>(i));
            item->setData(Qt::UserRole + 1, static_cast<qulonglong>(c.firstMove));
            item->setForeground(QColor(200, 40, 40));
            addStop(i, c, item);
        }
        for (const auto& c : op.machineCollisions) {
            auto* item = new QListWidgetItem(
                c.during.empty()
                    ? tr("%1: machine %2 / %3, moves %4–%5")
                          .arg(QString::fromStdString(op.name), QString::fromStdString(c.first),
                               QString::fromStdString(c.second))
                          .arg(c.firstMove + 1)
                          .arg(c.lastMove + 1)
                    : tr("%1: machine %2 / %3, in %4 before its first move")
                          .arg(QString::fromStdString(op.name), QString::fromStdString(c.first),
                               QString::fromStdString(c.second), QString::fromStdString(c.during)),
                collisions_);
            item->setData(Qt::UserRole, static_cast<int>(i));
            item->setData(Qt::UserRole + 1, static_cast<qulonglong>(c.firstMove));
            item->setForeground(QColor(200, 110, 0));
            addStop(i, c, item);
        }
        for (const auto& c : op.fixtureCollisions) {
            auto* item = new QListWidgetItem(
                c.during.empty()
                    ? tr("%1: %2 hits %3, moves %4–%5")
                          .arg(QString::fromStdString(op.name), QString::fromStdString(c.toolPart),
                               QString::fromStdString(c.body))
                          .arg(c.firstMove + 1)
                          .arg(c.lastMove + 1)
                    : tr("%1: %2 hits %3, in %4 before its first move")
                          .arg(QString::fromStdString(op.name), QString::fromStdString(c.toolPart),
                               QString::fromStdString(c.body), QString::fromStdString(c.during)),
                collisions_);
            item->setData(Qt::UserRole, static_cast<int>(i));
            item->setData(Qt::UserRole + 1, static_cast<qulonglong>(c.firstMove));
            item->setForeground(QColor(200, 40, 40));
            addStop(i, c, item);
        }
        if (!op.error.empty()) {
            auto* item = new QListWidgetItem(
                tr("%1: not simulated (%2)")
                    .arg(QString::fromStdString(op.name), QString::fromStdString(op.error)),
                collisions_);
            item->setData(Qt::UserRole, static_cast<int>(i));
            item->setData(Qt::UserRole + 1, 0);
            item->setData(kNotSimulatedRole, true);
        }
    }
    std::sort(stops_.begin(), stops_.end(), [](const CollisionStop& a, const CollisionStop& b) {
        return std::tie(a.op, a.time, a.move) < std::tie(b.op, b.time, b.move);
    });
    updateCollisionsSection();
    rebuildControls();
    if (showEnd) {
        showFinal();
    }
    if (startAt_) {
        // F5 with an operation selected: playback starts where its toolpath does; a fixture
        // hit's link: where the hit is (startMove_).
        for (std::size_t i = 0; i < sim_->operations.size(); ++i) {
            if (sim_->operations[i].operationId == *startAt_) {
                showPosition(static_cast<int>(i), startMove_);
                break;
            }
        }
    }
    updateStatus();
    emit simulationFinished(true);
}

void SimulationPanel::rebuildControls() {
    const bool has = static_cast<bool>(sim_);
    runButton_->setEnabled(!simRunning_ && lastSetup_.has_value());
    cancelButton_->setEnabled(simRunning_);
    runButton_->setVisible(!simRunning_);
    cancelButton_->setVisible(simRunning_);
    progress_->setVisible(simRunning_);
    // Close leaves simulation mode even with no simulation shown.
    closeButton_->setEnabled(!simRunning_);
    for (QWidget* w : std::initializer_list<QWidget*>{
             opCombo_, slider_, playButton_, speedCombo_, showTool_, showPart_, showFixtures_,
             pathsCombo_, compare_, previousOperation_, nextOperation_, stepBack_, stepForward_}) {
        w->setEnabled(has && !simRunning_);
    }
    trailLength_->setEnabled(has && !simRunning_ && pathsShown() == PathsShown::Trail);
    trailLength_->setVisible(pathsShown() == PathsShown::Trail);
    // A machine with axes but nothing to draw still has its axis positions to show; the drawing
    // controls below are disabled then.
    machineSection_->setVisible(has && (machineParts_ || !machineModel_.empty()));
    compare_->setEnabled(has && !simRunning_ && !sim_->part.isEmpty());
    showMachine_->setEnabled(has && !simRunning_ && machineParts_);
    partList_->setVisible(has && machineParts_ && showMachine_->isChecked());
    machineFixed_->setEnabled(has && !simRunning_ && machineParts_ && showMachine_->isChecked());
    showEnclosure_->setEnabled(has && machineParts_ && showMachine_->isChecked());
    if (!has) {
        axes_->clear();
    }
    legend_->setVisible(has);
    stats_->setVisible(has);
    const QSignalBlocker block(opCombo_);
    opCombo_->clear();
    if (has) {
        for (std::size_t i = 0; i < sim_->operations.size(); ++i) {
            opCombo_->addItem(QStringLiteral("%1. %2").arg(i + 1).arg(
                QString::fromStdString(sim_->operations[i].name)));
        }
    }
}

std::size_t SimulationPanel::movesOf(int op) const {
    if (!sim_ || op < 0 || op >= static_cast<int>(sim_->operations.size())) {
        return 0;
    }
    return sim_->operations[static_cast<std::size_t>(op)].toolpath.moves.size();
}

void SimulationPanel::showFinal() {
    if (!sim_ || sim_->operations.empty()) {
        if (sim_) {
            startFrame({0, 0});
        }
        return;
    }
    const int last = static_cast<int>(sim_->operations.size()) - 1;
    {
        const QSignalBlocker block(opCombo_);
        opCombo_->setCurrentIndex(last);
    }
    {
        const QSignalBlocker block(slider_);
        slider_->setRange(0, static_cast<int>(movesOf(last)));
        slider_->setValue(static_cast<int>(movesOf(last)));
    }
    syncPlayTime();
    updateMoveLabel();
    requestFrame();
}

void SimulationPanel::showPosition(int op, std::size_t move) {
    if (!sim_ || sim_->operations.empty()) {
        return;
    }
    op = std::clamp(op, 0, static_cast<int>(sim_->operations.size()) - 1);
    {
        const QSignalBlocker block(opCombo_);
        opCombo_->setCurrentIndex(op);
    }
    {
        const QSignalBlocker block(slider_);
        slider_->setRange(0, static_cast<int>(movesOf(op)));
        slider_->setValue(static_cast<int>(std::min(move, movesOf(op))));
    }
    syncPlayTime();
    updateMoveLabel();
    requestFrame();
}

void SimulationPanel::operationChanged(int index) {
    if (!sim_ || index < 0) {
        return;
    }
    clearStop();
    passedStop_.reset();
    const QSignalBlocker block(slider_);
    slider_->setRange(0, static_cast<int>(movesOf(index)));
    slider_->setValue(playTimer_->isActive() ? 0 : static_cast<int>(movesOf(index)));
    syncPlayTime();
    updateMoveLabel();
    requestFrame();
}

void SimulationPanel::sliderChanged(int /*value*/) {
    clearStop();
    passedStop_.reset();
    syncPlayTime();
    updateMoveLabel();
    requestFrame();
}

void SimulationPanel::syncPlayTime() {
    const int op = opCombo_->currentIndex();
    if (!sim_ || op < 0 || op >= static_cast<int>(startTimes_.size())) {
        playTime_ = 0.0;
        return;
    }
    const auto& times = startTimes_[static_cast<std::size_t>(op)];
    // From an operation's start, playing starts at its first move, as the paused frame shows it:
    // the machine's moves before it (the last tool's retract, the tool change, the index) show
    // when playback runs into the operation from the one before.
    const auto move = static_cast<std::size_t>(std::max(0, slider_->value()));
    playTime_ = times[std::min(move, times.size() - 1)];
    playAt_ = {op, move, 0.0};
}

SimulationPanel::Position SimulationPanel::shownPosition() const {
    const int op = std::max(0, opCombo_->currentIndex());
    if (playAt_.between >= 0.0 && playAt_.op == op && slider_->value() <= 0) {
        return playAt_; // paused (or playing) in the machine's moves before the first move
    }
    return Position{op, static_cast<std::size_t>(std::max(0, slider_->value())), 0.0};
}

double SimulationPanel::durationOf(int op) const {
    return op >= 0 && op < static_cast<int>(startTimes_.size())
               ? startTimes_[static_cast<std::size_t>(op)].back()
               : 0.0;
}

SimulationPanel::Position SimulationPanel::positionAt(int op, double t) const {
    Position at{op, 0, 0.0};
    if (op < 0 || op >= static_cast<int>(startTimes_.size())) {
        return at;
    }
    const auto& times = startTimes_[static_cast<std::size_t>(op)];
    if (t < times.front()) {
        at.between = t;
        return at;
    }
    const std::size_t moves = times.size() - 1;
    // The move running at time t: the last start time at or before t.
    const auto it = std::upper_bound(times.begin(), times.end(), t);
    const std::size_t k = std::min(
        static_cast<std::size_t>(std::max<std::ptrdiff_t>(it - times.begin() - 1, 0)), moves);
    at.move = k;
    if (k < moves) {
        const double duration = times[k + 1] - times[k];
        at.fraction = duration > 0.0 ? std::clamp((t - times[k]) / duration, 0.0, 1.0) : 0.0;
        if (at.fraction >= 1.0) {
            at.move = k + 1;
            at.fraction = 0.0;
        }
    }
    return at;
}

double SimulationPanel::betweenDuration(int op) const {
    return op >= 0 && op < static_cast<int>(startTimes_.size())
               ? startTimes_[static_cast<std::size_t>(op)].front()
               : 0.0;
}

std::optional<machine::AxisPosition> SimulationPanel::millBetween(const Position& at,
                                                                  bool* oldTool) const {
    if (!sim_ || at.between < 0.0 || at.op < 0 ||
        at.op >= static_cast<int>(sim_->operations.size()) || machineModel_.empty()) {
        return std::nullopt;
    }
    const auto& op = sim_->operations[static_cast<std::size_t>(at.op)];
    if (!op.millMotion || !op.mount) {
        return std::nullopt;
    }
    std::size_t step = 0;
    const machine::AxisPosition position = op.millMotion->at(at.between, &step);
    if (oldTool) {
        *oldTool = step < op.millMotion->toolFrom;
    }
    return position;
}

std::shared_ptr<const sim::ToolShape> SimulationPanel::toolAt(const Position& at) const {
    const auto& op = sim_->operations[static_cast<std::size_t>(at.op)];
    bool oldTool = false;
    if (millBetween(at, &oldTool) && oldTool) {
        // The operation before it that the machine comes from (as the simulation found it).
        for (int k = at.op - 1; k >= 0; --k) {
            const auto& before = sim_->operations[static_cast<std::size_t>(k)];
            if (before.error.empty() && before.tool && !before.toolpath.moves.empty()) {
                return before.tool;
            }
        }
    }
    return op.tool;
}

std::optional<SimulationPanel::MachineAt> SimulationPanel::latheMachineAt(const Position& at,
                                                                          QString* axes) const {
    const auto& op = sim_->operations[static_cast<std::size_t>(at.op)];
    if (!op.latheMotion || !op.mount) {
        return std::nullopt;
    }
    const machine::LatheMotion& motion = *op.latheMotion;
    machine::AxisPosition position;
    double workZ2 = 0.0;
    bool workHeld = false;
    if (at.between >= 0.0) {
        // Along the moves before the first one.
        double left = at.between;
        position = motion.start;
        for (const machine::LatheStep& step : motion.steps) {
            if (left < step.duration && step.duration > 0.0) {
                if (step.workStays) {
                    workZ2 = step.to.z2;
                    workHeld = true;
                }
                position = machine::lerpAxes(position, step.to, left / step.duration);
                break;
            }
            left -= step.duration;
            position = step.to;
        }
    } else {
        const auto solved =
            machine::latheAxes(machineModel_, motion, *op.mount, op.toolpath, toolPose(at).first);
        if (!solved) {
            return std::nullopt;
        }
        position = *solved;
    }
    const machine::ModelPose pose = machine::poseAt(machineModel_, position);
    if (axes) {
        QStringList parts;
        for (const char* name : {"X", "Y", "Z"}) {
            const machine::Axis* axis = sim_->machine->axis(name);
            if (!axis) {
                continue;
            }
            const double value = position.value(name);
            const bool over = value < axis->min - 1e-6 || value > axis->max + 1e-6;
            const QString text =
                QStringLiteral("%1 %2").arg(QString::fromLatin1(name), formatLength(value, unit_));
            parts << (over ? QStringLiteral("<span style=\"color:#d04040\">%1</span>").arg(text)
                           : text);
        }
        if (std::abs(position.rotary.c) > 1e-9) {
            parts << QStringLiteral("C %1°").arg(position.rotary.c * 180.0 / kPi, 0, 'f', 3);
        }
        parts << tr("Station %1").arg(motion.station);
        if (machineModel_.axis("W")) {
            parts << QStringLiteral("W %1").arg(formatLength(position.w, unit_));
        }
        if (machineModel_.axis("Z2")) {
            parts << QStringLiteral("Z2 %1").arg(formatLength(position.z2, unit_));
        }
        *axes = axisReadout(parts);
    }
    machine::AxisPosition workAt = position;
    if (workHeld) {
        workAt.z2 = workZ2;
    }
    const Transform3 machineFromProject =
        machine::poseAt(machineModel_, workAt).carried(machineModel_, op.mount->carrier) *
        op.mount->wcs * wcsToProject_.inverse();
    const bool shown = machineParts_ && showMachine_->isChecked();
    const bool fixed = shown && machineFixed_->isChecked();
    const Transform3 viewFromMachine =
        fixed ? Transform3::Identity() : Transform3(machineFromProject.inverse());
    MachineAt out;
    out.fixed = fixed;
    out.viewFromProject = fixed ? machineFromProject : Transform3::Identity();
    out.viewFromMachine = viewFromMachine;
    if (!shown) {
        return out; // the machine's frame alone, for the standard views
    }
    out.shown = true;
    out.scene.parts = machineParts_;
    for (std::size_t i = 0; i < machineParts_->size(); ++i) {
        const machine::ModelPart& p = (*machineParts_)[i];
        out.scene.placements.push_back(viewFromMachine * pose.carried(machineModel_, p.carrier) *
                                       p.placement());
        out.scene.hidden.push_back(i < toolPartsFrom_ ? !partShown(p) : !showTool_->isChecked());
    }
    if (std::abs(position.w - motion.held.w) > 1e-9) {
        // The setup's quill is a model of the setup, standing where W has it to cut.
        Transform3 move = Transform3::Identity();
        move.translation() = Vec3(0.0, 0.0, position.w - motion.held.w);
        out.modelMoves[document::tailstockSupportId()] =
            viewFromMachine * move * viewFromMachine.inverse();
        out.modelMoves[document::tailstockCentreSupportId()] =
            viewFromMachine * move * viewFromMachine.inverse();
    }
    return out;
}

std::optional<SimulationPanel::MachineAt> SimulationPanel::machineAt(const Position& at,
                                                                     QString* axes) const {
    if (!sim_ || sim_->operations.empty() || machineModel_.empty() || !sim_->machine) {
        return std::nullopt;
    }
    if (sim_->machine->lathe) {
        return latheMachineAt(at, axes);
    }
    const auto& op = sim_->operations[static_cast<std::size_t>(at.op)];
    const auto& angles = op.rotary.angles;
    if (angles.size() != op.toolpath.moves.size() || !op.mount) {
        return std::nullopt;
    }
    std::optional<machine::AxisPosition> position = millBetween(at, nullptr);
    if (!position) {
        // Rotary positions between the move's ends, the tip where the tool is.
        const machine::IndexAngles before = at.move == 0 || angles.empty()
                                                ? op.rotary.start
                                                : angles[std::min(at.move, angles.size()) - 1];
        const machine::IndexAngles after = at.move < angles.size() ? angles[at.move] : before;
        const double t = at.fraction;
        const machine::IndexAngles q{before.a + (after.a - before.a) * t,
                                     before.b + (after.b - before.b) * t,
                                     before.c + (after.c - before.c) * t};
        const Vec3 tip = toolPose(at).first;
        const double gauge = op.tool ? sim::gaugeLength(*op.tool) : 0.0;
        position =
            machine::positionFor(machineModel_, q, op.mount->carrier, op.mount->wcs * tip, gauge);
    }
    if (!position) {
        return std::nullopt;
    }
    const machine::ModelPose pose = machine::poseAt(machineModel_, *position);
    if (axes && !sim_->machine->model.empty()) {
        QStringList parts;
        std::vector<std::string> names{"X", "Y", "Z"};
        for (const char c : sim_->machine->rotaryAxes()) {
            names.emplace_back(1, c);
        }
        for (const std::string& name : names) {
            const machine::Axis* axis = sim_->machine->axis(name);
            const bool rotary = name == "A" || name == "B" || name == "C";
            const double value = position->value(name) * (rotary ? 180.0 / kPi : 1.0);
            const bool over = axis && (value < axis->min - 1e-6 || value > axis->max + 1e-6);
            const QString text = rotary ? QStringLiteral("%1 %2°")
                                              .arg(QString::fromStdString(name))
                                              .arg(value, 0, 'f', 3)
                                        : QStringLiteral("%1 %2").arg(QString::fromStdString(name),
                                                                      formatLength(value, unit_));
            parts << (over ? QStringLiteral("<span style=\"color:#d04040\">%1</span>").arg(text)
                           : text);
        }
        *axes = axisReadout(parts);
    }
    // The work moves with the axis its placement puts it on (the WCS squared by mountedWcs).
    const Transform3 machineFromProject =
        pose.carried(machineModel_, op.mount->carrier) * op.mount->wcs * wcsToProject_.inverse();
    const bool shown = machineParts_ && showMachine_->isChecked();
    const bool fixed = shown && machineFixed_->isChecked();
    const Transform3 viewFromMachine =
        fixed ? Transform3::Identity() : Transform3(machineFromProject.inverse());
    MachineAt out;
    out.fixed = fixed;
    out.viewFromProject = fixed ? machineFromProject : Transform3::Identity();
    out.viewFromMachine = viewFromMachine;
    if (!shown) {
        return out; // the machine's frame alone, for the standard views
    }
    out.shown = true;
    out.scene.parts = machineParts_;
    for (const machine::ModelPart& p : *machineParts_) {
        out.scene.placements.push_back(viewFromMachine * pose.carried(machineModel_, p.carrier) *
                                       p.placement());
        out.scene.hidden.push_back(!partShown(p));
    }
    return out;
}

bool SimulationPanel::partShown(const machine::ModelPart& part) const {
    if (part.enclosure && !showEnclosure_->isChecked()) {
        return false; // the enclosure hidden as one
    }
    if (sim_ && sim_->machine) {
        if (const auto m = partShown_.find(sim_->machine->id); m != partShown_.end()) {
            if (const auto it = m->second.find(part.name); it != m->second.end()) {
                return it->second;
            }
        }
    }
    return part.shown;
}

void SimulationPanel::rebuildPartList() {
    const QSignalBlocker block(partList_);
    partList_->clear();
    if (!machineParts_) {
        return;
    }
    for (std::size_t i = 0; i < std::min(toolPartsFrom_, machineParts_->size()); ++i) {
        const machine::ModelPart& p = (*machineParts_)[i];
        auto* item = new QListWidgetItem(QString::fromStdString(p.name), partList_);
        item->setData(Qt::UserRole, QString::fromStdString(p.name));
        item->setFlags(Qt::ItemIsEnabled | Qt::ItemIsUserCheckable);
        item->setCheckState(partShown(p) ? Qt::Checked : Qt::Unchecked);
    }
}

std::pair<Vec3, Vec3> SimulationPanel::toolPose(const Position& at) const {
    const auto index = static_cast<std::size_t>(at.op);
    const auto& op = sim_->operations[index];
    bool oldTool = false;
    if (const auto position = millBetween(at, &oldTool)) {
        // A mill on its way from the operation before (DL-0099).
        const machine::ToolPose pose =
            machine::toolPoseAt(machineModel_, *position, op.mount->carrier, op.mount->wcs,
                                oldTool ? op.millMotion->gaugeBefore : op.millMotion->gaugeAfter);
        return {pose.tip, pose.axis};
    }
    return view::toolPoseAt(op, startTips_[index], view::SimPosition{at.op, at.move, at.fraction});
}

SimulationPanel::PathsShown SimulationPanel::pathsShown() const {
    return static_cast<PathsShown>(pathsCombo_->currentData().toInt());
}

std::shared_ptr<const toolpath::Toolpath> SimulationPanel::trailAt(const Position& at) const {
    if (!sim_ || at.op < 0 || at.op >= static_cast<int>(sim_->operations.size()) ||
        at.op >= static_cast<int>(startLengths_.size()) || at.between >= 0.0) {
        return nullptr; // the machine between operations: the tool has come along none
    }
    const auto index = static_cast<std::size_t>(at.op);
    const toolpath::Toolpath& path = sim_->operations[index].toolpath;
    const std::vector<double>& lengths = startLengths_[index];
    const std::vector<Vec3>& tips = startTips_[index];
    const std::size_t n = path.moves.size();
    if (n == 0 || lengths.size() != n + 1 || tips.size() != n + 1) {
        return nullptr;
    }
    // From where the trail starts (move `first`, `firstFraction` of it) to the tool.
    const std::size_t end = std::min(at.move, n);
    const double endFraction = end < n ? std::clamp(at.fraction, 0.0, 1.0) : 0.0;
    const double here =
        lengths[end] + (end < n ? endFraction * (lengths[end + 1] - lengths[end]) : 0.0);
    std::size_t first = 0;
    double firstFraction = 0.0;
    if (trailLengthMm_ > 0.0 && here > trailLengthMm_) {
        const double from = here - trailLengthMm_;
        const auto it = std::upper_bound(
            lengths.begin(), lengths.begin() + static_cast<std::ptrdiff_t>(end) + 1, from);
        first = static_cast<std::size_t>(it - lengths.begin()) - 1;
        const double length = lengths[first + 1] - lengths[first];
        firstFraction = length > 0.0 ? std::clamp((from - lengths[first]) / length, 0.0, 1.0) : 0.0;
    }
    auto trail = std::make_shared<toolpath::Toolpath>();
    trail->cycles = path.cycles; // the moves that are cycles index them
    trail->probes = path.probes;
    // Move `k` from fraction t0 of it to t1 (cycles and dwells are not split: whole or none).
    auto add = [&](std::size_t k, double t0, double t1) {
        if (k >= n || t1 <= t0) {
            return;
        }
        const toolpath::Move& m = path.moves[k];
        Vec3 start = tips[k];
        Vec3 axis = toolpath::axisBefore(path, k);
        if (t0 > 0.0) {
            const auto head = toolpath::partialMove(start, axis, m, t0);
            if (!head) {
                return;
            }
            start = head->end;
            axis = head->axis;
        }
        // The rest of a move is the same move from where it got to.
        const std::optional<toolpath::Move> piece =
            t0 <= 0.0 && t1 >= 1.0 ? std::optional<toolpath::Move>(m)
                                   : toolpath::partialMove(start, axis, m, (t1 - t0) / (1.0 - t0));
        if (!piece) {
            return;
        }
        if (trail->moves.empty()) {
            trail->start = start;
        }
        trail->moves.push_back(*piece);
    };
    if (first == end) {
        add(first, firstFraction, endFraction);
    } else {
        add(first, firstFraction, 1.0);
        for (std::size_t k = first + 1; k < end; ++k) {
            add(k, 0.0, 1.0);
        }
        add(end, 0.0, endFraction);
    }
    if (trail->moves.empty()) {
        return nullptr;
    }
    return trail;
}

QString SimulationPanel::betweenText(const Position& at) const {
    if (!sim_ || at.between < 0.0 || at.op < 0 ||
        at.op >= static_cast<int>(sim_->operations.size())) {
        return {};
    }
    const auto& op = sim_->operations[static_cast<std::size_t>(at.op)];
    const QString moving = tr("Moving to the first cut");
    const auto toolChange = [&] {
        // The operation before it that the machine comes from (as the simulation found it).
        int from = -1;
        for (int k = at.op - 1; k >= 0; --k) {
            const auto& before = sim_->operations[static_cast<std::size_t>(k)];
            if (before.error.empty() && !before.toolpath.moves.empty()) {
                from = k < static_cast<int>(toolNumbers_.size())
                           ? toolNumbers_[static_cast<std::size_t>(k)]
                           : -1;
                break;
            }
        }
        const int to = at.op < static_cast<int>(toolNumbers_.size())
                           ? toolNumbers_[static_cast<std::size_t>(at.op)]
                           : -1;
        if (to < 0) {
            return tr("Tool change");
        }
        return from >= 0 && from != to ? tr("Tool change: T%1 → T%2").arg(from).arg(to)
                                       : tr("Tool change: T%1").arg(to);
    };
    if (op.millMotion) {
        const machine::MillMotion& motion = *op.millMotion;
        std::size_t step = 0;
        motion.at(at.between, &step);
        // A Z return belongs to the index it clears the part for.
        using Kind = machine::LinkStep::Kind;
        for (std::size_t k = step; k < motion.steps.size(); ++k) {
            const Kind kind = motion.steps[k].kind;
            if (kind == Kind::ToolChange) {
                return toolChange();
            }
            if (kind == Kind::Index) {
                const machine::IndexAngles& from =
                    k > 0 ? motion.steps[k - 1].to.rotary : motion.start.rotary;
                const machine::IndexAngles& to = motion.steps[k].to.rotary;
                QStringList axes;
                const auto add = [&](const QString& name, double a, double b) {
                    if (std::abs(b - a) > 1e-9) {
                        const double degrees = std::round(b * 180.0 / std::numbers::pi * 1000.0);
                        axes << tr("%1 to %2°").arg(name).arg(degrees / 1000.0 + 0.0);
                    }
                };
                add(QStringLiteral("A"), from.a, to.a);
                add(QStringLiteral("B"), from.b, to.b);
                add(QStringLiteral("C"), from.c, to.c);
                return axes.isEmpty() ? tr("Indexing")
                                      : tr("Indexing %1").arg(axes.join(QStringLiteral(", ")));
            }
            if (kind != Kind::HomeZ) {
                break;
            }
        }
        return moving;
    }
    if (op.latheMotion) {
        const std::vector<machine::LatheStep>& steps = op.latheMotion->steps;
        std::size_t step = steps.size();
        double left = at.between;
        for (std::size_t k = 0; k < steps.size(); ++k) {
            if (left < steps[k].duration) {
                step = k;
                break;
            }
            left -= steps[k].duration;
        }
        // The rapids out of the way belong to what they clear the way for.
        for (std::size_t k = step; k < steps.size(); ++k) {
            switch (steps[k].kind) {
            case machine::LatheStep::Kind::Index:
                return toolChange();
            case machine::LatheStep::Kind::Tailstock:
                return tr("Moving the tailstock");
            case machine::LatheStep::Kind::Transfer:
                return tr("Transferring the part");
            case machine::LatheStep::Kind::Rapid:
                break;
            }
        }
    }
    return moving;
}

void SimulationPanel::updateMoveLabel() {
    const int op = opCombo_->currentIndex();
    if (sim_) {
        // Playback running into the operation (or paused on its way there): what the machine does.
        if (const Position at = shownPosition(); at.between >= 0.0) {
            moveLabel_->setText(betweenText(at));
            return;
        }
    }
    moveLabel_->setText(sim_ ? tr("Move %1 of %2").arg(slider_->value()).arg(movesOf(op))
                             : QString());
}

void SimulationPanel::setPlaying(bool playing) {
    const ThemeColors& theme = currentTheme();
    playButton_->setIcon(glyphIcon(playing ? Glyph::Pause : Glyph::Play, false, theme.accentText,
                                   theme.disabledText));
}

void SimulationPanel::applyTheme() {
    const ThemeColors& theme = currentTheme();
    previousOperation_->setIcon(glyphIcon(Glyph::Operation, true, theme.text, theme.disabledText));
    nextOperation_->setIcon(glyphIcon(Glyph::Operation, false, theme.text, theme.disabledText));
    stepBack_->setIcon(glyphIcon(Glyph::Move, true, theme.text, theme.disabledText));
    stepForward_->setIcon(glyphIcon(Glyph::Move, false, theme.text, theme.disabledText));
    setPlaying(playTimer_ && playTimer_->isActive());
    stopLabel_->setStyleSheet(QStringLiteral("color: %1;").arg(problemColour().name()));
    showStats();
    // Only the simulation's summary has colours (it is the one rich text): a failure or a
    // cancellation shown over an earlier simulation stays.
    if (sim_ && !simRunning_ && status_->textFormat() == Qt::RichText) {
        updateStatus();
    }
}

void SimulationPanel::changeEvent(QEvent* event) {
    QWidget::changeEvent(event);
    if (event->type() == QEvent::PaletteChange && playTimer_) {
        applyTheme(); // not before the panel is built
    }
}

void SimulationPanel::updateCollisionsSection() {
    const int count = collisions_->count();
    bool notSimulated = false;
    for (int i = 0; i < count && !notSimulated; ++i) {
        notSimulated = collisions_->item(i)->data(kNotSimulatedRole).toBool();
    }
    // The list also names the operations that could not be simulated: those are not collisions.
    collisionsSection_->setTitle(
        (notSimulated ? tr("Problems (%1)") : tr("Collisions (%1)")).arg(count));
    collisionsSection_->setVisible(count > 0);
}

void SimulationPanel::showStats() {
    if (statRows_.empty()) {
        return;
    }
    // What each figure is on the left, muted; the figure on the right.
    const QString muted = palette().color(QPalette::PlaceholderText).name();
    const QString problem = problemColour().name();
    QString html = QStringLiteral("<table width='100%' cellspacing='0' cellpadding='1'>");
    for (const StatRow& row : statRows_) {
        const QString value = row.value.toHtmlEscaped();
        html += QStringLiteral("<tr><td style='color:%1'>%2</td><td align='right'>%3</td></tr>")
                    .arg(muted, row.label.toHtmlEscaped(),
                         row.alert ? QStringLiteral("<span style='color:%1; font-weight:600'>%2"
                                                    "</span>")
                                         .arg(problem, value)
                                   : value);
    }
    html += QStringLiteral("</table>");
    stats_->setTextFormat(Qt::RichText);
    stats_->setText(html);
}

void SimulationPanel::togglePlay() {
    if (playTimer_->isActive()) {
        playTimer_->stop();
        setPlaying(false);
        return;
    }
    if (!sim_ || sim_->operations.empty()) {
        return;
    }
    const int op = opCombo_->currentIndex();
    if (op == static_cast<int>(sim_->operations.size()) - 1 &&
        static_cast<std::size_t>(slider_->value()) >= movesOf(op)) {
        // At the end: restart from the beginning.
        const QSignalBlocker blockCombo(opCombo_);
        const QSignalBlocker blockSlider(slider_);
        opCombo_->setCurrentIndex(0);
        slider_->setRange(0, static_cast<int>(movesOf(0)));
        slider_->setValue(0);
    }
    // Paused in the machine's moves before an operation's first move, playing goes on from there.
    if (shownPosition().between < 0.0) {
        syncPlayTime();
    }
    // Playing on from the collision stop playback paused at, or from after a colliding move (a
    // collision picked in the list), passes that stop. From an operation's start, a collision in
    // the moves before it still stops playback.
    const int atOp = opCombo_->currentIndex();
    const auto atMove = static_cast<std::size_t>(std::max(0, slider_->value()));
    const auto here = [&](std::size_t k) {
        return k < stops_.size() && stops_[k].op == atOp && stops_[k].move == atMove;
    };
    if (!passedStop_ || !here(*passedStop_)) {
        passedStop_.reset();
        for (std::size_t k = 0; k < stops_.size(); ++k) {
            if (here(k) && atMove > 0) {
                passedStop_ = k;
                break;
            }
        }
    }
    if (passedStop_) {
        playTime_ = stops_[*passedStop_].time;
        playAt_ = {atOp, atMove, 0.0};
    }
    clearStop();
    playClock_.start();
    playTimer_->start();
    setPlaying(true);
}

void SimulationPanel::step(int direction) {
    if (!sim_ || sim_->operations.empty()) {
        return;
    }
    const int count = static_cast<int>(sim_->operations.size());
    const int op = opCombo_->currentIndex();
    if (direction < 0) {
        if (slider_->value() > 0) {
            slider_->setValue(0);
        } else if (op > 0) {
            opCombo_->setCurrentIndex(op - 1);
            slider_->setValue(0);
        }
    } else if (static_cast<std::size_t>(slider_->value()) < movesOf(op)) {
        slider_->setValue(static_cast<int>(movesOf(op)));
    } else if (op + 1 < count) {
        opCombo_->setCurrentIndex(op + 1);
    }
}

void SimulationPanel::stepMove(int direction) {
    if (!sim_ || sim_->operations.empty()) {
        return;
    }
    if (playTimer_->isActive()) {
        togglePlay(); // pause
    }
    int op = std::max(0, opCombo_->currentIndex());
    int move = slider_->value() + direction;
    if (move < 0 && op > 0) {
        --op; // the end of the previous operation
        move = static_cast<int>(movesOf(op)) - 1;
    } else if (move > static_cast<int>(movesOf(op)) &&
               op + 1 < static_cast<int>(sim_->operations.size())) {
        ++op; // the first move of the next operation
        move = 1;
    }
    showPosition(op, static_cast<std::size_t>(std::max(0, move)));
}

void SimulationPanel::playTick() {
    if (!sim_ || sim_->operations.empty()) {
        return;
    }
    // The tool is shown with the stock it has cut: while a frame is being computed the clock
    // waits, so slow frames slow the playback down instead of letting the tool run ahead.
    if (frameRunning_) {
        return;
    }
    const double dt = std::min(static_cast<double>(playClock_.restart()) / 1000.0, 0.05);
    double t = playTime_ + dt * speedCombo_->currentData().toDouble();
    int op = std::max(0, opCombo_->currentIndex());
    const int fromOp = op;
    const double fromTime = playTime_;
    bool end = false;
    while (t >= durationOf(op)) {
        if (op + 1 >= static_cast<int>(sim_->operations.size())) {
            end = true;
            t = durationOf(op);
            break;
        }
        t -= durationOf(op);
        ++op;
        if (!showBetween_->isChecked()) {
            t += betweenDuration(op); // straight to its first move
        }
    }
    if (stopOnCollision_->isChecked()) {
        if (const auto stop = nextStop(fromOp, fromTime, op, t)) {
            pauseAtStop(*stop);
            return;
        }
    }
    if (op != fromOp) {
        const QSignalBlocker blockCombo(opCombo_);
        const QSignalBlocker blockSlider(slider_);
        opCombo_->setCurrentIndex(op);
        slider_->setRange(0, static_cast<int>(movesOf(op)));
    }
    if (end) {
        // The end: show the final state.
        playTimer_->stop();
        setPlaying(false);
        {
            const QSignalBlocker block(slider_);
            slider_->setValue(static_cast<int>(movesOf(op)));
        }
        syncPlayTime();
        updateMoveLabel();
        requestFrame();
        return;
    }
    playTime_ = t;
    playAt_ = positionAt(op, t);
    {
        const QSignalBlocker block(slider_);
        slider_->setValue(static_cast<int>(playAt_.move));
    }
    updateMoveLabel();
    requestFrame(playAt_); // the frame shows the tool and the stock together
}

std::optional<std::size_t> SimulationPanel::nextStop(int op0, double t0, int op1, double t1) const {
    // Playing on from a stop passes it and every stop before it in playback order, those at
    // the same time included (after moves that take no time).
    for (std::size_t k = passedStop_ ? *passedStop_ + 1 : 0; k < stops_.size(); ++k) {
        const CollisionStop& s = stops_[k];
        if (std::tie(s.op, s.time) >= std::tie(op0, t0) &&
            std::tie(s.op, s.time) <= std::tie(op1, t1)) {
            return k;
        }
    }
    return std::nullopt;
}

void SimulationPanel::pauseAtStop(std::size_t index) {
    const CollisionStop& s = stops_[index];
    playTimer_->stop();
    setPlaying(false);
    {
        const QSignalBlocker blockCombo(opCombo_);
        const QSignalBlocker blockSlider(slider_);
        opCombo_->setCurrentIndex(s.op);
        slider_->setRange(0, static_cast<int>(movesOf(s.op)));
        slider_->setValue(static_cast<int>(s.move));
    }
    playTime_ = s.time;
    playAt_ = {s.op, s.move, 0.0};
    passedStop_ = index;
    updateMoveLabel();
    requestFrame();
    {
        const QSignalBlocker block(collisions_);
        collisions_->clearSelection();
        // Every collision of the stop, though the list takes one row at a time from the user.
        for (const int row : s.rows) {
            collisions_->selectionModel()->select(collisions_->model()->index(row, 0),
                                                  QItemSelectionModel::Select);
        }
        if (QListWidgetItem* item = collisions_->item(s.rows.front())) {
            collisions_->scrollToItem(item);
        }
    }
    stopLabel_->setText(tr("Stopped at a collision: %1").arg(s.names.join(QStringLiteral("; "))));
    stopLabel_->show();
}

void SimulationPanel::clearStop() {
    if (stopLabel_) {
        stopLabel_->clear();
        stopLabel_->hide();
    }
}

void SimulationPanel::setDockShown(bool shown) {
    const bool leaving = dockShown_ && !shown;
    dockShown_ = shown;
    updateSceneShown();
    if (leaving && previewActive_ && previewOperation_) {
        // Back to the in-process stock of the operation selected (#238): no playback frame, no
        // initial stock in its place.
        const Uuid setupId = previewSetup_;
        const Uuid operationId = *previewOperation_;
        previewOperation(setupId, operationId);
    }
}

void SimulationPanel::setSuppressed(bool suppressed) {
    suppressed_ = suppressed;
    updateSceneShown();
}

bool SimulationPanel::previewWaiting() const {
    if (!previewActive_ || !previewOperation_ || previewAt_) {
        return false; // no preview, or its stock is ready
    }
    const Uuid& setupId = previewSetup_;
    if ((simRunning_ && simRunSetup_ == setupId) || (prepareRunning_ && prepareSetup_ == setupId) ||
        std::find(prepareQueue_.begin(), prepareQueue_.end(), setupId) != prepareQueue_.end()) {
        return true;
    }
    if (prepareWaiting_.empty()) {
        return false;
    }
    // Its toolpaths (or those of a setup its stock comes from) are being generated first.
    auto doc = snapshot_ ? snapshot_() : nullptr;
    const document::Setup* setup = doc ? doc->project().findSetup(setupId) : nullptr;
    if (!setup) {
        return false;
    }
    const std::vector<const document::Setup*> sources =
        document::stockSources(doc->project(), *setup);
    return prepareWaiting_.contains(setupId) ||
           std::any_of(sources.begin(), sources.end(),
                       [&](const document::Setup* s) { return prepareWaiting_.contains(s->id); });
}

void SimulationPanel::updatePreviewBusy() {
    // Only while the stock is being worked out: a stock that is ready shows without it, even while
    // its frame is drawn (#240).
    QString text;
    if (!dockShown_ && !suppressed_ && previewWaiting()) {
        const std::shared_ptr<RunProgress> progress =
            simRunning_ && simRunSetup_ == previewSetup_        ? simProgress_
            : prepareRunning_ && prepareSetup_ == previewSetup_ ? prepareProgress_
                                                                : nullptr;
        text = progress ? tr("Updating in-process stock… %1%")
                              .arg(qRound(progress->fraction.load() * 100.0))
                        : tr("Updating in-process stock…");
    }
    if (text != previewBusyText_) {
        previewBusyText_ = text;
        emit previewBusyChanged(text);
    }
}

void SimulationPanel::updateSceneShown() {
    updatePreviewBusy();
    const bool shown = (dockShown_ || previewActive_) && !suppressed_;
    if (shown == sceneShown_) {
        return;
    }
    sceneShown_ = shown;
    if (!shown) {
        clearViewFrame(); // the model and toolpaths come back
    } else if (sim_) {
        cached_.reset();
        requestFrame();
    }
}

document::SimulationOptions SimulationPanel::baseOptions() const {
    document::SimulationOptions options;
    options.resolution = resolutionMm_;
    return options;
}

std::shared_ptr<sim::StockDisplay> SimulationPanel::makeDisplay() const {
    return std::make_shared<sim::StockDisplay>(view::simulationDisplayOptions(stockColour_));
}

void SimulationPanel::setStockColour(const QColor& colour) {
    const sim::Rgb rgb{static_cast<std::uint8_t>(colour.red()),
                       static_cast<std::uint8_t>(colour.green()),
                       static_cast<std::uint8_t>(colour.blue())};
    if (rgb == stockColour_) {
        return;
    }
    stockColour_ = rgb;
    updateLegend();
    if (sim_) {
        // A new display rebuilds the stock shown now in the new colour.
        display_ = makeDisplay();
        const std::optional<Position> at = lastFrame_;
        lastFrame_.reset();
        requestFrame(at);
    }
}

void SimulationPanel::requestFrame(std::optional<Position> at) {
    if (!sim_) {
        return;
    }
    const Position target = at ? *at : shownPosition();
    if (frameRunning_) {
        pending_ = target;
        return;
    }
    startFrame(target);
}

void SimulationPanel::startFrame(Position target) {
    if (!sim_) {
        return;
    }
    frameRunning_ = true;
    updatePreviewBusy();
    pending_.reset();
    auto sim = sim_;
    const bool hasOps = !sim->operations.empty();
    target.op = hasOps ? std::clamp(target.op, 0, static_cast<int>(sim->operations.size()) - 1) : 0;
    target.move = std::min(target.move, movesOf(target.op));
    if (target.move >= movesOf(target.op)) {
        target.fraction = 0.0;
    }
    const bool compare = compare_->isChecked() && !sim->part.isEmpty();
    // The display continues from the previous frame when moving forward within the same
    // operation with the same colouring; anything else starts it again.
    const bool continuing =
        lastFrame_ && lastFrame_->op == target.op &&
        (lastFrame_->move < target.move ||
         (lastFrame_->move == target.move && lastFrame_->fraction <= target.fraction)) &&
        lastCompare_ == compare;
    lastFrame_ = target;
    lastCompare_ = compare;
    auto display = display_;

    // Start from the cached frame when moving forward within the same operation.
    std::shared_ptr<const sim::Stock> base;
    std::shared_ptr<const sim::LatheStock> baseLathe;
    std::size_t from = 0;
    double fromFraction = 0.0; // turning frames are cached part-way through a move too
    if (cached_ && cached_->at.op == target.op &&
        (cached_->at.move < target.move ||
         (cached_->at.move == target.move && cached_->at.fraction <= target.fraction))) {
        base = cached_->stock;
        baseLathe = cached_->lathe;
        from = cached_->at.move;
        fromFraction = cached_->at.fraction;
    }
    std::shared_ptr<const std::vector<std::uint8_t>> cutBase;
    if (const auto it = cutBase_.find(target.op); it != cutBase_.end()) {
        cutBase = it->second;
    }
    struct Result {
        std::shared_ptr<const std::vector<std::uint8_t>> cutBase; ///< Computed for this op.
        /// The cache: after whole moves (milling), or the frame itself (turning).
        std::shared_ptr<const sim::Stock> base;
        std::shared_ptr<const sim::LatheStock> baseLathe; ///< Turning: the same, axisymmetric.
        bool done = false;
        std::vector<std::shared_ptr<const sim::DisplayMesh>> chunks;
        double volume = 0.0;
        double initialVolume = 0.0;
        std::optional<sim::Comparison> comparison;
        QString error;
    };
    auto result = std::make_shared<Result>();
    runInBackground(
        [sim, target, base, baseLathe, from, fromFraction, compare, result, cutBase, display,
         continuing, stockColour = stockColour_] {
            try {
                view::SimFrameRequest request;
                request.sim = sim;
                request.target = view::SimPosition{target.op, target.move, target.fraction};
                request.compare = compare;
                request.stockColour = stockColour;
                request.base = base;
                request.baseLathe = baseLathe;
                request.from = from;
                request.fromFraction = fromFraction;
                request.cutBase = cutBase;
                request.continuing = continuing;
                view::SimFrame frame = view::simulationFrame(request, *display);
                result->cutBase = std::move(frame.cutBase);
                result->base = std::move(frame.base);
                result->baseLathe = std::move(frame.baseLathe);
                result->chunks = std::move(frame.chunks);
                result->comparison = frame.comparison;
                result->volume = frame.volume;
                result->initialVolume = frame.initialVolume;
                result->done = true;
            } catch (const std::exception& e) {
                result->error = QString::fromUtf8(e.what());
            }
        },
        [this, sim, target, result] {
            frameRunning_ = false;
            updatePreviewBusy();
            if (sim != sim_) {
                // A newer simulation replaced this one: its frame asked for meanwhile comes next.
                if (pending_) {
                    startFrame(*pending_);
                }
                return;
            }
            if (result->cutBase) {
                cutBase_[target.op] = result->cutBase;
            }
            if (result->done) {
                ++frameCount_;
                // Turning frames are cached as they are, part of a move included.
                cached_ = Cached{
                    Position{target.op, target.move, result->baseLathe ? target.fraction : 0.0},
                    result->base, result->baseLathe};
                OcctView::SimulationScene scene;
                scene.stock = result->chunks;
                scene.wcsToProject = wcsToProject_;
                scene.showModels = showPart_->isChecked();
                scene.showFixtures = showFixtures_->isChecked();
                // The in-process stock preview always keeps the toolpaths; the simulation's
                // Paths choice applies to the simulation.
                scene.showToolpaths = !dockShown_ || pathsShown() == PathsShown::All;
                if (dockShown_ && pathsShown() == PathsShown::Trail) {
                    scene.trail = trailAt(target);
                }
                if (!sim->operations.empty()) {
                    const auto& op = sim->operations[static_cast<std::size_t>(target.op)];
                    if (showTool_->isChecked() && dockShown_) {
                        if (op.tool) {
                            scene.tool = toolAt(target);
                        } else if (!op.insert.isEmpty()) {
                            // Turning: the insert, kept alive (and its identity kept) by the
                            // simulation.
                            scene.insert = std::shared_ptr<const geom2d::Polyline>(sim, &op.insert);
                            scene.insertThickness = op.insertThickness;
                            scene.toolParts =
                                std::shared_ptr<const std::vector<tooling::TurningToolPart>>(
                                    sim, &op.toolParts);
                        }
                        std::tie(scene.toolTip, scene.toolAxis) = toolPose(target);
                    }
                }
                for (const auto& op : sim->operations) {
                    for (const auto& c : op.collisions) {
                        scene.collisions.push_back(c.position);
                    }
                    for (const auto& c : op.fixtureCollisions) {
                        scene.collisions.push_back(c.position);
                    }
                    for (const auto& c : op.machineCollisions) {
                        scene.collisions.push_back(c.position);
                    }
                }
                QString axesText;
                Transform3 viewFromMachine = Transform3::Identity();
                if (const auto m = machineAt(target, &axesText); m && dockShown_) {
                    viewFromMachine = m->viewFromMachine;
                    // Standard views as the machine stands, the work turned on it (#118).
                    scene.machineAxes = viewFromMachine.linear();
                    if (m->shown) {
                        scene.machine = m->scene;
                        scene.viewFromProject = m->viewFromProject;
                        scene.machineFixed = m->fixed;
                        scene.modelMoves = m->modelMoves;
                        if (sim->machine && sim->machine->lathe) {
                            // Every tool is on the turret, the one cutting too.
                            scene.tool.reset();
                            scene.insert.reset();
                            scene.toolParts.reset();
                        }
                    }
                }
                axes_->setText(axesText);
                if (sceneShown_ && frameWanted(sim.get(), target)) {
                    const bool fit = fitMachine_ && scene.machine;
                    view_->setSimulation(scene);
                    viewFrame_ = dockShown_ ? ViewFrame::Playback : ViewFrame::Preview;
                    viewOperation_ = dockShown_ ? std::nullopt : previewOperation_;
                    if (fit) {
                        // The machine came into the view: show all of it once. A new simulation
                        // starts on the machine upright as it stands (DL-0077, #152): a lathe
                        // from its door, the spindle on the left; a mill from its isometric
                        // side. Shown again, it stays seen from where the camera was.
                        if (standMachine_ && sim->machine && sim->machine->lathe) {
                            const Mat3 world =
                                viewFromMachine.linear() * sim->machine->standing().worldAxes();
                            view_->lookFrom(world * Vec3(-0.3, -1.0, 0.45), world.col(2));
                        } else if (standMachine_) {
                            view_->snapView(view_->isometricView(), false);
                        }
                        view_->fitAll();
                        fitMachine_ = false;
                        standMachine_ = false;
                    }
                }

                auto volumeText = [this](double mm3) {
                    return formatVolume(mm3, unit_);
                };
                statRows_.clear();
                statRows_.push_back({tr("Stock"), volumeText(result->volume)});
                statRows_.push_back(
                    {tr("Removed so far"), volumeText(result->initialVolume - result->volume)});
                if (!sim->operations.empty()) {
                    const auto& op = sim->operations[static_cast<std::size_t>(target.op)];
                    statRows_.push_back({tr("%1 removes").arg(QString::fromStdString(op.name)),
                                         volumeText(op.removedVolume)});
                }
                if (result->comparison) {
                    const auto& c = *result->comparison;
                    statRows_.push_back({tr("Gouges"),
                                         c.hasGouges() ? tr("%1, deepest %2")
                                                             .arg(volumeText(c.gougeVolume),
                                                                  formatLength(c.maxGouge, unit_))
                                                       : tr("None"),
                                         c.hasGouges()});
                    statRows_.push_back(
                        {tr("Stock left"),
                         c.excessRays > 0
                             ? tr("%1, thickest %2")
                                   .arg(volumeText(c.excessVolume),
                                        formatLength(c.maxExcess, unit_))
                             : tr("None beyond %1").arg(formatLength(c.tolerance, unit_))});
                }
                statRows_.push_back({tr("Resolution used"), formatLength(sim->resolution, unit_)});
                showStats();
                legend_->setVisible(true);
            } else if (!result->error.isEmpty()) {
                statRows_.clear();
                stats_->setTextFormat(Qt::PlainText);
                stats_->setText(result->error);
            }
            if (pending_ && *pending_ != target) {
                startFrame(*pending_);
            } else {
                pending_.reset();
            }
        });
}

void SimulationPanel::updateLegend() {
    // The material states, the same for every operation (#235): the operation shown is named
    // in the panel, and what it cuts is highlighted.
    const QStringList parts{
        legendEntry(stockColour_, tr("uncut stock")),
        legendEntry(sim::kCutColour, tr("cut")),
        legendEntry(sim::kCurrentCutColour, tr("cut by this operation")),
        legendEntry(sim::kAtSizeColour, tr("at size")),
        legendEntry(sim::kGougeColour, tr("gouge")),
    };
    // Each colour stays with its name's first word; the line breaks between entries and words.
    legend_->setText(parts.join(QStringLiteral("&nbsp;&nbsp; ")));
}

void SimulationPanel::setStatus(const QString& text) {
    status_->setTextFormat(Qt::PlainText);
    status_->setText(text);
}

void SimulationPanel::updateStatus() {
    if (!sim_) {
        setStatus(tr("Not simulated yet. Simulate (F5) cuts the stock with the current setup's "
                     "toolpaths."));
        return;
    }
    const auto counted = [](std::size_t n, const QString& one, const QString& many) {
        return n == 1 ? one : many.arg(n);
    };
    QStringList hits;
    if (sim_->collisionCount() > 0) {
        hits << counted(sim_->collisionCount(), tr("1 collision"), tr("%1 collisions"));
    }
    if (sim_->machineCollisionCount() > 0) {
        hits << counted(sim_->machineCollisionCount(), tr("1 machine collision"),
                        tr("%1 machine collisions"));
    }
    if (sim_->fixtureCollisionCount() > 0) {
        hits << counted(sim_->fixtureCollisionCount(), tr("1 workholding collision"),
                        tr("%1 workholding collisions"));
    }
    const auto notSimulated =
        static_cast<std::size_t>(std::count_if(sim_->operations.begin(), sim_->operations.end(),
                                               [](const auto& op) { return !op.error.empty(); }));
    const bool collisionFree = hits.isEmpty();
    if (notSimulated > 0) {
        hits << counted(notSimulated, tr("1 operation not simulated"),
                        tr("%1 operations not simulated"));
    }
    // The collisions and the operations left out stand out; the rest is plain.
    QString text =
        counted(sim_->operations.size(), tr("1 operation"), tr("%1 operations")).toHtmlEscaped() +
        QStringLiteral(", ") +
        (hits.isEmpty()
             ? tr("no collisions").toHtmlEscaped()
             : (collisionFree ? tr("no collisions").toHtmlEscaped() + QStringLiteral(", ")
                              : QString()) +
                   QStringLiteral("<span style='color:%1; font-weight:600'>%2</span>")
                       .arg(problemColour().name(),
                            hits.join(QStringLiteral(", ")).toHtmlEscaped()));
    for (const auto& w : sim_->warnings) {
        text += QStringLiteral("<br>") + QString::fromStdString(w).toHtmlEscaped();
    }
    if (stale_) {
        text += QStringLiteral("<br>") +
                tr("The project changed: simulate again to update.").toHtmlEscaped();
    }
    status_->setTextFormat(Qt::RichText);
    status_->setText(text);
}

void SimulationPanel::setDisplayUnit(LengthUnit unit) {
    unit_ = unit;
    if (!resolution_) {
        return;
    }
    const bool inch = unit == LengthUnit::Inch;
    const double factor = inch ? 25.4 : 1.0;
    const QSignalBlocker block(resolution_);
    resolution_->setDecimals(inch ? 4 : 3);
    resolution_->setRange(0.0, 5.0 / factor);
    resolution_->setSingleStep(inch ? 0.001 : 0.025);
    resolution_->setUnitText(lengthUnitText(unit));
    resolution_->setValue(resolutionMm_ / factor);
    if (trailLength_) {
        const QSignalBlocker blockTrail(trailLength_);
        trailLength_->setDecimals(inch ? 3 : 1);
        trailLength_->setRange(0.0, 10000.0 / factor);
        trailLength_->setSingleStep(inch ? 0.5 : 10.0);
        trailLength_->setUnitText(lengthUnitText(unit));
        trailLength_->setValue(trailLengthMm_ / factor);
    }
}

void SimulationPanel::markStale() {
    if (sim_ && !stale_) {
        stale_ = true;
        updateStatus();
    }
    stopInvalidPrepare();
}

void SimulationPanel::forgetSimulations(const Uuid& setupId) {
    auto doc = snapshot_();
    if (!doc) {
        return;
    }
    std::set<Uuid> affected{setupId};
    for (const document::Setup& s : doc->project().setups) {
        const std::vector<const document::Setup*> sources =
            document::stockSources(doc->project(), s);
        if (std::any_of(sources.begin(), sources.end(),
                        [&](const document::Setup* from) { return from->id == setupId; })) {
            affected.insert(s.id);
        }
    }
    // The whole local cache goes: its files are named by key alone, so one setup's under other
    // options (another resolution) cannot be told apart, and what made the toolpaths come out
    // differently (a build that cuts differently under the same revision) holds for every
    // simulation in it. Simulations begun before are not kept or written (the epoch).
    std::uint64_t epoch = 0;
    {
        const std::scoped_lock lock(simulationCacheMutex);
        epoch = ++simulationEpoch;
        const std::filesystem::path dir = simulationCacheDir();
        std::error_code ec;
        if (!dir.empty() && std::filesystem::is_directory(dir, ec)) {
            for (const auto& entry : std::filesystem::directory_iterator(dir, ec)) {
                if (entry.path().extension() == ".oxsim") {
                    std::filesystem::remove(entry.path(), ec);
                }
            }
        }
    }
    for (const Uuid& id : affected) {
        forgottenAt_[id] = epoch;
    }
    inFlight_->forgetAll();
    std::erase_if(recent_, [&](const Recent& r) { return affected.contains(r.setupId); });
    std::erase_if(partials_, [&](const auto& p) { return affected.contains(p.first); });
    if (simRunning_ && affected.contains(simRunSetup_)) {
        cancelSimulation();
        simSofar_.reset(); // of the old toolpaths
    }
    if (prepareRunning_ && affected.contains(prepareSetup_) && prepareCancel_) {
        prepareCancel_->requestCancel();
    }
    std::erase_if(completed_, [&](const auto& c) { return affected.contains(c.first); });
    std::erase_if(completedFailed_, [&](const auto& c) { return affected.contains(c.first); });
    if (sim_ && affected.contains(sim_->setupId)) {
        simKey_.clear(); // no longer valid: Simulate works it out again
        simForgotten_ = true;
        markStale();
    }
    // The preview's stock was of the old toolpaths: none until it is worked out again.
    if (previewActive_ && previewAt_ && affected.contains(previewSetup_)) {
        previewAt_.reset();
        if (!dockShown_) {
            clearViewFrame();
        }
        updatePreviewBusy();
    }
    emit stockProgressChanged();
}

bool SimulationPanel::forgottenSince(const Uuid& setupId, std::uint64_t epoch) const {
    const auto it = forgottenAt_.find(setupId);
    return it != forgottenAt_.end() && it->second > epoch;
}

void SimulationPanel::clearViewFrame() {
    view_->setSimulation(std::nullopt);
    viewFrame_ = ViewFrame::None;
    viewOperation_.reset();
}

bool SimulationPanel::frameWanted(const document::SetupSimulation* sim, const Position& at) const {
    if (dockShown_) {
        return true;
    }
    return previewActive_ && previewAt_ && sim == sim_.get() && at.op == previewAt_->op &&
           at.move == previewAt_->move && at.fraction == 0.0 && at.between < 0.0;
}

bool SimulationPanel::showPreviewStock(bool wholeOnly) {
    auto doc = snapshot_ ? snapshot_() : nullptr;
    const document::Setup* setup = doc ? doc->project().findSetup(previewSetup_) : nullptr;
    const document::Operation* op =
        setup && previewOperation_ ? doc->project().findOperation(*previewOperation_) : nullptr;
    if (!setup || !op) {
        return false;
    }
    // The keys cover everything a stock depends on, the operations before included: an operation
    // whose stock is still what the document gives shows from a simulation whose later
    // operations changed, or that has not got to them yet.
    const std::vector<std::string> keys = document::stockInputKeys(*doc, *setup, baseOptions());
    std::set<Uuid> before; // a disabled operation's stock: what the enabled ones before it leave
    for (const document::Operation& o : setup->operations) {
        if (o.id == op->id) {
            break;
        }
        if (o.enabled) {
            before.insert(o.id);
        }
    }
    // Where the stock is in `s` (an operation, or -1 for the initial stock), if it has it.
    const auto target = [&](const document::SetupSimulation& s,
                            bool partial) -> std::optional<int> {
        if (s.setupId != setup->id || keys.empty() || s.initialKey != keys.front()) {
            return std::nullopt;
        }
        const auto valid = [&](std::size_t i) {
            return i + 1 < keys.size() && s.operations[i].inputKey == keys[i + 1];
        };
        if (op->enabled) {
            for (std::size_t i = 0; i < s.operations.size(); ++i) {
                if (s.operations[i].operationId == op->id) {
                    return valid(i) ? std::optional<int>(static_cast<int>(i)) : std::nullopt;
                }
            }
            return std::nullopt;
        }
        int last = -1;
        std::set<Uuid> present;
        for (std::size_t i = 0; i < s.operations.size(); ++i) {
            if (before.contains(s.operations[i].operationId)) {
                last = static_cast<int>(i);
                present.insert(s.operations[i].operationId);
            }
        }
        if (present.size() != before.size()) {
            return std::nullopt; // an operation enabled before it since is not in it
        }
        for (int i = 0; i <= last; ++i) {
            if (!valid(static_cast<std::size_t>(i))) {
                return std::nullopt;
            }
        }
        // Done so far: only once an operation after them is done too, so they all are.
        if (partial && last + 1 >= static_cast<int>(s.operations.size())) {
            return std::nullopt;
        }
        return last;
    };
    struct Candidate {
        std::shared_ptr<const document::SetupSimulation> sim;
        bool partial = false;
        std::string key; ///< A whole one's input key.
        std::optional<Uuid> lastOperation;
    };
    std::vector<Candidate> candidates;
    if (sim_ && !simPartial_ && !simForgotten_) {
        candidates.push_back({sim_, false, simKey_, simLastOperation_});
    }
    for (const Recent& r : recent_) {
        if (r.setupId == setup->id) {
            candidates.push_back({r.sim, false, r.key, r.lastOperation});
        }
    }
    // The operations done so far are no playback: not while the dock shows.
    if (!wholeOnly && !dockShown_) {
        if (sim_ && simPartial_) {
            candidates.push_back({sim_, true, {}, std::nullopt});
        }
        if (const auto it = partials_.find(setup->id); it != partials_.end() && it->second) {
            candidates.push_back({it->second, true, {}, std::nullopt});
        }
    }
    for (const Candidate& c : candidates) {
        const std::optional<int> at = target(*c.sim, c.partial);
        if (!at) {
            continue;
        }
        if (c.sim != sim_) {
            wcsToProject_ = setup->wcs.toParent();
            simKey_ = c.key;
            simLastOperation_ = c.lastOperation;
            simulationDone(c.sim, {}, false);
            simPartial_ = c.partial;
        }
        previewAt_ = *at < 0 ? Position{0, 0} : Position{*at, movesOf(*at)};
        playTimer_->stop();
        setPlaying(false);
        if (sim_->operations.empty()) {
            requestFrame(*previewAt_); // the initial stock
        } else {
            showPosition(previewAt_->op, previewAt_->move);
        }
        // While the dock is hidden, no playback frame and no other operation's stock stays in the
        // view while this one's is drawn (#238).
        if (!dockShown_ && (viewFrame_ == ViewFrame::Playback ||
                            (viewFrame_ == ViewFrame::Preview && viewOperation_ != op->id))) {
            clearViewFrame();
        }
        return true;
    }
    return false;
}

void SimulationPanel::updatePreviewStock(const Uuid& setupId) {
    if (!previewActive_ || !previewOperation_ || startAt_ || previewSetup_ != setupId) {
        return;
    }
    if (!previewAt_) {
        showPreviewStock(); // it was waiting for it
    } else if (simPartial_) {
        showPreviewStock(true); // the whole simulation, compared with the part, once it is done
    }
    updatePreviewBusy();
}

void SimulationPanel::previewOperation(const Uuid& setupId, const Uuid& operationId) {
    startAt_.reset();
    previewActive_ = true;
    previewOperation_ = operationId;
    previewSetup_ = setupId;
    previewAt_.reset();
    updateSceneShown();
    // While the dock is hidden, the view shows this operation's in-process stock once it is fully
    // computed, and nothing until then (#238): never part of an operation (a playback frame), a
    // stock that is no longer the operation's, or the initial stock. Selecting it never starts or
    // restarts the computation (#240): a setup still to do only goes first.
    if (!showPreviewStock()) {
        if (!dockShown_) {
            clearViewFrame();
        }
        if (const auto it = std::find(prepareQueue_.begin(), prepareQueue_.end(), setupId);
            it != prepareQueue_.end()) {
            prepareQueue_.erase(it);
            prepareQueue_.push_front(setupId);
        } else if (const auto done = completed_.find(setupId);
                   done != completed_.end() && !(prepareRunning_ && prepareSetup_ == setupId)) {
            // Complete but no longer kept here (recent_ let it go): read back from the local
            // cache, not worked out again (unless the cache lost it).
            auto doc = snapshot_ ? snapshot_() : nullptr;
            const document::Setup* setup = doc ? doc->project().findSetup(setupId) : nullptr;
            if (setup && done->second == wholeKey(*doc, *setup)) {
                prepareQueue_.push_front(setupId);
                startNextPrepare();
            }
        }
    }
    updatePreviewBusy();
}

void SimulationPanel::remember(Recent entry) {
    std::erase_if(recent_, [&](const Recent& r) {
        return r.setupId == entry.setupId && r.lastOperation == entry.lastOperation;
    });
    if (!entry.lastOperation) {
        completed_[entry.setupId] = entry.key;
        std::set<Uuid>& failed = completedFailed_[entry.setupId];
        failed.clear();
        for (const document::OperationSimulation& o : entry.sim->operations) {
            if (!o.error.empty()) {
                failed.insert(o.operationId);
            }
        }
    }
    recent_.push_front(std::move(entry));
    if (recent_.size() > kRecent) {
        recent_.pop_back();
    }
}

bool SimulationPanel::showRecent(const document::Document& doc, const document::Setup& setup,
                                 const std::optional<Uuid>& lastOperation) {
    if (simRunning_) {
        return false;
    }
    for (auto it = recent_.begin(); it != recent_.end(); ++it) {
        if (it->setupId != setup.id) {
            continue;
        }
        if (it->lastOperation != lastOperation) {
            continue;
        }
        document::SimulationOptions options = baseOptions();
        options.lastOperation = it->lastOperation;
        if (document::simulationInputKey(doc, setup, options) != it->key) {
            continue; // something it depends on changed
        }
        Recent entry = *it;
        recent_.erase(it);
        recent_.push_front(entry);
        wcsToProject_ = setup.wcs.toParent();
        simKey_ = entry.key;
        simLastOperation_ = entry.lastOperation;
        simulationDone(entry.sim, {});
        return true;
    }
    return false;
}

void SimulationPanel::stopPreview() {
    if (!previewActive_) {
        return;
    }
    previewActive_ = false;
    previewOperation_.reset();
    previewAt_.reset();
    updateSceneShown();
}

void SimulationPanel::closeDocument() {
    // The background computation was of the document before. Its thread winds down on its own
    // (its result is not kept: prepareCancel_ is no longer its token).
    if (prepareAdopted_) {
        prepareAdopted_ = false;
        simRunning_ = false;
        simCancel_.reset();
        progressTimer_->stop();
    }
    if (prepareCancel_) {
        prepareCancel_->requestCancel();
        prepareCancel_.reset();
    }
    prepareRunning_ = false;
    prepareQueue_.clear();
    prepareWaiting_.clear();
    prepareSlot_.reset();
    prepareTimer_->stop();
    partials_.clear();
    completed_.clear();
    completedFailed_.clear();
    stockKeys_.clear();
    closeSimulation();
    emit stockProgressChanged();
}

void SimulationPanel::closeSimulation() {
    if (prepareAdopted_) {
        // The user waited for a background computation: it goes on for the background.
        prepareAdopted_ = false;
        simRunning_ = false;
        simCancel_.reset();
        progressTimer_->stop();
        updatePreviewBusy();
    }
    simPartial_ = false;
    cancelSimulation();
    playTimer_->stop();
    setPlaying(false);
    sim_.reset();
    cached_.reset();
    collisions_->clear();
    stops_.clear();
    passedStop_.reset();
    clearStop();
    statRows_.clear();
    stats_->clear();
    progress_->setValue(0);
    // Another document: the preview was of an operation of the one before.
    previewActive_ = false;
    previewOperation_.reset();
    previewAt_.reset();
    clearViewFrame();
    updateSceneShown();
    updateCollisionsSection();
    rebuildControls();
    updateStatus();
}

} // namespace ocam::gui
