# SPDX-FileCopyrightText: OxCAM contributors
# SPDX-License-Identifier: GPL-3.0-or-later

# Runs a shipped program under the test memory cap (ADR-0009); see ocam_capped_command.
add_executable(oxcam-capped-run main.cpp)
target_compile_definitions(oxcam-capped-run PRIVATE
    OCAM_MEMORY_CAP_DEFAULT_GB=${OCAM_TEST_MEMORY_CAP_GB})
ocam_set_warnings(oxcam-capped-run)
ocam_enable_sanitizers(oxcam-capped-run)

if(NOT OCAM_SANITIZERS AND (WIN32 OR CMAKE_SYSTEM_NAME STREQUAL "Linux"))
    add_executable(oxcam-capped-run-runaway runaway.cpp)
    ocam_set_warnings(oxcam-capped-run-runaway)
    ocam_capped_command(capped oxcam-capped-run-runaway)
    add_test(NAME foundation.capped_run COMMAND ${capped})
    # Windows: the launcher reports the cap. Linux: the program sees the allocation refused.
    if(WIN32)
        set(stopped "Test stopped: it reached the memory cap of 1 GB")
    else()
        set(stopped "runaway allocation refused")
    endif()
    set_tests_properties(foundation.capped_run PROPERTIES
        LABELS foundation
        ENVIRONMENT "OCAM_MEMORY_CAP_GB=1"
        PASS_REGULAR_EXPRESSION "${stopped}")
endif()
