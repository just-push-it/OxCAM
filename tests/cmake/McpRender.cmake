# SPDX-FileCopyrightText: OxCAM contributors
# SPDX-License-Identifier: GPL-3.0-or-later
#
# The MCP `render` tool (ADR-0010 section 5): the picture comes back as PNG image content, and
# is written to `path` when given; a refusal names the argument. Skipped where the computer has
# no display or OpenGL (the tool says so by name).
#   cmake -DLAUNCHER=<oxcam-capped-run> -DCLI=<oxcam-cli> -DPNG_CHECK=<oxcam-png-check>
#         -DPROJECT=<sample_project.ocam> -DWORK_DIR=<dir> -P McpRender.cmake

cmake_minimum_required(VERSION 3.25)

file(MAKE_DIRECTORY "${WORK_DIR}")
file(TO_CMAKE_PATH "${PROJECT}" project)
file(TO_CMAKE_PATH "${WORK_DIR}/mcp-render.png" png)
file(REMOVE "${png}")
set(open "{\"jsonrpc\":\"2.0\",\"id\":2,\"method\":\"tools/call\",\"params\":{\"name\":\"open\",\"arguments\":{\"path\":\"${project}\"}}}")
set(to_file "{\"jsonrpc\":\"2.0\",\"id\":4,\"method\":\"tools/call\",\"params\":{\"name\":\"render\",\"arguments\":{\"path\":\"${png}\",\"view\":\"top\",\"width\":300,\"height\":200}}}")
set(requests
    [=[{"jsonrpc":"2.0","id":1,"method":"initialize","params":{"protocolVersion":"2025-06-18","capabilities":{},"clientInfo":{"name":"ctest","version":"1"}}}]=]
    "${open}"
    [=[{"jsonrpc":"2.0","id":3,"method":"tools/call","params":{"name":"render","arguments":{"width":240,"height":160,"toolpaths":"none"}}}]=]
    "${to_file}"
    [=[{"jsonrpc":"2.0","id":5,"method":"tools/call","params":{"name":"render","arguments":{"view":"sideways"}}}]=]
    [=[{"jsonrpc":"2.0","id":6,"method":"tools/call","params":{"name":"render","arguments":{"width":"big"}}}]=])
string(JOIN "\n" input ${requests})
file(WRITE "${WORK_DIR}/mcp-render.in" "${input}\n")

execute_process(COMMAND "${LAUNCHER}" "${CLI}" mcp
    INPUT_FILE "${WORK_DIR}/mcp-render.in"
    OUTPUT_VARIABLE output
    ERROR_VARIABLE errors
    RESULT_VARIABLE result)
file(WRITE "${WORK_DIR}/mcp-render.out" "${output}")
if(NOT result EQUAL 0)
    message(FATAL_ERROR "oxcam-cli mcp exited with ${result}:\n${errors}")
endif()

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
if(NOT count EQUAL 6)
    message(FATAL_ERROR "expected 6 answers, got ${count}:\n${output}")
endif()

function(expect index path expected)
    string(JSON value ERROR_VARIABLE error GET "${answer_${index}}" ${path})
    if(error OR NOT value STREQUAL "${expected}")
        message(FATAL_ERROR "answer ${index}: ${path} is '${value}', not '${expected}' "
                            "(${error}):\n${answer_${index}}")
    endif()
endfunction()

expect(1 "result;isError" "OFF")
string(JSON code ERROR_VARIABLE none GET "${answer_2}" result structuredContent error code)
if(code MATCHES "^(NoDisplay|NoOpenGL|Unsupported)$")
    expect(2 "result;isError" "ON")
    string(JSON message GET "${answer_2}" result structuredContent error message)
    message(STATUS "render skipped: ${code}: ${message}")
    return()
endif()

# A render: the envelope, then the picture as PNG image content.
expect(2 "result;isError" "OFF")
expect(2 "result;structuredContent;result;width" "240")
expect(2 "result;structuredContent;result;height" "160")
expect(2 "result;content;1;type" "image")
expect(2 "result;content;1;mimeType" "image/png")
string(JSON data GET "${answer_2}" result content 1 data)
if(NOT data MATCHES "^iVBORw0KGgo")
    message(FATAL_ERROR "the image content is not a base64 PNG:\n${answer_2}")
endif()
# Written to path as well, the same picture as the content.
expect(3 "result;isError" "OFF")
expect(3 "result;content;1;type" "image")
if(NOT EXISTS "${png}")
    message(FATAL_ERROR "render with path wrote no ${png}:\n${answer_3}")
endif()
execute_process(COMMAND "${PNG_CHECK}" "${png}" OUTPUT_VARIABLE check RESULT_VARIABLE result)
if(NOT result EQUAL 0 OR NOT check MATCHES "size: 300 x 200")
    message(FATAL_ERROR "${png} is not a 300 x 200 PNG:\n${check}")
endif()
string(REGEX MATCH "colours: ([0-9]+)" _ "${check}")
if(CMAKE_MATCH_1 LESS 50)
    message(FATAL_ERROR "${png} looks blank:\n${check}")
endif()
# Refusals name the argument and draw no picture.
expect(4 "result;isError" "ON")
expect(4 "result;structuredContent;error;code" "InvalidArgument")
string(JSON items LENGTH "${answer_4}" result content)
if(NOT items EQUAL 1)
    message(FATAL_ERROR "a refused render came with a picture:\n${answer_4}")
endif()
expect(5 "result;isError" "ON")
expect(5 "result;structuredContent;error;path" "/width")
message(STATUS "MCP render: checked")
