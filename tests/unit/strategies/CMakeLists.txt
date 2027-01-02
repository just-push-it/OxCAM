# SPDX-FileCopyrightText: OxCAM contributors
# SPDX-License-Identifier: GPL-3.0-or-later

ocam_add_test(strategies
    SOURCES
        AvoidanceTest.cpp
        AvoidReachTest.cpp
        BackEdgeTest.cpp
        ClearingTest.cpp
        ContactPointTest.cpp
        EngagementClearingTest.cpp
        HoleOpsTest.cpp
        LevelTracingTest.cpp
        MultiAxisTest.cpp
        PocketFloorsTest.cpp
        PocketOpenTest.cpp
        PocketPropertyTest.cpp
        RotaryContourTest.cpp
        RotaryGrooveTest.cpp
        ProbingTest.cpp
        SmoothRoughingTest.cpp
        StrategiesTest.cpp
        SurfaceTest.cpp
        TraceTest.cpp
        SwarfTest.cpp
        StrategyTestUtil.cpp)

# The clearing of a level is internal to the strategies library: its tests read the private headers.
target_include_directories(test_strategies PRIVATE ${PROJECT_SOURCE_DIR}/libs/strategies/src)
target_compile_definitions(test_strategies PRIVATE OCAM_GOLDEN_DIR="${PROJECT_SOURCE_DIR}/tests/golden")
