// SPDX-FileCopyrightText: OxCAM contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#include "StepRead.hpp"

#include "ModelImpl.hpp"
#include "StepStyles.hpp"

#include <ocam/foundation/Error.hpp>

#include <APIHeaderSection_MakeHeader.hxx>
#include <DESTEP_Parameters.hxx>
#include <IFSelect_WorkLibrary.hxx>
#include <Interface_Check.hxx>
#include <Interface_EntityIterator.hxx>
#include <Interface_Graph.hxx>
#include <Interface_Protocol.hxx>
#include <Interface_ReportEntity.hxx>
#include <STEPControl_Reader.hxx>
#include <Standard_Failure.hxx>
#include <StepBasic_NamedUnit.hxx>
#include <StepBasic_SiUnitAndSolidAngleUnit.hxx>
#include <StepData_StepModel.hxx>
#include <StepGeom_CartesianPoint.hxx>
#include <StepGeom_Curve.hxx>
#include <StepGeom_GeometricRepresentationItem.hxx>
#include <StepGeom_Pcurve.hxx>
#include <StepGeom_Surface.hxx>
#include <StepRepr_DefinitionalRepresentation.hxx>
#include <StepRepr_Representation.hxx>
#include <StepRepr_RepresentationItem.hxx>
#include <StepShape_ConnectedFaceSet.hxx>
#include <StepShape_EdgeCurve.hxx>
#include <StepShape_EdgeLoop.hxx>
#include <StepShape_Face.hxx>
#include <StepShape_FaceBound.hxx>
#include <StepShape_FaceSurface.hxx>
#include <StepShape_Loop.hxx>
#include <StepShape_ManifoldSolidBrep.hxx>
#include <StepShape_OrientedEdge.hxx>
#include <StepShape_PolyLoop.hxx>
#include <StepShape_TopologicalRepresentationItem.hxx>
#include <StepShape_VertexLoop.hxx>
#include <StepShape_VertexPoint.hxx>
#include <XSControl_WorkSession.hxx>
#include <cstddef>
#include <cstdint>
#include <sstream>
#include <string>
#include <unordered_set>
#include <utility>
#include <vector>

namespace ocam::cad {
namespace {

// How many entities the checks look at between two looks at the cancel token.
constexpr std::size_t kCancelEvery = 1024;

// A value OpenCASCADE could not read and replaced with a harmless one: a name that is no quoted
// string (CAD programs write `$`), a rounded number, a boolean, logical or enumeration it set to a
// default. Every other failure leaves a link to another entity, or a list or number the faces are
// built from, empty.
bool harmlessReadFailure(std::string_view why) {
    for (const std::string_view harmless :
         {"not a quoted String", "was rounded", "It was set to true", "Enumeration", "Logical"}) {
        if (why.find(harmless) != std::string_view::npos) {
            return true;
        }
    }
    return false;
}

// The first failure of an entity that left something empty, or nothing if there is none.
std::string readFailure(const occ::handle<Interface_ReportEntity>& report) {
    // A unit's dimensional exponents, which nothing reads: Creo writes `*` for a degree's.
    const auto unreadDimensions = [&](std::string_view why) {
        return why.find("(dimensions)") != std::string_view::npos &&
               report->Concerned()->IsKind(STANDARD_TYPE(StepBasic_NamedUnit));
    };
    if (!report.IsNull()) {
        const occ::handle<Interface_Check>& check = report->Check();
        for (int k = 1; k <= check->NbFails(); ++k) {
            if (std::string why = check->CFail(k);
                !harmlessReadFailure(why) && !unreadDimensions(why)) {
                return why;
            }
        }
    }
    return {};
}

// Refuses STEP data in which an entity refers back to itself, directly or through others (a curve
// whose 3D curve is itself): OpenCASCADE follows such a chain until the stack overflows.
void refuseReferenceCycles(const occ::handle<StepData_StepModel>& model,
                           const Interface_Graph& graph, const std::string& sourceName,
                           CancelToken& cancel) {
    std::size_t steps = 0;
    const int count = model->NbEntities();
    enum : std::uint8_t { Unseen, OnPath, Done };
    std::vector<std::uint8_t> state(static_cast<std::size_t>(count) + 1, Unseen);
    std::vector<std::pair<int, std::vector<int>>> path; // entity, the ones it refers to left
    // Only geometry and topology: the links OpenCASCADE follows into itself as it builds a shape.
    // Elsewhere a valid file may loop, as a presentation style whose context is the
    // representation that holds it.
    const auto shape = [&](int num) {
        const occ::handle<Standard_Transient>& entity = model->Value(num);
        return entity->IsKind(STANDARD_TYPE(StepGeom_GeometricRepresentationItem)) ||
               entity->IsKind(STANDARD_TYPE(StepShape_TopologicalRepresentationItem));
    };
    const auto refersTo = [&](int num) {
        std::vector<int> shared;
        for (Interface_EntityIterator it = graph.Shareds(model->Value(num)); it.More(); it.Next()) {
            if (const int next = model->Number(it.Value()); next > 0 && shape(next)) {
                shared.push_back(next);
            }
        }
        return shared;
    };
    for (int root = 1; root <= count; ++root) {
        if (state[static_cast<std::size_t>(root)] != Unseen || !shape(root)) {
            continue;
        }
        state[static_cast<std::size_t>(root)] = OnPath;
        path.emplace_back(root, refersTo(root));
        while (!path.empty()) {
            if (++steps % kCancelEvery == 0) {
                cancel.throwIfCancelled();
            }
            auto& [num, left] = path.back();
            if (left.empty()) {
                state[static_cast<std::size_t>(num)] = Done;
                path.pop_back();
                continue;
            }
            const int next = left.back();
            left.pop_back();
            if (state[static_cast<std::size_t>(next)] == OnPath) {
                throw Error(ErrorCode::Parse,
                            "damaged STEP data in " + sourceName + ": #" +
                                std::to_string(model->IdentLabel(model->Value(next))) +
                                " refers back to itself");
            }
            if (state[static_cast<std::size_t>(next)] == Unseen) {
                state[static_cast<std::size_t>(next)] = OnPath;
                path.emplace_back(next, refersTo(next));
            }
        }
    }
}

// Refuses a STEP model OpenCASCADE would crash on while it builds the faces. It reads on past what
// it cannot read (a syntax error, a reference to nothing or to the wrong kind of entity) and leaves
// that link empty or of the wrong kind, then follows it without a check: from a shell to its
// faces, their bounds and loops, the oriented edges, the edges, their vertices and their points.
// An entity that only says how something looks never refuses the file: its links are repaired.
void refuseDamagedModel(const occ::handle<StepData_StepModel>& model,
                        const occ::handle<Interface_Protocol>& protocol,
                        const std::string& sourceName, CancelToken& cancel) {
    const Interface_Graph graph(model, protocol, false);
    cancel.throwIfCancelled();
    refuseReferenceCycles(model, graph, sourceName, cancel);
    const auto label = [&](const occ::handle<Standard_Transient>& entity) {
        return "#" + std::to_string(model->IdentLabel(entity));
    };
    const auto missing = [&](const occ::handle<Standard_Transient>& at) {
        throw Error(ErrorCode::Parse, "damaged STEP data in " + sourceName + ": " + label(at) +
                                          " refers to an entity that could not be read");
    };
    const auto requireAll = [&](const occ::handle<Standard_Transient>& at, const auto& list) {
        if (list.IsNull()) {
            missing(at);
        }
        for (int k = list->Lower(); k <= list->Upper(); ++k) {
            if (list->Value(k).IsNull()) {
                missing(at);
            }
        }
    };
    const auto requireVertexPoint = [&](const occ::handle<Standard_Transient>& at,
                                        const occ::handle<StepShape_Vertex>& vertex) {
        if (vertex.IsNull()) {
            missing(at);
        }
        const auto vertexPoint = occ::down_cast<StepShape_VertexPoint>(vertex);
        if (vertexPoint.IsNull()) {
            throw Error(ErrorCode::Parse, "damaged STEP data in " + sourceName + ": " + label(at) +
                                              " should end on a VERTEX_POINT; " + label(vertex) +
                                              " is not one");
        }
        // The vertex is made from an x, y, z point: one with other than 3 coordinates, or another
        // kind of point, crashes it too. A vertex no edge or loop ends on is never made.
        const auto point = occ::down_cast<StepGeom_CartesianPoint>(vertexPoint->VertexGeometry());
        if (point.IsNull() || point->NbCoordinates() != 3) {
            throw Error(ErrorCode::Parse, "damaged STEP data in " + sourceName + ": vertex " +
                                              label(vertex) + " has no x, y, z point");
        }
    };
    std::unordered_set<const Standard_Transient*> unread;
    for (int i = 1; i <= model->NbEntities(); ++i) {
        if (i % kCancelEvery == 0) {
            cancel.throwIfCancelled();
        }
        const occ::handle<Standard_Transient>& entity = model->Value(i);
        const std::string failure = readFailure(model->ReportEntity(i));
        if (onlyPresentation(entity)) {
            // How something looks: the file loses a colour at most (#555).
            if (!failure.empty()) {
                unread.insert(entity.get());
            }
            continue;
        }
        if (const auto steradian = occ::down_cast<StepBasic_SiUnitAndSolidAngleUnit>(entity);
            !failure.empty() && !steradian.IsNull()) {
            // No shape has a solid angle in it, but every file names its unit; Spatial's
            // translator writes the parts of this one in an order OpenCASCADE does not take.
            steradian->Init(false, StepBasic_spExa, StepBasic_sunSteradian);
            continue;
        }
        if (!failure.empty()) {
            throw Error(ErrorCode::Parse, "damaged STEP data in " + sourceName + ": " +
                                              label(entity) + ": " + failure);
        }
        if (const auto faces = occ::down_cast<StepShape_ConnectedFaceSet>(entity);
            !faces.IsNull()) {
            requireAll(entity, faces->CfsFaces());
        } else if (const auto face = occ::down_cast<StepShape_Face>(entity); !face.IsNull()) {
            const auto bounds = face->Bounds();
            requireAll(entity, bounds);
            for (int k = bounds->Lower(); k <= bounds->Upper(); ++k) {
                if (bounds->Value(k)->Bound().IsNull()) {
                    missing(entity);
                }
            }
            if (const auto surface = occ::down_cast<StepShape_FaceSurface>(entity);
                !surface.IsNull() && surface->FaceGeometry().IsNull()) {
                missing(entity);
            }
        } else if (const auto bound = occ::down_cast<StepShape_FaceBound>(entity);
                   !bound.IsNull() && bound->Bound().IsNull()) {
            missing(entity);
        } else if (const auto brep = occ::down_cast<StepShape_ManifoldSolidBrep>(entity);
                   !brep.IsNull() && brep->Outer().IsNull()) {
            missing(entity);
        } else if (const auto edges = occ::down_cast<StepShape_EdgeLoop>(entity); !edges.IsNull()) {
            requireAll(entity, edges->EdgeList());
        } else if (const auto points = occ::down_cast<StepShape_PolyLoop>(entity);
                   !points.IsNull()) {
            requireAll(entity, points->Polygon());
        } else if (const auto loop = occ::down_cast<StepShape_VertexLoop>(entity); !loop.IsNull()) {
            requireVertexPoint(entity, loop->LoopVertex());
        } else if (const auto oriented = occ::down_cast<StepShape_OrientedEdge>(entity);
                   !oriented.IsNull()) {
            if (oriented->EdgeElement().IsNull()) {
                missing(entity);
            }
        } else if (const auto edge = occ::down_cast<StepShape_EdgeCurve>(entity); !edge.IsNull()) {
            requireVertexPoint(entity, edge->EdgeStart());
            requireVertexPoint(entity, edge->EdgeEnd());
            if (edge->EdgeGeometry().IsNull()) {
                missing(entity);
            }
        } else if (const auto representation = occ::down_cast<StepRepr_Representation>(entity);
                   !representation.IsNull()) {
            if (const auto items = representation->Items(); !items.IsNull()) {
                requireAll(entity, items);
            }
        } else if (const auto pcurve = occ::down_cast<StepGeom_Pcurve>(entity); !pcurve.IsNull()) {
            // The 2D curve of an edge on a face: the first item of its representation.
            const auto curve = pcurve->ReferenceToCurve();
            if (curve.IsNull() || curve->NbItems() < 1 ||
                occ::down_cast<StepGeom_Curve>(curve->ItemsValue(1)).IsNull()) {
                missing(entity);
            }
        }
    }
    cancel.throwIfCancelled();
    repairStyles(model, graph, unread);
}

// Reads STEP data as STEPControl_Reader::ReadFile and ReadStream do, but checks the model before
// the reader gets it: handing it over runs OpenCASCADE's own checks, which crash on some damage as
// well (#506). `readInto` reads with the work library into the model; false if it could not.
// `params` are the reader's parameters, or null for the defaults.
template <class ReadInto>
bool readChecked(STEPControl_Reader& reader, const std::string& sourceName,
                 const DESTEP_Parameters* params, CancelToken& cancel, ReadInto readInto) {
    const occ::handle<XSControl_WorkSession> session = reader.WS();
    const occ::handle<IFSelect_WorkLibrary> library = session->WorkLibrary();
    const occ::handle<Interface_Protocol> protocol = session->Protocol();
    if (library.IsNull() || protocol.IsNull()) {
        return false;
    }
    occ::handle<StepData_StepModel> stepModel = new StepData_StepModel;
    if (params) {
        stepModel->InternalParameters = *params;
    } else {
        stepModel->InternalParameters.InitFromStatic();
    }
    stepModel->SetSourceCodePage(stepModel->InternalParameters.ReadCodePage);
    APIHeaderSection_MakeHeader header;
    header.Apply(stepModel);
    occ::handle<Interface_InterfaceModel> model = stepModel;
    try {
        if (readInto(*library, model, protocol) != 0) {
            return false;
        }
    } catch (const Standard_Failure&) {
        return false;
    }
    stepModel = occ::down_cast<StepData_StepModel>(model);
    if (stepModel.IsNull()) {
        return false;
    }
    cancel.throwIfCancelled();
    refuseDamagedModel(stepModel, protocol, sourceName, cancel);
    session->SetModel(stepModel);
    session->SetLoadedFile(sourceName.c_str());
    session->InitTransferReader(4);
    return true;
}

} // namespace

void readStepFile(STEPControl_Reader& reader, const std::filesystem::path& path,
                  const DESTEP_Parameters* params, CancelToken& cancel) {
    const std::string name = utf8Path(path);
    if (!readChecked(reader, name, params, cancel,
                     [&](const IFSelect_WorkLibrary& library,
                         occ::handle<Interface_InterfaceModel>& model,
                         const occ::handle<Interface_Protocol>& protocol) {
                         return library.ReadFile(name.c_str(), model, protocol);
                     })) {
        throw Error(ErrorCode::Parse, "not a readable STEP file: " + name);
    }
}

void readStepText(STEPControl_Reader& reader, std::string_view text, std::string_view sourceName,
                  CancelToken& cancel) {
    std::istringstream stream{std::string(text)};
    const std::string name(sourceName);
    if (!readChecked(reader, name, nullptr, cancel,
                     [&](const IFSelect_WorkLibrary& library,
                         occ::handle<Interface_InterfaceModel>& model,
                         const occ::handle<Interface_Protocol>& protocol) {
                         return library.ReadStream(name.c_str(), stream, model, protocol);
                     })) {
        throw Error(ErrorCode::Parse, "not readable STEP data: " + name);
    }
}

} // namespace ocam::cad
