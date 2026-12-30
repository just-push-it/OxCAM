// SPDX-FileCopyrightText: OxCAM contributors
// SPDX-License-Identifier: GPL-3.0-or-later
//
// Probes: what the GUI checks read and do in the application's windows that the application
// itself never needs. Each probe is a friend of its class (one line in the class), wraps an
// object of it and works on its members, so none of this is in oxcam-gui.

#pragma once

#include "AppUpdate.hpp"
#include "UpdateCheck.hpp"
#include "UpdateSystem.hpp"

#include <ocam/cad/SubShape.hpp>
#include <ocam/document/Document.hpp>
#include <ocam/document/Sketch.hpp>
#include <ocam/document/SoftJaws.hpp>
#include <ocam/document/Workholding.hpp>
#include <ocam/foundation/Json.hpp>
#include <ocam/foundation/Math.hpp>
#include <ocam/foundation/Uuid.hpp>
#include <ocam/machine/Model.hpp>
#include <ocam/toolpath/Toolpath.hpp>
#include <ocam/view/Scene.hpp>

#include <QImage>
#include <QPoint>
#include <QSize>
#include <QString>
#include <QStringList>
#include <cstdint>
#include <filesystem>
#include <functional>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <vector>

class QComboBox;
class QDialog;
class QDoubleSpinBox;
class QLineEdit;
class QMenu;
class QMessageBox;
class QPushButton;
class QTableWidget;
class QTimer;
class QToolButton;
class QTreeWidgetItem;
class QWidget;

namespace ocam::view::test {

/// What the 3D scene draws, for the probes of the views that show one.
class SceneProbe {
public:
    explicit SceneProbe(const Scene& scene) : s_(scene) {}
    std::vector<LimitRing> limitRings() const { return s_.limitRings_; }
    /// The heights it was given to draw (#195), and how many of their presentations (outlines
    /// and labels) the view displays now.
    std::vector<HeightPlane> heightPlanes() const { return s_.heightPlanes_; }
    std::size_t heightPresentationsDisplayed() const;
    /// The measurements it was given to draw as dimensions (#438), and the OCCT dimensions it
    /// displays now, by kind ("length", "diameter", "radius", "angle").
    std::vector<Dimension> dimensions() const { return s_.dimensions_; }
    std::vector<std::string> dimensionsDisplayed() const;
    /// How many faces and edges it highlights without selecting them (setHighlightedShapes).
    std::size_t highlightedShapes() const;
    /// Whether the stock overlay is drawn now as its outline only (no fill).
    bool stockOutlined() const;

private:
    const Scene& s_;
};

} // namespace ocam::view::test

namespace ocam::cad {
class Model;
}

namespace ocam::gui {

class AgentLink;

class MachineLibraryDialog;
class MachinePartsImportDialog;
class MainWindow;
class OcctView;
class PostEditor;
class PostsDialog;
class LatheFittingsDialog;
class ProjectTree;
class PropertyPanel;
struct Selection;
class SetupPlacementPanel;
class SetupSheetsDialog;
class SimulationPanel;
class SketchEditor;
class ImportReportDialog;
class CuttingPresetDialog;
class ToolLibraryDialog;
class ToolProfileView;
class TurretPreview;
class UnitSpinBox;
class WorkholdingLibraryDialog;
class WorkholdingSetupDialog;
class WorkholdingWizard;

namespace test {

/// The widget as shown, with `view`'s 3D image drawn in where it sits (grab() leaves it out).
QImage grabWithView(QWidget& widget, OcctView& view);

/// Where the libraries are kept: the settings keys the application reads ("workholdingLibrary-
/// Folder", "fittingLibraryFolder"); an empty folder removes the key.
void setLibraryFolder(const QString& key, const QString& folder);

class OcctViewProbe {
public:
    explicit OcctViewProbe(OcctView& view) : v_(view) {}

    /// Where a point of the view frame shows in the widget (pixels).
    QPoint widgetPoint(const Vec3& point);
    /// The camera's direction (from the eye) and up, in the view frame; the names on the view
    /// cube's triad along the world's right, back and up ("Z X Y" on a horizontal lathe).
    Vec3 viewDirection() const;
    Vec3 viewUp() const;
    /// Where the camera looks at and its scale (the zoom), in the view frame; setting them pans
    /// and zooms as the mouse does.
    Vec3 viewCentre() const;
    double viewScale() const;
    /// The camera's aspect (width over height), and whether an animated turn is under way.
    double cameraAspect() const;
    bool turning() const;
    /// The timer of the one more redraw after a resize (#584).
    QTimer& redrawAfterResize();
    void setViewCentreAndScale(const Vec3& centre, double scale);
    QString cubeAxes() const;
    /// How the view cube stands in the view frame: its right, back and top as columns.
    Mat3 cubeAxesInView() const;
    /// Renders the current view into an image file (PNG on Windows; PPM everywhere).
    bool dumpImage(const QString& path);
    /// Whether the view draws into the window it has now: false once Qt gave the widget another
    /// native window (its top-level window closed and shown again), which it never follows.
    bool drawsIntoItsWindow() const;
    /// Picks at a widget position as a click would and returns what was selected (empty when
    /// nothing). `toggle`: adds to the selection or takes out of it instead of replacing it.
    QString pickAt(const QPoint& position, bool toggle = false);
    /// How many faces and edges the view draws as the shown operation's geometry (in their own
    /// colour, apart from the selection).
    std::size_t markedShapes() const;
    /// How many faces and edges the view highlights without selecting them (a height's picked
    /// feature, #195).
    std::size_t highlightedShapes() const;
    /// The heights the view was given to draw (#195), and how many of their presentations it
    /// displays now.
    std::vector<view::HeightPlane> heightPlanes() const;
    std::size_t heightPresentationsDisplayed() const;
    /// The inspection measurement the view was given to draw as a dimension (#438), and the
    /// dimensions it displays now, by kind ("length", "diameter", "radius", "angle").
    std::vector<view::Dimension> dimensions() const;
    std::vector<std::string> dimensionsDisplayed() const;
    /// What the scene draws now (the 3D view's); nullopt before the view has a scene.
    std::optional<std::vector<view::LimitRing>> limitRings() const;
    /// How many contour runs the view draws (the side and direction of each contour, #117).
    std::size_t contourRuns() const;
    /// The runs the view was given to draw.
    std::vector<view::ContourRunMark> contourRunMarks() const;
    /// Makes the next selectionChanged read as a click with Shift held and/or as the second
    /// click of a double-click (as the mouse would have it).
    void setLastClick(bool shift, bool second);
    /// Moves the cursor to `position` (widget pixels) and returns how many edges the outline
    /// hover highlights besides the one under the cursor.
    int hoverAt(const QPoint& position);
    bool simulationShown() const;
    /// The machine scene shows its drag handle.
    bool handleShown() const;
    /// Finds a part of the drag handle around `centre` (widget pixels) that turns (`turn`) or
    /// moves the work and drags it with the mouse, as a user would, `steps` moves of `stride`
    /// pixels. False when no such part shows.
    bool dragHandleWithMouse(const QPoint& centre, bool turn, int steps = 12, int stride = 6);
    /// Whether the view shows a model, and shows it as a setup's stock (a stock model).
    bool showsModel(const Uuid& id) const;
    bool showsAsStock(const Uuid& id) const;
    /// Whether a shown model is drawn now (not hidden, as hidden stock is: View > Show Stock).
    bool drawsModel(const Uuid& id) const;
    /// How many floors a model is drawn with as a vise's jaw; -1 when it is not drawn as one.
    int jawFloors(const Uuid& id) const;
    /// Whether the stock overlay (a box, cylinder or hex stock) is drawn now.
    bool drawsStockOverlay() const;
    /// Whether it is drawn as its outline only (no fill), as while a pick waits with View > Stock
    /// Outline While Picking on (#225).
    bool drawsStockOutline() const;
    /// How many toolpaths the view draws now (each with its marks), hidden ones not counted.
    int toolpathsDrawn() const;

    /// The orbit (#254). The up a left drag keeps (view frame).
    Vec3 orbitUp() const;
    /// The left button pressed at, the mouse moved to and the button let go at a widget position,
    /// as the mouse does, each drawn before it returns.
    void pressLeft(const QPoint& position);
    void moveLeft(const QPoint& position);
    void releaseLeft(const QPoint& position);
    /// The centre of the last orbit (view frame).
    Vec3 orbitCentre() const;
    /// Where the marker of the orbit's centre shows, if it shows.
    std::optional<Vec3> orbitMarker() const;
    /// The point of a model or machine part's surface under a widget position, as a click picks
    /// it; nullopt over nothing that can be picked.
    std::optional<Vec3> surfacePoint(const QPoint& position);
    /// The box round what the view shows (its lowest and highest corner), if it shows anything.
    std::optional<std::pair<Vec3, Vec3>> shownBox() const;
    /// The line of sight through a widget position: a point on it and its direction.
    std::pair<Vec3, Vec3> sightLine(const QPoint& position);

private:
    OcctView& v_;
};

class MainWindowProbe {
public:
    explicit MainWindowProbe(MainWindow& window) : w_(window) {}

    OcctView* view() const;
    ProjectTree* tree() const;
    /// The open document.
    const document::Document* document() const;
    /// True while toolpaths are being generated or queued.
    bool toolpathsBusy() const;
    /// The operation whose toolpath is being generated, if one is.
    std::optional<Uuid> generatingOperation() const;
    /// Tells one generation job from the next while it runs (the same operation started again
    /// is another), or nullptr when none runs. Compare only with the previous value.
    const void* generatingJob() const;
    /// The operation's generated toolpath as the window shows it (setup WCS), or nullptr.
    std::shared_ptr<const toolpath::Toolpath> toolpath(const Uuid& operationId) const;
    /// The operation's state in the project tree (ProjectTree::OperationState as an int).
    int operationState(const Uuid& operationId) const;
    bool simulationBusy() const;
    SimulationPanel* simulationPanel() const;
    /// True in simulation mode: the program locked while the simulation dock shows.
    bool simulationMode() const;
    /// Selects the first or last setup, or an operation of the first setup (0-based, clamped),
    /// in the project tree.
    void selectFirstSetup();
    void selectLastSetup();
    void selectOperation(int index);
    /// Selects a setup or an operation (of any setup) by its id in the project tree.
    void selectSetup(const Uuid& id);
    /// Regenerates the setup's toolpaths, as its right-click menu does.
    void regenerateToolpaths(const Uuid& setupId);
    void selectOperationById(const Uuid& id);
    /// Adds a G-code insert of `snippet` to the current setup, as Insert in the snippet picker
    /// does (issue #247).
    void insertSnippet(const document::Snippet& snippet);
    /// Fills `menu` as a right-click on the project tree's selection does (#194); its actions
    /// do what the menu's do. False when there is no menu.
    bool contextMenu(QMenu& menu, const Selection& selection);
    /// Fills `menu` as a right-click on the project tree's group `group` ("tools", "setups", …)
    /// does. False when there is no menu.
    bool groupMenu(QMenu& menu, const QString& group);
    /// The Properties dock's page.
    PropertyPanel* propertyPanel() const;
    /// Selects the project in the project tree (its page shows).
    void selectProject();
    /// Selects a model in the project tree (its page shows).
    void selectModel(const Uuid& id);
    /// Imports a STEP file as the menu does, in the background, and returns when it is done
    /// (or after two minutes): whether it succeeded.
    bool importInBackground(const QString& path);
    /// The dialogs of Place on machine and Set up workholding, shown (not modal); OK commits
    /// what they hold, as it does from the menus. nullptr when the setup cannot have one.
    SetupPlacementPanel* placeOnMachine(std::optional<Uuid> setupId = std::nullopt);
    WorkholdingSetupDialog* setUpWorkholding(std::optional<Uuid> setupId = std::nullopt);
    /// Opens the tool library to choose a tool for the operation, as its tool picker's Select
    /// from library does; returns when the window closes.
    void chooseLibraryTool(const Uuid& operationId);
    /// Whether the window holds its project's lock file (ADR-0010 section 3).
    bool holdsLock() const;
    /// Puts a new, unsaved document in the window, as File > New does without asking.
    void newDocument();
    /// The window's link to AI agents.
    AgentLink& agentLink() const;
    /// Whom updates are checked against, and what installs them (AppUpdate).
    void setUpdates(std::optional<UpdateIdentity> identity, UpdateSystem system);
    /// What Help > Check for Updates does with a newer release.
    void offerRelease(const UpdateCheck::Release& release);
    /// Simulation mode on or off, as opening and closing the simulation sets it.
    void setSimulationMode(bool on);
    /// Renames the first operation of the first setup as the user's own undo step.
    void renameFirstOperation(const std::string& name);
    /// Changes the project as one undo step of the user's.
    void modify(const std::string& label, const std::function<void(document::Project&)>& change);
    /// Saves the project to `path`, which it is then open as.
    void saveAs(const std::filesystem::path& path);
    /// Saves the project to the file it is open as, as File > Save (Ctrl+S) does.
    bool save();
    /// Edit > Undo and Edit > Redo.
    void undo();
    void redo();
    /// Libraries > Posts as the menu opens it, but shown without waiting (not modal); deleted
    /// with the window or when closed.
    PostsDialog* openPosts();
    /// Setup > New Sketch: the sketch mode's editor, or nullptr when none opened.
    SketchEditor* newSketch();

private:
    MainWindow& w_;
};

/// Makes this process look like the Microsoft Store's copy, while it lives.
class UpdateCheckProbe {
public:
    explicit UpdateCheckProbe(const QString& storePage)
        : before_(std::exchange(UpdateCheck::storePageOfThisCopy(), storePage)) {}
    ~UpdateCheckProbe() { UpdateCheck::storePageOfThisCopy() = before_; }
    UpdateCheckProbe(const UpdateCheckProbe&) = delete;
    UpdateCheckProbe& operator=(const UpdateCheckProbe&) = delete;

private:
    QString before_;
};

/// The sketch mode, driven in sketch coordinates as the canvas passes the mouse on.
class SketchEditorProbe {
public:
    explicit SketchEditorProbe(SketchEditor& editor) : e_(editor) {}

    /// Chooses a tool ("select", "point", "line", "rectangle", "circle", "arc") and clicks
    /// these points with it; then back to Select.
    void draw(const std::string& tool, const std::vector<Vec2>& clicks);
    /// A click with the Select tool (shift adds to the selection).
    void click(const Vec2& at, bool shift = false);
    /// Drags with the Select tool from a point to another.
    void drag(const Vec2& from, const Vec2& to);
    void relation(sketch::ConstraintKind kind);
    /// A dimension of the selection, of the kind that fits it (or `kind`), with this value.
    void dimension(double value, std::optional<sketch::ConstraintKind> kind = std::nullopt);
    void undo();
    void redo();
    const document::Sketch& sketch() const;
    const document::SketchStatus& status() const;
    QString statusText() const;
    /// Finish Sketch (`apply`) or Cancel.
    void finish(bool apply);

private:
    SketchEditor& e_;
};

class ProjectTreeProbe {
public:
    explicit ProjectTreeProbe(ProjectTree& tree) : t_(tree) {}

    /// Where a setup's line shows (viewport pixels, on its name), scrolled into view; nullopt
    /// when the tree has no line for it.
    std::optional<QPoint> setupPoint(const Uuid& id);
    /// Whether a setup's line is expanded.
    bool setupExpanded(const Uuid& id) const;
    /// The lines of the Tools group ("T1  Flat drill"), top to bottom, found from one of its
    /// tools; empty when the tree has no line for that tool.
    QStringList toolLines(const Uuid& anyTool) const;
    /// Where an item's line shows (viewport pixels, on its name), scrolled into view; nullopt
    /// when the tree has no line for it.
    std::optional<QPoint> itemPoint(int kind, const Uuid& id);
    /// The middle of the eye on a model's line (#570), scrolled into view.
    std::optional<QPoint> eyePoint(const Uuid& model);
    /// A left click, and a double-click (its press, release, double-click and release), at a
    /// viewport point, as the mouse sends them; the click with keys held (Ctrl, Shift).
    void click(const QPoint& point, Qt::KeyboardModifiers modifiers = Qt::NoModifier);
    void doubleClick(const QPoint& point);
    /// Drops what is selected at a viewport point, above (0) or below (1) the line there, or on
    /// it (2), as a drag ending there does: false where the tree takes no drop (it shows no
    /// drop indicator there), else the move is asked for (#140).
    bool dropAt(const QPoint& point, int where);
    /// The in-process stock state an operation's line shows (ProjectTree::StockState as an int,
    /// as its icon was last drawn), or -1 when the tree has no line for it (#251).
    int stockState(const Uuid& operation) const;
    /// Whether an operation's line is taken for a G-code insert (it then shows the insert's icon
    /// while it has no problem).
    bool readsAsInsert(const Uuid& operation) const;
    /// The text and tooltip of an item's line (kind as Selection::Kind), empty when the tree has
    /// no line for it.
    QString itemText(int kind, const Uuid& id) const;
    QString itemToolTip(int kind, const Uuid& id) const;
    /// The editor of an item's name open in its line (#322), or nullptr.
    QLineEdit* nameEditor(int kind, const Uuid& id) const;

private:
    ProjectTree& t_;
};

/// AI agents attached to a window (ADR-0010 section 5).
class AgentLinkProbe {
public:
    explicit AgentLinkProbe(AgentLink& link) : l_(link) {}

    /// The question to the user while it shows, else nullptr.
    QMessageBox* question() const;
    /// Answers it as the user's click on Allow or Don't Allow does.
    void answer(bool allow);
    /// Agents connected, and sessions still stopping after their agent went away.
    int connected() const;
    int closing() const;
    bool listening() const;
    bool indicatorShown() const;
    QString indicatorText() const;
    /// The indicator's Disconnect button, clicked.
    void clickDisconnect();
    /// The question's text (what it says of who connected), its default and escape buttons'
    /// roles.
    QString questionText() const;
    bool defaultIsDontAllow() const;
    bool escapeIsDontAllow() const;
    /// How long tool calls wait for the user's answer.
    void setPromptWait(int ms);
    /// The native handle of the first agent's connection (a socket, or the pipe's HANDLE).
    qintptr firstConnection() const;
    /// The endpoint's name.
    std::string endpointName() const;

private:
    AgentLink& l_;
};

class MachineLibraryDialogProbe {
public:
    explicit MachineLibraryDialogProbe(MachineLibraryDialog& dialog) : d_(dialog) {}

    /// The dialog as shown, with the 3D preview drawn in.
    QImage snapshot();
    /// Puts a machine axis of the preview at `value` (mm or degrees).
    void jogPreview(const std::string& axis, double value);
    /// Scrolls the editor to the machine model, or to the axes.
    void showModelSection();
    void showAxesSection();
    /// Selects a part or component row by name; the selected part's name; clicks the preview
    /// and returns the part selected.
    void selectPartByName(const std::string& name);
    std::string selectedPartName() const;
    std::string pickPreview(const QPoint& position);
    /// Picks rotary axis `axis` on a round face at `point` (model frame at machine zero) by
    /// clicking where it shows in the preview; returns the result line shown.
    std::string pickAxisAt(const std::string& axis, const Vec3& point);
    /// Picks the spindle gauge point on a round face of the spindle at `round` and the seat face
    /// at `seat` (seen from below), both in the model frame at machine zero.
    std::string pickGaugeAt(const Vec3& round, const Vec3& seat);
    /// The preview's size in its own pixels (for pickPreview).
    QSize previewSize() const;
    /// Chooses how the machine stands as a user would (the Up and Front lists' texts, such as
    /// "+Y" and "+Z"), and says how the preview stands: which way is up in it and the machine
    /// axes the view cube's triad names along the world's right, back and up.
    void chooseStanding(const QString& up, const QString& front);
    std::string standingReport();
    /// Chooses the unit ("mm" or "in") as a user would, then the other one and back, and says
    /// whether the machine edited stayed the same through the switches and what the fields
    /// show: the X axis's travel, the rapid rate, the gauge point and the mesh tolerance.
    std::string chooseUnit(const QString& unit);
    /// Unticks rotary axis `axis`'s Continuous as a user would, then ticks it again, and says
    /// after each what its Min and Max cells show (and whether they can be edited) and whether
    /// the machine edited has it continuous (#328).
    std::string toggleContinuous(const QString& axis);
    /// Adds an axis with the Add axis button and names it `axis` as a user would, chooses inches
    /// and says what its Min and Max cells show, whether its Continuous box can be ticked and
    /// the limits of the machine edited (#461).
    std::string addAxisInInches(const QString& axis);

private:
    MachineLibraryDialog& d_;
};

class LatheFittingsDialogProbe {
public:
    explicit LatheFittingsDialogProbe(LatheFittingsDialog& dialog) : d_(dialog) {}

    QImage snapshot();

private:
    LatheFittingsDialog& d_;
};

class WorkholdingLibraryDialogProbe {
public:
    explicit WorkholdingLibraryDialogProbe(WorkholdingLibraryDialog& dialog) : d_(dialog) {}

    /// The dialog as shown, with the 3D preview drawn in.
    QImage snapshot();
    /// A new template from solid parts (as the import would give them).
    void newFromParts(const std::string& name, std::vector<document::SolidPart> parts);
    /// Closes the jaws on a trial stock in the preview (nullopt: the slider again).
    void setTrialStock(const std::optional<Vec3>& size);
    /// Picks a datum on a part's face, edge or vertex as a click in the preview would, returning
    /// its name.
    std::string pickDatum(const std::string& partName, cad::SubShapeType type, int index);
    /// Moves a member in the preview.
    void jog(const std::string& member, double travel);
    /// The library's list, one line per row: "Chuck" or "Chuck > Jaw set".
    QStringList listRows() const;
    /// The row highlighted in it, written the same way (empty: none).
    QString selectedRow() const;
    /// Clicks a row; false when there is none such.
    bool clickRow(const QString& row);
    /// Types a name in the editor.
    void rename(const QString& name);
    /// The text of the issues shown.
    QString issuesText() const;
    /// Picks up on a part's face or edge as a click with Pick... would (a direction off the
    /// model's axes is snapped to the nearest, as when the user says No), returning the note
    /// shown; the warning shown when it disagrees with the jaw tops (empty: none).
    QString pickUp(const std::string& partName, cad::SubShapeType type, int index);
    QString upWarningText() const;
    /// Chooses the kind of workholding, as its list does.
    void setType(document::FixtureType type);
    /// The note beside the kind (it asks for one while none is chosen).
    QString typeNote() const;
    /// The titles of the kind's sections that are shown, in their order.
    QStringList shownSections() const;
    /// The names of the datum rows shown under "What holds the stock".
    QStringList roleLabels() const;
    /// Presses the Pick of the datum row called `label`, then clicks a part's face, edge or
    /// vertex in the preview; the note shown.
    QString pickRole(const QString& label, const std::string& partName, cad::SubShapeType type,
                     int index);
    /// With Pick pins on, clicks a part's face; the note shown.
    QString pickPin(const std::string& partName, cad::SubShapeType type, int index);
    /// "Read from the model: ..." under the datum rows, and "Stock is cut to ...".
    QString asReadText() const;
    QString resultText() const;
    /// The tables of all members and holdings, and the opening beside its slider.
    QTableWidget* membersTable() const;
    QTableWidget* holdingsTable() const;
    QString openingText() const;
    /// Whether the vise's own Grip depth field is shown, and whether Save can be pressed.
    bool gripDepthShown() const;
    bool canSave() const;
    /// Leaves the changes unsaved, with nothing asked on closing.
    void discard();

private:
    WorkholdingLibraryDialog& d_;
};

class WorkholdingWizardProbe {
public:
    explicit WorkholdingWizardProbe(WorkholdingWizard& wizard) : d_(wizard) {}

    /// Clicks a part (on a parts question) or one of its faces or edges (on a pick question).
    bool clickPart(const std::string& partName);
    bool clickShape(const std::string& partName, cad::SubShapeType type, int index);
    /// Removes a part, or merges parts into the first one's place (named after them).
    bool removePart(const std::string& partName);
    bool mergeParts(const std::vector<std::string>& partNames);
    std::vector<std::string> partNames() const;
    const cad::Model* partModel(const std::string& partName) const;
    /// Closes the jaws on a trial stock of this size on the last page (nullopt: the slider).
    void setTrialStock(const std::optional<Vec3>& size);
    QString stepTitle() const;
    QString problemText() const;
    /// Fields of the last page, and the opening beside its slider.
    QDoubleSpinBox* largestOpening() const;
    QDoubleSpinBox* gripDepth() const;
    QDoubleSpinBox* tenonDepth() const;
    QString openingText() const;
    /// The dialog with its 3D view drawn in.
    QImage snapshot();

private:
    WorkholdingWizard& d_;
};

class WorkholdingSetupDialogProbe {
public:
    explicit WorkholdingSetupDialogProbe(WorkholdingSetupDialog& dialog) : d_(dialog) {}

    /// The rows of each list (name, then what it says of it, " | " between).
    QStringList holdingRows() const;
    QStringList jawRows() const;
    QStringList copyRows() const;
    /// Chooses a row by its name; false when there is none.
    bool chooseHolding(const QString& name);
    bool chooseJaws(const QString& name);
    /// What is said under the view.
    QString problemText() const;
    /// The dialog with its 3D view drawn in.
    QImage snapshot();
    /// Its 3D view.
    OcctView& preview();
    /// The face shown as the soft jaw stop that was refused.
    std::optional<int> refusedStop() const;
    /// The soft jaws' reliefs, once they are found.
    const std::vector<document::SoftJawReliefRow>& reliefs() const;
    /// The list after `edit`, with `rows` found just before it and the mouse button down.
    std::vector<document::SoftJawReliefRow>
    reliefsAfterEdit(const std::vector<document::SoftJawReliefRow>& rows,
                     const std::function<void()>& edit);
    /// Presses a row's x; false when it has none.
    bool removeRelief(int row);

private:
    WorkholdingSetupDialog& d_;
};

class SetupPlacementPanelProbe {
public:
    explicit SetupPlacementPanelProbe(SetupPlacementPanel& panel) : p_(panel) {}

    /// Clicks where a point shows and returns the note shown. A machine point is in the model
    /// frame at machine zero; a work point in the WCS.
    std::string clickMachine(const Vec3& pointAtZero);
    std::string clickWork(const Vec3& pointWcs);
    /// Chooses the stock box as the mounting point, clicks the box's point `k` (x + 3 y + 9 z)
    /// drawn in the view and says whether the machine was hidden, how many points were drawn
    /// and the box point chosen.
    std::string pickStockBoxPoint(int k);
    /// Drags the handle as a user would turn the work 33 degrees about its up (it snaps to 30) and
    /// move it 10 mm along machine X, and says whether the handle shows and how the rotation and
    /// offset changed.
    std::string dragHandle();
    /// The rotation about Z and the offset along X, as "rotation 30.0 deg, offset 10.0 mm".
    std::string turnAndShift() const;
    /// Drags a ring (`turn`) or an arrow of the handle with the mouse in the view, twice, and
    /// says what changed.
    std::string dragHandleWithMouse(bool turn);
    /// What the panel shows it is mounted on, the problem line, and where the WCS origin is on
    /// the machine (machine zero) with the axis carrying it, which the panel does not show.
    std::string statusText() const;
    /// The window with its 3D view drawn in.
    QImage snapshot();
    /// The offset field along machine X, Y or Z (0, 1, 2).
    UnitSpinBox* offsetField(int axis) const;

private:
    SetupPlacementPanel& p_;
};

class MachinePartsImportDialogProbe {
public:
    explicit MachinePartsImportDialogProbe(MachinePartsImportDialog& dialog) : d_(dialog) {}

    /// Merges at an assembly level (0 = each part on its own).
    void setLevel(int level);

private:
    MachinePartsImportDialog& d_;
};

class TurretPreviewProbe {
public:
    explicit TurretPreviewProbe(TurretPreview& preview) : d_(preview) {}

    OcctView* view() const;
    int station() const;
    /// Where the turret stands: at home (machine zero) or with the station's tool at the work.
    void setAtWork(bool atWork);
    QString note() const;
    /// The names of the parts drawn highlighted, and of those drawn.
    std::vector<std::string> highlightedParts() const;
    std::vector<std::string> shownParts() const;
    /// Each part's name and colour (0xRRGGBB).
    std::vector<std::pair<std::string, std::uint32_t>> partColours() const;
    /// The axes the turret stands at now.
    const machine::AxisPosition& position() const;
    /// Where the highlighted station's tool tip is now (model frame), if it holds one.
    std::optional<Vec3> tipNow() const;
    /// Where the work's front edge is (model frame at the work's carrier's zero), if known.
    std::optional<Vec3> workPoint() const;

private:
    TurretPreview& d_;
};

class SimulationPanelProbe {
public:
    explicit SimulationPanelProbe(SimulationPanel& panel) : d_(panel) {}

    /// Playback, as the play button starts and pauses it.
    void play();
    void pause();
    bool playing() const;
    /// The position shown on the controls: the operation and the moves done in it.
    std::pair<int, std::size_t> position() const;
    /// At the end of the last operation (where play starts over from the beginning).
    bool atEnd() const;
    /// The rows selected in the collision list.
    std::vector<int> selectedCollisionRows() const;
    /// Stock frames shown since the count was reset (playback moves on).
    int frameCount() const;
    void resetFrameCount();
    /// The trail's length in millimetres (0: all of the operation).
    void setTrailLengthMm(double mm);
    /// The ray spacing of the next simulation in millimetres (0: automatic), not saved in the
    /// settings as the field saves it.
    void setResolutionMm(double mm);
    /// How far the simulation running has got, 0 to 1 (0 when none runs).
    double simulationProgress() const;
    /// Whether a simulation runs (not a playback frame being computed).
    bool simulating() const;
    /// Whether the in-process stock is being worked out or waits to be: the user's simulation,
    /// the background computation (#240), setups queued for it or waiting for their toolpaths.
    bool computingStock() const;
    /// Whether a background computation of the in-process stock runs, and of which setup.
    bool backgroundRunning() const;
    std::optional<Uuid> backgroundSetup() const;
    /// How many of the setup's operations (from the first) have their in-process stock ready:
    /// a whole simulation's, or the operations done so far of the one being worked out.
    std::size_t operationsReady(const Uuid& setupId) const;
    /// The operation the preview has its stock ready for (being drawn or shown), if any.
    std::optional<Uuid> previewReady() const;
    /// What the view says over the in-process stock while it is worked out ("Updating…"), or
    /// empty.
    QString busyText() const;
    bool hasSimulation() const;
    /// The in-process stock is held off the view while a pick waits (#150).
    bool suppressed() const;
    /// The operation whose in-process stock (the end of it) the view shows for the preview, or
    /// none (#238).
    std::optional<Uuid> previewShown() const;
    /// Whether the view shows a playback frame of the simulation (the dock shown).
    bool playbackShown() const;
    /// Shows or hides a part of the simulated machine, as its check box in the list does.
    void setMachinePartShown(const std::string& name, bool shown);
    /// Machine fixed (the part turns with the table) or not (the machine turns around the part),
    /// as its check box sets it, not saved in the settings.
    void setMachineFixed(bool fixed);
    /// Shows or hides the machine, as its check box does (saved in the settings).
    void setMachineShown(bool shown);
    /// Shows the operation chosen `seconds` into the machine's moves before its first one
    /// (DL-0099), as playback passes it, and says what is there: the time those moves take, the
    /// tool tip (WCS), whether the tool is the operation before it's and the machine's axes.
    struct Between {
        double duration = 0.0;
        Vec3 tip = Vec3::Zero();
        bool oldTool = false;
        std::string axes;
    };
    Between showBetween(double seconds);
    /// Turns Stop on collision on or off, not saved in the settings as the box saves it.
    void setStopOnCollision(bool on);
    /// Plays at the fastest speed the speed box offers.
    void setFastestSpeed();
    /// What the panel says about the collision playback stopped at (empty when none).
    std::string stopText() const;
    /// The positions (operation, moves done) where the simulation's collisions are, in playback
    /// order, worked out from the simulation itself: after each colliding move, or at the
    /// operation's start for a collision in the machine's moves before it; with the number of
    /// collisions at each.
    std::map<std::pair<int, std::size_t>, std::size_t> collisionPositions() const;
    /// What playback shows, playing or paused: the position (`between` not negative in the
    /// machine's moves before the operation's first), the operation whose tool is in the spindle
    /// (-1: none of theirs) and the text under the slider.
    struct Shown {
        int op = 0;
        std::size_t move = 0;
        double fraction = 0.0;
        double between = -1.0;
        int toolOp = -1;
        std::string label;
    };
    Shown shown() const;
    /// The number of moves of an operation.
    std::size_t moves(int op) const;
    /// Plays at the speed the speed box offers nearest to `speed`, not saved in the settings.
    void setSpeed(double speed);

private:
    SimulationPanel& d_;
};

class ImportReportDialogProbe {
public:
    explicit ImportReportDialogProbe(ImportReportDialog& dialog) : d_(dialog) {}

    /// The id of the imported tool the note of this row is about; nil for a group's row and for
    /// a note with no tool in the library.
    Uuid toolOf(const QTreeWidgetItem* row) const;

private:
    ImportReportDialog& d_;
};

class CuttingPresetDialogProbe {
public:
    explicit CuttingPresetDialogProbe(CuttingPresetDialog& dialog) : d_(dialog) {}

    /// The id of the preset shown; nil when there is none.
    Uuid currentPresetId() const;
    /// Types `value` (in the field's unit) in the Cutting speed field.
    void setCuttingSpeed(double value);

private:
    CuttingPresetDialog& d_;
};

class ToolLibraryDialogProbe {
public:
    explicit ToolLibraryDialogProbe(ToolLibraryDialog& dialog) : d_(dialog) {}

    /// Shows the holders tab.
    void showHolderTab();
    /// Selects the tool numbered `number` (when the filters show it); false when there is none.
    bool selectToolNumber(int number);
    /// The tool list's rows the filters show, top to bottom, as "T<number>  <name>".
    QStringList toolLines() const;
    /// Highlights row `row` of the current tool's Cutting presets list, as a click does; false
    /// when the list has no such preset.
    bool highlightPreset(int row);
    /// Whether the current tool's row is selected and in sight in the tool list.
    bool currentToolInSight() const;
    /// The current tool's name; empty when there is none.
    QString currentToolName() const;
    /// The current tool's id; nil when there is none.
    Uuid currentToolId() const;
    /// Types `number` in the current tool's Number field.
    void setCurrentNumber(int number);
    /// Clicks the tool list's header on `column` (0: T, 1: Name, 2: Type, 3: diameter).
    void clickHeader(int column);
    /// True when the folder list is shown (a library with folders).
    bool foldersShown() const;
    /// The folder list's rows, top to bottom, each indented by two spaces per level.
    QStringList folderLines() const;
    /// Selects the tool named `name` (when the list shows it); false when there is none.
    bool selectToolNamed(const QString& name);
    /// Selects the first tool the list shows; false when it shows none.
    bool selectFirstShown();
    /// The type filter beside the search field.
    QComboBox* typeFilter() const;
    /// The current tool's Type field.
    QComboBox* typeField() const;
    /// The current tool; null when there is none.
    const tooling::Tool* currentTool() const;
    /// The New Tool button's menu.
    QMenu* newToolMenu() const;
    /// The drawing of the tool or holder beside the editors.
    ToolProfileView& preview();
    /// The current tool's Holder box: its entries' texts, top to bottom (no separators).
    QStringList holderChoices() const;
    /// Picks the Holder box's entry `text`, as a click in its list does; false when there is none.
    bool pickHolderChoice(const QString& text);
    /// Selects the Holders tab's rows of the holders named `names`; false when one is not listed.
    bool selectHoldersNamed(const QStringList& names);
    /// The Holders tab's Copy to Project button.
    QPushButton* copyHoldersButton() const;
    /// Types `text` in the Holders tab's search field.
    void setHolderSearch(const QString& text);
    /// The Holders tab's rows the search shows, top to bottom, by name.
    QStringList shownHolderNames() const;
    /// The library's holders, in order, by name.
    QStringList holderNames() const;
    /// The current holder's name; empty when there is none.
    QString currentHolderName() const;
    /// Adds a stepped milling holder, as New Holder > Milling: stepped holder does.
    void addMillingHolder();
    /// Clicks the Holders tab's Delete.
    void deleteSelectedHolders();
    /// Clicks the Holders tab's Duplicate.
    void duplicateCurrentHolder();
    /// The holders that the Holders tab's buttons act on, by name.
    QStringList selectedHolderNames() const;

private:
    ToolLibraryDialog& d_;
};

class ToolProfileViewProbe {
public:
    explicit ToolProfileViewProbe(ToolProfileView& view) : v_(view) {}

    /// The holder outline's points highlighted (with a holder on its own).
    std::vector<int> highlighted() const;
    /// Height of the gauge line drawn, above the tip or a holder's tool face (0 = none).
    double gauge() const;
    /// The view as drawn now.
    QImage render() const;
    /// Where the point (radius, height) of a holder on its own is drawn in the widget, as last
    /// painted.
    QPoint widgetPoint(const Vec2& point) const;
    /// Clicks the left mouse button at `at` in the widget.
    void click(const QPoint& at);

private:
    ToolProfileView& v_;
};

class PropertyPanelProbe {
public:
    explicit PropertyPanelProbe(PropertyPanel& panel) : d_(panel) {}

    /// Starts aligning a model, as its page's Pick and Align… does.
    void startAlignPick(const Uuid& modelId);

    /// The contour settings open now, or nullptr; and where the user last moved them, if they
    /// did this session (#149).
    QDialog* contourSettings() const;
    std::optional<QPoint> contourSettingsPos() const;

    /// The station chosen in the setup's turret table.
    int turretStation() const;
    /// Opens every folded section of the page and shows each of its tabs in turn; for the page
    /// and each tab wider than the room it has (it scrolls sideways), says how wide and which
    /// widgets reach past the right edge. Empty when everything fits. The tab shown before is
    /// shown again.
    QStringList widthProblems();
    /// The "from" list of an operation page's height row (clearance, retract, feed, top,
    /// bottom); nullptr when the page has none.
    QComboBox* heightFrom(const QString& row) const;
    /// The Pick button of an operation page's height row; nullptr when the page has none.
    QToolButton* heightPick(const QString& row) const;
    /// The id of the pick that waits for a face or edge in the view ("height4": the fifth
    /// height row's); empty when none waits.
    QString pendingPick() const;
    /// The text of a tapping operation's Feed row on the Cutting tab (none without one).
    QString tappingFeed() const;
    /// The rows an operation page's Cutting tab shows, top to bottom: each row's label, and for
    /// a field its object name after '=' ("Spindle limit=param_max_rpm"). Empty without
    /// the tab.
    QStringList cuttingRows() const;
    /// A turning operation's Cutting speed at a constant rpm, next to its Spindle speed (#291):
    /// the field. nullptr without one.
    QDoubleSpinBox* turningCuttingSpeed() const;
    /// The Coolant list of an operation's Cutting tab (DL-0116); nullptr when the page has none.
    QComboBox* coolant() const;
    /// Why generation refuses the operation's coolant, under the list (none when it does not).
    QString coolantProblem() const;
    /// Whether the Cutting tab shows Reset to preset (the operation has values of its own).
    bool presetResetShown() const;
    /// Presses Reset to preset; false when the page has none.
    bool resetToPreset();
    /// The operation whose geometry is being picked (Select is down); none when none is.
    std::optional<Uuid> geometryPicking() const;
    /// Starts it for the operation shown, as the Geometry tab's Select does.
    void startGeometryPick(const Uuid& operation);
    /// The Geometry tab's spacing (#142), on the tab shown now: what is cramped. Its rows are
    /// apart; the list's Select, Remove and Clear are under it and apart from each other; the
    /// Contour mode's Closed and Open touch (one segmented control) and its Finish is under them
    /// apart; the Start point row shows its value once, with a reset only while a point is set.
    /// Empty when nothing is wrong.
    QStringList geometryTabProblems() const;
    /// Sets the start point of operation `id` as a pick does (one undo step); none: automatic.
    void setStartPoint(const Uuid& id, const std::optional<document::ShapeRef>& point);

private:
    PropertyPanel& d_;
};

/// A field with a unit (issue #158): what is selected in its text.
class UnitSpinBoxProbe {
public:
    explicit UnitSpinBoxProbe(UnitSpinBox& box) : b_(box) {}
    QString selectedText() const;

private:
    UnitSpinBox& b_;
};

/// Libraries > Setup Sheets (#308).
class SetupSheetsDialogProbe {
public:
    explicit SetupSheetsDialogProbe(SetupSheetsDialog& dialog) : d_(dialog) {}
    /// Selects the row of the user's file `file`; false when there is none.
    bool selectFile(const std::filesystem::path& file);
    /// Copy... on the selected row, taking the name it proposes.
    void copySelected();

private:
    SetupSheetsDialog& d_;
};

/// Libraries > Posts (#262): its list, details and what its buttons do, without their prompts.
class PostsDialogProbe {
public:
    explicit PostsDialogProbe(PostsDialog& dialog) : d_(dialog) {}

    /// The list's groups as shown ("Built in (5)", "My posts (2)", "In this project (1)").
    QStringList groups() const;
    /// The rows of the group whose title starts with `group`, each "<id>|<name column>", the
    /// name column with its marks ("(does not load)", "(same id as a built-in post)").
    QStringList rows(const QString& group) const;
    /// Selects the row of `group` with the id `id`; false when there is none.
    bool select(const QString& group, const std::string& id);
    /// The details pane's text.
    QString details() const;
    /// The selected row's file (My posts); empty for others.
    std::filesystem::path selectedFile() const;
    /// The library machines that name `id` as their default post.
    QStringList machinesUsing(const std::string& id) const;
    /// Copy to My Posts / Duplicate, Rename, Delete, Update from Library and Edit on the
    /// selected row, as their buttons do once the user answered; `why` says why not.
    bool copySelected(const std::string& id, const std::string& name, QString* why);
    bool renameSelected(const std::string& id, const std::string& name, bool updateMachines,
                        QString* why);
    bool deleteSelected(QString* why);
    bool updateSelectedFromLibrary(QString* why);
    PostEditor* editSelected();
    /// New Post once the user gave its id, name and base.
    bool createPost(const std::string& id, const std::string& name, bool lathe, QString* why);
    /// Reads the posts and the library machines again.
    void reload();
    /// Whether Update from Library and Save to My Posts are offered for the selected row.
    bool updateOffered() const;
    bool saveToMineOffered() const;
    /// The selected post's program options under the details (#315): whether they are shown,
    /// their values, and where the value of the option labelled `label` comes from.
    bool optionsShown() const;
    Json optionValues() const;
    QString optionSource(const QString& label) const;
    /// Ticks or clears the check box of the option labelled `label`, as the user would.
    bool setOption(const QString& label, bool on);
    /// Save as My Defaults and Use Post's Defaults, as their buttons do.
    bool saveDefaults(QString* why);
    bool usePostDefaults(QString* why);
    bool postDefaultsOffered() const;

private:
    /// The field of the options form's row labelled `label`, or nullptr.
    QWidget* optionField(const QString& label) const;
    PostsDialog& d_;
};

/// The post editor (#262).
class PostEditorProbe {
public:
    explicit PostEditorProbe(PostEditor& editor) : e_(editor) {}

    QString text() const;
    /// Replaces the text as typing would (the editor is then modified).
    void setText(const QString& text);
    bool save();
    bool readOnly() const;
    /// The line under the text: whether the post loads, or its error.
    QString status() const;
    /// The line marked as the error's (0: none).
    int errorLine() const;
    /// Whether it offers to reload its file, which changed on disk; Reload.
    bool reloadOffered() const;
    void reload();
    /// Whether it offers "Edit a Copy".
    bool offersCopy() const;
    /// Opens the find bar, types `text` in it and presses Return there.
    void returnInFind(const QString& text);

private:
    PostEditor& e_;
};

} // namespace test
} // namespace ocam::gui
