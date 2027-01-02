# SPDX-FileCopyrightText: OxCAM contributors
# SPDX-License-Identifier: GPL-3.0-or-later

ocam_add_test(document
    SOURCES
        AvoidReachDocTest.cpp
        AxialLimitsTest.cpp
        BoundaryContainmentTest.cpp
        BackEdgeDocTest.cpp
        BarPullTest.cpp
        CentroidPostTest.cpp
        CollisionTest.cpp
        CommandsTest.cpp
        CornerHolesTest.cpp
        DocumentTest.cpp
        EditsTest.cpp
        CarriedViseTest.cpp
        ContourBottomsTest.cpp
        ContourWallsTest.cpp
        ControlCompensationTest.cpp
        ItemCommandsTest.cpp
        FixturePostTest.cpp
        FloorFacingTest.cpp
        FormulaDocTest.cpp
        FormulaNoToolTest.cpp
        FormulaPlacesTest.cpp
        FormulaScopesTest.cpp
        ProjectVariablesTest.cpp
        TurnedStockTest.cpp
        GenerateTest.cpp
        DrillCycleTest.cpp
        HoleEndsTest.cpp
        HoleSegmentsTest.cpp
        HoleSelectionTest.cpp
        InputKeysTest.cpp
        InsertTest.cpp
        InspectionTest.cpp
        JawTravelTest.cpp
        LegacyFormatTest.cpp
        MachineImportTest.cpp
        MachineStepTest.cpp
        MillLinkTest.cpp
        FoldersTest.cpp
        PatternsTest.cpp
        MoveCopyTest.cpp
        ModelPlacementTest.cpp
        PlacementTest.cpp
        PocketFloorsDocTest.cpp
        PocketOpenDocTest.cpp
        ParallelsTest.cpp
        ProbingTest.cpp
        ProjectLockTest.cpp
        ProjectTest.cpp
        RobustnessTest.cpp
        LatheDefaultsTest.cpp
        LatheHoleTest.cpp
        LatheMachineTest.cpp
        LiveMillTest.cpp
        LatheNoseCompTest.cpp
        LatheSimReportsTest.cpp
        LatheStockTest.cpp
        LatheThreadMillTest.cpp
        SetupSheetTest.cpp
        SimulateTest.cpp
        SketchTest.cpp
        SwarfTest.cpp
        SoftJawReliefTest.cpp
        SoftJawStopsTest.cpp
        SoftJawsTest.cpp
        SmoothStockBench.cpp
        StockDependentTest.cpp
        StockResumeBench.cpp
        ToolDiameterTest.cpp
        TransferTest.cpp
        TurningBench.cpp
        WcsChangeTest.cpp
        WcsTest.cpp
        WorkholdingLinkTest.cpp
        WorkholdingTest.cpp
        WrappedContourTest.cpp
    DEPS
        ocam_test_support_document
        ocam::strategies)

target_include_directories(test_document PRIVATE ${PROJECT_SOURCE_DIR}/tests/fixtures/gen
    ${PROJECT_SOURCE_DIR}/libs/document/src) # InputKeys.hpp
target_compile_definitions(test_document PRIVATE OCAM_FIXTURE_DIR="${OCAM_FIXTURE_DIR}"
    OCAM_SOURCE_DIR="${PROJECT_SOURCE_DIR}" OCAM_GOLDEN_DIR="${PROJECT_SOURCE_DIR}/tests/golden")
add_dependencies(test_document fixtures)
# The lathe simulation times (#281) measure time: alone, not next to the parallel tests.
add_test(NAME document.lathe_thread_simulation_time COMMAND test_document "[simtime]")
set_tests_properties(document.lathe_thread_simulation_time
    PROPERTIES RUN_SERIAL TRUE LABELS "document;perf")
