# SPDX-FileCopyrightText: OxCAM contributors
# SPDX-License-Identifier: GPL-3.0-or-later
#
# Runs oxcam-cli and checks its standard output as a whole (ADR-0010):
#   cmake -DLAUNCHER=<oxcam-capped-run> -DCLI=<oxcam-cli> -DARGS=<a|b|c> -DEXIT=<code>
#         [-DGOLDEN=<file.txt>] [-DEXPECT=<path=value|...>] -P CliOutput.cmake
#
# GOLDEN: the output is that text exactly, but for model hashes, and with every number written
# as N when MASK is on (the text, not the last digit of a length, is what the test is about).
# EXPECT: the output is one JSON document and nothing else, with these values (a path is a
# list of keys and indices separated by '/').

cmake_minimum_required(VERSION 3.25)

string(REPLACE "|" ";" args "${ARGS}")
execute_process(COMMAND "${LAUNCHER}" "${CLI}" ${args}
    OUTPUT_VARIABLE output
    ERROR_VARIABLE errors
    RESULT_VARIABLE result)
if(NOT result EQUAL EXIT)
    message(FATAL_ERROR "oxcam-cli ${args} exited with ${result}, not ${EXIT}:\n${output}\n${errors}")
endif()
string(REPLACE "\r\n" "\n" output "${output}")

if(DEFINED GOLDEN)
    file(READ "${GOLDEN}" expected)
    string(REPLACE "\r\n" "\n" expected "${expected}")
    set(got "${output}")
    # A model's content hash: of a fixture written on each platform, so not the same everywhere.
    string(REGEX REPLACE "\\[[0-9a-f]+\\]" "[hash]" got "${got}")
    string(REGEX REPLACE "\\[[0-9a-f]+\\]" "[hash]" expected "${expected}")
    if(MASK)
        string(REGEX REPLACE "-?[0-9]+(\\.[0-9]+)?" "N" got "${got}")
        string(REGEX REPLACE "-?[0-9]+(\\.[0-9]+)?" "N" expected "${expected}")
    endif()
    if(NOT got STREQUAL expected)
        message(FATAL_ERROR "oxcam-cli ${args}: the text differs from ${GOLDEN}:\n${output}")
    endif()
endif()

if(DEFINED EXPECT)
    # Nothing around the document: it starts and ends stdout.
    # dump(2): the document's closing brace is its only "}" at the start of a line, so the first
    # such brace ends stdout (CMake's JSON reader ignores what follows a document).
    string(LENGTH "${output}" length)
    math(EXPR last "${length} - 2")
    string(FIND "${output}" "\n}" close)
    math(EXPR close "${close} + 1")
    if(NOT output MATCHES "^{.*}\n$" OR NOT close EQUAL last)
        message(FATAL_ERROR "oxcam-cli ${args}: stdout is not one JSON document:\n${output}")
    endif()
    string(JSON type ERROR_VARIABLE error TYPE "${output}")
    if(error OR NOT type STREQUAL "OBJECT")
        message(FATAL_ERROR "oxcam-cli ${args}: stdout does not parse (${error}):\n${output}")
    endif()
    string(REPLACE "|" ";" checks "${EXPECT}")
    foreach(check IN LISTS checks)
        string(FIND "${check}" "=" equals)
        string(SUBSTRING "${check}" 0 ${equals} path)
        math(EXPR start "${equals} + 1")
        string(SUBSTRING "${check}" ${start} -1 value)
        string(REPLACE "/" ";" keys "${path}")
        string(JSON got ERROR_VARIABLE error GET "${output}" ${keys})
        if(error OR NOT got STREQUAL value)
            message(FATAL_ERROR "oxcam-cli ${args}: ${path} is '${got}', not '${value}' "
                                "(${error}):\n${output}")
        endif()
    endforeach()
endif()
message(STATUS "oxcam-cli ${ARGS}: output checked")
