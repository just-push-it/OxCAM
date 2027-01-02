# SPDX-FileCopyrightText: OxCAM contributors
# SPDX-License-Identifier: GPL-3.0-or-later

# oxcam-gui-test: the GUI checks, on the application's own code (oxcam_gui_lib). They live
# here, not in oxcam-gui, so that no test code ships (docs/design-log). The options are
# listed at the top of main.cpp.
ocam_add_executable(oxcam-gui-test
    SOURCES
        main.cpp
        AgentAttachCheck.cpp
        AgentAttachCheck.hpp
        AppUpdateCheck.cpp
        AppUpdateCheck.hpp
        CopyHoldersCheck.cpp
        CopyHoldersCheck.hpp
        EditToolCheck.cpp
        EditToolCheck.hpp
        FileOpenCheck.cpp
        FileOpenCheck.hpp
        Focus.cpp
        Focus.hpp
        FormulaFieldsCheck.cpp
        FormulaFieldsCheck.hpp
        HelpMenuCheck.cpp
        HelpMenuCheck.hpp
        HolderEditorCheck.cpp
        HolderEditorCheck.hpp
        InProcessStockCheck.cpp
        InProcessStockCheck.hpp
        InsertCheck.cpp
        InsertCheck.hpp
        InspectionCheck.cpp
        InspectionCheck.hpp
        InspectionDefaultsCheck.cpp
        InspectionDefaultsCheck.hpp
        InspectionPickCheck.cpp
        InspectionPickCheck.hpp
        JawOffsetCheck.cpp
        JawOffsetCheck.hpp
        ParallelsCheck.cpp
        ParallelsCheck.hpp
        SoftJawsCheck.cpp
        SoftJawsCheck.hpp
        JawSets.cpp
        JawSets.hpp
        LatheBlockFieldsCheck.cpp
        LatheBlockFieldsCheck.hpp
        LibrariesMenuCheck.cpp
        LibrariesMenuCheck.hpp
        LibraryHolderCheck.cpp
        LibraryHolderCheck.hpp
        OrbitCheck.cpp
        OrbitCheck.hpp
        ViewResizeCheck.cpp
        ViewResizeCheck.hpp
        GeometryRowsCheck.cpp
        GeometryRowsCheck.hpp
        PickExitCheck.cpp
        PickExitCheck.hpp
        PickWaitsCheck.cpp
        PickWaitsCheck.hpp
        PostCopyCheck.cpp
        PostCopyCheck.hpp
        PostDefaultsCheck.cpp
        PostDefaultsCheck.hpp
        PostDeleteCheck.cpp
        PostDeleteCheck.hpp
        PostEditCheck.cpp
        PostEditCheck.hpp
        PostRenameCheck.cpp
        PostRenameCheck.hpp
        PostsCheckSupport.cpp
        PostsCheckSupport.hpp
        PostsListCheck.cpp
        PostsListCheck.hpp
        PostsScreenshots.cpp
        PostsScreenshots.hpp
        ToolFoldersCheck.cpp
        ToolFoldersCheck.hpp
        ToolTypesCheck.cpp
        ToolTypesCheck.hpp
        ProjectVariablesCheck.cpp
        ProjectVariablesCheck.hpp
        SetupSheetCheck.cpp
        SetupSheetCheck.hpp
        FormulaPlacesCheck.cpp
        FormulaPlacesCheck.hpp
        ModelEyeCheck.cpp
        ModelEyeCheck.hpp
        TreeRenameCheck.cpp
        TreeRenameCheck.hpp
        TreeStockCheck.cpp
        TreeStockCheck.hpp
        TurningSpindleCheck.cpp
        TurningSpindleCheck.hpp
        LoadLimitCheck.cpp
        LoadLimitCheck.hpp
        UnfinishedEditsCheck.cpp
        UnfinishedEditsCheck.hpp
        UnitFieldsCheck.cpp
        UnitFieldsCheck.hpp
        OperationDefaultsCheck.cpp
        OperationDefaultsCheck.hpp
        MenuScreenshot.cpp
        MenuScreenshot.hpp
        WorkholdingTreeCheck.cpp
        WorkholdingTreeCheck.hpp
        WorkholdingUnitsCheck.cpp
        WorkholdingUnitsCheck.hpp
        WrappedPickCheck.cpp
        WrappedPickCheck.hpp
        probes/Probes.cpp
        probes/Probes.hpp
    DEPS
        oxcam_gui_lib
        ocam_test_support_document)
target_include_directories(oxcam-gui-test PRIVATE ${PROJECT_SOURCE_DIR}/tests/support)
# main.cpp holds most of the checks: past the 65,536 sections of an MSVC object file (C1128).
if(MSVC)
    set_source_files_properties(main.cpp PROPERTIES COMPILE_OPTIONS /bigobj)
endif()
# Qt's offscreen platform, for gui.formula_fields (never installed): a shared plugin goes beside
# the program in platforms/, a static one is linked in.
find_package(Qt6 REQUIRED COMPONENTS Widgets)
if(TARGET Qt6::QOffscreenIntegrationPlugin)
    get_target_property(_ocam_offscreen_type Qt6::QOffscreenIntegrationPlugin TYPE)
    if(_ocam_offscreen_type STREQUAL "SHARED_LIBRARY" OR _ocam_offscreen_type STREQUAL "MODULE_LIBRARY")
        add_custom_command(TARGET oxcam-gui-test POST_BUILD
            COMMAND ${CMAKE_COMMAND} -E make_directory $<TARGET_FILE_DIR:oxcam-gui-test>/platforms
            COMMAND ${CMAKE_COMMAND} -E copy_if_different
                    $<TARGET_FILE:Qt6::QOffscreenIntegrationPlugin>
                    $<TARGET_FILE_DIR:oxcam-gui-test>/platforms/
            VERBATIM)
    else()
        qt_import_plugins(oxcam-gui-test INCLUDE Qt6::QOffscreenIntegrationPlugin)
    endif()
endif()
ocam_add_memory_cap(oxcam-gui-test 0)
set_target_properties(oxcam-gui-test PROPERTIES AUTOMOC ON)
# Runs from bin/ beside oxcam-gui, which copies Qt's platform plugin there.
add_dependencies(oxcam-gui-test oxcam-gui)
set(OCAM_GUI_SOURCE_DIR ${PROJECT_SOURCE_DIR}/apps/oxcam-gui)

# Needs a display (use xvfb-run on headless Linux). Label "gui" so CI can select it.
add_test(NAME gui.smoke_test
    COMMAND oxcam-gui-test --smoke-test ${OCAM_FIXTURE_DIR}/hole_plate.step)
set_tests_properties(gui.smoke_test PROPERTIES LABELS gui TIMEOUT 120)
add_test(NAME gui.smoke_test_project
    COMMAND oxcam-gui-test --smoke-test ${OCAM_FIXTURE_DIR}/sample_project.ocam)
set_tests_properties(gui.smoke_test_project PROPERTIES LABELS gui TIMEOUT 120)
# oxcam-cli render draws what the GUI's 3D view shows (ADR-0010 section 5).
add_test(NAME gui.render_as_screenshot
    COMMAND ${CMAKE_COMMAND} -DLAUNCHER=$<TARGET_FILE:oxcam-capped-run>
            -DCLI=$<TARGET_FILE:oxcam-cli> -DPNG_CHECK=$<TARGET_FILE:oxcam-png-check>
            -DGUI_TEST=$<TARGET_FILE:oxcam-gui-test>
            -DPROJECT=${OCAM_FIXTURE_DIR}/sample_project.ocam -DOPERATION=Pocket
            -DWORK_DIR=${PROJECT_BINARY_DIR}/render-as-screenshot
            -DREQUIRED=${OCAM_TESTS_REQUIRE_RENDER}
            -P ${PROJECT_SOURCE_DIR}/tests/cmake/Render.cmake)
set_tests_properties(gui.render_as_screenshot PROPERTIES
    PASS_REGULAR_EXPRESSION "render: checked"
    SKIP_REGULAR_EXPRESSION "render skipped"
    LABELS gui TIMEOUT 300)
# A project that has never been simulated is solid in the 3D view, not lines (#517).
add_test(NAME gui.solid_without_simulation
    COMMAND ${CMAKE_COMMAND} -DPNG_CHECK=$<TARGET_FILE:oxcam-png-check>
            -DGUI_TEST=$<TARGET_FILE:oxcam-gui-test>
            -DPROJECT=${PROJECT_SOURCE_DIR}/tests/perf/projects/block_2d.ocam
            -DWORK_DIR=${PROJECT_BINARY_DIR}/gui-solid
            -P ${PROJECT_SOURCE_DIR}/tests/cmake/RenderSolid.cmake)
set_tests_properties(gui.solid_without_simulation PROPERTIES
    PASS_REGULAR_EXPRESSION "solid: checked"
    LABELS gui TIMEOUT 300)
# The sample project simulated and shown.
add_test(NAME gui.smoke_test_simulation
    COMMAND oxcam-gui-test --smoke-test ${OCAM_FIXTURE_DIR}/sample_project.ocam
            --screenshot-sim ${PROJECT_BINARY_DIR}/sample_project_sim.png)
set_tests_properties(gui.smoke_test_simulation PROPERTIES LABELS gui TIMEOUT 300)
# The heavy simulations below run at this ray spacing, not the panel's Auto (about 1/800 of the
# stock's size), which took minutes on CI's runners. They check that the simulation runs and
# shows; the CLI and document tests check the simulated stock against the part.
set(OCAM_GUI_SIM_RESOLUTION 0.25)
# 3D finishing (DL-0080): the pocket's fillets cleaned up by pencil passes after a larger
# ball, and the dome finished steep and shallow.
add_test(NAME gui.simulation_pencil
    COMMAND oxcam-gui-test --smoke-test ${OCAM_FIXTURE_DIR}/fillet_pocket_project.ocam
            --sim-resolution ${OCAM_GUI_SIM_RESOLUTION}
            --screenshot-sim ${PROJECT_BINARY_DIR}/fillet_pocket_sim.png)
add_test(NAME gui.simulation_steep_shallow
    COMMAND oxcam-gui-test --smoke-test ${OCAM_FIXTURE_DIR}/dome_steep_shallow_project.ocam
            --sim-resolution ${OCAM_GUI_SIM_RESOLUTION}
            --screenshot-sim ${PROJECT_BINARY_DIR}/dome_steep_shallow_sim.png)
set_tests_properties(gui.simulation_pencil gui.simulation_steep_shallow
    PROPERTIES LABELS gui TIMEOUT 300)
# The stock display (DL-0040) during a milling operation and during a turning one.
add_test(NAME gui.smoke_test_simulation_smooth_milled
    COMMAND oxcam-gui-test --smoke-test ${OCAM_FIXTURE_DIR}/sample_project.ocam
            --screenshot-sim ${PROJECT_BINARY_DIR}/sample_project_smooth_mid_pocket.png
            --sim-position 1:90)
add_test(NAME gui.smoke_test_simulation_smooth_turned
    COMMAND oxcam-gui-test --smoke-test ${OCAM_FIXTURE_DIR}/shaft_project.ocam
            --screenshot-sim ${PROJECT_BINARY_DIR}/shaft_project_smooth_mid_rough.png
            --sim-position 1:20)
# The toolpath trail over the stock part-way through the pocket.
add_test(NAME gui.simulation_trail
    COMMAND oxcam-gui-test --smoke-test ${OCAM_FIXTURE_DIR}/sample_project.ocam
            --screenshot-sim ${PROJECT_BINARY_DIR}/sample_project_sim_trail.png
            --sim-position 1:90 --sim-paths trail:40)
# Between operations (DL-0099): just after the facing, its tool on its way up to the tool change
# position; then the pocket's tool coming down to the pocket's start (6.06 s of moves).
add_test(NAME gui.simulation_between_up
    COMMAND oxcam-gui-test --smoke-test ${OCAM_FIXTURE_DIR}/sample_project.ocam
            --sim-position 1:0 --sim-between 0.05
            --screenshot-sim ${PROJECT_BINARY_DIR}/sample_project_between_up.png)
set_tests_properties(gui.simulation_between_up PROPERTIES LABELS gui TIMEOUT 300
    PASS_REGULAR_EXPRESSION "between: [0-9.]+ s of moves, tip [-0-9. ]+, last tool")
add_test(NAME gui.simulation_between_down
    COMMAND oxcam-gui-test --smoke-test ${OCAM_FIXTURE_DIR}/sample_project.ocam
            --sim-position 1:0 --sim-between 5.95
            --screenshot-sim ${PROJECT_BINARY_DIR}/sample_project_between_down.png)
set_tests_properties(gui.simulation_between_down PROPERTIES LABELS gui TIMEOUT 300
    PASS_REGULAR_EXPRESSION "between: [0-9.]+ s of moves, tip [-0-9. ]+, next tool")
# A new project while simulating leaves simulation mode.
add_test(NAME gui.simulation_new_project
    COMMAND oxcam-gui-test --smoke-test ${OCAM_FIXTURE_DIR}/sample_project.ocam
            --screenshot-sim ${PROJECT_BINARY_DIR}/unused_sim.png --sim-new-project-test)
set_tests_properties(gui.simulation_trail gui.simulation_new_project
    PROPERTIES LABELS gui TIMEOUT 300)
# A preference for the cell display, which has gone, loads without complaint.
file(WRITE ${PROJECT_BINARY_DIR}/test-settings-cells/OxCAM/OxCAM.ini
     "[simulation]\nstockDisplay=cells\n")
add_test(NAME gui.simulation_old_cells_preference
    COMMAND oxcam-gui-test --settings-dir ${PROJECT_BINARY_DIR}/test-settings-cells
            --smoke-test ${OCAM_FIXTURE_DIR}/shaft_project.ocam
            --screenshot-sim ${PROJECT_BINARY_DIR}/old_cells_preference.png)
set_tests_properties(gui.smoke_test_simulation_smooth_milled
    gui.smoke_test_simulation_smooth_turned gui.simulation_old_cells_preference
    PROPERTIES LABELS gui TIMEOUT 300)
# Turning: the insert shows mid-operation (the shaft's rough turning), and playback moves
# on through the operations with the stock.
add_test(NAME gui.lathe_simulation_insert
    COMMAND oxcam-gui-test --settings-dir ${PROJECT_BINARY_DIR}/test-settings
            --smoke-test ${OCAM_FIXTURE_DIR}/shaft_project.ocam --sim-position 1:40
            --screenshot-sim ${PROJECT_BINARY_DIR}/lathe_simulation_insert.png)
set_tests_properties(gui.lathe_simulation_insert PROPERTIES LABELS gui TIMEOUT 300)
# Drilling on the spindle axis: the drill mid-hole, then the part bored from solid.
# Turning's Heights tab and Stock (#449), the offsets under their references as on a mill.
add_test(NAME gui.turning_heights
    COMMAND oxcam-gui-test --settings-dir ${PROJECT_BINARY_DIR}/test-settings
            --smoke-test ${OCAM_FIXTURE_DIR}/grooved_project.ocam --select-operation 1
            --panel-tab heights --set-choice inner_from=stock
            --expect-params
            clearance_from@heights,clearance_offset@heights,feed_from@heights,feed_offset@heights,outer_from@heights,outer_offset@heights,inner_from@heights,inner_offset@heights,z_front_from@heights,z_front_offset@heights,z_back_from@heights,z_back_offset@heights,stock@settings
            --expect-no-params clearance,z_range,z_front,z_back)
# Facing's rows read along Z: no feed and no diameters.
add_test(NAME gui.turning_heights_face
    COMMAND oxcam-gui-test --settings-dir ${PROJECT_BINARY_DIR}/test-settings
            --smoke-test ${OCAM_FIXTURE_DIR}/grooved_project.ocam --select-operation 0
            --panel-tab heights
            --expect-params clearance_from@heights,z_front_from@heights,z_back_from@heights,stock@settings
            --expect-no-params feed_from,outer_from,inner_from)
set_tests_properties(gui.turning_heights gui.turning_heights_face PROPERTIES LABELS gui TIMEOUT 300)

add_test(NAME gui.lathe_simulation_drill
    COMMAND oxcam-gui-test --settings-dir ${PROJECT_BINARY_DIR}/test-settings
            --smoke-test ${OCAM_FIXTURE_DIR}/bored_project.ocam --sim-position 1:6
            --screenshot-sim ${PROJECT_BINARY_DIR}/lathe_simulation_drill.png)
add_test(NAME gui.lathe_simulation_bored
    COMMAND oxcam-gui-test --settings-dir ${PROJECT_BINARY_DIR}/test-settings
            --smoke-test ${OCAM_FIXTURE_DIR}/bored_project.ocam --sim-position 5:0
            --screenshot-sim ${PROJECT_BINARY_DIR}/lathe_simulation_bored.png)
# A live tool's holes in the stock: the bolt circle part way, the cross holes with the tool in
# one.
add_test(NAME gui.lathe_live_bolt_circle
    COMMAND oxcam-gui-test --settings-dir ${PROJECT_BINARY_DIR}/test-settings
            --smoke-test ${OCAM_FIXTURE_DIR}/live_project.ocam --sim-position 2:16
            --screenshot-sim ${PROJECT_BINARY_DIR}/lathe_live_bolt_circle.png)
add_test(NAME gui.lathe_live_cross_hole
    COMMAND oxcam-gui-test --settings-dir ${PROJECT_BINARY_DIR}/test-settings
            --smoke-test ${OCAM_FIXTURE_DIR}/live_project.ocam --sim-position 3:5
            --screenshot-sim ${PROJECT_BINARY_DIR}/lathe_live_cross_hole.png)
# A bar turned and then milled: the pocket part way, the flat with its tool, the turning after
# it, and the page's Live tool axes.
add_test(NAME gui.lathe_mill_pocket
    COMMAND oxcam-gui-test --settings-dir ${PROJECT_BINARY_DIR}/test-settings
            --smoke-test ${OCAM_FIXTURE_DIR}/millturn_project.ocam --sim-position 2:10
            --sim-resolution ${OCAM_GUI_SIM_RESOLUTION}
            --screenshot-sim ${PROJECT_BINARY_DIR}/lathe_mill_pocket.png)
add_test(NAME gui.lathe_mill_flat
    COMMAND oxcam-gui-test --settings-dir ${PROJECT_BINARY_DIR}/test-settings
            --smoke-test ${OCAM_FIXTURE_DIR}/millturn_project.ocam --sim-position 8:12
            --sim-resolution ${OCAM_GUI_SIM_RESOLUTION}
            --screenshot-sim ${PROJECT_BINARY_DIR}/lathe_mill_flat.png)
add_test(NAME gui.lathe_mill_turned_after
    COMMAND oxcam-gui-test --settings-dir ${PROJECT_BINARY_DIR}/test-settings
            --smoke-test ${OCAM_FIXTURE_DIR}/millturn_project.ocam --sim-position 9:8
            --sim-resolution ${OCAM_GUI_SIM_RESOLUTION}
            --screenshot-sim ${PROJECT_BINARY_DIR}/lathe_mill_turned_after.png)
add_test(NAME gui.lathe_mill_panel
    COMMAND oxcam-gui-test --settings-dir ${PROJECT_BINARY_DIR}/test-settings
            --smoke-test ${OCAM_FIXTURE_DIR}/millturn_project.ocam --select-operation 8
            --screenshot-window ${PROJECT_BINARY_DIR}/lathe_mill_panel.png)
# Live tool axes is on the page: set to polar across the part it is refused, naming it.
add_test(NAME gui.lathe_mill_panel_polar
    COMMAND oxcam-gui-test --settings-dir ${PROJECT_BINARY_DIR}/test-settings
            --smoke-test ${OCAM_FIXTURE_DIR}/millturn_project.ocam --select-operation 8
            --panel-tab settings --set-choice live_axes=polar
            --screenshot-window ${PROJECT_BINARY_DIR}/lathe_mill_panel_polar.png)
# A slot wrapped around a turned diameter: part way and its page.
add_test(NAME gui.lathe_wrap_part_way
    COMMAND oxcam-gui-test --settings-dir ${PROJECT_BINARY_DIR}/test-settings
            --smoke-test ${OCAM_FIXTURE_DIR}/wrapped_project.ocam --sim-position 3:320
            --sim-resolution ${OCAM_GUI_SIM_RESOLUTION}
            --screenshot-sim ${PROJECT_BINARY_DIR}/lathe_wrap_part_way.png)
add_test(NAME gui.lathe_wrap_panel
    COMMAND oxcam-gui-test --settings-dir ${PROJECT_BINARY_DIR}/test-settings
            --smoke-test ${OCAM_FIXTURE_DIR}/wrapped_project.ocam --select-operation 3
            --screenshot-window ${PROJECT_BINARY_DIR}/lathe_wrap_panel.png)
set_tests_properties(gui.lathe_mill_pocket gui.lathe_mill_flat
    gui.lathe_mill_turned_after gui.lathe_mill_panel gui.lathe_mill_panel_polar
    gui.lathe_wrap_part_way gui.lathe_wrap_panel
    PROPERTIES LABELS gui TIMEOUT 300)
# An external thread milled around a boss (DL-0081): part way and its page.
add_test(NAME gui.threadmill_external_part_way
    COMMAND oxcam-gui-test --settings-dir ${PROJECT_BINARY_DIR}/test-settings
            --smoke-test ${OCAM_FIXTURE_DIR}/boss_thread_project.ocam --sim-position 1:9
            --sim-resolution ${OCAM_GUI_SIM_RESOLUTION}
            --screenshot-sim ${PROJECT_BINARY_DIR}/threadmill_external_part_way.png)
add_test(NAME gui.threadmill_external_panel
    COMMAND oxcam-gui-test --settings-dir ${PROJECT_BINARY_DIR}/test-settings
            --smoke-test ${OCAM_FIXTURE_DIR}/boss_thread_project.ocam --select-operation 1
            --screenshot-window ${PROJECT_BINARY_DIR}/threadmill_external_panel.png)
set_tests_properties(gui.threadmill_external_part_way gui.threadmill_external_panel PROPERTIES LABELS gui TIMEOUT 300)
# The operation's page with a live tool: the live tool's speed, and no Live tool of its own
# (live or static is the tool's, DL-0097).
add_test(NAME gui.lathe_live_panel
    COMMAND oxcam-gui-test --settings-dir ${PROJECT_BINARY_DIR}/test-settings
            --smoke-test ${OCAM_FIXTURE_DIR}/live_project.ocam --select-operation 2
            --expect-params cycle@cutting --expect-no-params live_tool,drive
            --screenshot-window ${PROJECT_BINARY_DIR}/lathe_live_panel.png)
add_test(NAME gui.lathe_setup_turret
    COMMAND oxcam-gui-test --settings-dir ${PROJECT_BINARY_DIR}/test-settings
            --smoke-test ${OCAM_FIXTURE_DIR}/live_project.ocam --select-setup
            --screenshot-window ${PROJECT_BINARY_DIR}/lathe_setup_turret.png)
set_tests_properties(gui.lathe_live_bolt_circle gui.lathe_live_cross_hole gui.lathe_live_panel
    gui.lathe_setup_turret
    PROPERTIES LABELS gui TIMEOUT 300)
# Collision detection (DL-0114) on the Heights tab, with the holder clearance; Disabled hides the
# clearance.
add_test(NAME gui.collision_detection
    COMMAND oxcam-gui-test --settings-dir ${PROJECT_BINARY_DIR}/test-settings
            --smoke-test ${OCAM_FIXTURE_DIR}/fixture_project.ocam --select-operation 0
            --expect-params collision_detection@heights,holder_clearance@heights)
add_test(NAME gui.collision_detection_disabled
    COMMAND oxcam-gui-test --settings-dir ${PROJECT_BINARY_DIR}/test-settings
            --smoke-test ${OCAM_FIXTURE_DIR}/fixture_project.ocam --select-operation 0
            --panel-tab heights --set-choice collision_detection=disabled
            --expect-params collision_detection@heights --expect-no-params holder_clearance)
set_tests_properties(gui.collision_detection gui.collision_detection_disabled
    PROPERTIES LABELS gui TIMEOUT 300)
# A contour's holding tabs: their settings are on its page only once Holding tabs is ticked,
# the count or the spacing as placed. Redrawn for the change, the page stays on its
# Settings tab.
add_test(NAME gui.contour_tabs_off
    COMMAND oxcam-gui-test --settings-dir ${PROJECT_BINARY_DIR}/test-settings
            --smoke-test ${OCAM_FIXTURE_DIR}/sample_project.ocam --select-operation 2
            --expect-params tabs
            --expect-no-params tab_placement,tab_count,tab_spacing,tab_width,tab_height,tab_shape)
add_test(NAME gui.contour_tabs_on
    COMMAND oxcam-gui-test --settings-dir ${PROJECT_BINARY_DIR}/test-settings
            --smoke-test ${OCAM_FIXTURE_DIR}/sample_project.ocam --select-operation 2
            --panel-tab settings --set-flag tabs=on
            --expect-params tabs,tab_placement,tab_count,tab_width,tab_height,tab_shape
            --expect-no-params tab_spacing)
add_test(NAME gui.contour_tabs_by_spacing
    COMMAND oxcam-gui-test --settings-dir ${PROJECT_BINARY_DIR}/test-settings
            --smoke-test ${OCAM_FIXTURE_DIR}/sample_project.ocam --select-operation 2
            --set-flag tabs=on --set-choice tab_placement=spacing
            --expect-params tab_spacing --expect-no-params tab_count)
set_tests_properties(gui.contour_tabs_off gui.contour_tabs_on gui.contour_tabs_by_spacing
    PROPERTIES LABELS gui TIMEOUT 300)
# The machining boundary (DL-0103) on the Geometry tab: 3D roughing and finishing have none by
# default (#141), so nothing else of it shows; the part's silhouette shows its side, tool
# containment and offset but no faces; selected contours show their list; finishing with
# Selected faces shows the face list.
add_test(NAME gui.boundary_rough_none
    COMMAND oxcam-gui-test --settings-dir ${PROJECT_BINARY_DIR}/test-settings
            --smoke-test ${OCAM_FIXTURE_DIR}/dome_project.ocam --select-operation 0
            --expect-params boundary@geometry
            --expect-no-params boundary_tool,boundary_contact,boundary_offset,operationGeometryList)
add_test(NAME gui.boundary_rough_silhouette
    COMMAND oxcam-gui-test --settings-dir ${PROJECT_BINARY_DIR}/test-settings
            --smoke-test ${OCAM_FIXTURE_DIR}/dome_project.ocam --select-operation 0
            --panel-tab geometry --set-choice boundary=silhouette
            --expect-params boundary@geometry,boundary_contact@geometry,boundary_tool@geometry,boundary_offset@geometry
            --expect-no-params operationGeometryList)
# Use contact point (DL-0129): the containment no longer applies, so it does not show.
add_test(NAME gui.boundary_contact_point
    COMMAND oxcam-gui-test --settings-dir ${PROJECT_BINARY_DIR}/test-settings
            --smoke-test ${OCAM_FIXTURE_DIR}/dome_project.ocam --select-operation 2
            --panel-tab geometry --set-choice boundary=silhouette --set-flag boundary_contact=on
            --expect-params boundary@geometry,boundary_contact@geometry,boundary_offset@geometry
            --expect-no-params boundary_tool,operationGeometryList)
add_test(NAME gui.boundary_rough_contours
    COMMAND oxcam-gui-test --settings-dir ${PROJECT_BINARY_DIR}/test-settings
            --smoke-test ${OCAM_FIXTURE_DIR}/dome_project.ocam --select-operation 0
            --panel-tab geometry --set-choice boundary=contours
            --expect-params boundary@geometry,boundary_tool@geometry,operationGeometryList@geometry)
add_test(NAME gui.boundary_finish_none
    COMMAND oxcam-gui-test --settings-dir ${PROJECT_BINARY_DIR}/test-settings
            --smoke-test ${OCAM_FIXTURE_DIR}/dome_project.ocam --select-operation 2
            --expect-params boundary@geometry
            --expect-no-params boundary_tool,boundary_contact,boundary_offset,operationGeometryList)
add_test(NAME gui.boundary_finish_faces
    COMMAND oxcam-gui-test --settings-dir ${PROJECT_BINARY_DIR}/test-settings
            --smoke-test ${OCAM_FIXTURE_DIR}/dome_project.ocam --select-operation 2
            --panel-tab geometry --set-choice boundary=faces
            --expect-params boundary@geometry,operationGeometryList@geometry,boundary_tool@geometry
            --screenshot-window ${PROJECT_BINARY_DIR}/boundary_finish_faces.png)
add_test(NAME gui.boundary_rough_sketch
    COMMAND oxcam-gui-test --settings-dir ${PROJECT_BINARY_DIR}/test-settings
            --smoke-test ${OCAM_FIXTURE_DIR}/dome_project.ocam --select-operation 0
            --panel-tab geometry --set-choice boundary=sketch
            --expect-params boundary@geometry,boundary_tool@geometry,boundarySketch@geometry
            --expect-no-params operationGeometryList)
# The sketch mode (DL-0105): draw, snap, relations, dimensions, drag, undo, finish.
add_test(NAME gui.sketch_mode
    COMMAND oxcam-gui-test --settings-dir ${PROJECT_BINARY_DIR}/test-settings
            --quiet-windows --smoke-test ${OCAM_FIXTURE_DIR}/dome_project.ocam
            --sketch-test ${PROJECT_BINARY_DIR}/sketch_mode.png)
set_tests_properties(gui.boundary_rough_none gui.boundary_rough_silhouette gui.boundary_contact_point
    gui.boundary_rough_contours gui.boundary_finish_none gui.boundary_finish_faces
    gui.boundary_rough_sketch
    gui.sketch_mode PROPERTIES LABELS gui TIMEOUT 300)
# The hole operations (issue #20): the cycle, its peck depth and dwell on the Cutting tab; the
# Bottom height measured per hole, the drill's depth mode and the breakthrough on Heights; no
# Settings tab where nothing is left for it (the Haas-style post's smoothing options are not
# for hole operations), but a 2D contour still has its settings and the post's options.
add_test(NAME gui.hole_drill_tabs
    COMMAND oxcam-gui-test --settings-dir ${PROJECT_BINARY_DIR}/test-settings
            --smoke-test ${OCAM_FIXTURE_DIR}/holes_project.ocam --select-operation 0
            --set-choice cycle=peck
            --expect-params cycle@cutting,peck_depth@cutting,dwell@cutting,heightFrom_bottom@heights,depth_mode@heights,breakthrough@heights
            --expect-no-params hole_depth,smoothing
            --expect-tabs cutting,geometry,orientation,heights)
add_test(NAME gui.hole_drill_bottom_from_top
    COMMAND oxcam-gui-test --settings-dir ${PROJECT_BINARY_DIR}/test-settings
            --smoke-test ${OCAM_FIXTURE_DIR}/holes_project.ocam --select-operation 0
            --panel-tab heights --set-choice "heightFrom_bottom=Each hole's top"
            --expect-params heightOffset_bottom@heights,depth_mode@heights
            --expect-no-params breakthrough)
add_test(NAME gui.hole_tap_peck
    COMMAND oxcam-gui-test --settings-dir ${PROJECT_BINARY_DIR}/test-settings
            --smoke-test ${OCAM_FIXTURE_DIR}/holes_project.ocam --select-operation 1
            --set-choice cycle=peck
            --expect-params cycle@cutting,peck_depth@cutting,breakthrough@heights
            --expect-no-params thread_depth
            --expect-tabs cutting,geometry,orientation,heights)
add_test(NAME gui.hole_bore_tabs
    COMMAND oxcam-gui-test --settings-dir ${PROJECT_BINARY_DIR}/test-settings
            --smoke-test ${OCAM_FIXTURE_DIR}/holes_project.ocam --select-operation 2
            --expect-params breakthrough@heights,helix_pitch@settings
            --expect-no-params hole_depth
            --expect-tabs cutting,geometry,orientation,heights,settings)
add_test(NAME gui.contour_post_smoothing
    COMMAND oxcam-gui-test --settings-dir ${PROJECT_BINARY_DIR}/test-settings
            --smoke-test ${OCAM_FIXTURE_DIR}/holes_project.ocam --select-operation 3
            --expect-params postOption_smoothness@settings,postOption_cornerRounding@settings)
# The tap's feed on its Cutting tab (#87): the value the posted G84's F is, with its pitch and
# spindle speed, and again at a new spindle speed.
add_test(NAME gui.hole_tap_feed
    COMMAND oxcam-gui-test --settings-dir ${PROJECT_BINARY_DIR}/test-settings
            --smoke-test ${OCAM_FIXTURE_DIR}/holes_project.ocam --select-operation 1
            --tapping-feed-test)
# An operation's coolant (DL-0116): the Cutting tab lists the machine's coolants and groups, a
# choice is the operation's own until Reset to preset, a coolant the machine lacks is refused.
add_test(NAME gui.operation_coolant
    COMMAND oxcam-gui-test --settings-dir ${PROJECT_BINARY_DIR}/test-settings
            --smoke-test ${OCAM_FIXTURE_DIR}/holes_project.ocam --select-operation 1
            --coolant-test)
# The text of a long check box beside it (the Geometry tab's same-size box): it follows the box's
# enabled state, a click ticks the box, and it goes with the box when the page does (a sanitizer
# build checks the box's destruction).
add_test(NAME gui.check_box_text
    COMMAND oxcam-gui-test --settings-dir ${PROJECT_BINARY_DIR}/test-settings --quiet-windows
            --smoke-test ${OCAM_FIXTURE_DIR}/holes_project.ocam --select-operation 0
            --check-box-text-test)
set_tests_properties(gui.hole_drill_tabs gui.hole_drill_bottom_from_top gui.hole_tap_peck
    gui.hole_tap_feed gui.operation_coolant gui.hole_bore_tabs gui.contour_post_smoothing
    gui.check_box_text PROPERTIES LABELS gui TIMEOUT 300)
# An edit to a setup's first operation (#200): the operations that work on the stock after it
# wait (an hourglass) and the setup is generated in its order, each on the latest stock; an
# edit while the first one runs starts it again and the rest keep waiting.
add_test(NAME gui.stock_wait
    COMMAND oxcam-gui-test --settings-dir ${PROJECT_BINARY_DIR}/test-settings
            --smoke-test ${OCAM_FIXTURE_DIR}/dome_project.ocam --stock-wait-test)
set_tests_properties(gui.stock_wait PROPERTIES LABELS gui TIMEOUT 400)
# An operation's right-click menu > Show Toolpath Data: its moves, one row each, as the
# toolpath holds them, each with a kind of move it must list: milling arcs, a turning finish,
# a canned cycle (one row), a live tool's axis, then one that is refused, and a long toolpath.
add_test(NAME gui.toolpath_data_milling
    COMMAND oxcam-gui-test --settings-dir ${PROJECT_BINARY_DIR}/test-settings
            --smoke-test ${OCAM_FIXTURE_DIR}/sample_project.ocam --select-operation 1
            --toolpath-data-test ${PROJECT_BINARY_DIR}/toolpath_data_milling.png
            --toolpath-data-expect "Arc")
add_test(NAME gui.toolpath_data_turning
    COMMAND oxcam-gui-test --settings-dir ${PROJECT_BINARY_DIR}/test-settings
            --smoke-test ${OCAM_FIXTURE_DIR}/shaft_project.ocam --select-operation 2
            --toolpath-data-test ${PROJECT_BINARY_DIR}/toolpath_data_turning.png
            --toolpath-data-expect "Linear")
add_test(NAME gui.toolpath_data_cycle
    COMMAND oxcam-gui-test --settings-dir ${PROJECT_BINARY_DIR}/test-settings
            --smoke-test ${OCAM_FIXTURE_DIR}/bored_project.ocam --select-operation 1
            --toolpath-data-test ${PROJECT_BINARY_DIR}/toolpath_data_cycle.png
            --toolpath-data-expect "cycle")
add_test(NAME gui.toolpath_data_live
    COMMAND oxcam-gui-test --settings-dir ${PROJECT_BINARY_DIR}/test-settings
            --smoke-test ${OCAM_FIXTURE_DIR}/live_project.ocam --select-operation 3
            --toolpath-data-test ${PROJECT_BINARY_DIR}/toolpath_data_live.png
            --toolpath-data-expect "Linear")
add_test(NAME gui.toolpath_data_refused
    COMMAND oxcam-gui-test --settings-dir ${PROJECT_BINARY_DIR}/test-settings
            --smoke-test ${OCAM_FIXTURE_DIR}/millturn_project.ocam --select-operation 8
            --set-choice live_axes=polar
            --toolpath-data-test ${PROJECT_BINARY_DIR}/toolpath_data_refused.png
            --toolpath-data-expect refused)
add_test(NAME gui.toolpath_data_long
    COMMAND oxcam-gui-test --settings-dir ${PROJECT_BINARY_DIR}/test-settings
            --smoke-test ${OCAM_FIXTURE_DIR}/sample_project.ocam
            --toolpath-data-long ${PROJECT_BINARY_DIR}/toolpath_data_long.png)
# Run times in the project tree, project tools in the picker, the tool library window, and
# F5 opening the simulation at the selected operation's start.
add_test(NAME gui.project_view
    COMMAND oxcam-gui-test --settings-dir ${PROJECT_BINARY_DIR}/test-settings
            --smoke-test ${OCAM_FIXTURE_DIR}/sample_project.ocam
            --project-view-test ${PROJECT_BINARY_DIR}/project_view_tools.png)
# Choosing a library tool for an operation: Select, blue, left of Close, gives it the tool (#43)
# and the preset highlighted, the first with none (#181).
add_test(NAME gui.choose_tool
    COMMAND oxcam-gui-test --settings-dir ${PROJECT_BINARY_DIR}/test-settings-choose-tool
            --smoke-test ${OCAM_FIXTURE_DIR}/sample_project.ocam
            --tool-library ${PROJECT_SOURCE_DIR}/data/tool-libraries/sample-metric.ocamtools
            --choose-tool-test ${PROJECT_BINARY_DIR}/choose_tool.png)
# A hole operation's holes are picked next once it has a tool (#182): a new drilling operation
# given one (Tool list, or Select from library) shows its Geometry tab, picking; the one with
# holes stays on Cutting.
add_test(NAME gui.tool_picks_holes
    COMMAND oxcam-gui-test --settings-dir ${PROJECT_BINARY_DIR}/test-settings-tool-picks-holes
            --quiet-windows --smoke-test ${OCAM_FIXTURE_DIR}/holes_project.ocam
            --tool-library ${PROJECT_SOURCE_DIR}/data/tool-libraries/sample-metric.ocamtools
            --tool-picks-holes-test ${PROJECT_BINARY_DIR}/tool_picks_holes.png)
set_tests_properties(gui.tool_picks_holes PROPERTIES LABELS gui TIMEOUT 300
    PASS_REGULAR_EXPRESSION "tool picks holes: ok")
# The box at the top of the operation's page: hidden on a clean toolpath, the reason when
# it could not be generated.
# The theme: chosen light or dark, the interface shows it, whatever the platform's mode.
add_test(NAME gui.theme_dark
    COMMAND oxcam-gui-test --settings-dir ${PROJECT_BINARY_DIR}/test-settings-theme
            --color-scheme dark --expect-interface dark)
add_test(NAME gui.theme_light
    COMMAND oxcam-gui-test --settings-dir ${PROJECT_BINARY_DIR}/test-settings-theme
            --color-scheme light --expect-interface light)
set_tests_properties(gui.theme_dark gui.theme_light PROPERTIES LABELS gui TIMEOUT 60
    RUN_SERIAL ON)
add_test(NAME gui.toolpath_issues_none
    COMMAND oxcam-gui-test --settings-dir ${PROJECT_BINARY_DIR}/test-settings
            --smoke-test ${OCAM_FIXTURE_DIR}/sample_project.ocam --select-operation 1
            --toolpath-issues-test none)
add_test(NAME gui.toolpath_issues_error
    COMMAND oxcam-gui-test --settings-dir ${PROJECT_BINARY_DIR}/test-settings
            --smoke-test ${OCAM_FIXTURE_DIR}/millturn_project.ocam --select-operation 8
            --set-choice live_axes=polar --toolpath-issues-test error)
set_tests_properties(gui.toolpath_data_milling gui.toolpath_data_turning gui.toolpath_data_cycle
    gui.toolpath_data_live gui.toolpath_data_refused gui.toolpath_data_long gui.project_view
    gui.choose_tool
    gui.toolpath_issues_none gui.toolpath_issues_error
    PROPERTIES LABELS gui TIMEOUT 300)
# Threads in the stock: the shaft's at the end of its pass, and every kind of them.
add_test(NAME gui.lathe_thread_stock
    COMMAND oxcam-gui-test --settings-dir ${PROJECT_BINARY_DIR}/test-settings
            --smoke-test ${OCAM_FIXTURE_DIR}/shaft_project.ocam --sim-position 3:100000
            --screenshot-sim ${PROJECT_BINARY_DIR}/lathe_thread_stock.png)
add_test(NAME gui.lathe_thread_part_way
    COMMAND oxcam-gui-test --settings-dir ${PROJECT_BINARY_DIR}/test-settings
            --smoke-test ${OCAM_FIXTURE_DIR}/shaft_project.ocam --sim-position 3:8
            --screenshot-sim ${PROJECT_BINARY_DIR}/lathe_thread_part_way.png)
add_test(NAME gui.lathe_threads_all_kinds
    COMMAND oxcam-gui-test --settings-dir ${PROJECT_BINARY_DIR}/test-settings
            --smoke-test ${OCAM_FIXTURE_DIR}/threads_project.ocam
            --screenshot-sim ${PROJECT_BINARY_DIR}/lathe_threads_all_kinds.png)
set_tests_properties(gui.lathe_thread_stock gui.lathe_thread_part_way gui.lathe_threads_all_kinds
    PROPERTIES LABELS gui TIMEOUT 300)
# A turning tool's holder in playback: a shank outside, a bar in the bore.
add_test(NAME gui.lathe_holder_outside
    COMMAND oxcam-gui-test --settings-dir ${PROJECT_BINARY_DIR}/test-settings
            --smoke-test ${OCAM_FIXTURE_DIR}/holders_project.ocam --sim-position 2:20
            --screenshot-sim ${PROJECT_BINARY_DIR}/lathe_holder_outside.png)
add_test(NAME gui.lathe_holder_inside
    COMMAND oxcam-gui-test --settings-dir ${PROJECT_BINARY_DIR}/test-settings
            --smoke-test ${OCAM_FIXTURE_DIR}/holders_project.ocam --sim-position 3:10
            --screenshot-sim ${PROJECT_BINARY_DIR}/lathe_holder_inside.png)
set_tests_properties(gui.lathe_holder_outside gui.lathe_holder_inside
    PROPERTIES LABELS gui TIMEOUT 300)
# The second side of a part: the stock as the first side left it, flipped.
add_test(NAME gui.lathe_simulation_flip
    COMMAND oxcam-gui-test --settings-dir ${PROJECT_BINARY_DIR}/test-settings
            --smoke-test ${OCAM_FIXTURE_DIR}/flip_project.ocam --sim-last-setup
            --sim-position 0:0
            --screenshot-sim ${PROJECT_BINARY_DIR}/lathe_simulation_flip.png)
add_test(NAME gui.lathe_simulation_tailstock
    COMMAND oxcam-gui-test --settings-dir ${PROJECT_BINARY_DIR}/test-settings
            --smoke-test ${OCAM_FIXTURE_DIR}/centres_project.ocam --sim-last-setup
            --sim-position 0:20
            --screenshot-sim ${PROJECT_BINARY_DIR}/lathe_simulation_tailstock.png)
set_tests_properties(gui.lathe_simulation_drill gui.lathe_simulation_bored
    gui.lathe_simulation_flip gui.lathe_simulation_tailstock
    PROPERTIES LABELS gui TIMEOUT 300)
# A lathe's machine (DL-0067): the turret, chuck, tailstock and enclosure in playback.
add_test(NAME gui.lathe_machine_rough
    COMMAND oxcam-gui-test --settings-dir ${PROJECT_BINARY_DIR}/test-settings
            --smoke-test ${OCAM_FIXTURE_DIR}/turret_project.ocam --sim-position 1:30
            --screenshot-sim ${PROJECT_BINARY_DIR}/lathe_machine_rough.png)
add_test(NAME gui.lathe_machine_collisions
    COMMAND oxcam-gui-test --settings-dir ${PROJECT_BINARY_DIR}/test-settings
            --smoke-test ${OCAM_FIXTURE_DIR}/turret_collisions_project.ocam --sim-position 1:53
            --screenshot-sim ${PROJECT_BINARY_DIR}/lathe_machine_collisions.png)
add_test(NAME gui.lathe_machine_tailstock
    COMMAND oxcam-gui-test --settings-dir ${PROJECT_BINARY_DIR}/test-settings
            --smoke-test ${OCAM_FIXTURE_DIR}/turret_tailstock_project.ocam --sim-position 0:20
            --screenshot-sim ${PROJECT_BINARY_DIR}/lathe_machine_tailstock.png)
add_test(NAME gui.lathe_machine_sub_spindle
    COMMAND oxcam-gui-test --settings-dir ${PROJECT_BINARY_DIR}/test-settings
            --smoke-test ${OCAM_FIXTURE_DIR}/turret_sub_project.ocam --sim-last-setup
            --sim-position 1:10
            --screenshot-sim ${PROJECT_BINARY_DIR}/lathe_machine_sub_spindle.png)
add_test(NAME gui.lathe_machine_setup_turret
    COMMAND oxcam-gui-test --settings-dir ${PROJECT_BINARY_DIR}/test-settings
            --smoke-test ${OCAM_FIXTURE_DIR}/turret_project.ocam --select-setup
            --screenshot-window ${PROJECT_BINARY_DIR}/lathe_machine_setup_turret.png)
add_test(NAME gui.lathe_machine_live
    COMMAND oxcam-gui-test --settings-dir ${PROJECT_BINARY_DIR}/test-settings
            --smoke-test ${OCAM_FIXTURE_DIR}/turret_live_project.ocam --sim-position 0:5
            --screenshot-sim ${PROJECT_BINARY_DIR}/lathe_machine_live.png)
add_test(NAME gui.lathe_machine_turret_edit
    COMMAND oxcam-gui-test --settings-dir ${PROJECT_BINARY_DIR}/test-settings
            --smoke-test ${OCAM_FIXTURE_DIR}/turret_tailstock_project.ocam --select-setup
            --turret-edit-test
            --screenshot-window ${PROJECT_BINARY_DIR}/lathe_machine_turret_edit.png)
# Tools and blocks put on the turret's stations through the lists' pop-ups, on a turret whose
# odd stations take milling units only (DL-0068).
add_test(NAME gui.lathe_machine_station_tools
    COMMAND oxcam-gui-test --settings-dir ${PROJECT_BINARY_DIR}/test-settings-lathe_machine_station_tools
            --fittings-folder ${PROJECT_BINARY_DIR}/station-tools-library
            --smoke-test ${OCAM_FIXTURE_DIR}/turret_project.ocam --select-setup
            --station-tools-test
            --screenshot-window ${PROJECT_BINARY_DIR}/lathe_machine_station_tools.png)
set_tests_properties(gui.lathe_machine_station_tools PROPERTIES LABELS gui TIMEOUT 300
    PASS_REGULAR_EXPRESSION "station tools test: all ok")
# The turret preview beside the setup page: opened from the turret section, following the
# row chosen in the table and the project, the station's tool brought to the work.
add_test(NAME gui.turret_preview
    COMMAND oxcam-gui-test --settings-dir ${PROJECT_BINARY_DIR}/test-settings-turret_preview
            --fittings-folder ${PROJECT_BINARY_DIR}/turret-preview-library
            --smoke-test ${OCAM_FIXTURE_DIR}/turret_project.ocam --select-setup
            --turret-preview-test
            --screenshot-window ${PROJECT_BINARY_DIR}/turret_preview.png)
set_tests_properties(gui.turret_preview PROPERTIES LABELS gui TIMEOUT 300
    PASS_REGULAR_EXPRESSION "turret preview test: all ok")
# The turret window's station comes round as the turret indexes: past the last station to 1,
# below 1 to the last (#47); a number typed out of range is still refused.
add_test(NAME gui.turret_station_wrap
    COMMAND oxcam-gui-test --settings-dir ${PROJECT_BINARY_DIR}/test-settings-turret_station_wrap
            --smoke-test ${OCAM_FIXTURE_DIR}/turret_project.ocam --select-setup
            --turret-station-wrap-test)
set_tests_properties(gui.turret_station_wrap PROPERTIES LABELS gui TIMEOUT 300
    PASS_REGULAR_EXPRESSION "turret station wrap test: all ok")
# The libraries opened from the setup page's lists (Manage machine library..., Manage
# blocks..., Manage centres...), the page rebuilt after them: a machine used from there; then,
# in a run of its own (the machine library opens once a run), each library closed.
add_test(NAME gui.setup_machine_list
    COMMAND oxcam-gui-test --settings-dir ${PROJECT_BINARY_DIR}/test-settings-setup_machine_list
            --fittings-folder ${PROJECT_BINARY_DIR}/setup-machine-list-library
            --smoke-test ${OCAM_FIXTURE_DIR}/turret_project.ocam --select-setup
            --setup-machine-list-test
            --screenshot-window ${PROJECT_BINARY_DIR}/setup_machine_list.png)
set_tests_properties(gui.setup_machine_list PROPERTIES LABELS gui TIMEOUT 300
    PASS_REGULAR_EXPRESSION "setup machine list test: all ok")
add_test(NAME gui.setup_machine_list_close
    COMMAND oxcam-gui-test --settings-dir ${PROJECT_BINARY_DIR}/test-settings-setup_machine_list_close
            --fittings-folder ${PROJECT_BINARY_DIR}/setup-machine-list-close-library
            --smoke-test ${OCAM_FIXTURE_DIR}/turret_project.ocam --select-setup
            --setup-machine-list-test --setup-machine-list-close
            --screenshot-window ${PROJECT_BINARY_DIR}/setup_machine_list_close.png)
set_tests_properties(gui.setup_machine_list_close PROPERTIES LABELS gui TIMEOUT 300
    PASS_REGULAR_EXPRESSION "setup machine list test: all ok")
# The setup's machine list leaves the built-ins out but the one the setup is on; another
# built-in used for the setup from the machine library (Show built-ins), no copy in the project.
add_test(NAME gui.setup_machine_list_builtin
    COMMAND oxcam-gui-test
            --settings-dir ${PROJECT_BINARY_DIR}/test-settings-setup_machine_list_builtin
            --fittings-folder ${PROJECT_BINARY_DIR}/setup-machine-list-builtin-library
            --smoke-test ${OCAM_FIXTURE_DIR}/turret_project.ocam --select-setup
            --setup-machine-list-test --setup-machine-list-builtin
            --screenshot-window ${PROJECT_BINARY_DIR}/setup_machine_list_builtin.png)
set_tests_properties(gui.setup_machine_list_builtin PROPERTIES LABELS gui TIMEOUT 300
    PASS_REGULAR_EXPRESSION "setup machine list test: all ok")
# The libraries' Show built-ins box (machines, turret blocks and centres, posts), in throwaway
# libraries with settings of its own.
add_test(NAME gui.show_builtins
    COMMAND oxcam-gui-test --settings-dir ${PROJECT_BINARY_DIR}/test-settings-show_builtins
            --show-builtins-test ${OCAM_FIXTURE_DIR}/turret_project.ocam
            --screenshot-window ${PROJECT_BINARY_DIR}/show_builtins.png)
set_tests_properties(gui.show_builtins PROPERTIES LABELS gui TIMEOUT 300
    PASS_REGULAR_EXPRESSION "show built-ins test: all ok")
# The view as the setup's machine stands (DL-0077): a horizontal lathe, the same as a vertical
# lathe, then no machine.
add_test(NAME gui.machine_orientation_view
    COMMAND oxcam-gui-test --settings-dir ${PROJECT_BINARY_DIR}/test-settings
            --smoke-test ${OCAM_FIXTURE_DIR}/turret_project.ocam --select-setup
            --orientation-test
            --screenshot-window ${PROJECT_BINARY_DIR}/machine_orientation_view.png)
set_tests_properties(gui.machine_orientation_view PROPERTIES LABELS gui TIMEOUT 300)
# An operation's orientation turns the setup's WCS only (#90, DL-0105): a face pick leaves the
# origin, a typed Tilt turns it, Reset orientation clears it.
add_test(NAME gui.operation_orientation
    COMMAND oxcam-gui-test --settings-dir ${PROJECT_BINARY_DIR}/test-settings --quiet-windows
            --smoke-test ${OCAM_FIXTURE_DIR}/plate32_project.ocam --operation-orientation-test)
set_tests_properties(gui.operation_orientation PROPERTIES LABELS gui TIMEOUT 300
    PASS_REGULAR_EXPRESSION "operation orientation test: all ok")
# Jaw sets on the chuck's master jaws and soft jaws bored to fit (DL-0069).
add_test(NAME gui.jaws_setup
    COMMAND oxcam-gui-test --settings-dir ${PROJECT_BINARY_DIR}/test-settings
            --smoke-test ${OCAM_FIXTURE_DIR}/chuck_project.ocam --select-setup --jaws-test
            --screenshot-window ${PROJECT_BINARY_DIR}/jaws_setup.png)
set_tests_properties(gui.jaws_setup PROPERTIES LABELS gui TIMEOUT 300
    PASS_REGULAR_EXPRESSION "jaws test: all ok")
# A jaw set's stock set in past its stop, as far as the chuck lets it (#265).
add_test(NAME gui.jaw_offset
    COMMAND oxcam-gui-test --settings-dir ${PROJECT_BINARY_DIR}/test-settings-jaw_offset
            --quiet-windows --smoke-test ${OCAM_FIXTURE_DIR}/chuck_project.ocam --select-setup
            --jaw-offset-test ${PROJECT_BINARY_DIR}/jaw_offset.png)
set_tests_properties(gui.jaw_offset PROPERTIES LABELS gui TIMEOUT 300
    PASS_REGULAR_EXPRESSION "jaw offset test: all ok")
# Parallels in a vise (#557): its sizes in the library, and a setup's choice of them.
add_test(NAME gui.workholding_parallels
    COMMAND oxcam-gui-test --settings-dir ${PROJECT_BINARY_DIR}/test-settings-parallels
            --workholding-folder ${PROJECT_BINARY_DIR}/parallels-library
            --quiet-windows --smoke-test ${OCAM_FIXTURE_DIR}/holes_project.ocam
            --workholding-file ${OCAM_FIXTURE_DIR}/vise.ocamhold
            --parallels-test ${PROJECT_BINARY_DIR}/parallels)
set_tests_properties(gui.workholding_parallels PROPERTIES LABELS gui TIMEOUT 120
    PASS_REGULAR_EXPRESSION "parallels test: all ok")
# Soft jaws for a vise (#558): the library's tick, and Generate in a setup.
add_test(NAME gui.soft_jaws
    COMMAND oxcam-gui-test --settings-dir ${PROJECT_BINARY_DIR}/test-settings-soft-jaws
            --workholding-folder ${PROJECT_BINARY_DIR}/soft-jaws-library
            --quiet-windows --smoke-test ${OCAM_FIXTURE_DIR}/holes_project.ocam
            --soft-jaws-test ${PROJECT_BINARY_DIR}/soft-jaws)
set_tests_properties(gui.soft_jaws PROPERTIES LABELS gui TIMEOUT 300
    PASS_REGULAR_EXPRESSION "soft jaws test: all ok")
# The workholding dialog (DL-0078), its library a folder of the build's own (the test writes
# the same file into it each run).
add_test(NAME gui.workholding_setup
    COMMAND oxcam-gui-test --settings-dir ${PROJECT_BINARY_DIR}/test-settings-workholding_setup
            --workholding-folder ${PROJECT_BINARY_DIR}/workholding-setup-library
            --smoke-test ${OCAM_FIXTURE_DIR}/chuck_project.ocam --select-setup
            --workholding-setup-test
            --screenshot-window ${PROJECT_BINARY_DIR}/workholding_setup.png)
set_tests_properties(gui.workholding_setup PROPERTIES LABELS gui TIMEOUT 300
    PASS_REGULAR_EXPRESSION "workholding setup test: all ok")
# A chuck on a 4-axis mill's faceplate (DL-0100): the setup's "Chuck faces" turns it along A.
add_test(NAME gui.workholding_axis
    COMMAND oxcam-gui-test --settings-dir ${PROJECT_BINARY_DIR}/test-settings-workholding_axis
            --workholding-folder ${OCAM_FIXTURE_DIR}
            --smoke-test ${OCAM_FIXTURE_DIR}/rotary_project.ocam --select-setup
            --workholding-axis-test
            --screenshot-window ${PROJECT_BINARY_DIR}/workholding_axis.png)
set_tests_properties(gui.workholding_axis PROPERTIES LABELS gui TIMEOUT 300
    PASS_REGULAR_EXPRESSION "workholding axis test: all ok")
# Front and Back limits of a rotary operation on its Heights tab (DL-0108, #97).
add_test(NAME gui.rotary_limits
    COMMAND oxcam-gui-test --settings-dir ${PROJECT_BINARY_DIR}/test-settings --quiet-windows
            --smoke-test ${OCAM_FIXTURE_DIR}/rotary_project.ocam --limits-test)
set_tests_properties(gui.rotary_limits PROPERTIES LABELS gui TIMEOUT 300
    PASS_REGULAR_EXPRESSION "limits test: all ok")
# Orbiting the view is a turntable about the point under the cursor, in a mill, a turned WCS, a
# lathe and the simulation: drags in circles never roll the view (#254).
add_test(NAME gui.orbit
    COMMAND oxcam-gui-test --settings-dir ${PROJECT_BINARY_DIR}/test-settings-orbit
            --quiet-windows --smoke-test ${OCAM_FIXTURE_DIR}/rotary_project.ocam --select-setup
            --orbit-test --screenshot-window ${PROJECT_BINARY_DIR}/orbit.png)
set_tests_properties(gui.orbit PROPERTIES LABELS gui TIMEOUT 600
    PASS_REGULAR_EXPRESSION "orbit test: all ok")
# The window resized while the view turns: the 3D view is not left stretched (#584).
add_test(NAME gui.view_resize
    COMMAND oxcam-gui-test --settings-dir ${PROJECT_BINARY_DIR}/test-settings-view_resize
            --quiet-windows --smoke-test ${OCAM_FIXTURE_DIR}/rotary_project.ocam
            --view-resize-test)
set_tests_properties(gui.view_resize PROPERTIES LABELS gui TIMEOUT 120
    PASS_REGULAR_EXPRESSION "view resize test: all ok")
# A wrapped pocket into the chuck on the 4th axis (DL-0106): generated with its places on the
# chuck kept, shown as an error with links, and a link shows the simulation there.
add_test(NAME gui.fixture_hits
    COMMAND oxcam-gui-test --settings-dir ${PROJECT_BINARY_DIR}/test-settings-fixture_hits
            --workholding-folder ${OCAM_FIXTURE_DIR}
            --smoke-test ${OCAM_FIXTURE_DIR}/rotary_project.ocam --select-setup
            --fixture-hits-test
            --screenshot-window ${PROJECT_BINARY_DIR}/fixture_hits.png)
set_tests_properties(gui.fixture_hits PROPERTIES LABELS gui TIMEOUT 600
    PASS_REGULAR_EXPRESSION "fixture hits test: all ok")
# A double-click on a setup shows its isometric view, as Alt+7 does (#79).
add_test(NAME gui.setup_double_click
    COMMAND oxcam-gui-test --settings-dir ${PROJECT_BINARY_DIR}/test-settings --quiet-windows
            --smoke-test ${OCAM_FIXTURE_DIR}/rotary_project.ocam --select-setup
            --setup-double-click-test)
set_tests_properties(gui.setup_double_click PROPERTIES LABELS gui TIMEOUT 300
    PASS_REGULAR_EXPRESSION "setup double-click test: all ok")
# Organizing the program in the project tree (#140): several toolpaths selected, dragged, copied,
# pasted and deleted together; setups dragged.
add_test(NAME gui.tree_organize
    COMMAND oxcam-gui-test --settings-dir ${PROJECT_BINARY_DIR}/test-settings-tree_organize
            --quiet-windows --smoke-test ${OCAM_FIXTURE_DIR}/rotary_project.ocam
            --tree-organize-test)
set_tests_properties(gui.tree_organize PROPERTIES LABELS gui TIMEOUT 300
    PASS_REGULAR_EXPRESSION "tree organize test: all ok")
# Pattern folders (#220): made from the setup's menu, an operation dragged in, the pattern set on
# the folder's page; the tree, the undo steps, the time estimate and the view of the copies.
add_test(NAME gui.pattern_folder
    COMMAND oxcam-gui-test --settings-dir ${PROJECT_BINARY_DIR}/test-settings-pattern_folder
            --quiet-windows --smoke-test ${OCAM_FIXTURE_DIR}/sample_project.ocam
            --pattern-folder-test ${PROJECT_BINARY_DIR}/pattern-folder.png)
set_tests_properties(gui.pattern_folder PROPERTIES LABELS gui TIMEOUT 300
    PASS_REGULAR_EXPRESSION "pattern folder test: all ok")
# The Properties dock at the default window size fits every page, with no horizontal scroll bar
# (#85): a 4th-axis setup with a WCS of an earlier version, and a second setup keeping the vise
# of the first ("Workholding: same as source setup").
add_test(NAME gui.page_width_rotary
    COMMAND oxcam-gui-test --settings-dir ${PROJECT_BINARY_DIR}/test-settings-page_width_rotary
            --quiet-windows --smoke-test ${OCAM_FIXTURE_DIR}/rotary_project.ocam
            --page-width-test ${PROJECT_BINARY_DIR}/page-width-rotary)
set_tests_properties(gui.page_width_rotary PROPERTIES LABELS gui TIMEOUT 300
    PASS_REGULAR_EXPRESSION "page width test: all ok")
add_test(NAME gui.page_width_vise
    COMMAND oxcam-gui-test --settings-dir ${PROJECT_BINARY_DIR}/test-settings-page_width_vise
            --workholding-folder ${OCAM_FIXTURE_DIR} --quiet-windows
            --smoke-test ${OCAM_FIXTURE_DIR}/vise_project.ocam
            --page-width-test ${PROJECT_BINARY_DIR}/page-width-vise)
set_tests_properties(gui.page_width_vise PROPERTIES LABELS gui TIMEOUT 300
    PASS_REGULAR_EXPRESSION "page width test: all ok")
# The side a machine's isometric view looks from: front right or front left (#80).
add_test(NAME gui.isometric_side
    COMMAND oxcam-gui-test --settings-dir ${PROJECT_BINARY_DIR}/test-settings --quiet-windows
            --smoke-test ${OCAM_FIXTURE_DIR}/rotary_project.ocam --select-setup
            --isometric-side-test)
set_tests_properties(gui.isometric_side PROPERTIES LABELS gui TIMEOUT 300
    PASS_REGULAR_EXPRESSION "isometric side test: all ok")
# Alt+7 while simulating an operation turned over on a 4th axis (A at 180°) keeps the machine
# upright, with the work turned on it (#118).
add_test(NAME gui.turned_over_sim
    COMMAND oxcam-gui-test --settings-dir ${PROJECT_BINARY_DIR}/test-settings-turned_over_sim
            --quiet-windows --smoke-test ${OCAM_FIXTURE_DIR}/rotary_project.ocam --select-setup
            --turned-over-sim-test ${PROJECT_BINARY_DIR}/turned_over_sim.png)
set_tests_properties(gui.turned_over_sim PROPERTIES LABELS gui TIMEOUT 600
    PASS_REGULAR_EXPRESSION "turned over simulation test: all ok")
# A setup whose WCS Z is the model's -Z: the simulation opens on the machine upright, and Machine
# fixed, showing the machine and closing carry the camera with the view's frame (#152).
add_test(NAME gui.flipped_wcs_sim
    COMMAND oxcam-gui-test --settings-dir ${PROJECT_BINARY_DIR}/test-settings-flipped_wcs_sim
            --quiet-windows --smoke-test ${OCAM_FIXTURE_DIR}/sample_project.ocam --select-setup
            --flipped-wcs-sim-test ${PROJECT_BINARY_DIR}/flipped_wcs_sim.png)
set_tests_properties(gui.flipped_wcs_sim PROPERTIES LABELS gui TIMEOUT 600
    PASS_REGULAR_EXPRESSION "flipped WCS simulation test: all ok")
# A click on an operation in the tree never moves the view (in one setup; another machine's
# standing still turns it); a double-click orients the view to its tool axis (#129, #448): a
# facing turned over is seen from the tool's side.
add_test(NAME gui.toolpath_orient
    COMMAND oxcam-gui-test --settings-dir ${PROJECT_BINARY_DIR}/test-settings-toolpath_orient
            --quiet-windows --smoke-test ${OCAM_FIXTURE_DIR}/rotary_project.ocam --select-setup
            --toolpath-orient-test ${PROJECT_BINARY_DIR}/toolpath_orient)
set_tests_properties(gui.toolpath_orient PROPERTIES LABELS gui TIMEOUT 300
    PASS_REGULAR_EXPRESSION "toolpath orient test: all ok")
# Tools are listed by number, then name, in the project tree and the tool library window (#86).
add_test(NAME gui.tool_order
    COMMAND oxcam-gui-test --settings-dir ${PROJECT_BINARY_DIR}/test-settings-tool_order
            --quiet-windows --smoke-test ${OCAM_FIXTURE_DIR}/sample_project.ocam --select-setup
            --tool-order-test)
set_tests_properties(gui.tool_order PROPERTIES LABELS gui TIMEOUT 300
    PASS_REGULAR_EXPRESSION "tool order test: all ok")
# A setup keeping its source's vise (DL-0101), then on a 4th axis's faceplate.
add_test(NAME gui.keep_workholding
    COMMAND ${CMAKE_COMMAND} -DGUI=$<TARGET_FILE:oxcam-gui-test>
            -DFIXTURES=${OCAM_FIXTURE_DIR} -DOUT=${PROJECT_BINARY_DIR}/keep-workholding
            -DSETTINGS=${PROJECT_BINARY_DIR}/test-settings-keep_workholding
            -P ${CMAKE_CURRENT_SOURCE_DIR}/KeepWorkholdingTest.cmake)
set_tests_properties(gui.keep_workholding PROPERTIES LABELS gui TIMEOUT 300)
# A WCS turned by a pick on the part leaves the vise, the stock and the work placed on the machine
# by the WCS origin where they are (#70, DL-0103): the window before and after the turn.
add_test(NAME gui.wcs_turn_keeps_vise
    COMMAND oxcam-gui-test --settings-dir ${PROJECT_BINARY_DIR}/test-settings-wcs_turn_keeps_vise
            --workholding-folder ${OCAM_FIXTURE_DIR}
            --smoke-test ${OCAM_FIXTURE_DIR}/vise_project.ocam --select-setup
            --wcs-turn-test ${PROJECT_BINARY_DIR}/wcs_turn)
set_tests_properties(gui.wcs_turn_keeps_vise PROPERTIES LABELS gui TIMEOUT 120
    PASS_REGULAR_EXPRESSION "wcs turn test: all ok")
add_test(NAME gui.workholding_jaws
    COMMAND ${CMAKE_COMMAND} -DGUI=$<TARGET_FILE:oxcam-gui-test>
            -DFIXTURES=${OCAM_FIXTURE_DIR} -DOUT=${PROJECT_BINARY_DIR}/workholding-jaws
            -DSETTINGS=${PROJECT_BINARY_DIR}/test-settings
            -P ${CMAKE_CURRENT_SOURCE_DIR}/WorkholdingJawsTest.cmake)
set_tests_properties(gui.workholding_jaws PROPERTIES LABELS gui TIMEOUT 300)
# The library's list, jaw sets under the chucks they fit (#556).
add_test(NAME gui.workholding_tree
    COMMAND ${CMAKE_COMMAND} -DGUI=$<TARGET_FILE:oxcam-gui-test>
            -DFIXTURES=${OCAM_FIXTURE_DIR} -DOUT=${PROJECT_BINARY_DIR}/workholding-tree
            -DSETTINGS=${PROJECT_BINARY_DIR}/test-settings-workholding-tree
            -P ${CMAKE_CURRENT_SOURCE_DIR}/WorkholdingTreeTest.cmake)
set_tests_properties(gui.workholding_tree PROPERTIES LABELS gui TIMEOUT 300)
# The library's lengths in the default unit, none changed by opening it (#571).
add_test(NAME gui.workholding_units
    COMMAND ${CMAKE_COMMAND} -DGUI=$<TARGET_FILE:oxcam-gui-test>
            -DFIXTURES=${OCAM_FIXTURE_DIR} -DOUT=${PROJECT_BINARY_DIR}/workholding-units
            -DSETTINGS=${PROJECT_BINARY_DIR}/test-settings-workholding-units
            -P ${CMAKE_CURRENT_SOURCE_DIR}/WorkholdingUnitsTest.cmake)
set_tests_properties(gui.workholding_units PROPERTIES LABELS gui TIMEOUT 120)
set_tests_properties(gui.lathe_machine_turret_edit PROPERTIES LABELS gui TIMEOUT 300
    PASS_REGULAR_EXPRESSION "station test: centre ok, station 2 ok, station 1 ok")
set_tests_properties(gui.lathe_machine_rough gui.lathe_machine_collisions
    gui.lathe_machine_tailstock gui.lathe_machine_sub_spindle gui.lathe_machine_setup_turret
    gui.lathe_machine_live
    PROPERTIES LABELS gui TIMEOUT 300)
# Playback from the start of the part-off: its cut, and frames coming.
add_test(NAME gui.lathe_machine_play
    COMMAND oxcam-gui-test --settings-dir ${PROJECT_BINARY_DIR}/test-settings
            --smoke-test ${OCAM_FIXTURE_DIR}/turret_project.ocam --sim-position 3:0
            --sim-play 2 --screenshot-sim ${PROJECT_BINARY_DIR}/lathe_machine_play.png)
set_tests_properties(gui.lathe_machine_play PROPERTIES LABELS gui TIMEOUT 300
    PASS_REGULAR_EXPRESSION "playback: from 3:0 to [0-9]+:[0-9]+, [0-9]+ frames")
add_test(NAME gui.lathe_simulation_play
    COMMAND oxcam-gui-test --settings-dir ${PROJECT_BINARY_DIR}/test-settings
            --smoke-test ${OCAM_FIXTURE_DIR}/shaft_project.ocam --sim-position 1:0
            --sim-play 3 --screenshot-sim ${PROJECT_BINARY_DIR}/lathe_simulation_play.png)
set_tests_properties(gui.lathe_simulation_play PROPERTIES LABELS gui TIMEOUT 300
    PASS_REGULAR_EXPRESSION "playback: from 1:0 to [1-4]:[0-9]+, [0-9]+ frames")
# Play from an operation's start begins at its first move, as the paused frame shows it, with its
# tool (#146); playing into it from the operation before shows the machine's moves between them,
# named: the facing tool's retract and the tool change, then the pocket's tool coming down.
add_test(NAME gui.simulation_play_op_start
    COMMAND oxcam-gui-test --settings-dir ${PROJECT_BINARY_DIR}/test-settings
            --smoke-test ${OCAM_FIXTURE_DIR}/sample_project.ocam --sim-position 1:0
            --sim-play-op-start
            --screenshot-sim ${PROJECT_BINARY_DIR}/simulation_play_op_start.png)
set_tests_properties(gui.simulation_play_op_start PROPERTIES LABELS gui TIMEOUT 300
    PASS_REGULAR_EXPRESSION "across: into 1:[0-9]+, between: Tool change: T[0-9]+ .+ T[0-9]+ \\(last tool\\), .*Moving to the first cut \\(next tool\\)")
# The same on the lathe: the part-off from its start, then the turret's index into it.
add_test(NAME gui.lathe_play_op_start
    COMMAND oxcam-gui-test --settings-dir ${PROJECT_BINARY_DIR}/test-settings
            --smoke-test ${OCAM_FIXTURE_DIR}/turret_project.ocam --sim-position 3:0
            --sim-play-op-start
            --screenshot-sim ${PROJECT_BINARY_DIR}/lathe_play_op_start.png)
set_tests_properties(gui.lathe_play_op_start PROPERTIES LABELS gui TIMEOUT 300
    PASS_REGULAR_EXPRESSION "across: into 3:[0-9]+, between: .*Tool change")
# Stop on collision: playback pauses at each of the turret's collisions in turn, naming it.
add_test(NAME gui.simulation_stop_on_collision
    COMMAND oxcam-gui-test --settings-dir ${PROJECT_BINARY_DIR}/test-settings
            --smoke-test ${OCAM_FIXTURE_DIR}/turret_collisions_project.ocam --sim-position 0:0
            --sim-stop-on-collision
            --screenshot-sim ${PROJECT_BINARY_DIR}/simulation_stop_on_collision.png)
set_tests_properties(gui.simulation_stop_on_collision PROPERTIES LABELS gui TIMEOUT 300
    PASS_REGULAR_EXPRESSION "collision stops: [1-9][0-9]* of [1-9][0-9]*, ended at"
    FAIL_REGULAR_EXPRESSION "stop on collision: ")
# From a collision picked partway (as the list shows it): playback passes it and stops at the
# collisions after it only.
add_test(NAME gui.simulation_stop_on_collision_from
    COMMAND oxcam-gui-test --settings-dir ${PROJECT_BINARY_DIR}/test-settings
            --smoke-test ${OCAM_FIXTURE_DIR}/turret_collisions_project.ocam --sim-position 2:28
            --sim-stop-on-collision
            --screenshot-sim ${PROJECT_BINARY_DIR}/simulation_stop_on_collision_from.png)
set_tests_properties(gui.simulation_stop_on_collision_from PROPERTIES LABELS gui TIMEOUT 300
    PASS_REGULAR_EXPRESSION "collision stops: 2 of 2, ended at"
    FAIL_REGULAR_EXPRESSION "stop on collision: ")
# The playback keys in the 3D view: Right and Left a move, Down and Up to the next and previous
# operation's start, Space plays.
add_test(NAME gui.simulation_keys
    COMMAND oxcam-gui-test --settings-dir ${PROJECT_BINARY_DIR}/test-settings
            --smoke-test ${OCAM_FIXTURE_DIR}/turret_project.ocam --sim-position 1:10 --sim-keys
            --screenshot-sim ${PROJECT_BINARY_DIR}/simulation_keys.png)
set_tests_properties(gui.simulation_keys PROPERTIES LABELS gui TIMEOUT 300
    PASS_REGULAR_EXPRESSION "key Right: 1:11, Left: 1:10, Down: 2:0, Up: 1:0, Right in a field: 1:0, Space: playing, Space: paused"
    FAIL_REGULAR_EXPRESSION "playback keys: ")
# A 2D trace picks single edges: two of the block's top edges meeting at a corner make one
# open chain (DL-0088).
add_test(NAME gui.trace_pick_open_chain
    COMMAND oxcam-gui-test --settings-dir ${PROJECT_BINARY_DIR}/test-settings
            --smoke-test ${OCAM_FIXTURE_DIR}/sample_project.ocam
            --trace-pick-test 50,0,30/100,30,30
            --screenshot-window ${PROJECT_BINARY_DIR}/trace_pick_open_chain.png)
set_tests_properties(gui.trace_pick_open_chain PROPERTIES LABELS gui TIMEOUT 120
    PASS_REGULAR_EXPRESSION "trace edges: 2, chains: 1, open: 1")
# The pick bar's Open contour on a 2D contour: the block's front top edge, its back top edge
# (refused: it does not join) and its right top edge make one open contour, drawn with its side
# and direction, with a side choice and Extend start and end; a double-click, and a Shift-click
# in Contour mode, then add the back edge on its own (#112, #117).
add_test(NAME gui.open_contour_pick
    COMMAND oxcam-gui-test --settings-dir ${PROJECT_BINARY_DIR}/test-settings --quiet-windows
            --smoke-test ${OCAM_FIXTURE_DIR}/sample_project.ocam
            --open-contour-test 50,0,30/50,20,30/100,30,30
            --screenshot-window ${PROJECT_BINARY_DIR}/open_contour_pick.png)
set_tests_properties(gui.open_contour_pick PROPERTIES LABELS gui TIMEOUT 120
    PASS_REGULAR_EXPRESSION "open contour pick: ok")
# Open contour picking fills a gap with the shortest run of edges and never closes the contour
# (#212): the block's front and back top edges, then its left and right ones.
add_test(NAME gui.open_contour_path
    COMMAND oxcam-gui-test --settings-dir ${PROJECT_BINARY_DIR}/test-settings --quiet-windows
            --smoke-test ${OCAM_FIXTURE_DIR}/sample_project.ocam
            --open-contour-path-test 50,0,30/50,60,30/0,30,30/100,30,30
            --screenshot-window ${PROJECT_BINARY_DIR}/open_contour_path.png)
set_tests_properties(gui.open_contour_path PROPERTIES LABELS gui TIMEOUT 120
    PASS_REGULAR_EXPRESSION "open contour path: ok")
# A contour's settings open against the 3D view's left edge, inside it, not over the part, and
# not modal; moved, the next open where they were left while that is on a screen (#149). The
# block's front top edge made an open contour of its own.
add_test(NAME gui.contour_settings_place
    COMMAND oxcam-gui-test --settings-dir ${PROJECT_BINARY_DIR}/test-settings --quiet-windows
            --smoke-test ${OCAM_FIXTURE_DIR}/sample_project.ocam
            --contour-settings-place-test 50,0,30)
set_tests_properties(gui.contour_settings_place PROPERTIES LABELS gui TIMEOUT 120
    PASS_REGULAR_EXPRESSION "contour settings place: ok")
# The Geometry tab of a 2D contour is not cramped (#142): its rows apart, the list's buttons under
# it and apart, Closed and Open one segmented control with Finish under it only while an open
# contour is being built (the block's front top edge), the start point shown once with a reset
# only while one is set. Saves the panel while picking and with a start point.
add_test(NAME gui.geometry_tab_spacing
    COMMAND oxcam-gui-test --settings-dir ${PROJECT_BINARY_DIR}/test-settings --quiet-windows
            --smoke-test ${OCAM_FIXTURE_DIR}/sample_project.ocam
            --geometry-tab-test 50,0,30:${PROJECT_BINARY_DIR}/geometry_tab_spacing.png)
set_tests_properties(gui.geometry_tab_spacing PROPERTIES LABELS gui TIMEOUT 120
    PASS_REGULAR_EXPRESSION "geometry tab: ok")
# Select deselects what is selected in the view and adds nothing (#437); each click while picking
# adds or removes one edge and leaves nothing selected (#112).
add_test(NAME gui.select_adds_then_deselects
    COMMAND oxcam-gui-test --settings-dir ${PROJECT_BINARY_DIR}/test-settings --quiet-windows
            --smoke-test ${OCAM_FIXTURE_DIR}/sample_project.ocam
            --select-adds-test 50,0,30/100,30,30
            --screenshot-window ${PROJECT_BINARY_DIR}/select_adds_then_deselects.png)
set_tests_properties(gui.select_adds_then_deselects PROPERTIES LABELS gui TIMEOUT 120
    PASS_REGULAR_EXPRESSION "select adds then deselects: ok")
# Picking one hole with "Select all holes of the same size" selects the six Ø6 holes drillable
# from the top, on both levels; with "Only on the same Z level" the three on the picked hole's
# level. Each is a row of the Geometry list, removed on its own (#19).
add_test(NAME gui.hole_pick_same_size
    COMMAND oxcam-gui-test --settings-dir ${PROJECT_BINARY_DIR}/test-settings --quiet-windows
            --smoke-test ${OCAM_FIXTURE_DIR}/hole_levels.step
            --hole-pick-test 7.879,12.121,17/0/6
            --screenshot-window ${PROJECT_BINARY_DIR}/hole_pick_same_size.png)
add_test(NAME gui.hole_pick_same_z
    COMMAND oxcam-gui-test --settings-dir ${PROJECT_BINARY_DIR}/test-settings --quiet-windows
            --smoke-test ${OCAM_FIXTURE_DIR}/hole_levels.step
            --hole-pick-test 7.879,12.121,17/1/3
            --screenshot-window ${PROJECT_BINARY_DIR}/hole_pick_same_z.png)
set_tests_properties(gui.hole_pick_same_size PROPERTIES LABELS gui TIMEOUT 120
    PASS_REGULAR_EXPRESSION "holes after Remove: 5")
set_tests_properties(gui.hole_pick_same_z PROPERTIES LABELS gui TIMEOUT 120
    PASS_REGULAR_EXPRESSION "holes after Remove: 2")
# The traces in the simulation (the corner's groove and the ring beside the pocket), and a
# trace's page.
add_test(NAME gui.trace_simulation
    COMMAND oxcam-gui-test --settings-dir ${PROJECT_BINARY_DIR}/test-settings
            --smoke-test ${OCAM_FIXTURE_DIR}/trace_project.ocam
            --screenshot-sim ${PROJECT_BINARY_DIR}/trace_simulation.png)
add_test(NAME gui.trace_panel
    COMMAND oxcam-gui-test --settings-dir ${PROJECT_BINARY_DIR}/test-settings
            --smoke-test ${OCAM_FIXTURE_DIR}/trace_project.ocam --select-operation 2
            --screenshot-window ${PROJECT_BINARY_DIR}/trace_panel.png)
set_tests_properties(gui.trace_simulation gui.trace_panel PROPERTIES LABELS gui TIMEOUT 300)
# Clicking a face of the part selects it (regression: OCCT 8 selection activation).
add_test(NAME gui.pick_face
    COMMAND oxcam-gui-test --smoke-test ${OCAM_FIXTURE_DIR}/sample_project.ocam --pick-test)
set_tests_properties(gui.pick_face PROPERTIES LABELS gui TIMEOUT 120)
# The mouse wheel changes a field only when it has the focus.
add_test(NAME gui.wheel_guard
    COMMAND oxcam-gui-test --smoke-test ${OCAM_FIXTURE_DIR}/sample_project.ocam --select-setup
            --wheel-test)
set_tests_properties(gui.wheel_guard PROPERTIES LABELS gui TIMEOUT 120)
# Fixed stock is placed by a reference and an offset per axis; a cylinder along its axis only.
add_test(NAME gui.stock_position
    COMMAND oxcam-gui-test --settings-dir ${PROJECT_BINARY_DIR}/test-settings
            --smoke-test ${OCAM_FIXTURE_DIR}/sample_project.ocam --select-setup
            --stock-position-test)
set_tests_properties(gui.stock_position PROPERTIES LABELS gui TIMEOUT 120)
# Posting asks for the post and its options, then shows the program; its progress dialog is
# gone by then.
add_test(NAME gui.post
    COMMAND oxcam-gui-test --smoke-test ${OCAM_FIXTURE_DIR}/sample_project.ocam
            --screenshot-post ${PROJECT_BINARY_DIR}/sample_project_post.png
            --screenshot-post-settings ${PROJECT_BINARY_DIR}/sample_project_post_settings.png)
set_tests_properties(gui.post PROPERTIES LABELS gui TIMEOUT 120)
# The Properties panel across the dock's widths, on each of its tabs: fields never squeezed by a
# long label, a page wider than the dock scrolls instead of being cut off.
add_test(NAME gui.panel_widths
    COMMAND oxcam-gui-test --smoke-test ${OCAM_FIXTURE_DIR}/sample_project.ocam
            --select-operation 1 --panel-sweep ${PROJECT_BINARY_DIR}/panel_sweep)
set_tests_properties(gui.panel_widths PROPERTIES LABELS gui TIMEOUT 180)
# The setup page with its Stock settings, and a cylinder's (the 4th-axis bar).
add_test(NAME gui.panel_widths_setup
    COMMAND oxcam-gui-test --smoke-test ${OCAM_FIXTURE_DIR}/sample_project.ocam
            --select-setup --panel-sweep ${PROJECT_BINARY_DIR}/panel_sweep_setup)
set_tests_properties(gui.panel_widths_setup PROPERTIES LABELS gui TIMEOUT 180)
add_test(NAME gui.panel_widths_cylinder
    COMMAND oxcam-gui-test --smoke-test ${OCAM_FIXTURE_DIR}/rotary_project.ocam
            --select-setup --panel-sweep ${PROJECT_BINARY_DIR}/panel_sweep_cylinder)
set_tests_properties(gui.panel_widths_cylinder PROPERTIES LABELS gui TIMEOUT 180)
add_test(NAME gui.start_hub
    COMMAND oxcam-gui-test --screenshot-hub ${PROJECT_BINARY_DIR}/start_hub.png)
set_tests_properties(gui.start_hub PROPERTIES LABELS gui TIMEOUT 60)
# A newer release, and this version's section of CHANGELOG.md as what is new.
add_test(NAME gui.start_hub_newer_release
    COMMAND oxcam-gui-test --settings-dir ${PROJECT_BINARY_DIR}/test-settings-hub
            --screenshot-hub ${PROJECT_BINARY_DIR}/start_hub_newer.png
            --hub-newer-release 99.0.0)
set_tests_properties(gui.start_hub_newer_release PROPERTIES LABELS gui TIMEOUT 60)
# A lathe's turret in the machine editor; a plain lathe shows the same group, unticked.
add_test(NAME gui.machine_library_live_lathe
    COMMAND oxcam-gui-test --screenshot-machines ${PROJECT_BINARY_DIR}/machine_library_live_lathe.png
            --machine generic-lathe-live-y)
set_tests_properties(gui.machine_library_live_lathe PROPERTIES LABELS gui TIMEOUT 60)
# Tooling blocks and centres (DL-0068).
add_test(NAME gui.fittings_library
    COMMAND oxcam-gui-test --settings-dir ${PROJECT_BINARY_DIR}/test-settings
            --screenshot-fittings ${PROJECT_BINARY_DIR}/fittings_library.png)
add_test(NAME gui.lathe_machine_blocks
    COMMAND oxcam-gui-test --settings-dir ${PROJECT_BINARY_DIR}/test-settings
            --smoke-test ${OCAM_FIXTURE_DIR}/turret_blocks_project.ocam --sim-position 0:20
            --screenshot-sim ${PROJECT_BINARY_DIR}/lathe_machine_blocks.png)
add_test(NAME gui.fittings_edit
    COMMAND oxcam-gui-test --settings-dir ${PROJECT_BINARY_DIR}/test-settings-fittings_edit
            --fittings-edit-test ${PROJECT_SOURCE_DIR}/data/fittings/axial-block.step)
add_test(NAME gui.fittings_block_on_lathe
    COMMAND oxcam-gui-test --settings-dir ${PROJECT_BINARY_DIR}/test-settings
            --screenshot-fittings ${PROJECT_BINARY_DIR}/fittings_block_on_lathe.png
            --fitting "Block for a 25 mm shank across (generic)" --fitting-on-lathe)
add_test(NAME gui.fittings_bar_block
    COMMAND oxcam-gui-test --settings-dir ${PROJECT_BINARY_DIR}/test-settings
            --screenshot-fittings ${PROJECT_BINARY_DIR}/fittings_bar_block.png
            --fitting "Block for a 32 mm bar along (generic)")
add_test(NAME gui.fittings_centre_on_lathe
    COMMAND oxcam-gui-test --settings-dir ${PROJECT_BINARY_DIR}/test-settings
            --screenshot-fittings ${PROJECT_BINARY_DIR}/fittings_centre_on_lathe.png
            --fitting "Live centre (generic)" --fitting-on-lathe)
# The block editor's Tool shank and driven holder fields, and a radial milling unit's round
# example tool (#278): LatheBlockFieldsCheck.cpp.
add_test(NAME gui.lathe_block_fields
    COMMAND oxcam-gui-test --settings-dir ${PROJECT_BINARY_DIR}/test-settings-lathe_block_fields
            --quiet-windows --lathe-block-fields-test ${PROJECT_BINARY_DIR}/lathe_block_fields)
set_tests_properties(gui.lathe_block_fields PROPERTIES LABELS gui TIMEOUT 120
    PASS_REGULAR_EXPRESSION "lathe block fields check: all ok")
set_tests_properties(gui.fittings_library gui.fittings_edit gui.lathe_machine_blocks
                     gui.fittings_block_on_lathe gui.fittings_bar_block
                     gui.fittings_centre_on_lathe
    PROPERTIES LABELS gui TIMEOUT 300)
add_test(NAME gui.machine_library_lathe_layout
    COMMAND oxcam-gui-test --screenshot-machines ${PROJECT_BINARY_DIR}/machine_library_lathe_layout.png
            --machine generic-lathe-sub)
set_tests_properties(gui.machine_library_lathe_layout PROPERTIES LABELS gui TIMEOUT 60)
add_test(NAME gui.machine_library
    COMMAND oxcam-gui-test --screenshot-machines ${PROJECT_BINARY_DIR}/machine_library.png)
set_tests_properties(gui.machine_library PROPERTIES LABELS gui TIMEOUT 60)
# A machine's STEP file split into its bodies, and an assembly merged by subassembly
# (DL-0037).
add_test(NAME gui.machine_parts_import
    COMMAND oxcam-gui-test --screenshot-parts-import ${PROJECT_BINARY_DIR}/machine_parts_import.png
            ${OCAM_FIXTURE_DIR}/trunnion_machine.step)
set_tests_properties(gui.machine_parts_import PROPERTIES LABELS gui TIMEOUT 60)
add_test(NAME gui.machine_assembly_import
    COMMAND oxcam-gui-test --screenshot-parts-import ${PROJECT_BINARY_DIR}/machine_assembly_import.png
            --merge-level 1 ${OCAM_FIXTURE_DIR}/trunnion_assembly.step)
set_tests_properties(gui.machine_assembly_import PROPERTIES LABELS gui TIMEOUT 60)
# In the machine library (the fixtures' demo machine), a selected part is highlighted and
# isolated in the preview, and clicking it there selects its row again.
file(WRITE ${PROJECT_BINARY_DIR}/test-settings-machines/OxCAM/OxCAM.ini
     "[General]\nmachineLibraryFolder=${OCAM_FIXTURE_DIR}/machines\n")
add_test(NAME gui.machine_part_pick
    COMMAND oxcam-gui-test --settings-dir ${PROJECT_BINARY_DIR}/test-settings-machines
            --screenshot-machines ${PROJECT_BINARY_DIR}/machine_part_pick.png
            --machine trunnion-demo --select-part cradle --isolate --pick-preview)
set_tests_properties(gui.machine_part_pick PROPERTIES LABELS gui TIMEOUT 60
    PASS_REGULAR_EXPRESSION "picked: cradle")
# The C axis picked on the round table's rim (shown alone): its centre line.
add_test(NAME gui.machine_axis_pick
    COMMAND oxcam-gui-test --settings-dir ${PROJECT_BINARY_DIR}/test-settings-machines
            --screenshot-machines ${PROJECT_BINARY_DIR}/machine_axis_pick.png
            --machine trunnion-demo --select-part "rotary table" --isolate
            --pick-axis C@0,-210,-25)
# The spindle gauge point picked on the spindle nose: its outside, then its seat face.
add_test(NAME gui.machine_gauge_pick
    COMMAND oxcam-gui-test --settings-dir ${PROJECT_BINARY_DIR}/test-settings-machines
            --screenshot-machines ${PROJECT_BINARY_DIR}/machine_gauge_pick.png
            --machine trunnion-demo --select-part "spindle nose" --isolate
            "--pick-gauge=0,-55,505;20,10,450")
# The machine editor in inch (#110): switching mm and inch converts what the fields show and
# leaves the machine as it was (not saved).
add_test(NAME gui.machine_library_inch
    COMMAND oxcam-gui-test --settings-dir ${PROJECT_BINARY_DIR}/test-settings-machines
            --screenshot-machines ${PROJECT_BINARY_DIR}/machine_library_inch.png
            --machine trunnion-demo --machine-unit in)
set_tests_properties(gui.machine_library_inch PROPERTIES LABELS gui TIMEOUT 60
    PASS_REGULAR_EXPRESSION "unit: in[;] machine unchanged: yes")
# A rotary axis's Continuous (#328): unticked, the 4th axis gets limits to edit; ticked again,
# they go (not saved).
add_test(NAME gui.machine_library_continuous
    COMMAND oxcam-gui-test --settings-dir ${PROJECT_BINARY_DIR}/test-settings-machines
            --screenshot-machines ${PROJECT_BINARY_DIR}/machine_library_continuous.png
            --machine generic-4axis-vmc --machine-continuous A)
set_tests_properties(gui.machine_library_continuous PROPERTIES LABELS gui TIMEOUT 60)
# A sub-spindle's C2 and a turret's T are rotary axes (#461): their limits are degrees, not
# lengths converted to inches, and they have no Continuous (not saved).
foreach(axis C2 T)
    add_test(NAME gui.machine_library_axis_${axis}
        COMMAND oxcam-gui-test --settings-dir ${PROJECT_BINARY_DIR}/test-settings-machines
                --screenshot-machines ${PROJECT_BINARY_DIR}/machine_library_axis_${axis}.png
                --machine trunnion-demo --machine-add-axis ${axis})
    set_tests_properties(gui.machine_library_axis_${axis} PROPERTIES LABELS gui TIMEOUT 60)
endforeach()
# How a machine stands, chosen in its editor (DL-0077): the demo trunnion stood on its side,
# Y up and its front at +Z (not saved).
add_test(NAME gui.machine_library_orientation
    COMMAND oxcam-gui-test --settings-dir ${PROJECT_BINARY_DIR}/test-settings-machines
            --screenshot-machines ${PROJECT_BINARY_DIR}/machine_library_orientation.png
            --machine trunnion-demo "--machine-stands=+Y,+Z")
set_tests_properties(gui.machine_library_orientation PROPERTIES LABELS gui TIMEOUT 60
    PASS_REGULAR_EXPRESSION "after: stands: \\+Y up, front \\+Z[;] preview up \\(-0\\.41, 0\\.82, -0\\.41\\)[;] cube axes right, back, up: X -Z Y\n")
set_tests_properties(gui.machine_gauge_pick PROPERTIES LABELS gui TIMEOUT 60
    PASS_REGULAR_EXPRESSION "gauge point \\(0\\.0, 0\\.0, 450\\.0\\)")
# The plate of the 3+2 project placed by picks, in the main window (DL-0102): its right face's
# centre (a point of the work) onto the round table's top, where the C axis meets it (carried by
# C), seated on it.
add_test(NAME gui.setup_placement_pick
    COMMAND oxcam-gui-test --settings-dir ${PROJECT_BINARY_DIR}/test-settings-machines
            --smoke-test ${OCAM_FIXTURE_DIR}/plate32_machine_project.ocam
            --screenshot-placement ${PROJECT_BINARY_DIR}/setup_placement_pick.png
            --place-work 40,0,-40 --place-on 0,-190,0)
set_tests_properties(gui.setup_placement_pick PROPERTIES LABELS gui TIMEOUT 120
    PASS_REGULAR_EXPRESSION "WCS origin is at \\(-40[.0]*, 0[.0]*, 40[.0]* mm\\), carried by the C axis[.]\nin the properties' place: yes, done: placed")
# Mounted on the round table, then dragged with the handle: turned 33 degrees about the work's up
# (snapped to 30) and moved 10 mm along X, which the rotation and the offset take.
add_test(NAME gui.setup_placement_drag
    COMMAND oxcam-gui-test --settings-dir ${PROJECT_BINARY_DIR}/test-settings-machines
            --smoke-test ${OCAM_FIXTURE_DIR}/plate32_machine_project.ocam
            --screenshot-placement ${PROJECT_BINARY_DIR}/setup_placement_drag.png
            --place-on 0,-190,0 --place-drag)
set_tests_properties(gui.setup_placement_drag PROPERTIES LABELS gui TIMEOUT 120
    PASS_REGULAR_EXPRESSION "drag: handle shown: yes, turned 30[.]0 deg, moved 10[.]0 mm")
# Edit > Undo while placing takes back the drag (the placement's own step), Redo does it again.
add_test(NAME gui.setup_placement_undo
    COMMAND oxcam-gui-test --settings-dir ${PROJECT_BINARY_DIR}/test-settings-machines
            --smoke-test ${OCAM_FIXTURE_DIR}/plate32_machine_project.ocam
            --screenshot-placement ${PROJECT_BINARY_DIR}/setup_placement_undo.png
            --place-on 0,-190,0 --place-drag --place-undo)
set_tests_properties(gui.setup_placement_undo PROPERTIES LABELS gui TIMEOUT 120
    PASS_REGULAR_EXPRESSION "undo: dragged rotation 30[.]0 deg, offset 10[.]0 mm; undone [(]enabled[)] rotation 0[.]0 deg, offset 0[.]0 mm; redone [(]enabled[)] rotation 30[.]0 deg, offset 10[.]0 mm")
# The handle dragged with the mouse, as a user does: a ring turns the work, an arrow moves it,
# and the handle is there again after.
foreach(part ring arrow)
    add_test(NAME gui.setup_placement_mouse_${part}
        COMMAND oxcam-gui-test --settings-dir ${PROJECT_BINARY_DIR}/test-settings-machines
                --smoke-test ${OCAM_FIXTURE_DIR}/plate32_machine_project.ocam
                --screenshot-placement ${PROJECT_BINARY_DIR}/setup_placement_mouse_${part}.png
                --place-on 0,-190,0 --place-mouse-drag ${part})
endforeach()
set_tests_properties(gui.setup_placement_mouse_ring PROPERTIES LABELS gui TIMEOUT 120
    PASS_REGULAR_EXPRESSION "mouse drag: dragged, turned, not moved, handle shown: yes")
set_tests_properties(gui.setup_placement_mouse_arrow PROPERTIES LABELS gui TIMEOUT 120
    PASS_REGULAR_EXPRESSION "mouse drag: dragged, not turned, moved, handle shown: yes")
# Mounted by a point of the stock's box: the machine hidden, the box's 27 points drawn, the one
# clicked (the top front right corner) chosen, the machine back to mount it.
add_test(NAME gui.setup_placement_box
    COMMAND oxcam-gui-test --settings-dir ${PROJECT_BINARY_DIR}/test-settings-machines
            --smoke-test ${OCAM_FIXTURE_DIR}/plate32_machine_project.ocam
            --screenshot-placement ${PROJECT_BINARY_DIR}/setup_placement_box.png
            --place-box 20)
set_tests_properties(gui.setup_placement_box PROPERTIES LABELS gui TIMEOUT 120
    PASS_REGULAR_EXPRESSION "box pick: machine hidden: yes, 27 points drawn, chosen \\(2, 0, 2\\), machine back: yes")
# On the STEP part's exact geometry: the rim's cylinder, radius exactly the table's.
set_tests_properties(gui.machine_axis_pick PROPERTIES LABELS gui TIMEOUT 60
    PASS_REGULAR_EXPRESSION "round face of 'rotary table' \\(radius 210\\.000 mm\\): pivot \\(0\\.0, 0\\.0, -25\\.0\\) mm, direction \\(0\\.0, 0\\.0, 1\\.0\\)")
# The C axis from the round table's top edge, a circle of the B-rep: at the table's top.
add_test(NAME gui.machine_axis_pick_edge
    COMMAND oxcam-gui-test --settings-dir ${PROJECT_BINARY_DIR}/test-settings-machines
            --screenshot-machines ${PROJECT_BINARY_DIR}/machine_axis_pick_edge.png
            --machine trunnion-demo --select-part "rotary table" --isolate
            --pick-axis C@0,-210,0)
set_tests_properties(gui.machine_axis_pick_edge PROPERTIES LABELS gui TIMEOUT 60
    PASS_REGULAR_EXPRESSION "circular edge of 'rotary table' \\(radius 210\\.000 mm\\): pivot \\(0\\.0, 0\\.0, 0\\.0\\) mm, direction \\(0\\.0, 0\\.0, 1\\.0\\)")
# The library lists the test vise (vise.ocamhold among the fixtures) and edits it.
add_test(NAME gui.workholding_library
    COMMAND oxcam-gui-test --settings-dir ${PROJECT_BINARY_DIR}/test-settings-workholding_library
            --workholding-folder ${OCAM_FIXTURE_DIR}
            --screenshot-workholding ${PROJECT_BINARY_DIR}/workholding_library.png)
set_tests_properties(gui.workholding_library PROPERTIES LABELS gui TIMEOUT 60)
# The editor makes a template of a multi-body STEP file (every body a part) and picks a datum.
add_test(NAME gui.workholding_editor
    COMMAND oxcam-gui-test --settings-dir ${PROJECT_BINARY_DIR}/test-settings-workholding_editor
            --workholding-folder ${PROJECT_BINARY_DIR}/test-workholding-library
            --screenshot-workholding ${PROJECT_BINARY_DIR}/workholding_editor.png
            --workholding-step ${OCAM_FIXTURE_DIR}/dovetail_assembly.step)
set_tests_properties(gui.workholding_editor PROPERTIES LABELS gui TIMEOUT 60)
# The setup wizard makes a self-centring vise of clicks; its jaws are linked.
add_test(NAME gui.workholding_wizard
    COMMAND oxcam-gui-test --settings-dir ${PROJECT_BINARY_DIR}/test-settings-workholding
            --screenshot-wizard ${PROJECT_BINARY_DIR}/workholding_wizard.png
            --workholding-step ${OCAM_FIXTURE_DIR}/selfcentring_assembly.step)
set_tests_properties(gui.workholding_wizard PROPERTIES LABELS gui TIMEOUT 60)
# A vise drawn Y-up: the wizard's up is the model's +Y; saved with up +X the editor warns and
# draws up sideways; the jaw tops' direction, or a pick on them, puts it right.
add_test(NAME gui.workholding_up
    COMMAND oxcam-gui-test --settings-dir ${PROJECT_BINARY_DIR}/test-settings-workholding_up
            --workholding-folder ${PROJECT_BINARY_DIR}/workholding-up-library
            --workholding-up-test ${PROJECT_BINARY_DIR}/workholding_up.png
            --workholding-step ${OCAM_FIXTURE_DIR}/selfcentring_yup_assembly.step)
set_tests_properties(gui.workholding_up PROPERTIES LABELS gui TIMEOUT 60
    PASS_REGULAR_EXPRESSION "workholding up test: all ok")
# A 3-jaw chuck from clicks: its jaws move together and grip a trial bar.
add_test(NAME gui.workholding_wizard_chuck
    COMMAND oxcam-gui-test --settings-dir ${PROJECT_BINARY_DIR}/test-settings-workholding
            --screenshot-wizard ${PROJECT_BINARY_DIR}/workholding_wizard_chuck.png
            --workholding-step ${OCAM_FIXTURE_DIR}/chuck_assembly.step)
set_tests_properties(gui.workholding_wizard_chuck PROPERTIES LABELS gui TIMEOUT 60)
# A maker's file with extras: a riser removed and a jaw's two bodies merged in the wizard.
add_test(NAME gui.workholding_wizard_parts
    COMMAND oxcam-gui-test --settings-dir ${PROJECT_BINARY_DIR}/test-settings-workholding
            --screenshot-wizard ${PROJECT_BINARY_DIR}/workholding_wizard_parts.png
            --workholding-step ${OCAM_FIXTURE_DIR}/selfcentring_extras.step)
set_tests_properties(gui.workholding_wizard_parts PROPERTIES LABELS gui TIMEOUT 60)
# A setup with a vise template: the vise shows, the setup page shows its jaws.
add_test(NAME gui.smoke_test_workholding
    COMMAND oxcam-gui-test --settings-dir ${PROJECT_BINARY_DIR}/test-settings-smoke_test_workholding
            --workholding-folder ${OCAM_FIXTURE_DIR}
            --smoke-test ${OCAM_FIXTURE_DIR}/vise_project.ocam --select-setup
            --screenshot-window ${PROJECT_BINARY_DIR}/vise_project.png)
set_tests_properties(gui.smoke_test_workholding PROPERTIES LABELS gui TIMEOUT 120)
# The WCS origin kept at the vise's mount datum: the setup page shows it, its fields locked.
add_test(NAME gui.smoke_test_workholding_origin
    COMMAND oxcam-gui-test --settings-dir ${PROJECT_BINARY_DIR}/test-settings-smoke_test_workholding_origin
            --workholding-folder ${OCAM_FIXTURE_DIR}
            --smoke-test ${OCAM_FIXTURE_DIR}/vise_origin_project.ocam --select-setup
            --screenshot-window ${PROJECT_BINARY_DIR}/vise_origin_project.png)
set_tests_properties(gui.smoke_test_workholding_origin PROPERTIES LABELS gui TIMEOUT 120)
# AI agents attached to the window through oxcam-cli mcp --attach (ADR-0010 section 5).
add_test(NAME gui.agent_attach
    COMMAND ${CMAKE_COMMAND} -DGUI_TEST=$<TARGET_FILE:oxcam-gui-test>
            -DCLI=$<TARGET_FILE:oxcam-cli> -DPROJECT=${OCAM_FIXTURE_DIR}/sample_project.ocam
            -DWORK_DIR=${PROJECT_BINARY_DIR}/agent-attach
            -P ${PROJECT_SOURCE_DIR}/tests/cmake/AgentAttach.cmake)
set_tests_properties(gui.agent_attach PROPERTIES
    PASS_REGULAR_EXPRESSION "agent attach: checked"
    LABELS gui TIMEOUT 600)
# The project's lock file while a window has it open (ADR-0010 section 3).
add_test(NAME gui.project_lock
    COMMAND oxcam-gui-test --settings-dir ${PROJECT_BINARY_DIR}/test-settings-project_lock
            --smoke-test ${OCAM_FIXTURE_DIR}/sample_project.ocam
            --lock-test ${PROJECT_BINARY_DIR}/project_lock.ocam)
set_tests_properties(gui.project_lock PROPERTIES LABELS gui TIMEOUT 120)
# A model as a setup's stock, then placed against the part on its page (DL-0096).
add_test(NAME gui.model_stock
    COMMAND oxcam-gui-test --settings-dir ${PROJECT_BINARY_DIR}/test-settings-model_stock
            --smoke-test ${OCAM_FIXTURE_DIR}/sample_project.ocam
            --model-stock-test ${OCAM_FIXTURE_DIR}/block_pocket.step
            --screenshot-window ${PROJECT_BINARY_DIR}/model_stock.png)
set_tests_properties(gui.model_stock PROPERTIES LABELS gui TIMEOUT 120)
# Stock prepared for a dovetail fixture: the setup page's tenon, the stock added as a model,
# and the model resized on its page (DL-0113).
add_test(NAME gui.dovetail_blank
    COMMAND oxcam-gui-test --settings-dir ${PROJECT_BINARY_DIR}/test-settings-dovetail_blank
            --smoke-test ${OCAM_FIXTURE_DIR}/dovetail_project.ocam
            --dovetail-blank-test ${PROJECT_BINARY_DIR}/dovetail_blank)
set_tests_properties(gui.dovetail_blank PROPERTIES LABELS gui TIMEOUT 120
    PASS_REGULAR_EXPRESSION "dovetail blank test: all ok")
# The editor's page for a kind of workholding: a template without a kind asks for one; a
# dovetail's flanks, seat and pin picked on the model, its tenon and slot (DL-0035, DL-0113).
add_test(NAME gui.workholding_editor_kind
    COMMAND oxcam-gui-test --settings-dir ${PROJECT_BINARY_DIR}/test-settings-workholding_kind
            --workholding-folder ${PROJECT_BINARY_DIR}/test-workholding-kind-library
            --workholding-editor-test ${PROJECT_BINARY_DIR}/workholding_editor_kind.png
            --workholding-step ${OCAM_FIXTURE_DIR}/dovetail_pins_assembly.step)
set_tests_properties(gui.workholding_editor_kind PROPERTIES LABELS gui TIMEOUT 60
    PASS_REGULAR_EXPRESSION "workholding editor test: all ok")
# The wizard's dovetail: a wrong click cleared, the flanks and the seat, a locating pin clicked
# for the tenon's slot (DL-0113).
add_test(NAME gui.workholding_wizard_dovetail
    COMMAND oxcam-gui-test --settings-dir ${PROJECT_BINARY_DIR}/test-settings-workholding
            --wizard-dovetail-test ${PROJECT_BINARY_DIR}/workholding_wizard_dovetail.png
            --workholding-step ${OCAM_FIXTURE_DIR}/dovetail_pins_assembly.step)
set_tests_properties(gui.workholding_wizard_dovetail PROPERTIES LABELS gui TIMEOUT 60
    PASS_REGULAR_EXPRESSION "wizard dovetail test: all ok")
# The prepared stock in the 3D view: the tenon and the slots under the block, on the fixture.
add_test(NAME gui.dovetail_stock_view
    COMMAND oxcam-gui-test --settings-dir ${PROJECT_BINARY_DIR}/test-settings-dovetail_blank
            --smoke-test ${OCAM_FIXTURE_DIR}/dovetail_project.ocam --select-setup
            --screenshot ${PROJECT_BINARY_DIR}/dovetail_stock_view.png)
set_tests_properties(gui.dovetail_stock_view PROPERTIES LABELS gui TIMEOUT 120)
# The WCS origin picked in the view: a face of the part, shown on the setup page.
add_test(NAME gui.wcs_pick
    COMMAND oxcam-gui-test --settings-dir ${PROJECT_BINARY_DIR}/test-settings
            --smoke-test ${OCAM_FIXTURE_DIR}/sample_project.ocam --select-setup
            --wcs-pick-test --screenshot-window ${PROJECT_BINARY_DIR}/wcs_pick.png)
set_tests_properties(gui.wcs_pick PROPERTIES LABELS gui TIMEOUT 120)
# A height from a picked face, chosen in the 3D roughing's Bottom list (#89): Esc leaves the
# height as it was; a face picked in the view sets it, one already selected does not (#437).
add_test(NAME gui.height_pick
    COMMAND oxcam-gui-test --settings-dir ${PROJECT_BINARY_DIR}/test-settings --quiet-windows
            --smoke-test ${OCAM_FIXTURE_DIR}/dome_project.ocam --height-pick-test)
set_tests_properties(gui.height_pick PROPERTIES LABELS gui TIMEOUT 300)
# The heights drawn in the view on the Heights tab, and a picked height's chip (#195): five
# planes at the values, following an offset, gone on another tab or while a pick waits; the
# chip highlights the face without selecting it, its x clears it in one undo step. Settings of
# its own: the screenshot switches the toolpath display.
add_test(NAME gui.height_chip
    COMMAND oxcam-gui-test --settings-dir ${PROJECT_BINARY_DIR}/height-chip-settings
            --quiet-windows --smoke-test ${OCAM_FIXTURE_DIR}/dome_project.ocam --height-chip-test
            --screenshot ${PROJECT_BINARY_DIR}/height_chip.png)
set_tests_properties(gui.height_chip PROPERTIES LABELS gui TIMEOUT 300)
# Milling hole operations' heights from WCS zero (#195): rings at each hole where generation puts
# them, the R plane at least each hole's top, a tap's Bottom no deeper than each hole's bottom.
add_test(NAME gui.height_holes
    COMMAND oxcam-gui-test --settings-dir ${PROJECT_BINARY_DIR}/test-settings --quiet-windows
            --smoke-test ${OCAM_FIXTURE_DIR}/holes_project.ocam --height-holes-test)
set_tests_properties(gui.height_holes PROPERTIES LABELS gui TIMEOUT 300)
# A lathe's spindle drilling (#195): its heights as rings on the axis at its generated cycle's
# top, R plane and bottom, after a facing pass moved the hole's top.
add_test(NAME gui.height_spindle
    COMMAND oxcam-gui-test --settings-dir ${PROJECT_BINARY_DIR}/test-settings --quiet-windows
            --smoke-test ${OCAM_FIXTURE_DIR}/bored_project.ocam --height-spindle-test)
set_tests_properties(gui.height_spindle PROPERTIES LABELS gui TIMEOUT 300)
# The in-process stock while a pick waits (#150): a height pick hides it; Esc, a picked face or
# another operation shows it again; an error prompt with no pick waiting leaves it shown.
add_test(NAME gui.pick_hides_stock
    COMMAND oxcam-gui-test --settings-dir ${PROJECT_BINARY_DIR}/pick-stock-settings --quiet-windows
            --smoke-test ${OCAM_FIXTURE_DIR}/dome_project.ocam --pick-hides-stock-test)
set_tests_properties(gui.pick_hides_stock PROPERTIES LABELS gui TIMEOUT 600)
# The toolpaths while a pick waits (#196): a geometry Select and a height Pick hide them all; Done,
# Esc and a picked face draw them again in the View > Toolpaths mode chosen.
add_test(NAME gui.pick_hides_toolpaths
    COMMAND oxcam-gui-test --settings-dir ${PROJECT_BINARY_DIR}/pick-toolpaths-settings
            --quiet-windows --smoke-test ${OCAM_FIXTURE_DIR}/sample_project.ocam
            --pick-hides-toolpaths-test)
set_tests_properties(gui.pick_hides_toolpaths PROPERTIES LABELS gui TIMEOUT 600)
# Every stock while a pick waits (#225): Select and a height Pick hide the in-process stock, the
# stock box and a stock model, with no other stock in their place; with View > Stock Outline
# While Picking on, the box shows as its outline. Done and Esc bring back what was shown. View >
# Show Stock stays on.
add_test(NAME gui.pick_hides_all_stock
    COMMAND oxcam-gui-test --settings-dir ${PROJECT_BINARY_DIR}/pick-all-stock-settings
            --quiet-windows --smoke-test ${OCAM_FIXTURE_DIR}/sample_project.ocam
            --pick-hides-all-stock-test ${OCAM_FIXTURE_DIR}/block_pocket.step)
set_tests_properties(gui.pick_hides_all_stock PROPERTIES LABELS gui TIMEOUT 600)
# With Show Stock and In-Process on (#238): the stock box is never drawn, and an operation's
# in-process stock shows only once it is fully computed: opening, an earlier operation changed
# (the unchanged ones show meanwhile), leaving a simulation paused part way.
# G-code inserts (#247): added from the G-code menu and from a snippet of a new library, shown
# in the tree and on their page, posted, and updated from the library (InsertCheck.cpp).
add_test(NAME gui.nc_inserts
    COMMAND oxcam-gui-test --settings-dir ${PROJECT_BINARY_DIR}/nc-inserts-settings
            --quiet-windows --smoke-test ${OCAM_FIXTURE_DIR}/sample_project.ocam --insert-test)
set_tests_properties(gui.nc_inserts PROPERTIES LABELS gui TIMEOUT 300)
# The Snippet Library and an insert's page from a snippet, saved for reviews (#357).
add_test(NAME gui.snippet_screenshots
    COMMAND oxcam-gui-test --settings-dir ${PROJECT_BINARY_DIR}/snippet-screenshots-settings
            --quiet-windows --smoke-test ${OCAM_FIXTURE_DIR}/sample_project.ocam
            --screenshot-snippets ${PROJECT_BINARY_DIR}/snippets)
set_tests_properties(gui.snippet_screenshots PROPERTIES LABELS gui TIMEOUT 300)
# Manual inspections (#307): the Inspection page, a characteristic on a picked hole, a part
# recorded and judged, undo, and the PDF and CSV exports (InspectionCheck.cpp).
add_test(NAME gui.inspections
    COMMAND oxcam-gui-test --settings-dir ${PROJECT_BINARY_DIR}/test-settings
            --quiet-windows --smoke-test ${OCAM_FIXTURE_DIR}/hole_plate.step --inspection-test
            --screenshot-window ${PROJECT_BINARY_DIR}/inspection.png)
set_tests_properties(gui.inspections PROPERTIES LABELS gui TIMEOUT 300)
# Inspections (#438): one Pick takes a measurement's features click by click, and the measurement
# shown is drawn in the view as a dimension (InspectionPickCheck.cpp).
add_test(NAME gui.inspection_picks
    COMMAND oxcam-gui-test --settings-dir ${PROJECT_BINARY_DIR}/test-settings
            --quiet-windows --smoke-test ${OCAM_FIXTURE_DIR}/hole_plate.step
            --inspection-pick-test)
set_tests_properties(gui.inspection_picks PROPERTIES LABELS gui TIMEOUT 300)
# A new measurement's tolerance (#436): the default for its type in Preferences
# (InspectionDefaultsCheck.cpp). It changes the preferences: settings of its own.
add_test(NAME gui.inspection_defaults
    COMMAND oxcam-gui-test --settings-dir ${PROJECT_BINARY_DIR}/test-settings-inspection_defaults
            --quiet-windows --smoke-test ${OCAM_FIXTURE_DIR}/hole_plate.step
            --inspection-defaults-test
            --screenshot-window ${PROJECT_BINARY_DIR}/inspection_defaults.png)
set_tests_properties(gui.inspection_defaults PROPERTIES LABELS gui TIMEOUT 300)
# The inspection page's dimensions saved for reviews (#438).
add_test(NAME gui.inspection_dimension_screenshots
    COMMAND oxcam-gui-test --settings-dir ${PROJECT_BINARY_DIR}/test-settings
            --quiet-windows --smoke-test ${OCAM_FIXTURE_DIR}/hole_plate.step
            --inspection-dimension-screenshots ${PROJECT_BINARY_DIR}/inspection_dimension)
set_tests_properties(gui.inspection_dimension_screenshots PROPERTIES LABELS gui TIMEOUT 300)
add_test(NAME gui.in_process_no_box
    COMMAND oxcam-gui-test --settings-dir ${PROJECT_BINARY_DIR}/in-process-box-settings
            --quiet-windows --smoke-test ${OCAM_FIXTURE_DIR}/sample_project.ocam
            --in-process-no-box-test)
set_tests_properties(gui.in_process_no_box PROPERTIES LABELS gui TIMEOUT 900)
# A turning operation's spindle settings on its Cutting tab (#266): what the check does is in
# TurningSpindleCheck.cpp. The shaft has every kind of turning operation but grooving and
# boring soft jaws; the mill-turn part has live-tool milling, which shows neither field.
add_test(NAME gui.turning_spindle
    COMMAND oxcam-gui-test --settings-dir ${PROJECT_BINARY_DIR}/test-settings
            --quiet-windows --smoke-test ${OCAM_FIXTURE_DIR}/shaft_project.ocam
            --turning-spindle-test)
add_test(NAME gui.turning_spindle_live
    COMMAND oxcam-gui-test --settings-dir ${PROJECT_BINARY_DIR}/test-settings
            --quiet-windows --smoke-test ${OCAM_FIXTURE_DIR}/millturn_project.ocam
            --turning-spindle-test)
set_tests_properties(gui.turning_spindle gui.turning_spindle_live PROPERTIES LABELS gui
                     TIMEOUT 300)
# 3D roughing's Load limit and Largest engagement (#440): what the check does is in
# LoadLimitCheck.cpp.
add_test(NAME gui.load_limit
    COMMAND oxcam-gui-test --settings-dir ${PROJECT_BINARY_DIR}/test-settings
            --quiet-windows --smoke-test ${OCAM_FIXTURE_DIR}/dome_project.ocam --load-limit-test)
set_tests_properties(gui.load_limit PROPERTIES LABELS gui TIMEOUT 300)
# Project variables (#302): what the check does is in ProjectVariablesCheck.cpp.
add_test(NAME gui.project_variables
    COMMAND oxcam-gui-test --settings-dir ${PROJECT_BINARY_DIR}/test-settings-project_variables
            --quiet-windows --smoke-test ${OCAM_FIXTURE_DIR}/sample_project.ocam
            --project-variables-test ${PROJECT_BINARY_DIR}/project_variables)
set_tests_properties(gui.project_variables PROPERTIES LABELS gui TIMEOUT 300
    PASS_REGULAR_EXPRESSION "project variables check: all ok")
file(MAKE_DIRECTORY ${PROJECT_BINARY_DIR}/project_variables)
# Setup sheets (#308): what the check does is in SetupSheetCheck.cpp.
add_test(NAME gui.setup_sheet
    COMMAND oxcam-gui-test --settings-dir ${PROJECT_BINARY_DIR}/test-settings-setup_sheet
            --quiet-windows --smoke-test ${OCAM_FIXTURE_DIR}/sample_project.ocam
            --setup-sheet-test ${PROJECT_BINARY_DIR}/setup_sheet)
set_tests_properties(gui.setup_sheet PROPERTIES LABELS gui TIMEOUT 300
    PASS_REGULAR_EXPRESSION "setup sheet check: all ok")
# Formulas in the model's position, an operation's orientation, an open contour's extends,
# Place on machine and the workholding dialog (#345): what the check does is in
# FormulaPlacesCheck.cpp.
add_test(NAME gui.formula_places
    COMMAND oxcam-gui-test --settings-dir ${PROJECT_BINARY_DIR}/test-settings-formula_places
            --quiet-windows --smoke-test ${OCAM_FIXTURE_DIR}/vise_project.ocam
            --formula-places-test ${PROJECT_BINARY_DIR}/formula_places)
set_tests_properties(gui.formula_places PROPERTIES LABELS gui TIMEOUT 300
    PASS_REGULAR_EXPRESSION "formula places: ok")
file(MAKE_DIRECTORY ${PROJECT_BINARY_DIR}/formula_places)
# Holders and the Libraries menu (#257): what the checks do is in LibraryHolderCheck.cpp,
# CopyHoldersCheck.cpp and LibrariesMenuCheck.cpp.
add_test(NAME gui.library_holder
    COMMAND oxcam-gui-test --settings-dir ${PROJECT_BINARY_DIR}/test-settings-library_holder
            --quiet-windows --smoke-test ${OCAM_FIXTURE_DIR}/sample_project.ocam
            --library-holder-test ${PROJECT_BINARY_DIR}/library_holder)
set_tests_properties(gui.library_holder PROPERTIES LABELS gui TIMEOUT 120
    PASS_REGULAR_EXPRESSION "library holder check: all ok")
# The button beside an operation's Tool list (#552): what the check does is in EditToolCheck.hpp.
add_test(NAME gui.edit_tool
    COMMAND oxcam-gui-test --settings-dir ${PROJECT_BINARY_DIR}/test-settings-edit_tool
            --quiet-windows --smoke-test ${OCAM_FIXTURE_DIR}/sample_project.ocam
            --edit-tool-test ${PROJECT_BINARY_DIR}/edit_tool)
set_tests_properties(gui.edit_tool PROPERTIES LABELS gui TIMEOUT 120
    PASS_REGULAR_EXPRESSION "edit tool check: all ok")
# Updating from the app (#384): AppUpdateCheck.cpp.
add_test(NAME gui.app_update
    COMMAND oxcam-gui-test --settings-dir ${PROJECT_BINARY_DIR}/test-settings-app_update
            --quiet-windows --smoke-test ${OCAM_FIXTURE_DIR}/sample_project.ocam
            --app-update-test ${PROJECT_BINARY_DIR}/app_update)
set_tests_properties(gui.app_update PROPERTIES LABELS gui TIMEOUT 120
    PASS_REGULAR_EXPRESSION "app update check: all ok")
add_test(NAME gui.copy_holders
    COMMAND oxcam-gui-test --settings-dir ${PROJECT_BINARY_DIR}/test-settings-copy_holders
            --quiet-windows --smoke-test ${OCAM_FIXTURE_DIR}/sample_project.ocam
            --copy-holders-test ${PROJECT_BINARY_DIR}/copy_holders)
set_tests_properties(gui.copy_holders PROPERTIES LABELS gui TIMEOUT 120
    PASS_REGULAR_EXPRESSION "copy holders check: all ok")
add_test(NAME gui.libraries_menu
    COMMAND oxcam-gui-test --settings-dir ${PROJECT_BINARY_DIR}/test-settings-libraries_menu
            --quiet-windows --smoke-test ${OCAM_FIXTURE_DIR}/sample_project.ocam
            --libraries-menu-test ${PROJECT_BINARY_DIR}/libraries_menu)
set_tests_properties(gui.libraries_menu PROPERTIES LABELS gui TIMEOUT 120
    PASS_REGULAR_EXPRESSION "libraries menu check: all ok")
add_test(NAME gui.file_open
    COMMAND oxcam-gui-test --settings-dir ${PROJECT_BINARY_DIR}/test-settings-file_open
            --quiet-windows --smoke-test ${OCAM_FIXTURE_DIR}/sample_project.ocam
            --file-open-test ${PROJECT_BINARY_DIR}/file_open)
set_tests_properties(gui.file_open PROPERTIES LABELS gui TIMEOUT 120
    PASS_REGULAR_EXPRESSION "file open check: all ok")
add_test(NAME gui.unfinished_edits
    COMMAND oxcam-gui-test --settings-dir ${PROJECT_BINARY_DIR}/test-settings-unfinished_edits
            --quiet-windows --smoke-test ${OCAM_FIXTURE_DIR}/sample_project.ocam
            --unfinished-edits-test ${PROJECT_BINARY_DIR}/unfinished_edits)
set_tests_properties(gui.unfinished_edits PROPERTIES LABELS gui TIMEOUT 300
    PASS_REGULAR_EXPRESSION "unfinished edits check: all ok")
# Help > Documentation and Report a Bug (#384): what the check does is in HelpMenuCheck.cpp.
add_test(NAME gui.help_menu
    COMMAND oxcam-gui-test --settings-dir ${PROJECT_BINARY_DIR}/test-settings-help_menu
            --quiet-windows --smoke-test ${OCAM_FIXTURE_DIR}/sample_project.ocam
            --help-menu-test ${PROJECT_SOURCE_DIR}/.github/ISSUE_TEMPLATE/bug_report.yml
            --help-menu-screenshot ${PROJECT_BINARY_DIR}/help_menu_report.png)
set_tests_properties(gui.help_menu PROPERTIES LABELS gui TIMEOUT 120
    PASS_REGULAR_EXPRESSION "help menu check: all ok")
# Libraries > Posts (#262): what each check does is in its file, Posts*Check.cpp and Post*Check.cpp.
foreach(check IN ITEMS posts-list post-copy post-rename post-edit post-delete post-defaults)
    string(REPLACE "-" "_" name "${check}")
    add_test(NAME gui.${name}
        COMMAND oxcam-gui-test --settings-dir ${PROJECT_BINARY_DIR}/test-settings-${name}
                --quiet-windows --smoke-test ${OCAM_FIXTURE_DIR}/sample_project.ocam
                --${check}-test ${PROJECT_BINARY_DIR}/${name})
endforeach()
set_tests_properties(gui.posts_list PROPERTIES LABELS gui TIMEOUT 120
    PASS_REGULAR_EXPRESSION "posts list check: all ok")
set_tests_properties(gui.post_copy PROPERTIES LABELS gui TIMEOUT 120
    PASS_REGULAR_EXPRESSION "post copy check: all ok")
set_tests_properties(gui.post_rename PROPERTIES LABELS gui TIMEOUT 120
    PASS_REGULAR_EXPRESSION "post rename check: all ok")
set_tests_properties(gui.post_edit PROPERTIES LABELS gui TIMEOUT 120
    PASS_REGULAR_EXPRESSION "post edit check: all ok")
set_tests_properties(gui.post_delete PROPERTIES LABELS gui TIMEOUT 120
    PASS_REGULAR_EXPRESSION "post delete check: all ok")
set_tests_properties(gui.post_defaults PROPERTIES LABELS gui TIMEOUT 120
    PASS_REGULAR_EXPRESSION "post defaults check: all ok")
# The in-process stock is computed in the background without a click, operation by operation
# (#240): with nothing selected the operations become ready one by one, selecting one does not
# restart the computation, and once complete the last operation's stock shows at once.
add_test(NAME gui.in_process_background
    COMMAND oxcam-gui-test --settings-dir ${PROJECT_BINARY_DIR}/in-process-background-settings
            --quiet-windows --smoke-test ${OCAM_FIXTURE_DIR}/sample_project.ocam
            --in-process-background-test)
set_tests_properties(gui.in_process_background PROPERTIES LABELS gui TIMEOUT 900)
# The project tree shows how far each operation's in-process stock has got (#251): ready,
# computing and waiting operations and the setup's progress during a background run, with
# In-Process off; after an edit only the operations it changed go back. Once the stock is ready no
# operation is taken for a G-code insert (its stock state once overwrote the insert flag).
add_test(NAME gui.tree_stock
    COMMAND oxcam-gui-test --settings-dir ${PROJECT_BINARY_DIR}/tree-stock-settings
            --quiet-windows --smoke-test ${OCAM_FIXTURE_DIR}/sample_project.ocam
            --tree-stock-test)
set_tests_properties(gui.tree_stock PROPERTIES LABELS gui TIMEOUT 900)
# The eye on a model's line in the project tree (#570): hides the model in the 3D view, its picks and
# marks with it, and shows it again; the project, the input keys and the camera stay as they were.
add_test(NAME gui.model_eye
    COMMAND oxcam-gui-test --settings-dir ${PROJECT_BINARY_DIR}/model-eye-settings
            --quiet-windows --smoke-test ${OCAM_FIXTURE_DIR}/fixture_project.ocam
            --model-eye-test ${OCAM_FIXTURE_DIR}/block_pocket.step)
set_tests_properties(gui.model_eye PROPERTIES LABELS gui TIMEOUT 300)
# The same for a part held in a vise from the library: the vise and the stock stay as they are.
add_test(NAME gui.model_eye_vise
    COMMAND oxcam-gui-test --settings-dir ${PROJECT_BINARY_DIR}/model-eye-vise-settings
            --quiet-windows --smoke-test ${OCAM_FIXTURE_DIR}/vise_project.ocam
            --model-eye-test ${OCAM_FIXTURE_DIR}/block_pocket.step)
set_tests_properties(gui.model_eye_vise PROPERTIES LABELS gui TIMEOUT 300)
# F2 renames a project tree item in its line (#322): the editor holds the operation's name without
# its time, Esc leaves it, Enter or leaving the editor renames it as one undo step "Rename".
add_test(NAME gui.tree_rename
    COMMAND oxcam-gui-test --settings-dir ${PROJECT_BINARY_DIR}/tree-rename-settings
            --quiet-windows --smoke-test ${OCAM_FIXTURE_DIR}/sample_project.ocam
            --tree-rename-test)
set_tests_properties(gui.tree_rename PROPERTIES LABELS gui TIMEOUT 600)
# View > Show Stock (#163): off hides the box stock and a stock model above the part, so a height
# pick lands on the part; on shows the stock again; the setting is remembered.
add_test(NAME gui.show_stock
    COMMAND oxcam-gui-test --settings-dir ${PROJECT_BINARY_DIR}/show-stock-settings --quiet-windows
            --smoke-test ${OCAM_FIXTURE_DIR}/dome_project.ocam
            --show-stock-test ${OCAM_FIXTURE_DIR}/block_pocket.step)
set_tests_properties(gui.show_stock PROPERTIES LABELS gui TIMEOUT 300)
# The Stock toggles (#179): Show, In-Process, Transparent in the ribbon and the View menu; Show
# off draws no stock, the in-process one included; Show on brings the in-process stock back.
add_test(NAME gui.stock_toggles
    COMMAND oxcam-gui-test --settings-dir ${PROJECT_BINARY_DIR}/stock-toggles-settings
            --quiet-windows --smoke-test ${OCAM_FIXTURE_DIR}/dome_project.ocam
            --stock-toggles-test ${PROJECT_BINARY_DIR}/stock-toggles)
set_tests_properties(gui.stock_toggles PROPERTIES LABELS gui TIMEOUT 600)
# X from a picked edge of the part (its top edge along Y at X 0): X along the edge. Flipped, it
# runs the other way and the stock stays as it was (DL-0103).
add_test(NAME gui.wcs_axis_pick
    COMMAND oxcam-gui-test --settings-dir ${PROJECT_BINARY_DIR}/test-settings
            --smoke-test ${OCAM_FIXTURE_DIR}/sample_project.ocam --select-setup
            --wcs-axis-test 0,30,30)
set_tests_properties(gui.wcs_axis_pick PROPERTIES LABELS gui TIMEOUT 120
    PASS_REGULAR_EXPRESSION "WCS X: [-]?0\\.000000 [-]?1\\.000000 [-]?0\\.000000"
    FAIL_REGULAR_EXPRESSION "FLIP MOVED THE STOCK")
# Flip on an axis with no pick (#161): with X and Z from picks and none made, the WCS's and then
# the stock's Z Flip is enabled, reverses Z and Y and keeps X, and unflipped puts them back.
add_test(NAME gui.wcs_flip_unpicked
    COMMAND oxcam-gui-test --settings-dir ${PROJECT_BINARY_DIR}/test-settings --quiet-windows
            --smoke-test ${OCAM_FIXTURE_DIR}/sample_project.ocam --select-setup
            --wcs-flip-unpicked-test)
set_tests_properties(gui.wcs_flip_unpicked PROPERTIES LABELS gui TIMEOUT 120
    PASS_REGULAR_EXPRESSION "flip without a pick: ok"
    FAIL_REGULAR_EXPRESSION "FLIP WITHOUT A PICK FAILED")
# Settings of their own: the preferences of whoever runs the tests stay untouched.
add_test(NAME gui.preferences
    COMMAND oxcam-gui-test --settings-dir ${PROJECT_BINARY_DIR}/test-settings
            --screenshot-preferences ${PROJECT_BINARY_DIR}/preferences.png
            --preferences-page 3 --preferences-type zlevel_rough)
set_tests_properties(gui.preferences PROPERTIES LABELS gui TIMEOUT 60)
# A key binding in the settings replaces the command's built-in shortcut.
file(WRITE ${PROJECT_BINARY_DIR}/test-settings-bindings/OxCAM/OxCAM.ini
     "[shortcuts]\nsetup.simulate=Ctrl+Shift+F5\n")
add_test(NAME gui.command_bindings
    COMMAND oxcam-gui-test --settings-dir ${PROJECT_BINARY_DIR}/test-settings-bindings
            --list-commands)
# Settings of OxCAM, formerly OpenCAM, carry over on the first start, once (ADR-0005).
add_test(NAME gui.settings_from_opencam
    COMMAND ${CMAKE_COMMAND} -DEXE=$<TARGET_FILE:oxcam-gui-test>
            -DDIR=${PROJECT_BINARY_DIR}/test-settings-opencam
            -P ${CMAKE_CURRENT_SOURCE_DIR}/CheckOpenCamSettings.cmake)
set_tests_properties(gui.settings_from_opencam PROPERTIES LABELS gui TIMEOUT 60)
# i18n/LibraryStrings.cpp (the libraries' texts, for lupdate) is up to date.
add_test(NAME gui.library_strings
    COMMAND ${CMAKE_COMMAND} -DEXE=$<TARGET_FILE:oxcam-i18n-strings>
            -DOUT=${PROJECT_BINARY_DIR}/LibraryStrings.cpp
            -DREF=${OCAM_GUI_SOURCE_DIR}/i18n/LibraryStrings.cpp
            -P ${OCAM_GUI_SOURCE_DIR}/i18n/CheckLibraryStrings.cmake)
set_tests_properties(gui.library_strings PROPERTIES LABELS gui TIMEOUT 60)
set_tests_properties(gui.command_bindings PROPERTIES LABELS gui TIMEOUT 60
    PASS_REGULAR_EXPRESSION "setup\\.simulate\tCtrl\\+Shift\\+F5\n")
# A key two toolpath modes share toggles between them (from whichever mode the last run
# left saved).
file(WRITE ${PROJECT_BINARY_DIR}/test-settings-cycle/OxCAM/OxCAM.ini
     "[General]\ntoolpathDisplay=0\n[shortcuts]\nview.toolpaths.all=T\nview.toolpaths.hidden=T\n")
add_test(NAME gui.shared_shortcut
    COMMAND oxcam-gui-test --settings-dir ${PROJECT_BINARY_DIR}/test-settings-cycle
            --press-shortcut T)
set_tests_properties(gui.shared_shortcut PROPERTIES LABELS gui TIMEOUT 60
    PASS_REGULAR_EXPRESSION
    "view\\.toolpaths\\.hidden\r?\nview\\.toolpaths\\.all\r?\nview\\.toolpaths\\.hidden;view\\.toolpaths\\.all\r?\nview\\.toolpaths\\.hidden\r?\nview\\.toolpaths\\.all")
# Enter in a tool editor field commits it and presses no button (it duplicated the tool).
# The turning preview draws the insert; ISO holders have their own editor and draw with it.
add_test(NAME gui.tool_preview_turning
    COMMAND oxcam-gui-test --settings-dir ${PROJECT_BINARY_DIR}/test-settings
            --screenshot-tools ${PROJECT_BINARY_DIR}/tool_preview_turning.png
            ${PROJECT_SOURCE_DIR}/data/tool-libraries/sample-metric.ocamtools
            --new-tool turning_insert)
add_test(NAME gui.turning_holder_shank
    COMMAND oxcam-gui-test --settings-dir ${PROJECT_BINARY_DIR}/test-settings
            --screenshot-tools ${PROJECT_BINARY_DIR}/turning_holder_shank.png
            ${PROJECT_SOURCE_DIR}/data/tool-libraries/sample-metric.ocamtools
            --new-turning-holder shank)
add_test(NAME gui.turning_holder_boring
    COMMAND oxcam-gui-test --settings-dir ${PROJECT_BINARY_DIR}/test-settings
            --screenshot-tools ${PROJECT_BINARY_DIR}/turning_holder_boring.png
            ${PROJECT_SOURCE_DIR}/data/tool-libraries/sample-metric.ocamtools
            --new-turning-holder boring)
add_test(NAME gui.solid_boring_bar
    COMMAND oxcam-gui-test --settings-dir ${PROJECT_BINARY_DIR}/test-settings
            --screenshot-tools ${PROJECT_BINARY_DIR}/solid_boring_bar.png
            ${PROJECT_SOURCE_DIR}/data/tool-libraries/sample-metric.ocamtools
            --new-tool solid_boring_bar)
set_tests_properties(gui.solid_boring_bar PROPERTIES LABELS gui TIMEOUT 60)
# A new face mill and a new dovetail cutter in the editor, with their previews (DL-0111).
add_test(NAME gui.tool_face_mill
    COMMAND oxcam-gui-test --settings-dir ${PROJECT_BINARY_DIR}/test-settings-new_tools
            --quiet-windows --screenshot-tools ${PROJECT_BINARY_DIR}/tool_face_mill.png
            ${PROJECT_SOURCE_DIR}/data/tool-libraries/sample-metric.ocamtools
            --new-tool face_mill)
add_test(NAME gui.tool_dovetail
    COMMAND oxcam-gui-test --settings-dir ${PROJECT_BINARY_DIR}/test-settings-new_tools
            --quiet-windows --screenshot-tools ${PROJECT_BINARY_DIR}/tool_dovetail.png
            ${PROJECT_SOURCE_DIR}/data/tool-libraries/sample-metric.ocamtools
            --new-tool dovetail_cutter)
set_tests_properties(gui.tool_face_mill gui.tool_dovetail PROPERTIES LABELS gui TIMEOUT 60)
# The holder editor driven through its widgets: what the checks do is in HolderEditorCheck.cpp.
add_test(NAME gui.holder_editor
    COMMAND oxcam-gui-test --settings-dir ${PROJECT_BINARY_DIR}/test-settings
            --check-holder-editor ${PROJECT_BINARY_DIR}/holder_editor)
set_tests_properties(gui.holder_editor PROPERTIES LABELS gui TIMEOUT 60)
# The tool library window's Import and folders (DL-0110): what the checks do is in
# ToolFoldersCheck.cpp.
add_test(NAME gui.tool_folders
    COMMAND oxcam-gui-test --settings-dir ${PROJECT_BINARY_DIR}/test-settings-tool_folders
            --quiet-windows --check-tool-folders ${PROJECT_BINARY_DIR}/tool_folders)
set_tests_properties(gui.tool_folders PROPERTIES LABELS gui TIMEOUT 60
    PASS_REGULAR_EXPRESSION "tool folders check: all ok")
# The lists of tool types in the tool library (issue #426): ToolTypesCheck.cpp.
add_test(NAME gui.tool_types
    COMMAND oxcam-gui-test --settings-dir ${PROJECT_BINARY_DIR}/test-settings-tool_types
            --quiet-windows --check-tool-types ${PROJECT_BINARY_DIR}/tool_types)
set_tests_properties(gui.tool_types PROPERTIES LABELS gui TIMEOUT 60
    PASS_REGULAR_EXPRESSION "tool types check: all ok")
# Values typed with units in fields (issue #158): what the checks do is in UnitFieldsCheck.cpp.
add_test(NAME gui.unit_fields
    COMMAND oxcam-gui-test --settings-dir ${PROJECT_BINARY_DIR}/test-settings-unit_fields
            --quiet-windows --check-unit-fields)
set_tests_properties(gui.unit_fields PROPERTIES LABELS gui TIMEOUT 60
    PASS_REGULAR_EXPRESSION "unit fields check: all ok")
# Operation defaults an earlier version saved (issue #409): OperationDefaultsCheck.cpp.
add_test(NAME gui.operation_defaults
    COMMAND oxcam-gui-test --settings-dir ${PROJECT_BINARY_DIR}/test-settings-operation_defaults
            --quiet-windows --check-operation-defaults)
set_tests_properties(gui.operation_defaults PROPERTIES LABELS gui TIMEOUT 60
    PASS_REGULAR_EXPRESSION "operation defaults check: all ok")
# Fields with formulas (issue #191): what the checks do is in FormulaFieldsCheck.cpp.
add_test(NAME gui.formula_fields
    COMMAND oxcam-gui-test --settings-dir ${PROJECT_BINARY_DIR}/test-settings-formula_fields
            --quiet-windows --check-formula-fields)
set_tests_properties(gui.formula_fields PROPERTIES LABELS gui TIMEOUT 60
    PASS_REGULAR_EXPRESSION "formula fields check: all ok"
    # Its own small window, on Qt's offscreen platform: its steps need the focus while events
    # are handled, which another test's window on a shared display (xvfb) can take at any time.
    ENVIRONMENT QT_QPA_PLATFORM=offscreen)
add_test(NAME gui.turning_holder_plain
    COMMAND oxcam-gui-test --settings-dir ${PROJECT_BINARY_DIR}/test-settings
            --screenshot-tools ${PROJECT_BINARY_DIR}/turning_holder_plain.png
            ${PROJECT_SOURCE_DIR}/data/tool-libraries/sample-metric.ocamtools
            --new-turning-holder plain)
set_tests_properties(gui.turning_holder_plain PROPERTIES LABELS gui TIMEOUT 60)
set_tests_properties(gui.tool_preview_turning gui.turning_holder_shank
    gui.turning_holder_boring PROPERTIES LABELS gui TIMEOUT 60)
add_test(NAME gui.tool_enter
    COMMAND oxcam-gui-test --settings-dir ${PROJECT_BINARY_DIR}/test-settings
            --screenshot-tools ${PROJECT_BINARY_DIR}/tool_enter.png
            ${PROJECT_SOURCE_DIR}/data/tool-libraries/sample-metric.ocamtools
            --select-tool 1 --press-enter)
set_tests_properties(gui.tool_enter PROPERTIES LABELS gui TIMEOUT 60)
# Picking another operation of the setup while its in-process stock is simulated, and the
# first again, lets the simulation go on (it started over).
add_test(NAME gui.stock_reselect
    COMMAND oxcam-gui-test --settings-dir ${PROJECT_BINARY_DIR}/reselect-settings
            --smoke-test ${OCAM_FIXTURE_DIR}/sample_project.ocam --reselect-test)
set_tests_properties(gui.stock_reselect PROPERTIES LABELS gui TIMEOUT 180)
# Geometry picking ends where the user leaves it (#275): another tab or a click on the project
# tree ends it as Done does (an open contour finished, what was picked kept), and a click outside
# the 3D view clears the view's selection. What the checks do is in PickExitCheck.cpp.
add_test(NAME gui.pick_exit
    COMMAND oxcam-gui-test --settings-dir ${PROJECT_BINARY_DIR}/test-settings --quiet-windows
            --smoke-test ${OCAM_FIXTURE_DIR}/sample_project.ocam --pick-exit-test)
set_tests_properties(gui.pick_exit PROPERTIES LABELS gui TIMEOUT 120
    PASS_REGULAR_EXPRESSION "pick exit: ok")
# The rows selected in an operation's geometry list stay highlighted in the view after the click
# (#665). What the checks do is in GeometryRowsCheck.cpp.
add_test(NAME gui.geometry_rows
    COMMAND oxcam-gui-test --settings-dir ${PROJECT_BINARY_DIR}/test-settings --quiet-windows
            --smoke-test ${OCAM_FIXTURE_DIR}/sample_project.ocam --geometry-rows-test)
set_tests_properties(gui.geometry_rows PROPERTIES LABELS gui TIMEOUT 120
    PASS_REGULAR_EXPRESSION "geometry rows: ok")
# A pick button waits for a new pick in the view (#437): with a face selected, an inspection
# feature's Pick, a height's Pick and Geometry Select clear the view's selection and fill in
# nothing until the face is clicked. What the checks do is in PickWaitsCheck.cpp.
add_test(NAME gui.pick_waits
    COMMAND oxcam-gui-test --settings-dir ${PROJECT_BINARY_DIR}/test-settings --quiet-windows
            --smoke-test ${OCAM_FIXTURE_DIR}/sample_project.ocam --pick-waits-test)
set_tests_properties(gui.pick_waits PROPERTIES LABELS gui TIMEOUT 120
    PASS_REGULAR_EXPRESSION "pick waits check: all ok")
# A wrapped contour's Closed pick on a cylinder takes a groove rim's whole outline around the
# rotary axis (#274): what the check does is in WrappedPickCheck.cpp.
add_test(NAME gui.wrapped_pick
    COMMAND oxcam-gui-test --settings-dir ${PROJECT_BINARY_DIR}/test-settings-wrapped_pick
            --quiet-windows --smoke-test ${OCAM_FIXTURE_DIR}/barrel_cam_project.ocam
            --wrapped-pick-test)
set_tests_properties(gui.wrapped_pick PROPERTIES LABELS gui TIMEOUT 180
    PASS_REGULAR_EXPRESSION "wrapped pick check: all ok")
# These run alone. Their steps need the keyboard focus or the active window while events are
# handled (keys typed into a field and Tab or Enter ending the edit, the wheel in a focused
# field, F2 and the rename editor in the tree), which another test's window on a shared display
# (xvfb) can take at any time; gui.wrapped_pick and gui.geometry_tab_spacing lose their pick in
# parallel runs. Their 3D views need that display, so Qt's offscreen platform (as
# gui.formula_fields uses) won't do.
set_tests_properties(gui.formula_places gui.project_variables gui.tree_rename gui.wheel_guard
    gui.turret_station_wrap gui.wrapped_pick gui.geometry_tab_spacing PROPERTIES RUN_SERIAL ON)
# GUI tests never touch the user's simulation cache.
get_property(guiTests DIRECTORY PROPERTY TESTS)
set_property(TEST ${guiTests} APPEND PROPERTY ENVIRONMENT "OXCAM_SIMULATION_CACHE=none"
    "OCAM_MEMORY_CAP_GB=${OCAM_TEST_MEMORY_CAP_GB}")

# What an update is checked with (UpdateVerificationTest.cpp); no window.
find_package(unofficial-sodium CONFIG REQUIRED)
target_sources(oxcam-gui-test PRIVATE ReleaseSigner.hpp)
target_link_libraries(oxcam-gui-test PRIVATE unofficial-sodium::sodium)
add_executable(test_update UpdateVerificationTest.cpp ReleaseSigner.hpp)
target_link_libraries(test_update PRIVATE oxcam_gui_lib unofficial-sodium::sodium
                                          Catch2::Catch2WithMain)
ocam_add_memory_cap(test_update ${OCAM_TEST_MEMORY_CAP_GB})
ocam_set_warnings(test_update)
if(MSVC)
    target_compile_definitions(test_update PRIVATE
        "OCAM_SIGNED_PROGRAM=\"${CMAKE_CXX_COMPILER}\""
        "OCAM_UNSIGNED_PROGRAM=\"$<TARGET_FILE:oxcam-cli>\"")
    add_dependencies(test_update oxcam-cli)
endif()
add_test(NAME update.verification COMMAND test_update)
set_tests_properties(update.verification PROPERTIES LABELS "gui-build" TIMEOUT 120)

# The user folder's first copy on Windows (UserFilesTest.cpp); no window.
add_executable(test_user_files UserFilesTest.cpp)
target_link_libraries(test_user_files PRIVATE oxcam_gui_lib Catch2::Catch2WithMain)
ocam_add_memory_cap(test_user_files ${OCAM_TEST_MEMORY_CAP_GB})
ocam_set_warnings(test_user_files)
add_test(NAME gui.user_files COMMAND test_user_files)
set_tests_properties(gui.user_files PROPERTIES LABELS "gui-build" TIMEOUT 120)
