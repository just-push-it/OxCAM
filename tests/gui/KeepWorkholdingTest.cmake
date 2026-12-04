# SPDX-FileCopyrightText: OxCAM contributors
# SPDX-License-Identifier: GPL-3.0-or-later
#
# gui.keep_workholding: a second setup keeps the vise of the setup its stock comes from (DL-0101),
# where its jaws closed, then moves the same clamped vise onto a 4th axis's faceplate. The
# screenshots: the second setup in the vise on the table, and its simulation on the 4th axis.
file(REMOVE_RECURSE "${OUT}")
file(MAKE_DIRECTORY "${OUT}")
execute_process(
    COMMAND "${GUI}" --settings-dir "${SETTINGS}" --quiet-windows
            --smoke-test "${FIXTURES}/vise_project.ocam" --select-setup
            --keep-workholding-test "${OUT}/keep_workholding"
    RESULT_VARIABLE result OUTPUT_VARIABLE out ERROR_VARIABLE err)
message("${out}${err}")
if(NOT result EQUAL 0 OR NOT out MATCHES "keep workholding test: all ok")
    message(FATAL_ERROR "the setup did not keep its source's vise (${result})")
endif()
execute_process(
    COMMAND "${GUI}" --settings-dir "${SETTINGS}" --quiet-windows
            --smoke-test "${OUT}/keep_workholding.ocam" --sim-last-setup --sim-resolution 1
            --screenshot-sim "${OUT}/keep_workholding_4th_axis.png"
    RESULT_VARIABLE result OUTPUT_VARIABLE out ERROR_VARIABLE err)
message("${out}${err}")
if(NOT result EQUAL 0)
    message(FATAL_ERROR "the vise on the 4th axis did not simulate (${result})")
endif()
