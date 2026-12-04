# SPDX-FileCopyrightText: OxCAM contributors
# SPDX-License-Identifier: GPL-3.0-or-later
#
# `oxcam-cli mcp --attach` with no OxCAM window to attach to (ADR-0010 section 5): the session
# still starts (initialize, tools/list with the window's tools), and every tool call is answered
# with a structured error, NoWindow, that says what to do; --window naming a project no window
# has open says so too. The endpoint folder is one of the test's own, so a window the user has
# open does not count.
#   cmake -DLAUNCHER=<oxcam-capped-run> -DCLI=<oxcam-cli> -DPROJECT=<sample_project.ocam>
#         -DWORK_DIR=<dir> -P McpAttachRefused.cmake

cmake_minimum_required(VERSION 3.25)

file(REMOVE_RECURSE "${WORK_DIR}")
file(MAKE_DIRECTORY "${WORK_DIR}/runtime")
file(TO_CMAKE_PATH "${PROJECT}" project)
set(requests
    [=[{"jsonrpc":"2.0","id":1,"method":"initialize","params":{"protocolVersion":"2025-06-18","capabilities":{},"clientInfo":{"name":"ctest","version":"1"}}}]=]
    [=[{"jsonrpc":"2.0","method":"notifications/initialized"}]=]
    [=[{"jsonrpc":"2.0","id":2,"method":"tools/list"}]=]
    [=[{"jsonrpc":"2.0","id":3,"method":"tools/call","params":{"name":"query","arguments":{"command":"project.get"}}}]=]
    [=[not json]=]
    [=[{"jsonrpc":"2.0","id":4,"method":"ping"}]=])
string(JOIN "\n" input ${requests})
file(WRITE "${WORK_DIR}/attach.in" "${input}\n")
include("${CMAKE_CURRENT_LIST_DIR}/McpAnswers.cmake")

function(attach out)
    # The endpoint folder: $XDG_RUNTIME_DIR/oxcam on Unix, %TEMP%\oxcam-agents on Windows.
    execute_process(COMMAND "${CMAKE_COMMAND}" -E env "XDG_RUNTIME_DIR=${WORK_DIR}/runtime"
                            "TMP=${WORK_DIR}/runtime" "TEMP=${WORK_DIR}/runtime"
                            "${LAUNCHER}" "${CLI}" mcp --attach ${ARGN}
        INPUT_FILE "${WORK_DIR}/attach.in"
        OUTPUT_VARIABLE output
        ERROR_VARIABLE errors
        RESULT_VARIABLE result)
    if(NOT result EQUAL 0)
        message(FATAL_ERROR "oxcam-cli mcp --attach exited with ${result}:\n${errors}")
    endif()
    set(${out} "${output}" PARENT_SCOPE)
endfunction()

function(expect index path expected)
    string(JSON value ERROR_VARIABLE error GET "${answer_${index}}" ${path})
    if(error OR NOT value STREQUAL "${expected}")
        message(FATAL_ERROR "answer ${index}: ${path} is '${value}', not '${expected}' "
                            "(${error}):\n${answer_${index}}")
    endif()
endfunction()

attach(output)
file(WRITE "${WORK_DIR}/attach.out" "${output}")
mcp_answers(output requests)
expect(0 "result;serverInfo;name" "oxcam")
string(JSON tools GET "${answer_1}" result tools)
if(NOT tools MATCHES "\"get_selection\"" OR NOT tools MATCHES "\"screenshot\"")
    message(FATAL_ERROR "tools/list lacks the window's tools:\n${answer_1}")
endif()
expect(2 "result;isError" "ON")
expect(2 "result;structuredContent;error;code" "NoWindow")
string(JSON message GET "${answer_2}" result structuredContent error message)
if(NOT message MATCHES "OxCAM is not running.*Let AI agents connect")
    message(FATAL_ERROR "the refusal does not say what to do: ${message}")
endif()
expect(3 "error;code" "-32700")
expect(4 "id" "4")

attach(output --window "${project}")
file(WRITE "${WORK_DIR}/attach-window.out" "${output}")
mcp_answers(output requests)
expect(2 "result;structuredContent;error;code" "NoWindow")
string(JSON message GET "${answer_2}" result structuredContent error message)
if(NOT message MATCHES "no window has .*sample_project.ocam open")
    message(FATAL_ERROR "the refusal does not name the project: ${message}")
endif()
message(STATUS "MCP attach without a window: checked")
