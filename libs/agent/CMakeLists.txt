# SPDX-FileCopyrightText: OxCAM contributors
# SPDX-License-Identifier: GPL-3.0-or-later

# What agents use (ADR-0010): the reports of oxcam-cli's subcommands, the MCP server that
# oxcam-cli serves on stdio and the GUI on its local socket, and how `mcp --attach` finds a
# window. No Qt and no OpenCASCADE of its own (cmake/ModuleGraph.cmake).

ocam_add_library(agent
    SOURCES
        src/Bridge.cpp
        src/Endpoint.cpp
        src/McpServer.cpp
        src/Reports.cpp
    PUBLIC_DEPS
        ocam::foundation
        ocam::cad
        ocam::document
    PRIVATE_DEPS
        ocam::tooling
        ocam::machine
        ocam::post
        ocam::view)
if(WIN32)
    # The endpoint folder's and pipe's security (advapi32) and the pipe name's random part.
    target_link_libraries(ocam_agent PRIVATE advapi32 bcrypt)
endif()
