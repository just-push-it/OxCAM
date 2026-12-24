// SPDX-FileCopyrightText: OxCAM contributors
// SPDX-License-Identifier: GPL-3.0-or-later
//
// project.json <-> Project, and the .ocam archive container:
//   project.json             the Project (format "oxcam.project")
//   models/<sha256>.step     embedded model files, named by content hash (parts, fixtures and
//                            the bodies of the workholding templates)
//   machines/<sha256>.step   STEP files of the project machines' model parts (DL-0037)
//   machines/<sha256>.stl    meshes of the machines' parts that have no STEP file
//   cache/toolpaths.json     generated toolpaths (ToolpathCache); optional, never required
// Other entries are ignored when reading.

#pragma once

#include "ocam/document/Project.hpp"

#include <map>
#include <string>
#include <string_view>

namespace ocam::document {

inline constexpr int kProjectVersion = 12;
const FormatSpec& projectFormat();
const SchemaValidator& projectSchema();

Json toJson(const Project& project);

/// A definition of the project schema ("setup", "stock", ...) as a schema of its own (for one
/// object of a project, as the commands take it).
Json projectSchemaDefinition(std::string_view name);
/// One setup as project.json holds it, and back (its operations included). setupFromJson
/// throws what parsing a project file throws for it (nlohmann exceptions, Error).
Json setupToJson(const Setup& setup);
Setup setupFromJson(const Json& json);
/// One operation as project.json holds it, and back. Written, "multiple_step_downs" is there
/// even while unset (off), and 3D finishing's "boundary" while unset (none); operationFromJson
/// leaves them as written.
Json operationToJson(const Operation& op);
Operation operationFromJson(const Json& json);
/// A pattern folder's pattern as project.json holds it (picked shapes as references), and back
/// (DL-0121). patternFromJson throws what parsing a project file throws for it.
Json patternToJson(const OperationPattern& pattern);
OperationPattern patternFromJson(const Json& json);
/// A face, edge or vertex reference as project.json holds it, and back (DL-0005).
Json shapeRefToJson(const ShapeRef& ref);
ShapeRef shapeRefFromJson(const Json& json);
/// One boundary sketch as project.json holds it, and back (DL-0105).
Json sketchToJson(const Sketch& sketch);
Sketch sketchFromJson(const Json& json);
/// Migrates, validates (project and embedded tool library schemas) and converts.
/// Throws ocam::Error (Parse / Unsupported). `notes`, when given, gets what reading an older
/// file changed that the user should check, one sentence each (an operation that now cuts
/// otherwise, say): said once, as the file is opened. `earlierZRanges`, when given, gets the
/// turning operations whose Z range an older file limited (earlierZBack).
Project projectFromJson(Json doc, std::string_view sourceName = "project.json",
                        std::vector<std::string>* notes = nullptr,
                        std::vector<Uuid>* earlierZRanges = nullptr);

struct ArchiveContents {
    std::string projectJson;
    std::map<std::string, std::string> models; ///< sha256 -> STEP file bytes
    /// Machine part files: "<sha256>.step" or "<sha256>.stl" -> bytes (machine::partFileName).
    std::map<std::string, std::string> machineFiles;
    std::string toolpathCache; ///< cache/toolpaths.json; empty = none
};

/// Builds the zip archive bytes.
std::string writeArchive(const ArchiveContents& contents);

/// Reads archive bytes. Verifies that each model's and machine part file's content matches its
/// hash.
/// Throws Error(Parse) for corrupt or incomplete archives.
ArchiveContents readArchive(std::string_view bytes, std::string_view sourceName);

} // namespace ocam::document
