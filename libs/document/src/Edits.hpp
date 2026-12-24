// SPDX-FileCopyrightText: OxCAM contributors
// SPDX-License-Identifier: GPL-3.0-or-later
//
// The project edits of the command layer (ADR-0010 section 1; Commands.cpp registers them).
// Each takes arguments already checked against its declaration and changes the document through
// Document::modify and its other editing functions (DocumentEditor); Commands.cpp runs it inside
// one Document::transaction, so it is one undo step and a refusal changes nothing.

#pragma once

#include "ocam/document/Document.hpp"

#include <ocam/foundation/Json.hpp>

#include <string_view>

namespace ocam::document::commands {

/// A project edit as run() runs it, except that it may leave a consistency problem: the GUI's
/// property panel builds a setup in steps ("From model" before the model is chosen) and shows
/// the problems meanwhile, as it always has (applyChange). Agents' edits never come here.
Json runPanelEdit(Document& doc, std::string_view name, const Json& args);

/// While one lives, the edits run are the property panel's (runPanelEdit): `fields` may carry
/// the faces and edges the user picked in the view. An agent picks them by id only.
class PanelEditScope {
public:
    PanelEditScope();
    ~PanelEditScope();
    PanelEditScope(const PanelEditScope&) = delete;
    PanelEditScope& operator=(const PanelEditScope&) = delete;
    static bool active() noexcept;

private:
    bool was_;
};

} // namespace ocam::document::commands

namespace ocam::document::commands::edits {

Json projectSet(Document& doc, const Json& args);
Json variableAdd(Document& doc, const Json& args);
Json variableSet(Document& doc, const Json& args);
Json variableRemove(Document& doc, const Json& args);

Json modelImport(Document& doc, const Json& args);
Json modelReplace(Document& doc, const Json& args);
Json modelRemove(Document& doc, const Json& args);
Json modelSet(Document& doc, const Json& args);
Json modelAddDovetailBlank(Document& doc, const Json& args);
Json modelSetDovetailBlank(Document& doc, const Json& args);

Json setupAdd(Document& doc, const Json& args);
Json setupSet(Document& doc, const Json& args);
Json setupStock(Document& doc, const Json& args);
Json setupMachineCoolant(Document& doc, const Json& args);
Json setupRemove(Document& doc, const Json& args);
Json setupDuplicate(Document& doc, const Json& args);
Json setupMove(Document& doc, const Json& args);
Json setupWorkholding(Document& doc, const Json& args);
Json setupGenerateSoftJaws(Document& doc, const Json& args);

Json toolAdd(Document& doc, const Json& args);
Json toolSet(Document& doc, const Json& args);
Json toolRemove(Document& doc, const Json& args);
Json toolFromLibrary(Document& doc, const Json& args);
Json presetAdd(Document& doc, const Json& args);
Json presetSet(Document& doc, const Json& args);
Json holderAdd(Document& doc, const Json& args);
Json holderSet(Document& doc, const Json& args);
Json holderRemove(Document& doc, const Json& args);

Json machineAdd(Document& doc, const Json& args);
Json machineSet(Document& doc, const Json& args);
Json machineRemove(Document& doc, const Json& args);
Json postAdd(Document& doc, const Json& args);
Json postSet(Document& doc, const Json& args);
Json postRemove(Document& doc, const Json& args);
Json snippetAdd(Document& doc, const Json& args);
Json snippetSet(Document& doc, const Json& args);
Json snippetRemove(Document& doc, const Json& args);
Json workholdingAdd(Document& doc, const Json& args);
Json workholdingSet(Document& doc, const Json& args);
Json workholdingRemove(Document& doc, const Json& args);
Json fittingAdd(Document& doc, const Json& args);
Json fittingSet(Document& doc, const Json& args);
Json fittingRemove(Document& doc, const Json& args);
Json characteristicAdd(Document& doc, const Json& args);
Json characteristicSet(Document& doc, const Json& args);
Json characteristicRemove(Document& doc, const Json& args);
Json inspectedPartAdd(Document& doc, const Json& args);
Json inspectedPartSet(Document& doc, const Json& args);
Json inspectedPartRemove(Document& doc, const Json& args);
Json sketchAdd(Document& doc, const Json& args);
Json sketchSet(Document& doc, const Json& args);
Json sketchRemove(Document& doc, const Json& args);

Json operationAdd(Document& doc, const Json& args);
Json operationSet(Document& doc, const Json& args);
Json operationGeometry(Document& doc, const Json& args);
Json operationMove(Document& doc, const Json& args);
Json operationPaste(Document& doc, const Json& args);
Json operationDuplicate(Document& doc, const Json& args);
Json operationRemove(Document& doc, const Json& args);

Json folderAdd(Document& doc, const Json& args);
Json folderRename(Document& doc, const Json& args);
Json folderSet(Document& doc, const Json& args);
Json folderRemove(Document& doc, const Json& args);
Json folderMove(Document& doc, const Json& args);
Json folderDuplicate(Document& doc, const Json& args);

/// A tool with `patch` (its tool-library form, no id) merged into it; refused (CommandError at
/// `path`) when the result is not a valid tool.
tooling::Tool patchTool(const tooling::Tool& tool, const Json& patch, std::string_view command,
                        std::string_view path);
/// Geometry ids (an array of strings at `path`) as the references they name, checked against the
/// models' files now (stale ids refused); one of `kept` on the same sub-shape is taken as it is.
std::vector<ShapeRef> geometryRefs(const Document& doc, const Json& ids, std::string_view command,
                                   const std::string& path, const std::vector<ShapeRef>& kept = {});
/// Refuses faces, edges and vertices in `after` (a project-file form) that `before` does not have,
/// unless the property panel's edits run (PanelEditScope): an agent names them by id.
void refuseNewShapes(const Json& before, const Json& after, std::string_view command,
                     std::string_view path);
/// A name argument; refused when it is blank.
std::string checkedName(const Json& value, std::string_view command, std::string_view path);

/// The tool-library commands (on a library in memory; Commands.cpp loads and saves the file).
Json toollibAdd(tooling::ToolLibrary& lib, const Json& args);
Json toollibSet(tooling::ToolLibrary& lib, const Json& args);
Json toollibRemove(tooling::ToolLibrary& lib, const Json& args);

/// A tool as the commands show it: its tool-library form (the "tools" items of an
/// oxcam.toollib file, in mm: speeds in m/min, feeds in mm/min, angles in degrees), presets
/// included.
Json toolJson(const tooling::Tool& tool);
/// A holder in the same form.
Json holderJson(const tooling::Holder& holder);
/// The RFC 7386 merge patch that makes `to` from `from` (null for what `to` leaves out).
Json mergePatch(const Json& from, const Json& to);
/// A tool or holder as its form gives it back: what tool.set, tool.add and the toollib commands
/// make of it (a speed in m/min and back is not always the same double).
tooling::Tool toolThroughForm(const tooling::Tool& tool);
tooling::Holder holderThroughForm(const tooling::Holder& holder);
/// The fields of tool.add or toollib.add that make `tool` exactly: its form, with null for what
/// the new tool's starting form has and it does not.
Json toolAddFields(const tooling::Tool& tool);

} // namespace ocam::document::commands::edits
