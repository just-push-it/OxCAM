# SPDX-FileCopyrightText: OxCAM contributors
# SPDX-License-Identifier: GPL-3.0-or-later
#
# Every edit of a project outside libs/document is a command (ADR-0010 section 1): Document's
# modify() and its other editing functions are private, open to the command layer
# (DocumentEditor, libs/document/src) and to the tests (test::DocumentProbe, tests/support) only.
# This keeps it so: modify() stays private, Document has no other friend, and nothing in the
# programs, the bindings or another library names either way in.
#
#   cmake -DSOURCE_DIR=<repo> -P CheckDocumentEdits.cmake

cmake_minimum_required(VERSION 3.25)

set(header_file "${SOURCE_DIR}/libs/document/include/ocam/document/Document.hpp")
file(READ "${header_file}" header)
string(FIND "${header}" "\nprivate:" private_at)
string(FIND "${header}" "void modify(const std::string& label" modify_at)
if(private_at EQUAL -1 OR modify_at EQUAL -1 OR modify_at LESS private_at)
    message(FATAL_ERROR "DocumentEdits: Document::modify must be private (${header_file})")
endif()
string(REGEX MATCHALL "friend [^;]+;" friends "${header}")
if(NOT friends STREQUAL "friend class DocumentEditor;;friend class test::DocumentProbe;")
    message(FATAL_ERROR "DocumentEdits: Document's friends must be DocumentEditor and "
                        "test::DocumentProbe only, not: ${friends}")
endif()

file(GLOB_RECURSE sources LIST_DIRECTORIES false
     "${SOURCE_DIR}/apps/*.cpp" "${SOURCE_DIR}/apps/*.hpp" "${SOURCE_DIR}/apps/*.h"
     "${SOURCE_DIR}/bindings/*.cpp" "${SOURCE_DIR}/bindings/*.hpp"
     "${SOURCE_DIR}/libs/*.cpp" "${SOURCE_DIR}/libs/*.hpp" "${SOURCE_DIR}/libs/*.h")
set(checked 0)
set(bad "")
foreach(source IN LISTS sources)
    file(RELATIVE_PATH rel "${SOURCE_DIR}" "${source}")
    if(rel MATCHES "^libs/document/src/")
        continue() # the command layer itself
    endif()
    math(EXPR checked "${checked} + 1")
    file(STRINGS "${source}" hits REGEX "DocumentEditor|DocumentProbe")
    if(rel STREQUAL "libs/document/include/ocam/document/Document.hpp")
        list(FILTER hits EXCLUDE
             REGEX "^(class DocumentEditor;|class DocumentProbe;|    friend class |    // The)")
    endif()
    if(hits)
        list(APPEND bad "${rel}")
    endif()
endforeach()
if(bad)
    list(JOIN bad ", " bad)
    message(FATAL_ERROR "DocumentEdits: edits that are not commands, in ${bad}: a GUI or other "
                        "edit runs a command (ocam/document/Commands.hpp)")
endif()
message("Document edits: ${checked} files checked, all by command")
