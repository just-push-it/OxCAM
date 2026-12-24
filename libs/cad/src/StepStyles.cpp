// SPDX-FileCopyrightText: OxCAM contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#include "StepStyles.hpp"

#include <Interface_Check.hxx>
#include <Interface_EntityIterator.hxx>
#include <Interface_Graph.hxx>
#include <Interface_ReportEntity.hxx>
#include <NCollection_HArray1.hxx>
#include <Quantity_Color.hxx>
#include <STEPConstruct_Styles.hxx>
#include <Standard_Type.hxx>
#include <StepData_StepModel.hxx>
#include <StepData_UndefinedEntity.hxx>
#include <StepGeom_GeometricRepresentationItem.hxx>
#include <StepRepr_MappedItem.hxx>
#include <StepShape_GeometricSet.hxx>
#include <StepShape_ShapeRepresentation.hxx>
#include <StepShape_TopologicalRepresentationItem.hxx>
#include <StepVisual_Colour.hxx>
#include <StepVisual_ColourRgb.hxx>
#include <StepVisual_ContextDependentOverRidingStyledItem.hxx>
#include <StepVisual_CurveStyle.hxx>
#include <StepVisual_FillAreaStyleColour.hxx>
#include <StepVisual_Invisibility.hxx>
#include <StepVisual_InvisibleItem.hxx>
#include <StepVisual_OverRidingStyledItem.hxx>
#include <StepVisual_PreDefinedColour.hxx>
#include <StepVisual_PreDefinedItem.hxx>
#include <StepVisual_PresentationStyleByContext.hxx>
#include <StepVisual_PresentedItem.hxx>
#include <StepVisual_RenderingPropertiesSelect.hxx>
#include <StepVisual_StyleContextSelect.hxx>
#include <StepVisual_SurfaceSideStyle.hxx>
#include <StepVisual_SurfaceStyleRenderingWithProperties.hxx>
#include <StepVisual_SurfaceStyleUsage.hxx>
#include <StepVisual_TessellatedItem.hxx>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <string_view>
#include <utility>
#include <vector>

namespace ocam::cad {
namespace {

using Unread = std::unordered_set<const Standard_Transient*>;

// How many entities are looked at between two looks at the cancel token.
constexpr int kCancelEvery = 1024;

// A colour STEPConstruct_Styles::DecodeColor can decode. It throws on a negative component and
// crashes on a named colour without a name; one that was not read has components never set.
bool usable(const occ::handle<StepVisual_Colour>& colour, const Unread& unread) {
    if (colour.IsNull() || unread.contains(colour.get())) {
        return false;
    }
    if (const auto rgb = occ::down_cast<StepVisual_ColourRgb>(colour); !rgb.IsNull()) {
        for (const double c : {rgb->Red(), rgb->Green(), rgb->Blue()}) {
            if (!std::isfinite(c) || c < 0.0) {
                return false;
            }
        }
    } else if (const auto named = occ::down_cast<StepVisual_PreDefinedColour>(colour);
               !named.IsNull() && (named->GetPreDefinedItem().IsNull() ||
                                   named->GetPreDefinedItem()->Name().IsNull())) {
        return false;
    }
    Quantity_Color decoded;
    return STEPConstruct_Styles::DecodeColor(colour, decoded);
}

// Cuts a chain of styles, each overriding the next, that comes back to one of its own: the reader
// follows it until the stack overflows.
void cutOverridingLoops(const occ::handle<StepData_StepModel>& model, CancelToken& cancel) {
    Unread done;
    for (int i = 1; i <= model->NbEntities(); ++i) {
        if (i % kCancelEvery == 0) {
            cancel.throwIfCancelled();
        }
        std::unordered_set<const Standard_Transient*> path;
        auto style = occ::down_cast<StepVisual_OverRidingStyledItem>(model->Value(i));
        while (!style.IsNull() && !done.contains(style.get())) {
            path.insert(style.get());
            const auto next =
                occ::down_cast<StepVisual_OverRidingStyledItem>(style->OverRiddenStyle());
            if (!next.IsNull() && path.contains(next.get())) {
                style->SetOverRiddenStyle(nullptr);
                break;
            }
            style = next;
        }
        done.merge(path);
    }
}

// How well a loop of references is cut at `entity`; 0 for not at all.
int cutRank(const occ::handle<Standard_Transient>& entity) {
    if (entity->IsKind(STANDARD_TYPE(StepVisual_PresentationStyleByContext))) {
        return 3;
    }
    if (entity->IsKind(STANDARD_TYPE(StepVisual_ContextDependentOverRidingStyledItem))) {
        return 2;
    }
    return onlyPresentation(entity) ? 1 : 0;
}

// Empties the context of a style: entities that hold each other in a loop are never freed.
void dropContext(const occ::handle<Standard_Transient>& entity) {
    if (const auto style = occ::down_cast<StepVisual_PresentationStyleByContext>(entity);
        !style.IsNull()) {
        style->SetStyleContext(StepVisual_StyleContextSelect());
    } else if (const auto item =
                   occ::down_cast<StepVisual_ContextDependentOverRidingStyledItem>(entity);
               !item.IsNull()) {
        item->SetStyleContext(new NCollection_HArray1<StepVisual_StyleContextSelect>());
    }
}

// Cuts the loops of references that go through a presentation entity: for the names of a part's
// bodies the reader goes up from the part through everything that refers to it, until the stack
// overflows. A valid file may have one (a style whose context is the representation that holds the
// style). An entity that could not be read refers to what the file says, not to what was read of
// it, so its own links cannot be cut: the entity's references are hidden from the graph instead.
void cutReferenceLoops(const occ::handle<StepData_StepModel>& model, const Interface_Graph& graph,
                       CancelToken& cancel) {
    enum : std::uint8_t { Unseen, OnPath, Done };
    std::vector<std::uint8_t> state(static_cast<std::size_t>(model->NbEntities()) + 1, Unseen);
    const auto stateOf = [&](int num) -> std::uint8_t& {
        return state[static_cast<std::size_t>(num)];
    };
    const auto refersTo = [&](int num) {
        std::vector<int> shared;
        for (Interface_EntityIterator it = graph.Shareds(model->Value(num)); it.More(); it.Next()) {
            const occ::handle<Standard_Transient>& entity = it.Value();
            // Geometry and topology refer only to each other.
            const bool geometry =
                entity->IsKind(STANDARD_TYPE(StepGeom_GeometricRepresentationItem)) ||
                entity->IsKind(STANDARD_TYPE(StepShape_TopologicalRepresentationItem));
            if (const int next = model->Number(entity);
                next > 0 && next != num && (!geometry || onlyPresentation(entity))) {
                shared.push_back(next);
            }
        }
        return shared;
    };
    std::vector<std::pair<int, std::vector<int>>> path; // entity, the ones it refers to left
    int steps = 0;
    const auto step = [&] {
        if (++steps % kCancelEvery == 0) {
            steps = 0;
            cancel.throwIfCancelled();
        }
    };
    for (int root = 1; root <= model->NbEntities(); ++root) {
        step();
        if (!onlyPresentation(model->Value(root))) {
            continue;
        }
        while (stateOf(root) == Unseen) {
            stateOf(root) = OnPath;
            path.emplace_back(root, refersTo(root));
            while (!path.empty()) {
                step();
                if (path.back().second.empty()) {
                    stateOf(path.back().first) = Done;
                    path.pop_back();
                    continue;
                }
                const int next = path.back().second.back();
                path.back().second.pop_back();
                if (stateOf(next) == Unseen) {
                    stateOf(next) = OnPath;
                    path.emplace_back(next, refersTo(next));
                    continue;
                }
                if (stateOf(next) == Done) {
                    continue;
                }
                // A loop, from `next` to the end of the path. Cut where it costs the least: at a
                // style's context, which the reader takes no colour through, then at the context
                // of a colour set in an assembly.
                std::size_t cut = path.size();
                int best = 0;
                for (std::size_t k = path.size(); k-- > 0;) {
                    if (const int rank = cutRank(model->Value(path[k].first)); rank > best) {
                        cut = k;
                        best = rank;
                    }
                    if (path[k].first == next) {
                        break;
                    }
                }
                if (cut == path.size()) {
                    continue; // not the styles' doing
                }
                const int num = path[cut].first;
                const occ::handle<Standard_Transient>& entity = model->Value(num);
                const auto report = new Interface_ReportEntity(new Interface_Check(entity), entity);
                report->SetContent(new StepData_UndefinedEntity);
                model->SetReportEntity(num, report);
                dropContext(entity);
                // What the path reached through it is looked at again.
                for (std::size_t k = cut + 1; k < path.size(); ++k) {
                    stateOf(path[k].first) = Unseen;
                }
                stateOf(num) = Done;
                path.resize(cut);
            }
        }
    }
}

} // namespace

bool onlyPresentation(const occ::handle<Standard_Transient>& entity) {
    // Shapes are made from these: items and representations of shapes, copies placed by a map.
    for (const occ::handle<Standard_Type>& shape :
         {STANDARD_TYPE(StepVisual_TessellatedItem), STANDARD_TYPE(StepShape_ShapeRepresentation),
          STANDARD_TYPE(StepShape_GeometricSet), STANDARD_TYPE(StepRepr_MappedItem)}) {
        if (entity->IsKind(shape)) {
            return false;
        }
    }
    // StepVisual is OpenCASCADE's package of the schema's presentation entities.
    return std::string_view(entity->DynamicType()->Name()).starts_with("StepVisual_") ||
           entity->IsKind(STANDARD_TYPE(StepVisual_PresentedItem));
}

void repairStyles(const occ::handle<StepData_StepModel>& model, const Interface_Graph& graph,
                  const Unread& unread, CancelToken& cancel) {
    cutReferenceLoops(model, graph, cancel);
    cutOverridingLoops(model, cancel);
    for (int i = 1; i <= model->NbEntities(); ++i) {
        if (i % kCancelEvery == 0) {
            cancel.throwIfCancelled();
        }
        const occ::handle<Standard_Transient>& entity = model->Value(i);
        if (const auto fill = occ::down_cast<StepVisual_FillAreaStyleColour>(entity);
            !fill.IsNull()) {
            if (!usable(fill->FillColour(), unread)) {
                fill->SetFillColour(nullptr);
            }
        } else if (const auto curve = occ::down_cast<StepVisual_CurveStyle>(entity);
                   !curve.IsNull()) {
            if (!usable(curve->CurveColour(), unread)) {
                curve->SetCurveColour(nullptr);
            }
        } else if (const auto usage = occ::down_cast<StepVisual_SurfaceStyleUsage>(entity);
                   !usage.IsNull()) {
            if (usage->Style().IsNull()) {
                usage->Init(StepVisual_ssBoth, new StepVisual_SurfaceSideStyle);
            }
        } else if (const auto hidden = occ::down_cast<StepVisual_Invisibility>(entity);
                   !hidden.IsNull()) {
            if (hidden->InvisibleItems().IsNull()) {
                hidden->SetInvisibleItems(new NCollection_HArray1<StepVisual_InvisibleItem>());
            }
        } else if (const auto rendering =
                       occ::down_cast<StepVisual_SurfaceStyleRenderingWithProperties>(entity);
                   !rendering.IsNull()) {
            // Its colour goes before the fill colour, as white when it has only a transparency:
            // without a colour it must say nothing.
            if (!usable(rendering->SurfaceColour(), unread)) {
                rendering->Init(StepVisual_ssmNormalShading, nullptr,
                                new NCollection_HArray1<StepVisual_RenderingPropertiesSelect>());
            } else if (const auto properties = rendering->Properties(); !properties.IsNull()) {
                for (int k = properties->Lower(); k <= properties->Upper(); ++k) {
                    if (unread.contains(properties->Value(k).Value().get())) {
                        properties->SetValue(k, StepVisual_RenderingPropertiesSelect());
                    }
                }
            }
        }
    }
}

} // namespace ocam::cad
