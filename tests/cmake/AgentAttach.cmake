# SPDX-FileCopyrightText: OxCAM contributors
# SPDX-License-Identifier: GPL-3.0-or-later
#
# AI agents attached to OxCAM's window, end to end (ADR-0010 section 5): oxcam-gui-test
# --agent-attach-test drives `oxcam-cli mcp --attach` against its window. Around it: the files a
# crashed window left in the endpoint folder are gone once a window starts, and the window's own
# are gone when it exits. The endpoint folder is the test's own ($XDG_RUNTIME_DIR, or %TEMP% on
# Windows), so windows the user has open play no part.
#   cmake -DGUI_TEST=<oxcam-gui-test> -DCLI=<oxcam-cli> -DPROJECT=<sample_project.ocam>
#         -DWORK_DIR=<dir> -P AgentAttach.cmake

cmake_minimum_required(VERSION 3.25)

file(REMOVE_RECURSE "${WORK_DIR}")
set(runtime "${WORK_DIR}/runtime")
if(WIN32)
    set(endpoints "${runtime}/oxcam-agents")
else()
    set(endpoints "${runtime}/oxcam")
endif()
file(MAKE_DIRECTORY "${endpoints}")
if(NOT WIN32)
    # The folder must be the user's alone.
    file(CHMOD "${endpoints}" DIRECTORY_PERMISSIONS OWNER_READ OWNER_WRITE OWNER_EXECUTE)
endif()
# What a window that crashed left: its process is gone.
file(WRITE "${endpoints}/agent-2147483000-1.json"
     "{\"pid\": 2147483000, \"started\": 1, \"window\": 1, \"project\": \"\", \"agents\": true, "
     "\"endpoint\": \"${endpoints}/agent-2147483000-1.sock\"}\n")
if(NOT WIN32)
    file(WRITE "${endpoints}/agent-2147483000-1.sock" "")
endif()

# The window works on a copy: the checks change it.
file(COPY_FILE "${PROJECT}" "${WORK_DIR}/attached.ocam")
execute_process(
    COMMAND "${CMAKE_COMMAND}" -E env "XDG_RUNTIME_DIR=${runtime}" "TMP=${runtime}"
            "TEMP=${runtime}"
            "${GUI_TEST}" --quiet-windows --settings-dir "${WORK_DIR}/settings"
            --smoke-test "${WORK_DIR}/attached.ocam" --agent-attach-test "${CLI}"
    OUTPUT_VARIABLE output
    ERROR_VARIABLE errors
    RESULT_VARIABLE result
    TIMEOUT 600)
message(STATUS "${output}")
if(NOT result EQUAL 0)
    message(FATAL_ERROR "oxcam-gui-test --agent-attach-test exited with ${result}:\n${errors}")
endif()
if(output MATCHES "FAILED")
    message(FATAL_ERROR "a check failed")
endif()

file(GLOB left "${endpoints}/agent-*")
if(left)
    message(FATAL_ERROR "endpoint files left behind: ${left}")
endif()
message(STATUS "agent attach: checked")
