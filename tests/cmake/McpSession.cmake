# SPDX-FileCopyrightText: OxCAM contributors
# SPDX-License-Identifier: GPL-3.0-or-later
#
# Runs `oxcam-cli mcp` with a scripted stdio session and checks every answer (ADR-0010):
#   cmake -DLAUNCHER=<oxcam-capped-run> -DCLI=<oxcam-cli> -DPROJECT=<sample_project.ocam>
#         -DPROJECT2=<another project> -DWORK_DIR=<dir> -P McpSession.cmake

cmake_minimum_required(VERSION 3.25)

file(TO_CMAKE_PATH "${PROJECT}" project)
file(TO_CMAKE_PATH "${PROJECT2}" project2)
set(open "{\"jsonrpc\":\"2.0\",\"id\":5,\"method\":\"tools/call\",\"params\":{\"name\":\"open\",\"arguments\":{\"path\":\"${project}\"}}}")
set(open2 "{\"jsonrpc\":\"2.0\",\"id\":6,\"method\":\"tools/call\",\"params\":{\"name\":\"open\",\"arguments\":{\"path\":\"${project2}\"}}}")
set(query_in "{\"jsonrpc\":\"2.0\",\"id\":8,\"method\":\"tools/call\",\"params\":{\"name\":\"query\",\"arguments\":{\"project\":\"${project}\",\"command\":\"setup.get\",\"args\":{\"setup\":\"Setup 1\"}}}}")
set(simulate2 "{\"jsonrpc\":\"2.0\",\"id\":30,\"method\":\"tools/call\",\"params\":{\"name\":\"simulate\",\"arguments\":{\"project\":\"${project2}\",\"resolution\":1.0,\"max_excess\":0.0}}}")
set(close2 "{\"jsonrpc\":\"2.0\",\"id\":13,\"method\":\"tools/call\",\"params\":{\"name\":\"close\",\"arguments\":{\"project\":\"${project2}\"}}}")
set(reopen "{\"jsonrpc\":\"2.0\",\"id\":26,\"method\":\"tools/call\",\"params\":{\"name\":\"open\",\"arguments\":{\"path\":\"${project}.missing\"}}}")
# One request per line; the answers come in the same order (notifications have none).
set(requests
    [=[{"jsonrpc":"2.0","id":1,"method":"initialize","params":{"protocolVersion":"2025-06-18","capabilities":{},"clientInfo":{"name":"ctest","version":"1"}}}]=]
    [=[{"jsonrpc":"2.0","method":"notifications/initialized"}]=]
    [=[{"jsonrpc":"2.0","id":"two","method":"initialize","params":{"protocolVersion":"1999-01-01"}}]=]
    [=[{"jsonrpc":"2.0","id":3,"method":"ping"}]=]
    [=[{"jsonrpc":"2.0","id":4,"method":"tools/list"}]=]
    "${open}"
    "${open2}"
    [=[{"jsonrpc":"2.0","id":7,"method":"tools/call","params":{"name":"query","arguments":{"command":"project.get"}}}]=]
    "${query_in}"
    [=[{"jsonrpc":"2.0","id":9,"method":"tools/call","params":{"name":"list_commands","arguments":{}}}]=]
    [=[{"jsonrpc":"2.0","id":10,"method":"tools/call","params":{"name":"describe_command","arguments":{"name":"model.holes"}}}]=]
    [=[{"jsonrpc":"2.0","id":11,"method":"tools/call","params":{"name":"describe_command","arguments":{"name":"model.nothing"}}}]=]
    [=[{"jsonrpc":"2.0","id":12,"method":"tools/call","params":{"name":"query","arguments":{"project":"not-open.ocam","command":"project.get"}}}]=]
    "${simulate2}"
    "${close2}"
    [=[{"jsonrpc":"2.0","id":14,"method":"tools/call","params":{"name":"query","arguments":{"command":"model.holes","args":{"setup":"Setup 1"}}}}]=]
    [=[{"jsonrpc":"2.0","id":15,"method":"tools/call","params":{"name":"query","arguments":{"command":"model.faces","args":{"model":"block_pocket","kind":"plane","limit":2.0}}}}]=]
    [=[{"jsonrpc":"2.0","id":16,"method":"tools/call","params":{"name":"generate","arguments":{}}}]=]
    [=[{"jsonrpc":"2.0","id":17,"method":"tools/call","params":{"name":"generate","arguments":{"setup":5}}}]=]
    [=[{"jsonrpc":"2.0","id":18,"method":"tools/call","params":{"name":"query","arguments":{"command":"setup.get","args":{"setup":"No such setup"}}}}]=]
    [=[{"jsonrpc":"2.0","id":19,"method":"tools/call","params":{"name":"simulate","arguments":{"resolution":1.0}}}]=]
    [=[{"jsonrpc":"2.0","id":20,"method":"tools/call","params":{"name":"post","arguments":{"verify":true}}}]=]
    [=[{"jsonrpc":"2.0","id":21,"method":"tools/call","params":{"name":"no_such_tool","arguments":{}}}]=]
    [=[{"jsonrpc":"2.0","id":22,"method":"tools/call","params":["open"]}]=]
    [=[{"jsonrpc":"2.0","id":23,"method":"tools/call","params":{"name":5}}]=]
    [=[{"jsonrpc":"2.0","id":24,"method":"tools/call","params":{"name":"query","arguments":["project.get"]}}]=]
    [=[{"jsonrpc":2,"id":25,"method":"ping"}]=]
    "${reopen}"
    [=[{"jsonrpc":"2.0","id":27,"method":"tools/call","params":{"name":"query","arguments":{"command":"project.get"}}}]=]
    [=[{"jsonrpc":"2.0","id":28,"method":"no/such/method"}]=]
    [=[not json]=]
    [=[{"jsonrpc":"2.0","id":29,"method":"ping"}]=])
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

# One answer per line, in order. (Split by hand: the JSON may hold semicolons, which a CMake list
# would split.)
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
if(NOT count EQUAL 31)
    message(FATAL_ERROR "expected 31 answers, got ${count}:\n${output}")
endif()

function(expect index path expected)
    string(JSON value ERROR_VARIABLE error GET "${answer_${index}}" ${path})
    if(error OR NOT value STREQUAL "${expected}")
        message(FATAL_ERROR "answer ${index}: ${path} is '${value}', not '${expected}' "
                            "(${error}):\n${answer_${index}}")
    endif()
endfunction()
# A tool's structured content: the --json envelope.
function(expect_tool index path expected)
    expect(${index} "result;structuredContent;${path}" "${expected}")
endfunction()
function(expect_length index path expected)
    string(JSON value ERROR_VARIABLE error LENGTH "${answer_${index}}" ${path})
    if(error OR NOT value EQUAL expected)
        message(FATAL_ERROR "answer ${index}: ${path} has ${value} items, not ${expected} "
                            "(${error}):\n${answer_${index}}")
    endif()
endfunction()

# initialize; an unknown protocol version gets ours, and a string id comes back as it is
expect(0 "id" "1")
expect(0 "result;protocolVersion" "2025-06-18")
expect(0 "result;serverInfo;name" "oxcam")
expect(1 "id" "two")
expect(1 "result;protocolVersion" "2025-06-18")
expect(2 "id" "3")
expect_length(2 "result" 0)
# tools/list
expect_length(3 "result;tools" 13)
expect(3 "result;tools;5;name" "query")
expect(3 "result;tools;5;inputSchema;required;0" "command")
# two projects open
expect(4 "result;isError" "OFF")
expect_tool(4 "commands_version" "1")
expect_tool(4 "result;setups;0;name" "Setup 1")
expect(5 "result;isError" "OFF")
# with two open, a query names one
expect(6 "result;isError" "ON")
expect_tool(6 "error;path" "/project")
expect(7 "result;isError" "OFF")
expect_tool(7 "result;work_offset" "G54")
expect_length(7 "result;structuredContent;result;operations" 3)
# the catalog
expect_tool(8 "result;commands_version" "1")
expect_tool(9 "result;name" "model.holes")
expect_tool(9 "result;kind" "query")
expect(10 "result;isError" "ON")
expect_tool(10 "error;path" "/name")
expect(11 "result;isError" "ON")
expect_tool(11 "error;path" "/project")
# simulate, with problems found: a result, exit code 1, not an error
expect(12 "result;isError" "OFF")
expect_tool(12 "ok" "OFF")
expect_tool(12 "exit_code" "1")
# close one: queries need no project again
expect(13 "result;isError" "OFF")
expect(14 "result;isError" "OFF")
expect_tool(14 "ok" "ON")
expect_tool(15 "result;truncated" "ON")
expect_length(15 "result;structuredContent;result;faces" 2)
expect_tool(15 "result;faces;0;kind" "plane")
# generate
expect(16 "result;isError" "OFF")
expect_tool(16 "ok" "ON")
expect_tool(16 "result;generated" "3")
expect_tool(16 "result;total" "3")
# an argument of the wrong type: refused, naming it
expect(17 "result;isError" "ON")
expect_tool(17 "error;path" "/setup")
expect_tool(17 "exit_code" "2")
# a refused query
expect(18 "result;isError" "ON")
expect_tool(18 "error;code" "InvalidArgument")
expect_tool(18 "error;path" "/setup")
# simulate
expect(19 "result;isError" "OFF")
expect_tool(19 "ok" "ON")
expect_tool(19 "exit_code" "0")
# post, verified
expect(20 "result;isError" "OFF")
expect_tool(20 "result;verified" "ON")
# protocol errors; none ends the session
expect(21 "error;code" "-32602")
expect(22 "error;code" "-32602")
expect(23 "error;code" "-32602")
expect(24 "error;code" "-32602")
expect(25 "error;code" "-32600")
# a file that does not open leaves the open project as it is
expect(26 "result;isError" "ON")
expect_tool(26 "error;code" "Io")
expect(27 "result;isError" "OFF")
expect(28 "error;code" "-32601")
expect(29 "error;code" "-32700")
expect(30 "id" "29")
message(STATUS "MCP session: ${count} answers checked")
