// SPDX-FileCopyrightText: OxCAM contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#include "ModelImpl.hpp"
#include "ocam/cad/occt/ShapeAccess.hpp"

#include <ocam/foundation/Error.hpp>

#include <APIHeaderSection_MakeHeader.hxx>
#include <BRepAlgoAPI_Cut.hxx>
#include <BRepBndLib.hxx>
#include <BRepBuilderAPI_Copy.hxx>
#include <BRepBuilderAPI_Transform.hxx>
#include <BRepGProp.hxx>
#include <BRep_Builder.hxx>
#include <Bnd_Box.hxx>
#include <DESTEP_Parameters.hxx>
#include <GProp_GProps.hxx>
#include <IFSelect_WorkLibrary.hxx>
#include <Interface_Check.hxx>
#include <Interface_EntityIterator.hxx>
#include <Interface_Graph.hxx>
#include <Interface_Protocol.hxx>
#include <Interface_ReportEntity.hxx>
#include <Message.hxx>
#include <Message_Messenger.hxx>
#include <Message_Printer.hxx>
#include <Message_ProgressIndicator.hxx>
#include <Message_ProgressScope.hxx>
#include <STEPControl_Reader.hxx>
#include <STEPControl_Writer.hxx>
#include <Standard_Failure.hxx>
#include <StepData_StepModel.hxx>
#include <StepGeom_CartesianPoint.hxx>
#include <StepGeom_Curve.hxx>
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
#include <StepShape_VertexLoop.hxx>
#include <StepShape_VertexPoint.hxx>
#include <TopExp.hxx>
#include <TopoDS_Compound.hxx>
#include <XSControl_WorkSession.hxx>
#include <cstdint>
#include <mutex>
#include <sstream>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace ocam::cad {
namespace {

/// Keeps the STEP writer's transfer statistics off the console while it lives.
class QuietMessages {
public:
    QuietMessages() : lock_(mutex()) {
        for (const auto& printer : Message::DefaultMessenger()->Printers()) {
            levels_.push_back(printer->GetTraceLevel());
            printer->SetTraceLevel(Message_Fail);
        }
    }
    ~QuietMessages() {
        std::size_t i = 0;
        for (const auto& printer : Message::DefaultMessenger()->Printers()) {
            if (i < levels_.size()) {
                printer->SetTraceLevel(levels_[i++]);
            }
        }
    }
    QuietMessages(const QuietMessages&) = delete;
    QuietMessages& operator=(const QuietMessages&) = delete;

private:
    static std::mutex& mutex() {
        static std::mutex m;
        return m;
    }
    std::lock_guard<std::mutex> lock_;
    std::vector<Message_Gravity> levels_;
};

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

void refuseFailedRead(const occ::handle<Interface_ReportEntity>& report, const std::string& label,
                      const std::string& sourceName) {
    if (report.IsNull()) {
        return;
    }
    const occ::handle<Interface_Check>& check = report->Check();
    for (int k = 1; k <= check->NbFails(); ++k) {
        const std::string why = check->CFail(k);
        if (!harmlessReadFailure(why)) {
            throw Error(ErrorCode::Parse,
                        "damaged STEP data in " + sourceName + ": " + label + ": " + why);
        }
    }
}

// Refuses STEP data in which an entity refers back to itself, directly or through others (a curve
// whose 3D curve is itself): OpenCASCADE follows such a chain until the stack overflows.
void refuseReferenceCycles(const occ::handle<StepData_StepModel>& model,
                           const occ::handle<Interface_Protocol>& protocol,
                           const std::string& sourceName) {
    const Interface_Graph graph(model, protocol, false);
    const int count = model->NbEntities();
    enum : std::uint8_t { Unseen, OnPath, Done };
    std::vector<std::uint8_t> state(static_cast<std::size_t>(count) + 1, Unseen);
    std::vector<std::pair<int, std::vector<int>>> path; // entity, the ones it refers to left
    const auto refersTo = [&](int num) {
        std::vector<int> shared;
        for (Interface_EntityIterator it = graph.Shareds(model->Value(num)); it.More(); it.Next()) {
            if (const int next = model->Number(it.Value()); next > 0) {
                shared.push_back(next);
            }
        }
        return shared;
    };
    for (int root = 1; root <= count; ++root) {
        if (state[static_cast<std::size_t>(root)] != Unseen) {
            continue;
        }
        state[static_cast<std::size_t>(root)] = OnPath;
        path.emplace_back(root, refersTo(root));
        while (!path.empty()) {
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
void refuseDamagedModel(const occ::handle<StepData_StepModel>& model,
                        const occ::handle<Interface_Protocol>& protocol,
                        const std::string& sourceName) {
    refuseReferenceCycles(model, protocol, sourceName);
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
        if (occ::down_cast<StepShape_VertexPoint>(vertex).IsNull()) {
            throw Error(ErrorCode::Parse, "damaged STEP data in " + sourceName + ": " + label(at) +
                                              " should end on a VERTEX_POINT; " + label(vertex) +
                                              " is not one");
        }
    };
    for (int i = 1; i <= model->NbEntities(); ++i) {
        const occ::handle<Standard_Transient>& entity = model->Value(i);
        if (model->IsErrorEntity(i)) {
            refuseFailedRead(model->ReportEntity(i), label(entity), sourceName);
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
        } else if (const auto vertex = occ::down_cast<StepShape_VertexPoint>(entity);
                   !vertex.IsNull()) {
            // The vertex is made from an x, y, z point: one with other than 3 coordinates, or
            // another kind of point, crashes it too.
            const auto point = occ::down_cast<StepGeom_CartesianPoint>(vertex->VertexGeometry());
            if (point.IsNull() || point->NbCoordinates() != 3) {
                throw Error(ErrorCode::Parse, "damaged STEP data in " + sourceName + ": vertex " +
                                                  label(entity) + " has no x, y, z point");
            }
        }
    }
}

// Reads STEP data as STEPControl_Reader::ReadFile and ReadStream do, but checks the model before
// the reader gets it: handing it over runs OpenCASCADE's own checks, which crash on some damage as
// well (#506). `readInto` reads with the work library into the model; false if it could not.
template <class ReadInto>
bool readChecked(STEPControl_Reader& reader, const std::string& sourceName, ReadInto readInto) {
    const occ::handle<XSControl_WorkSession> session = reader.WS();
    const occ::handle<IFSelect_WorkLibrary> library = session->WorkLibrary();
    const occ::handle<Interface_Protocol> protocol = session->Protocol();
    if (library.IsNull() || protocol.IsNull()) {
        return false;
    }
    occ::handle<StepData_StepModel> stepModel = new StepData_StepModel;
    stepModel->InternalParameters.InitFromStatic();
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
    refuseDamagedModel(stepModel, protocol, sourceName);
    session->SetModel(stepModel);
    session->SetLoadedFile(sourceName.c_str());
    session->InitTransferReader(4);
    return true;
}

// Transfers the roots of an already-read STEP model into a shape.
Model transferRoots(STEPControl_Reader& reader, std::string_view sourceName, CancelToken& cancel,
                    ProgressSink& progress) {
    cancel.throwIfCancelled();
    reader.SetSystemLengthUnit(1.0); // millimetres
    occ::handle<ProgressAdapter> indicator = new ProgressAdapter(cancel, progress, 0.2, 1.0);
    reader.TransferRoots(indicator->Start());
    cancel.throwIfCancelled();

    TopoDS_Shape shape = reader.OneShape();
    if (shape.IsNull()) {
        throw Error(ErrorCode::Parse,
                    "STEP data contains no transferable shape: " + std::string(sourceName));
    }
    progress.report(1.0, "Done");
    return modelFromShape(shape);
}

} // namespace

Model Model::importStepData(std::string_view stepText, std::string_view sourceName,
                            CancelToken& cancel, ProgressSink& progress) {
    progress.report(0.0, "Reading STEP data");
    std::istringstream stream{std::string(stepText)};
    STEPControl_Reader reader;
    const std::string name(sourceName);
    if (!readChecked(reader, name,
                     [&](const IFSelect_WorkLibrary& library,
                         occ::handle<Interface_InterfaceModel>& model,
                         const occ::handle<Interface_Protocol>& protocol) {
                         return library.ReadStream(name.c_str(), stream, model, protocol);
                     })) {
        throw Error(ErrorCode::Parse, "not readable STEP data: " + std::string(sourceName));
    }
    return transferRoots(reader, sourceName, cancel, progress);
}

Model Model::importStep(const std::filesystem::path& path, CancelToken& cancel,
                        ProgressSink& progress) {
    std::error_code ec;
    if (!std::filesystem::is_regular_file(path, ec)) {
        throw Error(ErrorCode::Io, "STEP file not found: " + utf8Path(path));
    }

    progress.report(0.0, "Reading STEP file");
    STEPControl_Reader reader;
    const std::string name = utf8Path(path);
    if (!readChecked(reader, name,
                     [&](const IFSelect_WorkLibrary& library,
                         occ::handle<Interface_InterfaceModel>& model,
                         const occ::handle<Interface_Protocol>& protocol) {
                         return library.ReadFile(name.c_str(), model, protocol);
                     })) {
        throw Error(ErrorCode::Parse, "not a readable STEP file: " + utf8Path(path));
    }
    cancel.throwIfCancelled();

    reader.SetSystemLengthUnit(1.0); // millimetres
    occ::handle<ProgressAdapter> indicator = new ProgressAdapter(cancel, progress, 0.2, 1.0);
    reader.TransferRoots(indicator->Start());
    cancel.throwIfCancelled();

    TopoDS_Shape shape = reader.OneShape();
    if (shape.IsNull()) {
        throw Error(ErrorCode::Parse,
                    "STEP file contains no transferable shape: " + utf8Path(path));
    }
    progress.report(1.0, "Done");
    return modelFromShape(shape);
}

Model Model::importStep(const std::filesystem::path& path) {
    CancelToken cancel;
    NullProgress progress;
    return importStep(path, cancel, progress);
}

void Model::exportStep(const std::filesystem::path& path, LengthUnit unit) const {
    DESTEP_Parameters params;
    params.WriteUnit = unit == LengthUnit::Inch ? UnitsMethods_LengthUnit_Inch
                                                : UnitsMethods_LengthUnit_Millimeter;
    const QuietMessages quiet;
    STEPControl_Writer writer;
    if (writer.Transfer(impl_->shape, STEPControl_AsIs, params) != IFSelect_RetDone ||
        writer.Write(utf8Path(path).c_str()) != IFSelect_RetDone) {
        throw Error(ErrorCode::Io, "failed to write STEP file: " + utf8Path(path));
    }
}

std::string Model::exportStepData(LengthUnit unit) const {
    DESTEP_Parameters params;
    params.WriteUnit = unit == LengthUnit::Inch ? UnitsMethods_LengthUnit_Inch
                                                : UnitsMethods_LengthUnit_Millimeter;
    const QuietMessages quiet;
    STEPControl_Writer writer;
    std::ostringstream out;
    if (writer.Transfer(impl_->shape, STEPControl_AsIs, params) != IFSelect_RetDone ||
        writer.WriteStream(out) != IFSelect_RetDone) {
        throw Error(ErrorCode::Io, "failed to write STEP data");
    }
    return std::move(out).str();
}

Model compound(const std::vector<Model>& models) {
    std::vector<const Model*> real;
    for (const Model& m : models) {
        if (!m.isNull()) {
            real.push_back(&m);
        }
    }
    if (real.size() == 1) {
        return *real.front();
    }
    TopoDS_Compound all;
    BRep_Builder builder;
    builder.MakeCompound(all);
    for (const Model* m : real) {
        builder.Add(all, m->impl().shape);
    }
    return modelFromShape(all);
}

Model transformed(const Model& model, const Transform3& xf) {
    gp_Trsf trsf;
    const Mat3& r = xf.linear();
    const Vec3 t = xf.translation();
    trsf.SetValues(r(0, 0), r(0, 1), r(0, 2), t.x(), r(1, 0), r(1, 1), r(1, 2), t.y(), r(2, 0),
                   r(2, 1), r(2, 2), t.z());
    // Copied, so the result carries no location: names and colours read from STEP stay on it.
    return modelFromShape(BRepBuilderAPI_Transform(model.impl().shape, trsf, true).Shape());
}

Model subtracted(const Model& model, const Model& removed) {
    if (model.isNull() || removed.isNull()) {
        throw Error(ErrorCode::InvalidArgument, "a cut needs two models");
    }
    BRepAlgoAPI_Cut cut(model.impl().shape, removed.impl().shape);
    if (!cut.IsDone()) {
        throw Error(ErrorCode::Internal, "the model could not be cut");
    }
    return modelFromShape(cut.Shape());
}

namespace {

ModelInfo computeInfo(const TopoDS_Shape& shape) {
    ModelInfo info;

    auto count = [&](TopAbs_ShapeEnum type) {
        ShapeIndexMap map;
        TopExp::MapShapes(shape, type, map);
        return static_cast<std::size_t>(map.Extent());
    };
    info.solids = count(TopAbs_SOLID);
    info.shells = count(TopAbs_SHELL);
    info.faces = count(TopAbs_FACE);
    info.edges = count(TopAbs_EDGE);

    Bnd_Box box;
    BRepBndLib::AddOptimal(shape, box, false, false);
    if (!box.IsVoid()) {
        double x0 = 0, y0 = 0, z0 = 0, x1 = 0, y1 = 0, z1 = 0;
        box.Get(x0, y0, z0, x1, y1, z1);
        info.bounds.extend(Vec3(x0, y0, z0));
        info.bounds.extend(Vec3(x1, y1, z1));
    }

    GProp_GProps volume;
    BRepGProp::VolumeProperties(shape, volume);
    info.volume = volume.Mass();
    if (info.volume > 0.0) {
        const gp_Pnt c = volume.CentreOfMass();
        info.centreOfMass = Vec3(c.X(), c.Y(), c.Z());
    }

    GProp_GProps surface;
    BRepGProp::SurfaceProperties(shape, surface);
    info.surfaceArea = surface.Mass();
    return info;
}

} // namespace

ModelInfo Model::info() const {
    std::call_once(impl_->info->once, [this] { impl_->info->info = computeInfo(impl_->shape); });
    return impl_->info->info;
}

const TopoDS_Shape& occtShape(const Model& model) {
    return model.impl().shape;
}

Model Model::independentCopy() const {
    if (!impl_) {
        return {};
    }
    // Geometry and triangulation copied (copyGeom, copyMesh); the info cache is the same model's.
    auto impl = std::make_shared<Impl>(Impl{BRepBuilderAPI_Copy(impl_->shape, true, true).Shape()});
    impl->info = impl_->info;
    return Model(std::move(impl));
}

Model modelFromShape(const TopoDS_Shape& shape) {
    return Model(std::make_shared<const Model::Impl>(Model::Impl{shape}));
}

} // namespace ocam::cad
