# SPDX-FileCopyrightText: OxCAM contributors
# SPDX-License-Identifier: GPL-3.0-or-later

ocam_add_test(cad
    SOURCES
        AssemblyTest.cpp
        BoundsTest.cpp
        DatumTest.cpp
        EdgeLoopAroundTest.cpp
        EdgePathTest.cpp
        HoleSpanTest.cpp
        ImportTest.cpp
        RevolveTest.cpp
        SectionFeatureTest.cpp
        SubShapeGeometryTest.cpp)

target_include_directories(test_cad PRIVATE ${PROJECT_SOURCE_DIR}/tests/fixtures/gen)
target_compile_definitions(
    test_cad PRIVATE OCAM_FIXTURE_DIR="${OCAM_FIXTURE_DIR}"
                     OCAM_STEP_REGRESSIONS="${PROJECT_SOURCE_DIR}/tests/fuzz/regressions/step")
add_dependencies(test_cad fixtures)
