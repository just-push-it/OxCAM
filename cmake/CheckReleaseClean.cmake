# SPDX-FileCopyrightText: OxCAM contributors
# SPDX-License-Identifier: GPL-3.0-or-later
#
# Fails when a shipped program holds test code (ADR-0009): it looks for marker texts that only
# test code has, as 8-bit and as UTF-16 strings (Qt's QStringLiteral is UTF-16 on Windows).
#
#   cmake -DBINARY=<program> -DMARKERS=<regex> -P CheckReleaseClean.cmake
#
# BINARY: the program to look in. MARKERS: a regular expression of the texts that must not be in
# it. tests/CMakeLists.txt runs this on oxcam-gui and oxcam-cli, and on oxcam-gui-test, which
# must be found to hold them (the check finds what it looks for).

if(NOT BINARY OR NOT MARKERS)
    message(FATAL_ERROR "CheckReleaseClean: give -DBINARY=<program> and -DMARKERS=<regex>")
endif()
if(NOT EXISTS "${BINARY}")
    message(FATAL_ERROR "CheckReleaseClean: ${BINARY} does not exist")
endif()

set(found "")
foreach(encoding UTF-8 UTF-16LE)
    file(STRINGS "${BINARY}" hits REGEX "${MARKERS}" ENCODING ${encoding})
    foreach(hit IN LISTS hits)
        string(REGEX MATCH "${MARKERS}" marker "${hit}")
        list(APPEND found "${marker}")
    endforeach()
endforeach()
list(REMOVE_DUPLICATES found)

get_filename_component(name "${BINARY}" NAME)
if(found)
    list(JOIN found ", " text)
    message(FATAL_ERROR
        "CheckReleaseClean: ${name} holds test code (${text}). Test hooks, test-only options and "
        "test-only methods belong in tests/ (CONTRIBUTING.md, section 5; ADR-0009).")
endif()
message(STATUS "CheckReleaseClean: ${name} has no test code")
