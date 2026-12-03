// SPDX-FileCopyrightText: OxCAM contributors
// SPDX-License-Identifier: GPL-3.0-or-later
//
// Names for faces, edges, vertices and holes of a project's models that an agent can use without
// a screen (ADR-0010 section 2): "<model>@<rev>:f12". <model> is the model's unique name (or its
// id), <rev> the first six hex digits of the sha256 of its STEP file, then f, e or v and the
// 1-based TopExp index the GUI's picks use, or h and the index of a hole's first wall face. The
// same STEP bytes give the same indices, so an id names one sub-shape of one revision of a model;
// an id of an earlier revision is refused, never applied to the new file.

#pragma once

#include "ocam/document/Document.hpp"

#include <ocam/cad/SubShape.hpp>

#include <optional>
#include <string>
#include <string_view>

namespace ocam::document {

/// The kind of thing a geometry id names.
enum class GeometryKind { Face, Edge, Vertex, Hole };

struct GeometryId {
    std::string model;    ///< The model's name or id, as written.
    std::string revision; ///< The hex digits after '@'.
    GeometryKind kind = GeometryKind::Face;
    int index = 0; ///< 1-based.

    bool operator==(const GeometryId&) const = default;
};

/// How many hex digits of the sha256 an id carries.
inline constexpr std::size_t kRevisionDigits = 6;

/// The revision of a model: the first kRevisionDigits hex digits of its file's sha256.
std::string modelRevision(const ModelEntry& model);

/// How ids name a model: its name when no other model has it and it has no '@' or ':' in it,
/// otherwise its id.
std::string modelRefName(const Project& project, const ModelEntry& model);

/// The id of a sub-shape (or a hole, by its first wall face) of a model of the project.
std::string geometryId(const Project& project, const ModelEntry& model, GeometryKind kind,
                       int index);

/// Splits an id into its parts, or nullopt when it is not one.
std::optional<GeometryId> parseGeometryId(std::string_view text);

/// A model by id or by its unique name, or nullptr. `ambiguous` is set when several models
/// have that name.
const ModelEntry* findModelByRef(const Project& project, std::string_view ref,
                                 bool* ambiguous = nullptr);

/// A geometry id checked against the document: the model exists, the id's revision is the
/// model's file now, and the index is in range.
struct ResolvedGeometry {
    const ModelEntry* model = nullptr;
    GeometryKind kind = GeometryKind::Face;
    int index = 0;
};

/// Resolves an id. Throws commands::CommandError(InvalidArgument) for a malformed id, an unknown
/// model, an index out of range, and an id of another revision ("stale id ...: query again"),
/// naming `command` and the argument `path`.
ResolvedGeometry resolveGeometryId(const Document& doc, std::string_view id,
                                   std::string_view command, std::string_view path);

} // namespace ocam::document
