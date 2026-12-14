# SPDX-FileCopyrightText: OxCAM contributors
# SPDX-License-Identifier: GPL-3.0-or-later
#
# `oxcam-cli render` (ADR-0010 section 5): a PNG of a project without a window, not blank, in
# the views, sizes and contents asked for; refusals name the argument. Where the computer has no
# display or OpenGL, render must say so as a structured error, and the test is skipped (fails
# with REQUIRED, where render must work).
#   cmake -DLAUNCHER=<oxcam-capped-run> -DCLI=<oxcam-cli> -DPNG_CHECK=<oxcam-png-check>
#         -DPROJECT=<sample_project.ocam> -DOPERATION=<an operation of it> -DWORK_DIR=<dir>
#         [-DGUI_TEST=<oxcam-gui-test>] [-DREQUIRED=ON] -P Render.cmake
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

# Renders to WORK_DIR/<name>.png and requires it to succeed; `out` gets the JSON.
function(render_ok out name)
    file(REMOVE "${WORK_DIR}/${name}.png") # not one an earlier run left
    render(output code -o "${WORK_DIR}/${name}.png" ${ARGN})
    if(NOT code EQUAL 0)
        message(FATAL_ERROR "render ${ARGN} exited with ${code}:\n${output}")
    endif()
    set(${out} "${output}" PARENT_SCOPE)
endfunction()

# Requires render <args> to be refused as InvalidArgument with a message matching `pattern`,
# writing nothing.
function(expect_refused pattern)
    set(png "${WORK_DIR}/refused.png")
    file(REMOVE "${png}")
    render(output code -o "${png}" ${ARGN})
    if(NOT code EQUAL 2 OR NOT output MATCHES "\"code\": \"InvalidArgument\"" OR
       NOT output MATCHES "${pattern}" OR EXISTS "${png}")
        message(FATAL_ERROR "render ${ARGN} was not refused with '${pattern}' (${code}):\n"
                            "${output}")
    endif()
endfunction()

# The PNG's size, colours, drawn percent and, with --compare, its difference from another
# (oxcam-png-check) as variables <prefix>_*.
function(check_png prefix file)
    execute_process(COMMAND "${PNG_CHECK}" "${file}" ${ARGN}
        OUTPUT_VARIABLE output
        ERROR_VARIABLE errors
        RESULT_VARIABLE result)
    if(NOT result EQUAL 0)
        message(FATAL_ERROR "${file} does not read as a PNG: ${errors}")
    endif()
    foreach(name width height colours drawn difference differing)
        set(${prefix}_${name} "" PARENT_SCOPE)
    endforeach()
    string(REGEX MATCH "size: ([0-9]+) x ([0-9]+)" _ "${output}")
    set(${prefix}_width "${CMAKE_MATCH_1}" PARENT_SCOPE)
    set(${prefix}_height "${CMAKE_MATCH_2}" PARENT_SCOPE)
    string(REGEX MATCH "colours: ([0-9]+)" _ "${output}")
    set(${prefix}_colours "${CMAKE_MATCH_1}" PARENT_SCOPE)
    string(REGEX MATCH "drawn: ([0-9]+\\.[0-9]+)%" _ "${output}")
    set(${prefix}_drawn "${CMAKE_MATCH_1}" PARENT_SCOPE)
    string(REGEX MATCH "difference: ([0-9]+\\.[0-9]+)" _ "${output}")
    set(${prefix}_difference "${CMAKE_MATCH_1}" PARENT_SCOPE)
    string(REGEX MATCH "differing: ([0-9]+\\.[0-9]+)%" _ "${output}")
    set(${prefix}_differing "${CMAKE_MATCH_1}" PARENT_SCOPE)
    set(${prefix}_text "${output}" PARENT_SCOPE)
endfunction()

# Not blank: a picture of the scene, not of the background alone.
function(expect_drawn file what)
    check_png(png "${file}")
    if(png_drawn STREQUAL "" OR png_colours LESS 100 OR png_drawn LESS 5)
        message(FATAL_ERROR "${what}: the picture looks blank:\n${png_text}")
    endif()
endfunction()

# Requires two pictures of the same size to differ in more than `percent` of their pixels.
function(expect_differ a b percent what)
    check_png(pair "${a}" --compare "${b}")
    if(pair_differing STREQUAL "" OR NOT pair_differing GREATER percent)
        message(FATAL_ERROR "${what}: the pictures are too alike:\n${pair_text}")
    endif()
endfunction()

set(png "${WORK_DIR}/render.png")
file(REMOVE "${png}")
render(output code -o "${png}")
if(code EQUAL 2 AND output MATCHES "\"code\": \"(NoDisplay|NoOpenGL|Unsupported)\"")
    # Said by name, as a structured error, and nothing written.
    set(reason "${CMAKE_MATCH_1}")
    string(JSON message GET "${output}" error message)
    if(EXISTS "${png}")
        message(FATAL_ERROR "render refused, yet wrote ${png}")
    endif()
    if(REQUIRED)
        message(FATAL_ERROR "render must work here, but: ${reason}: ${message}")
    endif()
    message(STATUS "render skipped: ${reason}: ${message}")
    return()
endif()
if(NOT code EQUAL 0)
    message(FATAL_ERROR "render exited with ${code}:\n${output}")
endif()
string(JSON width GET "${output}" result width)
string(JSON height GET "${output}" result height)
string(JSON setup GET "${output}" result setup)
if(NOT width EQUAL 1200 OR NOT height EQUAL 800)
    message(FATAL_ERROR "the default size is 1200 x 800, not ${width} x ${height}")
endif()
check_png(default "${png}")
if(NOT default_width EQUAL 1200 OR NOT default_height EQUAL 800)
    message(FATAL_ERROR "the PNG is ${default_width} x ${default_height}:\n${default_text}")
endif()
expect_drawn("${png}" "the default render")

# Every view, small. The setup by its id gives the same picture as the default (the first).
foreach(view iso top bottom front back left right)
    render_ok(output "view-${view}" --view ${view} --width 160 --height 120)
    expect_drawn("${WORK_DIR}/view-${view}.png" "the ${view} view")
endforeach()
expect_differ("${WORK_DIR}/view-top.png" "${WORK_DIR}/view-front.png" 5 "top and front views")
render_ok(output "view-setup" --view iso --width 160 --height 120 --setup "${setup}")
check_png(same "${WORK_DIR}/view-setup.png" --compare "${WORK_DIR}/view-iso.png")
if(NOT same_differing STREQUAL "0.00")
    message(FATAL_ERROR "--setup <the first setup> changed the picture:\n${same_text}")
endif()

# Another size, with the toolpaths alone (lines, drawn the same wherever OpenGL runs), framed on
# them; one operation's toolpath is another picture than all of them.
render_ok(output "top" --view top --width 320 --height 200 --no-part --no-stock --no-fixtures)
check_png(top "${WORK_DIR}/top.png")
if(NOT top_width EQUAL 320 OR NOT top_height EQUAL 200)
    message(FATAL_ERROR "--width 320 --height 200 made ${top_width} x ${top_height}")
endif()
expect_drawn("${WORK_DIR}/top.png" "the top view of the toolpaths")
render_ok(output "top-one" --view top --width 320 --height 200 --no-part --no-stock
          --toolpaths "${OPERATION}")
expect_drawn("${WORK_DIR}/top-one.png" "the top view of ${OPERATION}'s toolpath")
expect_differ("${WORK_DIR}/top.png" "${WORK_DIR}/top-one.png" 1
              "--toolpaths ${OPERATION} and all toolpaths")
# The smallest and largest sizes are taken.
render_ok(output "smallest" --width 16 --height 16)
check_png(smallest "${WORK_DIR}/smallest.png")
if(NOT smallest_width EQUAL 16 OR NOT smallest_height EQUAL 16)
    message(FATAL_ERROR "--width 16 --height 16 made ${smallest_width} x ${smallest_height}")
endif()

# The simulated stock part-way through an operation, with and without the tool, and past its
# last move (the end, with a warning).
render_ok(output "simulation" --sim-operation "${OPERATION}" --sim-move 10)
expect_drawn("${WORK_DIR}/simulation.png" "the simulated stock")
render_ok(output "simulation-no-tool" --sim-operation "${OPERATION}" --sim-move 10 --no-tool)
expect_differ("${WORK_DIR}/simulation.png" "${WORK_DIR}/simulation-no-tool.png" 0.05
              "the simulation with and without the tool")
render_ok(output "simulation-end" --sim-operation "${OPERATION}")
# --sim-move is honoured: the stock after move 10 is not the stock at the end. The stock alone,
# without the part: the part is drawn translucent over it and blends the stock's state colours
# (#235) toward its own, so the pocket's uncut floor and its floor at size come out alike.
render_ok(output "simulation-stock" --sim-operation "${OPERATION}" --sim-move 10 --no-tool
          --no-part)
render_ok(output "simulation-end-stock" --sim-operation "${OPERATION}" --no-tool --no-part)
expect_differ("${WORK_DIR}/simulation-stock.png" "${WORK_DIR}/simulation-end-stock.png" 0.05
              "the simulated stock after move 10 and at the end")
render_ok(output "simulation-past" --sim-operation "${OPERATION}" --sim-move 100000000)
if(NOT output MATCHES "simulation.move: [^\"]* has [0-9]+ moves; shown after the last")
    message(FATAL_ERROR "a move past the last gave no warning:\n${output}")
endif()
check_png(past "${WORK_DIR}/simulation-past.png" --compare "${WORK_DIR}/simulation-end.png")
if(NOT past_differing STREQUAL "0.00")
    message(FATAL_ERROR "a move past the last is not the last:\n${past_text}")
endif()

# Refusals name what is wrong and write nothing.
expect_refused("view must be" --view sideways)
expect_refused("width must be a whole number of pixels from 16 to 4096" --width 15)
expect_refused("height must be a whole number of pixels from 16 to 4096" --height 4097)
expect_refused("width must be" --width 0)
expect_refused("width must be" --width -5)
expect_refused("simulation.move must be" --sim-operation "${OPERATION}" --sim-move -3)
expect_refused("simulation.operation: setup .* has no operation" --sim-operation "No such")
expect_refused("toolpaths: setup .* has no operation" --toolpaths "No such")
expect_refused("setup: no setup" --setup "No such setup")
expect_refused("go with --sim-operation" --sim-move 3)
expect_refused("go with --sim-operation" --no-tool)

if(DEFINED GUI_TEST)
    # The same scene as the GUI's 3D view: its screenshot, then a render of its size.
    set(gui "${WORK_DIR}/gui.png")
    file(REMOVE "${gui}")
    execute_process(COMMAND "${GUI_TEST}" --quiet-windows --smoke-test "${PROJECT}"
                            --screenshot "${gui}"
        OUTPUT_VARIABLE output
        ERROR_VARIABLE errors
        RESULT_VARIABLE result)
    if(NOT result EQUAL 0 OR NOT EXISTS "${gui}")
        message(FATAL_ERROR "oxcam-gui-test --screenshot failed (${result}):\n${output}\n${errors}")
    endif()
    check_png(screen "${gui}")
    render_ok(output "as-gui" --width ${screen_width} --height ${screen_height})
    render_ok(output "as-gui-no-paths" --width ${screen_width} --height ${screen_height}
              --toolpaths none)
    # The view cube in the lower left corner is the window's, not the scene's. Alike on the
    # whole, and in nearly every pixel: far fewer differ than the toolpaths alone would make.
    check_png(compared "${WORK_DIR}/as-gui.png" --compare "${gui}" --ignore-lower-left 200)
    check_png(unlike "${WORK_DIR}/as-gui-no-paths.png" --compare "${gui}"
              --ignore-lower-left 200)
    if(compared_difference STREQUAL "" OR NOT compared_difference LESS 1 OR
       NOT compared_differing LESS 0.5)
        message(FATAL_ERROR "the render differs from the GUI's screenshot:\n${compared_text}")
    endif()
    if(unlike_differing STREQUAL "" OR NOT unlike_differing GREATER 0.5)
        message(FATAL_ERROR "without its toolpaths, the render still matches the GUI's "
                            "screenshot, so the comparison cannot tell:\n${unlike_text}")
    endif()
    message(STATUS "render against the GUI's screenshot: ${compared_text}"
                   "the same without the toolpaths: ${unlike_text}")
endif()

message(STATUS "render: checked")
