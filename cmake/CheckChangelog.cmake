# SPDX-FileCopyrightText: OxCAM contributors
# SPDX-License-Identifier: GPL-3.0-or-later
#
# Fails unless CHANGELOG.md has a section for a version: a "## <version>" heading (or
# "## v<version> ...") with text under it. The start hub shows that section as what is new
# (apps/opencam-gui/StartHub.cpp), so every release must have one (README.md, Releasing).
#
#   cmake -DCHANGELOG=<CHANGELOG.md> -DVERSION=<x.y.z> -P CheckChangelog.cmake
#
# tests/CMakeLists.txt runs this for the project's version; .github/workflows/release.yml runs
# it before publishing a tag.

if(NOT CHANGELOG OR NOT VERSION)
    message(FATAL_ERROR "CheckChangelog: give -DCHANGELOG=<file> and -DVERSION=<x.y.z>")
endif()
if(NOT EXISTS "${CHANGELOG}")
    message(FATAL_ERROR "CheckChangelog: ${CHANGELOG} does not exist")
endif()

string(REGEX REPLACE "^v" "" version "${VERSION}")
string(REPLACE "." "\\." version_regex "${version}")
file(STRINGS "${CHANGELOG}" lines ENCODING UTF-8)

set(inside FALSE)
set(found FALSE)
set(section "")
foreach(line IN LISTS lines)
    if(line MATCHES "^## ")
        if(inside)
            break()
        endif()
        if(line MATCHES "^## v?${version_regex}( |$)")
            set(inside TRUE)
            set(found TRUE)
        endif()
        continue()
    endif()
    if(inside)
        string(APPEND section "${line}\n")
    endif()
endforeach()

string(STRIP "${section}" section)
if(NOT found)
    message(FATAL_ERROR "CheckChangelog: ${CHANGELOG} has no \"## ${version}\" section. Write "
                        "what changed in ${version} there before releasing it (README.md, "
                        "Releasing).")
endif()
if(section STREQUAL "")
    message(FATAL_ERROR "CheckChangelog: the \"## ${version}\" section of ${CHANGELOG} is empty.")
endif()
message(STATUS "CheckChangelog: ${CHANGELOG} describes ${version}")
