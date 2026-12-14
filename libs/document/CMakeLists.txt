# SPDX-FileCopyrightText: OxCAM contributors
# SPDX-License-Identifier: GPL-3.0-or-later

find_package(miniz CONFIG REQUIRED)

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
        src/Simulate.cpp
        src/Sketch.cpp
        src/SimulationCache.cpp
        src/Snippets.cpp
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
        miniz::miniz)

ocam_embed_text(ocam_document snippetOptionalStopCheck
                ${PROJECT_SOURCE_DIR}/data/snippets/optional-stop-check.json)
ocam_embed_text(ocam_document snippetDwellMilliseconds
                ${PROJECT_SOURCE_DIR}/data/snippets/dwell-milliseconds.json)
ocam_embed_text(ocam_document snippetChipConveyorOn
                ${PROJECT_SOURCE_DIR}/data/snippets/chip-conveyor-on.json)
ocam_embed_text(ocam_document snippetChipConveyorOff
                ${PROJECT_SOURCE_DIR}/data/snippets/chip-conveyor-off.json)
ocam_embed_text(ocam_document projectSchemaV3 ${PROJECT_SOURCE_DIR}/schemas/project.v3.schema.json)
ocam_embed_text(ocam_document fittingSchemaV2 ${PROJECT_SOURCE_DIR}/schemas/fitting.v2.schema.json)
ocam_embed_text(ocam_document fittingRadialBlock ${PROJECT_SOURCE_DIR}/data/fittings/radial-block.step)
ocam_embed_text(ocam_document fittingAxialBlock ${PROJECT_SOURCE_DIR}/data/fittings/axial-block.step)
ocam_embed_text(ocam_document fittingLiveCentre ${PROJECT_SOURCE_DIR}/data/fittings/live-centre.step)
ocam_embed_text(ocam_document workholdingSchemaV4
    ${PROJECT_SOURCE_DIR}/schemas/workholding.v4.schema.json)
