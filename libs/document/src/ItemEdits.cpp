// SPDX-FileCopyrightText: OxCAM contributors
// SPDX-License-Identifier: GPL-3.0-or-later
//
// The project edits of what a project carries besides its setups (ADR-0010 phase 5): tool
// holders, machines, posts, workholding templates and lathe fittings. Each is added from its file
// (a library) or from its fields in the file's own form, changed by a merge patch of those fields,
// and removed when no setup or tool uses it. Their files (STEP bodies, machine meshes) come from
// the library file, or from the document's caches (Document::keepWorkholdingFiles, ...), which
// the GUI fills before it runs the command.

#include "DocumentEditor.hpp"
#include "Edits.hpp"
#include "Queries.hpp"
#include "Resolve.hpp"
#include "ocam/document/Commands.hpp"
#include "ocam/document/GeometryIds.hpp"
#include "ocam/document/Inspection.hpp"
#include "ocam/document/LatheFitting.hpp"
#include "ocam/document/MachineImport.hpp"
#include "ocam/document/PostSetup.hpp"
#include "ocam/document/ProjectIo.hpp"
#include "ocam/document/Sketch.hpp"
#include "ocam/document/Snippets.hpp"
#include "ocam/document/SoftJaws.hpp"
#include "ocam/document/Workholding.hpp"

#include <ocam/cad/Features.hpp>
#include <ocam/foundation/Cancel.hpp>
#include <ocam/foundation/Json.hpp>
#include <ocam/foundation/Progress.hpp>
#include <ocam/machine/Machine.hpp>
#include <ocam/machine/Model.hpp>
#include <ocam/tooling/ToolLibrary.hpp>

#include <fmt/format.h>

#include <algorithm>
#include <filesystem>
#include <functional>
#include <map>
#include <string>
#include <type_traits>
#include <utility>
#include <vector>

namespace ocam::document::commands::edits {

using detail::refuse;

namespace {

std::filesystem::path pathOf(const Json& value) {
    const std::string text = value.get<std::string>();
    return std::filesystem::path(std::u8string(text.begin(), text.end()));
}

/// One kind of thing a project carries, as its commands see it.
template <typename T> struct Items {
    std::string noun;    ///< "machine": the argument naming one, and the commands' prefix.
    std::string keyName; ///< Its key in the file form: "id" ("file" for a post).
    bool uuidKey = true; ///< Keys are UUIDs, made when an add gives none.
    std::function<std::vector<T>&(Project&)> of;
    std::function<Json(const T&)> toJson;
    std::function<T(const Json&)> fromJson; ///< Throws ocam::Error for a bad form.
    std::function<std::string(const T&)> key;
    std::function<std::string(const T&)> name;
    /// Loads its files from the document (throws ocam::Error when one is missing) and checks it.
    std::function<void(const Document&, T&)> prepare;
    /// What uses it, as a phrase ("setup Op 1"), or empty.
    std::function<std::string(const Project&, const T&)> usedBy;
};

template <typename T>
const T& findItem(const Items<T>& kind, const Project& p, const Json& value,
                  std::string_view command) {
    const std::string path = "/" + kind.noun;
    auto& items = kind.of(const_cast<Project&>(p));
    const std::string text = value.get<std::string>();
    for (const T& item : items) {
        if (kind.key(item) == text) {
            return item;
        }
    }
    const T* found = nullptr;
    int count = 0;
    for (const T& item : items) {
        if (kind.name(item) == text) {
            found = &item;
            ++count;
        }
    }
    if (count > 1) {
        refuse(command, path,
               fmt::format("{} {}s are named '{}': give its {}", count, kind.noun, text,
                           kind.keyName));
    }
    if (!found) {
        refuse(command, path, fmt::format("the project has no {} '{}'", kind.noun, text));
    }
    return *found;
}

template <typename T>
T itemFromJson(const Items<T>& kind, const Document& doc, const Json& json,
               std::string_view command, std::string_view path) {
    try {
        T item = kind.fromJson(json);
        kind.prepare(doc, item);
        return item;
    } catch (const CommandError&) {
        throw;
    } catch (const std::exception& e) {
        refuse(command, path, e.what());
    }
}

template <typename T> Json itemResult(const Items<T>& kind, const T& item) {
    return Json{{kind.keyName, kind.key(item)}, {"name", kind.name(item)}};
}

/// Refuses to add an item the project has by its key already (before its files are kept).
template <typename T>
void refuseExisting(const Items<T>& kind, const Document& doc, const Json& args, const T& item) {
    const std::string key = kind.key(item);
    const std::vector<T>& items = kind.of(const_cast<Project&>(doc.project()));
    if (std::any_of(items.begin(), items.end(),
                    [&](const T& other) { return kind.key(other) == key; })) {
        refuse(kind.noun + ".add", args.contains("fields") ? "/fields/" + kind.keyName : "",
               fmt::format("the project has {} '{}' already: change it with {}.set", kind.noun, key,
                           kind.noun));
    }
}

/// Refuses fields given with a file to add the item from: they would not be read.
void refuseFieldsWith(const Json& args, std::string_view command, std::string_view source) {
    if (args.contains("fields") && args.contains(source)) {
        refuse(command, "/fields",
               fmt::format("give fields or {}, not both: an item added from {} is as it is there "
                           "(change it with the .set command after)",
                           source, source));
    }
}

/// Adds `item` (from a library) or the one `args.fields` describes.
template <typename T>
Json addItem(const Items<T>& kind, Document& doc, const Json& args, std::optional<T> item) {
    const std::string command = kind.noun + ".add";
    if (item && args.contains("fields")) {
        refuse(command, "/fields",
               "give fields or the file to add it from, not both: fields would not be read");
    }
    if (!item) {
        if (!args.contains("fields")) {
            refuse(command, "", "give fields (or a library to add it from)");
        }
        Json fields = args.at("fields");
        if (kind.uuidKey && !fields.contains(kind.keyName)) {
            fields[kind.keyName] = Uuid::generate().toString();
        }
        item = itemFromJson(kind, doc, fields, command, "/fields");
    }
    refuseExisting(kind, doc, args, *item);
    DocumentEditor::modify(doc, fmt::format("Add {} {}", kind.noun, kind.name(*item)),
                           [&](Project& p) { kind.of(p).push_back(*item); });
    return itemResult(kind, *item);
}

template <typename T> Json setItem(const Items<T>& kind, Document& doc, const Json& args) {
    const std::string command = kind.noun + ".set";
    const T& was = findItem(kind, doc.project(), args.at(kind.noun), command);
    const std::string key = kind.key(was);
    Json patch = args.value("fields", Json::object());
    if (args.contains("name")) {
        patch["name"] = args.at("name");
    }
    if (patch.contains(kind.keyName)) {
        refuse(command, "/fields/" + kind.keyName,
               fmt::format("{} cannot be changed", kind.keyName));
    }
    Json merged = kind.toJson(was);
    merged.merge_patch(patch);
    const T next = itemFromJson(kind, doc, merged, command, "/fields");
    if constexpr (std::is_same_v<T, ProjectPost>) {
        // Setups name it by its manifest's id: a new id would leave them without their post.
        const std::string id = projectPostId(was);
        const std::string nextId = projectPostId(next);
        if (id != nextId) {
            if (const std::string user = kind.usedBy(doc.project(), was); !user.empty()) {
                refuse(command, "/fields/source",
                       fmt::format("post {} is used by {} by its id '{}', and the new source has "
                                   "the id '{}': choose another post there first",
                                   was.file, user, id, nextId));
            }
        }
    }
    DocumentEditor::modify(doc, fmt::format("Edit {} {}", kind.noun, kind.name(was)),
                           [&](Project& p) {
                               for (T& item : kind.of(p)) {
                                   if (kind.key(item) == key) {
                                       item = next;
                                   }
                               }
                           });
    return itemResult(kind, next);
}

template <typename T> Json removeItem(const Items<T>& kind, Document& doc, const Json& args) {
    const std::string command = kind.noun + ".remove";
    const T& item = findItem(kind, doc.project(), args.at(kind.noun), command);
    const std::string key = kind.key(item);
    const std::string name = kind.name(item);
    if (const std::string user = kind.usedBy(doc.project(), item); !user.empty()) {
        refuse(command, "/" + kind.noun,
               fmt::format("{} '{}' is used by {}: choose another there first", kind.noun, name,
                           user));
    }
    DocumentEditor::modify(doc, fmt::format("Delete {} {}", kind.noun, name), [&](Project& p) {
        std::erase_if(kind.of(p), [&](const T& i) { return kind.key(i) == key; });
    });
    return Json{{"removed", name}};
}

/// The setups whose `uses` holds, as "setup A, setup B", or empty.
std::string setupsUsing(const Project& p, const std::function<bool(const Setup&)>& uses) {
    std::string out;
    for (const Setup& s : p.setups) {
        if (uses(s)) {
            out += (out.empty() ? "setup " : ", setup ") + s.name;
        }
    }
    return out;
}

/// The files of a STEP body the document must have: refused when it has not.
void needBody(const Document& doc, const std::string& sha256, const std::string& what) {
    if (!doc.modelFile(sha256) || !doc.modelData(sha256)) {
        throw Error(ErrorCode::InvalidArgument,
                    fmt::format("the STEP file of {} ({}) is not in the project: add it from its "
                                "library file",
                                what, sha256.substr(0, 12)));
    }
}

// -- Holders ------------------------------------------------------------------------------------

const Items<tooling::Holder>& holders() {
    static const Items<tooling::Holder> kind{
        "holder",
        "id",
        true,
        [](Project& p) -> std::vector<tooling::Holder>& { return p.tools.holders; },
        holderJson,
        [](const Json& json) {
            tooling::ToolLibrary lib;
            Json doc = tooling::toJson(lib);
            doc["holders"] = Json::array({json});
            return tooling::toolLibraryFromForm(doc, "the holder").holders.at(0);
        },
        [](const tooling::Holder& h) { return h.id.toString(); },
        [](const tooling::Holder& h) { return h.name; },
        [](const Document&, tooling::Holder& h) {
            tooling::ToolLibrary lib;
            lib.holders.push_back(h);
            if (const auto problems = lib.validate(); !problems.empty()) {
                throw Error(ErrorCode::InvalidArgument, problems.front());
            }
        },
        [](const Project& p, const tooling::Holder& h) {
            std::string out;
            for (const tooling::Tool& t : p.tools.tools) {
                if (t.holderId == h.id) {
                    out += fmt::format("{}tool T{} {}", out.empty() ? "" : ", ", t.number, t.name);
                }
            }
            return out;
        }};
    return kind;
}

// -- Machines -----------------------------------------------------------------------------------

const Items<machine::Machine>& machines() {
    static const Items<machine::Machine> kind{
        "machine",
        "id",
        false,
        [](Project& p) -> std::vector<machine::Machine>& { return p.machines; },
        [](const machine::Machine& m) { return machine::toJson(m); },
        [](const Json& json) { return machine::machineFromJson(json, "the machine"); },
        [](const machine::Machine& m) { return m.id; },
        [](const machine::Machine& m) { return m.name; },
        [](const Document& doc, machine::Machine& m) {
            machine::attachPartFiles(
                m, [&](const std::string& file) { return doc.machineFile(file); },
                fmt::format("machine '{}'", m.name));
            meshMachineParts(m);
        },
        [](const Project& p, const machine::Machine& m) {
            return setupsUsing(p, [&](const Setup& s) { return s.machine == m.id; });
        }};
    return kind;
}

// -- Sketches -----------------------------------------------------------------------------------

const Items<Sketch>& sketches() {
    static const Items<Sketch> kind{
        "sketch",
        "id",
        true,
        [](Project& p) -> std::vector<Sketch>& { return p.sketches; },
        sketchToJson,
        [](const Json& json) {
            static const SchemaValidator schema(projectSchemaDefinition("sketch"));
            schema.validate(json, "the sketch");
            return sketchFromJson(json);
        },
        [](const Sketch& s) { return s.id.toString(); },
        [](const Sketch& s) { return s.name; },
        [](const Document& doc, Sketch& s) {
            if (const auto problems = validateSketch(s); !problems.empty()) {
                throw Error(ErrorCode::InvalidArgument, problems.front());
            }
            if (s.faceModel && !doc.project().findModel(*s.faceModel)) {
                throw Error(
                    ErrorCode::InvalidArgument,
                    fmt::format("sketch '{}' is on a model the project does not have", s.name));
            }
            // Kept solved: what is stored is what the constraints make of it (DL-0105).
            (void)solveSketch(s);
        },
        [](const Project& p, const Sketch& s) {
            std::string out;
            for (const Setup& setup : p.setups) {
                for (const Operation& op : setup.operations) {
                    if (op.boundarySketch == s.id) {
                        out += fmt::format("{}operation '{}'", out.empty() ? "" : ", ", op.name);
                    }
                }
            }
            return out;
        }};
    return kind;
}

/// Puts a sketch's plane on a planar face (a face id), its X along the project's X as seen on
/// it (or Y, on a face across X).
void placeOnFace(const Document& doc, Json& fields, const Json& faceId, std::string_view command) {
    const ResolvedGeometry g = resolveGeometryId(doc, faceId.get<std::string>(), command, "/face");
    const cad::Model* model = doc.model(g.model->id);
    if (g.kind != GeometryKind::Face || !model) {
        refuse(command, "/face", "a sketch is placed on a planar face (a face id)");
    }
    const auto plane = cad::facePlane(*model, g.index);
    if (!plane) {
        refuse(command, "/face", "that face is not planar: a sketch is placed on a planar face");
    }
    const Transform3 toProject = g.model->placement.toParent();
    const Vec3 n = (toProject.linear() * plane->normal).normalized();
    Vec3 x = Vec3::UnitX() - Vec3::UnitX().dot(n) * n;
    if (x.norm() < 1e-6) {
        x = Vec3::UnitY() - Vec3::UnitY().dot(n) * n;
    }
    const Vec3 origin = toProject * plane->origin;
    const cad::ShapeSignature sig = cad::signatureOf(*model, cad::SubShapeType::Face, g.index);
    fields["plane"] = Json{{"origin", {origin.x(), origin.y(), origin.z()}},
                           {"x_axis", {x.normalized().x(), x.normalized().y(), x.normalized().z()}},
                           {"z_axis", {n.x(), n.y(), n.z()}}};
    fields["face"] =
        Json{{"model", g.model->id.toString()},
             {"index", g.index},
             {"signature",
              {{"centroid", {sig.centroid.x(), sig.centroid.y(), sig.centroid.z()}},
               {"direction", {sig.direction.x(), sig.direction.y(), sig.direction.z()}},
               {"measure", sig.measure}}}};
}

// -- Posts --------------------------------------------------------------------------------------

const Items<ProjectPost>& posts() {
    static const Items<ProjectPost> kind{
        "post",
        "file",
        false,
        [](Project& p) -> std::vector<ProjectPost>& { return p.posts; },
        [](const ProjectPost& post) { return Json{{"file", post.file}, {"source", post.source}}; },
        [](const Json& json) {
            if (!json.is_object() || !json.contains("file") || !json.at("file").is_string() ||
                !json.contains("source") || !json.at("source").is_string()) {
                throw Error(ErrorCode::InvalidArgument,
                            "a post is {\"file\": its file name, \"source\": its JavaScript}");
            }
            for (const auto& [key, value] : json.items()) {
                if (key != "file" && key != "source") {
                    throw Error(ErrorCode::InvalidArgument,
                                fmt::format("a post has file and source, not '{}'", key));
                }
            }
            return ProjectPost{json.at("file").get<std::string>(),
                               json.at("source").get<std::string>()};
        },
        [](const ProjectPost& post) { return post.file; },
        [](const ProjectPost& post) { return post.file; },
        [](const Document&, ProjectPost& post) {
            if (post.file.empty() || post.file.find_first_of("/\\") != std::string::npos) {
                throw Error(ErrorCode::InvalidArgument,
                            "a post's file is a file name (\"my-vmc.js\"), without a folder");
            }
            if (post.source.empty()) {
                throw Error(ErrorCode::InvalidArgument,
                            fmt::format("post {} has no source", post.file));
            }
            // It loads, as the GUI checks when it copies a post in: one that does not would
            // stop every setup posting with a project post.
            Project one;
            one.posts = {post};
            (void)projectPosts(one);
        },
        [](const Project& p, const ProjectPost& post) {
            // Setups name a project post by its manifest id, chosen or through their machine.
            const std::string id = projectPostId(post);
            if (id.empty()) {
                return std::string(); // it does not load: nothing can post with it
            }
            if (std::any_of(p.posts.begin(), p.posts.end(), [&](const ProjectPost& other) {
                    return other.file != post.file && projectPostId(other) == id;
                })) {
                return std::string(); // they post with the other one of that id
            }
            return setupsUsing(p, [&](const Setup& s) {
                if (s.post) {
                    return s.post->inProject && s.post->id == id;
                }
                const machine::Machine* m = p.findMachine(s.machine);
                return m && m->post == id;
            });
        }};
    return kind;
}

// -- Snippets -----------------------------------------------------------------------------------

const Items<Snippet>& snippets() {
    static const Items<Snippet> kind{
        "snippet",
        "id",
        false,
        [](Project& p) -> std::vector<Snippet>& { return p.snippets; },
        [](const Snippet& s) { return toJson(s); },
        [](const Json& json) {
            Snippet s = snippetFromJson(json, "snippet");
            if (!json.is_object() || !json.contains("id")) {
                throw Error(ErrorCode::InvalidArgument,
                            "a snippet has an id: its file name in the snippet library");
            }
            return s;
        },
        [](const Snippet& s) { return s.id; },
        [](const Snippet& s) { return s.name; },
        [](const Document&, Snippet& s) {
            if (const std::string problem = snippetProblem(s); !problem.empty()) {
                throw Error(ErrorCode::InvalidArgument, problem);
            }
        },
        [](const Project& p, const Snippet& s) {
            // The G-code inserts from it (DL-0122).
            return setupsUsing(p, [&](const Setup& setup) {
                return std::any_of(setup.operations.begin(), setup.operations.end(),
                                   [&](const Operation& op) {
                                       return isNcInsert(op.type) && op.parameters.is_object() &&
                                              op.parameters.value("snippet", std::string()) == s.id;
                                   });
            });
        }};
    return kind;
}

// -- Inspections (DL-0124) ----------------------------------------------------------------------

const Items<Characteristic>& characteristics() {
    static const Items<Characteristic> kind{
        "characteristic",
        "id",
        true,
        [](Project& p) -> std::vector<Characteristic>& { return p.inspection.characteristics; },
        [](const Characteristic& c) { return toJson(c); },
        [](const Json& json) { return characteristicFromJson(json); },
        [](const Characteristic& c) { return c.id.toString(); },
        [](const Characteristic& c) { return std::to_string(c.number); },
        [](const Document& doc, Characteristic& c) {
            for (const ShapeRef& f : c.features) {
                if (!doc.project().findModel(f.modelId)) {
                    throw Error(ErrorCode::InvalidArgument,
                                "a feature is on a model the project does not have");
                }
            }
        },
        [](const Project&, const Characteristic&) {
            return std::string();
        }};
    return kind;
}

const Items<InspectedPart>& inspectedParts() {
    static const Items<InspectedPart> kind{
        "inspected_part",
        "id",
        true,
        [](Project& p) -> std::vector<InspectedPart>& { return p.inspection.parts; },
        [](const InspectedPart& part) { return toJson(part); },
        [](const Json& json) { return inspectedPartFromJson(json); },
        [](const InspectedPart& part) { return part.id.toString(); },
        [](const InspectedPart& part) { return part.serial; },
        [](const Document& doc, InspectedPart& part) {
            if (const std::string problem = partProblem(doc.project().inspection, part);
                !problem.empty()) {
                throw Error(ErrorCode::InvalidArgument, problem);
            }
        },
        [](const Project&, const InspectedPart&) {
            return std::string();
        }};
    return kind;
}

/// A characteristic's fields as characteristic.add or .set makes them from its arguments: the
/// features given by id in their file form, and the nominal from the model when the type or the
/// features change without one (DL-0124). `was` is the characteristic before a set.
Json characteristicFields(const Document& doc, const Json& args, const Characteristic* was,
                          std::string_view command) {
    Json fields = args.value("fields", Json::object());
    if (!fields.is_object()) {
        refuse(command, "/fields", "fields is an object");
    }
    const Json before = was ? toJson(*was) : Json::object();
    if (args.contains("features")) {
        if (fields.contains("features")) {
            refuse(command, "/fields/features",
                   "give the features by id (features) or in fields, not both");
        }
        Json features = Json::array();
        for (const ShapeRef& ref : geometryRefs(doc, args.at("features"), command, "/features",
                                                was ? was->features : std::vector<ShapeRef>{})) {
            features.push_back(shapeRefToJson(ref));
        }
        fields["features"] = std::move(features);
    } else if (fields.contains("features")) {
        refuseNewShapes(before.value("features", Json::array()), fields.at("features"), command,
                        "/fields/features");
    }
    if (!fields.contains("nominal") && (fields.contains("features") || fields.contains("type"))) {
        Json merged = before;
        merged.merge_patch(fields);
        if (!merged.contains("id")) {
            merged["id"] = Uuid::generate().toString();
        }
        try {
            const Characteristic c = characteristicFromJson(merged);
            if (const auto nominal = modelNominal(doc, c.type, c.features)) {
                fields["nominal"] = *nominal;
            }
        } catch (const Error& e) {
            refuse(command, "/fields", e.what());
        }
    }
    return fields;
}

// -- Workholding templates ----------------------------------------------------------------------

const Items<WorkholdingTemplate>& workholdings() {
    static const Items<WorkholdingTemplate> kind{
        "workholding",
        "id",
        true,
        [](Project& p) -> std::vector<WorkholdingTemplate>& { return p.workholdings; },
        [](const WorkholdingTemplate& w) { return toJson(w); },
        [](const Json& json) { return workholdingFromJson(json, "the workholding"); },
        [](const WorkholdingTemplate& w) { return w.id.toString(); },
        [](const WorkholdingTemplate& w) { return w.name; },
        [](const Document& doc, WorkholdingTemplate& w) {
            if (const auto issues = w.validate(); !issues.empty()) {
                throw Error(ErrorCode::InvalidArgument,
                            fmt::format("workholding '{}': {}", w.name, issues.front()));
            }
            for (const WorkholdingPart& b : w.parts) {
                needBody(doc, b.sha256, fmt::format("part '{}'", b.name));
            }
        },
        [](const Project& p, const WorkholdingTemplate& w) {
            return setupsUsing(p, [&](const Setup& s) {
                return s.workholding &&
                       (s.workholding->templateId == w.id || s.workholding->jawSet == w.id);
            });
        }};
    return kind;
}

/// A workholding library file, its bodies imported and kept by the document.
WorkholdingTemplate workholdingFromLibrary(Document& doc, const Json& path,
                                           std::string_view command) {
    try {
        const WorkholdingPackage package = loadWorkholdingFile(pathOf(path));
        // Imported already when the document has every body (an attached window imports them
        // off its thread before the edit runs).
        const auto& parts = package.workholding.parts;
        const bool kept = std::all_of(parts.begin(), parts.end(), [&](const WorkholdingPart& b) {
            return doc.modelData(b.sha256) != nullptr;
        });
        std::map<std::string, cad::Model> models;
        if (!kept) {
            CancelToken cancel;
            NullProgress progress;
            models = importWorkholdingBodies(package, cancel, progress);
        }
        doc.keepWorkholdingFiles(package, std::move(models));
        return package.workholding;
    } catch (const CommandError&) {
        throw;
    } catch (const Error& e) {
        throw CommandError(e.code(), std::string(command), "/library", e.what());
    }
}

// -- Lathe fittings -----------------------------------------------------------------------------

const Items<LatheFitting>& fittings() {
    static const Items<LatheFitting> kind{
        "fitting",
        "id",
        true,
        [](Project& p) -> std::vector<LatheFitting>& { return p.fittings; },
        [](const LatheFitting& f) { return toJson(f); },
        [](const Json& json) { return fittingFromJson(json, "the fitting"); },
        [](const LatheFitting& f) { return f.id.toString(); },
        [](const LatheFitting& f) { return f.name; },
        [](const Document& doc, LatheFitting& f) {
            if (const auto issues = f.validate(); !issues.empty()) {
                throw Error(ErrorCode::InvalidArgument,
                            fmt::format("fitting '{}': {}", f.name, issues.front()));
            }
            needBody(doc, f.sha256, fmt::format("fitting '{}'", f.name));
        },
        [](const Project& p, const LatheFitting& f) {
            return setupsUsing(p, [&](const Setup& s) {
                return (s.tailstock && s.tailstock->centre == f.id) ||
                       std::any_of(s.turretBlocks.begin(), s.turretBlocks.end(),
                                   [&](const StationBlock& b) { return b.block == f.id; });
            });
        }};
    return kind;
}

} // namespace

// -- The commands -------------------------------------------------------------------------------

Json holderAdd(Document& doc, const Json& args) {
    return addItem(holders(), doc, args, std::optional<tooling::Holder>());
}
Json holderSet(Document& doc, const Json& args) {
    return setItem(holders(), doc, args);
}
Json holderRemove(Document& doc, const Json& args) {
    return removeItem(holders(), doc, args);
}

Json machineAdd(Document& doc, const Json& args) {
    refuseFieldsWith(args, "machine.add", "library");
    std::optional<machine::Machine> fromLibrary;
    if (args.contains("library")) {
        try {
            fromLibrary = loadMachineFile(pathOf(args.at("library")));
        } catch (const Error& e) {
            throw CommandError(e.code(), "machine.add", "/library", e.what());
        }
        refuseExisting(machines(), doc, args, *fromLibrary); // no files kept for a refusal
        doc.keepMachineFiles(*fromLibrary);
    }
    return addItem(machines(), doc, args, std::move(fromLibrary));
}
Json machineSet(Document& doc, const Json& args) {
    return setItem(machines(), doc, args);
}
Json machineRemove(Document& doc, const Json& args) {
    return removeItem(machines(), doc, args);
}

Json postAdd(Document& doc, const Json& args) {
    std::optional<ProjectPost> fromFile;
    if (args.contains("path")) {
        const std::filesystem::path path = pathOf(args.at("path"));
        try {
            const std::u8string name = path.filename().u8string();
            fromFile = ProjectPost{std::string(name.begin(), name.end()), readFileBytes(path)};
            posts().prepare(doc, *fromFile);
        } catch (const Error& e) {
            throw CommandError(e.code(), "post.add", "/path", e.what());
        }
    }
    return addItem(posts(), doc, args, std::move(fromFile));
}
Json postSet(Document& doc, const Json& args) {
    return setItem(posts(), doc, args);
}
Json postRemove(Document& doc, const Json& args) {
    return removeItem(posts(), doc, args);
}

Json snippetAdd(Document& doc, const Json& args) {
    return addItem(snippets(), doc, args, std::optional<Snippet>());
}
Json snippetSet(Document& doc, const Json& args) {
    return setItem(snippets(), doc, args);
}
Json snippetRemove(Document& doc, const Json& args) {
    return removeItem(snippets(), doc, args);
}

Json workholdingAdd(Document& doc, const Json& args) {
    std::optional<WorkholdingTemplate> fromLibrary;
    if (args.contains("library")) {
        fromLibrary = workholdingFromLibrary(doc, args.at("library"), "workholding.add");
    }
    return addItem(workholdings(), doc, args, std::move(fromLibrary));
}
Json workholdingSet(Document& doc, const Json& args) {
    return setItem(workholdings(), doc, args);
}
Json workholdingRemove(Document& doc, const Json& args) {
    return removeItem(workholdings(), doc, args);
}

Json fittingAdd(Document& doc, const Json& args) {
    constexpr std::string_view command = "fitting.add";
    refuseFieldsWith(args, command, "source");
    std::optional<LatheFitting> chosen;
    if (args.contains("source")) {
        std::vector<FittingPackage> found;
        if (args.contains("library")) {
            std::vector<std::string> problems;
            found = loadFittings(pathOf(args.at("library")), &problems);
            if (found.empty() && !problems.empty()) {
                refuse(command, "/library", problems.front());
            }
        } else {
            found = builtinFittings();
        }
        const std::string wanted = args.at("source").get<std::string>();
        const FittingPackage* package = nullptr;
        for (const FittingPackage& f : found) {
            if (f.fitting.id.toString() == wanted || f.fitting.name == wanted) {
                package = &f;
                break;
            }
        }
        if (!package) {
            std::string names;
            for (const FittingPackage& f : found) {
                names += (names.empty() ? "" : ", ") + f.fitting.name;
            }
            refuse(command, "/source",
                   fmt::format("no fitting '{}' {}: there are {}", wanted,
                               args.contains("library") ? "in the library" : "among the examples",
                               names.empty() ? "none" : names));
        }
        refuseExisting(fittings(), doc, args, package->fitting);
        try {
            doc.keepFittingFile(*package);
        } catch (const Error& e) {
            throw CommandError(e.code(), std::string(command), "/source", e.what());
        }
        chosen = package->fitting;
    } else if (args.contains("library")) {
        refuse(command, "/library", "give the fitting to take from it (source)");
    }
    return addItem(fittings(), doc, args, std::move(chosen));
}
Json fittingSet(Document& doc, const Json& args) {
    return setItem(fittings(), doc, args);
}
Json fittingRemove(Document& doc, const Json& args) {
    return removeItem(fittings(), doc, args);
}

Json characteristicAdd(Document& doc, const Json& args) {
    Json fields = characteristicFields(doc, args, nullptr, "characteristic.add");
    if (!fields.contains("number")) {
        fields["number"] = nextCharacteristicNumber(doc.project().inspection);
    }
    return addItem(characteristics(), doc, Json{{"fields", std::move(fields)}},
                   std::optional<Characteristic>());
}
Json characteristicSet(Document& doc, const Json& args) {
    constexpr std::string_view command = "characteristic.set";
    const Characteristic& was =
        findItem(characteristics(), doc.project(), args.at("characteristic"), command);
    const std::string key = was.id.toString();
    const Uuid id = was.id;
    const bool wasNote = isNote(was.type);
    const Json fields = characteristicFields(doc, args, &was, command);
    Json result =
        setItem(characteristics(), doc, Json{{"characteristic", key}, {"fields", fields}});
    // A type that takes the other kind of value (a note, a measured one) drops the parts'
    // values it does not take, in the same step: a verdict never ignores a stored value.
    const Characteristic* now = doc.project().inspection.findCharacteristic(id);
    if (now && isNote(now->type) != wasNote) {
        DocumentEditor::modify(doc, "Edit characteristic",
                               [&](Project& p) { dropUnfitValues(p.inspection, id); });
    }
    return result;
}
Json characteristicRemove(Document& doc, const Json& args) {
    constexpr std::string_view command = "characteristic.remove";
    const Characteristic& c =
        findItem(characteristics(), doc.project(), args.at("characteristic"), command);
    const Uuid id = c.id;
    const std::string name = std::to_string(c.number);
    // Its values go with it: a part keeps no value for a characteristic the plan does not have.
    DocumentEditor::modify(doc, "Delete characteristic " + name, [&](Project& p) {
        std::erase_if(p.inspection.characteristics,
                      [&](const Characteristic& other) { return other.id == id; });
        for (InspectedPart& part : p.inspection.parts) {
            std::erase_if(part.values,
                          [&](const MeasuredValue& v) { return v.characteristic == id; });
        }
    });
    return Json{{"removed", name}};
}

Json inspectedPartAdd(Document& doc, const Json& args) {
    return addItem(inspectedParts(), doc, args, std::optional<InspectedPart>());
}
Json inspectedPartSet(Document& doc, const Json& args) {
    return setItem(inspectedParts(), doc, args);
}
Json inspectedPartRemove(Document& doc, const Json& args) {
    return removeItem(inspectedParts(), doc, args);
}

Json sketchAdd(Document& doc, const Json& args) {
    constexpr std::string_view command = "sketch.add";
    Json fields = args.value("fields", Json::object());
    if (!fields.is_object()) {
        refuse(command, "/fields", "a sketch's fields are an object");
    }
    if (args.contains("name")) {
        fields["name"] = args.at("name");
    }
    if (args.contains("face")) {
        if (fields.contains("plane") || fields.contains("face")) {
            refuse(command, "/face", "give a face or the plane in fields, not both");
        }
        placeOnFace(doc, fields, args.at("face"), command);
    }
    if (!fields.contains("plane")) {
        fields["plane"] = Json{
            {"origin", {0.0, 0.0, 0.0}}, {"x_axis", {1.0, 0.0, 0.0}}, {"z_axis", {0.0, 0.0, 1.0}}};
    }
    for (const char* list : {"entities", "constraints"}) {
        if (!fields.contains(list)) {
            fields[list] = Json::array();
        }
    }
    if (!fields.contains("name") || fields.at("name").get<std::string>().empty()) {
        fields["name"] = fmt::format("Sketch {}", doc.project().sketches.size() + 1);
    }
    Json given = args;
    given["fields"] = std::move(fields);
    return addItem(sketches(), doc, given, std::optional<Sketch>{});
}
Json sketchSet(Document& doc, const Json& args) {
    if (!args.contains("face")) {
        return setItem(sketches(), doc, args);
    }
    Json given = args;
    Json fields = given.value("fields", Json::object());
    placeOnFace(doc, fields, args.at("face"), "sketch.set");
    given["fields"] = std::move(fields);
    return setItem(sketches(), doc, given);
}
Json sketchRemove(Document& doc, const Json& args) {
    return removeItem(sketches(), doc, args);
}

Json setupWorkholding(Document& doc, const Json& args) {
    constexpr std::string_view command = "setup.workholding";
    const Setup& setup = detail::findSetupArg(doc.project(), args.at("setup"), command, "/setup");
    const Uuid setupId = setup.id;
    if (const Setup* source = workholdingSource(doc.project(), setup)) {
        refuse(command, "/setup",
               fmt::format("setup '{}' keeps the workholding of setup '{}', its stock's source: "
                           "set it up there, or set the stock's workholding_from_source to false "
                           "to give this setup its own",
                           setup.name, source->name));
    }
    std::optional<WorkholdingTemplate> fromLibrary;
    if (args.contains("library")) {
        fromLibrary = workholdingFromLibrary(doc, args.at("library"), command);
        if (fromLibrary->jawSet && !setup.workholding) {
            refuse(command, "/library",
                   fmt::format("jaw set '{}' goes on a chuck: choose the setup's chuck first",
                               fromLibrary->name));
        }
    }
    const auto templateArg = [&](const char* name) -> std::optional<WorkholdingTemplate> {
        if (!args.contains(name) || args.at(name).get<std::string>().empty()) {
            return std::nullopt;
        }
        const WorkholdingTemplate& w =
            findItem(workholdings(), doc.project(), args.at(name), command);
        return w;
    };
    std::optional<WorkholdingTemplate> chosen = templateArg("workholding");
    std::optional<WorkholdingTemplate> jawSet = templateArg("jaw_set");
    if (chosen && chosen->jawSet) {
        refuse(command, "/workholding",
               fmt::format("'{}' is a jaw set: give it as jaw_set", chosen->name));
    }
    if (jawSet && !jawSet->jawSet) {
        refuse(command, "/jaw_set", fmt::format("'{}' is not a jaw set", jawSet->name));
    }
    const bool none = args.contains("workholding") && !chosen;
    Json fields = args.value("fields", Json::object());
    DocumentEditor::modify(doc, "Set up workholding", [&](Project& p) {
        if (fromLibrary) {
            useWorkholdingTemplate(p, *fromLibrary, setupId);
        }
        Setup& s = *p.findSetup(setupId);
        if (none) {
            s.workholding.reset();
        }
        if (chosen) {
            useWorkholdingTemplate(p, *chosen, setupId);
        }
        if (jawSet) {
            if (!p.findSetup(setupId)->workholding) {
                refuse(command, "/jaw_set",
                       fmt::format("jaw set '{}' goes on a chuck: choose the setup's chuck first",
                                   jawSet->name));
            }
            useWorkholdingTemplate(p, *jawSet, setupId);
        } else if (args.contains("jaw_set") && p.findSetup(setupId)->workholding) {
            SetupWorkholding& placement = *p.findSetup(setupId)->workholding;
            placement.jawSet.reset();
            placement.jawOption.clear();
            placement.step.clear();
        }
        removeUnusedWorkholdings(p);
    });
    if (!fields.empty()) {
        if (!doc.project().findSetup(setupId)->workholding) {
            refuse(command, "/fields", "the setup has no workholding to set fields of");
        }
        try {
            (void)setupSet(doc, Json{{"setup", setupId.toString()},
                                     {"fields", Json{{"workholding", fields}}}});
        } catch (const CommandError& e) {
            // Said as this command's: its fields are the setup's workholding.
            std::string at = e.path();
            const std::string prefix = "/fields/workholding";
            if (at.starts_with(prefix)) {
                at = "/fields" + at.substr(prefix.size());
            }
            throw CommandError(e.code(), std::string(command), at, e.what());
        }
        DocumentEditor::modify(doc, "Set up workholding",
                               [&](Project& p) { removeUnusedWorkholdings(p); });
    }
    if (args.contains("stops")) {
        const Setup& now = *doc.project().findSetup(setupId);
        if (!now.workholding || !now.workholding->softJaws) {
            refuse(command, "/stops", "the setup's vise has no soft jaws of its own to cut");
        }
        const std::vector<SoftJawStop>& had = now.workholding->softJaws->stops;
        const std::vector<ShapeRef> stops =
            geometryRefs(doc, args.at("stops"), command, "/stops", {had.begin(), had.end()});
        for (std::size_t i = 0; i < stops.size(); ++i) {
            if (stops[i].type != cad::SubShapeType::Face || stops[i].modelId != now.modelId) {
                refuse(command, fmt::format("/stops/{}", i),
                       "a stop is a face of the setup's part");
            }
        }
        DocumentEditor::modify(doc, "Set up workholding", [&](Project& p) {
            std::vector<SoftJawStop>& set = p.findSetup(setupId)->workholding->softJaws->stops;
            const std::vector<SoftJawStop> before = std::exchange(set, {});
            for (const ShapeRef& r : stops) {
                const auto same = std::ranges::find_if(
                    before, [&](const SoftJawStop& b) { return b.sameShape(r); });
                set.push_back({r, same != before.end() && same->keepSolid});
            }
        });
    }
    if (args.contains("keep_solid")) {
        const Setup& now = *doc.project().findSetup(setupId);
        if (!now.workholding || !now.workholding->softJaws) {
            refuse(command, "/keep_solid", "the setup's vise has no soft jaws of its own to cut");
        }
        const std::vector<SoftJawStop>& stops = now.workholding->softJaws->stops;
        const std::vector<ShapeRef> solid = geometryRefs(
            doc, args.at("keep_solid"), command, "/keep_solid", {stops.begin(), stops.end()});
        for (std::size_t i = 0; i < solid.size(); ++i) {
            if (solid[i].type != cad::SubShapeType::Face || solid[i].modelId != now.modelId) {
                refuse(command, fmt::format("/keep_solid/{}", i),
                       "the jaw stays solid at a face of the setup's part");
            }
        }
        DocumentEditor::modify(doc, "Set up workholding", [&](Project& p) {
            SoftJaws& set = *p.findSetup(setupId)->workholding->softJaws;
            set.solid = solid;
            for (SoftJawStop& s : set.stops) {
                s.keepSolid =
                    std::erase_if(set.solid, [&](const ShapeRef& r) { return s.sameShape(r); }) > 0;
            }
        });
    }
    if (args.contains("reliefs")) {
        const Setup& now = *doc.project().findSetup(setupId);
        if (!now.workholding || !now.workholding->softJaws) {
            refuse(command, "/reliefs", "the setup's vise has no soft jaws of its own to cut");
        }
        std::vector<ShapeRef> kept;
        for (const SoftJawRelief& r : now.workholding->softJaws->reliefs) {
            kept.push_back(r);
            if (r.into) {
                kept.push_back(*r.into);
            }
        }
        std::vector<SoftJawRelief> reliefs;
        const Json& list = args.at("reliefs");
        for (std::size_t i = 0; i < list.size(); ++i) {
            const std::string at = fmt::format("/reliefs/{}", i);
            for (const auto& [key, value] : list[i].items()) {
                if (key != "corner" && key != "size" && key != "into") {
                    refuse(command, at + "/" + key, "a relief has corner, size and into");
                }
            }
            if (!list[i].contains("corner") || !list[i].contains("size")) {
                refuse(command, at, "a relief needs its corner and its size");
            }
            if (!list[i].at("size").is_number() || !(list[i].at("size").get<double>() >= 0.0)) {
                refuse(command, at + "/size", "the cutter diameter in mm, 0 or more");
            }
            SoftJawRelief r{geometryRefs(doc, Json::array({list[i].at("corner")}), command,
                                         at + "/corner", kept)
                                .front(),
                            list[i].at("size").get<double>(),
                            {}};
            if (r.type == cad::SubShapeType::Vertex || r.modelId != now.modelId) {
                refuse(command, at + "/corner",
                       "an upright edge or round face of the setup's part");
            }
            bool isPoint = false;
            try {
                isPoint =
                    softJawReliefAt(doc, now, SoftJawReliefRow::Kind::Corner, r.type, r.index, {})
                        .point;
            } catch (const Error&) {
                // Generating says so.
            }
            // Beside a point it is cleared at, the jaw may have a corner.
            const auto isBeside = [&] {
                const auto rows = softJawReliefs(doc, now, CancelToken());
                return std::ranges::any_of(rows, [&](const SoftJawReliefRow& row) {
                    return row.kind == SoftJawReliefRow::Kind::Corner && row.type == r.type &&
                           row.index == r.index && row.jaw && !row.point;
                });
            };
            if (list[i].contains("into") && isPoint && !isBeside()) {
                refuse(command, at + "/into", "the jaw has a point there, which is cut off");
            }
            if (list[i].contains("into")) {
                r.into = geometryRefs(doc, Json::array({list[i].at("into")}), command, at + "/into",
                                      kept)
                             .front();
                const cad::Model& part = *doc.model(*now.modelId);
                const std::vector<int> edges = r.type == cad::SubShapeType::Edge
                                                   ? std::vector<int>{r.index}
                                                   : cad::faceEdges(part, r.index);
                if (r.into->type != cad::SubShapeType::Face || r.into->modelId != now.modelId ||
                    std::ranges::none_of(edges, [&](int e) {
                        const auto beside = cad::facesAround(part, cad::SubShapeType::Edge, e);
                        return (r.type == cad::SubShapeType::Edge || r.into->index != r.index) &&
                               std::ranges::find(beside, r.into->index) != beside.end();
                    })) {
                    refuse(command, at + "/into", "one of the faces that meet at the corner");
                }
            }
            reliefs.push_back(std::move(r));
        }
        DocumentEditor::modify(doc, "Set up workholding", [&](Project& p) {
            p.findSetup(setupId)->workholding->softJaws->reliefs = reliefs;
        });
    }
    if (args.contains("walls")) {
        const Setup& now = *doc.project().findSetup(setupId);
        if (!now.workholding || !now.workholding->softJaws) {
            refuse(command, "/walls", "the setup's vise has no soft jaws of its own to cut");
        }
        const std::vector<SoftJawWall>& had = now.workholding->softJaws->walls;
        std::vector<SoftJawWall> walls;
        const Json& list = args.at("walls");
        for (std::size_t i = 0; i < list.size(); ++i) {
            const std::string at = fmt::format("/walls/{}", i);
            for (const auto& [key, value] : list[i].items()) {
                if (key == "face" || key == "start") {
                    continue;
                }
                if (key != "depth" && key != "from" && key != "to") {
                    refuse(command, at + "/" + key,
                           "a wall relief has face, depth, from, to and start");
                }
                if (!value.is_number() || !(value.get<double>() >= 0.0)) {
                    refuse(command, at + "/" + key, "a length in mm, 0 or more");
                }
            }
            if (!list[i].contains("face") || !list[i].contains("depth")) {
                refuse(command, at, "a wall relief needs its face and its depth");
            }
            SoftJawWall w{geometryRefs(doc, Json::array({list[i].at("face")}), command,
                                       at + "/face", {had.begin(), had.end()})
                              .front(),
                          list[i].at("depth").get<double>(),
                          list[i].value("from", 0.0),
                          {},
                          Vec3::Zero()};
            if (list[i].contains("to")) {
                w.to = list[i].at("to").get<double>();
            }
            if (w.type != cad::SubShapeType::Face || w.modelId != now.modelId) {
                refuse(command, at + "/face", "an upright face of the setup's part");
            }
            if (std::ranges::any_of(walls, [&](const ShapeRef& o) { return o.sameShape(w); })) {
                refuse(command, at + "/face", "a face has one wall relief");
            }
            Vec3 start(-1e6, -1e3, -1.0); // of a face all the way round: its lowest X
            const bool hasStart = list[i].contains("start");
            if (hasStart) {
                const Json& given = list[i].at("start");
                if (!given.is_array() || given.size() != 3 ||
                    !std::ranges::all_of(given, [](const Json& v) { return v.is_number(); })) {
                    refuse(command, at + "/start", "[x, y, z] in mm");
                }
                start =
                    Vec3(given[0].get<double>(), given[1].get<double>(), given[2].get<double>());
            }
            try {
                const SoftJawReliefRow wall =
                    softJawReliefAt(doc, now, SoftJawReliefRow::Kind::Wall, w.type, w.index, start);
                // Without a start, the end with the lower X, then Y, then Z.
                const Vec3 on = wall.end - wall.start;
                const int k = std::abs(on.x()) > 1e-6 ? 0 : std::abs(on.y()) > 1e-6 ? 1 : 2;
                w.start = !hasStart && on[k] < -1e-6 ? wall.end : wall.start;
            } catch (const Error& e) {
                refuse(command, at + "/face", e.what());
            }
            walls.push_back(std::move(w));
        }
        DocumentEditor::modify(doc, "Set up workholding", [&](Project& p) {
            p.findSetup(setupId)->workholding->softJaws->walls = walls;
        });
    }
    return queries::setupGet(doc, Json{{"setup", setupId.toString()}});
}

} // namespace ocam::document::commands::edits
