# SPDX-FileCopyrightText: OxCAM contributors
# SPDX-License-Identifier: GPL-3.0-or-later
#
# Runs `oxcam-cli mcp` with a scripted stdio session and checks every answer (ADR-0010):
#   cmake -DLAUNCHER=<oxcam-capped-run> -DCLI=<oxcam-cli> -DPROJECT=<sample_project.ocam>
#         -DWORK_DIR=<dir> -P McpSession.cmake

cmake_minimum_required(VERSION 3.25)

file(TO_CMAKE_PATH "${PROJECT}" project)
set(requests
    [=[{"jsonrpc":"2.0","id":1,"method":"initialize","params":{"protocolVersion":"2025-06-18","capabilities":{},"clientInfo":{"name":"ctest","version":"1"}}}]=]
    [=[{"jsonrpc":"2.0","method":"notifications/initialized"}]=]
    [=[{"jsonrpc":"2.0","id":2,"method":"tools/list"}]=]
    "{\"jsonrpc\":\"2.0\",\"id\":3,\"method\":\"tools/call\",\"params\":{\"name\":\"open\",\"arguments\":{\"path\":\"${project}\"}}}"
    [=[{"jsonrpc":"2.0","id":4,"method":"tools/call","params":{"name":"query","arguments":{"command":"setup.get","args":{"setup":"Setup 1"}}}}]=]
    [=[{"jsonrpc":"2.0","id":5,"method":"tools/call","params":{"name":"generate","arguments":{}}}]=]
    [=[{"jsonrpc":"2.0","id":6,"method":"tools/call","params":{"name":"query","arguments":{"command":"setup.get","args":{"setup":"No such setup"}}}}]=]
    [=[{"jsonrpc":"2.0","id":7,"method":"tools/call","params":{"name":"post","arguments":{"verify":true}}}]=]
    [=[{"jsonrpc":"2.0","id":8,"method":"no/such/method"}]=]
    [=[not json]=])
string(JOIN "\n" input ${requests})
file(MAKE_DIRECTORY "${WORK_DIR}")
file(WRITE "${WORK_DIR}/mcp-session.in" "${input}\n")

execute_process(COMMAND "${LAUNCHER}" "${CLI}" mcp
    INPUT_FILE "${WORK_DIR}/mcp-session.in"
    OUTPUT_VARIABLE output
    ERROR_VARIABLE errors
    RESULT_VARIABLE result)
file(WRITE "${WORK_DIR}/mcp-session.out" "${output}")
if(NOT result EQUAL 0)
    message(FATAL_ERROR "oxcam-cli mcp exited with ${result}:\n${errors}")
endif()

# One answer per line, in order; the notification has none. (Split by hand: the JSON may hold
# semicolons, which a CMake list would split.)
set(answers "")
set(count 0)
set(rest "${output}")
while(NOT rest STREQUAL "")
    string(FIND "${rest}" "\n" newline)
    if(newline EQUAL -1)
        message(FATAL_ERROR "the last answer has no line end: ${rest}")
    endif()
    string(SUBSTRING "${rest}" 0 ${newline} line)
    math(EXPR next "${newline} + 1")
    string(SUBSTRING "${rest}" ${next} -1 rest)
    set(answer_${count} "${line}")
    math(EXPR count "${count} + 1")
endwhile()
if(NOT count EQUAL 9)
    message(FATAL_ERROR "expected 9 answers, got ${count}:\n${output}")
endif()

function(expect index path expected)
    string(JSON value ERROR_VARIABLE error GET "${answer_${index}}" ${path})
    if(error OR NOT value STREQUAL "${expected}")
        message(FATAL_ERROR "answer ${index}: ${path} is '${value}', not '${expected}' "
                            "(${error}):\n${answer_${index}}")
    endif()
endfunction()

# initialize
expect(0 "id" "1")
expect(0 "result;protocolVersion" "2025-06-18")
expect(0 "result;serverInfo;name" "oxcam")
# tools/list
string(JSON tools LENGTH "${answer_1}" result tools)
if(NOT tools EQUAL 8)
    message(FATAL_ERROR "expected 8 tools, got ${tools}:\n${answer_1}")
endif()
expect(1 "result;tools;4;name" "query")
expect(1 "result;tools;4;inputSchema;required;0" "command")
# open
expect(2 "result;isError" "OFF")
expect(2 "result;structuredContent;setups;0;name" "Setup 1")
# a query
expect(3 "result;isError" "OFF")
expect(3 "result;structuredContent;work_offset" "G54")
string(JSON ops LENGTH "${answer_3}" result structuredContent operations)
if(NOT ops EQUAL 3)
    message(FATAL_ERROR "expected 3 operations:\n${answer_3}")
endif()
# generate
expect(4 "result;isError" "OFF")
expect(4 "result;structuredContent;ok" "ON")
expect(4 "result;structuredContent;result;generated" "3")
expect(4 "result;structuredContent;result;total" "3")
# a refused query: a structured error naming the argument
expect(5 "result;isError" "ON")
expect(5 "result;structuredContent;error;code" "InvalidArgument")
expect(5 "result;structuredContent;error;path" "/setup")
expect(5 "result;structuredContent;exit_code" "2")
# post, verified
expect(6 "result;isError" "OFF")
expect(6 "result;structuredContent;result;verified" "ON")
# protocol errors
expect(7 "error;code" "-32601")
expect(8 "error;code" "-32700")
message(STATUS "MCP session: 9 answers checked")
