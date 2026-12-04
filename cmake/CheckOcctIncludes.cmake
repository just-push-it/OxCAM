# SPDX-FileCopyrightText: OxCAM contributors
# SPDX-License-Identifier: GPL-3.0-or-later
#
# OpenCASCADE in the libraries' sources (ADR-0001, cmake/ModuleGraph.cmake): only cad and view
# include it, and view only the visualisation packages (OCAM_OCCT_VIEW_PACKAGES). The link list
# cannot tell, since every OpenCASCADE header is in one include directory.
#
#   cmake -DLIBS_DIR=<libs> -P cmake/CheckOcctIncludes.cmake

cmake_minimum_required(VERSION 3.25)

if(NOT LIBS_DIR)
    message(FATAL_ERROR "CheckOcctIncludes: pass -DLIBS_DIR=<the libs directory>")
endif()
include(${CMAKE_CURRENT_LIST_DIR}/ModuleGraph.cmake)

file(GLOB_RECURSE sources LIST_DIRECTORIES false RELATIVE "${LIBS_DIR}"
     "${LIBS_DIR}/*.cpp" "${LIBS_DIR}/*.hpp" "${LIBS_DIR}/*.h")
set(problems "")
set(checked 0)
foreach(source IN LISTS sources)
    string(REGEX MATCH "^[^/]+" module "${source}")
    # <header> and "header" alike: a quoted include finds OpenCASCADE's headers too.
    file(STRINGS "${LIBS_DIR}/${source}" includes REGEX "^[ \t]*#[ \t]*include[ \t]*[<\"]")
    foreach(line IN LISTS includes)
        string(REGEX MATCH "[<\"]([^>\"]+)[>\"]" _ "${line}")
        set(header "${CMAKE_MATCH_1}")
        if(header MATCHES "^ocam/cad/occt/")
            # The shape behind a model: OpenCASCADE too.
            if(NOT module IN_LIST OCAM_OCCT_ALLOWED)
                string(APPEND problems "\n  ${source}: ${header} (OpenCASCADE outside "
                       "[${OCAM_OCCT_ALLOWED}])")
            endif()
            continue()
        endif()
        if(NOT header MATCHES "^([A-Za-z0-9]+)(_[A-Za-z0-9_]*)?\\.hxx$")
            continue()
        endif()
        set(package "${CMAKE_MATCH_1}")
        math(EXPR checked "${checked} + 1")
        if(NOT module IN_LIST OCAM_OCCT_ALLOWED)
            string(APPEND problems "\n  ${source}: ${header} (OpenCASCADE outside "
                   "[${OCAM_OCCT_ALLOWED}])")
        elseif(module STREQUAL "view" AND NOT package IN_LIST OCAM_OCCT_VIEW_PACKAGES)
            string(APPEND problems "\n  ${source}: ${header} (view includes only the "
                   "visualisation packages: OCAM_OCCT_VIEW_PACKAGES in cmake/ModuleGraph.cmake)")
        endif()
    endforeach()
endforeach()
if(problems)
    message(FATAL_ERROR "ModuleGraph: OpenCASCADE included where it may not be:${problems}")
endif()
if(checked EQUAL 0)
    message(FATAL_ERROR "CheckOcctIncludes: no OpenCASCADE include found in ${LIBS_DIR}")
endif()
message(STATUS "OpenCASCADE includes: ${checked} checked, all allowed")
