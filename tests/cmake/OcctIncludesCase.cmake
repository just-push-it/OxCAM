# SPDX-FileCopyrightText: OxCAM contributors
# SPDX-License-Identifier: GPL-3.0-or-later
#
# cmake/CheckOcctIncludes.cmake must reject an OpenCASCADE include where it may not be: a small
# libs tree with one such include (CASE), checked like the real one.
#
#   cmake -DSOURCE_DIR=<repo> -DWORK_DIR=<dir> -DCASE=<case> -P OcctIncludesCase.cmake

cmake_minimum_required(VERSION 3.25)

file(REMOVE_RECURSE "${WORK_DIR}")
file(WRITE "${WORK_DIR}/libs/cad/src/Model.cpp" "#include <BRepAlgoAPI_Cut.hxx>\n")
file(WRITE "${WORK_DIR}/libs/view/src/Scene.cpp" "#include <AIS_Shape.hxx>\n")
if(CASE STREQUAL "occt_include_outside_cad")
    file(WRITE "${WORK_DIR}/libs/sim/src/Stock.cpp" "#include <gp_Pnt.hxx>\n")
elseif(CASE STREQUAL "shape_access_outside_cad")
    file(WRITE "${WORK_DIR}/libs/document/src/Doc.cpp"
         "#include <ocam/cad/occt/ShapeAccess.hpp>\n")
elseif(CASE STREQUAL "occt_modelling_include_in_view")
    file(WRITE "${WORK_DIR}/libs/view/src/Render.cpp" "  #include <BRepAlgoAPI_Cut.hxx>\n")
elseif(CASE STREQUAL "quoted_occt_include_outside_cad")
    file(WRITE "${WORK_DIR}/libs/sim/src/Stock.cpp" "#include \"BRepAlgoAPI_Cut.hxx\"\n")
else()
    message(FATAL_ERROR "unknown CASE '${CASE}'")
endif()
set(LIBS_DIR "${WORK_DIR}/libs")
include("${SOURCE_DIR}/cmake/CheckOcctIncludes.cmake")
