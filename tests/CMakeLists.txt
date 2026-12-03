# SPDX-FileCopyrightText: OxCAM contributors
# SPDX-License-Identifier: GPL-3.0-or-later

# Code only the tests use (comparisons, sample builders) lives here, so it is never built into
# the programs: every ocam_* library is static and ships in them. ocam_add_test links
# ocam_test_support; the document-level helpers are linked where they are used.
add_library(ocam_test_support STATIC support/ToolpathCompare.cpp)
target_include_directories(ocam_test_support PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/support)
target_link_libraries(ocam_test_support PUBLIC ocam::toolpath)
ocam_set_warnings(ocam_test_support)
ocam_enable_sanitizers(ocam_test_support)

add_library(ocam_test_support_document STATIC support/HolesThatFit.cpp support/ViseTemplate.cpp)
target_include_directories(ocam_test_support_document PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/support)
target_link_libraries(ocam_test_support_document PUBLIC ocam::document PRIVATE ocam::strategies)
ocam_set_warnings(ocam_test_support_document)
ocam_enable_sanitizers(ocam_test_support_document)

add_subdirectory(fixtures/gen)
add_subdirectory(support/capped-run)
add_subdirectory(unit/foundation)
add_subdirectory(unit/geom2d)
add_subdirectory(unit/geom3d)
add_subdirectory(unit/cad)
add_subdirectory(unit/tooling)
add_subdirectory(unit/toolpath)
add_subdirectory(unit/strategies)
add_subdirectory(unit/machine)
add_subdirectory(unit/sim)
add_subdirectory(unit/post)
add_subdirectory(unit/document)
if(TARGET oxcam_gui_lib)
    add_subdirectory(gui)
endif()

# Every version has its section in CHANGELOG.md, which the start hub shows (README.md, Releasing).
add_test(NAME release.changelog_describes_version
    COMMAND ${CMAKE_COMMAND} -DCHANGELOG=${PROJECT_SOURCE_DIR}/CHANGELOG.md
            -DVERSION=${PROJECT_VERSION}
            -P ${PROJECT_SOURCE_DIR}/cmake/CheckChangelog.cmake)
set_tests_properties(release.changelog_describes_version PROPERTIES LABELS release)

# The library layering in cmake/ModuleGraph.cmake must accept legal edges and reject illegal ones.
foreach(case allowed_layering allowed_occt_in_cad)
    add_test(NAME modulegraph.${case}
        COMMAND ${CMAKE_COMMAND} -DSOURCE_DIR=${PROJECT_SOURCE_DIR} -DCASE=${case}
                -P ${CMAKE_CURRENT_SOURCE_DIR}/cmake/ModuleGraphCase.cmake)
    set_tests_properties(modulegraph.${case} PROPERTIES LABELS modulegraph)
endforeach()

foreach(case upward_edge skip_layer occt_outside_cad qt_in_library unknown_module)
    add_test(NAME modulegraph.rejects_${case}
        COMMAND ${CMAKE_COMMAND} -DSOURCE_DIR=${PROJECT_SOURCE_DIR} -DCASE=${case}
                -P ${CMAKE_CURRENT_SOURCE_DIR}/cmake/ModuleGraphCase.cmake)
    set_tests_properties(modulegraph.rejects_${case} PROPERTIES
        PASS_REGULAR_EXPRESSION "ModuleGraph:"
        LABELS modulegraph)
endforeach()
