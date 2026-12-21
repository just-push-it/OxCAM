# SPDX-FileCopyrightText: OxCAM contributors
# SPDX-License-Identifier: GPL-3.0-or-later

# Allowed direct dependencies between OxCAM libraries (see docs/adr/0001-architecture.md).
# ocam_add_library() rejects any internal dependency that is not listed here, so the layering
# is checked on every configure, locally and in CI.
#
# To add an edge, update this file in the same PR and explain why in the PR description.

set(OCAM_MODULES
    foundation geom2d sketch geom3d cad tooling toolpath strategies machine sim post document view agent)

set(OCAM_ALLOWED_DEPS_foundation "")
set(OCAM_ALLOWED_DEPS_geom2d     foundation)
# The boundary sketches' constraint solver (ADR-0011): it knows nothing of documents.
set(OCAM_ALLOWED_DEPS_sketch     foundation)
set(OCAM_ALLOWED_DEPS_geom3d     foundation)
set(OCAM_ALLOWED_DEPS_cad        foundation geom2d geom3d)
set(OCAM_ALLOWED_DEPS_tooling    foundation geom2d)
set(OCAM_ALLOWED_DEPS_toolpath   foundation geom2d geom3d tooling)
set(OCAM_ALLOWED_DEPS_strategies foundation geom2d geom3d tooling toolpath)
set(OCAM_ALLOWED_DEPS_machine    foundation geom3d toolpath)
set(OCAM_ALLOWED_DEPS_sim        foundation geom2d geom3d tooling toolpath machine)
set(OCAM_ALLOWED_DEPS_post       foundation toolpath machine)
set(OCAM_ALLOWED_DEPS_document
    foundation geom2d sketch geom3d cad tooling toolpath strategies machine sim post)
# The 3D scene of a project (ADR-0010 section 5): the GUI shows it, `render` draws it offscreen.
set(OCAM_ALLOWED_DEPS_view
    foundation geom2d sketch geom3d cad tooling toolpath machine sim document)
# What agents use (ADR-0010): oxcam-cli's reports, the MCP server (oxcam-cli and the GUI serve
# it) and the endpoints of running GUIs.
set(OCAM_ALLOWED_DEPS_agent
    foundation geom2d sketch geom3d cad tooling toolpath machine sim post document view)

# External libraries that only specific modules may link.
# OpenCASCADE targets are named TK* (TKernel, TKSTEP, ...).
set(OCAM_OCCT_PATTERN "^(TK[A-Za-z0-9]+|OpenCASCADE::.*)$")
set(OCAM_OCCT_ALLOWED cad view)
# view draws: only OpenCASCADE's visualisation toolkits and the ones they need for shapes. The
# B-rep modelling (import, topology, booleans, picking geometry) stays in cad.
set(OCAM_OCCT_VIEW_TOOLKITS TKernel TKMath TKG3d TKBRep TKService TKV3d TKOpenGl)
# view gets the modelling toolkits through cad, and every OpenCASCADE header is in one include
# directory, so the link list alone does not keep the modelling out of view: the packages of
# the toolkits above are the only OpenCASCADE headers it may include (Package_Class.hxx, or
# gp_*.hxx). cmake/CheckOcctIncludes.cmake checks it, and that no other library includes
# OpenCASCADE (the modulegraph.occt_includes test).
set(OCAM_OCCT_VIEW_PACKAGES
    # TKernel, TKMath
    Standard NCollection TCollection TColStd Message Quantity OSD gp TColgp Bnd Precision
    # TKG3d, TKBRep
    Geom Poly TopoDS TopAbs TopLoc
    # TKService, TKOpenGl
    Aspect Graphic3d Image Font Xw WNT OpenGl
    # TKV3d
    V3d AIS Prs3d PrsDim PrsMgr SelectMgr Select3D StdSelect StdPrs)
set(OCAM_QT_PATTERN "^Qt[56]?::")

# ocam_check_module_deps(<module> <dep>...)
function(ocam_check_module_deps module)
    if(NOT module IN_LIST OCAM_MODULES)
        message(FATAL_ERROR "ModuleGraph: '${module}' is not a registered module. "
                            "Add it to OCAM_MODULES in cmake/ModuleGraph.cmake.")
    endif()

    foreach(dep IN LISTS ARGN)
        if(dep MATCHES "^ocam::(.+)$")
            set(name ${CMAKE_MATCH_1})
            if(NOT name IN_LIST OCAM_ALLOWED_DEPS_${module})
                message(FATAL_ERROR "ModuleGraph: '${module}' may not depend on '${name}'. "
                                    "Allowed: [${OCAM_ALLOWED_DEPS_${module}}]")
            endif()
        elseif(dep MATCHES "${OCAM_OCCT_PATTERN}")
            if(NOT module IN_LIST OCAM_OCCT_ALLOWED)
                message(FATAL_ERROR "ModuleGraph: OpenCASCADE (${dep}) may only be linked by "
                                    "[${OCAM_OCCT_ALLOWED}], not '${module}'.")
            endif()
            if(module STREQUAL "view" AND NOT dep IN_LIST OCAM_OCCT_VIEW_TOOLKITS)
                message(FATAL_ERROR "ModuleGraph: view may link only OpenCASCADE's visualisation "
                                    "toolkits [${OCAM_OCCT_VIEW_TOOLKITS}], not ${dep}.")
            endif()
        elseif(dep MATCHES "${OCAM_QT_PATTERN}")
            message(FATAL_ERROR "ModuleGraph: Qt (${dep}) may only be linked by apps/opencam-gui, "
                                "not library '${module}'.")
        endif()
    endforeach()
endfunction()
