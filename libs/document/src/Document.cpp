// SPDX-FileCopyrightText: OxCAM contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#include "ocam/document/Document.hpp"

#include "ocam/document/Commands.hpp"
#include "ocam/document/Folders.hpp"
#include "ocam/document/Formulas.hpp"
#include "ocam/document/Generate.hpp"
#include "ocam/document/MachineImport.hpp"
#include "ocam/document/PostSetup.hpp"
#include "ocam/document/ProjectIo.hpp"
#include "ocam/document/ResizedModel.hpp"
#include "ocam/document/SoftJaws.hpp"
#include "ocam/document/ToolpathCache.hpp"
#include "ocam/document/Wcs.hpp"
#include "ocam/document/Workholding.hpp"

#include <ocam/cad/SubShape.hpp>
#include <ocam/cad/Tessellation.hpp>
#include <ocam/foundation/Error.hpp>
#include <ocam/foundation/Json.hpp>
#include <ocam/foundation/Sha256.hpp>
#include <ocam/machine/Model.hpp>
#include <ocam/strategies/Surface.hpp>

#include <fmt/format.h>

#include <algorithm>
#include <cmath>
#include <iterator>
#include <limits>
#include <map>
#include <mutex>
#include <optional>
#include <string>
#include <utility>
#include <vector>

namespace ocam::document {
namespace {

std::string utf8(const std::filesystem::path& p) {
    const std::u8string u8 = p.u8string();
    return {u8.begin(), u8.end()};
}

} // namespace

ImportedModel importModelFile(const std::filesystem::path& path, CancelToken& cancel,
                              ProgressSink& progress) {
    ImportedModel m;
    m.name = utf8(path.stem());
    m.sourcePath = utf8(path);
    m.bytes = readFileBytes(path);
    m.sha256 = sha256Hex(m.bytes);
    m.model = cad::Model::importStepData(m.bytes, utf8(path.filename()), cancel, progress);
    return m;
}

std::map<std::string, cad::Model> importWorkholdingBodies(const WorkholdingPackage& package,
                                                          CancelToken& cancel,
                                                          ProgressSink& progress) {
    std::map<std::string, cad::Model> out;
    const auto& bodies = package.workholding.parts;
    for (std::size_t i = 0; i < bodies.size(); ++i) {
        const WorkholdingPart& b = bodies[i];
        if (out.contains(b.sha256)) {
            continue;
        }
        const auto file = package.files.find(b.sha256);
        if (file == package.files.end()) {
            throw Error(ErrorCode::InvalidArgument,
                        fmt::format("the file of part '{}' is missing", b.name));
        }
        ProgressRange range(progress, static_cast<double>(i) / bodies.size(),
                            static_cast<double>(i + 1) / bodies.size());
        out.emplace(b.sha256, cad::Model::importStepData(file->second, b.name, cancel, range));
    }
    return out;
}

/// The chord deflection of the meshes modelRadius and modelReach measure [mm].
constexpr double kMeshDeflection = 0.01;

/// What of a setup its WCS origin is not measured from (keepWcsOrigins): its name, operations and
/// folders, heights, work offset and post. Everything else of it is an input, so that a field
/// added later is one unless it is put here.
struct NotOriginInputs {
    std::string name;
    std::vector<Operation> operations;
    std::vector<OperationFolder> folders;
    std::map<std::string, std::string> formulas; // their values are compared
    double clearanceHeight = 0.0;
    double retractHeight = 0.0;
    int workOffset = 0;
    std::optional<PostChoice> post;
    Json postOptions;

    /// Exchanges these with the setup's own (twice: as they were).
    void swap(Setup& s) {
        std::swap(name, s.name);
        std::swap(operations, s.operations);
        std::swap(folders, s.folders);
        std::swap(formulas, s.formulas);
        std::swap(clearanceHeight, s.clearanceHeight);
        std::swap(retractHeight, s.retractHeight);
        std::swap(workOffset, s.workOffset);
        std::swap(post, s.post);
        std::swap(postOptions, s.postOptions);
    }
};

/// Whether two states of the project's models are alike for measuring a WCS origin: equal but
/// for their names and where they were imported from.
bool sameMeasuredModels(const std::vector<ModelEntry>& a, const std::vector<ModelEntry>& b) {
    return std::equal(a.begin(), a.end(), b.begin(), b.end(),
                      [](const ModelEntry& x, const ModelEntry& y) {
                          ModelEntry named = y;
                          named.name = x.name;
                          named.sourcePath = x.sourcePath;
                          named.variableName = x.variableName;
                          named.formulas = x.formulas; // what they computed is the placement
                          return x == named;
                      });
}

/// Whether `a` and `b`, two states of a setup, measure its WCS origin from the same inputs: equal
/// but for NotOriginInputs, which are set aside (moved, not copied) while comparing.
bool sameOriginInputs(Setup& a, Setup& b) {
    NotOriginInputs asideA;
    NotOriginInputs asideB;
    asideA.swap(a);
    asideB.swap(b);
    const bool same = a == b;
    asideA.swap(a);
    asideB.swap(b);
    return same;
}

/// Whether setup `a` of `was` and setup `b` of `now` have their stock worked out from the same: its
/// settings and axes, the part and the stock model where they are placed, and whether it is on a
/// lathe. (The workholding is not one: StockShape::prepared follows it.)
bool sameStockInputs(const Project& was, const Setup& a, const Project& now, const Setup& b) {
    if (!(a.stock == b.stock) || a.modelId != b.modelId || !(a.stockAxes == b.stockAxes)) {
        return false;
    }
    if (!a.stockAxes && (a.wcs.xAxis != b.wcs.xAxis || a.wcs.zAxis != b.wcs.zAxis)) {
        return false; // along the WCS
    }
    const auto onLathe = [](const Project& p, const Setup& s) {
        const machine::Machine* m = findMachineFor(p, s);
        return m && m->isLathe();
    };
    if (onLathe(was, a) != onLathe(now, b)) {
        return false;
    }
    for (const std::optional<Uuid>& id : {a.modelId, a.stock.model}) {
        const ModelEntry* x = id ? was.findModel(*id) : nullptr;
        const ModelEntry* y = id ? now.findModel(*id) : nullptr;
        if ((x == nullptr) != (y == nullptr) ||
            (x && (x->sha256 != y->sha256 || !(x->placement == y->placement)))) {
            return false;
        }
    }
    return true;
}

/// The vertices of models' meshes in their own frames, made once per file and thread-safe.
struct Document::MeshPoints {
    std::mutex mutex;
    std::map<std::string, std::shared_ptr<const std::vector<Vec3>>> bySha;
};

namespace {

/// The names of the 3D parallel finishing operations whose passes end at vertical walls, or their
/// type where they have none.
std::string endingAtWalls(const Project& project) {
    std::string names;
    for (const Setup& setup : project.setups) {
        for (const Operation& op : setup.operations) {
            const tooling::Tool* tool =
                op.type == "parallel3d" && op.toolId ? project.tools.findTool(*op.toolId) : nullptr;
            if (tool && strategies::endsPassesAtWalls(*tool)) {
                names += names.empty() ? "" : ", ";
                names += op.name.empty() ? "3D parallel" : op.name;
            }
        }
    }
    return names;
}

} // namespace

Document::Document()
    : toolpathCache_(std::make_shared<ToolpathCache>()),
      meshPoints_(std::make_shared<MeshPoints>()) {}

Document::Document(Project project)
    : project_(std::move(project)), toolpathCache_(std::make_shared<ToolpathCache>()),
      meshPoints_(std::make_shared<MeshPoints>()) {
    for (Setup& setup : project_.setups) {
        normalizeFolders(setup);
    }
    keepLinkedWorkholdings(project_);
    keepStockAxes(project_);
    Project next = project_;
    settleFormulas(next, project_);
    project_ = std::move(next);
}

Document Document::open(const std::filesystem::path& path, CancelToken& cancel,
                        ProgressSink& progress) {
    const std::string name = utf8(path.filename());
    const std::string bytes = readFileBytes(path);
    ArchiveContents archive = readArchive(bytes, name);

    Document doc;
    std::vector<Uuid> earlierZRanges;
    Json json = parseJson(archive.projectJson, name + "/project.json");
    // (A version that is not a number is refused just below.)
    const bool beforeWallStops = json.is_object() && json.contains("version") &&
                                 json.at("version").is_number() &&
                                 json.at("version").get<double>() < 8.0;
    const bool beforeStoredStock = json.is_object() && json.contains("version") &&
                                   json.at("version").is_number() &&
                                   json.at("version").get<double>() < 12.0;
    doc.project_ =
        projectFromJson(std::move(json), name + "/project.json", &doc.openNotes_, &earlierZRanges);

    for (machine::Machine& m : doc.project_.machines) {
        machine::attachPartFiles(
            m,
            [&](const std::string& file) -> std::optional<std::string> {
                const auto it = archive.machineFiles.find(file);
                return it == archive.machineFiles.end() ? std::nullopt : std::optional(it->second);
            },
            fmt::format("{} (machine '{}')", name, m.name));
        meshMachineParts(m);
    }
    // The models, then the bodies of the workholding templates: (sha256, name) pairs.
    std::vector<std::pair<std::string, std::string>> files;
    for (const ModelEntry& entry : doc.project_.models) {
        files.emplace_back(entry.sha256, entry.name);
    }
    for (const WorkholdingTemplate& w : doc.project_.workholdings) {
        for (const WorkholdingPart& b : w.parts) {
            files.emplace_back(b.sha256, b.name);
        }
    }
    for (const LatheFitting& f : doc.project_.fittings) {
        files.emplace_back(f.sha256, f.name);
    }
    for (std::size_t i = 0; i < files.size(); ++i) {
        const auto& [sha, fileName] = files[i];
        if (doc.models_.contains(sha)) {
            continue; // same file embedded under several entries
        }
        auto it = archive.models.find(sha);
        if (it == archive.models.end()) {
            throw Error(ErrorCode::Parse,
                        fmt::format("{}: embedded file for model '{}' is missing", name, fileName));
        }
        ProgressRange range(progress, static_cast<double>(i) / files.size(),
                            static_cast<double>(i + 1) / files.size());
        doc.models_.emplace(sha, cad::Model::importStepData(it->second, fileName, cancel, range));
        doc.modelBytes_.emplace(sha, std::make_shared<const std::string>(std::move(it->second)));
    }
    if (!archive.toolpathCache.empty()) {
        // A cache that does not read is generated again.
        try {
            doc.toolpathCache_->load(parseJson(archive.toolpathCache, name + "/cache"));
        } catch (const Error&) {
        }
    }
    // Files of earlier versions: the stock stays along the WCS axes it was saved with (DL-0103).
    keepStockAxes(doc.project_);
    // Files of earlier versions: their stock as those measured it, which it keeps until an edit
    // changes what it is worked out from (DL-0143). A file that leaves it out has it worked out.
    for (Setup& s : doc.project_.setups) {
        if (!s.workedOut) {
            s.workedOut = doc.workedOut(s, beforeStoredStock);
        }
    }
    // Formula values as they are now (issue #191): the same as saved unless an input changed;
    // settled as an edit is, the saved values kept where they do not (DL-0126).
    {
        Project next = doc.project_;
        doc.settleFormulas(next, doc.project_);
        doc.project_ = std::move(next);
    }
    // Files of earlier versions: a turning operation at a constant rpm gets the Spindle speed
    // it turned at, in its field and said here; none is made up where it cannot be told.
    for (const EarlierSpindleSpeed& e : earlierSpindleSpeeds(doc, cancel)) {
        Setup* setup = nullptr;
        Operation* op = doc.project_.findOperation(e.operationId, &setup);
        if (!op || !setup) {
            continue;
        }
        op->parameters["spindle_rpm"] = e.rpm;
        doc.openNotes_.push_back(fmt::format(
            "Operation '{}' (setup '{}') turns at a constant speed, which earlier versions took "
            "from its cutting speed on the stock's diameter (Ø{:.3f} mm){}. It now has its own "
            "Spindle speed, on the operation's Cutting tab, set to that speed: {} rpm. Check it.",
            op->name, setup->name, e.diameter, e.atLimit ? ", at most its Spindle limit" : "",
            e.rpm));
    }
    // And a turning operation's Z range ends where its passes did (DL-0133), a formula's too. What
    // else reads that end goes on reading what it was.
    bool heldBack = false;
    for (const Uuid& id : earlierZRanges) {
        const auto end = earlierZEnd(doc, id, cancel);
        if (!end) {
            continue;
        }
        const std::string row = end->front ? "z_front_offset" : "z_back_offset";
        Operation& op = *doc.project_.findOperation(id);
        const auto own = op.formulas.find(row);
        const std::string was =
            own != op.formulas.end()
                ? "(" + own->second + ")"
                : formulaLength(op.parameters.value(row, 0.0), doc.project_.displayUnit);
        for (auto& [key, text] : op.formulas) {
            if (key != row) {
                text = replaceInFormula(text, row, was);
            }
        }
        op.parameters[row] = end->z;
        if (own != op.formulas.end()) {
            const std::string sign = end->front ? " + " : " - ";
            std::string past;
            if (op.formulas.contains("back_limit") ||
                op.parameters.value("back_limit", 0.0) != 0.0) {
                past = sign + "#back_limit";
            }
            if (end->past > 0.0) {
                past += sign + formulaLength(end->past, doc.project_.displayUnit);
            }
            own->second = end->front ? fmt::format("min({}, #part_max_z{})", own->second, past)
                                     : fmt::format("max({}, #part_min_z{})", own->second, past);
            heldBack = true;
        }
    }
    if (heldBack) {
        Project next = doc.project_;
        doc.settleFormulas(next, doc.project_);
        doc.project_ = std::move(next);
    }
    // Files of earlier versions: a drilling operation whose cycle was Automatic gets the cycle that
    // chose, in its field (DL-0141). One after the other: a lathe's hole starts at the stock the
    // operations before it left.
    std::vector<Uuid> drilling;
    for (const Setup& s : doc.project_.setups) {
        for (const Operation& op : s.operations) {
            drilling.push_back(op.id);
        }
    }
    // And their 2D pockets go on cutting in the order they did (DL-0152).
    for (const Uuid& id : drilling) {
        Setup* setup = nullptr;
        Operation* op = doc.project_.findOperation(id, &setup);
        if (const auto order = earlierPocketOrder(doc, *setup, *op)) {
            op->parameters["order"] = *order;
        }
    }
    std::string changed; // the names of those whose cuts change
    for (const Uuid& id : drilling) {
        Setup* setup = nullptr;
        Operation* op = doc.project_.findOperation(id, &setup);
        const auto earlier = earlierDrillCycle(doc, *setup, *op, cancel);
        if (!earlier) {
            continue;
        }
        op->parameters["cycle"] = earlier->cycle;
        if (earlier->nowPecked > 0) {
            changed += (changed.empty() ? "" : ", ") + op->name;
        }
    }
    if (!changed.empty()) {
        doc.drillCycleNote_ = "Automatic drilling cycles have been removed. These drilling "
                              "toolpaths have had their settings changed: " +
                              changed;
        doc.openNotes_.push_back(doc.drillCycleNote_);
    }
    // Files of earlier versions: their 3D parallel finishing ran down vertical walls (DL-0138).
    if (const std::string names = beforeWallStops ? endingAtWalls(doc.project_) : std::string();
        !names.empty()) {
        doc.parallelNote_ = "3D parallel finishing now stops at vertical walls. These toolpaths "
                            "can change when you regenerate them: " +
                            names;
        doc.openNotes_.push_back(doc.parallelNote_);
    }
    doc.path_ = path;
    doc.stampFile(bytes);
    progress.report(1.0, "Done");
    return doc;
}

Document Document::open(const std::filesystem::path& path) {
    CancelToken cancel;
    NullProgress progress;
    return open(path, cancel, progress);
}

void Document::save(const std::filesystem::path& path) {
    if (transaction_) {
        // A change that fails must leave no file behind (ADR-0010): save after it.
        throw Error(ErrorCode::InvalidArgument, "save cannot be part of a change: save after it");
    }
    ArchiveContents archive;
    archive.projectJson = dumpJson(toJson(project_));
    for (const auto& entry : project_.models) {
        auto it = modelBytes_.find(entry.sha256);
        if (it == modelBytes_.end()) {
            throw Error(ErrorCode::Internal, "model data missing for '" + entry.name + "'");
        }
        archive.models.emplace(entry.sha256, *it->second);
    }
    for (const WorkholdingTemplate& w : project_.workholdings) {
        for (const WorkholdingPart& b : w.parts) {
            auto it = modelBytes_.find(b.sha256);
            if (it == modelBytes_.end()) {
                throw Error(ErrorCode::Internal, "workholding data missing for '" + b.name + "'");
            }
            archive.models.emplace(b.sha256, *it->second);
        }
    }
    for (const LatheFitting& f : project_.fittings) {
        auto it = modelBytes_.find(f.sha256);
        if (it == modelBytes_.end()) {
            throw Error(ErrorCode::Internal, "the model of fitting '" + f.name + "' is missing");
        }
        archive.models.emplace(f.sha256, *it->second);
    }
    for (const machine::Machine& m : project_.machines) {
        for (const machine::ModelPart& part : m.model.parts) {
            if (part.mesh.empty() && part.step.empty()) {
                continue;
            }
            const std::string file = machine::partFileName(part);
            if (!archive.machineFiles.contains(file)) {
                archive.machineFiles.emplace(file, machine::partFileBytes(part));
            }
        }
    }
    // The toolpaths of the operations as they are now.
    std::map<Uuid, std::string> current;
    for (const Setup& setup : project_.setups) {
        for (const Operation& op : setup.operations) {
            if (op.enabled) {
                current.emplace(op.id, toolpathInputKey(*this, setup, op));
            }
        }
    }
    if (const Json cache = toolpathCache_->toJson(current); !cache.at("entries").empty()) {
        archive.toolpathCache = cache.dump();
    }
    const std::string bytes = writeArchive(archive);
    writeFileAtomic(path, bytes);
    path_ = path;
    stampFile(bytes);
    cleanIndex_ = undoIndex_;
    notify();
}

void Document::stampFile(std::string_view bytes) {
    FileStamp stamp;
    stamp.size = bytes.size();
    std::error_code ec;
    stamp.time = std::filesystem::last_write_time(*path_, ec);
    stamp.sha256 = sha256Hex(bytes);
    stamp_ = std::move(stamp);
}

bool Document::fileChangedOnDisk() const {
    if (!path_ || !stamp_) {
        return false;
    }
    std::error_code ec;
    if (!std::filesystem::exists(*path_, ec)) {
        return false;
    }
    const std::uintmax_t size = std::filesystem::file_size(*path_, ec);
    if (!ec && size == stamp_->size) {
        const auto time = std::filesystem::last_write_time(*path_, ec);
        if (!ec && time == stamp_->time) {
            return false; // untouched
        }
    }
    try {
        return sha256Hex(readFileBytes(*path_)) != stamp_->sha256;
    } catch (const Error&) {
        return true; // there, and not readable: not ours to replace
    }
}

void Document::modify(const std::string& label, const std::function<void(Project&)>& change) {
    Project next = project_;
    change(next);
    settleParallels(next);
    settleSoftJaws(next);
    keepLinkedWorkholdings(next, &project_);
    keepStockAxes(next, &project_);
    keepDefaultWcsOrigins(next, project_);
    keepWcsOrigins(next);
    // Values set by formulas follow what changed, in the same undo step (issue #191).
    settleFormulas(next, project_);
    keepPlacementsInPlace(next);
    // A placement kept in place may move from a value its formula gives: the formula's again,
    // settled as above, so a value kept from before the edit stays kept and the origins measured.
    if (std::any_of(next.setups.begin(), next.setups.end(), [](const Setup& s) {
            return std::any_of(s.formulas.begin(), s.formulas.end(),
                               [](const auto& f) { return f.first.starts_with("placement_"); });
        })) {
        settleFormulas(next, project_);
    }
    // Each folder's operations follow one another (#194).
    for (Setup& setup : next.setups) {
        if (const Setup* was = project_.findSetup(setup.id)) {
            keepEmptiedFolders(*was, setup);
        }
        normalizeFolders(setup);
    }
    if (next == project_) {
        return;
    }
    if (transaction_) {
        project_ = std::move(next); // recorded and notified when the transaction ends
        if (transaction_->label.empty()) {
            transaction_->label = label; // a transaction with no label of its own
        }
        return;
    }
    Project before = std::move(project_);
    project_ = std::move(next);
    record(label, std::move(before));
}

void Document::transaction(const std::string& label, const std::function<void()>& body) {
    if (transaction_) {
        body(); // part of the outer one
        return;
    }
    transaction_ = Transaction{label, project_};
    try {
        body();
    } catch (...) {
        project_ = std::move(transaction_->before);
        transaction_.reset();
        throw;
    }
    Transaction done = std::move(*transaction_);
    transaction_.reset();
    if (!(done.before == project_)) {
        record(done.label, std::move(done.before));
    }
}

void Document::record(const std::string& label, Project before) {
    history_.resize(undoIndex_); // drop the redo branch
    if (cleanIndex_ > undoIndex_) {
        cleanIndex_ = static_cast<std::size_t>(-1); // the saved state is no longer reachable
    }
    history_.push_back({label, std::move(before), project_});
    if (history_.size() > kMaxHistory) {
        history_.erase(history_.begin());
        cleanIndex_ = cleanIndex_ == 0 ? static_cast<std::size_t>(-1) : cleanIndex_ - 1;
    }
    undoIndex_ = history_.size();
    notify();
}

std::optional<WorkedOutStock> Document::workedOut(const Setup& setup, bool earlier) const {
    WorkedOutStock out;
    if (setup.stock.kind != StockKind::FromSetup) {
        const auto measured = [&](const Uuid& id, const Mat3& axes) {
            return earlier ? modelBoxBounds(id, axes) : modelBounds(id, axes);
        };
        out.shape = workOutStock(
            project_, setup, measured,
            [this](const Uuid& id, const Vec3& point, const Vec3& direction) {
                return modelRadius(id, point, direction);
            },
            [this](const Uuid& id, const Vec3& point, const Vec3& direction) {
                return modelReach(id, point, direction);
            });
    }
    if (earlier && isMeasuredTurned(project_, setup)) {
        for (const std::optional<Uuid>& id : {setup.modelId, setup.stock.model}) {
            for (const Mat3& axes : {stockAxesOf(setup), Mat3(setup.wcs.toParent().linear())}) {
                if (const auto box = id ? modelBoxBounds(*id, axes) : std::nullopt) {
                    const bool there = std::ranges::any_of(out.earlier, [&](const EarlierBox& e) {
                        return e.model == *id && e.axes == axes;
                    });
                    if (!there) {
                        out.earlier.push_back({*id, axes, *box});
                    }
                }
            }
        }
    }
    return out.shape || !out.earlier.empty() ? std::optional(std::move(out)) : std::nullopt;
}

std::vector<bool> Document::keepWorkedOutStocks(Project& next) {
    std::vector<bool> again(next.setups.size(), false);
    for (std::size_t i = 0; i < next.setups.size(); ++i) {
        Setup& s = next.setups[i];
        const Setup* was = project_.findSetup(s.id);
        bool same = was && sameStockInputs(project_, *was, next, s);
        for (std::size_t j = 0; same && j < i && s.stock.kind == StockKind::FromSetup; ++j) {
            same = !(again[j] && s.stock.sourceSetup == next.setups[j].id);
        }
        if (same) {
            s.workedOut = was->workedOut;
            continue;
        }
        // A copy of a setup has the stock of the one it was made from.
        if (!was && s.workedOut && std::ranges::any_of(project_.setups, [&](const Setup& from) {
                return from.workedOut == s.workedOut && sameStockInputs(project_, from, next, s);
            })) {
            continue;
        }
        again[i] = true;
        s.workedOut.reset();
        // On the project being made: its models where it places them.
        std::optional<WorkedOutStock> stock;
        std::swap(project_, next);
        try {
            stock = workedOut(project_.setups[i], false);
        } catch (const Error&) {
            // a degenerate frame: Project::validate says so
        } catch (...) {
            std::swap(project_, next);
            throw;
        }
        std::swap(project_, next);
        next.setups[i].workedOut = std::move(stock);
    }
    return again;
}

void Document::keepWcsOrigins(Project& next) {
    const std::vector<bool> stockAgain = keepWorkedOutStocks(next);
    if (std::none_of(next.setups.begin(), next.setups.end(),
                     [](const Setup& s) { return s.originFrom.has_value(); })) {
        return;
    }
    // Measured again only when what it is measured from changed (#205): the models (but for
    // their names), machines, workholdings and fittings, the setup itself (its stock, part,
    // fixtures, workholding, WCS, Origin from) or an earlier one (stock and workholding go on from
    // earlier setups). Measuring an unchanged origin again can put it a rounding step away
    // (#198), which would change every key of the setup and of the setups going on from it.
    // project_ is the project as it was until the measurement swaps it with `next`.
    bool sameEarlier =
        sameMeasuredModels(project_.models, next.models) && project_.machines == next.machines &&
        project_.workholdings == next.workholdings && project_.fittings == next.fittings;
    // On a lathe, stock from an earlier setup is what that setup left (DL-0044) and its chuck
    // closes on it: the earlier setups' operations, and the tools and sketches they cut with, are
    // inputs of such a setup too.
    // So are the names their formulas read: one gone leaves the operation's cut out.
    bool sameEarlierCuts = project_.tools == next.tools && project_.sketches == next.sketches &&
                           project_.variables == next.variables && project_.models == next.models;
    for (std::size_t i = 0; i < next.setups.size(); ++i) {
        Setup& s = next.setups[i];
        const bool sameSetup = i < project_.setups.size() && project_.setups[i].id == s.id;
        const machine::Machine* machine = findMachineFor(next, s);
        // So are they of one measured on a vise that closes on what was left (DL-0150).
        const bool onVise = s.originFrom &&
                            (s.originFrom->from == OriginFrom::FixtureBox ||
                             (s.originFrom->from == OriginFrom::Point && !s.originFrom->point &&
                              s.originFrom->workholdingPoint)) &&
                            closesOnCarriedStock(next, s);
        const bool carriesCuts =
            (s.stock.kind == StockKind::FromSetup && machine && machine->isLathe()) || onVise;
        const bool same = sameEarlier && sameSetup && (!carriesCuts || sameEarlierCuts) &&
                          sameOriginInputs(project_.setups[i], s);
        sameEarlierCuts = sameEarlierCuts && sameSetup &&
                          project_.setups[i].operations == s.operations &&
                          project_.setups[i].folders == s.folders; // their patterns
        // Once one changed, every setup after it is measured again: its origin may have moved.
        sameEarlier = same;
        if (same || !s.originFrom) {
            continue;
        }
        // Where it was measured before: an edit that moves nothing it is measured from leaves it
        // exactly where it is, also one that an earlier version measured on a larger box (#554),
        // also when a setup added or taken away before it changes its place in the list. A copy of
        // a setup has the origin of the one it was made from.
        const Setup* from = project_.findSetup(s.id);
        const auto measuredAlike = [&](const Setup& other) {
            return other.originFrom == s.originFrom && other.wcs == s.wcs;
        };
        if (!from) {
            const auto it = std::ranges::find_if(project_.setups, measuredAlike);
            from = it == project_.setups.end() ? nullptr : &*it;
        }
        std::optional<Vec3> before;
        if (from && !stockAgain[i] && measuredAlike(*from)) {
            try {
                before = resolveWcsOrigin(*this, *from);
            } catch (const Error&) {
                // measured now
            }
        }
        // Measured on the project being made: its stock, part and workholding as they now are,
        // with the origins of the setups before it as just kept.
        std::optional<Vec3> origin;
        std::swap(project_, next);
        try {
            origin = resolveWcsOrigin(*this, project_.setups[i]);
        } catch (const Error&) {
            // left where it was; the setup's page says why it cannot be found
        } catch (...) {
            std::swap(project_, next);
            throw;
        }
        std::swap(project_, next);
        if (origin && !(before && (*origin - *before).cwiseAbs().maxCoeff() <= 1e-9)) {
            next.setups[i].wcs.origin = *origin;
        }
    }
}

void Document::settleFormulas(Project& next, const Project& baseline) {
    keepModelVariableNames(next, baseline);
    // Values as plain numbers, NaN for none (an optional copied here trips GCC's
    // maybe-uninitialized); two differ when both are set and apart.
    constexpr double none = std::numeric_limits<double>::quiet_NaN();
    const auto differ = [](double a, double b) {
        return !std::isnan(a) && !std::isnan(b) &&
               std::abs(a - b) > 1e-9 * std::max(1.0, std::abs(a));
    };
    // A setup's value may move its WCS origin, which the part's sides in it are measured from:
    // evaluated and measured again until the values settle, four passes at most (DL-0126). A
    // setup value whose formula then fails, or would still move, is no value of its formula: it
    // goes back to its baseline value and is held there (its formula left out of the passes)
    // while the others settle again with it. So every value that follows it (the setup's other
    // values, linked workholdings, WCS origins, operations) is evaluated from the value kept.
    std::map<Uuid, std::map<std::string, std::string, std::less<>>> held; // setup -> key, formula
    std::vector<ProjectFormulaProblem> problems;
    for (;;) {
        bool moves = true;
        for (int pass = 0; pass < 4 && moves; ++pass) {
            moves = applyFormulasTo(next, &problems);
            if (moves) {
                keepWcsOrigins(next);
            }
        }
        // Not settled: one more evaluation, on a copy, tells which would still move, and its
        // problems are those of the values as they now are.
        std::optional<Project> probe;
        if (moves) {
            probe = next;
            (void)applyFormulasTo(*probe, &problems);
        }
        std::vector<std::pair<Uuid, std::string>> failing;
        for (const Setup& setup : next.setups) {
            const Setup* then = probe ? probe->findSetup(setup.id) : nullptr;
            for (const auto& [key, formula] : setup.formulas) {
                const auto field = findSetupField(next, setup, key);
                const bool failed = std::any_of(
                    problems.begin(), problems.end(), [&](const ProjectFormulaProblem& p) {
                        return !p.operation && p.setup == setup.id && p.problem.field == key;
                    });
                const bool unsettled =
                    field && then &&
                    differ(setupFieldValue(next, setup, *field).value_or(none),
                           setupFieldValue(*probe, *then, *field).value_or(none));
                if (failed || unsettled) {
                    failing.emplace_back(setup.id, key);
                }
            }
        }
        if (failing.empty()) {
            if (probe) {
                next = std::move(*probe); // settled at the last pass: its operations read it
            }
            break;
        }
        for (const auto& [id, key] : failing) {
            Setup& setup = *next.findSetup(id);
            const Setup* was = baseline.findSetup(id);
            const auto field = findSetupField(next, setup, key);
            const auto before = was ? findSetupField(baseline, *was, key) : std::nullopt;
            const double stored =
                before ? setupFieldValue(baseline, *was, *before).value_or(none) : none;
            if (field && !std::isnan(stored)) {
                (void)setSetupFieldValue(next, setup, *field, stored);
            }
            const auto f = setup.formulas.find(key);
            held[id].emplace(f->first, f->second);
            setup.formulas.erase(f);
        }
        keepWcsOrigins(next);
    }
    for (const auto& [id, formulas] : held) {
        next.findSetup(id)->formulas.insert(formulas.begin(), formulas.end());
    }
    // An operation value that cannot be evaluated then keeps its baseline value too, not one an
    // earlier pass gave it.
    for (const ProjectFormulaProblem& p : problems) {
        Operation* op = p.operation ? next.findOperation(*p.operation) : nullptr;
        const Operation* was = p.operation ? baseline.findOperation(*p.operation) : nullptr;
        const auto field = op ? findOperationField(next, *op, p.problem.field) : std::nullopt;
        const auto before =
            field && was ? findOperationField(baseline, *was, p.problem.field) : std::nullopt;
        const double stored =
            before ? operationFieldValue(baseline, *was, *before).value_or(none) : none;
        const double now = field ? operationFieldValue(next, *op, *field).value_or(none) : none;
        if (differ(now, stored)) {
            (void)setOperationFieldValue(next, *op, *field, stored);
        }
    }
}

bool Document::applyFormulasTo(Project& next, std::vector<ProjectFormulaProblem>* problems) {
    // A WCS origin measured where earlier setups cut the stock follows their operations' values
    // too.
    std::vector<std::vector<Operation>> cuts;
    std::optional<tooling::ToolLibrary> tools;
    if (std::ranges::any_of(next.setups, [](const Setup& s) {
            return s.originFrom && s.stock.kind == StockKind::FromSetup;
        })) {
        for (const Setup& s : next.setups) {
            cuts.push_back(s.operations);
        }
        tools = next.tools;
    }
    // Measured on the project being made, as keepWcsOrigins does.
    bool changed = false;
    std::swap(project_, next);
    try {
        std::vector<ProjectFormulaProblem> found =
            applyFormulas(project_, formulaGeometry(*this), &changed);
        if (problems) {
            *problems = std::move(found);
        }
    } catch (...) {
        std::swap(project_, next);
        throw;
    }
    std::swap(project_, next);
    for (std::size_t i = 0; !changed && i < cuts.size(); ++i) {
        changed = cuts[i] != next.setups[i].operations;
    }
    return changed || (tools && *tools != next.tools);
}

void Document::keepPlacementsInPlace(Project& next) {
    // Measured on the project being made, as keepWcsOrigins does.
    std::swap(project_, next);
    try {
        ocam::document::keepPlacementsInPlace(*this, next, project_);
    } catch (...) {
        std::swap(project_, next);
        throw;
    }
    std::swap(project_, next);
}

std::string Document::undoLabel() const {
    return canUndo() ? history_[undoIndex_ - 1].label : std::string();
}

std::string Document::redoLabel() const {
    return canRedo() ? history_[undoIndex_].label : std::string();
}

void Document::undo() {
    if (transaction_) {
        throw Error(ErrorCode::InvalidArgument, "undo cannot be part of a change: undo after it");
    }
    if (!canUndo()) {
        return;
    }
    --undoIndex_;
    project_ = history_[undoIndex_].before;
    notify();
}

void Document::redo() {
    if (transaction_) {
        throw Error(ErrorCode::InvalidArgument, "redo cannot be part of a change: redo after it");
    }
    if (!canRedo()) {
        return;
    }
    project_ = history_[undoIndex_].after;
    ++undoIndex_;
    notify();
}

ModelEntry Document::cacheImported(ImportedModel& imported) {
    ModelEntry entry;
    entry.name = imported.name;
    entry.sourcePath = imported.sourcePath;
    entry.sha256 = imported.sha256;
    // Runtime caches are not part of undo: keeping them lets redo restore the entry.
    modelBytes_.try_emplace(imported.sha256,
                            std::make_shared<const std::string>(std::move(imported.bytes)));
    models_.try_emplace(imported.sha256, std::move(imported.model));
    return entry;
}

void Document::keepImported(ImportedModel imported) {
    (void)cacheImported(imported);
}

Uuid Document::addImportedModel(ImportedModel imported) {
    const ModelEntry entry = cacheImported(imported);
    modify("Import " + entry.name, [&](Project& p) {
        if (p.name == "Untitled") {
            p.name = entry.name;
        }
        p.models.push_back(entry);
    });
    return entry.id;
}

Uuid Document::addImportedFixture(ImportedModel imported, const Uuid& setupId) {
    if (!project_.findSetup(setupId)) {
        throw Error(ErrorCode::InvalidArgument, "no such setup");
    }
    const ModelEntry entry = cacheImported(imported);
    modify("Import fixture " + entry.name, [&](Project& p) {
        p.models.push_back(entry);
        p.findSetup(setupId)->fixtures.push_back(entry.id);
    });
    return entry.id;
}

void Document::removeModel(const Uuid& modelId) {
    const ModelEntry* entry = project_.findModel(modelId);
    if (!entry) {
        return;
    }
    modify("Remove " + entry->name, [&](Project& p) {
        std::erase_if(p.models, [&](const ModelEntry& m) { return m.id == modelId; });
        auto onModel = [&](const std::optional<ShapeRef>& ref) {
            return ref && ref->modelId == modelId;
        };
        for (Setup& s : p.setups) {
            if (s.modelId == modelId) {
                s.modelId.reset();
            }
            std::erase(s.fixtures, modelId);
            if (s.stock.model == modelId) {
                s.stock.model.reset(); // the setup page asks for another
            }
            for (Operation& op : s.operations) {
                std::erase_if(op.geometry, [&](const ShapeRef& r) { return r.modelId == modelId; });
                if (onModel(op.startPoint)) {
                    op.startPoint.reset();
                }
                for (HeightSetting* h : {&op.heights.clearance, &op.heights.retract,
                                         &op.heights.feed, &op.heights.top, &op.heights.bottom}) {
                    if (onModel(h->shape)) {
                        *h = HeightSetting{};
                    }
                }
                for (auto [l, plain] :
                     {std::pair{&op.limits.front, LimitSetting{LimitRef::PartFront}},
                      std::pair{&op.limits.back, LimitSetting{LimitRef::PartBack}}}) {
                    if (onModel(l->shape)) {
                        *l = plain;
                    }
                }
            }
        }
        // An inspection's features on it go; the nominals stay as they are (DL-0124).
        for (Characteristic& c : p.inspection.characteristics) {
            std::erase_if(c.features, [&](const ShapeRef& r) { return r.modelId == modelId; });
        }
    });
}

void forEachShapeRef(Project& project, const std::function<void(ShapeRef&)>& visit) {
    const auto optional = [&](std::optional<ShapeRef>& ref) {
        if (ref) {
            visit(*ref);
        }
    };
    for (Setup& s : project.setups) {
        if (s.orientation) {
            if (s.orientation->first) {
                optional(s.orientation->first->shape);
            }
            if (s.orientation->z) {
                optional(s.orientation->z->shape);
            }
        }
        if (s.originFrom) {
            optional(s.originFrom->point);
        }
        if (s.workholding && s.workholding->softJaws) {
            for (ShapeRef& r : s.workholding->softJaws->stops) {
                visit(r);
            }
            for (SoftJawRelief& r : s.workholding->softJaws->reliefs) {
                visit(r);
                optional(r.into);
            }
            for (ShapeRef& r : s.workholding->softJaws->walls) {
                visit(r);
            }
            for (ShapeRef& r : s.workholding->softJaws->solid) {
                visit(r);
            }
        }
        for (Operation& op : s.operations) {
            for (ShapeRef& r : op.geometry) {
                visit(r);
            }
            optional(op.startPoint);
            for (HeightSetting* h : {&op.heights.clearance, &op.heights.retract, &op.heights.feed,
                                     &op.heights.top, &op.heights.bottom}) {
                optional(h->shape);
            }
            optional(op.limits.front.shape);
            optional(op.limits.back.shape);
        }
        for (OperationFolder& f : s.folders) {
            if (!f.pattern) {
                continue;
            }
            optional(f.pattern->first.shape);
            if (f.pattern->second) {
                optional(f.pattern->second->shape);
            }
            optional(f.pattern->axisShape);
        }
    }
    for (Characteristic& c : project.inspection.characteristics) {
        for (ShapeRef& r : c.features) {
            visit(r);
        }
    }
}

ModelReplacement Document::replaceModel(const Uuid& modelId, ImportedModel imported) {
    const ModelEntry* entry = project_.findModel(modelId);
    if (!entry) {
        throw Error(ErrorCode::InvalidArgument, "no such model");
    }
    const std::string name = entry->name;
    const ModelEntry cached = cacheImported(imported);
    const cad::Model* model = modelData(cached.sha256);
    ModelReplacement report;
    modify("Replace " + name, [&](Project& p) {
        for (ModelEntry& m : p.models) {
            if (m.id == modelId) {
                m.sha256 = cached.sha256;
                m.sourcePath = cached.sourcePath;
                m.blank.reset(); // a file now, no longer made from values (DL-0113)
                m.softJaws.reset();
            }
        }
        forEachShapeRef(p, [&](ShapeRef& ref) {
            if (ref.modelId != modelId) {
                return;
            }
            const auto index = model
                                   ? cad::matchSubShape(*model, ref.type, ref.signature, ref.index)
                                   : std::nullopt;
            if (!index) {
                report.broken.push_back(ref);
            } else if (*index != ref.index) {
                report.moved.push_back({ref.type, ref.index, *index, ref.modelId});
                ref.index = *index;
            } else {
                ++report.kept;
            }
        });
    });
    return report;
}

namespace {

/// A generated model made again from other values, and what is picked on it.
class RemadeModel {
public:
    /// `now`, the new B-rep, outlives this.
    RemadeModel(const Uuid& id, cad::Model before, const cad::Model* now)
        : id_(id), before_(std::move(before)), now_(now) {
        if (!now_ || before_.isNull()) {
            return;
        }
        same_ = resizedSubShapes(before_, *now_);
        // Other faces now (a slot more or fewer, a slot opening to the other side): what is still
        // the same face, edge or corner all the same.
        if (!same_) {
            shared_ = sharedSubShapes(before_, *now_);
        }
    }

    /// Moves every reference to the model onto the new one, and says which.
    void followPicks(Project& p, ModelReplacement& report) const {
        const auto follow = [&](ShapeRef& ref) {
            if (ref.modelId != id_) {
                return;
            }
            const std::optional<int> index = found(ref);
            if (!index) {
                report.broken.push_back(ref);
            } else if (*index != ref.index) {
                report.moved.push_back({ref.type, ref.index, *index, ref.modelId});
                ref.index = *index;
            } else {
                ++report.kept;
            }
        };
        forEachShapeRef(p, follow);
        // The faces sketches are attached to: followed the same way.
        for (Sketch& sketch : p.sketches) {
            if (sketch.faceModel != id_) {
                continue;
            }
            ShapeRef face;
            face.modelId = id_;
            face.type = cad::SubShapeType::Face;
            face.index = sketch.faceIndex;
            face.signature = sketch.faceSignature;
            follow(face);
            sketch.faceIndex = face.index;
            sketch.faceSignature = face.signature;
        }
    }

private:
    /// Where it is now, its signature set to the one it has there.
    std::optional<int> found(ShapeRef& ref) const {
        if (!now_) {
            return std::nullopt;
        }
        const auto was = cad::matchSubShape(before_, ref.type, ref.signature, ref.index);
        const int to = !was ? 0 : same_ ? same_->of(ref.type, *was) : shared_.of(ref.type, *was);
        if (to > 0) {
            ref.signature = cad::signatureOf(*now_, ref.type, to);
            return to;
        }
        if (same_) {
            return std::nullopt;
        }
        // Not told apart by the faces about it: found only where it did not move.
        return cad::matchSubShape(*now_, ref.type, ref.signature, ref.index);
    }

    Uuid id_;
    cad::Model before_;
    const cad::Model* now_;
    std::optional<SubShapeMap> same_;
    SubShapeMap shared_;
};

/// A blank prepared for a dovetail holding as a model's file (DL-0113). The B-rep is the file's
/// read back, so its faces are numbered as they are when the project is opened again.
ImportedModel blankFile(const std::string& name, const DovetailBlankSpec& spec) {
    ImportedModel m;
    m.name = name;
    m.bytes = dovetailBlank(spec.tenon, spec.size).exportStepData();
    m.sha256 = sha256Hex(m.bytes);
    CancelToken cancel;
    NullProgress progress;
    m.model = cad::Model::importStepData(m.bytes, name, cancel, progress);
    return m;
}

/// Whether two models are of one shape, as far as their sizes tell.
bool sameShape(const cad::Model* a, const cad::Model& b) {
    if (!a) {
        return false;
    }
    const cad::ModelInfo& x = a->info();
    const cad::ModelInfo& y = b.info();
    return x.solids == y.solids && x.faces == y.faces && x.edges == y.edges &&
           (x.bounds.min - y.bounds.min).norm() < 1e-6 &&
           (x.bounds.max - y.bounds.max).norm() < 1e-6 &&
           (x.centreOfMass - y.centreOfMass).norm() < 1e-6 &&
           std::abs(x.volume - y.volume) < 1e-6 * std::abs(y.volume) &&
           std::abs(x.surfaceArea - y.surfaceArea) < 1e-6 * y.surfaceArea;
}

} // namespace

Uuid Document::addDovetailBlank(const std::string& name, const DovetailBlankSpec& spec,
                                const Frame& placement) {
    ImportedModel file = blankFile(name, spec);
    ModelEntry entry = cacheImported(file);
    entry.placement = placement.normalized();
    entry.blank = spec;
    modify("Add " + entry.name, [&](Project& p) { p.models.push_back(entry); });
    return entry.id;
}

ModelReplacement Document::setDovetailBlank(const Uuid& modelId, const DovetailBlankSpec& spec) {
    const ModelEntry* entry = project_.findModel(modelId);
    if (!entry) {
        throw Error(ErrorCode::InvalidArgument, "no such model");
    }
    if (!entry->blank) {
        throw Error(ErrorCode::InvalidArgument,
                    fmt::format("the model '{}' is not a generated blank", entry->name));
    }
    ModelReplacement report;
    if (*entry->blank == spec) {
        return report;
    }
    const std::string name = entry->name;
    // A copy: the old B-rep stays in the cache (undo), but the map may grow below.
    const cad::Model before = model(modelId) ? *model(modelId) : cad::Model();
    ImportedModel file = blankFile(name, spec);
    const ModelEntry cached = cacheImported(file);
    const RemadeModel remade(modelId, before, modelData(cached.sha256));
    modify("Resize " + name, [&](Project& p) {
        for (ModelEntry& m : p.models) {
            if (m.id == modelId) {
                m.sha256 = cached.sha256;
                m.blank = spec;
            }
        }
        remade.followPicks(p, report);
    });
    return report;
}

SoftJawsReport Document::generateSoftJaws(const Uuid& setupId, CancelToken& cancel,
                                          ProgressSink& progress) {
    const Setup* setup = project_.findSetup(setupId);
    if (!setup) {
        throw Error(ErrorCode::InvalidArgument, "no such setup");
    }
    SoftJawFiles files = makeSoftJaws(*this, *setup, cancel, progress);
    const Frame placement = softJawsPlacement(*this, *setup, files.spec);
    // The jaws, blanks and setup it has are used again, unless another setup holds its part in
    // them too.
    SoftJaws had = setup->workholding->softJaws.value_or(startingSoftJaws(
        *project_.findWorkholding(setup->workholding->templateId), project_.displayUnit));
    const auto one = [](const std::optional<Uuid>& a, const std::optional<Uuid>& b) {
        return a && a == b;
    };
    if (std::any_of(project_.setups.begin(), project_.setups.end(), [&](const Setup& s) {
            const SoftJaws* other =
                s.workholding && s.workholding->softJaws ? &*s.workholding->softJaws : nullptr;
            return s.id != setupId && other && !workholdingSource(project_, s) &&
                   (one(other->model, had.model) || one(other->blanks, had.blanks) ||
                    one(other->cutIn, had.cutIn));
        })) {
        had.model.reset();
        had.blanks.reset();
        had.cutIn.reset();
    }
    const ModelEntry* jaws = had.model ? project_.findModel(*had.model) : nullptr;
    const ModelEntry* blanks = had.blanks ? project_.findModel(*had.blanks) : nullptr;
    const std::optional<Uuid> jawsWere = jaws ? had.model : std::nullopt;
    const bool same = jaws && jaws->softJaws && sameSoftJaws(*jaws->softJaws, files.spec);
    const Frame zeroWas = jaws && jaws->softJaws ? jaws->softJaws->setupWcs : setup->wcs;
    const ModelEntry* stood = jaws ? jaws : blanks; // both stand in one place
    const Transform3 moved =
        stood ? Transform3(placement.toParent() * stood->placement.toParent().inverse())
              : Transform3::Identity();
    const auto freeName = [&](const std::string& name, const auto& items) {
        std::string out = name;
        for (int n = 2; std::any_of(items.begin(), items.end(),
                                    [&](const auto& item) { return item.name == out; });
             ++n) {
            out = fmt::format("{} {}", name, n);
        }
        return out;
    };
    struct Made {
        ModelEntry entry;
        std::optional<RemadeModel> remade; ///< Of a model the project has.
    };
    // Copies of the old B-reps: the cache may grow below.
    const auto make = [&](const ModelEntry* was, ImportedModel& file) {
        Made made;
        // Else a file the user put in its place, or one an earlier version of OxCAM cut otherwise.
        if (was && same && was->sourcePath.empty() &&
            sameShape(modelData(was->sha256), file.model)) {
            made.entry = *was;
        } else {
            const cad::Model before =
                was && modelData(was->sha256) ? *modelData(was->sha256) : cad::Model();
            made.entry = cacheImported(file);
            if (was) {
                const std::string sha256 = made.entry.sha256;
                made.entry = *was;
                made.entry.sha256 = sha256;
                made.entry.sourcePath.clear();
                made.remade.emplace(was->id, before, modelData(sha256));
            } else {
                made.entry.name = freeName(file.name, project_.models);
            }
        }
        made.entry.placement = placement;
        made.entry.formulas.clear();
        return made;
    };
    Made madeJaws = make(jaws, files.jaws);
    const Made madeBlanks = make(blanks, files.blanks);
    files.spec.blanksModel = madeBlanks.entry.id;
    madeJaws.entry.softJaws = files.spec;

    SoftJawsReport report;
    report.warnings = files.warnings;
    report.model = madeJaws.entry.id;
    report.blanks = madeBlanks.entry.id;
    modify("Generate soft jaws", [&](Project& p) {
        for (const Made* made : {static_cast<const Made*>(&madeJaws), &madeBlanks}) {
            const auto it = std::find_if(p.models.begin(), p.models.end(),
                                         [&](const auto& m) { return m.id == made->entry.id; });
            if (it != p.models.end()) {
                *it = made->entry;
            } else {
                p.models.push_back(made->entry);
            }
        }
        for (const Made* made : {static_cast<const Made*>(&madeJaws), &madeBlanks}) {
            if (made->remade) {
                made->remade->followPicks(p, report.picks);
            }
        }
        const auto holds = std::find_if(p.setups.begin(), p.setups.end(),
                                        [&](const Setup& s) { return s.id == setupId; });
        had.model = report.model;
        had.blanks = report.blanks;
        holds->workholding->softJaws = had;
        SetupWorkholding vise = *holds->workholding;
        vise.softJaws.reset();
        vise.cutsJaws = report.model;
        vise.jaws = JawSetting::OnStock; // it stands open to the gap
        vise.opening = 0.0;
        const auto cuts = std::find_if(p.setups.begin(), p.setups.end(), [&](const Setup& s) {
            // Not one the user has since given another vise.
            return had.cutIn && s.id == *had.cutIn && s.id != setupId && s.workholding &&
                   (jawsWere ? s.workholding->cutsJaws == jawsWere
                             : s.workholding->templateId == vise.templateId);
        });
        const auto cutAgain = [&](Setup& s) {
            s.workholding = vise;
            s.modelId = report.model;
            if (s.stock.kind == StockKind::Model) {
                s.stock.model = report.blanks;
            }
            if (s.originFrom) {
                return; // kept where the user put it on the jaws
            }
            // Its zero is still the part's, or goes with the vise.
            const bool follows = (s.wcs.origin - zeroWas.origin).norm() < 1e-6 &&
                                 (s.wcs.xAxis - zeroWas.xAxis).norm() < 1e-9 &&
                                 (s.wcs.zAxis - zeroWas.zAxis).norm() < 1e-9;
            if (follows) {
                s.wcs = holds->wcs;
                s.stockAxes = holds->stockAxes;
            } else {
                s.wcs.origin = moved * s.wcs.origin;
                s.wcs.xAxis = moved.linear() * s.wcs.xAxis;
                s.wcs.zAxis = moved.linear() * s.wcs.zAxis;
                if (s.stockAxes) {
                    s.stockAxes->x = moved.linear() * s.stockAxes->x;
                    s.stockAxes->z = moved.linear() * s.stockAxes->z;
                }
            }
            if (s.stockAxes) {
                s.stockAxes->from.reset();
            }
        };
        const std::optional<Uuid> first =
            cuts != p.setups.end() ? std::optional(cuts->id) : std::nullopt;
        // A copy the user made of that setup cuts the same jaws.
        for (Setup& s : p.setups) {
            if (s.id == first || (jawsWere && s.id != setupId && s.workholding &&
                                  s.workholding->cutsJaws == jawsWere)) {
                cutAgain(s);
            }
        }
        if (first) {
            report.setup = *first;
            return;
        }
        Setup s = *holds; // on its machine, in its place, from its zero
        s.id = Uuid::generate();
        s.name = freeName("Soft jaws", p.setups);
        s.modelId = report.model;
        s.stock = Stock{};
        s.stock.kind = StockKind::Model;
        s.stock.model = report.blanks;
        s.workedOut.reset();
        s.orientation.reset();
        s.originFrom.reset();
        if (s.stockAxes) {
            s.stockAxes->from.reset();
        }
        s.workholding = vise;
        s.fixtures.clear();
        s.operations.clear();
        s.folders.clear();
        s.formulas.clear();
        if (s.postOptions.is_object()) {
            s.postOptions.erase("operations");
        }
        report.setup = s.id;
        holds->workholding->softJaws->cutIn = s.id;
        p.setups.insert(holds, std::move(s));
    });
    return report;
}

Uuid Document::importModel(const std::filesystem::path& path, CancelToken& cancel,
                           ProgressSink& progress) {
    return addImportedModel(importModelFile(path, cancel, progress));
}

const cad::Model* Document::model(const Uuid& modelId) const {
    const ModelEntry* entry = project_.findModel(modelId);
    if (!entry) {
        return nullptr;
    }
    auto it = models_.find(entry->sha256);
    return it == models_.end() ? nullptr : &it->second;
}

const cad::Model* Document::modelData(const std::string& sha256) const {
    auto it = models_.find(sha256);
    return it == models_.end() ? nullptr : &it->second;
}

std::shared_ptr<const std::string> Document::modelFile(const std::string& sha256) const {
    auto it = modelBytes_.find(sha256);
    return it == modelBytes_.end() ? nullptr : it->second;
}

void Document::keepWorkholdingFiles(const WorkholdingPackage& package,
                                    std::map<std::string, cad::Model> models) {
    const WorkholdingTemplate& w = package.workholding;
    if (const auto issues = w.validate(); !issues.empty()) {
        throw Error(ErrorCode::InvalidArgument,
                    fmt::format("workholding '{}': {}", w.name, issues.front()));
    }
    for (const WorkholdingPart& b : w.parts) {
        const bool haveFile = package.files.contains(b.sha256) || modelBytes_.contains(b.sha256);
        const bool haveModel = models.contains(b.sha256) || models_.contains(b.sha256);
        if (!haveFile || !haveModel) {
            throw Error(ErrorCode::InvalidArgument,
                        fmt::format("the file of part '{}' is missing", b.name));
        }
    }
    // Runtime caches are not part of undo: keeping them lets redo restore the template.
    for (const WorkholdingPart& b : w.parts) {
        if (const auto file = package.files.find(b.sha256); file != package.files.end()) {
            modelBytes_.try_emplace(b.sha256, std::make_shared<const std::string>(file->second));
        }
        if (auto m = models.find(b.sha256); m != models.end()) {
            models_.try_emplace(b.sha256, std::move(m->second));
        }
    }
}

void Document::updateWorkholding(const WorkholdingPackage& package,
                                 std::map<std::string, cad::Model> models) {
    const WorkholdingTemplate& w = package.workholding;
    if (!project_.findWorkholding(w.id)) {
        throw Error(ErrorCode::InvalidArgument,
                    fmt::format("workholding '{}' is not in the project", w.name));
    }
    keepWorkholdingFiles(package, std::move(models));
    commands::applyChange(*this, "Update workholding " + w.name, [&](Project& p) {
        for (WorkholdingTemplate& own : p.workholdings) {
            if (own.id == w.id) {
                own = w;
            }
        }
    });
}

void Document::takeWorkholding(const Document& from, const Uuid& setupId) {
    const Setup* source = from.project_.findSetup(setupId);
    if (!source || !project_.findSetup(setupId)) {
        throw Error(ErrorCode::InvalidArgument, "no such setup");
    }
    // The other document's templates that this one has not, or has otherwise, with their files.
    std::vector<const WorkholdingTemplate*> taken;
    for (const WorkholdingTemplate& w : from.project_.workholdings) {
        const WorkholdingTemplate* own = project_.findWorkholding(w.id);
        const bool used = source->workholding && (source->workholding->templateId == w.id ||
                                                  source->workholding->jawSet == w.id);
        if ((own && *own != w) || (!own && used)) {
            taken.push_back(&w);
        }
    }
    for (const WorkholdingTemplate* w : taken) {
        for (const WorkholdingPart& b : w->parts) {
            const auto file = from.modelBytes_.find(b.sha256);
            const auto model = from.models_.find(b.sha256);
            if ((file == from.modelBytes_.end() && !modelBytes_.contains(b.sha256)) ||
                (model == from.models_.end() && !models_.contains(b.sha256))) {
                throw Error(ErrorCode::InvalidArgument,
                            fmt::format("the file of part '{}' is missing", b.name));
            }
            if (file != from.modelBytes_.end()) {
                modelBytes_.try_emplace(b.sha256, file->second);
            }
            if (model != from.models_.end()) {
                models_.try_emplace(b.sha256, model->second);
            }
        }
    }
    commands::applyChange(*this, "Set up workholding", [&](Project& p) {
        for (const WorkholdingTemplate* w : taken) {
            const auto own =
                std::find_if(p.workholdings.begin(), p.workholdings.end(),
                             [&](const WorkholdingTemplate& t) { return t.id == w->id; });
            if (own != p.workholdings.end()) {
                *own = *w;
            } else {
                p.workholdings.push_back(*w);
            }
        }
        Setup& setup = *p.findSetup(setupId);
        // Soft jaws generated there are not in this project: it has its own (DL-0145).
        const SoftJaws own = setup.workholding && setup.workholding->softJaws
                                 ? *setup.workholding->softJaws
                                 : SoftJaws{};
        setup.workholding = source->workholding;
        if (setup.workholding && setup.workholding->softJaws) {
            SoftJaws& soft = *setup.workholding->softJaws;
            if (soft.model && !p.findModel(*soft.model)) {
                soft.model = own.model;
            }
            if (soft.blanks && !p.findModel(*soft.blanks)) {
                soft.blanks = own.blanks;
            }
            if (soft.cutIn && !p.findSetup(*soft.cutIn)) {
                soft.cutIn = own.cutIn;
            }
        }
        // Its fields' formulas as set up there (#345), and the variables they were made with.
        const auto workholdingKey = [](const std::string& key) {
            return key.starts_with("workholding_") || key.starts_with("workholding.");
        };
        std::erase_if(setup.formulas, [&](const auto& f) { return workholdingKey(f.first); });
        for (const auto& [key, formula] : source->formulas) {
            if (workholdingKey(key)) {
                setup.formulas[key] = formula;
            }
        }
        for (const ProjectVariable& v : from.project_.variables) {
            if (std::none_of(p.variables.begin(), p.variables.end(),
                             [&](const ProjectVariable& o) { return o.name == v.name; })) {
                p.variables.push_back(v);
            }
        }
        removeUnusedWorkholdings(p);
    });
}

void Document::useWorkholding(const WorkholdingPackage& package,
                              std::map<std::string, cad::Model> models, const Uuid& setupId) {
    if (!project_.findSetup(setupId)) {
        throw Error(ErrorCode::InvalidArgument, "no such setup");
    }
    const WorkholdingTemplate& w = package.workholding;
    if (w.jawSet && !project_.findSetup(setupId)->workholding) {
        throw Error(
            ErrorCode::InvalidArgument,
            fmt::format("jaw set '{}' goes on a chuck: choose the setup's chuck first", w.name));
    }
    keepWorkholdingFiles(package, std::move(models));
    commands::applyChange(*this, "Use workholding " + w.name,
                          [&](Project& p) { useWorkholdingTemplate(p, w, setupId); });
}

std::optional<WorkholdingPackage> Document::workholdingPackage(const Uuid& templateId) const {
    const WorkholdingTemplate* w = project_.findWorkholding(templateId);
    if (!w) {
        return std::nullopt;
    }
    WorkholdingPackage out{*w, {}};
    for (const WorkholdingPart& b : w->parts) {
        if (const auto file = modelFile(b.sha256)) {
            out.files.emplace(b.sha256, *file);
        }
    }
    return out;
}

void Document::keepFittingFile(const FittingPackage& package) {
    if (const auto issues = package.fitting.validate(); !issues.empty()) {
        throw Error(ErrorCode::InvalidArgument,
                    fmt::format("fitting '{}': {}", package.fitting.name, issues.front()));
    }
    if (!package.file.bytes) {
        throw Error(ErrorCode::InvalidArgument,
                    fmt::format("the model of '{}' is not loaded", package.fitting.name));
    }
    // Runtime caches are not part of undo.
    modelBytes_.try_emplace(package.fitting.sha256, package.file.bytes);
    if (!models_.contains(package.fitting.sha256)) {
        models_.emplace(package.fitting.sha256, stepModel(package.file, package.fitting.name));
    }
}

void Document::useFitting(const FittingPackage& package) {
    keepFittingFile(package);
    commands::applyChange(*this, "Use " + package.fitting.name, [&](Project& p) {
        auto it = std::find_if(p.fittings.begin(), p.fittings.end(),
                               [&](const LatheFitting& f) { return f.id == package.fitting.id; });
        if (it != p.fittings.end()) {
            *it = package.fitting;
        } else {
            p.fittings.push_back(package.fitting);
        }
    });
}

void Document::keepMachineFiles(const machine::Machine& machine) {
    for (const machine::ModelPart& part : machine.model.parts) {
        if ((part.mesh.empty() && part.step.empty()) || (!part.stepFile && !part.geometry)) {
            continue; // nothing loaded to keep
        }
        const std::string name = machine::partFileName(part);
        if (!machineFiles_.contains(name)) {
            machineFiles_.emplace(
                name, std::make_shared<const std::string>(machine::partFileBytes(part)));
        }
    }
}

std::optional<std::string> Document::machineFile(const std::string& name) const {
    if (const auto it = machineFiles_.find(name); it != machineFiles_.end()) {
        return *it->second;
    }
    for (const machine::Machine& m : project_.machines) {
        for (const machine::ModelPart& part : m.model.parts) {
            if ((!part.mesh.empty() || !part.step.empty()) && (part.stepFile || part.geometry) &&
                machine::partFileName(part) == name) {
                return machine::partFileBytes(part);
            }
        }
    }
    return std::nullopt;
}

std::optional<FittingPackage> Document::fittingPackage(const Uuid& id) const {
    const LatheFitting* f = project_.findFitting(id);
    const auto file = f ? modelFile(f->sha256) : nullptr;
    if (!file) {
        return std::nullopt;
    }
    return FittingPackage{*f, {f->sha256, file}, false};
}

std::optional<geom3d::Aabb3> Document::modelBounds(const Uuid& modelId) const {
    return modelBounds(modelId, Mat3::Identity());
}

std::optional<geom3d::Aabb3> Document::modelBoxBounds(const Uuid& modelId, const Mat3& axes) const {
    const ModelEntry* entry = project_.findModel(modelId);
    const cad::Model* m = model(modelId);
    if (!entry || !m) {
        return std::nullopt;
    }
    const geom3d::Aabb3 local = m->info().bounds;
    if (local.isEmpty()) {
        return std::nullopt;
    }
    const Transform3 xf = entry->placement.toParent();
    geom3d::Aabb3 out;
    for (int i = 0; i < 8; ++i) {
        const Vec3 corner((i & 1) ? local.max.x() : local.min.x(),
                          (i & 2) ? local.max.y() : local.min.y(),
                          (i & 4) ? local.max.z() : local.min.z());
        out.extend(axes.transpose() * (xf * corner));
    }
    return out;
}

std::optional<geom3d::Aabb3> Document::modelBounds(const Uuid& modelId, const Mat3& axes) const {
    std::optional<geom3d::Aabb3> out = modelBoxBounds(modelId, axes);
    if (!out) {
        return std::nullopt;
    }
    // The model's own box is the model's along any of the axes that is one of the model's. Along
    // the others it is larger, and the model is measured itself (#554).
    const Transform3 xf = project_.findModel(modelId)->placement.toParent();
    const Mat3 inModel = xf.linear().transpose() * axes;
    if (alongModelAxes(inModel)) {
        return out;
    }
    const geom3d::Aabb3 turned = model(modelId)->bounds(inModel);
    const Vec3 shift = axes.transpose() * xf.translation();
    for (int k = 0; k < 3 && !turned.isEmpty(); ++k) {
        if ((inModel.col(k).cwiseAbs().array() > 1e-6).count() != 1) {
            out->min[k] = turned.min[k] + shift[k];
            out->max[k] = turned.max[k] + shift[k];
        }
    }
    return out;
}

namespace {

/// The stock axes a setup added to `project` starts with: those of the setup its stock comes from,
/// picks included (#567). For another part, their directions without the picks, which are on a part
/// it does not have. Unset when its stock is its own, when it has axes already, and on a lathe.
std::optional<StockAxes> stockAxesToStartWith(const Project& project, const Setup& setup) {
    const Setup* from = setup.stock.kind == StockKind::FromSetup && setup.stock.sourceSetup
                            ? project.findSetup(*setup.stock.sourceSetup)
                            : nullptr;
    const machine::Machine* machine = findMachineFor(project, setup);
    if (!from || !from->stockAxes || setup.stockAxes || (machine && machine->isLathe())) {
        return std::nullopt;
    }
    StockAxes axes = *from->stockAxes;
    if (from->modelId != setup.modelId && axes.from &&
        axes.from->mode != OrientationMode::Default) {
        axes.from.reset();
    }
    return axes;
}

} // namespace

Uuid Document::addSetup(const std::optional<Uuid>& modelId,
                        const std::function<Setup(const Setup&)>& given) {
    Setup setup;
    setup.name = fmt::format("Setup {}", project_.setups.size() + 1);
    setup.modelId = modelId;
    setup.workOffset = static_cast<int>(project_.setups.size()) + 1;
    if (!project_.setups.empty()) {
        // Carries on from the setup before it: on its machine, from what it left.
        const Setup& before = project_.setups.back();
        setup.machine = before.machine;
        setup.stock = Stock{};
        setup.stock.kind = StockKind::FromSetup;
        setup.stock.sourceSetup = before.id;
    } else if (!modelId) {
        setup.stock.kind = StockKind::Box;
        setup.stock.size = StockSize::Fixed;
        setup.stock.boxSize = Vec3(100, 100, 20); // X 0..100, Y 0..100, Z -20..0
        // Its left, front and top on the origin.
        setup.stock.position = {StockPosition{StockSide::Min, 0.0},
                                StockPosition{StockSide::Min, 0.0},
                                StockPosition{StockSide::Max, 0.0}};
    }
    // The stock along the axes of the setup it comes from, else along the part's own axes, the WCS
    // along the stock (DL-0103).
    const Setup asGiven = given ? given(setup) : setup;
    if (findMachineFor(project_, asGiven)) {
        setup.machine = asGiven.machine; // from the start: on a lathe the axes would be dropped
    }
    setup.stockAxes = stockAxesToStartWith(project_, asGiven);
    setOrientation(setup, WcsOrientation{});
    Project probe = project_;
    probe.setups.push_back(setup);
    const auto stock =
        resolveStock(probe, probe.setups.back(),
                     [this](const Uuid& id, const Mat3& axes) { return modelBounds(id, axes); });
    if (stock) {
        const geom3d::Aabb3 b = stock->bounds();
        setup.wcs.origin = Vec3(b.min.x(), b.min.y(), b.max.z());
    }
    // The WCS origin is kept at the machine's default: the stock box's top front left corner on a
    // mill, on the spindle axis on a lathe (moved there when the setup is added, as every kept
    // origin is).
    setup.originFrom = defaultWcsOrigin(probe, setup);
    const Uuid id = setup.id;
    modify("Add " + setup.name, [&](Project& p) { p.setups.push_back(setup); });
    return id;
}

std::optional<double> Document::modelRadius(const Uuid& modelId, const Vec3& point,
                                            const Vec3& direction) const {
    const ModelEntry* entry = project_.findModel(modelId);
    const cad::Model* m = model(modelId);
    if (!entry || !m) {
        return std::nullopt;
    }
    // The vertices lie on the surfaces, so a round face's radius is exact.
    const auto points = meshPointsOf(entry->sha256, *m);
    if (!points || points->empty()) {
        return std::nullopt;
    }
    // The line in the model's own frame.
    const Transform3 toModel = entry->placement.toParent().inverse();
    const Vec3 p = toModel * point;
    const Vec3 d = (toModel.linear() * direction).normalized();
    double r2 = 0.0;
    for (const Vec3& v : *points) {
        const Vec3 q = v - p;
        r2 = std::max(r2, (q - q.dot(d) * d).squaredNorm());
    }
    return std::sqrt(r2);
}

std::optional<double> Document::modelReach(const Uuid& modelId, const Vec3& point,
                                           const Vec3& direction) const {
    const ModelEntry* entry = project_.findModel(modelId);
    const cad::Model* m = model(modelId);
    if (!entry || !m) {
        return std::nullopt;
    }
    const auto points = meshPointsOf(entry->sha256, *m);
    if (!points || points->empty()) {
        return std::nullopt;
    }
    const Transform3 toModel = entry->placement.toParent().inverse();
    const Vec3 p = toModel * point;
    const Vec3 d = (toModel.linear() * direction).normalized();
    double reach = -std::numeric_limits<double>::infinity();
    for (const Vec3& v : *points) {
        reach = std::max(reach, d.dot(v - p));
    }
    // A chord of a round face lies inside it by up to the deflection: never fall short.
    return reach + kMeshDeflection;
}

std::shared_ptr<const std::vector<Vec3>> Document::meshPointsOf(const std::string& sha256,
                                                                const cad::Model& model) const {
    {
        const std::lock_guard lock(meshPoints_->mutex);
        if (const auto found = meshPoints_->bySha.find(sha256); found != meshPoints_->bySha.end()) {
            return found->second;
        }
    }
    auto made = std::make_shared<const std::vector<Vec3>>(
        cad::tessellate(model, {kMeshDeflection, 0.35}).vertices);
    const std::lock_guard lock(meshPoints_->mutex);
    meshPoints_->bySha[sha256] = made;
    return made;
}

std::optional<StockShape> Document::stockShape(const Uuid& setupId) const {
    const Setup* setup = project_.findSetup(setupId);
    if (!setup) {
        return std::nullopt;
    }
    return resolveStock(
        project_, *setup,
        [this](const Uuid& id, const Mat3& axes) { return modelBounds(id, axes); },
        [this](const Uuid& id, const Vec3& point, const Vec3& direction) {
            return modelRadius(id, point, direction);
        },
        [this](const Uuid& id, const Vec3& point, const Vec3& direction) {
            return modelReach(id, point, direction);
        });
}

Document Document::snapshot() const {
    Document copy;
    copy.project_ = project_;
    copy.path_ = path_;
    copy.modelBytes_ = modelBytes_;
    copy.models_ = models_;
    copy.machineFiles_ = machineFiles_;
    copy.toolpathCache_ = toolpathCache_;
    copy.meshPoints_ = meshPoints_;
    return copy;
}

Document Document::drawingSnapshot() const {
    Document copy = snapshot();
    for (auto& [sha, model] : copy.models_) {
        model = model.independentCopy();
    }
    return copy;
}

int Document::addListener(Listener listener) {
    const int handle = nextListener_++;
    listeners_.emplace(handle, std::move(listener));
    return handle;
}

void Document::removeListener(int handle) {
    listeners_.erase(handle);
}

void Document::notify() {
    // Copy so listeners may add or remove listeners while being notified.
    const auto listeners = listeners_;
    for (const auto& [handle, listener] : listeners) {
        listener();
    }
}

} // namespace ocam::document
