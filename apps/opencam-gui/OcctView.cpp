// SPDX-FileCopyrightText: OxCAM contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#include "OcctView.hpp"

#include "PreferencesDialog.hpp"
#include "Units.hpp"

#include <ocam/cad/occt/ShapeAccess.hpp>
#include <ocam/foundation/Error.hpp>
#include <ocam/view/Occt.hpp>
#include <ocam/view/ProjectScene.hpp>

#include <AIS_AnimationCamera.hxx>
#include <AIS_ViewCube.hxx>
#include <Aspect_DisplayConnection.hxx>
#include <BRepAdaptor_Curve.hxx>
#include <BRepAdaptor_Surface.hxx>
#include <BRepGProp.hxx>
#include <Bnd_Box.hxx>
#include <GProp_GProps.hxx>
#include <Graphic3d_Camera.hxx>
#include <Graphic3d_TransformPers.hxx>
#include <Image_PixMap.hxx>
#include <NCollection_IndexedMap.hxx>
#include <OpenGl_GraphicDriver.hxx>
#include <Prs3d_Drawer.hxx>
#include <PrsMgr_PresentationManager.hxx>
#include <QCoreApplication>
#include <QGuiApplication>
#include <QImage>
#include <QMouseEvent>
#include <QWheelEvent>
#include <SelectMgr_Selection.hxx>
#include <SelectMgr_SensitiveEntity.hxx>
#include <StdSelect_BRepOwner.hxx>
#include <StdSelect_ViewerSelector3d.hxx>
#include <TopExp.hxx>
#include <TopTools_ShapeMapHasher.hxx>
#include <TopoDS.hxx>
#include <TopoDS_Face.hxx>
#include <V3d.hxx>
#include <algorithm>
#include <cmath>
#include <cstring>
#include <functional>
#include <type_traits>

#if defined(__APPLE__)
#define GL_SILENCE_DEPRECATION
#include <OpenGL/OpenGL.h>
#endif

namespace ocam::gui {
namespace {

unsigned int toOcctButtons(Qt::MouseButtons buttons) {
    unsigned int result = Aspect_VKeyMouse_NONE;
    if (buttons & Qt::LeftButton) {
        result |= Aspect_VKeyMouse_LeftButton;
    }
    if (buttons & Qt::MiddleButton) {
        result |= Aspect_VKeyMouse_MiddleButton;
    }
    if (buttons & Qt::RightButton) {
        result |= Aspect_VKeyMouse_RightButton;
    }
    return result;
}

unsigned int toOcctModifiers(Qt::KeyboardModifiers modifiers) {
    unsigned int result = Aspect_VKeyFlags_NONE;
    if (modifiers & Qt::ShiftModifier) {
        result |= Aspect_VKeyFlags_SHIFT;
    }
    if (modifiers & Qt::ControlModifier) {
        result |= Aspect_VKeyFlags_CTRL;
    }
    if (modifiers & Qt::AltModifier) {
        result |= Aspect_VKeyFlags_ALT;
    }
    return result;
}

#if defined(__APPLE__)
/// OpenCASCADE asks macOS for an accelerated OpenGL renderer and nothing else. A virtual Mac has
/// only Apple's software renderer.
bool hasAcceleratedOpenGl() {
    const CGLPixelFormatAttribute wanted[] = {kCGLPFAAccelerated, kCGLPFADoubleBuffer,
                                              static_cast<CGLPixelFormatAttribute>(0)};
    CGLPixelFormatObj format = nullptr;
    GLint screens = 0;
    CGLChoosePixelFormat(wanted, &format, &screens);
    if (!format) {
        return false;
    }
    CGLDestroyPixelFormat(format);
    return true;
}
#endif

// Aspect_Drawable is a pointer (HWND, NSView*) on Windows and macOS but an integer (X11 Window)
// on Linux; WId is always an integer.
template <typename Drawable = Aspect_Drawable> Drawable toDrawable(WId id) {
    if constexpr (std::is_pointer_v<Drawable>) {
        return reinterpret_cast<Drawable>(id);
    } else {
        return static_cast<Drawable>(id);
    }
}

const char* surfaceTypeName(GeomAbs_SurfaceType type) {
    switch (type) {
    case GeomAbs_Plane:
        return QT_TRANSLATE_NOOP("ocam::gui::OcctView", "plane");
    case GeomAbs_Cylinder:
        return QT_TRANSLATE_NOOP("ocam::gui::OcctView", "cylinder");
    case GeomAbs_Cone:
        return QT_TRANSLATE_NOOP("ocam::gui::OcctView", "cone");
    case GeomAbs_Sphere:
        return QT_TRANSLATE_NOOP("ocam::gui::OcctView", "sphere");
    case GeomAbs_Torus:
        return QT_TRANSLATE_NOOP("ocam::gui::OcctView", "torus");
    case GeomAbs_BSplineSurface:
        return QT_TRANSLATE_NOOP("ocam::gui::OcctView", "B-spline surface");
    default:
        return QT_TRANSLATE_NOOP("ocam::gui::OcctView", "surface");
    }
}

QString describe(const TopoDS_Shape& shape, LengthUnit unit) {
    if (shape.ShapeType() == TopAbs_FACE) {
        const TopoDS_Face& face = TopoDS::Face(shape);
        BRepAdaptor_Surface surf(face, true);
        GProp_GProps props;
        BRepGProp::SurfaceProperties(face, props);
        QString text = QCoreApplication::translate("ocam::gui::OcctView", "Face: %1, area %2")
                           .arg(QCoreApplication::translate("ocam::gui::OcctView",
                                                            surfaceTypeName(surf.GetType())),
                                formatAreaBoth(props.Mass(), unit));
        if (surf.GetType() == GeomAbs_Cylinder) {
            text += QStringLiteral(", Ø %1").arg(
                formatLengthBoth(2.0 * surf.Cylinder().Radius(), unit));
        }
        return text;
    }
    if (shape.ShapeType() == TopAbs_EDGE) {
        GProp_GProps props;
        BRepGProp::LinearProperties(shape, props);
        const BRepAdaptor_Curve curve(TopoDS::Edge(shape));
        if (curve.GetType() == GeomAbs_Circle) {
            const double d = 2.0 * curve.Circle().Radius();
            const bool full =
                std::abs(curve.LastParameter() - curve.FirstParameter() - 2.0 * kPi) < 1e-6;
            return full ? QCoreApplication::translate("ocam::gui::OcctView", "Edge: circle, Ø %1")
                              .arg(formatLengthBoth(d, unit))
                        : QCoreApplication::translate("ocam::gui::OcctView",
                                                      "Edge: arc, Ø %1, R %2, length %3")
                              .arg(formatLengthBoth(d, unit), formatLengthBoth(d / 2.0, unit),
                                   formatLengthBoth(props.Mass(), unit));
        }
        return QCoreApplication::translate("ocam::gui::OcctView", "Edge: length %1")
            .arg(formatLengthBoth(props.Mass(), unit));
    }
    return QCoreApplication::translate("ocam::gui::OcctView", "Body selected");
}

/// A view cube whose clicks turn the view through a callback (in the setup's frame) instead of
/// the cube's own animation in world axes.
class SetupViewCube : public AIS_ViewCube {
    DEFINE_STANDARD_RTTI_INLINE(SetupViewCube, AIS_ViewCube)

public:
    std::function<void(V3d_TypeOfOrientation)> onClick;

    void HandleClick(const occ::handle<AIS_ViewCubeOwner>& owner) override {
        if (onClick && owner) {
            onClick(owner->MainOrientation());
        }
    }
};

} // namespace

OcctView::OcctView(QWidget* parent) : QWidget(parent) {
    setAttribute(Qt::WA_PaintOnScreen);
    setAttribute(Qt::WA_NoSystemBackground);
    setAttribute(Qt::WA_NativeWindow);
    setMouseTracking(true);
    setFocusPolicy(Qt::StrongFocus);
    setMinimumSize(320, 240);

    ChangeMouseGestureMap().Bind(Aspect_VKeyMouse_MiddleButton, AIS_MouseGesture_Pan);

    redrawAfterResize_.setSingleShot(true);
    redrawAfterResize_.setInterval(150);
    connect(&redrawAfterResize_, &QTimer::timeout, this, &OcctView::requestRedraw);
}

OcctView::~OcctView() {
    if (view_) {
        view_->Remove();
    }
}

QImage OcctView::picture() {
    ensureViewer();
    const qreal ratio = devicePixelRatioF();
    const int width = std::max(1, qRound(this->width() * ratio));
    const int height = std::max(1, qRound(this->height() * ratio));
    Image_PixMap image;
    try {
        if (!view_->ToPixMap(image, width, height) || image.Format() != Image_Format_RGB ||
            image.Width() != static_cast<std::size_t>(width) ||
            image.Height() != static_cast<std::size_t>(height)) {
            return {};
        }
    } catch (const Standard_Failure&) {
        return {};
    }
    QImage picture(width, height, QImage::Format_RGB888);
    if (picture.isNull()) {
        return {}; // no memory for it
    }
    // Row(0) is the top row whichever way the image is stored.
    for (int row = 0; row < height; ++row) {
        std::memcpy(picture.scanLine(row), image.Row(static_cast<std::size_t>(row)),
                    static_cast<std::size_t>(width) * 3);
    }
    picture.setDevicePixelRatio(ratio);
    return picture;
}

void OcctView::ensureViewer() {
    if (view_) {
        return;
    }
    occ::handle<Aspect_DisplayConnection> display = new Aspect_DisplayConnection();
    occ::handle<OpenGl_GraphicDriver> driver = new OpenGl_GraphicDriver(display, false);
#if defined(__APPLE__)
    driver->ChangeOptions().contextNoAccel = !hasAcceleratedOpenGl();
#endif

    viewer_ = view::makeViewer(driver);
    scene_ = std::make_unique<view::Scene>(viewer_);
    context_ = scene_->context();
    scene_->setColors(colors_.sceneColors());
    scene_->setStockTransparency(stockTransparency_);
    scene_->setStockShown(stockShown_);
    scene_->setPicking(picking_, pickKeepsStockModels_);
    scene_->setPickOutline(pickOutline_);
    scene_->setInProcessStock(inProcessStock_);
    scene_->setVertexPicking(vertexPicking_);

    window_ = new Aspect_NeutralWindow();
    window_->SetNativeHandle(toDrawable(winId()));
    updateWindowSize();

    view_ = viewer_->CreateView();
    view_->SetWindow(window_);
    applyViewColors(); // multisampling and the background
    view_->SetProj(isometricView());

    occ::handle<SetupViewCube> cube = new SetupViewCube();
    cube->onClick = [this](V3d_TypeOfOrientation o) {
        // The cube stands as the machine does: its sides are the world's.
        const gp_Dir proj = V3d::GetProjAxis(o);
        snapWorld(Vec3(proj.X(), proj.Y(), proj.Z()), true);
    };
    cube->SetSize(56.0);
    cube->SetBoxFacetExtension(6.0);
    cube->SetAxesPadding(4.0);
    cube->SetFontHeight(11.0);
    cube->SetBoxColor(Quantity_Color(0.62, 0.66, 0.72, Quantity_TOC_sRGB));
    cube->SetTextColor(Quantity_Color(0.10, 0.10, 0.12, Quantity_TOC_sRGB));
    cube->SetTransparency(0.15);
    cube->SetTransformPersistence(new Graphic3d_TransformPers(
        Graphic3d_TMF_TriedronPers, Aspect_TOTP_LEFT_LOWER, NCollection_Vec2<int>(90, 90)));
    context_->Display(cube, 0, 0, false);
    viewCube_ = cube;
}

void OcctView::updateWindowSize() {
    if (window_) {
        const qreal ratio = devicePixelRatioF();
        window_->SetSize(qRound(width() * ratio), qRound(height() * ratio));
    }
}

NCollection_Vec2<int> OcctView::devicePoint(const QPointF& p) const {
    const qreal ratio = devicePixelRatioF();
    return NCollection_Vec2<int>(qRound(p.x() * ratio), qRound(p.y() * ratio));
}

void OcctView::setModels(const std::vector<ViewModel>& models) {
    ensureViewer();
    if (scene_->setModels(models)) {
        view_->FitAll(0.05, false); // the first model appeared
    }
    requestRedraw();
}

void OcctView::setStock(const std::optional<document::StockShape>& stock,
                        const std::optional<document::StockLeft>& left) {
    ensureViewer();
    scene_->setStock(stock, left);
    requestRedraw();
}

void OcctView::setStockShown(bool on) {
    stockShown_ = on;
    if (!scene_) {
        return;
    }
    scene_->setStockShown(on);
    requestRedraw();
}

void OcctView::setPicking(bool on, bool keepStockModels) {
    picking_ = on;
    pickKeepsStockModels_ = keepStockModels;
    if (!scene_) {
        return;
    }
    scene_->setPicking(on, keepStockModels);
    requestRedraw();
}

void OcctView::setPickOutline(bool on) {
    pickOutline_ = on;
    if (!scene_) {
        return;
    }
    scene_->setPickOutline(on);
    requestRedraw();
}

void OcctView::setInProcessStock(bool on) {
    inProcessStock_ = on;
    if (!scene_) {
        return;
    }
    scene_->setInProcessStock(on);
    requestRedraw();
}

void OcctView::setWcs(const std::optional<document::Frame>& wcs) {
    ensureViewer();
    scene_->setWcs(wcs);
    requestRedraw();
}

void OcctView::setToolAxis(const std::optional<document::Frame>& frame, const QString& label) {
    ensureViewer();
    scene_->setToolAxis(frame, label.toStdString());
    requestRedraw();
}

void OcctView::setLimitRings(const std::vector<view::LimitRing>& rings) {
    ensureViewer();
    scene_->setLimitRings(rings);
    requestRedraw();
}

void OcctView::setHeightPlanes(const std::vector<view::HeightPlane>& planes) {
    ensureViewer();
    scene_->setHeightPlanes(planes);
    requestRedraw();
}

void OcctView::setDimensions(const std::vector<view::Dimension>& dimensions) {
    ensureViewer();
    scene_->setDimensions(dimensions);
    requestRedraw();
}

void OcctView::setToolpaths(const std::vector<ToolpathView>& paths) {
    ensureViewer();
    scene_->setToolpaths(paths);
    requestRedraw();
}

void OcctView::setSimulation(const std::optional<SimulationScene>& scene) {
    ensureViewer();
    scene_->setSimulation(scene);
    simulating_ = scene.has_value();
    // Outside the simulation and with the part still the view is the project's frame; with the
    // machine fixed it is the machine's. Changing between them, the camera goes with the frame so
    // the picture stays as it was (#152).
    const bool fixed = scene && scene->machineFixed;
    const Transform3 viewFromProject = fixed ? scene->viewFromProject : Transform3::Identity();
    if (fixed != machineFixed_) {
        AbortViewAnimation();
        const Transform3 carry = viewFromProject * simViewFromProject_.inverse();
        view_->Camera()->Transform(view::toTrsf(carry));
        if (orbitUp_) {
            orbitUp_ = Vec3(carry.linear() * *orbitUp_); // the orbit's up goes with it
        }
        machineFixed_ = fixed;
    }
    simViewFromProject_ = viewFromProject;
    // Standard views as the simulated machine stands, whatever its rotary axes are at (#118).
    const std::optional<Mat3> machineAxes = scene ? scene->machineAxes : std::nullopt;
    if (machineAxes.has_value() != machineAxes_.has_value() ||
        (machineAxes && !machineAxes->isApprox(*machineAxes_))) {
        machineAxes_ = machineAxes;
        placeCube();
    }
    requestRedraw();
}

void OcctView::lookFrom(const Vec3& eye, const Vec3& up) {
    ensureViewer();
    view_->SetProj(eye.x(), eye.y(), eye.z());
    view_->SetUp(up.x(), up.y(), up.z());
    orbitUp_ = up.normalized();
}

void OcctView::setMachine(const std::optional<MachineScene>& scene) {
    ensureViewer();
    scene_->setMachine(scene);
    requestRedraw();
}

void OcctView::moveSimulationTool(const Vec3& tip, const Vec3& axis) {
    if (!scene_) {
        return;
    }
    scene_->moveSimulationTool(tip, axis);
    requestRedraw();
}

void OcctView::selectShapes(const std::vector<PickedShape>& shapes) {
    if (!context_) {
        return;
    }
    context_->ClearSelected(false);
    for (const PickedShape& shape : shapes) {
        const view::MarkedShape wanted =
            scene_->shapeAsShown({shape.model, shape.type, shape.index});
        const auto it = scene_->models().find(wanted.model);
        if (it == scene_->models().end() || it->second.hidden) {
            continue;
        }
        const TopAbs_ShapeEnum kind = wanted.type == cad::SubShapeType::Face   ? TopAbs_FACE
                                      : wanted.type == cad::SubShapeType::Edge ? TopAbs_EDGE
                                                                               : TopAbs_VERTEX;
        NCollection_IndexedMap<TopoDS_Shape, TopTools_ShapeMapHasher> subShapes;
        TopExp::MapShapes(cad::occtShape(it->second.model), kind, subShapes);
        if (wanted.index < 1 || wanted.index > subShapes.Extent()) {
            continue;
        }
        const TopoDS_Shape& target = subShapes(wanted.index);
        // The owner of that sub-shape in the object's face or edge selection.
        const occ::handle<SelectMgr_Selection>& selection =
            it->second.ais->Selection(AIS_Shape::SelectionMode(kind));
        if (selection.IsNull()) {
            continue;
        }
        for (const auto& entity : selection->Entities()) {
            const auto owner =
                occ::down_cast<StdSelect_BRepOwner>(entity->BaseSensitive()->OwnerId());
            if (owner && owner->Shape().TShape() == target.TShape()) {
                context_->AddOrRemoveSelected(owner, false);
                break;
            }
        }
    }
    requestRedraw();
}

void OcctView::markShapes(const std::vector<PickedShape>& shapes) {
    ensureViewer();
    std::vector<view::MarkedShape> marks;
    for (const PickedShape& s : shapes) {
        marks.push_back({s.model, s.type, s.index});
    }
    scene_->setMarkedShapes(marks);
    requestRedraw();
}

void OcctView::highlightShapes(const std::vector<PickedShape>& shapes) {
    ensureViewer();
    std::vector<view::MarkedShape> marks;
    for (const PickedShape& s : shapes) {
        marks.push_back({s.model, s.type, s.index});
    }
    scene_->setHighlightedShapes(marks);
    requestRedraw();
}

void OcctView::setContourRuns(const std::vector<view::ContourRunMark>& runs) {
    ensureViewer();
    scene_->setContourRuns(runs);
    requestRedraw();
}

void OcctView::setOutlineHover(OutlineFn outline) {
    outlineHover_ = std::move(outline);
    clearOutlineHover();
}

occ::handle<SelectMgr_EntityOwner> OcctView::edgeOwner(const Uuid& model, int index) const {
    if (!scene_) {
        return {};
    }
    const view::MarkedShape edge = scene_->shapeAsShown({model, cad::SubShapeType::Edge, index});
    const auto it = scene_->models().find(edge.model);
    if (it == scene_->models().end()) {
        return {};
    }
    NCollection_IndexedMap<TopoDS_Shape, TopTools_ShapeMapHasher> edges;
    TopExp::MapShapes(cad::occtShape(it->second.model), TopAbs_EDGE, edges);
    if (edge.index < 1 || edge.index > edges.Extent()) {
        return {};
    }
    const occ::handle<SelectMgr_Selection>& selection =
        it->second.ais->Selection(AIS_Shape::SelectionMode(TopAbs_EDGE));
    if (selection.IsNull()) {
        return {};
    }
    for (const auto& entity : selection->Entities()) {
        const auto owner = occ::down_cast<StdSelect_BRepOwner>(entity->BaseSensitive()->OwnerId());
        if (owner && owner->Shape().TShape() == edges(edge.index).TShape()) {
            return occ::handle<SelectMgr_EntityOwner>(owner);
        }
    }
    return {};
}

void OcctView::showHoverHighlight(const std::vector<occ::handle<SelectMgr_EntityOwner>>& extra) {
    // Mouse highlighting lives in the immediate layer, which hover redraws refresh; restarting it
    // drops the context's own highlight, so the detected owner is drawn again with the extra ones.
    const occ::handle<PrsMgr_PresentationManager>& pm = context_->MainPrsMgr();
    const occ::handle<Prs3d_Drawer>& style =
        context_->HighlightStyle(Prs3d_TypeOfHighlight_LocalDynamic);
    pm->BeginImmediateDraw();
    if (context_->HasDetected() && !context_->DetectedOwner()->IsSelected()) {
        context_->DetectedOwner()->HilightWithColor(pm, style);
    }
    for (const auto& owner : extra) {
        owner->HilightWithColor(pm, style);
    }
    pm->EndImmediateDraw(viewer_);
}

void OcctView::clearOutlineHover() {
    const bool had = !hoverOwners_.empty();
    hoverOwners_.clear();
    hoverKey_ = {Uuid(), 0};
    if (had && context_) {
        showHoverHighlight({});
    }
}

void OcctView::handleMoveTo(const occ::handle<AIS_InteractiveContext>& context,
                            const occ::handle<V3d_View>& view) {
    AIS_ViewController::handleMoveTo(context, view);
    updateOutlineHover();
}

void OcctView::updateOutlineHover() {
    if (!context_ || !outlineHover_) {
        return;
    }
    // The edge under the cursor, unless Shift asks for single edges.
    std::pair<Uuid, int> key{Uuid(), 0};
    const bool shift = QGuiApplication::queryKeyboardModifiers().testFlag(Qt::ShiftModifier);
    if (!shift && context_->HasDetected()) {
        const auto owner = occ::down_cast<StdSelect_BRepOwner>(context_->DetectedOwner());
        if (owner && owner->Shape().ShapeType() == TopAbs_EDGE) {
            for (const auto& [id, shown] : scene_->models()) {
                if (owner->Selectable() != shown.ais) {
                    continue;
                }
                NCollection_IndexedMap<TopoDS_Shape, TopTools_ShapeMapHasher> edges;
                TopExp::MapShapes(cad::occtShape(shown.model), TopAbs_EDGE, edges);
                for (int i = 1; i <= edges.Extent(); ++i) {
                    if (edges(i).TShape() == owner->Shape().TShape()) {
                        const view::MarkedShape edge =
                            scene_->shapeInProject({id, cad::SubShapeType::Edge, i});
                        key = {edge.model, edge.index};
                        break;
                    }
                }
            }
        }
    }
    if (key == hoverKey_) {
        return;
    }
    clearOutlineHover();
    hoverKey_ = key;
    if (key.second == 0) {
        outlineHover_(key.first, 0); // nothing hovered now
        return;
    }
    for (const int index : outlineHover_(key.first, key.second)) {
        if (index == key.second) {
            continue; // the detected owner itself
        }
        const auto owner = edgeOwner(key.first, index);
        if (owner && !owner->IsSelected()) {
            hoverOwners_.push_back(owner);
        }
    }
    if (!hoverOwners_.empty()) {
        showHoverHighlight(hoverOwners_);
    }
}

void OcctView::setVertexPicking(bool on) {
    vertexPicking_ = on;
    if (scene_) {
        scene_->setVertexPicking(on);
    }
}

void OcctView::setStockTransparency(double transparency) {
    stockTransparency_ = transparency;
    if (!scene_) {
        return;
    }
    scene_->setStockTransparency(transparency);
    requestRedraw();
}

void OcctView::setColors(const ViewColors& colors) {
    if (colors == colors_) {
        return;
    }
    colors_ = colors;
    if (!scene_) {
        return; // applied when the viewer is made
    }
    applyViewColors();
    scene_->setColors(colors_.sceneColors());
    requestRedraw();
}

void OcctView::applyViewColors() {
    if (view_) {
        view::styleView(view_, colors_.sceneColors());
    }
}

std::vector<std::pair<Uuid, int>> OcctView::selectedFaces() const {
    std::vector<std::pair<Uuid, int>> result;
    for (const PickedShape& s : selectedShapes()) {
        if (s.type == cad::SubShapeType::Face) {
            result.emplace_back(s.model, s.index);
        }
    }
    return result;
}

std::vector<OcctView::PickedShape> OcctView::selectedShapes() const {
    std::vector<PickedShape> result;
    if (!context_) {
        return result;
    }
    for (context_->InitSelected(); context_->MoreSelected(); context_->NextSelected()) {
        if (!context_->HasSelectedShape()) {
            continue;
        }
        const TopoDS_Shape picked = context_->SelectedShape();
        const TopAbs_ShapeEnum kind = picked.ShapeType();
        if (kind != TopAbs_FACE && kind != TopAbs_EDGE && kind != TopAbs_VERTEX) {
            continue;
        }
        const occ::handle<AIS_InteractiveObject> owner = context_->SelectedInteractive();
        for (const auto& [id, shown] : scene_->models()) {
            if (shown.ais != owner) {
                continue;
            }
            // Match on the underlying geometry (TShape): the picked sub-shape may carry the
            // presentation location. Indices follow cad::subShapeCount's TopExp map order.
            NCollection_IndexedMap<TopoDS_Shape, TopTools_ShapeMapHasher> shapes;
            TopExp::MapShapes(cad::occtShape(shown.model), kind, shapes);
            for (int i = 1; i <= shapes.Extent(); ++i) {
                if (shapes(i).TShape() == picked.TShape()) {
                    const view::MarkedShape shape =
                        scene_->shapeInProject({id,
                                                kind == TopAbs_FACE   ? cad::SubShapeType::Face
                                                : kind == TopAbs_EDGE ? cad::SubShapeType::Edge
                                                                      : cad::SubShapeType::Vertex,
                                                i});
                    result.push_back({shape.model, shape.type, shape.index});
                    break;
                }
            }
        }
    }
    return result;
}

void OcctView::fitBox(const geom3d::Aabb3& box) {
    if (!view_ || box.isEmpty()) {
        return;
    }
    Bnd_Box b;
    b.Update(box.min.x(), box.min.y(), box.min.z(), box.max.x(), box.max.y(), box.max.z());
    view_->FitAll(b, 0.05, false);
    requestRedraw();
}

void OcctView::fitAll() {
    if (view_) {
        view_->FitAll(0.05, false);
        requestRedraw();
    }
}

bool OcctView::setReferenceFrame(const Mat3& axes, const Mat3& standing,
                                 machine::IsometricSide isometric) {
    ensureViewer();
    const bool turned = !standing.isApprox(standing_);
    const bool side = isometric != isometric_;
    isometric_ = isometric;
    if (axes.isApprox(reference_) && !turned) {
        return side;
    }
    reference_ = axes;
    standing_ = standing;
    if (turned) {
        labelCube();
    }
    placeCube();
    return turned || side;
}

void OcctView::placeCube() {
    // The cube stands as the machine does (its Top up, its Front towards the operator); its triad
    // names the machine's axes along the world's right, back and up.
    Transform3 rotation = Transform3::Identity();
    rotation.linear() = referenceAxes() * standing_;
    viewCube_->SetLocalTransformation(view::toTrsf(rotation));
    context_->Redisplay(viewCube_, false);
    orbitUp_.reset(); // the machine's up as it stands in the new frame
    requestRedraw();
}

V3d_TypeOfOrientation OcctView::isometricView(bool rear) const noexcept {
    return view::isometricView(isometric_, rear);
}

namespace {

/// The machine axis along a column of a standing ("Z", "-Y"): a signed unit axis.
TCollection_AsciiString axisName(const Vec3& column) {
    int i = 0;
    column.cwiseAbs().maxCoeff(&i);
    const char* names[] = {"X", "Y", "Z"};
    return TCollection_AsciiString(column[i] < 0.0 ? "-" : "") + names[i];
}

} // namespace

void OcctView::labelCube() {
    if (auto* cube = dynamic_cast<AIS_ViewCube*>(viewCube_.get())) {
        cube->SetAxesLabels(axisName(standing_.col(0)), axisName(standing_.col(1)),
                            axisName(standing_.col(2)));
    }
}

void OcctView::lookFromWorld(const Vec3& eye) {
    const Mat3 world = referenceAxes() * standing_;
    lookFrom(world * eye, world.col(2));
}

void OcctView::snapView(V3d_TypeOfOrientation orientation, bool animate) {
    const gp_Dir proj = V3d::GetProjAxis(orientation);
    snapWorld(Vec3(proj.X(), proj.Y(), proj.Z()), animate);
}

void OcctView::snapIsometric(const Mat3& axes, bool animate) {
    const gp_Dir proj = V3d::GetProjAxis(isometricView());
    snapCamera(axes * standing_, Vec3(proj.X(), proj.Y(), proj.Z()), animate);
}

void OcctView::snapWorld(const Vec3& worldEye, bool animate) {
    snapCamera(referenceAxes() * standing_, worldEye, animate);
}

void OcctView::snapCamera(const Mat3& world, const Vec3& worldEye, bool animate) {
    ensureViewer();
    const occ::handle<Graphic3d_Camera> start = new Graphic3d_Camera(view_->Camera());
    // As render() turns its camera (libs/view).
    view::lookFromWorld(*view_->Camera(), world, worldEye);
    orbitUp_ = Vec3(world.col(2));
    view_->FitAll(0.05, false);
    const occ::handle<Graphic3d_Camera> end = new Graphic3d_Camera(view_->Camera());
    if (animate) {
        view_->Camera()->Copy(start);
        AbortViewAnimation();
        ViewAnimation()->SetView(view_);
        ViewAnimation()->SetCameraStart(start);
        ViewAnimation()->SetCameraEnd(end);
        ViewAnimation()->SetOwnDuration(0.3);
        ViewAnimation()->StartTimer(0.0, 1.0, true, false);
    }
    requestRedraw();
}

Vec3 OcctView::orbitUp() const {
    return orbitUp_.value_or(Vec3((referenceAxes() * standing_).col(2)));
}

gp_Pnt OcctView::orbitCentre(const NCollection_Vec2<int>& cursor) const {
    // The nearest model or machine part under the cursor (the view cube and other objects
    // drawn at a fixed place on the screen are not in the scene).
    const occ::handle<StdSelect_ViewerSelector3d>& selector = context_->MainSelector();
    selector->Pick(cursor.x(), cursor.y(), view_);
    const auto finite = [](const gp_Pnt& p) {
        return !Precision::IsInfinite(p.X()) && !Precision::IsInfinite(p.Y()) &&
               !Precision::IsInfinite(p.Z());
    };
    for (int i = 1; i <= selector->NbPicked(); ++i) {
        const occ::handle<SelectMgr_EntityOwner> owner = selector->Picked(i);
        if (owner.IsNull() || !owner->HasSelectable() ||
            !owner->Selectable()->TransformPersistence().IsNull()) {
            continue;
        }
        const SelectMgr_SortCriterion& picked = selector->PickedData(i);
        const gp_Pnt at = Precision::IsInfinite(picked.Depth)
                              ? picked.Point
                              : selector->GetManager().DetectedPoint(picked.Depth);
        if (finite(at)) {
            return at;
        }
    }
    // Nothing to pick there (a toolpath, the stock, the simulated stock): the middle of what the
    // cursor's line of sight crosses of what is shown.
    const occ::handle<Graphic3d_Camera>& camera = view_->Camera();
    const Bnd_Box box = view_->View()->MinMaxValues(false);
    if (box.IsVoid()) {
        return camera->Center();
    }
    double lo[3], hi[3];
    box.Get(lo[0], lo[1], lo[2], hi[0], hi[1], hi[2]);
    double x = 0.0, y = 0.0, z = 0.0, dx = 0.0, dy = 0.0, dz = 0.0;
    view_->ConvertWithProj(cursor.x(), cursor.y(), x, y, z, dx, dy, dz);
    const double from[3] = {x, y, z};
    const double along[3] = {dx, dy, dz};
    double tMin = -Precision::Infinite();
    double tMax = Precision::Infinite();
    for (int a = 0; a < 3 && tMin <= tMax; ++a) {
        if (std::abs(along[a]) < 1e-12) {
            if (from[a] < lo[a] || from[a] > hi[a]) {
                tMax = tMin - 1.0; // parallel to this slab and outside it
            }
            continue;
        }
        const double t0 = (lo[a] - from[a]) / along[a];
        const double t1 = (hi[a] - from[a]) / along[a];
        tMin = std::max(tMin, std::min(t0, t1));
        tMax = std::min(tMax, std::max(t0, t1));
    }
    if (tMin <= tMax) {
        const double t = 0.5 * (tMin + tMax);
        return gp_Pnt(x + t * dx, y + t * dy, z + t * dz);
    }
    // Off everything shown: the middle of the view, at the depth of the middle of what is shown.
    const gp_Pnt middle((lo[0] + hi[0]) / 2.0, (lo[1] + hi[1]) / 2.0, (lo[2] + hi[2]) / 2.0);
    const gp_Vec direction(camera->Direction());
    return camera->Center().Translated(direction * gp_Vec(camera->Center(), middle).Dot(direction));
}

gp_Pnt OcctView::GravityPoint(const occ::handle<AIS_InteractiveContext>& /*context*/,
                              const occ::handle<V3d_View>& /*view*/) {
    ResetPreviousMoveTo(); // the pick below replaced what the cursor had detected
    return orbitCentre(NCollection_Vec2<int>(static_cast<int>(myGL.OrbitRotation.PointStart.x()),
                                             static_cast<int>(myGL.OrbitRotation.PointStart.y())));
}

void OcctView::handleOrbitRotation(const occ::handle<V3d_View>& view, const gp_Pnt& centre,
                                   bool lockZUp) {
    if (myGL.OrbitRotation.ToStart) {
        orbit_.turntable = turntableOrbit();
    }
    if (!orbit_.turntable) {
        AIS_ViewController::handleOrbitRotation(view, centre, lockZUp);
        return;
    }
    if (!ToAllowRotation()) {
        return;
    }
    const occ::handle<Graphic3d_Camera>& camera = view->Camera();
    if (myGL.OrbitRotation.ToStart) {
        const Vec3 up = orbitUp();
        orbit_.centre = centre;
        orbit_.eye = camera->Eye();
        orbit_.target = camera->Center();
        orbit_.keepUp = gp_Dir(up.x(), up.y(), up.z());
        // The up carried round to the poles: the kept up as it shows, so a view a free orbit
        // rolled over does not roll at a pole; the camera's own up when starting at one.
        const gp_Vec sight(camera->Direction());
        const gp_Vec level = gp_Vec(orbit_.keepUp) - sight * sight.Dot(gp_Vec(orbit_.keepUp));
        orbit_.up = level.Magnitude() > 1e-6 ? gp_Dir(level) : camera->Up();
        orbit_.last = myGL.OrbitRotation.PointStart;
        orbit_.turn = 0.0;
        // How far the view looks down (negative: up) from level, about the up it keeps.
        orbit_.startTilt =
            std::asin(std::clamp(-camera->Direction().Dot(orbit_.keepUp), -1.0, 1.0));
        orbit_.tilt = orbit_.startTilt;
        view->Invalidate();
    }
    if (!myGL.OrbitRotation.ToRotate) {
        return;
    }
    AbortViewAnimation();
    // Half a turn across the view's shorter side. Across: turn about the up; down: look further
    // down, no further than straight down or straight up (one step at a time, so a drag past a
    // pole turns back as soon as the cursor does).
    int width = 0, height = 0;
    view->Window()->Size(width, height);
    const double perPixel = kPi / std::max(1, std::min(width, height));
    const NCollection_Vec2<double> to = myGL.OrbitRotation.PointTo;
    orbit_.turn -= (to.x() - orbit_.last.x()) * perPixel;
    orbit_.tilt =
        std::clamp(orbit_.tilt + (to.y() - orbit_.last.y()) * perPixel, -kPi / 2.0, kPi / 2.0);
    orbit_.last = to;

    // The camera where the drag started, tilted about its level side and turned about the up.
    const gp_Vec keepUp(orbit_.keepUp);
    const gp_Vec startDirection(orbit_.eye, orbit_.target);
    // The level side from the kept up, not the camera's up: a view rolled over (by a free orbit)
    // must tilt the same way. Looking straight along the up, the camera's own up, made level.
    gp_Vec side = startDirection.Crossed(keepUp);
    if (side.Magnitude() < 1e-9 * startDirection.Magnitude()) {
        side = startDirection.Crossed(gp_Vec(orbit_.up));
        side -= keepUp * side.Dot(keepUp);
    }
    gp_Trsf move;
    move.SetRotation(gp_Ax1(orbit_.centre, orbit_.keepUp), orbit_.turn);
    if (side.Magnitude() > 1e-9) {
        gp_Trsf tilt;
        tilt.SetRotation(gp_Ax1(orbit_.centre, gp_Dir(side)), orbit_.startTilt - orbit_.tilt);
        move.Multiply(tilt); // tilted first, then turned
    }
    const gp_Pnt eye = orbit_.eye.Transformed(move);
    const gp_Pnt target = orbit_.target.Transformed(move);
    // Up the view: the kept up as it shows (no roll); looking straight down or up, the camera's
    // own up carried round.
    const gp_Vec direction = gp_Vec(eye, target).Normalized();
    const gp_Vec level = keepUp - direction * keepUp.Dot(direction);
    const gp_Dir up = level.Magnitude() > 1e-6 ? gp_Dir(level) : orbit_.up.Transformed(move);
    camera->SetUp(up);
    camera->SetEyeAndCenter(eye, target);
    camera->OrthogonalizeUp();
    view->Invalidate();
}

void OcctView::setBusyText(const QString& text) {
    ensureViewer();
    scene_->setBusyText(text.toStdString());
    requestRedraw();
}

void OcctView::requestRedraw() {
    // Presentations changed: the whole frame must be redrawn, not only the immediate layer
    // that mouse highlighting uses.
    if (view_) {
        view_->Invalidate();
    }
    update();
}

void OcctView::paintEvent(QPaintEvent* /*event*/) {
    ensureViewer();
    view_->InvalidateImmediate();
    FlushViewEvents(context_, view_, true);
}

void OcctView::resizeEvent(QResizeEvent* /*event*/) {
    if (view_) {
        updateWindowSize();
        view_->MustBeResized();
        // A turn under way copies its own cameras into the view's, their aspect included: without
        // the new one it would bring the old shape back (#584).
        if (const auto& turn = ViewAnimation(); !turn->IsStopped()) {
            const double aspect = view_->Camera()->Aspect();
            turn->CameraStart()->SetAspect(aspect);
            turn->CameraEnd()->SetAspect(aspect);
        }
        update();
        redrawAfterResize_.start();
    }
}

void OcctView::mousePressEvent(QMouseEvent* event) {
    if (UpdateMouseButtons(devicePoint(event->position()), toOcctButtons(event->buttons()),
                           toOcctModifiers(event->modifiers()), false)) {
        update();
    }
}

void OcctView::mouseDoubleClickEvent(QMouseEvent* event) {
    doubleClick_ = true; // its release is the second click
    mousePressEvent(event);
}

void OcctView::mouseReleaseEvent(QMouseEvent* event) {
    lastClickShift_ = event->modifiers().testFlag(Qt::ShiftModifier);
    lastClickDouble_ = doubleClick_;
    doubleClick_ = false;
    if (UpdateMouseButtons(devicePoint(event->position()), toOcctButtons(event->buttons()),
                           toOcctModifiers(event->modifiers()), false)) {
        update();
    }
}

void OcctView::mouseMoveEvent(QMouseEvent* event) {
    if (UpdateMousePosition(devicePoint(event->position()), toOcctButtons(event->buttons()),
                            toOcctModifiers(event->modifiers()), false)) {
        update();
    }
}

void OcctView::wheelEvent(QWheelEvent* event) {
    // One notch (120 units) is one zoom step.
    if (UpdateZoom(
            Aspect_ScrollDelta(devicePoint(event->position()), event->angleDelta().y() / 120.0))) {
        update();
    }
}

void OcctView::handleViewRedraw(const occ::handle<AIS_InteractiveContext>& context,
                                const occ::handle<V3d_View>& view) {
    AIS_ViewController::handleViewRedraw(context, view);
    if (toAskNextFrame()) {
        // Continue animations (e.g. smooth zoom) on the next event loop iteration.
        QMetaObject::invokeMethod(this, qOverload<>(&QWidget::update), Qt::QueuedConnection);
    }
}

void OcctView::OnObjectDragged(const occ::handle<AIS_InteractiveContext>& context,
                               const occ::handle<V3d_View>& view, AIS_DragAction action) {
    const occ::handle<AIS_InteractiveObject> before = myDragObject;
    AIS_ViewController::OnObjectDragged(context, view, action);
    const occ::handle<AIS_InteractiveObject> dragged = before ? before : myDragObject;
    if (!scene_ || !scene_->isHandle(dragged)) {
        return;
    }
    switch (action) {
    case AIS_DragAction_Start:
        // Taken (OCCT holds it as the dragged object): it stays as it is until let go.
        scene_->setHandleDragging(!myDragObject.IsNull());
        break;
    case AIS_DragAction_Confirmed:
        scene_->setHandleDragging(true);
        break;
    case AIS_DragAction_Update:
        emit machineHandleDragged(scene_->handleMove(), false);
        break;
    case AIS_DragAction_Stop:
    case AIS_DragAction_Abort: {
        const Transform3 move =
            action == AIS_DragAction_Stop ? scene_->handleMove() : Transform3::Identity();
        scene_->setHandleDragging(false);
        emit machineHandleDragged(move, true);
        break;
    }
    }
}

bool OcctView::emitMachinePick(const occ::handle<AIS_InteractiveContext>& context) {
    context->InitSelected();
    if (!context->MoreSelected() || !scene_) {
        return false;
    }
    const int index = scene_->machinePartIndex(context->SelectedInteractive());
    if (index < 0) {
        return false;
    }
    const gp_Pnt at = context->MainSelector()->NbPicked() > 0
                          ? context->MainSelector()->PickedPoint(1)
                          : gp_Pnt(0, 0, 0);
    const cad::Model solid = scene_->machineSolid(index);
    if (!solid.isNull() && context->HasSelectedShape()) {
        const TopoDS_Shape sub = context->SelectedShape();
        const int subIndex = cad::subShapeIndex(solid, sub);
        if (subIndex > 0) {
            const cad::SubShapeType type = sub.ShapeType() == TopAbs_FACE ? cad::SubShapeType::Face
                                           : sub.ShapeType() == TopAbs_EDGE
                                               ? cad::SubShapeType::Edge
                                               : cad::SubShapeType::Vertex;
            context->ClearSelected(false);
            emit machineShapeClicked(index, static_cast<int>(type), subIndex, at.X(), at.Y(),
                                     at.Z());
        }
    }
    context->ClearSelected(false); // the owner of the scene highlights it
    emit machinePartPicked(index);
    emit machinePartClicked(index, at.X(), at.Y(), at.Z());
    return true;
}

void OcctView::OnSelectionChanged(const occ::handle<AIS_InteractiveContext>& context,
                                  const occ::handle<V3d_View>& /*view*/) {
    lastPick_.reset();
    if (context->MainSelector()->NbPicked() > 0) {
        const gp_Pnt at = context->MainSelector()->PickedPoint(1);
        lastPick_ = Vec3(at.X(), at.Y(), at.Z());
    }
    context->InitSelected();
    if (emitMachinePick(context)) {
        return;
    }
    if (!context->MoreSelected() || !context->HasSelectedShape()) {
        emit selectionChanged(QString());
        return;
    }
    emit selectionChanged(describeSelected(context));
}

QString OcctView::describeSelected(const occ::handle<AIS_InteractiveContext>& context) const {
    return describe(context->SelectedShape(), unit_);
}

} // namespace ocam::gui
