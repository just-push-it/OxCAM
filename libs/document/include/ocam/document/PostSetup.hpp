// SPDX-FileCopyrightText: OxCAM contributors
// SPDX-License-Identifier: GPL-3.0-or-later
//
// Setup -> G-code: generate every enabled operation, solve against the machine, post process.

#pragma once

#include "ocam/document/Document.hpp"

#include <ocam/machine/Kinematics.hpp>
#include <ocam/machine/Machine.hpp>
#include <ocam/machine/Model.hpp>
#include <ocam/post/Engine.hpp>
#include <ocam/post/Post.hpp>
#include <ocam/toolpath/Toolpath.hpp>

#include <cstddef>
#include <filesystem>
#include <functional>
#include <optional>
#include <string>
#include <vector>

namespace ocam::document {

struct PostOutput {
    std::string gcode; ///< Empty when there are errors.
    std::vector<std::string> warnings;
    std::vector<std::string> errors; ///< Operations that failed to generate or solve.
    std::vector<toolpath::Toolpath>
        toolpaths;         ///< Solved toolpaths in program order (for verification).
    std::string extension; ///< The file extension the post declares ("nc").
    /// The program the post received (NC program JSON, with each operation's option values);
    /// empty when it got none.
    post::NcProgram program;
    /// Byte ranges of `gcode` the user's own G-code of G-code inserts takes, for
    /// post::BackplotOptions::skip.
    std::vector<std::pair<std::size_t, std::size_t>> rawText;
    /// How `gcode` is read back to verify it (post::backplotOptionsFor, `skip` set to `rawText`):
    /// the post's dialect, and whether the machine is a lathe; `machine` is left for the caller
    /// to set (multi-axis tool axes). nullopt when the post declares no dialect, or when there is
    /// no program.
    std::optional<post::BackplotOptions> backplot;

    bool ok() const noexcept { return errors.empty(); }
};

/// The machine a setup refers to: a project machine or a built-in by id (no id at all: the
/// generic 3-axis VMC), or nullptr when neither has its id. For showing a setup, which has to go
/// on working without one; what reaches the output goes through machineFor.
const machine::Machine* findMachineFor(const Project& project, const Setup& setup);

/// Why the setup has no machine, naming it and where to choose one; empty when it has.
std::string machineProblem(const Project& project, const Setup& setup);

/// The setup's machine (findMachineFor). Throws Error(InvalidArgument) with machineProblem when
/// it has none: an unknown machine is never taken for another.
const machine::Machine& machineFor(const Project& project, const Setup& setup);

/// What a time estimate of the setup's toolpaths counts with (toolpath::computeStats): the rapid
/// rate of the setup's machine where it has one that says it, else the default assumed. Only
/// for estimating time: nothing in a toolpath or a program comes from it.
toolpath::MachineLimits machineLimitsFor(const Project& project, const Setup& setup);

/// What the tool changes of a setup's program add to a time estimate of it (#172).
struct ToolChangeEstimate {
    int count = 0;     ///< Tool changes, the first tool's load included.
    double each = 0.0; ///< [s] The machine's tool change time (Machine::toolChangeTime).
    double total() const noexcept { return count * each; }
};

/// The tool changes of the setup's program, as posting has them: its operations in their order,
/// those turned off and the transfer left out, one change for each whose tool number differs
/// from the one before it, the first one counted (its tool is loaded with M06). `counted`, when
/// given, leaves out the operations it returns false for too (those without a toolpath). Each
/// takes the tool change time of the setup's machine (findMachineFor), 0 without one. Only for
/// estimating time.
ToolChangeEstimate toolChangeEstimate(const Project& project, const Setup& setup,
                                      const std::function<bool(const Operation&)>& counted = {});
/// The same, with the operations in pattern folders at every instance in the order they are
/// machined (machiningSteps, DL-0121): a pattern ordered by instance changes tools at each.
ToolChangeEstimate toolChangeEstimate(const Document& doc, const Setup& setup,
                                      const std::function<bool(const Operation&)>& counted = {});

/// Where a setup without a placement sits on the machine, as setups sat before placements
/// existed and as the setup's properties show it: the work on the end of the table chain
/// (machine::tableEnd), the project origin at the table centre (machine::tableCentre for the
/// model origin), the project axes along the machine's.
SetupPlacement defaultPlacement(const machine::Machine& machine);

/// The setup's placement, or the default.
SetupPlacement placementOf(const Setup& setup, const machine::Machine& machine);

/// The setup with its placement's mount point worked out (SetupPlacement::resolvedFromWork):
/// the workholding's mount datum, placed around the stock, or the point of the box of the
/// workholding and fixtures, the stock or the part, made the placement's work point, for the
/// functions below. Unchanged otherwise. Throws Error(InvalidArgument) when it cannot be worked
/// out (no workholding, a stock that cannot be resolved).
Setup withPlacedWorkholding(const Document& doc, const Setup& setup);

/// The turn of angles [deg] as SetupPlacement holds them: about X, then Y, then Z (Rz Ry Rx).
Mat3 turnOf(const Vec3& degrees);
/// The angles turnOf takes for a rotation `r` (about X, then Y, then Z) [deg].
Vec3 turnAngles(const Mat3& r);

/// The turn of the work onto the machine: `rotation`, then `seat` (SetupPlacement).
Mat3 placementTurn(const SetupPlacement& placement);

/// The placement with the work moved by `move` (model frame at machine zero; a drag on the
/// machine): the mounted point moved by it makes the offset, the turn made the rotation (relative
/// to the seat, as typed), so projectOnMachine is `move` times what it was.
SetupPlacement movedPlacement(const SetupPlacement& placement, const Transform3& move);

/// The way the setup's work stands up, project frame (unit): out of its workholding (the
/// template's own up, WorkholdingTemplate::up, as the workholding is posed), else the stock's Z
/// (Setup::stockAxes; the stock's bottom down). What a placement seats on the face the work is put
/// on.
Vec3 workUp(const Document& doc, const Setup& setup);

/// SetupPlacement::seat for a work whose up is `up` (model frame, the placement's rotation
/// applied) put on a face whose outward normal is `normal` (model frame): the shortest turn that
/// takes one onto the other, as turns about X, then Y, then Z [deg].
Vec3 seatAngles(const Vec3& up, const Vec3& normal);

/// The project frame at machine zero (project -> model frame) for a placement. A mount point
/// worked out from the work (withPlacedWorkholding) counts as the WCS origin.
Transform3 projectOnMachine(const Setup& setup, const SetupPlacement& placement);

/// The setup's work on the machine: the placement's carrier and the WCS at machine zero.
machine::WorkMount workMount(const Setup& setup, const machine::Machine& machine);

/// The setup's WCS in solve's table frame (machine::wcsInTable of workMount): what solve, the
/// post and the machine simulation turn and offset.
Transform3 wcsInTable(const Setup& setup, const machine::Machine& machine);

/// Why the setup's work cannot sit where its placement puts it (machine::mountProblem), or empty.
std::string placementProblem(const Setup& setup, const machine::Machine& machine);

/// The built-in post that fits a machine: the generic lathe post for lathes, the 4-axis post for
/// 4-axis mills, the generic mill post otherwise.
const post::PostScript& defaultPostFor(const machine::Machine& machine);

/// The post a setup is posted with: its choice (Setup::post: a built-in post or one the project
/// carries), else the machine's default (Machine::post, looked up in the project's posts, then
/// the built-in posts), else defaultPostFor. Posts the project carries are compiled from their
/// source. Throws Error(InvalidArgument) when a chosen post does not exist, Error(Parse) or
/// Error(Unsupported) when a project post does not load.
post::PostScript postFor(const Project& project, const Setup& setup,
                         const machine::Machine& machine);

/// The posts the project carries, compiled (once per source), in Project::posts order. Throws
/// as postFor.
std::vector<post::PostScript> projectPosts(const Project& project);
/// The id a project post's manifest gives it (what setups and machines name it by), or "" when it
/// does not load.
std::string projectPostId(const ProjectPost& post);

/// The option values a setup is posted with by `post`: the setup's (Setup::postOptions, when
/// `post` is the setup's post) over the machine's (Machine::postOptions, when `post` is the
/// machine's default post) over `yourDefaults`, the user's defaults for `post`'s program options
/// ({id: value}, post::readPostDefaults; #315), in the shape postSetup takes. Of `yourDefaults`,
/// values the post does not take are left out, and of the setup's and the machine's those for an
/// option the post does not have (DL-0139); the post's own defaults fill the rest. Each one left
/// out is said in `problems` (when given), naming `defaultsFile`, the setup or the machine, and the
/// option as the post refuses it (#486).
Json postOptionsFor(const Project& project, const Setup& setup, const machine::Machine& machine,
                    const post::PostScript& post, const Json& yourDefaults = Json::object(),
                    std::vector<std::string>* problems = nullptr,
                    const std::filesystem::path& defaultsFile = {});

/// The highest work offset a setup can use with a post on a machine: the last the post declares
/// (post::lastWorkOffset), at most the machine's count (Machine::workOffsets; 0: no limit).
int lastWorkOffset(const post::PostManifest& post, const machine::Machine& machine);

/// The name of the setup's program, as posting gives it: "<project> <setup>".
std::string programName(const Project& project, const Setup& setup);
/// The number of the program of the setup at `setupIndex` (0 = the first) in the project, as
/// posting gives it.
int programNumber(std::size_t setupIndex);

/// How a work offset of the setup is written by its post ("G154 P1"); the generic name
/// (workOffsetName(int)) when its post cannot be resolved.
std::string workOffsetName(const Project& project, const Setup& setup, int workOffset);

/// How an operation with a tool orientation of its own (Operation::orientation) is posted on a
/// machine: its frame in the table frame (wcsInTable; on machines without rotary axes, the
/// setup's WCS), the rotary positions that turn its Z axis up the spindle
/// (machine::indexSolution) and where its work offset is measured (ToolOrientation::workOffset).
struct OperationIndex {
    Transform3 frameInTable = Transform3::Identity();
    machine::IndexAngles angles;
    machine::WorkOrigin origin;
    int workOffset = 1; ///< The work offset the operation is posted with.
};

/// Throws Error(InvalidArgument) with a user-facing message when the machine cannot reach the
/// orientation (or, with the setup's work offset, the setup's own 3+2 index).
/// `instance` moves the operation to an instance of its pattern folders (DL-0121): its frame
/// is the operation's moved by it (a copy turned about the 4th axis gets its own index). A copy
/// of an operation with a work offset of its own is refused.
OperationIndex operationIndex(const Setup& setup, const Operation& op,
                              const machine::Machine& machine,
                              const Transform3& instance = Transform3::Identity());

/// A setup lowered to the NC intermediate representation (before formatting): the input of
/// built-in and external post processors (see post::toJson(NcProgram)).
struct LoweredSetup {
    post::NcProgram program; ///< Empty when there are errors.
    std::vector<std::string> warnings;
    std::vector<std::string> errors;
    std::vector<toolpath::Toolpath> toolpaths; ///< Solved toolpaths in program order.
    bool ok() const noexcept { return errors.empty(); }
};

/// Generates, solves and lowers all enabled operations of a setup, in order. With `only`, the
/// program has just those of them (#140), still in program order and otherwise as the whole
/// setup's: operations of the setup, or of the sub-spindle setup a transfer of its program
/// hands the part to (then with the transfer). Of those, the ones turned off are not posted (a
/// warning names them); when all are turned off, or one is not in the setup's program, `errors`
/// says so. Empty: every enabled operation.
LoweredSetup lowerSetup(const Document& doc, const Uuid& setupId, const machine::Machine& machine,
                        const post::LowerOptions& options, CancelToken& cancel,
                        ProgressSink& progress, const std::vector<Uuid>& only = {});

/// Posts all enabled operations of a setup, in order, with a JavaScript post (DL-0039) and the
/// values of its options, given as Setup::postOptions is: {"program": {id: value},
/// "operations": {operation id: {id: value}}}; the post's defaults for the rest. No partial
/// program is produced: if any operation fails, or the post refuses or fails, `errors` lists why
/// and `gcode` stays empty. Throws OperationCancelled when cancelled.
/// With `only`, a complete program of just those operations, as lowerSetup takes them.
PostOutput postSetup(const Document& doc, const Uuid& setupId, const machine::Machine& machine,
                     const post::PostScript& post, CancelToken& cancel, ProgressSink& progress,
                     const Json& options = Json::object(), const std::vector<Uuid>& only = {});

/// The same with the setup's own post (postFor) and option values (postOptionsFor), with the
/// user's defaults of the post library folder `postLibrary` (post::readPostDefaults; empty:
/// none). Work offsets the post does not declare or beyond the machine's count are errors.
PostOutput postSetup(const Document& doc, const Uuid& setupId, const machine::Machine& machine,
                     CancelToken& cancel, ProgressSink& progress,
                     const std::vector<Uuid>& only = {},
                     const std::filesystem::path& postLibrary = {});

} // namespace ocam::document
