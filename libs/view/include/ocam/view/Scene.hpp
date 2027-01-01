// SPDX-FileCopyrightText: OxCAM contributors
// SPDX-License-Identifier: GPL-3.0-or-later
//
// The 3D scene of a project as OpenCASCADE presentations (ADR-0010 section 5): models, the
// stock, the WCS triad, toolpaths, the simulated stock and tool, workholding and the machine.
// The GUI's 3D view shows it in its window; render() shows the same scene in an offscreen view.
// No Qt.

#pragma once

#include "ocam/view/Colors.hpp"

#include <ocam/cad/Model.hpp>
#include <ocam/document/Inspection.hpp>
#include <ocam/document/Project.hpp>
#include <ocam/document/Stock.hpp>
#include <ocam/document/Workholding.hpp>
#include <ocam/geom2d/Polyline.hpp>
#include <ocam/machine/Machine.hpp>
#include <ocam/sim/Compare.hpp>
#include <ocam/sim/ToolShape.hpp>
#include <ocam/tooling/TurningHolder.hpp>
#include <ocam/toolpath/Toolpath.hpp>

#include <AIS_InteractiveContext.hxx>
#include <AIS_Manipulator.hxx>
#include <AIS_Shape.hxx>
#include <Graphic3d_GraphicDriver.hxx>
#include <V3d_View.hxx>
#include <V3d_Viewer.hxx>
#include <cstdint>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <vector>

namespace ocam::view {

/// A model in the scene.
struct SceneModel {
    Uuid id;
    cad::Model model;
    Transform3 placement = Transform3::Identity();
    bool fixture = false; ///< Drawn in the fixture colour.
    /// Faces and edges can be picked (not for workholding bodies, which are no project models).
    bool selectable = true;
    /// Its own colour, 0xRRGGBB (workholding parts, highlighted parts in an editor).
    std::optional<std::uint32_t> colour;
    /// The setup's stock (a stock model, DL-0096): drawn see-through in the stock colour, not as
    /// a part, and hidden while simulating (the simulated stock takes its place).
    bool stock = false;
    /// The user hid it (#570): not drawn and not picked, but still one of the scene's models, so
    /// showing it again does not fit the view anew.
    bool hidden = false;
    /// The project's model it is some solids of, drawn where they are held (a finished soft jaw in
    /// its vise, DL-0145): picks and marks on it are that model's.
    struct Of {
        Uuid model;
        cad::Model whole;
    };
    std::optional<Of> of;
    /// A vise's jaw, drawn to tell it from the vise, its pocket and the background (#616): a
    /// lighter fixture colour with dark edges, and these faces of it, its floors, in the fixture
    /// colour. For a fixture without a colour of its own.
    std::optional<std::vector<int>> jawFloors;
};

/// A toolpath in the scene.
struct ToolpathView {
    Uuid operationId;
    std::shared_ptr<const toolpath::Toolpath> path;
    Transform3 wcsToProject = Transform3::Identity();
    bool emphasized = false;
    /// Where a pattern folder machines it again (#220): from instance 1 to each other instance,
    /// in the WCS (ToolpathPrs).
    std::vector<Transform3> copies;
};

/// A machine in the scene (DL-0037): its parts' meshes and where each one is.
struct MachineScene {
    /// The parts; the same pointer keeps the shown meshes (only their places change).
    std::shared_ptr<const std::vector<machine::ModelPart>> parts;
    /// Per part, its exact geometry (part coordinates), drawn and picked as B-rep instead of its
    /// mesh: faces, edges and vertices. Missing or null entries show the mesh. The views that
    /// pick on the machine set them; the simulation draws meshes.
    std::vector<cad::Model> solids;
    std::vector<Transform3> placements; ///< Per part: mesh -> view.
    std::vector<bool> hidden;           ///< Per part: not drawn (missing entries are drawn).
    std::vector<bool> highlighted;      ///< Per part: drawn in the highlight colour.
    bool pickable = false;              ///< Parts can be picked.
    /// Lines to draw (the rotary axes), highlighted ones brighter and thicker.
    struct Line {
        Vec3 from = Vec3::Zero();
        Vec3 to = Vec3::Zero();
        bool highlighted = false;
        std::uint32_t colour = 0; ///< 0xRRGGBB; 0 = the axis line colour
    };
    std::vector<Line> lines;
    /// Words at points, drawn over everything (what a point or a line means).
    struct Label {
        Vec3 at = Vec3::Zero();
        std::string text;
        std::uint32_t colour = 0xFFFFFF; ///< 0xRRGGBB
    };
    std::vector<Label> labels;
    std::vector<Transform3> frames; ///< Axis triads to show (spindle, table), view.
    double transparency = 0.0;
    /// A handle to drag (move along and turn about its axes), at this place and with these axes
    /// (view frame); none without. Dragging it moves nothing itself: Scene::handleMove says how
    /// far it was dragged, and the scene's owner moves what it stands for.
    std::optional<Transform3> handle;
};

/// Simulation display: the simulated stock replaces the translucent stock overlay, the tool is
/// drawn at its tip position and collisions are marked. Coordinates are WCS.
struct SimulationScene {
    /// The stock mesh in chunks; chunks that did not change keep their pointers.
    std::vector<std::shared_ptr<const sim::DisplayMesh>> stock;
    Transform3 wcsToProject = Transform3::Identity();
    std::shared_ptr<const sim::ToolShape> tool; ///< nullptr hides the tool.
    /// Turning (without `tool`): the insert outline in the lathe plane (u = Z, v = radius, about
    /// the programmed point), drawn in the WCS XZ plane at the tool tip, and its thickness (0:
    /// drawn at a thickness from its size).
    std::shared_ptr<const geom2d::Polyline> insert;
    double insertThickness = 0.0;
    /// With `insert`: the tool's holder, placed like it.
    std::shared_ptr<const std::vector<tooling::TurningToolPart>> toolParts;
    Vec3 toolTip = Vec3::Zero();
    Vec3 toolAxis = Vec3::UnitZ(); ///< Multi-axis toolpaths tilt the tool.
    std::vector<Vec3> collisions;
    bool showModels = true;
    bool showFixtures = true; ///< Fixtures and workholding.
    bool showToolpaths = false;
    /// The path the tool has just come along (WCS), drawn over the stock; nullptr: none.
    std::shared_ptr<const toolpath::Toolpath> trail;
    std::optional<MachineScene> machine;
    /// Project frame -> view for the models, stock, toolpaths, tool and markers: identity keeps
    /// the part still (the machine moves around it); the table's motion keeps the machine still.
    Transform3 viewFromProject = Transform3::Identity();
    /// The machine stands still in the view (Machine fixed): `viewFromProject` places the work on
    /// it. When this changes, or the simulation closes, the view's frame changes and the camera
    /// turns with it (#152); the table's motion within one frame does not move the camera.
    bool machineFixed = false;
    /// The machine's axes in the view as it stands at this position (rotary axes included): the
    /// standard views and the view cube follow them while simulating (DL-0077), not the setup's
    /// WCS turned with the work. None: no machine to follow.
    std::optional<Mat3> machineAxes;
    /// Models that move on their own, in the view: a lathe's tailstock coming in.
    std::map<Uuid, Transform3> modelMoves;
};

/// A Front or Back limit along the rotary axis while it is edited (DL-0108): a ring about the
/// axis, labelled.
struct LimitRing {
    Vec3 centre = Vec3::Zero(); ///< On the axis, project frame.
    Vec3 axis = Vec3::UnitX();  ///< Unit, project frame.
    double radius = 1.0;
    std::string label;
    /// Where the label starts, project frame: apart from the heights' labels over the part
    /// (#272).
    Vec3 labelAt = Vec3::Zero();
    bool stop =
        false; ///< The tool's edge stops at it (drawn in the rapid colour, else the link's).
    bool operator==(const LimitRing&) const = default;
};

/// An operation height while it is edited (#195): one plane outlined over the operation's area,
/// or short marks at each hole, in its own colour, labelled. Never picked.
struct HeightPlane {
    /// Closed outlines, project frame: the plane's rectangle, or a ring at each hole.
    std::vector<std::vector<Vec3>> outlines;
    Vec3 labelAt = Vec3::Zero(); ///< Project frame.
    std::string label;           ///< "Clearance 50.800"
    std::uint32_t colour = 0xFFFFFF;
    bool emphasized = false; ///< Its row is hovered or has the focus: drawn thicker.
    bool operator==(const HeightPlane&) const = default;
};

/// The inspection measurement being edited (#438), drawn as a drawing dimension over the part,
/// with its nominal. Never picked.
struct Dimension {
    document::MeasurementDimension geometry; ///< Project frame.
    std::string text;                        ///< The nominal as shown ("10.000").
    bool operator==(const Dimension&) const = default;
};

/// A face or edge of a shown model drawn in the geometry colour: what an operation holds.
struct MarkedShape {
    Uuid model;
    cad::SubShapeType type = cad::SubShapeType::Face;
    int index = 0; ///< 1-based, in the order of cad::subShapeCount.
    bool operator==(const MarkedShape&) const = default;
};

/// How a contour of the operation shown is cut (#117): the tool centre's path beside it on its
/// side, as it runs, drawn in the geometry colour with the cutter at its start and an arrow the
/// way it goes.
struct ContourRunMark {
    std::vector<Vec3> path; ///< Project frame; it starts at the first point.
    bool closed = false;
    double toolRadius = 0.0;   ///< 0: no cutter drawn.
    Vec3 axis = Vec3::UnitZ(); ///< The tool axis, project frame.
    bool operator==(const ContourRunMark&) const = default;
};

/// A viewer with the scene's lights: an ambient light plus a key light from the viewer's upper
/// left.
occ::handle<V3d_Viewer> makeViewer(const occ::handle<Graphic3d_GraphicDriver>& driver);

/// A view's own settings: multisampling and the background gradient in `colors`.
void styleView(const occ::handle<V3d_View>& view, const Colors& colors);

namespace test {
class SceneProbe;
}

class Scene {
    friend class test::SceneProbe;

public:
    /// The scene's presentations go into a context of `viewer` made here, with the selection and
    /// hover highlight styles.
    explicit Scene(const occ::handle<V3d_Viewer>& viewer);
    Scene(const Scene&) = delete;
    Scene& operator=(const Scene&) = delete;

    const occ::handle<AIS_InteractiveContext>& context() const noexcept { return context_; }

    /// Shows exactly these models (incremental: unchanged models are not re-displayed). True when
    /// the first model appeared in an empty scene (a view fits all then).
    bool setModels(const std::vector<SceneModel>& models);
    /// Translucent stock overlay, or none. `left`: what earlier setups left of it, drawn in its
    /// place.
    void setStock(const std::optional<document::StockShape>& stock,
                  const std::optional<document::StockLeft>& left = std::nullopt);
    /// Whether the stock shows (View > Show Stock): off, the stock overlay and the stock models
    /// are not drawn, so they take no picks. The simulated stock is not affected.
    void setStockShown(bool on);
    /// While a pick waits in the view (#225): the stock overlay and the stock models are not
    /// drawn, whatever Show Stock and the simulation say, so no stock covers the part. Off, they
    /// show again as those say. Show Stock itself is not changed.
    /// `keepStockModels`: a pick that may land on a stock model (a height, an alignment) keeps
    /// them drawn and pickable as Show Stock says; the overlay is hidden all the same.
    void setPicking(bool on, bool keepStockModels = false);
    /// View > Stock Outline While Picking (#225): while a pick waits the stock overlay is drawn
    /// as its outline only (no fill over the part), when Show Stock is on. The simulated stock
    /// and the stock models stay hidden.
    void setPickOutline(bool on);
    /// View > In-Process Stock on, with an operation selected (#238): the stock shown is the
    /// in-process stock the simulation gives (setSimulation), or none while it is computed. The
    /// initial stock (the overlay and the stock models) is not drawn then, with or without a
    /// simulation, except as the outline while a pick waits (setPickOutline).
    void setInProcessStock(bool on);
    /// Whether the stock overlay (a box, cylinder or hex stock) is drawn now.
    bool stockOverlayShown() const;
    /// For paper (Colors::lines): the outline of round stock as seen along `direction`, its ends
    /// and its two sides. It has no edge along the sides, only a seam somewhere. setStock
    /// removes it.
    void setRoundStockOutline(const document::StockShape& stock, const Vec3& direction);
    /// Work coordinate system triad with axes of `size` mm, or none. `labelHeight`: that of the
    /// axis names in pixels, with Colors::lines.
    void setWcs(const std::optional<document::Frame>& wcs, double size = 20.0,
                double labelHeight = 16.0);
    /// An operation's own tool axis (#118): an arrow from `frame`'s origin along its Z, with
    /// `label` at its tip, beside the WCS triad, or none. Its X and Y are no axes of the work.
    void setToolAxis(const std::optional<document::Frame>& frame,
                     const std::string& label = "Tool axis");
    /// The limits along the rotary axis being edited, or none.
    void setLimitRings(const std::vector<LimitRing>& rings);
    /// The heights being edited (#195), or none.
    void setHeightPlanes(const std::vector<HeightPlane>& planes);
    /// The inspection measurement being edited (#438), or none.
    void setDimensions(const std::vector<Dimension>& dimensions);
    /// Shows exactly these toolpaths (unchanged ones are not re-displayed).
    void setToolpaths(const std::vector<ToolpathView>& paths);
    /// Shows a machine, or none. The machine library's preview uses it alone; the simulation sets
    /// it through its scene.
    void setMachine(const std::optional<MachineScene>& scene);
    void setSimulation(const std::optional<SimulationScene>& scene);
    /// Moves the simulated tool (WCS tip and axis) without touching the rest of the scene.
    void moveSimulationTool(const Vec3& tip, const Vec3& axis);
    /// Transparency of the simulated stock (0 = opaque). While it is see-through, the part shows
    /// in its "under transparent stock" colour.
    void setStockTransparency(double transparency);
    /// The colours of the part, stock, toolpaths and selection. (A view's background:
    /// styleView.)
    void setColors(const Colors& colors);
    /// Vertices of the models become pickable too (picking a start point).
    void setVertexPicking(bool on);
    /// A note in the top-left corner of the view (e.g. stock still being computed); empty removes
    /// it.
    void setBusyText(const std::string& text);
    /// Draws these faces and edges in the geometry colour over their models, apart from the
    /// selection (an operation's geometry); they take no picks. Hidden while simulating.
    void setMarkedShapes(const std::vector<MarkedShape>& shapes);
    /// How many faces and edges setMarkedShapes draws now.
    std::size_t markedShapesShown() const;
    /// Draws these faces and edges in the selection colour without selecting them (a height's
    /// picked feature, #195); they take no picks. Hidden while simulating.
    void setHighlightedShapes(const std::vector<MarkedShape>& shapes);
    /// Draws how these contours are cut (each path, the cutter at its start, an arrow the way it
    /// goes); none removes them. Hidden while simulating.
    void setContourRuns(const std::vector<ContourRunMark>& runs);
    /// How many contour runs setContourRuns draws now.
    std::size_t contourRunsShown() const;
    /// The runs setContourRuns was given last.
    const std::vector<ContourRunMark>& contourRuns() const noexcept { return runs_; }

    /// A model as shown.
    struct ShownModel {
        cad::Model model;
        Transform3 placement;
        occ::handle<AIS_Shape> ais;
        bool fixture = false;
        bool selectable = true;
        std::optional<std::uint32_t> colour;
        bool stock = false;
        bool hidden = false;
        std::optional<SceneModel::Of> of;
        std::optional<std::vector<int>> jawFloors;
    };
    /// A project model's face, edge or vertex as the model that draws it has it: the same, or on
    /// the shown solid of that model (SceneModel::of). shapeInProject is the other way round.
    MarkedShape shapeAsShown(const MarkedShape& shape) const;
    MarkedShape shapeInProject(const MarkedShape& shape) const;
    const std::map<Uuid, ShownModel>& models() const noexcept { return shown_; }
    /// The index of the machine part (MachineScene::parts) a picked presentation draws; -1 for
    /// anything else.
    int machinePartIndex(const occ::handle<AIS_InteractiveObject>& picked) const;
    /// A machine part's exact geometry, when it is drawn as B-rep (null otherwise).
    cad::Model machineSolid(int index) const;
    /// The machine scene shows a drag handle (MachineScene::handle).
    bool hasHandle() const { return handle_ && context_->IsDisplayed(handle_); }
    /// Whether `object` is the machine scene's drag handle (MachineScene::handle).
    bool isHandle(const occ::handle<AIS_InteractiveObject>& object) const;
    /// While the handle is dragged it stays as dragged (setMachine does not put it back).
    void setHandleDragging(bool on) { handleDragging_ = on; }
    /// How far the handle was dragged since it was last placed: the move, view frame.
    Transform3 handleMove() const;

private:
    void applyHighlightColours();
    /// The part's colour: its own, or the "under transparent stock" one while the simulated
    /// stock is see-through.
    void applyModelColor();
    /// The colours of a vise's jaw (SceneModel::jawFloors).
    void colourJaw(const ShownModel& shown) const;
    /// Draws a shape's edges in Colors::lines, when set.
    void colourEdges(const occ::handle<AIS_Shape>& shape) const;
    /// While simulating, models show as the scene says; over an opaque stock a shown part is
    /// drawn see-through on top of it (it would be inside it). Fixtures as the scene says.
    void applyModelVisibility();
    /// Whether a model is to be drawn now.
    bool drawn(const ShownModel& shown) const;
    /// Draws or erases a model as drawn() has it; true when that changed anything.
    bool showOrErase(const ShownModel& shown);
    /// Draws the stock overlay or not: with Show Stock on, no simulation, no in-process stock and
    /// no pick waiting; while a pick waits, as its outline when pickOutline_ is on.
    void applyStockOverlay();
    /// Draws a (non-fixture) model see-through over the stock, or as usual, as modelsGhosted_.
    void ghostModel(const occ::handle<AIS_InteractiveObject>& ais);
    void activateSelection(const occ::handle<AIS_Shape>& shape);
    void placeModels();
    /// Draws marked_ again (models, their visibility or the colours changed).
    void showMarks();
    /// Draws `shapes` in `colour` over their models, one presentation per model, into `out`.
    void drawShapes(const std::vector<MarkedShape>& shapes, std::uint32_t colour,
                    std::map<Uuid, std::pair<occ::handle<AIS_Shape>, std::size_t>>& out);
    /// Where a shown model is in the view.
    Transform3 modelInView(const Uuid& id, const ShownModel& shown) const;
    void setViewFromProject(const Transform3& xf);

    occ::handle<AIS_InteractiveContext> context_;
    Colors colors_;
    std::uint32_t modelColor_ = Colors().part; ///< The colour the models show in now.
    std::map<Uuid, ShownModel> shown_;
    struct ShownToolpath {
        std::shared_ptr<const toolpath::Toolpath> path;
        bool emphasized = false;
        Transform3 wcsToProject = Transform3::Identity();
        occ::handle<AIS_InteractiveObject> prs;
        std::vector<Transform3> copies;
    };
    std::map<Uuid, ShownToolpath> toolpaths_;
    occ::handle<AIS_InteractiveObject> stock_;
    std::optional<document::StockLeft> stockLeft_; ///< What stock_ draws, when that is it.
    occ::handle<AIS_InteractiveObject> stockOutline_;
    occ::handle<AIS_InteractiveObject> wcs_;
    std::vector<occ::handle<AIS_InteractiveObject>> toolAxisPrs_; ///< Its arrow and label.
    std::vector<LimitRing> limitRings_;
    std::vector<occ::handle<AIS_InteractiveObject>> limitPrs_;
    std::vector<HeightPlane> heightPlanes_;
    std::vector<occ::handle<AIS_InteractiveObject>> heightPrs_;
    std::vector<Dimension> dimensions_;
    std::vector<occ::handle<AIS_InteractiveObject>> dimensionPrs_;
    /// Draws dimensions_ again.
    void showDimensions();
    bool simActive_ = false;
    bool modelsHidden_ = false;
    bool fixturesHidden_ = false;
    bool stockModelsHidden_ = false;    ///< Hidden: simulating, stock off or a pick waiting.
    bool stockShown_ = true;            ///< View > Show Stock.
    bool picking_ = false;              ///< A pick waits in the view: no stock drawn (#225).
    bool pickOutline_ = false;          ///< ...except the stock overlay's outline.
    bool pickKeepsStockModels_ = false; ///< ...and the stock models, for a pick that takes them.
    bool inProcess_ = false;            ///< The in-process stock, never the initial one (#238).
    bool toolpathsHidden_ = false;
    std::vector<std::shared_ptr<const sim::DisplayMesh>> simMeshes_;
    Transform3 simXf_ = Transform3::Identity();
    std::shared_ptr<const sim::ToolShape> simTool_;
    std::shared_ptr<const geom2d::Polyline> simInsert_;
    std::vector<Vec3> simCollisions_;
    std::vector<occ::handle<AIS_InteractiveObject>> simStockPrs_; ///< One per chunk.
    std::shared_ptr<const toolpath::Toolpath> simTrail_;
    occ::handle<AIS_InteractiveObject> simTrailPrs_;
    occ::handle<AIS_InteractiveObject> simToolPrs_;
    occ::handle<AIS_InteractiveObject> simMarkersPrs_;
    /// The simulated tool's place (project frame) before viewFromProject_.
    Transform3 simToolAt_ = Transform3::Identity();
    double stockTransparency_ = 0.0;
    bool sceneShowsModels_ = true;   ///< The simulation scene's own choice.
    bool sceneShowsFixtures_ = true; ///< The simulation scene's own choice.
    bool modelsGhosted_ = false;     ///< Models drawn see-through over the simulated stock.
    bool vertexPicking_ = false;
    occ::handle<AIS_InteractiveObject> busyLabel_;
    /// The machine shown (setMachine), per part.
    struct ShownPart {
        std::shared_ptr<const geom3d::Mesh> mesh;
        cad::Model solid; ///< Drawn as B-rep (an AIS_Shape) when set.
        std::uint32_t colour = 0;
        double transparency = 0.0;
        occ::handle<AIS_InteractiveObject> prs;
    };
    std::vector<ShownPart> machinePrs_;
    std::vector<occ::handle<AIS_InteractiveObject>> machineFrames_;
    std::vector<occ::handle<AIS_InteractiveObject>> machineLines_;
    /// The drag handle and the (invisible) point it moves.
    occ::handle<AIS_Manipulator> handle_;
    occ::handle<AIS_InteractiveObject> handleAnchor_;
    bool handleDragging_ = false;
    void placeHandle(const std::optional<Transform3>& at);
    /// Project frame -> view (SimulationScene::viewFromProject), applied to everything placed in
    /// the project frame.
    Transform3 viewFromProject_ = Transform3::Identity();
    std::map<Uuid, Transform3> modelMoves_;
    std::vector<MarkedShape> marked_;
    bool marksHidden_ = false; ///< Hidden while simulating.
    /// Per model: its marked faces and edges, and how many.
    std::map<Uuid, std::pair<occ::handle<AIS_Shape>, std::size_t>> markPrs_;
    std::vector<MarkedShape> highlighted_;
    /// Per model: its highlighted faces and edges (setHighlightedShapes), and how many.
    std::map<Uuid, std::pair<occ::handle<AIS_Shape>, std::size_t>> highlightPrs_;
    std::vector<ContourRunMark> runs_;
    occ::handle<AIS_InteractiveObject> runPrs_; ///< All of runs_, as lines.
    std::size_t runsShown_ = 0;
};

} // namespace ocam::view
