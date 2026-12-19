// SPDX-FileCopyrightText: OxCAM contributors
// SPDX-License-Identifier: GPL-3.0-or-later
//
// The queries of the command layer (Commands.cpp registers them). Each takes arguments already
// checked against its declaration.

#pragma once

#include "ocam/document/Document.hpp"

#include <ocam/foundation/Json.hpp>

namespace ocam::document::commands::queries {

Json projectGet(const Document& doc, const Json& args);
Json variableList(const Document& doc, const Json& args);
/// A pattern folder's pattern as the commands show it and folder.set takes it (DL-0121):
/// picked shapes as geometry ids, with its summary and instance count.
Json patternJson(const Document& doc, const OperationPattern& pattern);
/// A model's placement formulas (#345) as setup.get lists a setup's: into `j` as "formulas" (field,
/// formula, label, value, unit) and "formula_problems", when it has some.
void addModelFormulas(const Document& doc, const ModelEntry& m, Json& j);
Json projectCheck(const Document& doc, const Json& args);
Json setupGet(const Document& doc, const Json& args);
Json sketchGet(const Document& doc, const Json& args);
Json inspectionGet(const Document& doc, const Json& args);
Json operationGet(const Document& doc, const Json& args);
Json modelFaces(const Document& doc, const Json& args);
Json modelEdges(const Document& doc, const Json& args);
Json modelHoles(const Document& doc, const Json& args);

} // namespace ocam::document::commands::queries
