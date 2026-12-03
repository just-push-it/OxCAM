# SPDX-FileCopyrightText: OxCAM contributors
# SPDX-License-Identifier: GPL-3.0-or-later
#
# The MCP `render` tool (ADR-0010 section 5): the picture comes back as PNG image content, and
# is written to `path` when given; a refusal names the argument. Skipped where the computer has
# no display or OpenGL (the tool says so by name), unless REQUIRED. With EXPECT=<code>, the
# render must be refused with that code (no display: NoDisplay).
#   cmake -DLAUNCHER=<oxcam-capped-run> -DCLI=<oxcam-cli> -DPNG_CHECK=<oxcam-png-check>
#         -DPROJECT=<sample_project.ocam> -DOPERATION=<an operation of it> -DWORK_DIR=<dir>
#         [-DREQUIRED=ON | -DEXPECT=<code>] -P McpRender.cmake

cmake_minimum_required(VERSION 3.25)

file(MAKE_DIRECTORY "${WORK_DIR}")
file(TO_CMAKE_PATH "${PROJECT}" project)
file(TO_CMAKE_PATH "${WORK_DIR}/mcp-render.png" png)
file(REMOVE "${png}")
set(requests
    [=[{"jsonrpc":"2.0","id":1,"method":"initialize","params":{"protocolVersion":"2025-06-18","capabilities":{},"clientInfo":{"name":"ctest","version":"1"}}}]=]
    "{\"jsonrpc\":\"2.0\",\"id\":2,\"method\":\"tools/call\",\"params\":{\"name\":\"open\",\"arguments\":{\"path\":\"${project}\"}}}"
    [=[{"jsonrpc":"2.0","id":3,"method":"tools/call","params":{"name":"render","arguments":{"width":240,"height":160,"toolpaths":"none"}}}]=]
    "{\"jsonrpc\":\"2.0\",\"id\":4,\"method\":\"tools/call\",\"params\":{\"name\":\"render\",\"arguments\":{\"path\":\"${png}\",\"view\":\"top\",\"width\":300,\"height\":200}}}"
    [=[{"jsonrpc":"2.0","id":5,"method":"tools/call","params":{"name":"render","arguments":{"view":"sideways"}}}]=]
    [=[{"jsonrpc":"2.0","id":6,"method":"tools/call","params":{"name":"render","arguments":{"width":"big"}}}]=]
    "{\"jsonrpc\":\"2.0\",\"id\":7,\"method\":\"tools/call\",\"params\":{\"name\":\"render\",\"arguments\":{\"width\":240,\"height\":160,\"simulation\":{\"operation\":\"${OPERATION}\",\"move\":10}}}}"
    "{\"jsonrpc\":\"2.0\",\"id\":8,\"method\":\"tools/call\",\"params\":{\"name\":\"render\",\"arguments\":{\"width\":240,\"height\":160,\"simulation\":{\"operation\":\"${OPERATION}\",\"move\":100000000}}}}"
    [=[{"jsonrpc":"2.0","id":9,"method":"tools/call","params":{"name":"render","arguments":{"width":15}}}]=])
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

# The picture of answer `index` (its image content), decoded to <WORK_DIR>/<name>.png, checked
# to be `size` and not blank.
function(expect_picture index name size)
    expect(${index} "result;isError" "OFF")
    expect(${index} "result;content;1;type" "image")
    expect(${index} "result;content;1;mimeType" "image/png")
    string(JSON data GET "${answer_${index}}" result content 1 data)
    file(WRITE "${WORK_DIR}/${name}.b64" "${data}")
    execute_process(COMMAND "${PNG_CHECK}" --decode-base64 "${WORK_DIR}/${name}.b64"
                            "${WORK_DIR}/${name}.png"
        ERROR_VARIABLE errors RESULT_VARIABLE result)
    if(NOT result EQUAL 0)
        message(FATAL_ERROR "answer ${index}: the image content does not decode: ${errors}")
    endif()
    execute_process(COMMAND "${PNG_CHECK}" "${WORK_DIR}/${name}.png"
        OUTPUT_VARIABLE check ERROR_VARIABLE errors RESULT_VARIABLE result)
    if(NOT result EQUAL 0 OR NOT check MATCHES "size: ${size}\n")
        message(FATAL_ERROR "answer ${index}: the image is not a ${size} PNG: ${errors}\n${check}")
    endif()
    string(REGEX MATCH "colours: ([0-9]+)" _ "${check}")
    set(colours "${CMAKE_MATCH_1}")
    string(REGEX MATCH "drawn: ([0-9]+\\.[0-9]+)%" _ "${check}")
    if(CMAKE_MATCH_1 STREQUAL "" OR CMAKE_MATCH_1 LESS 5 OR colours LESS 100)
        message(FATAL_ERROR "answer ${index}: the picture looks blank:\n${check}")
    endif()
endfunction()

expect(1 "result;isError" "OFF")
string(JSON code ERROR_VARIABLE none GET "${answer_2}" result structuredContent error code)
if(EXPECT)
    if(NOT code STREQUAL EXPECT)
        message(FATAL_ERROR "render should be refused with ${EXPECT}, not '${code}':\n"
                            "${answer_2}")
    endif()
    expect(2 "result;isError" "ON")
    string(JSON items LENGTH "${answer_2}" result content)
    if(NOT items EQUAL 1 OR EXISTS "${png}")
        message(FATAL_ERROR "a refused render drew a picture:\n${answer_2}")
    endif()
    message(STATUS "MCP render: refused with ${code}")
    return()
endif()
if(code MATCHES "^(NoDisplay|NoOpenGL|Unsupported)$")
    expect(2 "result;isError" "ON")
    string(JSON message GET "${answer_2}" result structuredContent error message)
    if(REQUIRED)
        message(FATAL_ERROR "render must work here, but: ${code}: ${message}")
    endif()
    message(STATUS "render skipped: ${code}: ${message}")
    return()
endif()

# A render: the envelope, then the picture as PNG image content.
expect(2 "result;structuredContent;result;width" "240")
expect(2 "result;structuredContent;result;height" "160")
expect_picture(2 content "240 x 160")
# Written to path as well: the very picture of the content.
expect_picture(3 content-with-path "300 x 200")
if(NOT EXISTS "${png}")
    message(FATAL_ERROR "render with path wrote no ${png}:\n${answer_3}")
endif()
file(SHA256 "${png}" written)
file(SHA256 "${WORK_DIR}/content-with-path.png" sent)
if(NOT written STREQUAL sent)
    message(FATAL_ERROR "the file at path is not the picture the answer holds")
endif()
# The simulated stock, and a move past the last: the end, with a warning.
expect_picture(6 simulation "240 x 160")
expect_picture(7 simulation-past "240 x 160")
string(JSON warnings GET "${answer_7}" result structuredContent result warnings)
if(NOT warnings MATCHES "simulation.move: .* has [0-9]+ moves; shown after the last")
    message(FATAL_ERROR "a move past the last gave no warning:\n${answer_7}")
endif()
# Refusals name the argument and draw no picture.
foreach(index 4 5 8)
    expect(${index} "result;isError" "ON")
    expect(${index} "result;structuredContent;error;code" "InvalidArgument")
    string(JSON items LENGTH "${answer_${index}}" result content)
    if(NOT items EQUAL 1)
        message(FATAL_ERROR "a refused render came with a picture:\n${answer_${index}}")
    endif()
endforeach()
expect(5 "result;structuredContent;error;path" "/width")
expect(8 "result;structuredContent;error;message"
       "width must be a whole number of pixels from 16 to 4096")
message(STATUS "MCP render: checked")
