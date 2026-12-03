# SPDX-FileCopyrightText: OxCAM contributors
# SPDX-License-Identifier: GPL-3.0-or-later
#
# Long MCP tools (ADR-0010 section 5): a simulation reports progress for the request's
# progressToken, a ping sent after it is answered before it, and a simulation cancelled with
# notifications/cancelled gets no answer and does not hold the session up.
#   cmake -DLAUNCHER=<oxcam-capped-run> -DCLI=<oxcam-cli> -DPROJECT=<sample_project.ocam>
#         -DWORK_DIR=<dir> -P McpAsync.cmake

cmake_minimum_required(VERSION 3.25)

file(MAKE_DIRECTORY "${WORK_DIR}")
file(TO_CMAKE_PATH "${PROJECT}" project)
set(requests
    [=[{"jsonrpc":"2.0","id":1,"method":"initialize","params":{"protocolVersion":"2025-06-18","capabilities":{},"clientInfo":{"name":"ctest","version":"1"}}}]=]
    "{\"jsonrpc\":\"2.0\",\"id\":2,\"method\":\"tools/call\",\"params\":{\"name\":\"open\",\"arguments\":{\"path\":\"${project}\"}}}"
    [=[{"jsonrpc":"2.0","id":3,"method":"tools/call","params":{"name":"simulate","arguments":{"resolution":0.25},"_meta":{"progressToken":"sim-3"}}}]=]
    [=[{"jsonrpc":"2.0","id":4,"method":"ping"}]=]
    [=[{"jsonrpc":"2.0","id":5,"method":"tools/call","params":{"name":"simulate","arguments":{"resolution":0.1},"_meta":{"progressToken":"sim-5"}}}]=]
    [=[{"jsonrpc":"2.0","method":"notifications/cancelled","params":{"requestId":5,"reason":"ctest"}}]=]
    [=[{"jsonrpc":"2.0","id":6,"method":"tools/call","params":{"name":"generate","arguments":{}}}]=])
string(JOIN "\n" input ${requests})
file(WRITE "${WORK_DIR}/mcp-async.in" "${input}\n")

execute_process(COMMAND "${LAUNCHER}" "${CLI}" mcp
    INPUT_FILE "${WORK_DIR}/mcp-async.in"
    OUTPUT_VARIABLE output
    ERROR_VARIABLE errors
    RESULT_VARIABLE result)
file(WRITE "${WORK_DIR}/mcp-async.out" "${output}")
if(NOT result EQUAL 0)
    message(FATAL_ERROR "oxcam-cli mcp exited with ${result}:\n${errors}")
endif()

# The ping is answered before the simulation that came first.
string(FIND "${output}" "\"id\":4," ping_at)
string(FIND "${output}" "\"id\":3," simulate_at)
if(ping_at EQUAL -1 OR simulate_at EQUAL -1 OR NOT ping_at LESS simulate_at)
    message(FATAL_ERROR "the ping was not answered while the simulation ran:\n${output}")
endif()

# The cancelled one gets no answer.
set(mcp_no_answer "NUMBER:5")
include("${CMAKE_CURRENT_LIST_DIR}/McpAnswers.cmake")
mcp_answers(output requests)

function(expect index path expected)
    string(JSON value ERROR_VARIABLE error GET "${answer_${index}}" ${path})
    if(error OR NOT value STREQUAL "${expected}")
        message(FATAL_ERROR "answer ${index}: ${path} is '${value}', not '${expected}' "
                            "(${error}):\n${answer_${index}}")
    endif()
endfunction()
expect(2 "result;isError" "OFF")
expect(2 "result;structuredContent;result;result" "ok")
expect(3 "id" "4")
expect(4 "result;structuredContent;result;generated" "3")

# Progress for sim-3: from 0 to 100, never back; none for a request without a token.
set(last -1)
set(reports 0)
math(EXPR last_notification "${notification_count} - 1")
foreach(i RANGE ${last_notification})
    string(JSON method GET "${notification_${i}}" method)
    if(NOT method STREQUAL "notifications/progress")
        message(FATAL_ERROR "unexpected notification: ${notification_${i}}")
    endif()
    string(JSON token GET "${notification_${i}}" params progressToken)
    if(token STREQUAL "sim-3")
        string(JSON progress GET "${notification_${i}}" params progress)
        string(JSON total GET "${notification_${i}}" params total)
        if(progress LESS last OR NOT total EQUAL 100)
            message(FATAL_ERROR "progress went back, or the total is not 100:\n${output}")
        endif()
        set(last ${progress})
        math(EXPR reports "${reports} + 1")
    elseif(NOT token STREQUAL "sim-5")
        message(FATAL_ERROR "progress for another token: ${notification_${i}}")
    endif()
endforeach()
if(reports LESS 3)
    message(FATAL_ERROR "only ${reports} progress reports for the simulation:\n${output}")
endif()
message(STATUS "MCP async: checked (${reports} progress reports)")
