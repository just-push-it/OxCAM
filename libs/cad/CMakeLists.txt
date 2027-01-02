# SPDX-FileCopyrightText: OxCAM contributors
# SPDX-License-Identifier: GPL-3.0-or-later

# OpenCASCADE toolkits used by libs/cad. ocam/cad/occt/ShapeAccess.hpp hands out the shape
# (TopoDS, in TKBRep): view draws and picks it, the GUI and test tools may use it too. Code that
# runs modelling algorithms on it links OCAM_OCCT_MODELING_LIBS itself; libs/view may not
# (cmake/ModuleGraph.cmake).
set(OCAM_OCCT_MODELING_LIBS
    TKernel TKMath TKG2d TKG3d TKGeomBase TKGeomAlgo TKBRep TKTopAlgo TKPrim TKBO TKShHealing
    TKMesh TKXSBase TKDESTEP TKCDF TKLCAF TKCAF TKXCAF
    CACHE INTERNAL "OpenCASCADE modeling toolkits")

ocam_add_library(cad
    SOURCES
        src/Assembly.cpp
        src/Bounds.cpp
        src/Chain.cpp
        src/Datum.cpp
        src/EdgeFaces.cpp
        src/EdgePath.cpp
        src/Features.cpp
        src/FloorRim.cpp
        src/MeshShape.cpp
        src/Model.cpp
        src/Primitives.cpp
        src/Revolve.cpp
        src/Ruled.cpp
        src/Section.cpp
        src/StepRead.cpp
        src/StepStyles.cpp
        src/SubShape.cpp
        src/Tessellation.cpp
    PUBLIC_DEPS
        ocam::foundation
        ocam::geom2d
        ocam::geom3d
    PRIVATE_DEPS
        ${OCAM_OCCT_MODELING_LIBS})
