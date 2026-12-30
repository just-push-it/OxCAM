// SPDX-FileCopyrightText: OxCAM contributors
// SPDX-License-Identifier: GPL-3.0-or-later
//
// An open project: the Project value plus runtime state (embedded model files, imported B-rep
// models, undo history, file path). The project is edited by the commands of the command layer
// (Commands.hpp, ADR-0010): modify(), which records an undo step, is theirs alone. Not
// thread-safe: use from one thread (the GUI thread); long imports can run elsewhere and be handed
// in with keepImported() before the command that adds the model.

#pragma once

#include "ocam/document/LatheFitting.hpp"
#include "ocam/document/Project.hpp"
#include "ocam/document/Stock.hpp"

#include <ocam/cad/Model.hpp>
#include <ocam/foundation/Cancel.hpp>
#include <ocam/foundation/Progress.hpp>

#include <cstdint>
#include <filesystem>
#include <functional>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace ocam::machine {
struct Machine;
}

namespace ocam::test {
class DocumentProbe; // tests/support: the tests' own edits (ADR-0009)
}

namespace ocam::document {

class DocumentEditor; // the command layer's access to the editing functions (src/)
class ToolpathCache;
struct WorkholdingPackage;
struct ProjectFormulaProblem;

/// A STEP file read and imported but not yet added to a document (lets the expensive import run
/// on a worker thread).
struct ImportedModel {
    std::string name;
    std::string sourcePath;
    std::string bytes;
    std::string sha256;
    cad::Model model;
};

/// Reads and imports a STEP file. Throws like cad::Model::importStep.
ImportedModel importModelFile(const std::filesystem::path& path, CancelToken& cancel,
                              ProgressSink& progress);

/// The bodies of a workholding template imported (by sha256), ready for Document::useWorkholding.
/// Throws like cad::Model::importStepData.
std::map<std::string, cad::Model> importWorkholdingBodies(const WorkholdingPackage& package,
                                                          CancelToken& cancel,
                                                          ProgressSink& progress);

/// What replacing a model's file did to the references picked on it (Document::replaceModel).
struct ModelReplacement {
    struct Moved {
        cad::SubShapeType type = cad::SubShapeType::Face;
        int from = 0; ///< The index on the old file.
        int to = 0;   ///< The index on the new one.
        Uuid model;   ///< The model it is on.
    };
    std::vector<Moved> moved;     ///< Found again, at another index.
    std::vector<ShapeRef> broken; ///< Not found on the new file: kept as they were.
    int kept = 0;                 ///< Found again at the same index.
};

/// What Document::generateSoftJaws made (DL-0145).
struct SoftJawsReport {
    Uuid model;             ///< The finished jaws.
    Uuid blanks;            ///< Their blanks.
    Uuid setup;             ///< The setup that cuts them.
    ModelReplacement picks; ///< What was picked on jaws made again.
    std::vector<std::string> warnings;
};

/// Calls `visit` on every face, edge or vertex reference of the project: operations' geometry,
/// start points and picked heights, setups' WCS axis picks and origin point.
void forEachShapeRef(Project& project, const std::function<void(ShapeRef&)>& visit);

class Document {
public:
    Document();
    /// A new, unmodified document starting from `project` (for example with the user's
    /// preferred display unit); nothing to undo.
    explicit Document(Project project);

    /// Opens a .ocam archive and imports its embedded models. Throws ocam::Error.
    static Document open(const std::filesystem::path& path, CancelToken& cancel,
                         ProgressSink& progress);
    static Document open(const std::filesystem::path& path);

    /// Writes the archive atomically, embedding every referenced model and the cached toolpaths
    /// of the operations' current inputs, and marks the document unmodified. Throws Error(Io), and
    /// Error(InvalidArgument) inside a transaction.
    void save(const std::filesystem::path& path);

    const Project& project() const noexcept { return project_; }
    const std::optional<std::filesystem::path>& path() const noexcept { return path_; }
    /// What opening the file changed that the user should check (projectFromJson's notes):
    /// shown once, when it is opened. Empty for a document not read from a file.
    const std::vector<std::string>& openNotes() const noexcept { return openNotes_; }
    /// The one of them that lists the drilling operations whose Automatic cycle became Peck for
    /// all their holes (DL-0141); empty without one. It needs no introduction.
    const std::string& drillCycleNote() const noexcept { return drillCycleNote_; }
    /// The one of them that lists the 3D parallel finishing of a file from before it stopped at
    /// vertical walls (DL-0138); empty without any. It needs no introduction.
    const std::string& parallelNote() const noexcept { return parallelNote_; }
    bool isModified() const noexcept { return undoIndex_ != cleanIndex_; }
    /// Whether the file at path() is no longer what this document last read from or wrote to
    /// it: another program (or OxCAM's window) saved it since. False without a file, or when the
    /// file is gone.
    bool fileChangedOnDisk() const;

    // -- Editing --------------------------------------------------------------------------

    /// Runs `body` as one undo step labelled `label`: every command inside it changes the
    /// project at once, so later changes see
    /// earlier ones, but together they record one step and notify once, at the end. If `body`
    /// throws, the project is put back as it was before and nothing is recorded. Transactions
    /// nest: an inner one is part of the outer one. Undo and redo inside one throw
    /// Error(InvalidArgument). An empty label takes the label of the first change made inside.
    void transaction(const std::string& label, const std::function<void()>& body);
    bool inTransaction() const noexcept { return transaction_.has_value(); }

    bool canUndo() const noexcept { return undoIndex_ > 0; }
    bool canRedo() const noexcept { return undoIndex_ < history_.size(); }
    std::string undoLabel() const;
    std::string redoLabel() const;
    void undo();
    void redo();

    // -- Models ---------------------------------------------------------------------------

    /// Keeps an imported model's file and B-rep (by sha256) without adding it to the project:
    /// a model.import of the same file then takes them instead of importing it again (the GUI
    /// imports in the background). Runtime caches only grow and are not part of undo.
    void keepImported(ImportedModel imported);

    /// The loaded B-rep for a model entry, or nullptr.
    const cad::Model* model(const Uuid& modelId) const;
    /// The loaded B-rep of an embedded file (a model or a workholding body) by its sha256, or
    /// nullptr.
    const cad::Model* modelData(const std::string& sha256) const;
    /// The bytes of an embedded file by its sha256, or nullptr.
    std::shared_ptr<const std::string> modelFile(const std::string& sha256) const;

    // -- Workholding ----------------------------------------------------------------------

    /// Keeps a workholding template's body files and their imported models (see
    /// importWorkholdingBodies), so commands can put the template into the project. Throws
    /// Error(InvalidArgument) for an invalid template or a body without its file or model.
    void keepWorkholdingFiles(const WorkholdingPackage& package,
                              std::map<std::string, cad::Model> models);
    /// Puts a workholding template (its files kept as keepWorkholdingFiles does) into the project,
    /// replacing the project's copy of the same id, and places it in a setup, keeping the setup's
    /// jaw and placement settings, by commands as one undo step. A jaw set goes on the setup's
    /// chuck (DL-0069). Templates no setup uses any more are dropped. Throws Error(InvalidArgument)
    /// for an unknown setup, an invalid template or a body without its file or model.
    void useWorkholding(const WorkholdingPackage& package, std::map<std::string, cad::Model> models,
                        const Uuid& setupId);
    /// Replaces the project's copy of a workholding template (with its body files and models)
    /// without changing what any setup chooses, by commands as one undo step. Throws
    /// Error(InvalidArgument) when the project has no copy of it, for an invalid template or a
    /// body without its file or model.
    void updateWorkholding(const WorkholdingPackage& package,
                           std::map<std::string, cad::Model> models);
    /// Takes a setup's workholding as `from` (a copy of this document edited apart, see snapshot)
    /// has it: the setup's workholding settings and their formulas, with the project variables and
    /// the templates `from` has that this project has not (templates also when it has them
    /// otherwise) and their files, by commands as one undo step. Templates no setup
    /// uses any more are dropped. Throws Error(InvalidArgument) for a setup either has not.
    void takeWorkholding(const Document& from, const Uuid& setupId);
    /// A project template with its body files (for saving it to a library), or nullopt.
    std::optional<WorkholdingPackage> workholdingPackage(const Uuid& templateId) const;

    /// Keeps a fitting's file and its imported model, so commands can put the fitting into the
    /// project. Throws Error(InvalidArgument) for an invalid fitting or one without its file.
    void keepFittingFile(const FittingPackage& package);
    /// Puts a fitting and its file into the project, replacing the project's copy of the same id,
    /// by commands as one undo step. Choosing it for a station or a tailstock is an ordinary edit
    /// of the setup. Throws Error(InvalidArgument) for an invalid fitting.
    void useFitting(const FittingPackage& package);

    // -- Machines -------------------------------------------------------------------------

    /// Keeps the files of a machine's model parts (by their file names, machine::partFileName),
    /// so commands can put the machine into the project with its geometry.
    void keepMachineFiles(const machine::Machine& machine);
    /// A machine part's file by its name: one kept, or one of a project machine's parts; nullopt
    /// when there is none.
    std::optional<std::string> machineFile(const std::string& name) const;
    /// A project fitting with its file (for saving it to a library), or nullopt.
    std::optional<FittingPackage> fittingPackage(const Uuid& id) const;

    /// Bounds of a model in the project frame (placement applied), or nullopt.
    std::optional<geom3d::Aabb3> modelBounds(const Uuid& modelId) const;
    /// Bounds of a model in the coordinates of `axes` (see ModelBoundsFn), measured on the model
    /// itself (cad::Model::bounds); along those of the axes that are the model's own, its box's.
    std::optional<geom3d::Aabb3> modelBounds(const Uuid& modelId, const Mat3& axes) const;
    /// Bounds in the coordinates of `axes` of the model's own box: larger than a model turned from
    /// them. Fixtures are measured by it, and projects from before 0.6 were (EarlierBox).
    std::optional<geom3d::Aabb3> modelBoxBounds(const Uuid& modelId, const Mat3& axes) const;
    /// The largest distance of a model (placement applied) from the line through `point` along
    /// the unit `direction` (project frame), measured on its mesh (see ModelRadiusFn), or
    /// nullopt when the model is not loaded.
    std::optional<double> modelRadius(const Uuid& modelId, const Vec3& point,
                                      const Vec3& direction) const;
    /// How far a model (placement applied) reaches from `point` along the unit `direction`
    /// (project frame): the largest direction·(v − point) over its mesh, plus the mesh's
    /// deflection so that it is never short (see ModelReachFn), or nullopt when the model is not
    /// loaded.
    std::optional<double> modelReach(const Uuid& modelId, const Vec3& point,
                                     const Vec3& direction) const;

    // -- Setups ---------------------------------------------------------------------------

    std::optional<StockShape> stockShape(const Uuid& setupId) const;

    /// A read-only copy for background work (toolpath generation): same project, models and
    /// toolpath cache (shared, not copied), no undo history and no listeners.
    Document snapshot() const;
    /// A snapshot whose models share no shapes with this document's: for drawing them on
    /// another thread (render, ADR-0010) while a window draws this document's. Made on the
    /// thread that owns this document.
    Document drawingSnapshot() const;

    /// Generated toolpaths by operation and inputs (see cachedToolpath); shared with snapshots,
    /// thread-safe, loaded and saved with the project.
    ToolpathCache& toolpathCache() const noexcept { return *toolpathCache_; }

    // -- Change notification --------------------------------------------------------------

    using Listener = std::function<void()>;
    /// Called after every change to the project (modify, undo, redo) and after save.
    int addListener(Listener listener);
    void removeListener(int handle);

private:
    // The editing functions: the command layer's (DocumentEditor), and the tests' (DocumentProbe).
    friend class DocumentEditor;
    friend class test::DocumentProbe;

    /// Applies `change` to a copy of the project and records it as one undo step labelled
    /// `label`. If `change` throws, nothing is modified. No-op changes are not recorded.
    /// After the change, setups whose WCS origin is kept at a reference (Setup::originFrom)
    /// have it moved there (resolveWcsOrigin) when what it is measured from changed.
    void modify(const std::string& label, const std::function<void(Project&)>& change);
    /// Adds an imported model (undoable) and returns its entry id.
    Uuid addImportedModel(ImportedModel imported);
    /// Adds an imported model as a fixture of a setup (one undo step) and returns its entry id.
    /// Throws Error(InvalidArgument) for an unknown setup.
    Uuid addImportedFixture(ImportedModel imported, const Uuid& setupId);
    /// Removes a model and every reference to it (setup parts, fixtures and stock models;
    /// operation geometry, heights and start points picked on it), as one undo step.
    void removeModel(const Uuid& modelId);
    /// Replaces a model's file with a revised one (one undo step): its references are matched
    /// again by their signatures (DL-0005) and move to the indices found; those not found stay
    /// as they were (broken, reported where they are used). Throws Error(InvalidArgument) for an
    /// unknown model.
    ModelReplacement replaceModel(const Uuid& modelId, ImportedModel imported);
    Uuid importModel(const std::filesystem::path& path, CancelToken& cancel,
                     ProgressSink& progress);
    /// Adds a model generated from a blank prepared for a dovetail holding (DL-0113), placed by
    /// `placement` (one undo step), and returns its entry id. Throws like dovetailBlank.
    Uuid addDovetailBlank(const std::string& name, const DovetailBlankSpec& spec,
                          const Frame& placement = {});
    /// Makes a generated blank again from other values (one undo step). A blank with the same
    /// faces, edges and corners, moved (resizedSubShapes), keeps every reference picked on it;
    /// otherwise they are matched by their signatures, as replaceModel does. Throws
    /// Error(InvalidArgument) for an unknown model or one that is not a generated blank, and
    /// like dovetailBlank; nothing changes then.
    ModelReplacement setDovetailBlank(const Uuid& modelId, const DovetailBlankSpec& spec);

    /// Cuts the setup's soft jaws (DL-0145) as one undo step: the finished jaws and their blanks
    /// become models, and a setup without operations is put before this one to cut them, the
    /// blanks its stock, the vise where this setup has it. Jaws the setup already has are made
    /// again in place, what is picked on them kept where it is found; that setup's zero follows
    /// this one's while it is still the same. Throws as makeSoftJaws does; nothing changes then.
    SoftJawsReport generateSoftJaws(const Uuid& setupId, CancelToken& cancel,
                                    ProgressSink& progress);

    /// Adds a setup for a model with the WCS at the top of the stock, at its minimum-X /
    /// minimum-Y corner. The first setup's stock is a box offset from the part; a later one
    /// carries on from the setup before it: its machine, its stock from what that setup left, along
    /// the same stock axes. `given`: the setup as it will be with what is set on it right after
    /// (setup.add's arguments), which decides the axes it starts with. Returns the setup id.
    Uuid addSetup(const std::optional<Uuid>& modelId,
                  const std::function<Setup(const Setup&)>& given = {});

    struct Step {
        std::string label;
        Project before;
        Project after;
    };

    void setProject(Project project);
    /// Records the step from `before` to the current project (no-op when they are equal).
    void record(const std::string& label, Project before);
    /// Works the stocks out again (keepWorkedOutStocks) and moves the WCS origins kept at a
    /// reference (Setup::originFrom) there, in `next`: those whose inputs changed from the current
    /// project (#205). Any other keeps its origin exactly.
    void keepWcsOrigins(Project& next);
    /// Works a setup's stock out (WorkedOutStock) on the current project. `earlier`: measured as
    /// versions before 0.6 did, by the turned boxes of its models (#554).
    std::optional<WorkedOutStock> workedOut(const Setup& setup, bool earlier) const;
    /// Works the stocks of `next` out again whose settings, axes or part changed from the current
    /// project, with those that take theirs from such a setup; any other keeps the current one.
    /// Says of each setup of `next` whether it was worked out again.
    std::vector<bool> keepWorkedOutStocks(Project& next);
    /// Evaluates the formulas of `next` (applyFormulas), its models measured as it places them;
    /// true when a value changed that a WCS origin may be measured from: a setup's, or an
    /// operation's or a tool's where a setup starts from what earlier ones left.
    bool applyFormulasTo(Project& next, std::vector<ProjectFormulaProblem>* problems = nullptr);
    /// Evaluates the formulas of `next` until its values settle, measuring the WCS origins again
    /// between passes (DL-0126). A setup value whose formula then fails or would still move goes
    /// back to its value in `baseline`, and what follows from it is evaluated from that; an
    /// operation value whose formula fails goes back to its value in `baseline` too. Edits, open
    /// and the check of applyChange all settle with it. `baseline` must not be the project
    /// measured on only while it is swapped (project_ itself is fine).
    void settleFormulas(Project& next, const Project& baseline);
    /// Keeps a setup placed by its WCS origin on the machine through a change of the WCS
    /// (keepPlacementsInPlace in Wcs.hpp), measured on `next`.
    void keepPlacementsInPlace(Project& next);
    ModelEntry cacheImported(ImportedModel& imported);
    void notify();

    Project project_;
    std::vector<Step> history_;
    std::size_t undoIndex_ = 0;
    std::size_t cleanIndex_ = 0;
    std::optional<std::filesystem::path> path_;
    std::vector<std::string> openNotes_;
    std::string drillCycleNote_;
    std::string parallelNote_;
    /// The file at path_ as this document last read or wrote it.
    struct FileStamp {
        std::uintmax_t size = 0;
        std::filesystem::file_time_type time{};
        std::string sha256;
    };
    std::optional<FileStamp> stamp_;
    void stampFile(std::string_view bytes);

    std::map<std::string, std::shared_ptr<const std::string>> modelBytes_; ///< sha256 -> STEP file
    std::map<std::string, cad::Model> models_; ///< sha256 -> imported model
    std::map<std::string, std::shared_ptr<const std::string>> machineFiles_; ///< name -> bytes
    std::shared_ptr<ToolpathCache> toolpathCache_;
    struct MeshPoints;
    std::shared_ptr<MeshPoints> meshPoints_; ///< Mesh vertices by sha256 (modelRadius), shared.
    /// The vertices of a model's mesh in its own frame (made once per file), or null.
    std::shared_ptr<const std::vector<Vec3>> meshPointsOf(const std::string& sha256,
                                                          const cad::Model& model) const;

    std::map<int, Listener> listeners_;
    int nextListener_ = 1;

    struct Transaction {
        std::string label;
        Project before;
    };
    std::optional<Transaction> transaction_;

    static constexpr std::size_t kMaxHistory = 500;
};

} // namespace ocam::document
