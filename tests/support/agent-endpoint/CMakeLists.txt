# SPDX-FileCopyrightText: OxCAM contributors
# SPDX-License-Identifier: GPL-3.0-or-later

# The transport of `oxcam-cli mcp --attach` without a window (the Windows named pipe, a Unix
# domain socket): it listens as OxCAM's window does and drives oxcam-cli against it.
find_package(Qt6 REQUIRED COMPONENTS Network)
ocam_add_executable(oxcam-agent-endpoint-check
    SOURCES main.cpp
    DEPS ocam::agent Qt6::Network)
ocam_add_memory_cap(oxcam-agent-endpoint-check 0)
