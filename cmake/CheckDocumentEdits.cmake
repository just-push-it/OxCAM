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
# Each editing function is declared in class Document under private: (the access in force where
# its declaration starts), and each is there.
set(editing modify addImportedModel addImportedFixture removeModel replaceModel importModel
    addSetup)
string(REPLACE ";" "<semicolon>" body "${header}")
string(REPLACE "\n" ";" lines "${body}")
set(in_class FALSE)
set(access "")
set(found "")
set(public_edits "")
foreach(line IN LISTS lines)
    if(NOT in_class)
        if(line MATCHES "^class Document[ {]")
            set(in_class TRUE)
            set(access private)
        endif()
        continue()
    endif()
    if(line MATCHES "^};")
        break()
    endif()
    if(line MATCHES "^ *(public|private|protected) *:")
        set(access "${CMAKE_MATCH_1}")
        continue()
    endif()
    foreach(name IN LISTS editing)
        if(line MATCHES "[ *&]${name}\\(" AND NOT line MATCHES "^ *//")
            list(APPEND found ${name})
            if(NOT access STREQUAL "private")
                list(APPEND public_edits ${name})
            endif()
        endif()
    endforeach()
endforeach()
foreach(name IN LISTS editing)
    if(NOT name IN_LIST found)
        message(FATAL_ERROR "DocumentEdits: Document::${name} is not declared in class Document "
                            "(${header_file}): update this check with the header")
    endif()
endforeach()
if(public_edits)
    list(REMOVE_DUPLICATES public_edits)
    message(FATAL_ERROR "DocumentEdits: Document's editing functions must be private, not: "
                        "${public_edits} (${header_file})")
endif()
string(REGEX MATCHALL "friend [^;]+;" friends "${header}")
if(NOT friends STREQUAL "friend class DocumentEditor;;friend class test::DocumentProbe;")
    message(FATAL_ERROR "DocumentEdits: Document's friends must be DocumentEditor and "
                        "test::DocumentProbe only, not: ${friends}")
endif()

file(GLOB_RECURSE sources LIST_DIRECTORIES false
     "${SOURCE_DIR}/apps/*" "${SOURCE_DIR}/bindings/*" "${SOURCE_DIR}/libs/*")
# Every C and C++ source and header (and inline part) of the shipped programs.
list(FILTER sources INCLUDE REGEX "\\.(c|cc|cpp|cxx|c\\+\\+|h|hh|hpp|hxx|h\\+\\+|inl|ipp|tpp|ixx|cppm)$")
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
