# SPDX-FileCopyrightText: OxCAM contributors
# SPDX-License-Identifier: GPL-3.0-or-later
#
# `oxcam-cli render` (ADR-0010 section 5): a PNG of a project without a window, not blank, in
# the views, sizes and contents asked for; refusals name the argument. Where the computer has no
# display or OpenGL, render must say so as a structured error, and the test is skipped.
#   cmake -DLAUNCHER=<oxcam-capped-run> -DCLI=<oxcam-cli> -DPNG_CHECK=<oxcam-png-check>
#         -DPROJECT=<sample_project.ocam> -DOPERATION=<an operation of it> -DWORK_DIR=<dir>
#         [-DGUI_TEST=<oxcam-gui-test>] -P Render.cmake
# With GUI_TEST, the render is also compared with the GUI's screenshot of the same project.

cmake_minimum_required(VERSION 3.25)

file(MAKE_DIRECTORY "${WORK_DIR}")

# Runs oxcam-cli --json render PROJECT <args>: `out` gets stdout, `code` the exit code.
function(render out code)
    execute_process(COMMAND "${LAUNCHER}" "${CLI}" --json render "${PROJECT}" ${ARGN}
        OUTPUT_VARIABLE output
        ERROR_VARIABLE errors
        RESULT_VARIABLE result)
    set(${out} "${output}" PARENT_SCOPE)
    set(${code} "${result}" PARENT_SCOPE)
endfunction()

# The PNG's size, colours and drawn fraction (oxcam-png-check) as variables <prefix>_*.
function(check_png prefix file)
    execute_process(COMMAND "${PNG_CHECK}" "${file}" ${ARGN}
        OUTPUT_VARIABLE output
        ERROR_VARIABLE errors
        RESULT_VARIABLE result)
    if(NOT result EQUAL 0)
        message(FATAL_ERROR "${file} does not read as a PNG: ${errors}")
    endif()
    string(REGEX MATCH "size: ([0-9]+) x ([0-9]+)" _ "${output}")
    set(${prefix}_width "${CMAKE_MATCH_1}" PARENT_SCOPE)
    set(${prefix}_height "${CMAKE_MATCH_2}" PARENT_SCOPE)
    string(REGEX MATCH "colours: ([0-9]+)" _ "${output}")
    set(${prefix}_colours "${CMAKE_MATCH_1}" PARENT_SCOPE)
    string(REGEX MATCH "drawn: 0\.([0-9][0-9])" _ "${output}")
    set(${prefix}_drawn "${CMAKE_MATCH_1}" PARENT_SCOPE) # in percent
    string(REGEX MATCH "difference: ([0-9]+)\." _ "${output}")
    set(${prefix}_difference "${CMAKE_MATCH_1}" PARENT_SCOPE)
    set(${prefix}_text "${output}" PARENT_SCOPE)
endfunction()

# Not blank: a picture of the scene, not of the background alone.
function(expect_drawn file what)
    check_png(png "${file}")
    if(png_colours LESS 100 OR png_drawn LESS 5)
        message(FATAL_ERROR "${what}: the picture looks blank:\n${png_text}")
    endif()
endfunction()

set(png "${WORK_DIR}/render.png")
file(REMOVE "${png}")
render(output code -o "${png}")
if(code EQUAL 2 AND output MATCHES "\"code\": \"(NoDisplay|NoOpenGL|Unsupported)\"")
    # Said by name, as a structured error, and nothing written.
    string(JSON message GET "${output}" error message)
    if(EXISTS "${png}")
        message(FATAL_ERROR "render refused, yet wrote ${png}")
    endif()
    message(STATUS "render skipped: ${CMAKE_MATCH_1}: ${message}")
    return()
endif()
if(NOT code EQUAL 0)
    message(FATAL_ERROR "render exited with ${code}:\n${output}")
endif()
string(JSON width GET "${output}" result width)
string(JSON height GET "${output}" result height)
if(NOT width EQUAL 1200 OR NOT height EQUAL 800)
    message(FATAL_ERROR "the default size is 1200 x 800, not ${width} x ${height}")
endif()
check_png(default "${png}")
if(NOT default_width EQUAL 1200 OR NOT default_height EQUAL 800)
    message(FATAL_ERROR "the PNG is ${default_width} x ${default_height}:\n${default_text}")
endif()
expect_drawn("${png}" "the default render")

# Another view and size, with the toolpaths alone (lines, drawn the same wherever OpenGL runs).
render(output code -o "${WORK_DIR}/top.png" --view top --width 320 --height 200 --no-part
       --no-stock)
if(NOT code EQUAL 0)
    message(FATAL_ERROR "render --view top exited with ${code}:\n${output}")
endif()
check_png(top "${WORK_DIR}/top.png")
if(NOT top_width EQUAL 320 OR NOT top_height EQUAL 200)
    message(FATAL_ERROR "--width 320 --height 200 made ${top_width} x ${top_height}")
endif()
expect_drawn("${WORK_DIR}/top.png" "the top view of the toolpaths")

# The simulated stock part-way through an operation, with the tool.
render(output code -o "${WORK_DIR}/simulation.png" --sim-operation "${OPERATION}" --sim-move 10
       --toolpaths none)
if(NOT code EQUAL 0)
    message(FATAL_ERROR "render --sim-operation exited with ${code}:\n${output}")
endif()
expect_drawn("${WORK_DIR}/simulation.png" "the simulated stock")

# Refusals name what is wrong and write nothing.
render(output code -o "${WORK_DIR}/refused.png" --view sideways)
if(NOT code EQUAL 2 OR NOT output MATCHES "\"code\": \"InvalidArgument\"" OR
   NOT output MATCHES "view must be" OR EXISTS "${WORK_DIR}/refused.png")
    message(FATAL_ERROR "--view sideways was not refused as it should be (${code}):\n${output}")
endif()
render(output code -o "${WORK_DIR}/refused.png" --sim-operation "No such operation")
if(NOT code EQUAL 2 OR NOT output MATCHES "simulation.operation: setup .* has no operation")
    message(FATAL_ERROR "an unknown operation was not refused as it should be (${code}):\n"
                        "${output}")
endif()
render(output code -o "${WORK_DIR}/refused.png" --sim-move 3)
if(NOT code EQUAL 2 OR NOT output MATCHES "go with --sim-operation")
    message(FATAL_ERROR "--sim-move alone was not refused (${code}):\n${output}")
endif()

if(DEFINED GUI_TEST)
    # The same scene as the GUI's 3D view: its screenshot, then a render of its size.
    set(gui "${WORK_DIR}/gui.png")
    execute_process(COMMAND "${GUI_TEST}" --quiet-windows --smoke-test "${PROJECT}"
                            --screenshot "${gui}"
        OUTPUT_VARIABLE output
        ERROR_VARIABLE errors
        RESULT_VARIABLE result)
    if(NOT result EQUAL 0 OR NOT EXISTS "${gui}")
        message(FATAL_ERROR "oxcam-gui-test --screenshot failed (${result}):\n${output}\n${errors}")
    endif()
    check_png(screen "${gui}")
    render(output code -o "${WORK_DIR}/as-gui.png" --width ${screen_width}
           --height ${screen_height})
    if(NOT code EQUAL 0)
        message(FATAL_ERROR "render at the GUI's size exited with ${code}:\n${output}")
    endif()
    # The view cube in the lower left corner is the window's, not the scene's.
    check_png(compared "${WORK_DIR}/as-gui.png" --compare "${gui}" --ignore-lower-left 200)
    if(compared_difference STREQUAL "" OR compared_difference GREATER_EQUAL 1)
        message(FATAL_ERROR "the render differs from the GUI's screenshot:\n${compared_text}")
    endif()
    message(STATUS "render against the GUI's screenshot: ${compared_text}")
endif()

message(STATUS "render: checked")
