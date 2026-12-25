# SPDX-FileCopyrightText: OxCAM contributors
# SPDX-License-Identifier: GPL-3.0-or-later

find_package(miniz CONFIG REQUIRED)
find_package(TBB CONFIG REQUIRED)

ocam_add_library(document
    SOURCES
        src/BreakEdges.cpp
        src/Change.cpp
        src/Commands.cpp
        src/Document.cpp
        src/DovetailBlank.cpp
        src/FixtureHits.cpp
        src/Folders.cpp
        src/Patterns.cpp
        src/Formulas.cpp
        src/Generate.cpp
        src/GeometryIds.cpp
        src/HoleSelection.cpp
        src/InputKeys.cpp
        src/Inspection.cpp
        src/LatheFitting.cpp
        src/LatheMachine.cpp
        src/LibraryEdits.cpp
        src/MachineImport.cpp
        src/ModelPlacement.cpp
        src/PostSetup.cpp
        src/Probing.cpp
        src/Project.cpp
        src/ProjectLock.cpp
        src/ProjectIo.cpp
        src/Queries.cpp
        src/Edits.cpp
        src/ItemEdits.cpp
        src/ResizedModel.cpp
        src/Resolve.cpp
        src/SetupSheet.cpp
        src/Simulate.cpp
        src/Sketch.cpp
        src/SimulationCache.cpp
        src/Snippets.cpp
        src/SoftJawSolids.cpp
        src/SoftJaws.cpp
        src/StepBodies.cpp
        src/Stock.cpp
        src/ToolpathCache.cpp
        src/Wcs.cpp
        src/Workholding.cpp
    PUBLIC_DEPS
        ocam::foundation
        ocam::geom2d
        ocam::sketch
        ocam::geom3d
        ocam::cad
        ocam::tooling
        ocam::toolpath
        ocam::machine
        ocam::post
        ocam::sim
    PRIVATE_DEPS
        ocam::strategies
        miniz::miniz
        TBB::tbb)

ocam_embed_text(ocam_document projectSchemaV13 ${PROJECT_SOURCE_DIR}/schemas/project.v13.schema.json)
ocam_embed_text(ocam_document fittingSchemaV3 ${PROJECT_SOURCE_DIR}/schemas/fitting.v3.schema.json)
ocam_embed_text(ocam_document workholdingSchemaV7
    ${PROJECT_SOURCE_DIR}/schemas/workholding.v7.schema.json)
