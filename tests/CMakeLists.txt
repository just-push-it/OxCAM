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
add_subdirectory(support/png-check)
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
    add_subdirectory(support/agent-endpoint)
    # oxcam-cli mcp --attach through the named pipe or socket a window listens on (ADR-0010
    # section 5): AgentLink on Qt's offscreen platform, with an endpoint folder and settings of
    # the test's own; where GUI tests do not run too (no window shows).
    set(_ocam_endpoint_dir ${PROJECT_BINARY_DIR}/agent-endpoint)
    add_test(NAME cli.mcp_attach_endpoint
        COMMAND ${CMAKE_COMMAND} -E env "XDG_RUNTIME_DIR=${_ocam_endpoint_dir}/runtime"
                "TMP=${_ocam_endpoint_dir}/runtime" "TEMP=${_ocam_endpoint_dir}/runtime"
                QT_QPA_PLATFORM=offscreen
                $<TARGET_FILE:oxcam-agent-endpoint-check> $<TARGET_FILE:oxcam-cli>
                ${OCAM_FIXTURE_DIR}/sample_project.ocam ${_ocam_endpoint_dir}/work)
    set_tests_properties(cli.mcp_attach_endpoint PROPERTIES
        PASS_REGULAR_EXPRESSION "endpoint check: passed"
        FAIL_REGULAR_EXPRESSION "FAILED"
        LABELS cli TIMEOUT 600 RUN_SERIAL TRUE)
    file(MAKE_DIRECTORY ${_ocam_endpoint_dir}/runtime)
    if(NOT WIN32)
        # A runtime folder too deep for a socket's path (sockaddr_un): the endpoints go to
        # /tmp/oxcam-<uid> instead, and everything works the same.
        set(_ocam_deep_runtime
            ${_ocam_endpoint_dir}/deep/a-folder-deep-enough/that-a-socket-path-in-it/would-not-fit-in-sockaddr-un)
        add_test(NAME cli.mcp_attach_endpoint_deep
            COMMAND ${CMAKE_COMMAND} -E env "XDG_RUNTIME_DIR=${_ocam_deep_runtime}"
                    QT_QPA_PLATFORM=offscreen
                    $<TARGET_FILE:oxcam-agent-endpoint-check> $<TARGET_FILE:oxcam-cli>
                    ${OCAM_FIXTURE_DIR}/sample_project.ocam ${_ocam_endpoint_dir}/work-deep)
        set_tests_properties(cli.mcp_attach_endpoint_deep PROPERTIES
            PASS_REGULAR_EXPRESSION "endpoint check: passed"
            FAIL_REGULAR_EXPRESSION "FAILED"
            LABELS cli TIMEOUT 600 RUN_SERIAL TRUE)
        file(MAKE_DIRECTORY ${_ocam_deep_runtime})
    endif()
endif()

# No test code in the shipped programs (ADR-0009): texts that only test code has. Add a marker
# here when test code moves out of a program, so that it cannot come back.
set(OCAM_TEST_CODE_MARKERS
    "smoke-test|screenshot-|settings-dir|check-holder-editor|list-commands|press-shortcut|write-library-strings|quiet-windows|agent-attach-test")
# The test memory cap (tests/support/MemoryCap.cpp). The shipped programs run under it only as
# tests, through oxcam-capped-run (ocam_capped_command).
set(OCAM_MEMORY_CAP_MARKERS "Test stopped|OCAM_MEMORY_CAP_GB")
set(OCAM_RELEASE_MARKERS_oxcam-gui "${OCAM_TEST_CODE_MARKERS}|${OCAM_MEMORY_CAP_MARKERS}")
set(OCAM_RELEASE_MARKERS_oxcam-cli "${OCAM_TEST_CODE_MARKERS}|${OCAM_MEMORY_CAP_MARKERS}")
foreach(program oxcam-gui oxcam-cli)
    if(TARGET ${program})
        add_test(NAME release.no_test_code_${program}
            COMMAND ${CMAKE_COMMAND} -DBINARY=$<TARGET_FILE:${program}>
                    -DMARKERS=${OCAM_RELEASE_MARKERS_${program}}
                    -P ${PROJECT_SOURCE_DIR}/cmake/CheckReleaseClean.cmake)
        set_tests_properties(release.no_test_code_${program} PROPERTIES LABELS release)
    endif()
endforeach()
# The check finds what it looks for: the GUI test program holds the markers.
if(TARGET oxcam-gui-test)
    add_test(NAME release.no_test_code_finds_markers
        COMMAND ${CMAKE_COMMAND} -DBINARY=$<TARGET_FILE:oxcam-gui-test>
                -DMARKERS=${OCAM_TEST_CODE_MARKERS}
                -P ${PROJECT_SOURCE_DIR}/cmake/CheckReleaseClean.cmake)
    set_tests_properties(release.no_test_code_finds_markers PROPERTIES
        PASS_REGULAR_EXPRESSION "oxcam-gui-test[^ ]* holds test code"
        LABELS release)
endif()

# Every version has its section in CHANGELOG.md, which the start hub shows (README.md, Releasing).
add_test(NAME release.changelog_describes_version
    COMMAND ${CMAKE_COMMAND} -DCHANGELOG=${PROJECT_SOURCE_DIR}/CHANGELOG.md
            -DVERSION=${PROJECT_VERSION}
            -P ${PROJECT_SOURCE_DIR}/cmake/CheckChangelog.cmake)
set_tests_properties(release.changelog_describes_version PROPERTIES LABELS release)

# Every edit outside libs/document is a command (ADR-0010): Document's editing functions stay
# private, and the check finds a program that reaches them.
add_test(NAME modulegraph.document_edits
    COMMAND ${CMAKE_COMMAND} -DSOURCE_DIR=${PROJECT_SOURCE_DIR}
            -P ${PROJECT_SOURCE_DIR}/cmake/CheckDocumentEdits.cmake)
set_tests_properties(modulegraph.document_edits PROPERTIES
    PASS_REGULAR_EXPRESSION "Document edits: [0-9]+ files checked, all by command"
    LABELS modulegraph)
foreach(case probe_in_app probe_in_inl modify_public add_setup_public extra_friend)
    add_test(NAME modulegraph.rejects_document_${case}
        COMMAND ${CMAKE_COMMAND} -DSOURCE_DIR=${PROJECT_SOURCE_DIR} -DCASE=${case}
                -DWORK_DIR=${CMAKE_CURRENT_BINARY_DIR}/document-edits/${case}
                -P ${CMAKE_CURRENT_SOURCE_DIR}/cmake/DocumentEditsCase.cmake)
    set_tests_properties(modulegraph.rejects_document_${case} PROPERTIES
        PASS_REGULAR_EXPRESSION "DocumentEdits:"
        LABELS modulegraph)
endforeach()

# The library layering in cmake/ModuleGraph.cmake must accept legal edges and reject illegal ones.
foreach(case allowed_layering allowed_occt_in_cad allowed_occt_in_view)
    add_test(NAME modulegraph.${case}
        COMMAND ${CMAKE_COMMAND} -DSOURCE_DIR=${PROJECT_SOURCE_DIR} -DCASE=${case}
                -P ${CMAKE_CURRENT_SOURCE_DIR}/cmake/ModuleGraphCase.cmake)
    set_tests_properties(modulegraph.${case} PROPERTIES LABELS modulegraph)
endforeach()

foreach(case upward_edge skip_layer occt_outside_cad occt_modelling_in_view qt_in_library
             unknown_module)
    add_test(NAME modulegraph.rejects_${case}
        COMMAND ${CMAKE_COMMAND} -DSOURCE_DIR=${PROJECT_SOURCE_DIR} -DCASE=${case}
                -P ${CMAKE_CURRENT_SOURCE_DIR}/cmake/ModuleGraphCase.cmake)
    set_tests_properties(modulegraph.rejects_${case} PROPERTIES
        PASS_REGULAR_EXPRESSION "ModuleGraph:"
        LABELS modulegraph)
endforeach()

# The link list cannot keep OpenCASCADE's modelling out of view (one include directory): its
# includes are checked too, and no other library may include OpenCASCADE.
add_test(NAME modulegraph.occt_includes
    COMMAND ${CMAKE_COMMAND} -DLIBS_DIR=${PROJECT_SOURCE_DIR}/libs
            -P ${PROJECT_SOURCE_DIR}/cmake/CheckOcctIncludes.cmake)
set_tests_properties(modulegraph.occt_includes PROPERTIES
    PASS_REGULAR_EXPRESSION "OpenCASCADE includes: [0-9]+ checked, all allowed"
    LABELS modulegraph)
foreach(case occt_include_outside_cad shape_access_outside_cad occt_modelling_include_in_view)
    add_test(NAME modulegraph.rejects_${case}
        COMMAND ${CMAKE_COMMAND} -DSOURCE_DIR=${PROJECT_SOURCE_DIR} -DCASE=${case}
                -DWORK_DIR=${CMAKE_CURRENT_BINARY_DIR}/occt-includes/${case}
                -P ${CMAKE_CURRENT_SOURCE_DIR}/cmake/OcctIncludesCase.cmake)
    set_tests_properties(modulegraph.rejects_${case} PROPERTIES
        PASS_REGULAR_EXPRESSION "ModuleGraph: OpenCASCADE included where it may not be"
        LABELS modulegraph)
endforeach()
