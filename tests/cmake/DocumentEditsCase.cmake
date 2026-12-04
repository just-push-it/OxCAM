# SPDX-FileCopyrightText: OxCAM contributors
# SPDX-License-Identifier: GPL-3.0-or-later
#
# cmake/CheckDocumentEdits.cmake must reject a way around the commands: a copy of Document.hpp
# and a program with one (CASE), checked like the real tree.
#
#   cmake -DSOURCE_DIR=<repo> -DWORK_DIR=<dir> -DCASE=<case> -P DocumentEditsCase.cmake

cmake_minimum_required(VERSION 3.25)

set(header_rel "libs/document/include/ocam/document/Document.hpp")
file(READ "${SOURCE_DIR}/${header_rel}" header)
file(REMOVE_RECURSE "${WORK_DIR}")
file(WRITE "${WORK_DIR}/apps/app/Main.cpp" "#include <ocam/document/Commands.hpp>\n")
if(CASE STREQUAL "probe_in_app")
    file(WRITE "${WORK_DIR}/apps/app/Edit.cpp"
         "#include \"DocumentProbe.hpp\"\nvoid f(Doc& d) { ocam::test::edit(d); }\n")
elseif(CASE STREQUAL "modify_public")
    string(REPLACE "\nprivate:" "\npublic:" header "${header}")
elseif(CASE STREQUAL "add_setup_public")
    string(REPLACE "\n    Uuid addSetup(" "\npublic:\n    Uuid addSetup(" header
                   "${header}")
elseif(CASE STREQUAL "probe_in_inl")
    file(WRITE "${WORK_DIR}/libs/view/src/Edit.inl" "void f(Doc& d) { DocumentEditor::modify(d); }\n")
elseif(CASE STREQUAL "new_public_mutator")
    # A public function that changes the project, added beside undo().
    string(REPLACE "\n    void undo();" "\n    void undo();\n    void rename(const std::string& name);"
                   header "${header}")
elseif(CASE STREQUAL "extra_friend")
    string(REPLACE "    friend class DocumentEditor;"
                   "    friend class DocumentEditor;\n    friend class gui::MainWindow;" header
                   "${header}")
else()
    message(FATAL_ERROR "unknown CASE '${CASE}'")
endif()
file(WRITE "${WORK_DIR}/${header_rel}" "${header}")
set(SOURCE_DIR "${WORK_DIR}")
include("${CMAKE_CURRENT_LIST_DIR}/../../cmake/CheckDocumentEdits.cmake")
