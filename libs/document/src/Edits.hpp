// SPDX-FileCopyrightText: OxCAM contributors
// SPDX-License-Identifier: GPL-3.0-or-later
//
// The project edits of the command layer (ADR-0010 section 1; Commands.cpp registers them).
// Each takes arguments already checked against its declaration and changes the document through
// Document::modify and its other editing functions; Commands.cpp runs it inside one
// Document::transaction, so it is one undo step and a refusal changes nothing.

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

Json modelImport(Document& doc, const Json& args);
Json modelReplace(Document& doc, const Json& args);
Json modelRemove(Document& doc, const Json& args);
Json modelSet(Document& doc, const Json& args);

Json setupAdd(Document& doc, const Json& args);
Json setupSet(Document& doc, const Json& args);
Json setupStock(Document& doc, const Json& args);
Json setupRemove(Document& doc, const Json& args);
Json setupDuplicate(Document& doc, const Json& args);

Json toolAdd(Document& doc, const Json& args);
Json toolSet(Document& doc, const Json& args);
Json toolRemove(Document& doc, const Json& args);
Json toolFromLibrary(Document& doc, const Json& args);
Json presetAdd(Document& doc, const Json& args);
Json presetSet(Document& doc, const Json& args);

Json operationAdd(Document& doc, const Json& args);
Json operationSet(Document& doc, const Json& args);
Json operationGeometry(Document& doc, const Json& args);
Json operationMove(Document& doc, const Json& args);
Json operationDuplicate(Document& doc, const Json& args);
Json operationRemove(Document& doc, const Json& args);

/// A tool as the commands show it: its tool-library form (the "tools" items of an
/// oxcam.toollib file, in mm: speeds in m/min, feeds in mm/min, angles in degrees), presets
/// included.
Json toolJson(const tooling::Tool& tool);

} // namespace ocam::document::commands::edits
