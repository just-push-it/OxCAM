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
Json projectCheck(const Document& doc, const Json& args);
Json setupGet(const Document& doc, const Json& args);
Json sketchGet(const Document& doc, const Json& args);
Json operationGet(const Document& doc, const Json& args);
Json modelFaces(const Document& doc, const Json& args);
Json modelEdges(const Document& doc, const Json& args);
Json modelHoles(const Document& doc, const Json& args);

} // namespace ocam::document::commands::queries
