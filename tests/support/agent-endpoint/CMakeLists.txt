# SPDX-FileCopyrightText: OxCAM contributors
# SPDX-License-Identifier: GPL-3.0-or-later

# The window's side of `oxcam-cli mcp --attach` (AgentLink, the named pipe or socket) without
# OxCAM's main window, on Qt's offscreen platform: it runs where GUI tests do not (Windows).
find_package(Qt6 REQUIRED COMPONENTS Network Widgets)
ocam_add_executable(oxcam-agent-endpoint-check
    SOURCES
        main.cpp
        ${PROJECT_SOURCE_DIR}/tests/gui/probes/Probes.cpp
    DEPS
        oxcam_gui_lib)
target_include_directories(oxcam-agent-endpoint-check PRIVATE
    ${PROJECT_SOURCE_DIR}/tests/gui ${PROJECT_SOURCE_DIR}/tests/support)
if(WIN32)
    target_link_libraries(oxcam-agent-endpoint-check PRIVATE advapi32)
endif()
ocam_add_memory_cap(oxcam-agent-endpoint-check 0)

# Qt's offscreen platform, for this check only (never installed): a shared plugin goes beside
# the check in platforms/, a static one is linked in.
if(TARGET Qt6::QOffscreenIntegrationPlugin)
    get_target_property(_ocam_offscreen_type Qt6::QOffscreenIntegrationPlugin TYPE)
    if(_ocam_offscreen_type STREQUAL "SHARED_LIBRARY" OR _ocam_offscreen_type STREQUAL "MODULE_LIBRARY")
        add_custom_command(TARGET oxcam-agent-endpoint-check POST_BUILD
            COMMAND ${CMAKE_COMMAND} -E make_directory
                    $<TARGET_FILE_DIR:oxcam-agent-endpoint-check>/platforms
            COMMAND ${CMAKE_COMMAND} -E copy_if_different
                    $<TARGET_FILE:Qt6::QOffscreenIntegrationPlugin>
                    $<TARGET_FILE_DIR:oxcam-agent-endpoint-check>/platforms/
            VERBATIM)
    else()
        qt_import_plugins(oxcam-agent-endpoint-check INCLUDE Qt6::QOffscreenIntegrationPlugin)
    endif()
endif()
