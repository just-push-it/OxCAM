# SPDX-FileCopyrightText: OxCAM contributors
# SPDX-License-Identifier: GPL-3.0-or-later

ocam_add_test(agent SOURCES McpServerTest.cpp ReportsTest.cpp)
target_compile_definitions(test_agent PRIVATE OCAM_FIXTURE_DIR="${OCAM_FIXTURE_DIR}")
