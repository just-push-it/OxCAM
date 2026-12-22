# SPDX-FileCopyrightText: OxCAM contributors
# SPDX-License-Identifier: GPL-3.0-or-later
#
# A part and a stock that have no mesh yet are drawn solid, not as lines (#517): the viewer has to
# mesh them itself, with the mesher OpenCASCADE registers. As lines they cover 2% of the picture (13%
# in the GUI, with its toolpaths and view cube), solid over 40%. PROJECT has not been simulated.
#   cmake -DLAUNCHER=<oxcam-capped-run> -DCLI=<oxcam-cli> -DPNG_CHECK=<oxcam-png-check>
#         -DPROJECT=<project.ocam> -DWORK_DIR=<dir> [-DGUI_TEST=<oxcam-gui-test>]
#         [-DREQUIRED=ON] -P RenderSolid.cmake
# With GUI_TEST, the GUI's 3D view is checked instead of oxcam-cli render.

cmake_minimum_required(VERSION 3.25)

file(MAKE_DIRECTORY "${WORK_DIR}")

# Requires the picture to be filled by what it shows, not outlined.
function(expect_solid file what)
    execute_process(COMMAND "${PNG_CHECK}" "${file}"
        OUTPUT_VARIABLE output
        ERROR_VARIABLE errors
        RESULT_VARIABLE result)
    if(NOT result EQUAL 0 OR NOT output MATCHES "drawn: ([0-9]+\\.[0-9]+)%")
        message(FATAL_ERROR "${file} does not read as a PNG: ${output}${errors}")
    endif()
    set(drawn "${CMAKE_MATCH_1}")
    if(drawn LESS 30)
        message(FATAL_ERROR "${what} is drawn as lines, not solid: it covers ${drawn}% of ${file}")
    endif()
    message(STATUS "${what} covers ${drawn}% of the picture")
endfunction()

if(DEFINED GUI_TEST)
    set(png "${WORK_DIR}/gui.png")
    file(REMOVE "${png}") # not one an earlier run left
    execute_process(COMMAND "${GUI_TEST}" --quiet-windows --smoke-test "${PROJECT}"
                            --screenshot "${png}"
        OUTPUT_VARIABLE output
        ERROR_VARIABLE errors
        RESULT_VARIABLE result)
    if(NOT result EQUAL 0 OR NOT EXISTS "${png}")
        message(FATAL_ERROR "oxcam-gui-test --screenshot failed (${result}):\n${output}\n${errors}")
    endif()
    expect_solid("${png}" "the project in the GUI's 3D view")
    message(STATUS "solid: checked")
    return()
endif()

foreach(shown part stock)
    if(shown STREQUAL "part")
        set(others --no-stock --no-fixtures)
    else()
        set(others --no-part --no-fixtures)
    endif()
    set(png "${WORK_DIR}/${shown}.png")
    file(REMOVE "${png}")
    execute_process(COMMAND "${LAUNCHER}" "${CLI}" --json render "${PROJECT}" -o "${png}"
                            --toolpaths none ${others}
        OUTPUT_VARIABLE output
        ERROR_VARIABLE errors
        RESULT_VARIABLE result)
    if(result EQUAL 2 AND NOT REQUIRED AND
       output MATCHES "\"code\": \"(NoDisplay|NoOpenGL|Unsupported)\"")
        message(STATUS "render skipped: ${CMAKE_MATCH_1}")
        return()
    endif()
    if(NOT result EQUAL 0)
        message(FATAL_ERROR "render exited with ${result}:\n${output}\n${errors}")
    endif()
    expect_solid("${png}" "the ${shown}")
endforeach()

message(STATUS "solid: checked")
