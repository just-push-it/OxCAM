# SPDX-FileCopyrightText: OxCAM contributors
# SPDX-License-Identifier: GPL-3.0-or-later

# The 3D scene of a project (ADR-0010 section 5): the GUI shows it in its window, render() draws
# it offscreen to PNG. OpenCASCADE's visualisation toolkits only (cmake/ModuleGraph.cmake).

find_package(miniz CONFIG REQUIRED)

ocam_add_library(view
    SOURCES
        src/Colors.cpp
        src/ProjectScene.cpp
        src/Render.cpp
        src/Scene.cpp
        src/SimPrs.cpp
        src/SimulationFrame.cpp
        src/ToolpathPrs.cpp
    PUBLIC_DEPS
        ocam::foundation
        ocam::geom2d
        ocam::geom3d
        ocam::cad
        ocam::tooling
        ocam::toolpath
        ocam::machine
        ocam::sim
        ocam::document
        TKernel
        TKMath
        TKG3d
        TKBRep
        TKService
        TKV3d
    PRIVATE_DEPS
        TKOpenGl
        miniz::miniz)
