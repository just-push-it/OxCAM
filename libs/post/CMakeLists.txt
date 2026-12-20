# SPDX-FileCopyrightText: OxCAM contributors
# SPDX-License-Identifier: GPL-3.0-or-later

# QuickJS-ng runs the JavaScript posts (ADR-0006, DL-0039) and setup sheet generators (ADR-0012).
# Linked privately: no QuickJS type appears in the public headers.
find_package(qjs CONFIG REQUIRED)

ocam_add_library(post
    SOURCES
        src/Backplot.cpp
        src/Engine.cpp
        src/Lower.cpp
        src/NcJson.cpp
        src/OutputLibrary.cpp
        src/PostFolder.cpp
        src/Sandbox.cpp
        src/SheetGenerator.cpp
    PUBLIC_DEPS
        ocam::foundation
        ocam::toolpath
        ocam::machine
    PRIVATE_DEPS
        qjs)

ocam_embed_text(ocam_post postManifestSchemaV1 ${PROJECT_SOURCE_DIR}/schemas/post-manifest.v1.schema.json)
# Setup sheet generators (ADR-0012) run in the same sandbox.
ocam_embed_text(ocam_post sheetManifestSchemaV1 ${PROJECT_SOURCE_DIR}/schemas/sheet-manifest.v1.schema.json)
# oxcam:fanuc, part of the engine: the API the posts build on, and the back-plot dialects they
# start from. The built-in posts are read from <data>/posts at run time (#261).
ocam_embed_text(ocam_post fanucModule ${CMAKE_CURRENT_SOURCE_DIR}/js/fanuc.js)
