// SPDX-FileCopyrightText: OxCAM contributors
// SPDX-License-Identifier: GPL-3.0-or-later
//
// 3D viewport: a native-window QWidget that OpenCASCADE renders into directly. It shows the scene
// libs/view builds (view::Scene) and keeps the input, the selection and the window. Mouse input
// is forwarded to AIS_ViewController (left drag: orbit, middle drag: pan, wheel: zoom, click:
// select). The orbit is a turntable (#254): about the point under the cursor where the drag
// starts, turning about the view's up and tilting no further than straight down or up, so the
// view never rolls (Preferences > Orbit: Free gives OCCT's trackball instead). A view cube in
// the lower left corner shows the orientation of the reference frame (the current setup's WCS);
// clicking its faces, edges and corners turns the view to them.

#pragma once

#include "ViewColors.hpp"

#include <ocam/cad/Model.hpp>
#include <ocam/cad/SubShape.hpp>
#include <ocam/machine/Machine.hpp>
#include <ocam/view/Scene.hpp>

#include <AIS_InteractiveContext.hxx>
#include <AIS_Shape.hxx>
#include <AIS_ViewController.hxx>
#include <Aspect_NeutralWindow.hxx>
#include <QTimer>
#include <QWidget>
#include <TopAbs_ShapeEnum.hxx>
#include <V3d_TypeOfOrientation.hxx>
#include <V3d_View.hxx>
#include <V3d_Viewer.hxx>
#include <cstdint>
#include <functional>
#include <map>
#include <memory>
#include <optional>
#include <vector>

namespace ocam::gui {

namespace test {
class OcctViewProbe;
}

class OcctView : public QWidget, protected AIS_ViewController {
    Q_OBJECT
    friend class test::OcctViewProbe;

public:
    explicit OcctView(QWidget* parent = nullptr);
    ~OcctView() override;

    using ViewModel = view::SceneModel;
    /// Shows exactly these models (incremental: unchanged models are not re-displayed). The
    /// view fits all when the first model appears.
    void setModels(const std::vector<ViewModel>& models);

    /// Translucent stock overlay, or none.
    void setStock(const std::optional<document::StockShape>& stock,
                  const std::optional<document::StockLeft>& left = std::nullopt);
    /// Whether the stock shows (View > Show Stock): off, neither the stock overlay nor a stock
    /// model is drawn or picked. The simulated stock is not affected.
    void setStockShown(bool on);
    /// While a pick waits (#225): no stock is drawn (the overlay and the stock models) whatever
    /// Show Stock says; off, the stock shows as before. Show Stock is not changed.
    /// `keepStockModels`: the pick may land on a stock model (view::Scene::setPicking).
    void setPicking(bool on, bool keepStockModels = false);
    /// View > Stock Outline While Picking (view::Scene::setPickOutline).
    void setPickOutline(bool on);
    /// The in-process stock is on (#238): the initial stock is not drawn in its place
    /// (view::Scene::setInProcessStock).
    void setInProcessStock(bool on);

    /// Work coordinate system triad, or none.
    void setWcs(const std::optional<document::Frame>& wcs);
    /// An operation's own tool axis, labelled `label` (view::Scene::setToolAxis), or none.
    void setToolAxis(const std::optional<document::Frame>& frame, const QString& label = {});
    /// The limits along the rotary axis being edited (DL-0108), or none.
    void setLimitRings(const std::vector<view::LimitRing>& rings);
    /// The heights being edited (#195), or none.
    void setHeightPlanes(const std::vector<view::HeightPlane>& planes);
    /// The inspection measurement being edited, drawn as a dimension (#438), or none.
    void setDimensions(const std::vector<view::Dimension>& dimensions);

    using ToolpathView = view::ToolpathView;
    /// Shows exactly these toolpaths (unchanged ones are not re-displayed).
    void setToolpaths(const std::vector<ToolpathView>& paths);

    /// A machine in the view (DL-0037); clicking a part of a pickable one emits
    /// machinePartPicked.
    using MachineScene = view::MachineScene;
    /// Shows a machine, or none. The machine library's preview uses it alone; the simulation
    /// sets it through its scene.
    void setMachine(const std::optional<MachineScene>& scene);

    /// Simulation display: the simulated stock replaces the translucent stock overlay, the tool
    /// is drawn at its tip position and collisions are marked.
    using SimulationScene = view::SimulationScene;
    void setSimulation(const std::optional<SimulationScene>& scene);
    /// Moves the simulated tool (WCS tip and axis) without touching the rest of the scene, for
    /// smooth playback between stock updates.
    void moveSimulationTool(const Vec3& tip, const Vec3& axis);

    /// Faces currently selected in the view: (model id, 1-based face index).
    std::vector<std::pair<Uuid, int>> selectedFaces() const;
    /// Faces and edges selected in the view: model, kind and 1-based index.
    struct PickedShape {
        Uuid model;
        cad::SubShapeType type = cad::SubShapeType::Face;
        int index = 0;
    };
    std::vector<PickedShape> selectedShapes() const;
    /// Selects exactly these faces and edges in the view (rows of an operation's geometry list);
    /// none clears the selection.
    void selectShapes(const std::vector<PickedShape>& shapes);
    /// Draws these faces and edges in the geometry colour, apart from the selection: what the
    /// operation shown holds.
    void markShapes(const std::vector<PickedShape>& shapes);
    /// Draws these faces and edges in the selection colour without selecting them (a height's
    /// picked feature, #195); none removes them.
    void highlightShapes(const std::vector<PickedShape>& shapes);
    /// Draws how the contours of the operation shown are cut (#117); none removes them.
    void setContourRuns(const std::vector<view::ContourRunMark>& runs);
    /// The view as it shows now, drawn again offscreen at its size (an AI agent's screenshot).
    /// Null when OpenGL cannot draw it.
    QImage picture();
    /// Vertices become pickable too (picking a start point).
    void setVertexPicking(bool on);
    /// While set, hovering an edge (without Shift) also highlights the other edges `outline`
    /// returns for it (the edge indices of its closed outline); nullptr turns it off. Called
    /// with edge 0 when the cursor leaves the edge for no edge.
    using OutlineFn = std::function<std::vector<int>(const Uuid& model, int edgeIndex)>;
    void setOutlineHover(OutlineFn outline);
    /// Shift was held for the last click in the view.
    bool lastClickWithShift() const noexcept { return lastClickShift_; }
    /// The last click was the second of a double-click.
    bool lastClickWasDouble() const noexcept { return lastClickDouble_; }
    /// Transparency of the simulated stock (0 = opaque). While it is see-through, the part
    /// shows in its "under transparent stock" colour.
    void setStockTransparency(double transparency);
    /// The colours of the part, stock, toolpaths, selection and background.
    void setColors(const ViewColors& colors);
    const ViewColors& colors() const noexcept { return colors_; }

    void fitAll();
    /// Looks from `eye` (a direction) with `up` up the view.
    void lookFrom(const Vec3& eye, const Vec3& up);
    /// Fits the view to a box (view frame).
    void fitBox(const geom3d::Aabb3& box);

    /// The frame standard views are taken in (the current setup's WCS axes, as columns, in the
    /// project frame), and how the machine stands in it (DL-0077): the world's right, away from
    /// the operator and up, as columns in those axes (machine::MachineOrientation::worldAxes;
    /// identity for a machine with Z up and its front at -Y). The view cube stands as the machine
    /// does, its triad naming the setup's axes. `isometric` is the side the machine's isometric
    /// view looks from (DL-0107). True when the standing or that side changed (the caller turns
    /// the view to it). While a simulation that follows the machine is shown, its machine's axes
    /// take the place of `axes` (SimulationScene::machineAxes).
    bool setReferenceFrame(const Mat3& axes, const Mat3& standing = Mat3::Identity(),
                           machine::IsometricSide isometric = machine::IsometricSide::FrontRight);
    /// The machine's isometric view, or its rear one: what Alt+7 and Alt+8 turn to
    /// (view::isometricView of setReferenceFrame's side).
    V3d_TypeOfOrientation isometricView(bool rear = false) const noexcept;

    /// Turns the view to a standard orientation as the machine stands (faces, edges and corners of
    /// the view cube; V3d_Zpos is the top view, looking down; V3d_Yneg the front, from where the
    /// operator stands) and fits all.
    void snapView(V3d_TypeOfOrientation orientation, bool animate = true);
    /// Turns the view to the machine's isometric view (isometricView()) taken in `axes` (columns,
    /// project frame) instead of the reference frame, as the machine stands in them, and fits all:
    /// an operation's own axes put its tool axis up the view (#129). The reference frame, the
    /// standard views and the view cube do not change.
    void snapIsometric(const Mat3& axes, bool animate = true);
    /// Looks from `eye`, a direction in the world as the machine stands (x right, y away from the
    /// operator, z up), with up up the view. Does not fit.
    void lookFromWorld(const Vec3& eye);

    /// Unit of the measurements shown for picked faces and edges.
    void setDisplayUnit(LengthUnit unit) { unit_ = unit; }

    /// Where the last click in the view hit a model's surface (view frame), if it hit one.
    std::optional<Vec3> lastPickedPoint() const noexcept { return lastPick_; }
    /// A note in the top-left corner of the view (e.g. stock still being computed); empty
    /// removes it.
    void setBusyText(const QString& text);

signals:
    void selectionChanged(const QString& description);
    /// A part of the machine scene (its index in MachineScene::parts) was clicked, at a point
    /// of its surface (view frame).
    void machinePartPicked(int index);
    void machinePartClicked(int index, double x, double y, double z);
    /// A face, edge or vertex of a part drawn as B-rep (MachineScene::solids) was clicked:
    /// emitted just before machinePartPicked/Clicked. `type` is a cad::SubShapeType, `subIndex`
    /// its 1-based index in the part's model; the point is in the view frame.
    void machineShapeClicked(int index, int type, int subIndex, double x, double y, double z);
    /// The machine scene's handle (MachineScene::handle) was dragged: `move` (view frame) since
    /// the drag started; `finished` when it is let go.
    void machineHandleDragged(const ocam::Transform3& move, bool finished);

protected:
    QPaintEngine* paintEngine() const override { return nullptr; }
    void paintEvent(QPaintEvent* event) override;
    void resizeEvent(QResizeEvent* event) override;
    void mousePressEvent(QMouseEvent* event) override;
    void mouseReleaseEvent(QMouseEvent* event) override;
    void mouseDoubleClickEvent(QMouseEvent* event) override;
    void mouseMoveEvent(QMouseEvent* event) override;
    void wheelEvent(QWheelEvent* event) override;

    void handleViewRedraw(const occ::handle<AIS_InteractiveContext>& context,
                          const occ::handle<V3d_View>& view) override;
    void OnObjectDragged(const occ::handle<AIS_InteractiveContext>& context,
                         const occ::handle<V3d_View>& view, AIS_DragAction action) override;
    void OnSelectionChanged(const occ::handle<AIS_InteractiveContext>& context,
                            const occ::handle<V3d_View>& view) override;
    /// The orbit's centre: the point under the cursor where the drag starts (orbitCentre).
    gp_Pnt GravityPoint(const occ::handle<AIS_InteractiveContext>& context,
                        const occ::handle<V3d_View>& view) override;
    /// The turntable orbit (#254), or OCCT's trackball when Preferences say Free.
    void handleOrbitRotation(const occ::handle<V3d_View>& view, const gp_Pnt& centre,
                             bool lockZUp) override;

private:
    void ensureViewer();
    void requestRedraw();
    void updateWindowSize();
    /// Redraws once more shortly after the last resize: maximizing resizes the window once, and
    /// the frame drawn at that moment may not be the one that ends up on the screen (#584).
    QTimer redrawAfterResize_;
    NCollection_Vec2<int> devicePoint(const QPointF& p) const;
    /// What the context has selected, as the selection's description says it.
    QString describeSelected(const occ::handle<AIS_InteractiveContext>& context) const;

    occ::handle<V3d_Viewer> viewer_;
    occ::handle<V3d_View> view_;
    /// The scene (made with the viewer); context_ is its context.
    std::unique_ptr<view::Scene> scene_;
    bool simulating_ = false; ///< The scene shows a simulation.
    /// The simulation shown draws in the machine's frame (SimulationScene::machineFixed), and its
    /// project frame in the view: what the camera is carried back through when that changes.
    bool machineFixed_ = false;
    Transform3 simViewFromProject_ = Transform3::Identity();
    occ::handle<AIS_InteractiveContext> context_;
    occ::handle<Aspect_NeutralWindow> window_;
    ViewColors colors_;
    /// The scene's settings given before the viewer is made.
    double stockTransparency_ = 0.0;
    bool stockShown_ = true;
    bool picking_ = false;
    bool pickKeepsStockModels_ = false;
    bool pickOutline_ = false;
    bool inProcessStock_ = false;
    bool vertexPicking_ = false;
    /// The background in colors_.
    void applyViewColors();
    std::optional<Vec3> lastPick_;
    bool lastClickShift_ = false;
    bool doubleClick_ = false; ///< The button went down for a double-click.
    bool lastClickDouble_ = false;
    OutlineFn outlineHover_;
    std::pair<Uuid, int> hoverKey_{Uuid(), 0};
    std::vector<occ::handle<SelectMgr_EntityOwner>> hoverOwners_;
    void updateOutlineHover();
    void clearOutlineHover();
    /// Redraws the mouse highlight: the context's detected owner plus `extra`.
    void showHoverHighlight(const std::vector<occ::handle<SelectMgr_EntityOwner>>& extra);
    /// The owner of edge `index` of a shown model in its edge selection (null if none).
    occ::handle<SelectMgr_EntityOwner> edgeOwner(const Uuid& model, int index) const;

protected:
    void handleMoveTo(const occ::handle<AIS_InteractiveContext>& context,
                      const occ::handle<V3d_View>& view) override;

private:
    /// Emits machinePartPicked/Clicked for a selected machine part; false for anything else.
    bool emitMachinePick(const occ::handle<AIS_InteractiveContext>& context);
    occ::handle<AIS_InteractiveObject> viewCube_;
    Mat3 reference_ = Mat3::Identity();
    /// The simulated machine's axes in the view, in place of reference_ while it is shown.
    std::optional<Mat3> machineAxes_;
    Mat3 standing_ = Mat3::Identity(); ///< setReferenceFrame's standing.
    machine::IsometricSide isometric_ = machine::IsometricSide::FrontRight; ///< and its side.
    /// Names the cube's triad with the machine's axes as it stands.
    void labelCube();
    /// The axes standard views are taken in: the simulated machine's, else reference_.
    Mat3 referenceAxes() const { return machineAxes_.value_or(reference_); }
    /// Stands the view cube in referenceAxes() and standing_.
    void placeCube();
    /// The up the orbit keeps (#254): the up of the last orientation the view was given (a
    /// standard view, an operation's isometric view, lookFrom), else the machine's up as it
    /// stands in referenceAxes() (the setup's WCS Z on a mill standing upright). View frame.
    Vec3 orbitUp() const;
    std::optional<Vec3> orbitUp_;
    /// Where an orbit started at `cursor` (device pixels) turns about: the nearest model or
    /// machine part under the cursor; else, where the cursor's line of sight crosses what is
    /// shown, the middle of that stretch; else the middle of the view at the depth of what is
    /// shown.
    gp_Pnt orbitCentre(const NCollection_Vec2<int>& cursor) const;
    /// The orbit under way: the camera where it started, its centre, the up it keeps, the
    /// cursor so far and how far it turned (about the up) and tilts (down from level, radians).
    struct Orbit {
        gp_Pnt centre;
        gp_Pnt eye;
        gp_Pnt target;
        gp_Dir up;
        gp_Dir keepUp;
        NCollection_Vec2<double> last;
        double turn = 0.0;
        double startTilt = 0.0;
        double tilt = 0.0;
        bool turntable = true;
    } orbit_;
    /// Turns to a direction in the world (from the target towards the eye) and fits all.
    void snapWorld(const Vec3& worldEye, bool animate);
    /// Looks from `worldEye` in `world` (as view::lookFromWorld), fits all, animated or not.
    void snapCamera(const Mat3& world, const Vec3& worldEye, bool animate);
    LengthUnit unit_ = LengthUnit::Millimeter;
};

} // namespace ocam::gui
