// SPDX-FileCopyrightText: OxCAM contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#include "ocam/view/Scene.hpp"

#include "ocam/view/Occt.hpp"
#include "ocam/view/SimPrs.hpp"
#include "ocam/view/ToolpathPrs.hpp"

#include <ocam/cad/Primitives.hpp>
#include <ocam/cad/occt/ShapeAccess.hpp>
#include <ocam/document/Workholding.hpp>
#include <ocam/foundation/Error.hpp>
#include <ocam/sim/Surface.hpp>

#include <AIS_ColoredShape.hxx>
#include <AIS_Point.hxx>
#include <AIS_TextLabel.hxx>
#include <AIS_Trihedron.hxx>
#include <Geom_Axis2Placement.hxx>
#include <Geom_CartesianPoint.hxx>
#include <Graphic3d_TransformPers.hxx>
#include <Prs3d_ArrowAspect.hxx>
#include <Prs3d_DimensionAspect.hxx>
#include <Prs3d_Drawer.hxx>
#include <Prs3d_LineAspect.hxx>
#include <Prs3d_PointAspect.hxx>
#include <Prs3d_ShadingAspect.hxx>
#include <Prs3d_TextAspect.hxx>
#include <PrsDim_AngleDimension.hxx>
#include <PrsDim_DiameterDimension.hxx>
#include <PrsDim_LengthDimension.hxx>
#include <PrsDim_RadiusDimension.hxx>
#include <Standard_Failure.hxx>
#include <TopoDS_Iterator.hxx>
#include <V3d_AmbientLight.hxx>
#include <V3d_DirectionalLight.hxx>
#include <algorithm>
#include <cmath>
#include <gp_Ax2.hxx>
#include <gp_Ax3.hxx>
#include <gp_Circ.hxx>
#include <gp_Pln.hxx>
#include <map>
#include <numbers>
#include <span>

namespace ocam::view {
namespace {

/// Selected machine parts in the machine library's preview.
constexpr std::uint32_t kHighlightColour = 0x2EC4FF;
/// An inspection measurement's dimension (#438): apart from the part and from the selection
/// colour its features are highlighted in.
constexpr std::uint32_t kDimensionColour = 0x2EC4FF;
/// A model see-through over the simulated stock.
constexpr double kGhostTransparency = 0.6;
/// A stock model, as the stock overlay of other stock shapes (setStock).
constexpr double kStockModelTransparency = 0.75;

/// The surface of simulated stock, with an edge along each of its sharp edges. Null when nothing is
/// left.
TopoDS_Shape leftShape(const sim::Stock& stock) {
    const sim::DisplayMesh mesh = sim::buildSurfaceMesh(stock, 250);
    return cad::meshShape(mesh.positions, mesh.normals, mesh.indices);
}

/// Whether a toolpath's pattern copies are where they were (#220).
bool sameTransforms(const std::vector<Transform3>& a, const std::vector<Transform3>& b) {
    return a.size() == b.size() &&
           std::equal(a.begin(), a.end(), b.begin(), [](const Transform3& x, const Transform3& y) {
               return x.isApprox(y, 1e-12);
           });
}

/// A label over everything that reads over the model and the lines: white text on an opaque box
/// of `colour`, two spaces either side, its left edge at `at` and centred on it vertically. The
/// heights (#195) and the rotary limits (#272) look alike this way.
occ::handle<AIS_TextLabel> overlayLabel(const Vec3& at, const std::string& text,
                                        std::uint32_t colour, double height) {
    occ::handle<AIS_TextLabel> label = new AIS_TextLabel();
    label->SetPosition(gp_Pnt(at.x(), at.y(), at.z()));
    label->SetHJustification(Graphic3d_HTA_LEFT);
    label->SetVJustification(Graphic3d_VTA_CENTER);
    label->SetHeight(height);
    label->SetColor(Quantity_Color(1.0, 1.0, 1.0, Quantity_TOC_sRGB));
    label->SetDisplayType(Aspect_TODT_SUBTITLE);
    label->SetColorSubTitle(quantity(colour));
    label->SetZLayer(Graphic3d_ZLayerId_Topmost);
    label->SetText(TCollection_ExtendedString(("  " + text + "  ").c_str(), true));
    return label;
}

gp_Pnt toPnt(const Vec3& p) {
    return gp_Pnt(p.x(), p.y(), p.z());
}

gp_Dir toDir(const Vec3& d) {
    return gp_Dir(d.x(), d.y(), d.z());
}

/// The OCCT dimension a measurement is drawn as (project frame), or null when its geometry
/// gives none.
occ::handle<PrsDim_Dimension> dimensionPrs(const Dimension& dimension) {
    using Kind = document::MeasurementDimension::Kind;
    const document::MeasurementDimension& g = dimension.geometry;
    occ::handle<PrsDim_Dimension> prs;
    double size = 0.0; // across what it measures
    try {
        switch (g.kind) {
        case Kind::Length: {
            occ::handle<PrsDim_LengthDimension> length = new PrsDim_LengthDimension(
                toPnt(g.first), toPnt(g.second), gp_Pln(gp_Ax3(toPnt(g.first), toDir(g.normal))));
            size = (g.second - g.first).norm();
            if (g.along.norm() > 0.0) {
                length->SetDirection(toDir(g.along));
                size = std::abs(g.along.dot(g.second - g.first));
            }
            prs = length;
            break;
        }
        case Kind::Diameter:
        case Kind::Radius: {
            const gp_Circ circle(
                gp_Ax2(toPnt(g.centre), toDir(g.normal), toDir(g.first - g.centre)), g.radius);
            if (g.kind == Kind::Diameter) {
                prs = new PrsDim_DiameterDimension(circle);
            } else {
                prs = new PrsDim_RadiusDimension(circle, toPnt(g.first));
            }
            size = g.kind == Kind::Diameter ? 2.0 * g.radius : g.radius;
            break;
        }
        case Kind::Angle:
            prs = new PrsDim_AngleDimension(toPnt(g.first), toPnt(g.centre), toPnt(g.second));
            size = (g.first - g.centre).norm();
            break;
        }
    } catch (const Standard_Failure&) {
        return {}; // degenerate geometry (a zero direction)
    }
    if (!prs || !prs->IsValid()) {
        return {};
    }
    prs->SetCustomValue(TCollection_ExtendedString(dimension.text.c_str(), true));
    // Arrows that fit what is measured, up to the usual size on a drawing.
    occ::handle<Prs3d_DimensionAspect> aspect = new Prs3d_DimensionAspect();
    aspect->MakeArrows3d(false);
    aspect->MakeText3d(false);
    aspect->ArrowAspect()->SetLength(std::clamp(0.15 * size, 0.2, 4.0));
    aspect->TextAspect()->SetHeight(16.0);
    prs->SetDimensionAspect(aspect);
    return prs;
}

} // namespace

occ::handle<V3d_Viewer> makeViewer(const occ::handle<Graphic3d_GraphicDriver>& driver) {
    occ::handle<V3d_Viewer> viewer = new V3d_Viewer(driver);
    // Ambient light plus a key light from the viewer's upper left: faces that point different
    // ways shade differently in every view (a light along the view axis lights the top, front
    // and side of a box alike in an isometric view, which flattens the simulated stock).
    occ::handle<V3d_AmbientLight> ambient = new V3d_AmbientLight(Quantity_NOC_WHITE);
    ambient->SetIntensity(0.45f);
    occ::handle<V3d_DirectionalLight> key =
        new V3d_DirectionalLight(gp_Dir(0.45, -0.6, -1.0), Quantity_NOC_WHITE, true);
    key->SetIntensity(0.75f);
    viewer->AddLight(ambient);
    viewer->AddLight(key);
    viewer->SetLightOn();
    return viewer;
}

void styleView(const occ::handle<V3d_View>& view, const Colors& colors) {
    // Multisampling smooths the edges of faces and lines.
    view->ChangeRenderingParams().NbMsaaSamples = 4;
    view->ChangeRenderingParams().IsAntialiasingEnabled = true;
    view->SetBgGradientColors(quantity(colors.backgroundTop), quantity(colors.backgroundBottom),
                              Aspect_GradientFillMethod_Vertical);
}

Scene::Scene(const occ::handle<V3d_Viewer>& viewer) {
    context_ = new AIS_InteractiveContext(viewer);
    context_->SetAutomaticHilight(true);
    // Edges and vertices are thin: pick them within a few pixels of the cursor (default 2).
    context_->SetPixelTolerance(5);
    // Selected items in strong orange, items under the cursor in light blue, with thick edges so
    // both stand out against the grey part.
    for (const auto type : {Prs3d_TypeOfHighlight_Selected, Prs3d_TypeOfHighlight_LocalSelected,
                            Prs3d_TypeOfHighlight_Dynamic, Prs3d_TypeOfHighlight_LocalDynamic}) {
        const bool selected =
            type == Prs3d_TypeOfHighlight_Selected || type == Prs3d_TypeOfHighlight_LocalSelected;
        const occ::handle<Prs3d_Drawer>& style = context_->HighlightStyle(type);
        style->SetMethod(Aspect_TOHM_COLOR);
        style->SetDisplayMode(AIS_Shaded);
        style->SetTransparency(selected ? 0.0f : 0.25f);
        style->SetZLayer(Graphic3d_ZLayerId_Top);
    }
    applyHighlightColours();
}

bool Scene::setModels(const std::vector<SceneModel>& models) {
    const bool wasEmpty = shown_.empty();

    // Remove models that are gone, whose geometry changed or that now take picks (or no longer
    // do: the selection mode is set when displayed).
    for (auto it = shown_.begin(); it != shown_.end();) {
        const auto found = std::find_if(models.begin(), models.end(), [&](const SceneModel& m) {
            return m.id == it->first && &m.model.impl() == &it->second.model.impl() &&
                   m.selectable == it->second.selectable && m.stock == it->second.stock &&
                   m.jawFloors == it->second.jawFloors &&
                   (!m.jawFloors || m.colour == it->second.colour);
        });
        if (found == models.end()) {
            context_->Remove(it->second.ais, false);
            it = shown_.erase(it);
        } else {
            ++it;
        }
    }
    for (const auto& m : models) {
        auto it = shown_.find(m.id);
        if (it == shown_.end()) {
            occ::handle<AIS_Shape> ais = m.jawFloors ? new AIS_ColoredShape(cad::occtShape(m.model))
                                                     : new AIS_Shape(cad::occtShape(m.model));
            // A matte material: the default one washes faces facing the viewer out to white.
            ais->SetMaterial(Graphic3d_MaterialAspect(Graphic3d_NameOfMaterial_Satin));
            // Parts in the colour the other models show in, fixtures in theirs, models with a
            // colour of their own in it.
            ais->SetColor(m.stock    ? quantity(colors_.stockBox)
                          : m.colour ? quantity(*m.colour & 0xFFFFFFu)
                                     : quantity(m.fixture ? colors_.fixture : modelColor_));
            if (m.stock) {
                ais->SetTransparency(kStockModelTransparency);
            }
            ais->Attributes()->SetFaceBoundaryDraw(true);
            colourEdges(ais);
            const ShownModel added{m.model,  m.placement, ais,      m.fixture, m.selectable,
                                   m.colour, m.stock,     m.hidden, m.of,      m.jawFloors};
            colourJaw(added);
            // The object's own display mode: re-displaying it after the simulation hid it would
            // otherwise fall back to the context default, wireframe.
            ais->SetDisplayMode(AIS_Shaded);
            if (m.selectable) {
                // Display with the selection mode: in OCCT 8 an object displayed without one is
                // not loaded into the selection manager, and activating a mode later does nothing.
                context_->Display(ais, AIS_Shaded, AIS_Shape::SelectionMode(TopAbs_FACE), false);
                activateSelection(ais); // edges too
            } else {
                context_->Display(ais, AIS_Shaded, -1, false);
            }
            context_->SetLocation(ais, TopLoc_Location(toTrsf(viewFromProject_ * m.placement)));
            if (!m.fixture && !m.stock && modelsGhosted_) {
                ghostModel(ais);
            }
            (void)showOrErase(shown_.emplace(m.id, added).first->second);
        } else {
            if (!it->second.placement.isApprox(m.placement)) {
                it->second.placement = m.placement;
                context_->SetLocation(it->second.ais,
                                      TopLoc_Location(toTrsf(viewFromProject_ * m.placement)));
            }
            if (!m.stock && (it->second.fixture != m.fixture || it->second.colour != m.colour)) {
                it->second.fixture = m.fixture;
                it->second.colour = m.colour;
                context_->SetColor(it->second.ais,
                                   m.colour ? quantity(*m.colour & 0xFFFFFFu)
                                            : quantity(m.fixture ? colors_.fixture : modelColor_),
                                   false);
            }
            it->second.hidden = m.hidden;
            it->second.of = m.of;
            (void)showOrErase(it->second);
        }
    }
    if (!marked_.empty() || !markPrs_.empty() || !highlighted_.empty() || !highlightPrs_.empty()) {
        showMarks(); // on the models as they are now
    }
    return wasEmpty && !shown_.empty();
}

void Scene::setStock(const std::optional<document::StockShape>& stock,
                     const std::optional<document::StockLeft>& left) {
    if (stock && left && stock_ && stockLeft_ && left->stock == stockLeft_->stock &&
        left->toProject.isApprox(stockLeft_->toProject, 1e-12)) {
        return; // drawn already
    }
    stockLeft_.reset();
    if (stock_) {
        context_->Remove(stock_, false);
        stock_.Nullify();
    }
    if (stockOutline_) {
        context_->Remove(stockOutline_, false);
        stockOutline_.Nullify();
    }
    if (const TopoDS_Shape asLeft = stock && left ? leftShape(*left->stock) : TopoDS_Shape();
        !asLeft.IsNull()) {
        occ::handle<AIS_Shape> ais = new AIS_Shape(asLeft);
        ais->SetLocalTransformation(toTrsf(left->toProject));
        ais->SetColor(quantity(colors_.stockBox));
        ais->SetTransparency(0.75);
        if (colors_.lines) {
            ais->Attributes()->SetWireAspect(
                new Prs3d_LineAspect(quantity(*colors_.lines), Aspect_TOL_SOLID, 2.0));
        }
        // Behind the part and the jaws where it lies against them.
        ais->SetPolygonOffsets(Aspect_POM_Fill, 2.0f, 8.0f);
        context_->Display(ais, AIS_Shaded, -1, false);
        context_->Deactivate(ais); // not selectable
        stock_ = ais;
        stockLeft_ = left;
        applyStockOverlay();
    } else if (stock) {
        cad::Model solid;
        // Prepared for a dovetail holding (DL-0113): the box with the tenon and slots, in its
        // own coordinates. When they cannot be made on it, the box (the setup's page says why).
        bool prepared = false;
        if (stock->kind == document::StockShape::Kind::Box && stock->prepared &&
            stock->prepared->problem.empty()) {
            try {
                solid = document::dovetailBlank(stock->prepared->tenon, stock->prepared->size);
                prepared = true;
            } catch (const Error&) {
                solid = {};
            }
        }
        if (prepared) {
            // made above
        } else if (stock->kind == document::StockShape::Kind::Box) {
            const Vec3 size = stock->box.size();
            if ((size.array() > 1e-9).all()) {
                solid = cad::boxSolid(stock->box.min, size);
            }
        } else if (stock->kind == document::StockShape::Kind::Hex) {
            if (stock->diameter > 0.0 && stock->length > 0.0) {
                // The bottom hexagon swept along the axis.
                const auto corners = stock->hexCorners();
                solid = cad::prismSolid(std::span<const Vec3>(corners.data(), 6),
                                        stock->axis.normalized() * stock->length);
            }
        } else if (stock->diameter > 0.0 && stock->length > 0.0) {
            solid = cad::cylinderSolid(stock->base, stock->axis, stock->diameter / 2.0,
                                       stock->length, stock->innerDiameter / 2.0);
        }
        const TopoDS_Shape shape = solid.isNull() ? TopoDS_Shape() : cad::occtShape(solid);
        if (!shape.IsNull()) {
            occ::handle<AIS_Shape> ais = new AIS_Shape(shape);
            if (prepared) {
                ais->SetLocalTransformation(toTrsf(stock->prepared->toProject()));
            } else if (stock->kind == document::StockShape::Kind::Box) {
                ais->SetLocalTransformation(toTrsf(stock->boxToProject())); // box coordinates
            }
            ais->SetColor(quantity(colors_.stockBox));
            ais->SetTransparency(0.75);
            ais->SetDisplayMode(AIS_Shaded);
            if (colors_.lines) {
                // Round stock would show its seam: setRoundStockOutline draws it instead.
                ais->Attributes()->SetFaceBoundaryDraw(stock->kind !=
                                                       document::StockShape::Kind::Cylinder);
                colourEdges(ais);
                // Behind the part where their faces meet, so the two do not mix there.
                ais->SetPolygonOffsets(Aspect_POM_Fill, 2.0f, 8.0f);
            }
            context_->Display(ais, AIS_Shaded, -1, false);
            context_->Deactivate(ais); // not selectable
            stock_ = ais;
            applyStockOverlay();
        }
    }
}

void Scene::colourJaw(const ShownModel& shown) const {
    const auto jaw = occ::down_cast<AIS_ColoredShape>(shown.ais);
    if (!jaw || shown.colour) {
        return;
    }
    const auto mixed = [&](std::uint32_t with, double share) {
        std::uint32_t out = 0;
        for (const int shift : {16, 8, 0}) {
            const double a = (colors_.fixture >> shift) & 0xFFu;
            const double b = (with >> shift) & 0xFFu;
            out |= static_cast<std::uint32_t>(std::lround(a + share * (b - a))) << shift;
        }
        return quantity(out);
    };
    const auto edges = [&](const occ::handle<Prs3d_Drawer>& drawer) {
        drawer->SetFaceBoundaryAspect(
            new Prs3d_LineAspect(mixed(0x000000, 0.85), Aspect_TOL_SOLID, 2.0));
    };
    jaw->SetColor(mixed(0xFFFFFF, 0.7));
    if (!shown.jawFloors->empty()) {
        std::vector<std::pair<cad::SubShapeType, int>> floors;
        for (const int face : *shown.jawFloors) {
            floors.emplace_back(cad::SubShapeType::Face, face);
        }
        const TopoDS_Shape faces = cad::subShapesCompound(shown.model, floors);
        for (TopoDS_Iterator it(faces); it.More(); it.Next()) {
            jaw->SetCustomColor(it.Value(), quantity(colors_.fixture));
            edges(jaw->CustomAspects(it.Value()));
        }
    }
    edges(jaw->Attributes());
}

void Scene::colourEdges(const occ::handle<AIS_Shape>& shape) const {
    if (colors_.lines) {
        shape->Attributes()->SetFaceBoundaryAspect(
            new Prs3d_LineAspect(quantity(*colors_.lines), Aspect_TOL_SOLID, 2.0));
    }
}

void Scene::setRoundStockOutline(const document::StockShape& stock, const Vec3& direction) {
    if (stockOutline_) {
        context_->Remove(stockOutline_, false);
        stockOutline_.Nullify();
    }
    if (!colors_.lines || stock.kind != document::StockShape::Kind::Cylinder ||
        stock.diameter <= 0.0 || stock.length <= 0.0) {
        return;
    }
    const Vec3 axis = stock.axis.normalized();
    const Vec3 along = stock.length * axis;
    const Vec3 u = axis.unitOrthogonal();
    const Vec3 v = axis.cross(u);
    std::vector<std::pair<Vec3, Vec3>> segments;
    constexpr int kSides = 96;
    for (const double diameter : {stock.diameter, stock.innerDiameter}) {
        if (diameter <= 0.0) {
            continue;
        }
        const auto at = [&](int i) -> Vec3 {
            const double angle = 2.0 * std::numbers::pi * i / kSides;
            return stock.base + 0.5 * diameter * (std::cos(angle) * u + std::sin(angle) * v);
        };
        for (int i = 0; i < kSides; ++i) {
            segments.emplace_back(at(i), at(i + 1));
            segments.emplace_back(at(i) + along, at(i + 1) + along);
        }
    }
    // The sides, where the surface turns away from the eye. Seen along the axis there are none.
    const Vec3 across = axis.cross(direction);
    if (across.norm() > 1e-6 * direction.norm()) {
        const Vec3 radius = 0.5 * stock.diameter * across.normalized();
        for (const Vec3& start : {Vec3(stock.base + radius), Vec3(stock.base - radius)}) {
            segments.emplace_back(start, start + along);
        }
    }
    stockOutline_ = new LinesPrs(std::move(segments), *colors_.lines, 2.0, false);
    context_->Display(stockOutline_, 0, -1, false);
    context_->Deactivate(stockOutline_);
}

void Scene::setWcs(const std::optional<document::Frame>& wcs, double size, double labelHeight) {
    if (wcs_) {
        context_->Remove(wcs_, false);
        wcs_.Nullify();
    }
    if (wcs) {
        try {
            const document::Frame f = wcs->normalized();
            occ::handle<Geom_Axis2Placement> placement =
                new Geom_Axis2Placement(gp_Ax2(gp_Pnt(f.origin.x(), f.origin.y(), f.origin.z()),
                                               gp_Dir(f.zAxis.x(), f.zAxis.y(), f.zAxis.z()),
                                               gp_Dir(f.xAxis.x(), f.xAxis.y(), f.xAxis.z())));
            occ::handle<AIS_Trihedron> triad = new AIS_Trihedron(placement);
            triad->SetSize(size);
            if (colors_.lines) {
                // For paper: heavier, with labels that still read when the picture is reduced.
                const Quantity_Color colour = quantity(*colors_.lines);
                triad->SetTextColor(colour); // first: gives the triad aspects of its own
                triad->SetArrowColor(colour);
                const occ::handle<Prs3d_DatumAspect>& datum = triad->Attributes()->DatumAspect();
                for (const auto part :
                     {Prs3d_DatumParts_XAxis, Prs3d_DatumParts_YAxis, Prs3d_DatumParts_ZAxis}) {
                    datum->LineAspect(part)->SetColor(colour);
                    datum->LineAspect(part)->SetWidth(5.0);
                    datum->TextAspect(part)->SetHeight(labelHeight);
                }
            }
            // Over everything (a depth of its own): the origin and axes show from any
            // side, inside the stock, the part or the vise.
            triad->SetZLayer(Graphic3d_ZLayerId_Topmost);
            context_->Display(triad, false);
            context_->Deactivate(triad);
            context_->SetLocation(triad, TopLoc_Location(toTrsf(viewFromProject_)));
            wcs_ = triad;
        } catch (const Error&) {
            // invalid frame: nothing to show
        }
    }
}

void Scene::setToolAxis(const std::optional<document::Frame>& frame, const std::string& label) {
    for (const auto& prs : toolAxisPrs_) {
        context_->Remove(prs, false);
    }
    toolAxisPrs_.clear();
    if (!frame) {
        return;
    }
    document::Frame f;
    try {
        f = frame->normalized();
    } catch (const Error&) {
        return; // invalid frame: nothing to show
    }
    // Twice as long as the WCS triad's axes, with a head: it reads as a direction, not as axes.
    const double length = 40.0;
    const double head = 6.0;
    const Vec3 z = f.zAxis;
    const Vec3 x = f.xAxis;
    const Vec3 tip = f.origin + length * z;
    std::vector<std::pair<Vec3, Vec3>> segments{
        {f.origin, tip},
        {tip, tip - head * z + 0.5 * head * x},
        {tip, tip - head * z - 0.5 * head * x},
        {tip, tip - head * z + 0.5 * head * z.cross(x)},
        {tip, tip - head * z - 0.5 * head * z.cross(x)},
    };
    constexpr std::uint32_t kColour = 0xF0B030; // amber: none of the triad's axis colours
    occ::handle<AIS_InteractiveObject> lines = new LinesPrs(std::move(segments), kColour, 3.0);
    // Over everything, like the triad.
    lines->SetZLayer(Graphic3d_ZLayerId_Topmost);
    context_->Display(lines, 0, -1, false);
    context_->Deactivate(lines);
    context_->SetLocation(lines, TopLoc_Location(toTrsf(viewFromProject_)));
    toolAxisPrs_.push_back(lines);
    if (label.empty()) {
        return;
    }
    occ::handle<AIS_TextLabel> text = new AIS_TextLabel();
    const Vec3 at = tip + 2.0 * z;
    text->SetPosition(gp_Pnt(at.x(), at.y(), at.z()));
    text->SetHJustification(Graphic3d_HTA_LEFT);
    text->SetVJustification(Graphic3d_VTA_BOTTOM);
    text->SetHeight(14.0);
    text->SetColor(quantity(kColour));
    text->SetDisplayType(Aspect_TODT_SHADOW);
    text->SetColorSubTitle(Quantity_Color(0.0, 0.0, 0.0, Quantity_TOC_sRGB));
    text->SetZLayer(Graphic3d_ZLayerId_Topmost);
    text->SetText(TCollection_ExtendedString(label.c_str(), true));
    context_->Display(text, 0, -1, false);
    context_->Deactivate(text);
    context_->SetLocation(text, TopLoc_Location(toTrsf(viewFromProject_)));
    toolAxisPrs_.push_back(text);
}

void Scene::setLimitRings(const std::vector<LimitRing>& rings) {
    if (rings == limitRings_) {
        return;
    }
    limitRings_ = rings;
    for (const auto& prs : limitPrs_) {
        context_->Remove(prs, false);
    }
    limitPrs_.clear();
    for (const LimitRing& ring : rings) {
        const Vec3 axis = ring.axis.normalized();
        const Vec3 u = axis.unitOrthogonal();
        const Vec3 v = axis.cross(u);
        const int n = 96;
        std::vector<std::pair<Vec3, Vec3>> segments;
        auto at = [&](double r, int k) {
            const double a = 2.0 * kPi * k / n;
            return Vec3(ring.centre + r * (std::cos(a) * u + std::sin(a) * v));
        };
        for (int k = 0; k < n; ++k) {
            segments.emplace_back(at(ring.radius, k), at(ring.radius, k + 1));
        }
        // Spokes into the axis: the plane of the limit reads at a glance.
        for (int k = 0; k < n; k += n / 8) {
            segments.emplace_back(ring.centre, at(ring.radius, k));
        }
        const std::uint32_t colour = ring.stop ? colors_.rapid : colors_.link;
        occ::handle<AIS_InteractiveObject> lines =
            new LinesPrs(std::move(segments), colour, ring.stop ? 3.0 : 2.0);
        lines->SetZLayer(Graphic3d_ZLayerId_Topmost);
        context_->Display(lines, 0, -1, false);
        context_->Deactivate(lines);
        context_->SetLocation(lines, TopLoc_Location(toTrsf(viewFromProject_)));
        limitPrs_.push_back(lines);
        if (!ring.label.empty()) {
            occ::handle<AIS_InteractiveObject> label =
                overlayLabel(ring.labelAt, ring.label, colour, 13.0);
            context_->Display(label, 0, -1, false);
            context_->Deactivate(label);
            context_->SetLocation(label, TopLoc_Location(toTrsf(viewFromProject_)));
            limitPrs_.push_back(label);
        }
    }
}

void Scene::setHeightPlanes(const std::vector<HeightPlane>& planes) {
    if (planes == heightPlanes_) {
        return;
    }
    heightPlanes_ = planes;
    for (const auto& prs : heightPrs_) {
        context_->Remove(prs, false);
    }
    heightPrs_.clear();
    for (const HeightPlane& plane : planes) {
        std::vector<std::pair<Vec3, Vec3>> segments;
        for (const std::vector<Vec3>& loop : plane.outlines) {
            for (std::size_t k = 0; k < loop.size(); ++k) {
                segments.emplace_back(loop[k], loop[(k + 1) % loop.size()]);
            }
        }
        if (segments.empty()) {
            continue;
        }
        // Thin, over the part: the part stays visible through and around them.
        occ::handle<AIS_InteractiveObject> lines =
            new LinesPrs(std::move(segments), plane.colour, plane.emphasized ? 3.5 : 1.5);
        lines->SetZLayer(Graphic3d_ZLayerId_Topmost);
        context_->Display(lines, 0, -1, false);
        context_->Deactivate(lines);
        context_->SetLocation(lines, TopLoc_Location(toTrsf(viewFromProject_)));
        heightPrs_.push_back(lines);
        if (!plane.label.empty()) {
            occ::handle<AIS_InteractiveObject> label = overlayLabel(
                plane.labelAt, plane.label, plane.colour, plane.emphasized ? 16.0 : 13.0);
            context_->Display(label, 0, -1, false);
            context_->Deactivate(label);
            context_->SetLocation(label, TopLoc_Location(toTrsf(viewFromProject_)));
            heightPrs_.push_back(label);
        }
    }
}

void Scene::setDimensions(const std::vector<Dimension>& dimensions) {
    if (dimensions == dimensions_) {
        return;
    }
    dimensions_ = dimensions;
    showDimensions();
}

void Scene::showDimensions() {
    for (const auto& prs : dimensionPrs_) {
        context_->Remove(prs, false);
    }
    dimensionPrs_.clear();
    for (const Dimension& dimension : dimensions_) {
        occ::handle<PrsDim_Dimension> prs = dimensionPrs(dimension);
        if (!prs) {
            continue;
        }
        prs->DimensionAspect()->SetCommonColor(quantity(kDimensionColour));
        // Over the part, as the features it measures are highlighted.
        prs->SetZLayer(Graphic3d_ZLayerId_Topmost);
        context_->Display(prs, 0, -1, false);
        context_->Deactivate(prs);
        context_->SetLocation(prs, TopLoc_Location(toTrsf(viewFromProject_)));
        dimensionPrs_.push_back(prs);
    }
}

void Scene::setToolpaths(const std::vector<ToolpathView>& paths) {
    for (auto it = toolpaths_.begin(); it != toolpaths_.end();) {
        const auto found = std::find_if(paths.begin(), paths.end(), [&](const ToolpathView& v) {
            return v.operationId == it->first && v.path == it->second.path &&
                   v.emphasized == it->second.emphasized &&
                   sameTransforms(v.copies, it->second.copies);
        });
        if (found == paths.end()) {
            context_->Remove(it->second.prs, false);
            it = toolpaths_.erase(it);
        } else {
            ++it;
        }
    }
    for (const auto& v : paths) {
        if (!v.path || toolpaths_.contains(v.operationId)) {
            continue;
        }
        occ::handle<ToolpathPrs> prs =
            new ToolpathPrs(*v.path, v.wcsToProject, v.emphasized, colors_, v.copies);
        context_->Display(prs, 0, -1, false);
        context_->Deactivate(prs);
        context_->SetLocation(prs, TopLoc_Location(toTrsf(viewFromProject_)));
        if (toolpathsHidden_) {
            context_->Erase(prs, false);
        }
        toolpaths_.emplace(v.operationId,
                           ShownToolpath{v.path, v.emphasized, v.wcsToProject, prs, v.copies});
    }
}

void Scene::setSimulation(const std::optional<SimulationScene>& scene) {
    auto remove = [&](occ::handle<AIS_InteractiveObject>& prs) {
        if (prs) {
            context_->Remove(prs, false);
            prs.Nullify();
        }
    };
    auto removeStock = [&] {
        for (auto& prs : simStockPrs_) {
            remove(prs);
        }
        simStockPrs_.clear();
        simMeshes_.clear();
    };
    const bool movesChanged =
        scene ? scene->modelMoves.size() != modelMoves_.size() || !scene->modelMoves.empty()
              : !modelMoves_.empty();
    if (movesChanged) {
        modelMoves_ = scene ? scene->modelMoves : std::map<Uuid, Transform3>{};
    }
    setViewFromProject(scene ? scene->viewFromProject : Transform3::Identity());
    if (movesChanged) {
        placeModels();
    }
    if (!scene) {
        removeStock();
        remove(simToolPrs_);
        remove(simMarkersPrs_);
        remove(simTrailPrs_);
        simTool_.reset();
        simInsert_.reset();
        simTrail_.reset();
        simCollisions_.clear();
        simActive_ = false;
        applyStockOverlay(); // back, unless the stock is off or a pick waits
    } else {
        simActive_ = true;
        applyStockOverlay(); // the simulated stock takes its place
        const bool moved = !simXf_.isApprox(scene->wcsToProject);
        // Only the chunks whose meshes changed are rebuilt.
        if (moved || scene->stock.size() != simMeshes_.size()) {
            removeStock();
            simMeshes_.resize(scene->stock.size());
            simStockPrs_.resize(scene->stock.size());
        }
        for (std::size_t c = 0; c < scene->stock.size(); ++c) {
            if (scene->stock[c] == simMeshes_[c]) {
                continue;
            }
            remove(simStockPrs_[c]);
            simMeshes_[c] = scene->stock[c];
            if (simMeshes_[c] && !simMeshes_[c]->indices.empty()) {
                simStockPrs_[c] =
                    new StockMeshPrs(simMeshes_[c], scene->wcsToProject, stockTransparency_);
                context_->Display(simStockPrs_[c], 0, -1, false);
                context_->Deactivate(simStockPrs_[c]);
                context_->SetLocation(simStockPrs_[c], TopLoc_Location(toTrsf(viewFromProject_)));
            }
        }
        if (scene->tool != simTool_ || scene->insert != simInsert_) {
            remove(simToolPrs_);
            simTool_ = scene->tool;
            simInsert_ = scene->tool ? nullptr : scene->insert;
            if (simTool_) {
                simToolPrs_ = new ToolBodyPrs(simTool_);
            } else if (simInsert_) {
                simToolPrs_ = new InsertPrs(simInsert_, scene->insertThickness, scene->toolParts);
            }
            if (simToolPrs_) {
                context_->Display(simToolPrs_, 0, -1, false);
                context_->Deactivate(simToolPrs_);
            }
        }
        if (simToolPrs_) {
            Transform3 at = scene->wcsToProject;
            at.translate(scene->toolTip);
            at.rotate(Eigen::Quaterniond::FromTwoVectors(Vec3::UnitZ(), scene->toolAxis));
            simToolAt_ = at;
            context_->SetLocation(simToolPrs_, TopLoc_Location(toTrsf(viewFromProject_ * at)));
        }
        if (scene->collisions != simCollisions_ || moved) {
            remove(simMarkersPrs_);
            simCollisions_ = scene->collisions;
            if (!simCollisions_.empty()) {
                std::vector<Vec3> points;
                for (const Vec3& p : simCollisions_) {
                    points.push_back(scene->wcsToProject * p);
                }
                simMarkersPrs_ = new MarkersPrs(std::move(points));
                context_->Display(simMarkersPrs_, 0, -1, false);
                context_->Deactivate(simMarkersPrs_);
                context_->SetLocation(simMarkersPrs_, TopLoc_Location(toTrsf(viewFromProject_)));
            }
        }
        if (scene->trail != simTrail_ || moved) {
            remove(simTrailPrs_);
            simTrail_ = scene->trail;
            if (simTrail_ && !simTrail_->moves.empty()) {
                simTrailPrs_ = new ToolpathPrs(*simTrail_, scene->wcsToProject, true, colors_);
                // Over the stock: the trail runs along the surface the tool has just cut.
                simTrailPrs_->SetZLayer(Graphic3d_ZLayerId_Topmost);
                context_->Display(simTrailPrs_, 0, -1, false);
                context_->Deactivate(simTrailPrs_);
                context_->SetLocation(simTrailPrs_, TopLoc_Location(toTrsf(viewFromProject_)));
            }
        }
        simXf_ = scene->wcsToProject;
    }
    const bool hidePaths = scene && !scene->showToolpaths;
    if (hidePaths != toolpathsHidden_) {
        toolpathsHidden_ = hidePaths;
        for (auto& [id, shown] : toolpaths_) {
            if (hidePaths) {
                context_->Erase(shown.prs, false);
            } else {
                context_->Display(shown.prs, false);
                context_->Deactivate(shown.prs);
            }
        }
    }
    sceneShowsModels_ = !scene || scene->showModels;
    sceneShowsFixtures_ = !scene || scene->showFixtures;
    applyModelVisibility();
    setMachine(scene ? scene->machine : std::nullopt);
}

Transform3 Scene::modelInView(const Uuid& id, const ShownModel& shown) const {
    const auto move = modelMoves_.find(id);
    const Transform3 at = viewFromProject_ * shown.placement;
    return move == modelMoves_.end() ? at : move->second * at;
}

void Scene::placeModels() {
    for (auto& [id, shown] : shown_) {
        if (shown.ais) {
            context_->SetLocation(shown.ais, TopLoc_Location(toTrsf(modelInView(id, shown))));
        }
        for (const auto* prs : {&markPrs_, &highlightPrs_}) {
            if (const auto mark = prs->find(id); mark != prs->end()) {
                context_->SetLocation(mark->second.first,
                                      TopLoc_Location(toTrsf(modelInView(id, shown))));
            }
        }
    }
}

MarkedShape Scene::shapeAsShown(const MarkedShape& shape) const {
    if (shown_.contains(shape.model)) {
        return shape;
    }
    for (const auto& [id, shown] : shown_) {
        if (shown.of && shown.of->model == shape.model) {
            if (const int index =
                    cad::subShapeIn(shown.of->whole, shape.type, shape.index, shown.model)) {
                return {id, shape.type, index};
            }
        }
    }
    return shape;
}

MarkedShape Scene::shapeInProject(const MarkedShape& shape) const {
    const auto it = shown_.find(shape.model);
    if (it == shown_.end() || !it->second.of) {
        return shape;
    }
    const SceneModel::Of& of = *it->second.of;
    return {of.model, shape.type,
            cad::subShapeIn(it->second.model, shape.type, shape.index, of.whole)};
}

void Scene::setMarkedShapes(const std::vector<MarkedShape>& shapes) {
    if (shapes == marked_) {
        return;
    }
    marked_ = shapes;
    showMarks();
}

std::size_t Scene::markedShapesShown() const {
    std::size_t n = 0;
    for (const auto& [id, mark] : markPrs_) {
        n += mark.second;
    }
    return n;
}

void Scene::setHighlightedShapes(const std::vector<MarkedShape>& shapes) {
    if (shapes == highlighted_) {
        return;
    }
    highlighted_ = shapes;
    showMarks();
}

void Scene::setContourRuns(const std::vector<ContourRunMark>& runs) {
    if (runs == runs_) {
        return;
    }
    runs_ = runs;
    showMarks();
}

std::size_t Scene::contourRunsShown() const {
    return runsShown_;
}

void Scene::showMarks() {
    for (auto* prs : {&markPrs_, &highlightPrs_}) {
        for (auto& [id, mark] : *prs) {
            context_->Remove(mark.first, false);
        }
        prs->clear();
    }
    if (runPrs_) {
        context_->Remove(runPrs_, false);
        runPrs_.Nullify();
    }
    runsShown_ = 0;
    if (simActive_) {
        return; // the simulated stock shows what is cut
    }
    // Each contour's run: its path, the cutter where it starts and an arrow the way it goes.
    std::vector<std::pair<Vec3, Vec3>> segments;
    for (const ContourRunMark& run : runs_) {
        const std::vector<Vec3>& p = run.path;
        if (p.size() < 2) {
            continue;
        }
        ++runsShown_;
        for (std::size_t k = 0; k + 1 < p.size(); ++k) {
            segments.emplace_back(p[k], p[k + 1]);
        }
        if (run.closed && !p.front().isApprox(p.back(), 1e-9)) {
            segments.emplace_back(p.back(), p.front());
        }
        const Vec3 axis = run.axis.normalized();
        double length = 0.0;
        for (std::size_t k = 0; k + 1 < p.size(); ++k) {
            length += (p[k + 1] - p[k]).norm();
        }
        if (run.toolRadius > 1e-6) {
            const Vec3 u = axis.unitOrthogonal();
            const Vec3 v = axis.cross(u);
            constexpr int n = 48;
            const auto at = [&](int k) {
                const double a = 2.0 * kPi * k / n;
                return Vec3(p.front() + run.toolRadius * (std::cos(a) * u + std::sin(a) * v));
            };
            for (int k = 0; k < n; ++k) {
                segments.emplace_back(at(k), at(k + 1));
            }
        }
        // The arrow a little way along, past the cutter: its head points the way the tool goes.
        const double size = std::clamp(0.12 * length, 1.0, std::max(4.0, run.toolRadius));
        const double want = std::min(0.4 * length, std::max(run.toolRadius, 0.0) + 1.5 * size);
        double walked = 0.0;
        for (std::size_t k = 0; k + 1 < p.size(); ++k) {
            const Vec3 d = p[k + 1] - p[k];
            const double step = d.norm();
            if (step < 1e-12) {
                continue;
            }
            if (walked + step >= want) {
                const Vec3 t = d / step;
                const Vec3 tip = p[k] + (want - walked) * t;
                const Vec3 n = axis.cross(t).normalized();
                segments.emplace_back(tip, tip - size * t + 0.5 * size * n);
                segments.emplace_back(tip, tip - size * t - 0.5 * size * n);
                break;
            }
            walked += step;
        }
    }
    if (!segments.empty()) {
        runPrs_ = new LinesPrs(std::move(segments), colors_.geometry, 2.0);
        runPrs_->SetZLayer(Graphic3d_ZLayerId_Topmost);
        context_->Display(runPrs_, 0, -1, false);
        context_->Deactivate(runPrs_);
        context_->SetLocation(runPrs_, TopLoc_Location(toTrsf(viewFromProject_)));
    }
    // The operation's geometry, then over it the highlighted feature.
    drawShapes(marked_, colors_.geometry, markPrs_);
    drawShapes(highlighted_, colors_.selected, highlightPrs_);
    for (auto& [id, mark] : highlightPrs_) {
        // Edges as thick as the selection's: without an aspect of its own a presentation draws
        // them in OCCT's thin red.
        mark.first->Attributes()->SetWireAspect(
            new Prs3d_LineAspect(quantity(colors_.selected), Aspect_TOL_SOLID, 3.0));
        context_->Redisplay(mark.first, false);
    }
}

void Scene::drawShapes(const std::vector<MarkedShape>& shapes, std::uint32_t rgb,
                       std::map<Uuid, std::pair<occ::handle<AIS_Shape>, std::size_t>>& out) {
    std::map<Uuid, std::vector<MarkedShape>> byModel;
    for (const MarkedShape& m : shapes) {
        const MarkedShape shown = shapeAsShown(m);
        byModel[shown.model].push_back(shown);
    }
    const Quantity_Color colour = quantity(rgb);
    for (const auto& [id, marks] : byModel) {
        const auto it = shown_.find(id);
        if (it == shown_.end() || !context_->IsDisplayed(it->second.ais)) {
            continue;
        }
        std::vector<std::pair<cad::SubShapeType, int>> refs;
        refs.reserve(marks.size());
        for (const MarkedShape& m : marks) {
            refs.emplace_back(m.type, m.index);
        }
        // cad builds the compound: view includes no OpenCASCADE modelling (ModuleGraph.cmake).
        const TopoDS_Shape compound = cad::subShapesCompound(it->second.model, refs);
        if (compound.IsNull()) {
            continue;
        }
        occ::handle<AIS_Shape> prs = new AIS_Shape(compound);
        const occ::handle<Prs3d_Drawer>& drawer = prs->Attributes();
        occ::handle<Prs3d_ShadingAspect> shading = new Prs3d_ShadingAspect();
        shading->SetColor(colour);
        // Unlit, as the selection: the same colour whichever way a face points.
        shading->Aspect()->SetShadingModel(Graphic3d_TypeOfShadingModel_Unlit);
        drawer->SetShadingAspect(shading);
        for (const auto& line : {drawer->WireAspect(), drawer->FreeBoundaryAspect(),
                                 drawer->UnFreeBoundaryAspect(), drawer->LineAspect()}) {
            if (line) {
                line->SetColor(colour);
                line->SetWidth(3.0);
            }
        }
        drawer->SetFaceBoundaryDraw(false);
        prs->SetZLayer(Graphic3d_ZLayerId_Top); // over the model, as the selection is
        context_->Display(prs, AIS_Shaded, -1, false);
        context_->Deactivate(prs);
        context_->SetLocation(prs, TopLoc_Location(toTrsf(modelInView(id, it->second))));
        out.emplace(id, std::make_pair(prs, static_cast<std::size_t>(compound.NbChildren())));
    }
}

void Scene::setViewFromProject(const Transform3& xf) {
    if (xf.isApprox(viewFromProject_, 1e-12)) {
        return;
    }
    viewFromProject_ = xf;
    auto place = [&](const occ::handle<AIS_InteractiveObject>& prs, const Transform3& at) {
        if (prs) {
            context_->SetLocation(prs, TopLoc_Location(toTrsf(at)));
        }
    };
    placeModels();
    for (auto& [id, shown] : toolpaths_) {
        place(shown.prs, xf);
    }
    for (const auto& prs : simStockPrs_) {
        place(prs, xf);
    }
    place(simToolPrs_, xf * simToolAt_);
    place(simMarkersPrs_, xf);
    place(simTrailPrs_, xf);
    place(wcs_, xf);
    for (const auto& prs : toolAxisPrs_) {
        place(prs, xf);
    }
    for (const auto& prs : limitPrs_) {
        place(prs, xf);
    }
    for (const auto& prs : heightPrs_) {
        place(prs, xf);
    }
    for (const auto& prs : dimensionPrs_) {
        place(prs, xf);
    }
    place(runPrs_, xf);
}

void Scene::setMachine(const std::optional<MachineScene>& scene) {
    // Presentations are kept for parts whose mesh and colour stay the same (B-rep ones also
    // when only their colour changes).
    std::vector<ShownPart> next;
    if (scene && scene->parts) {
        for (std::size_t i = 0; i < scene->parts->size(); ++i) {
            const machine::ModelPart& part = (*scene->parts)[i];
            const bool highlight = i < scene->highlighted.size() && scene->highlighted[i];
            const cad::Model solid = i < scene->solids.size() ? scene->solids[i] : cad::Model();
            ShownPart shown{part.geometry,
                            solid,
                            highlight ? kHighlightColour : part.colour,
                            scene->transparency,
                            {}};
            if (i < scene->hidden.size() && scene->hidden[i]) {
                next.push_back(std::move(shown)); // not drawn
                continue;
            }
            if (!solid.isNull()) {
                const auto old =
                    std::find_if(machinePrs_.begin(), machinePrs_.end(), [&](const ShownPart& s) {
                        return s.prs && !s.solid.isNull() && &s.solid.impl() == &solid.impl();
                    });
                occ::handle<AIS_Shape> ais;
                if (old != machinePrs_.end()) {
                    ais = occ::down_cast<AIS_Shape>(old->prs);
                    old->prs.Nullify();
                }
                if (!ais) {
                    ais = new AIS_Shape(cad::occtShape(solid));
                    ais->SetMaterial(Graphic3d_MaterialAspect(Graphic3d_NameOfMaterial_Satin));
                    ais->Attributes()->SetFaceBoundaryDraw(true);
                    ais->SetDisplayMode(AIS_Shaded);
                    context_->Display(ais, AIS_Shaded,
                                      scene->pickable ? AIS_Shape::SelectionMode(TopAbs_FACE) : -1,
                                      false);
                }
                const std::uint32_t c = shown.colour;
                context_->SetColor(ais,
                                   Quantity_Color(((c >> 16) & 0xFF) / 255.0,
                                                  ((c >> 8) & 0xFF) / 255.0, (c & 0xFF) / 255.0,
                                                  Quantity_TOC_sRGB),
                                   false);
                context_->SetTransparency(ais, shown.transparency, false);
                if (scene->pickable) {
                    // Faces, edges and vertices at once: a click picks whatever is under it.
                    for (const TopAbs_ShapeEnum kind : {TopAbs_FACE, TopAbs_EDGE, TopAbs_VERTEX}) {
                        context_->SetSelectionModeActive(ais, AIS_Shape::SelectionMode(kind), true,
                                                         AIS_SelectionModesConcurrency_Multiple);
                    }
                } else {
                    context_->Deactivate(ais);
                }
                shown.prs = ais;
                next.push_back(std::move(shown));
                continue;
            }
            const auto old =
                std::find_if(machinePrs_.begin(), machinePrs_.end(), [&](const ShownPart& s) {
                    return s.prs && s.solid.isNull() && s.mesh == shown.mesh &&
                           s.colour == shown.colour && s.transparency == shown.transparency;
                });
            if (old != machinePrs_.end()) {
                shown.prs = old->prs;
                old->prs.Nullify();
            } else if (part.geometry && !part.geometry->isEmpty()) {
                shown.prs = new MachinePartPrs(part.geometry, shown.colour, scene->transparency);
                // Displayed with its selection mode when pickable: OCCT 8 loads an object into
                // the selection manager only then.
                context_->Display(shown.prs, 0, scene->pickable ? 0 : -1, false);
            }
            if (const auto prs = occ::down_cast<MachinePartPrs>(shown.prs)) {
                prs->setIndex(i);
                if (scene->pickable) {
                    context_->Activate(prs, 0);
                } else {
                    context_->Deactivate(prs);
                }
            }
            next.push_back(std::move(shown));
        }
    }
    for (auto& s : machinePrs_) {
        if (s.prs) {
            context_->Remove(s.prs, false);
        }
    }
    machinePrs_ = std::move(next);
    if (scene) {
        for (std::size_t i = 0; i < machinePrs_.size() && i < scene->placements.size(); ++i) {
            if (machinePrs_[i].prs) {
                context_->SetLocation(machinePrs_[i].prs,
                                      TopLoc_Location(toTrsf(scene->placements[i])));
            }
        }
    }
    for (auto& prs : machineLines_) {
        context_->Remove(prs, false);
    }
    machineLines_.clear();
    if (scene) {
        // One presentation per colour and weight.
        std::map<std::pair<std::uint32_t, bool>, std::vector<std::pair<Vec3, Vec3>>> groups;
        for (const auto& line : scene->lines) {
            const std::uint32_t colour = line.colour        ? line.colour
                                         : line.highlighted ? kHighlightColour
                                                            : 0xF2C230u;
            groups[{colour, line.highlighted}].emplace_back(line.from, line.to);
        }
        for (auto& [key, segments] : groups) {
            occ::handle<AIS_InteractiveObject> prs =
                new LinesPrs(std::move(segments), key.first, key.second ? 3.0 : 1.5);
            context_->Display(prs, 0, -1, false);
            context_->Deactivate(prs);
            machineLines_.push_back(prs);
        }
        for (const auto& text : scene->labels) {
            occ::handle<AIS_TextLabel> label = new AIS_TextLabel();
            label->SetPosition(gp_Pnt(text.at.x(), text.at.y(), text.at.z()));
            label->SetHJustification(Graphic3d_HTA_LEFT);
            label->SetVJustification(Graphic3d_VTA_BOTTOM);
            label->SetHeight(13.0);
            label->SetColor(Quantity_Color(((text.colour >> 16) & 0xFF) / 255.0,
                                           ((text.colour >> 8) & 0xFF) / 255.0,
                                           (text.colour & 0xFF) / 255.0, Quantity_TOC_sRGB));
            label->SetDisplayType(Aspect_TODT_SHADOW);
            label->SetColorSubTitle(Quantity_Color(0.0, 0.0, 0.0, Quantity_TOC_sRGB));
            label->SetZLayer(Graphic3d_ZLayerId_Topmost);
            label->SetText(TCollection_ExtendedString(text.text.c_str(), true));
            context_->Display(label, 0, -1, false);
            context_->Deactivate(label);
            machineLines_.push_back(label);
        }
    }
    for (auto& prs : machineFrames_) {
        context_->Remove(prs, false);
    }
    machineFrames_.clear();
    if (scene) {
        for (const Transform3& f : scene->frames) {
            const Vec3 o = f.translation();
            const Vec3 z = f.linear().col(2);
            const Vec3 x = f.linear().col(0);
            occ::handle<AIS_Trihedron> triad = new AIS_Trihedron(new Geom_Axis2Placement(
                gp_Ax2(gp_Pnt(o.x(), o.y(), o.z()), gp_Dir(z.x(), z.y(), z.z()),
                       gp_Dir(x.x(), x.y(), x.z()))));
            triad->SetSize(60.0);
            context_->Display(triad, false);
            context_->Deactivate(triad);
            machineFrames_.push_back(triad);
        }
    }
    if (!handleDragging_) {
        placeHandle(scene ? scene->handle : std::nullopt);
    }
}

void Scene::placeHandle(const std::optional<Transform3>& at) {
    // One handle, kept: OCCT may still hold the one being dragged (or just let go), and a
    // manipulator detached from its object while it is dragged crashes. Never moved while dragged.
    if (handle_ && handle_->HasActiveTransformation()) {
        return;
    }
    if (!at) {
        if (handle_ && context_->IsDisplayed(handle_)) {
            context_->Erase(handle_, false);
        }
        return;
    }
    const Vec3 o = at->translation();
    const Vec3 z = at->linear().col(2).normalized();
    const Vec3 x = at->linear().col(0).normalized();
    if (!handle_) {
        // The point the handle moves: where it is does not matter, only how far it was moved
        // (handleMove).
        occ::handle<AIS_Point> anchor = new AIS_Point(new Geom_CartesianPoint(0, 0, 0));
        anchor->Attributes()->SetPointAspect(
            new Prs3d_PointAspect(Aspect_TOM_EMPTY, Quantity_NOC_WHITE, 1.0));
        context_->Display(anchor, false);
        context_->Deactivate(anchor);
        handleAnchor_ = anchor;
        handle_ = new AIS_Manipulator();
        handle_->SetPart(AIS_MM_Scaling, false);
        handle_->SetModeActivationOnDetection(true);
        handle_->Attach(anchor, AIS_Manipulator::OptionsForAttach()
                                    .SetAdjustPosition(false)
                                    .SetAdjustSize(false)
                                    .SetEnableModes(true));
        handle_->SetZoomPersistence(true);
        handle_->SetSize(110.0f);
    } else if (!context_->IsDisplayed(handle_)) {
        context_->Display(handle_, false);
        handle_->EnableMode(AIS_MM_Translation);
        handle_->EnableMode(AIS_MM_Rotation);
    }
    handleAnchor_->ResetTransformation(); // a drag since now
    handle_->SetPosition(gp_Ax2(gp_Pnt(o.x(), o.y(), o.z()), gp_Dir(z.x(), z.y(), z.z()),
                                gp_Dir(x.x(), x.y(), x.z())));
}

bool Scene::isHandle(const occ::handle<AIS_InteractiveObject>& object) const {
    return handle_ && object == handle_;
}

Transform3 Scene::handleMove() const {
    if (!handleAnchor_ || !handleAnchor_->HasTransformation()) {
        return Transform3::Identity();
    }
    return fromTrsf(handleAnchor_->LocalTransformation());
}

bool Scene::drawn(const ShownModel& shown) const {
    return !shown.hidden && !(shown.stock     ? stockModelsHidden_
                              : shown.fixture ? fixturesHidden_
                                              : modelsHidden_);
}

bool Scene::showOrErase(const ShownModel& shown) {
    const bool draw = drawn(shown);
    if (draw == context_->IsDisplayed(shown.ais)) {
        return false;
    }
    if (!draw) {
        context_->Erase(shown.ais, false);
    } else if (shown.selectable) {
        context_->Display(shown.ais, false);
        activateSelection(shown.ais);
    } else {
        // No selection mode: workholding bodies are not project models to pick from.
        context_->Display(shown.ais, AIS_Shaded, -1, false);
    }
    return true;
}

void Scene::applyModelVisibility() {
    if (marksHidden_ != simActive_) {
        marksHidden_ = simActive_;
        showMarks(); // none while simulating
    }
    // The scene's Part box decides whether the part shows. Over an opaque stock the part would be
    // hidden inside it, so it is drawn see-through on top of the stock instead.
    const bool hideModels = simActive_ && !sceneShowsModels_;
    const bool ghost = simActive_ && sceneShowsModels_ && stockTransparency_ <= 0.0;
    const bool ghostChanged = ghost != modelsGhosted_;
    modelsGhosted_ = ghost;
    applyModelColor(); // see-through stock or not
    if (ghostChanged) {
        for (auto& [id, shown] : shown_) {
            if (!shown.fixture && !shown.stock) {
                ghostModel(shown.ais);
            }
        }
    }
    const bool hideFixtures = simActive_ && !sceneShowsFixtures_;
    // While simulating, the simulated stock takes its place; View > Show Stock off hides it, and
    // so does a pick waiting (#225): no stock covers the part being picked, unless the pick may
    // land on a stock model. With the in-process stock on, a stock model is the initial stock: not
    // drawn either (#238), unless a pick may land on it.
    const bool hideStock =
        simActive_ || !stockShown_ || (picking_ ? !pickKeepsStockModels_ : inProcess_);
    if (hideModels == modelsHidden_ && hideFixtures == fixturesHidden_ &&
        hideStock == stockModelsHidden_) {
        return;
    }
    modelsHidden_ = hideModels;
    fixturesHidden_ = hideFixtures;
    stockModelsHidden_ = hideStock;
    bool changed = false; // a model shown or hidden: its marks and highlights go with it
    for (const auto& [id, shown] : shown_) {
        changed = showOrErase(shown) || changed;
    }
    if (changed && !simActive_) {
        showMarks(); // drawn only on models shown: those hidden lose theirs, those back get them
    }
}

void Scene::setStockShown(bool on) {
    if (on == stockShown_) {
        return;
    }
    stockShown_ = on;
    applyStockOverlay();
    applyModelVisibility();
}

void Scene::setPicking(bool on, bool keepStockModels) {
    keepStockModels = on && keepStockModels;
    if (on == picking_ && keepStockModels == pickKeepsStockModels_) {
        return;
    }
    picking_ = on;
    pickKeepsStockModels_ = keepStockModels;
    applyStockOverlay();
    applyModelVisibility();
}

void Scene::setPickOutline(bool on) {
    if (on == pickOutline_) {
        return;
    }
    pickOutline_ = on;
    applyStockOverlay();
}

void Scene::setInProcessStock(bool on) {
    if (on == inProcess_) {
        return;
    }
    inProcess_ = on;
    applyStockOverlay();
    applyModelVisibility();
}

void Scene::applyStockOverlay() {
    if (!stock_) {
        return;
    }
    // While a pick waits the simulated stock is not shown (the simulation panel holds it off).
    // With the in-process stock on, the initial stock never takes its place (#238): not while it
    // is computed, nor between a simulation and the next frame.
    const bool outline = picking_ && pickOutline_;
    const bool show = stockShown_ && (picking_ ? outline : !simActive_ && !inProcess_);
    const int mode = outline ? AIS_WireFrame : AIS_Shaded;
    if (!show) {
        if (context_->IsDisplayed(stock_)) {
            context_->Erase(stock_, false);
        }
        return;
    }
    if (stock_->DisplayMode() != mode) {
        context_->SetDisplayMode(stock_, mode, false);
    }
    if (!context_->IsDisplayed(stock_)) {
        context_->Display(stock_, mode, -1, false); // not selectable
    }
}

bool Scene::stockOverlayShown() const {
    return stock_ && context_->IsDisplayed(stock_);
}

void Scene::ghostModel(const occ::handle<AIS_InteractiveObject>& ais) {
    if (modelsGhosted_) {
        ais->SetTransparency(kGhostTransparency);
        ais->SetZLayer(Graphic3d_ZLayerId_Topmost);
    } else {
        ais->UnsetTransparency();
        ais->SetZLayer(Graphic3d_ZLayerId_Default);
    }
    if (context_->IsDisplayed(ais)) {
        context_->Redisplay(ais, false);
    }
}

void Scene::moveSimulationTool(const Vec3& tip, const Vec3& axis) {
    if (!simToolPrs_) {
        return;
    }
    Transform3 at = simXf_;
    at.translate(tip);
    at.rotate(Eigen::Quaterniond::FromTwoVectors(Vec3::UnitZ(), axis));
    simToolAt_ = at;
    context_->SetLocation(simToolPrs_, TopLoc_Location(toTrsf(viewFromProject_ * at)));
}

void Scene::setVertexPicking(bool on) {
    vertexPicking_ = on;
    for (const auto& [id, shown] : shown_) {
        if (shown.selectable) {
            activateSelection(shown.ais);
        }
    }
}

void Scene::setStockTransparency(double transparency) {
    stockTransparency_ = transparency;
    for (const auto& prs : simStockPrs_) {
        if (const auto stock = occ::down_cast<StockMeshPrs>(prs)) {
            stock->setStockTransparency(transparency);
            context_->Redisplay(stock, false);
        }
    }
    applyModelVisibility();
}

void Scene::setColors(const Colors& colors) {
    if (colors == colors_) {
        return;
    }
    colors_ = colors;
    applyHighlightColours();
    applyModelColor();
    if (!marked_.empty() || !runs_.empty() || !highlighted_.empty()) {
        showMarks();
    }
    for (auto& [id, shown] : shown_) {
        if (shown.stock) {
            context_->SetColor(shown.ais, quantity(colors_.stockBox), false);
        } else if (shown.fixture && !shown.colour) {
            context_->SetColor(shown.ais, quantity(colors_.fixture), false);
            if (shown.jawFloors) {
                colourJaw(shown);
                context_->Redisplay(shown.ais, false);
            }
        }
    }
    if (stock_) {
        context_->SetColor(stock_, quantity(colors_.stockBox), false);
    }
    // Toolpaths: drawn again in the new colours.
    for (auto& [id, shown] : toolpaths_) {
        context_->Remove(shown.prs, false);
        shown.prs = new ToolpathPrs(*shown.path, shown.wcsToProject, shown.emphasized, colors_,
                                    shown.copies);
        context_->Display(shown.prs, 0, -1, false);
        context_->Deactivate(shown.prs);
        if (toolpathsHidden_) {
            context_->Erase(shown.prs, false);
        }
    }
}

void Scene::applyHighlightColours() {
    // Selected items and the one under the cursor, unlit (the colour stays the same whichever
    // way a face points), with thick edges.
    for (const auto type : {Prs3d_TypeOfHighlight_Selected, Prs3d_TypeOfHighlight_LocalSelected,
                            Prs3d_TypeOfHighlight_Dynamic, Prs3d_TypeOfHighlight_LocalDynamic}) {
        const bool selected =
            type == Prs3d_TypeOfHighlight_Selected || type == Prs3d_TypeOfHighlight_LocalSelected;
        const occ::handle<Prs3d_Drawer>& style = context_->HighlightStyle(type);
        const Quantity_Color colour = quantity(selected ? colors_.selected : colors_.hover);
        style->SetColor(colour);
        occ::handle<Prs3d_ShadingAspect> shading = new Prs3d_ShadingAspect();
        shading->SetColor(colour);
        shading->Aspect()->SetShadingModel(Graphic3d_TypeOfShadingModel_Unlit);
        style->SetShadingAspect(shading);
        style->SetWireAspect(new Prs3d_LineAspect(colour, Aspect_TOL_SOLID, 3.0));
        style->SetLineAspect(new Prs3d_LineAspect(colour, Aspect_TOL_SOLID, 3.0));
    }
}

void Scene::applyModelColor() {
    // Called for every simulation frame: recolour (and so recompute) the models only when their
    // colour changes.
    const std::uint32_t wanted = simActive_ && (stockTransparency_ > 0.0 || modelsGhosted_)
                                     ? colors_.partThroughStock
                                     : colors_.part;
    if (wanted == modelColor_) {
        return;
    }
    modelColor_ = wanted;
    for (auto& [id, shown] : shown_) {
        if (!shown.fixture && !shown.colour && !shown.stock) {
            context_->SetColor(shown.ais, quantity(wanted), false);
        }
    }
}

void Scene::activateSelection(const occ::handle<AIS_Shape>& shape) {
    if (!shape) {
        return;
    }
    // Faces and edges at once: a click picks whatever is under the cursor.
    context_->SetSelectionModeActive(shape, AIS_Shape::SelectionMode(TopAbs_FACE), true,
                                     AIS_SelectionModesConcurrency_Multiple);
    context_->SetSelectionModeActive(shape, AIS_Shape::SelectionMode(TopAbs_EDGE), true,
                                     AIS_SelectionModesConcurrency_Multiple);
    context_->SetSelectionModeActive(shape, AIS_Shape::SelectionMode(TopAbs_VERTEX), vertexPicking_,
                                     AIS_SelectionModesConcurrency_Multiple);
}

void Scene::setBusyText(const std::string& text) {
    if (text.empty()) {
        if (busyLabel_) {
            context_->Remove(busyLabel_, false);
            busyLabel_.Nullify();
        }
        return;
    }
    occ::handle<AIS_TextLabel> label = occ::down_cast<AIS_TextLabel>(busyLabel_);
    if (!label) {
        label = new AIS_TextLabel();
        label->SetPosition(gp_Pnt(0.0, 0.0, 0.0));
        label->SetHJustification(Graphic3d_HTA_LEFT);
        label->SetVJustification(Graphic3d_VTA_TOP);
        label->SetHeight(15.0);
        label->SetColor(Quantity_Color(1.0, 0.82, 0.30, Quantity_TOC_sRGB));
        label->SetDisplayType(Aspect_TODT_SHADOW);
        label->SetColorSubTitle(Quantity_Color(0.0, 0.0, 0.0, Quantity_TOC_sRGB));
        label->SetTransformPersistence(new Graphic3d_TransformPers(
            Graphic3d_TMF_2d, Aspect_TOTP_LEFT_UPPER, NCollection_Vec2<int>(14, 14)));
        label->SetZLayer(Graphic3d_ZLayerId_TopOSD);
        label->SetText(TCollection_ExtendedString(text.c_str(), true));
        busyLabel_ = label;
        context_->Display(label, 0, -1, false);
        context_->Deactivate(label);
    } else {
        label->SetText(TCollection_ExtendedString(text.c_str(), true));
        context_->Redisplay(label, false);
    }
}

int Scene::machinePartIndex(const occ::handle<AIS_InteractiveObject>& picked) const {
    if (const auto part = occ::down_cast<MachinePartPrs>(picked)) {
        return static_cast<int>(part->index());
    }
    int index = -1;
    for (std::size_t i = 0; i < machinePrs_.size(); ++i) {
        if (!machinePrs_[i].solid.isNull() && machinePrs_[i].prs == picked) {
            index = static_cast<int>(i);
        }
    }
    return index;
}

cad::Model Scene::machineSolid(int index) const {
    return index >= 0 && static_cast<std::size_t>(index) < machinePrs_.size()
               ? machinePrs_[static_cast<std::size_t>(index)].solid
               : cad::Model();
}

} // namespace ocam::view
