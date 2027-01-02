// SPDX-FileCopyrightText: OxCAM contributors
// SPDX-License-Identifier: GPL-3.0-or-later
//
// Editor for the selected project item. Every edit is applied through Document::modify, so it
// is undoable; the panel is rebuilt from the project after each change.

#pragma once

#include "ProjectTree.hpp"

#include <ocam/document/Document.hpp>
#include <ocam/document/Generate.hpp>
#include <ocam/document/ModelPlacement.hpp>
#include <ocam/document/Workholding.hpp>
#include <ocam/strategies/Common.hpp>
#include <ocam/tooling/Formulas.hpp>
#include <ocam/toolpath/Toolpath.hpp>
#include <ocam/view/Scene.hpp>

#include <QPoint>
#include <QPointer>
#include <QRect>
#include <QScrollArea>
#include <functional>
#include <map>
#include <memory>
#include <optional>
#include <set>
#include <string>
#include <utility>
#include <vector>

class QDialog;
class QFormLayout;
class QVBoxLayout;
class QPushButton;
class QLabel;
class QListWidget;
class QTabWidget;
class QTableWidget;

namespace ocam::gui {

namespace test {
class PropertyPanelProbe;
}

struct FieldFormula;
class UnitSpinBox;

class PropertyPanel : public QScrollArea {
    Q_OBJECT
    friend class test::PropertyPanelProbe;

public:
    explicit PropertyPanel(QWidget* parent = nullptr);

    void setDocument(document::Document* doc) {
        doc_ = doc;
        newCharacteristic_.reset(); // a project opened has none just added
    }

    /// Supplies the faces and edges currently selected in the 3D view, as references.
    using PickedShapesFn = std::function<std::vector<document::ShapeRef>()>;
    void setPickedShapesProvider(PickedShapesFn fn) { pickedShapes_ = std::move(fn); }

    /// Supplies everything selected in the 3D view, workholding parts included (by part id).
    struct ViewPick {
        Uuid model;
        cad::SubShapeType type = cad::SubShapeType::Face;
        int index = 0;
    };
    using ViewPicksFn = std::function<std::vector<ViewPick>()>;
    void setViewPicksProvider(ViewPicksFn fn) { viewPicks_ = std::move(fn); }

    /// Where a contour's settings open (#149): the 3D view's rectangle, which they open against
    /// the left edge of so the part stays in sight, and the rectangle of the window holding it,
    /// which they stay inside; both in global coordinates.
    struct DialogArea {
        QRect view;
        QRect window;
    };
    using DialogAreaFn = std::function<DialogArea()>;
    void setDialogAreaProvider(DialogAreaFn fn) { dialogArea_ = std::move(fn); }

    /// Keeps what is typed in the field being edited, which is otherwise kept when the field is
    /// left: before a save, which a shortcut (Ctrl+S) starts with the focus still in the field.
    void commitTyping();

    /// Stops picking an operation's geometry (an open contour being picked is finished).
    void stopGeometryPick();
    /// A click on `target` keeps the geometry list's rows selected: one in the list, or in the
    /// settings of one of its contours.
    bool keepsGeometryRows(const QWidget* target) const;
    /// Unselects the rows of the geometry list shown, which takes their highlight off the view.
    void clearGeometryRows();
    /// After a tool is chosen for the operation shown (#182): a hole operation (its Geometry tab
    /// picks holes) with no holes yet shows its Geometry tab and starts picking them, as its
    /// Select button does. Nothing for another operation, or one that has holes.
    void pickHolesAfterToolChoice(const Uuid& operationId);
    /// Finishes the open contour being picked (Enter, or Finish on the pick bar): its edges
    /// become one item of the operation's geometry. Nothing when none is being picked.
    void finishOpenContour();
    /// True while picking a 2D contour's geometry as whole contours (edges come as whole
    /// outlines), or as an open contour (hovering an edge shows what a click on it adds).
    bool pickingOutlines() const;
    /// The edges hovering `edgeIndex` highlights while picking geometry: its closed outline
    /// (outlineOf), or in the Open contour mode the edges a click on it would add to the open
    /// contour ({edgeIndex} alone, and the refusal in the status bar, when it would close it).
    /// `edgeIndex` 0: nothing hovered (a refusal shown goes).
    std::vector<int> hoverOutline(const Uuid& model, int edgeIndex);
    /// The edge indices of the closed outline edge `edgeIndex` belongs to, across the tool axis
    /// of the operation being edited, or around the rotary axis for a wrapped contour
    /// (document::outlineEdges; {edgeIndex} when there is none).
    std::vector<int> outlineOf(const Uuid& model, int edgeIndex) const;
    /// The 3D view's selection changed: finishes an action waiting for a pick.
    /// `individual`: Shift was held (pick one edge, not its whole outline: an open contour of its
    /// own where the operation takes them). `second`: the second click of a double-click, which
    /// finishes an open contour being picked.
    void viewSelectionChanged(bool individual = false, bool second = false);
    /// Stops waiting for a pick.
    void cancelPick();
    bool waitingForPick() const noexcept {
        return pending_.has_value() || wcsPick_.has_value() || alignPick_.has_value();
    }
    /// True while any pick in the view waits: one of waitingForPick's, or an operation's
    /// geometry being picked (pickingChanged says when this changes).
    bool picking() const noexcept { return waitingForPick() || geometryPick_.has_value(); }
    /// True while the pick waiting may land on a stock model, which the view keeps then (#225):
    /// a height or a rotary limit (measured from a picked face or edge of the part or the
    /// stock), or an alignment (a stock model is aligned, or another model with it).
    bool pickTakesStock() const;

    /// What is wrong with an operation's toolpath: why it could not be generated, or its
    /// warnings. Shown in a box at the top of the operation's page.
    struct ToolpathIssues {
        QString error;
        QStringList warnings;
        /// Where the toolpath reaches the fixtures or workholding (DL-0106), in the setup's WCS:
        /// listed with links that take the simulation there (fixtureHitRequested).
        std::vector<toolpath::FixtureHit> fixtureHits;
        /// The toolpath as generated (setup WCS), when it is.
        std::shared_ptr<const toolpath::Toolpath> path;
    };
    using ToolpathIssuesFn = std::function<ToolpathIssues(const Uuid&)>;
    void setToolpathIssuesProvider(ToolpathIssuesFn fn) { toolpathIssues_ = std::move(fn); }
    /// Updates the operation page's box (a toolpath finished generating).
    void refreshToolpathIssues();

    /// Whether an operation of `operationType` lists `tool` in its tool picker: turning
    /// operations turning tools, probing operations probes, a bar pull a puller, the others
    /// milling tools.
    static bool toolSuitsOperation(const std::string& operationType, const tooling::Tool& tool);

    /// Rebuilds the editor for `selection` from the current project.
    void showSelection(const Selection& selection);

signals:
    /// A prompt while an action waits for a pick in the view; empty when it no longer waits.
    /// Also a message about a pick (an error) with none waiting: what waits is pickingChanged's.
    void pickPrompt(const QString& prompt);
    /// A pick in the view started (`on`) or ended (done, cancelled or another item selected):
    /// picking() or pickTakesStock() changed. The view shows the part while it waits (#150).
    void pickingChanged(bool on);
    /// Nothing is to be selected in the view: a pick starts, or rows of the geometry list are
    /// highlighted there.
    void viewSelectionDropped();
    /// Show these faces and edges in the view as what the operation shown holds (its geometry
    /// list), in their own colour, apart from the selection.
    void markShapes(const std::vector<document::ShapeRef>& shapes);
    /// Show how the contours of the operation shown are cut (side and direction, #117); none
    /// for anything else.
    void contourRunsShown(const std::vector<ocam::view::ContourRunMark>& runs);
    /// Picking an operation's geometry starts or stops: each click in the view adds an item to
    /// its list or takes one out. Sent again when what a click takes changes (the pick bar).
    void geometryPickingRequested(bool on);
    /// An open contour is being picked (Enter finishes it) or no longer is.
    void openContourPicking(bool on);
    /// Vertices can be picked in the view (while picking a start point).
    void vertexPickingRequested(bool on);
    /// The setup's workholding parts can be picked in the view (while picking a WCS axis or
    /// origin, which may be on them).
    void workholdingPickingRequested(bool on);
    void editProjectToolsRequested();
    /// Open a sketch in the sketch mode (SketchEditor).
    void editSketchRequested(const ocam::Uuid& sketchId);
    /// The operation's tool picker's "Select from library…": the tool library window opens, its
    /// tool is copied into the project for the operation.
    void libraryToolRequested(const ocam::Uuid& operationId);
    /// The button beside the operation's tool picker: the tool library window opens on the
    /// project's tools, at the operation's tool and cutting preset.
    void editToolRequested(const ocam::Uuid& operationId);
    /// Open the machine library. Emitted after the setup page's Machine list has returned from
    /// its signal: the library's Use for the setup rebuilds the page, the list with it.
    void manageMachinesRequested();
    /// Open the workholding library (to choose a vise for this setup).
    void manageWorkholdingRequested();
    /// Choose this setup's workholding and jaws, and see the project's copies
    /// (WorkholdingSetupDialog).
    void workholdingSetupRequested(const ocam::Uuid& setupId);
    /// Open the turret blocks and centres library; after the list it is chosen from has returned
    /// from its signal, as for manageMachinesRequested.
    void manageFittingsRequested();
    /// Place this setup's work on its machine (SetupPlacementPanel).
    void placeOnMachineRequested(const ocam::Uuid& setupId);
    /// Choose this setup's post and set its options (PostProcessDialog, without posting).
    void postSettingsRequested(const ocam::Uuid& setupId);
    /// A fixture hit of the operation's toolpath was clicked in its page's box: show the
    /// simulation at it (index into the toolpath's fixtureHits).
    void fixtureHitRequested(const ocam::Uuid& operationId, int index);
    /// Set up this setup's turret in its own window (TurretWindow): its stations' blocks and
    /// tools beside the turret preview, `station` chosen.
    void turretWindowRequested(const ocam::Uuid& setupId, int station);
    /// A row of the setup's turret table was chosen: its station number, or a list on its row.
    void turretStationSelected(int station);
    /// The Front and Back limits along the rotary axis to draw in the view (DL-0108): while an
    /// operation that has them shows its Heights tab; empty otherwise.
    void limitRingsShown(const std::vector<ocam::view::LimitRing>& rings);
    /// The operation's heights to draw in the view (#195): while its Heights tab is shown and
    /// no pick waits; empty otherwise.
    void heightPlanesShown(const std::vector<ocam::view::HeightPlane>& planes);
    /// Draw these faces and edges in the view in the selection colour without selecting them
    /// (a height's picked feature, #195, or the rows selected in the geometry list, #665); none
    /// removes them.
    void featureHighlighted(const std::vector<ocam::document::ShapeRef>& shapes);
    /// The inspection measurement being edited, to draw in the view as a dimension (#438):
    /// while the inspection page shows it; empty otherwise.
    void dimensionsShown(const std::vector<ocam::view::Dimension>& dimensions);

public:
    /// The station chosen in the setup's turret table (its row marked), as the turret preview
    /// has it.
    void setTurretStation(int station);
    /// The turret window's panel: a setup shows only its turret's table (blocks and tools on the
    /// stations); the setup page shows a summary and a button that opens that window instead.
    void setTurretOnly(bool on) noexcept { turretOnly_ = on; }

protected:
    /// A combo box of the page showing its entry cut short: its tooltip shows the whole entry.
    bool eventFilter(QObject* watched, QEvent* event) override;
    /// The heights' planes and a chip's highlight show only while the panel does (its dock
    /// closed, they go; opened again, they come back as its tab and picks have them).
    void showEvent(QShowEvent* event) override;
    void hideEvent(QHideEvent* event) override;

private:
    /// Chooses a row of the turret table: marks it and says so (turretStationSelected).
    void selectTurretStation(int station);
    int turretStation_ = 1;
    bool turretOnly_ = false;
    /// The setup page's turret section: what is on the stations, and the button that opens the
    /// turret window.
    void buildTurretSummary(QFormLayout* form, const document::Setup& setup,
                            const machine::Machine& machine);
    QFormLayout* newForm(const QString& title);
    /// A section of the page that folds: its title on a button over rows of its own, below the
    /// page's rows and the sections added before it. It stays open or closed as it was last left
    /// (by `key`, while the program runs), else as `open` says.
    QFormLayout* addSection(const QString& key, const QString& title, bool open);
    /// A group of rows in `form` (a tab's) that folds, drawn as addSection's (#372): its title
    /// on a button over rows of its own. Folded or open as it was last left in any operation
    /// (by `id`, kept for the next session), else open. `tip` on its title, if any.
    QFormLayout* addFoldGroup(QFormLayout* form, const QString& id, const QString& title,
                              const QString& tip = {});
    /// A jaw set as the setup lists it: its name, and the way it goes on when it has more than one
    /// ("HB10A1 (reversed)").
    QString jawEntryName(const document::WorkholdingTemplate& set, const std::string& option) const;
    QVBoxLayout* pageLayout_ = nullptr; ///< The page newForm made, for its sections.
    ToolpathIssuesFn toolpathIssues_;
    QLabel* issuesBox_ = nullptr; ///< The operation page's toolpath error or warnings.
    Uuid issuesOperation_;
    std::map<QString, bool> sectionOpen_;
    /// Tabs under the rows of the page newForm made (its rows so far stay above them): the tabs
    /// of addTab, each a page of its own that scrolls. The tab last chosen for `key` is shown
    /// again (while the program runs), on this page and the next one with the same tabs.
    void addTabs(const QString& key);
    /// A tab of the page's tabs, `tip` on its name; a tab left without rows is not shown.
    QFormLayout* addTab(const QString& key, const QString& title, const QString& tip);
    /// Shows the tabs: drops the empty ones, chooses the one last chosen, and scrolls each as it
    /// was when the page redraws for the same item. Returns rows below the tabs, always shown.
    QFormLayout* finishTabs();
    QPointer<QTabWidget> tabs_;            ///< The page's tabs (addTabs), if it has them.
    QString tabsKey_;                      ///< The key of tabs_.
    std::map<QString, QString> tabChosen_; ///< Tabs' key: the key of the tab last chosen.
    std::map<QString, int> tabScroll_;     ///< Tab key: its scroll position, to restore.
    void buildProject();
    void buildProjectVariables(QFormLayout* form);
    /// Several operations selected (#140): what they are, no editor.
    void buildSeveral(const std::vector<Uuid>& operations);
    void buildFolder(const document::Setup& setup, const document::OperationFolder& folder);
    /// A pattern folder's pattern on its page (#220, DL-0121).
    void buildPattern(QFormLayout* form, const document::Setup& setup,
                      const document::OperationFolder& folder);
    /// Sets a folder's pattern (none: a plain folder), one undo step; refused, with a message,
    /// when the values make no pattern or a picked shape is not one the pattern takes.
    void setFolderPattern(const Uuid& setupId, const Uuid& folderId,
                          const std::optional<document::OperationPattern>& pattern,
                          const std::string& label);
    void buildModel(const document::ModelEntry& model);
    void buildSketch(const document::Sketch& sketch);
    /// The inspection plan's page (DL-0124), in PropertyPanelInspection.cpp.
    void buildInspection();
    /// Waits for a feature of characteristic `id` clicked in the view for its slot `at`, then
    /// for each slot after it its type takes: one Pick, a click per feature (#438).
    void pickInspectionFeature(const Uuid& id, std::size_t at);
    /// The characteristic and the recorded part its tables show selected.
    std::optional<Uuid> inspectionRow_;
    std::optional<Uuid> inspectionPart_;
    /// The characteristic just added, until another one is shown or its tolerance is edited: a
    /// type chosen for it brings that type's starting tolerance (#436). Kept by type, so that an
    /// undone type change is still the tolerance it started with.
    struct NewCharacteristic {
        Uuid id;
        std::map<document::MeasurementType, document::CharacteristicTolerance> started;
    };
    std::optional<NewCharacteristic> newCharacteristic_;
    void buildTool(const tooling::Tool& tool);
    void buildSetup(const document::Setup& setup);
    void buildOperation(const document::Operation& op, const document::Setup& setup);
    void commit(const std::string& label, const std::function<void(document::Project&)>& change);

    document::Document* doc_ = nullptr;
    PickedShapesFn pickedShapes_;
    ViewPicksFn viewPicks_;
    DialogAreaFn dialogArea_;
    /// The contour settings open now (one at a time; not modal, so the view can be turned
    /// while they are up), and the operation they belong to.
    QPointer<QDialog> contourSettings_;
    Uuid contourSettingsOperation_;
    /// Where the user last moved the contour settings to, for this session (#149).
    std::optional<QPoint> contourSettingsPos_;
    /// A face, edge or vertex being picked for a setup's WCS (on the part, a fixture model or the
    /// workholding): one of its axes or its origin; or for one of its stock's axes (DL-0103; on
    /// the part or a fixture model).
    enum class WcsTarget { FirstAxis, ZAxis, Origin, StockFirstAxis, StockZAxis };
    struct WcsPick {
        Uuid setup;
        WcsTarget target = WcsTarget::Origin;
    };
    std::optional<WcsPick> wcsPick_;
    void startWcsPick(const Uuid& setupId, WcsTarget target);
    void stopWcsPick();
    /// Applies a pick in the view to the WCS pick waiting for it; false when it is not on the
    /// part, a fixture or the workholding.
    bool applyWcsPick(const ViewPick& pick);
    /// The model page's placement rows (DL-0096): origin and turns as numbers, turns about the
    /// project axes, and placing it against another model.
    void buildModelPlacement(QFormLayout* form, const document::ModelEntry& model);
    /// The values a generated dovetail blank is made from (DL-0113).
    void buildDovetailBlank(QFormLayout* form, const document::ModelEntry& model);
    /// Aligning a model with another (DL-0096): a face, edge or vertex of the model, then one of
    /// another model, picked in the view.
    struct AlignPick {
        Uuid model;
        std::optional<document::ShapeRef> moving; ///< Picked on `model`.
    };
    std::optional<AlignPick> alignPick_;
    void startAlignPick(const Uuid& modelId);
    void stopAlignPick();
    /// Applies a pick in the view to the alignment waiting for it; false when it is not one it
    /// takes (not on a project model, or on another model before one on this).
    bool applyAlignPick(const ViewPick& pick);
    /// The model page's choices, kept while the page is rebuilt after each change.
    double alignOffset_ = 0.0;
    bool alignFlip_ = false;
    double turnAngle_ = 90.0; ///< [deg]
    struct SideOffset {
        std::optional<Uuid> other;
        int axis = 2;
        document::BoxSide side = document::BoxSide::Max;
        double offset = 0.0;
    };
    SideOffset sideOffset_;
    /// Speeds and feeds of the operation: the preset's values, changed for this operation.
    /// A transfer to the sub-spindle: where Z2 takes the part (ADR-0007).
    void buildTransferPickOff(QFormLayout* form, const document::Operation& op,
                              const document::Setup& setup);
    void buildPresetOverrides(QFormLayout* form, const document::Operation& op,
                              const tooling::CuttingPreset& preset, const tooling::Tool& tool);
    /// A 2D operation's step down, under its "Multiple step downs" when that is on: the preset's
    /// axial depth (ap), changed for this operation.
    /// A G-code insert's page (issue #247): its kind, message, time, G-code or snippet.
    void buildInsert(QFormLayout* form, const document::Operation& op);
    /// Keeps the G-code typed on the insert's page shown (commitTyping); nothing when none is.
    std::function<void()> commitInsertText_;
    void buildStepDown(QFormLayout* form, const document::Operation& op, const tooling::Tool* tool);
    /// The operation's heights (clearance, retract, feed, top, bottom): reference and offset,
    /// and under a height measured from a picked face or edge a chip naming it (#195).
    void buildHeights(QFormLayout* form, const document::Operation& op,
                      const document::Setup& setup);
    /// Under a height row measured from a picked feature: the feature and its Z; hovering or
    /// clicking it highlights the feature, its × clears the pick (#195).
    void buildHeightChip(QFormLayout* form, const document::Operation& op,
                         const document::Setup& setup, const QString& key,
                         document::HeightSetting document::OperationHeights::*field);
    /// The planes (or marks at each hole) of the operation's heights, from their values (#195).
    void buildHeightPlanes(const document::Operation& op, const document::Setup& setup,
                           const document::OperationHeightValues& values);
    /// Under the heights (and the strategy's parameters shown with them): what is wrong with
    /// them, if anything.
    void buildHeightProblems(QFormLayout* form, const document::Operation& op,
                             const document::Setup& setup);
    /// A rotary operation's Front and Back limits along the axis (DL-0108): reference, offset and
    /// Pick as the heights have them, and whether the tool runs out past each or stops at it.
    void buildLimits(QFormLayout* form, const document::Operation& op,
                     const document::Setup& setup);
    /// Shows the limits' rings and the heights' planes while the Heights tab is the one open and
    /// no pick waits, none otherwise; the plane of the row hovered or focused emphasised.
    void showHeightsOverlay();
    /// What the editor of an operation's field `key` needs to take a formula (issue #191), the
    /// keys of document::operationFormulaFields; nullopt when the operation has no such field.
    /// `siblings` are the fields that set the same value: setting the formula removes theirs.
    /// `prepare`, when given, makes a field the operation has not yet (its tool orientation): it
    /// runs on the operation in the edit that sets the formula.
    std::optional<FieldFormula>
    operationFormula(const document::Operation& op, const std::string& key,
                     std::vector<std::string> siblings = {},
                     std::function<void(document::Operation&)> prepare = {});
    /// Lets `box` take the formula of the operation's field `key` (operationFormula).
    void enableOperationFormula(UnitSpinBox* box, const document::Operation& op,
                                const std::string& key, std::vector<std::string> siblings = {},
                                std::function<void(document::Operation&)> prepare = {});
    /// Lets `box` take the formula of the setup's field `key` (DL-0126), one of
    /// document::setupFormulaFields; nothing when the setup has no such field, unless `prepare`
    /// makes it (a turret tool's value the setup does not set yet): it runs on the setup in the
    /// edit that sets the formula.
    void enableSetupFormula(UnitSpinBox* box, const document::Setup& setup, const std::string& key,
                            std::function<void(document::Setup&)> prepare = {});
    /// Lets `box` take the formula of the model's placement field `key` (#345), one of
    /// document::modelFormulaFields.
    void enableModelFormula(UnitSpinBox* box, const document::ModelEntry& model,
                            const std::string& key);
    /// Lets `box` take the formula of project variable `name` (DL-0126).
    void enableVariableFormula(UnitSpinBox* box, const std::string& name);
    /// What the value field of a variable not made yet holds: a number or a formula.
    struct NewVariableValue {
        std::string value;
        std::string formula;
        /// Variables its formula's unknown-variable prompt made (name, value), made with it.
        std::vector<std::pair<std::string, std::string>> variables;
    };
    UnitSpinBox* newVariableValue(QTableWidget* table, int row,
                                  std::shared_ptr<NewVariableValue> pending);
    /// What a field needs to take a formula: its formula and problem, the variables of its scope
    /// for the '#' list, and `put`, which sets the formula in the project being changed (or
    /// removes it, nullopt), false when the field is gone.
    FieldFormula
    formulaField(const std::string& key, const std::string* formula, const QString& problem,
                 std::function<std::vector<tooling::FormulaVariable>()> variables,
                 std::function<bool(document::Project&, const std::optional<std::string>&)> put);
    /// commit, as a field's formula makes its edit.
    std::function<void(const std::string&, const std::function<void(document::Project&)>&)>
    formulaCommit();
    std::vector<view::LimitRing> limitRings_; ///< Of the operation shown (buildLimits).
    /// Of the operation shown (buildHeightPlanes), and the height row each one is ("clearance").
    std::vector<std::pair<QString, view::HeightPlane>> heightPlanes_;
    /// The planes of the operation shown come partly from its toolpath (a lathe's spindle
    /// drilling): they are built again when its toolpath is (refreshToolpathIssues).
    bool heightsFromToolpath_ = false;
    QString heightHovered_; ///< The height row under the mouse ("clearance"), if any.
    QString heightFocused_; ///< The height row with the focus, if any.
    /// The height row whose picked feature a click on its chip highlights, while it does.
    QString chipPinned_;
    /// The feature a chip highlights now (hovered or pinned), as the view was told.
    std::vector<document::ShapeRef> chipHighlight_;
    void setChipHighlight(const std::vector<document::ShapeRef>& shapes);
    QPointer<QListWidget> geometryList_; ///< The geometry list of the page shown, if it has one.
    /// The faces and edges of the rows selected in it, highlighted in the view while they are
    /// (#665): the page built again for the same operation selects those rows again.
    std::vector<document::ShapeRef> geometryRows_;
    void setGeometryRows(const std::vector<document::ShapeRef>& shapes);
    void showHighlights(); ///< Tells the view what to highlight: the chip's and the rows'.
    /// The measurement the inspection page draws in the view, as the view was told.
    std::vector<view::Dimension> dimensions_;
    void setDimensions(const std::vector<view::Dimension>& dimensions);
    /// Work coordinate system rows of the setup page.
    void buildWcs(QFormLayout* form, const document::Setup& setup);
    /// The setup's post processor (DL-0039): the machine's, a built-in, one the project carries,
    /// one from the user's post library or a post file; and its program options.
    void buildPost(QFormLayout* form, const document::Setup& setup,
                   const machine::Machine& machine);
    /// The per-operation options of the setup's post on the operation page.
    void buildPostOptions(QFormLayout* form, const document::Operation& op,
                          const document::Setup& setup);
    /// The box around the setup's stock now and the part's box (the project origin without a
    /// model), both along the WCS axes; nullopt when it cannot be resolved.
    std::optional<std::pair<geom3d::Aabb3, geom3d::Aabb3>> sizedBox(const Uuid& setupId) const;
    /// The setup's stock now as fixed stock of `kind` where it is (DL-0038): a box by size, a
    /// cylinder or tube by diameter and length along the nearest WCS axis (a box's corners
    /// inside it), positioned from the sides the stock had (across a bar's axis: from the
    /// centre); nullopt when it cannot be resolved.
    std::optional<document::Stock> fixedStock(const Uuid& setupId, document::StockKind kind) const;
    /// The stock rows of the setup page (DL-0038): shape, size and the fields they use.
    void buildStock(QFormLayout* form, const document::Setup& setup);
    /// The stock's axes on the part (DL-0103): the part's own or from picks. Mill setups.
    void buildStockAxes(QFormLayout* form, const document::Setup& setup);
    using StockEdit =
        std::function<void(const std::string& label, std::function<void(document::Stock&)>)>;
    /// The position rows of box, cylinder and tube stock (DL-0038): per WCS axis the position
    /// places it on, its reference (centre or a side) and offset; a shift of an earlier file
    /// while it is not 0.
    void buildStockPosition(QFormLayout* form, const document::Setup& setup,
                            const document::Stock& shown, const StockEdit& edit);
    /// A lathe with a layout: what is in the turret and where the work sits (DL-0067).
    void buildTurret(QFormLayout* form, const document::Setup& setup,
                     const machine::Machine& machine);
    /// Workholding rows of the setup page: the vise, its jaws and where the stock sits in it.
    void buildLatheSupports(QFormLayout* form, const document::Setup& setup);
    void buildWorkholding(QFormLayout* form, const document::Setup& setup);
    /// A row naming what holds the stock (or its jaws), with Set up... (WorkholdingSetupDialog).
    QWidget* setUpRow(const QString& name, const QString& objectName, const Uuid& setupId);
    /// Says the setup's workholding and fixtures are kept from `source` (DL-0101).
    QLabel* linkedNote(const document::Setup& source);
    /// An action that needs a picked face or edge (a "Z ⟂ face" button): run on the next pick
    /// in the view, never on what was selected there before (#437).
    struct PendingPick {
        QString id;                            ///< The button that started it.
        std::optional<cad::SubShapeType> type; ///< nullopt: a face or an edge.
        std::function<void(const document::ShapeRef&)> apply;
    };
    std::optional<PendingPick> pending_;
    /// The operation whose geometry is being picked: each click in the view adds an item to its
    /// list or takes one out, and leaves nothing selected.
    std::optional<Uuid> geometryPick_;
    /// Starts picking operation `id`'s geometry, as its Geometry tab's Select button does: the
    /// view's selection goes (it is not added, #437), and each click adds or removes an item.
    void startGeometryPick(const Uuid& id);
    /// What pickingChanged last said; updatePicking sends it again when picking() differs, or
    /// pickTakesStock() does while a pick waits.
    bool pickingSent_ = false;
    bool pickTakesStockSent_ = false;
    void updatePicking();
    /// What a click takes while picking an operation's geometry: the pick bar's choice (#112).
    /// Contour: an edge's whole outline (Shift: that edge alone, as an open contour), or a face.
    enum class PickMode { Contour, OpenContour };
    PickMode pickMode_ = PickMode::Contour;
    /// The pick bar's choices for `op`, in its order; none: the operation has no bar.
    static std::vector<PickMode> pickModes(const document::Operation& op);
    /// The status bar shows why the edge hovered cannot join the open contour (hoverOutline).
    bool hoverRefused_ = false;
    /// The edge (model, index) the status bar speaks of, from a click on it or a hover's
    /// refusal: hovering it again leaves the status bar as it is.
    std::optional<std::pair<Uuid, int>> promptEdge_;
    /// The open contour being picked: edges that join end to end, in order from one end.
    std::vector<document::ShapeRef> openChain_;
    /// The status bar's prompt while picking in `mode`.
    QString pickPromptFor(PickMode mode) const;
    /// Sets openChain_ and shows it (marks, the pick bar, Enter).
    void setOpenChain(std::vector<document::ShapeRef> chain);
    /// One click on `ref` while picking in PickMode::OpenContour: joins it to the open contour,
    /// takes it off an end, takes out the item of the list that holds it, or refuses it.
    void openContourClick(const document::Operation& op, const document::Setup& setup,
                          const document::ShapeRef& ref);
    /// `ref` joined to the open contour being picked, by the shortest run of edges when it does
    /// not touch an end (#212): document::joinOpenContour, refused (Closes) when the contour it
    /// makes would close.
    document::OpenContourJoin joinOpenChain(const document::Operation& op,
                                            const document::Setup& setup,
                                            const document::ShapeRef& ref) const;
    /// Why joinOpenChain refused an edge, for the status bar.
    QString openChainRefusal(const document::OpenContourJoin& join) const;
    /// Shows the geometry of the operation shown in the view (markShapes) and how its contours
    /// are cut (contourRunsShown); none for anything else.
    void showGeometryMarks();
    /// What one click on `ref` takes for `op`: a contour's or chamfer's edge its whole outline
    /// across the tool axis or, wrapped, around the rotary axis (unless `individual`, Shift),
    /// anything else itself.
    std::vector<document::ShapeRef> clickedItem(const document::Operation& op,
                                                const document::Setup& setup,
                                                const document::ShapeRef& ref,
                                                bool individual) const;
    /// The geometry list of the operation page (rows select the faces in the view).
    void buildGeometry(QFormLayout* form, const document::Operation& op,
                       strategies::GeometryUse use, const document::Setup& setup);
    /// Opens the settings of one contour row (`members`, its geometry items in operation `id`):
    /// its side, and for an open contour how far it is extended (#117). OK commits them. Not
    /// modal; they open against the 3D view's left edge or where the user last moved them (#149).
    void openContourSettings(const Uuid& id, const std::vector<int>& members,
                             document::GeometrySide natural, bool open,
                             const document::ShapeRef& ref, const QString& name);
    /// How picking holes works in a hole operation's Geometry tab: "Select all holes of the same
    /// size" and "Only on the same Z level". Not stored on the operation (#19): what is stored is
    /// the holes they add.
    bool sameSizeHoles_ = false;
    bool sameZHoles_ = false;
    /// `refs`, and with "Select all holes of the same size" every hole of the size of each face
    /// in it that `before` does not have (a face just picked).
    std::vector<document::ShapeRef>
    withSameSizeHoles(const document::Operation& op, const document::Setup& setup,
                      std::vector<document::ShapeRef> refs,
                      const std::vector<document::ShapeRef>& before) const;
    /// Whether the operation can use this face or edge: faces for most, faces or edges for
    /// contours, edges across the tool axis for chamfers (no vertical edges).
    bool accepts(const document::Operation& op, const document::Setup& setup,
                 const document::ShapeRef& ref) const;
    /// The contour's start point: automatic, or a picked vertex or vertical edge.
    void buildStartPoint(QFormLayout* form, const document::Operation& op);
    /// The operation's tool orientation (3+2): its tool axis, origin and work offset, and the
    /// rotary positions the setup's machine indexes to.
    void buildOrientation(QFormLayout* form, const document::Operation& op,
                          const document::Setup& setup);
    void withPick(const QString& id, std::optional<cad::SubShapeType> type, const QString& prompt,
                  std::function<void(const document::ShapeRef&)> apply);
    void refreshLater();
    /// A checkable button shown pressed while its pick is pending.
    QPushButton* pickButton(const QString& id, const QString& text);
    /// The picked shapes of one kind.
    std::vector<document::ShapeRef> picked(cad::SubShapeType type) const;
    /// Lets the current page shrink to the dock's width (no horizontal scrolling).
    void compactPage();
    Selection selection_;
    LengthUnit unit_ = LengthUnit::Millimeter; ///< The project's display unit.
};

} // namespace ocam::gui
