// SPDX-FileCopyrightText: OxCAM contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#include "ocam/document/GeometryIds.hpp"

#include "ocam/document/Commands.hpp"

#include <fmt/format.h>

#include <algorithm>
#include <charconv>

namespace ocam::document {

namespace {

char kindLetter(GeometryKind kind) {
    switch (kind) {
    case GeometryKind::Face:
        return 'f';
    case GeometryKind::Edge:
        return 'e';
    case GeometryKind::Vertex:
        return 'v';
    case GeometryKind::Hole:
        return 'h';
    }
    return 'f';
}

bool isHex(std::string_view text) {
    return !text.empty() && std::all_of(text.begin(), text.end(), [](char c) {
        return (c >= '0' && c <= '9') || (c >= 'a' && c <= 'f');
    });
}

[[noreturn]] void refuse(std::string_view command, std::string_view path,
                         const std::string& message) {
    throw commands::CommandError(ErrorCode::InvalidArgument, std::string(command),
                                 std::string(path), message);
}

} // namespace

std::string modelRevision(const ModelEntry& model) {
    return model.sha256.substr(0, std::min(kRevisionDigits, model.sha256.size()));
}

std::string modelRefName(const Project& project, const ModelEntry& model) {
    const bool clean = !model.name.empty() && model.name.find_first_of("@:") == std::string::npos &&
                       !Uuid::parse(model.name);
    const auto sameName = std::count_if(project.models.begin(), project.models.end(),
                                        [&](const ModelEntry& m) { return m.name == model.name; });
    return clean && sameName == 1 ? model.name : model.id.toString();
}

std::string geometryId(const Project& project, const ModelEntry& model, GeometryKind kind,
                       int index) {
    return fmt::format("{}@{}:{}{}", modelRefName(project, model), modelRevision(model),
                       kindLetter(kind), index);
}

std::optional<GeometryId> parseGeometryId(std::string_view text) {
    const auto colon = text.rfind(':');
    if (colon == std::string_view::npos || colon + 2 > text.size()) {
        return std::nullopt;
    }
    const std::string_view head = text.substr(0, colon);
    const std::string_view tail = text.substr(colon + 1);
    const auto at = head.rfind('@');
    if (at == std::string_view::npos || at == 0) {
        return std::nullopt;
    }
    GeometryId id;
    id.model = std::string(head.substr(0, at));
    id.revision = std::string(head.substr(at + 1));
    if (!isHex(id.revision)) {
        return std::nullopt;
    }
    switch (tail.front()) {
    case 'f':
        id.kind = GeometryKind::Face;
        break;
    case 'e':
        id.kind = GeometryKind::Edge;
        break;
    case 'v':
        id.kind = GeometryKind::Vertex;
        break;
    case 'h':
        id.kind = GeometryKind::Hole;
        break;
    default:
        return std::nullopt;
    }
    const std::string_view digits = tail.substr(1);
    const auto [end, ec] = std::from_chars(digits.data(), digits.data() + digits.size(), id.index);
    if (ec != std::errc() || end != digits.data() + digits.size() || id.index < 1) {
        return std::nullopt;
    }
    return id;
}

const ModelEntry* findModelByRef(const Project& project, std::string_view ref, bool* ambiguous) {
    if (ambiguous) {
        *ambiguous = false;
    }
    if (const auto uuid = Uuid::parse(ref)) {
        if (const ModelEntry* byId = project.findModel(*uuid)) {
            return byId;
        }
    }
    const ModelEntry* found = nullptr;
    for (const ModelEntry& m : project.models) {
        if (m.name != ref) {
            continue;
        }
        if (found) {
            if (ambiguous) {
                *ambiguous = true;
            }
            return nullptr;
        }
        found = &m;
    }
    return found;
}

ResolvedGeometry resolveGeometryId(const Document& doc, std::string_view id,
                                   std::string_view command, std::string_view path) {
    const auto parsed = parseGeometryId(id);
    if (!parsed) {
        refuse(command, path,
               fmt::format("'{}' is not a geometry id (expected <model>@<rev>:f12, e12, v12 "
                           "or h12)",
                           id));
    }
    bool ambiguous = false;
    const ModelEntry* model = findModelByRef(doc.project(), parsed->model, &ambiguous);
    if (!model) {
        refuse(command, path,
               ambiguous
                   ? fmt::format("several models are named '{}': use the model's id", parsed->model)
                   : fmt::format("no model '{}' in the project", parsed->model));
    }
    const std::string revision = modelRevision(*model);
    if (parsed->revision != revision) {
        refuse(command, path,
               fmt::format("stale id {}: {} is now revision {}, query again", id, parsed->model,
                           revision));
    }
    const cad::Model* loaded = doc.model(model->id);
    if (!loaded) {
        throw commands::CommandError(ErrorCode::Unsupported, std::string(command),
                                     std::string(path),
                                     fmt::format("the model '{}' is not loaded", model->name));
    }
    const cad::SubShapeType type = parsed->kind == GeometryKind::Edge ? cad::SubShapeType::Edge
                                   : parsed->kind == GeometryKind::Vertex
                                       ? cad::SubShapeType::Vertex
                                       : cad::SubShapeType::Face;
    const int count = cad::subShapeCount(*loaded, type);
    if (parsed->index > count) {
        refuse(command, path,
               fmt::format("{}: {} has {} {}", id, parsed->model, count,
                           type == cad::SubShapeType::Face   ? "faces"
                           : type == cad::SubShapeType::Edge ? "edges"
                                                             : "vertices"));
    }
    return {model, parsed->kind, parsed->index};
}

} // namespace ocam::document
