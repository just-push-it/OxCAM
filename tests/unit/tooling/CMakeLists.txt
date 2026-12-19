# SPDX-FileCopyrightText: OxCAM contributors
# SPDX-License-Identifier: GPL-3.0-or-later

ocam_add_test(tooling
    SOURCES
        FusionImportTest.cpp
        LibraryIoTest.cpp
        PresetFormulaTest.cpp
        ToolTest.cpp)

target_compile_definitions(test_tooling PRIVATE
    OCAM_SAMPLE_TOOL_LIBRARY="${PROJECT_SOURCE_DIR}/data/tool-libraries/sample-metric.ocamtools"
    OCAM_TOOL_LIBRARY_V6="${PROJECT_SOURCE_DIR}/tests/fixtures/toollib-v6/sample-metric.ocamtools")
