# SPDX-FileCopyrightText: OxCAM contributors
# SPDX-License-Identifier: GPL-3.0-or-later

find_package(CLI11 CONFIG REQUIRED)

ocam_add_executable(oxcam-cli
    SOURCES main.cpp
    DEPS ocam::agent ocam::document ocam::view CLI11::CLI11)

if(OCAM_BUILD_TESTS)
    # The tests run oxcam-cli under the test memory cap; the program itself has none (ADR-0009).
    ocam_capped_command(cli oxcam-cli)
    add_test(NAME cli.version COMMAND ${cli} --version)
    set_tests_properties(cli.version PROPERTIES
        PASS_REGULAR_EXPRESSION "^oxcam-cli ${PROJECT_VERSION}"
        LABELS cli)
    add_test(NAME cli.info COMMAND ${cli} info)
    set_tests_properties(cli.info PROPERTIES
        PASS_REGULAR_EXPRESSION "internal units: mm, rad, s"
        LABELS cli)
    add_test(NAME cli.toollib_check_sample
        COMMAND ${cli} toollib check ${PROJECT_SOURCE_DIR}/data/tool-libraries/sample-metric.ocamtools)
    set_tests_properties(cli.toollib_check_sample PROPERTIES
        PASS_REGULAR_EXPRESSION "8 tools, 1 holders, no problems"
        LABELS cli)
    add_test(NAME cli.project_info
        COMMAND ${cli} project info ${OCAM_FIXTURE_DIR}/sample_project.ocam)
    set_tests_properties(cli.project_info PROPERTIES
        PASS_REGULAR_EXPRESSION "Setup 1 .G54., stock 102.000 x 62.000 x 31.000 mm, 3 operation"
        LABELS cli)
    add_test(NAME cli.project_toolpaths
        COMMAND ${cli} project toolpaths ${OCAM_FIXTURE_DIR}/sample_project.ocam)
    set_tests_properties(cli.project_toolpaths PROPERTIES
        PASS_REGULAR_EXPRESSION "3 of 3 operations generated"
        LABELS cli)
    add_test(NAME cli.project_toolpaths_fixtures
        COMMAND ${cli} project toolpaths ${OCAM_FIXTURE_DIR}/fixture_project.ocam)
    set_tests_properties(cli.project_toolpaths_fixtures PROPERTIES
        PASS_REGULAR_EXPRESSION "kept 1 mm clear of the fixtures.*3 of 3 operations generated"
        LABELS cli)
    add_test(NAME cli.project_info_workholding
        COMMAND ${cli} project info ${OCAM_FIXTURE_DIR}/vise_project.ocam)
    set_tests_properties(cli.project_info_workholding PROPERTIES
        PASS_REGULAR_EXPRESSION "workholding: Test vise, jaws 62.000 mm apart"
        LABELS cli)
    add_test(NAME cli.project_toolpaths_workholding
        COMMAND ${cli} project toolpaths ${OCAM_FIXTURE_DIR}/vise_project.ocam)
    set_tests_properties(cli.project_toolpaths_workholding PROPERTIES
        PASS_REGULAR_EXPRESSION "kept 1 mm clear of the workholding.*2 of 2 operations generated"
        LABELS cli)
    add_test(NAME cli.project_simulate_workholding
        COMMAND ${cli} project simulate ${OCAM_FIXTURE_DIR}/vise_project.ocam
                --resolution 1.0)
    set_tests_properties(cli.project_simulate_workholding PROPERTIES
        PASS_REGULAR_EXPRESSION "result: ok"
        FAIL_REGULAR_EXPRESSION "workholding collision"
        LABELS cli)
    add_test(NAME cli.project_post_verify
        COMMAND ${cli} project post ${OCAM_FIXTURE_DIR}/sample_project.ocam
                -o ${PROJECT_BINARY_DIR}/sample_project.nc --verify)
    set_tests_properties(cli.project_post_verify PROPERTIES
        PASS_REGULAR_EXPRESSION "verified: back-plotted G-code matches"
        FIXTURES_SETUP posted_program
        LABELS cli)
    add_test(NAME cli.backplot COMMAND ${cli} backplot ${PROJECT_BINARY_DIR}/sample_project.nc)
    set_tests_properties(cli.backplot PROPERTIES
        PASS_REGULAR_EXPRESSION "tools: 1, 2, 1"
        FIXTURES_REQUIRED posted_program
        LABELS cli)
    add_test(NAME cli.project_simulate
        COMMAND ${cli} project simulate ${OCAM_FIXTURE_DIR}/sample_project.ocam
                --resolution 0.25 --json ${PROJECT_BINARY_DIR}/sample_project.sim.json)
    set_tests_properties(cli.project_simulate PROPERTIES
        PASS_REGULAR_EXPRESSION "gouge 0.0 mm3.*result: ok"
        LABELS cli)
    add_test(NAME cli.project_simulate_3d
        COMMAND ${cli} project simulate ${OCAM_FIXTURE_DIR}/dome_project.ocam --resolution 0.5)
    set_tests_properties(cli.project_simulate_3d PROPERTIES
        PASS_REGULAR_EXPRESSION "gouge 0.0 mm3"
        LABELS cli
        TIMEOUT 900)
    add_test(NAME cli.project_simulate_pencil
        COMMAND ${cli} project simulate ${OCAM_FIXTURE_DIR}/fillet_pocket_project.ocam
                --resolution 0.25)
    set_tests_properties(cli.project_simulate_pencil PROPERTIES
        PASS_REGULAR_EXPRESSION "gouge 0.0 mm3.*result: ok"
        LABELS cli
        TIMEOUT 900)
    add_test(NAME cli.project_simulate_steep_shallow
        COMMAND ${cli} project simulate ${OCAM_FIXTURE_DIR}/dome_steep_shallow_project.ocam
                --resolution 0.25)
    set_tests_properties(cli.project_simulate_steep_shallow PROPERTIES
        PASS_REGULAR_EXPRESSION "gouge 0.0 mm3.*result: ok"
        LABELS cli
        TIMEOUT 900)
    add_test(NAME cli.project_post_lathe
        COMMAND ${cli} project post ${OCAM_FIXTURE_DIR}/shaft_project.ocam
                -o ${PROJECT_BINARY_DIR}/shaft_project.nc --verify)
    set_tests_properties(cli.project_post_lathe PROPERTIES
        PASS_REGULAR_EXPRESSION "verified: back-plotted G-code matches"
        LABELS cli)
    add_test(NAME cli.project_post_lathe_drilled
        COMMAND ${cli} project post ${OCAM_FIXTURE_DIR}/bored_project.ocam
                -o ${PROJECT_BINARY_DIR}/bored_project.nc --verify)
    set_tests_properties(cli.project_post_lathe_drilled PROPERTIES
        PASS_REGULAR_EXPRESSION "verified: back-plotted G-code matches"
        LABELS cli)
    add_test(NAME cli.project_post_lathe_wrapped
        COMMAND ${cli} project post ${OCAM_FIXTURE_DIR}/wrapped_project.ocam
                -o ${PROJECT_BINARY_DIR}/wrapped_project.nc --verify)
    set_tests_properties(cli.project_post_lathe_wrapped PROPERTIES
        PASS_REGULAR_EXPRESSION "verified: back-plotted G-code matches"
        LABELS cli)
    add_test(NAME cli.project_simulate_lathe
        COMMAND ${cli} project simulate ${OCAM_FIXTURE_DIR}/shaft_project.ocam --resolution 0.25)
    set_tests_properties(cli.project_simulate_lathe PROPERTIES
        PASS_REGULAR_EXPRESSION "gouge 0.0 mm3"
        LABELS cli
        TIMEOUT 900)
    add_test(NAME cli.project_post_4axis
        COMMAND ${cli} project post ${OCAM_FIXTURE_DIR}/rotary_project.ocam
                -o ${PROJECT_BINARY_DIR}/rotary_project.nc --verify)
    set_tests_properties(cli.project_post_4axis PROPERTIES
        PASS_REGULAR_EXPRESSION "verified: back-plotted G-code matches"
        LABELS cli)
    add_test(NAME cli.project_simulate_4axis
        COMMAND ${cli} project simulate ${OCAM_FIXTURE_DIR}/rotary_project.ocam --resolution 0.25)
    set_tests_properties(cli.project_simulate_4axis PROPERTIES
        PASS_REGULAR_EXPRESSION "gouge 0.0 mm3.*result: ok"
        LABELS cli
        TIMEOUT 900)
    add_test(NAME cli.project_post_5axis
        COMMAND ${cli} project post ${OCAM_FIXTURE_DIR}/dome5_project.ocam
                -o ${PROJECT_BINARY_DIR}/dome5_project.nc --verify)
    set_tests_properties(cli.project_post_5axis PROPERTIES
        PASS_REGULAR_EXPRESSION "verified: back-plotted G-code matches"
        LABELS cli)
    add_test(NAME cli.project_simulate_5axis
        COMMAND ${cli} project simulate ${OCAM_FIXTURE_DIR}/dome5_project.ocam --resolution 0.5)
    set_tests_properties(cli.project_simulate_5axis PROPERTIES
        PASS_REGULAR_EXPRESSION "gouge 0.0 mm3.*result: ok"
        LABELS cli
        TIMEOUT 900)
    # Swarf milling and tilted rest roughing (DL-0085) on the trunnion.
    add_test(NAME cli.project_post_swarf
        COMMAND ${cli} project post ${OCAM_FIXTURE_DIR}/swarf_project.ocam
                -o ${PROJECT_BINARY_DIR}/swarf_project.nc --verify)
    set_tests_properties(cli.project_post_swarf PROPERTIES
        PASS_REGULAR_EXPRESSION "verified: back-plotted G-code matches"
        LABELS cli
        TIMEOUT 900)
    add_test(NAME cli.project_simulate_swarf
        COMMAND ${cli} project simulate ${OCAM_FIXTURE_DIR}/swarf_project.ocam --resolution 0.5)
    set_tests_properties(cli.project_simulate_swarf PROPERTIES
        PASS_REGULAR_EXPRESSION "gouge 0.0 mm3.*result: ok"
        LABELS cli
        TIMEOUT 900)
    add_test(NAME cli.project_post_3plus2
        COMMAND ${cli} project post ${OCAM_FIXTURE_DIR}/plate32_project.ocam
                -o ${PROJECT_BINARY_DIR}/plate32_project.nc --verify)
    set_tests_properties(cli.project_post_3plus2 PROPERTIES
        PASS_REGULAR_EXPRESSION "verified: back-plotted G-code matches"
        LABELS cli)
    add_test(NAME cli.project_simulate_3plus2
        COMMAND ${cli} project simulate ${OCAM_FIXTURE_DIR}/plate32_project.ocam --resolution 0.5)
    set_tests_properties(cli.project_simulate_3plus2 PROPERTIES
        PASS_REGULAR_EXPRESSION "gouge 0.0 mm3.*result: ok"
        LABELS cli
        TIMEOUT 900)
    add_test(NAME cli.project_simulate_3plus2_machine
        COMMAND ${cli} project simulate ${OCAM_FIXTURE_DIR}/plate32_machine_project.ocam
                --resolution 0.5)
    set_tests_properties(cli.project_simulate_3plus2_machine PROPERTIES
        PASS_REGULAR_EXPRESSION "gouge 0.0 mm3.*result: ok"
        FAIL_REGULAR_EXPRESSION "machine collision"
        LABELS cli
        TIMEOUT 900)
    add_test(NAME cli.project_info_missing COMMAND ${cli} project info does-not-exist.ocam)
    set_tests_properties(cli.project_info_missing PROPERTIES WILL_FAIL TRUE LABELS cli)

    # --json, the queries and MCP (ADR-0010).
    add_test(NAME cli.json_info COMMAND ${cli} --json info)
    set_tests_properties(cli.json_info PROPERTIES
        PASS_REGULAR_EXPRESSION "\"exit_code\": 0,\n  \"ok\": true,.*\"commands_version\": 1"
        LABELS cli)
    add_test(NAME cli.json_project_info
        COMMAND ${cli} project info ${OCAM_FIXTURE_DIR}/sample_project.ocam --json)
    set_tests_properties(cli.json_project_info PROPERTIES
        PASS_REGULAR_EXPRESSION "\"name\": \"Setup 1\",.*\"work_offset\": \"G54\""
        FAIL_REGULAR_EXPRESSION "project: "
        LABELS cli)
    add_test(NAME cli.json_project_toolpaths
        COMMAND ${cli} --json project toolpaths ${OCAM_FIXTURE_DIR}/sample_project.ocam)
    set_tests_properties(cli.json_project_toolpaths PROPERTIES
        PASS_REGULAR_EXPRESSION "\"generated\": 3,.*\"total\": 3"
        FAIL_REGULAR_EXPRESSION "operations generated"
        LABELS cli)
    add_test(NAME cli.json_project_post
        COMMAND ${cli} --json project post ${OCAM_FIXTURE_DIR}/sample_project.ocam --verify)
    set_tests_properties(cli.json_project_post PROPERTIES
        PASS_REGULAR_EXPRESSION "\"gcode\": \"[^\"]*G[0-9].*\"verified\": true"
        LABELS cli)
    add_test(NAME cli.json_missing_file
        COMMAND ${cli} project info does-not-exist.ocam --json)
    set_tests_properties(cli.json_missing_file PROPERTIES
        PASS_REGULAR_EXPRESSION "\"error\": {\n    \"code\": \"Io\".*\"exit_code\": 2,\n  \"ok\": false"
        LABELS cli)
    add_test(NAME cli.json_usage COMMAND ${cli} --json project info)
    set_tests_properties(cli.json_usage PROPERTIES
        PASS_REGULAR_EXPRESSION "\"code\": \"Usage\".*\"exit_code\": 2"
        LABELS cli)
    add_test(NAME cli.commands COMMAND ${cli} commands --json)
    set_tests_properties(cli.commands PROPERTIES
        PASS_REGULAR_EXPRESSION "\"name\": \"model.holes\".*\"commands_version\": 1"
        LABELS cli)
    add_test(NAME cli.query_setup
        COMMAND ${cli} query ${OCAM_FIXTURE_DIR}/sample_project.ocam setup.get
                "{\"setup\": \"Setup 1\"}")
    set_tests_properties(cli.query_setup PROPERTIES
        PASS_REGULAR_EXPRESSION "\"kind\": \"box\""
        LABELS cli)
    add_test(NAME cli.query_refused
        COMMAND ${cli} --json query ${OCAM_FIXTURE_DIR}/sample_project.ocam setup.get
                "{\"setup\": 3}")
    set_tests_properties(cli.query_refused PROPERTIES
        PASS_REGULAR_EXPRESSION "\"path\": \"/setup\".*\"exit_code\": 2"
        LABELS cli)
    add_test(NAME cli.mcp_session
        COMMAND ${CMAKE_COMMAND} -DLAUNCHER=$<TARGET_FILE:oxcam-capped-run>
                -DCLI=$<TARGET_FILE:oxcam-cli> -DPROJECT=${OCAM_FIXTURE_DIR}/sample_project.ocam
                -DPROJECT2=${OCAM_FIXTURE_DIR}/vise_project.ocam
                -DWORK_DIR=${PROJECT_BINARY_DIR}/mcp-session
                -P ${PROJECT_SOURCE_DIR}/tests/cmake/McpSession.cmake)
    set_tests_properties(cli.mcp_session PROPERTIES
        PASS_REGULAR_EXPRESSION "MCP session: 31 answers checked"
        LABELS cli)
    # Progress, cancellation and requests answered while a simulation runs.
    add_test(NAME cli.mcp_async
        COMMAND ${CMAKE_COMMAND} -DLAUNCHER=$<TARGET_FILE:oxcam-capped-run>
                -DCLI=$<TARGET_FILE:oxcam-cli> -DPROJECT=${OCAM_FIXTURE_DIR}/sample_project.ocam
                -DWORK_DIR=${PROJECT_BINARY_DIR}/mcp-async
                -P ${PROJECT_SOURCE_DIR}/tests/cmake/McpAsync.cmake)
    set_tests_properties(cli.mcp_async PROPERTIES
        PASS_REGULAR_EXPRESSION "MCP async: checked"
        LABELS cli)
    # --attach with no window: structured errors, not a dead session.
    add_test(NAME cli.mcp_attach_no_window
        COMMAND ${CMAKE_COMMAND} -DLAUNCHER=$<TARGET_FILE:oxcam-capped-run>
                -DCLI=$<TARGET_FILE:oxcam-cli> -DPROJECT=${OCAM_FIXTURE_DIR}/sample_project.ocam
                -DWORK_DIR=${PROJECT_BINARY_DIR}/mcp-attach-no-window
                -P ${PROJECT_SOURCE_DIR}/tests/cmake/McpAttachRefused.cmake)
    set_tests_properties(cli.mcp_attach_no_window PROPERTIES
        PASS_REGULAR_EXPRESSION "MCP attach without a window: checked"
        LABELS cli)
    add_test(NAME cli.mcp_render
        COMMAND ${CMAKE_COMMAND} -DLAUNCHER=$<TARGET_FILE:oxcam-capped-run>
                -DCLI=$<TARGET_FILE:oxcam-cli> -DPNG_CHECK=$<TARGET_FILE:oxcam-png-check>
                -DPROJECT=${OCAM_FIXTURE_DIR}/sample_project.ocam -DOPERATION=Pocket
                -DWORK_DIR=${PROJECT_BINARY_DIR}/mcp-render -DREQUIRED=${OCAM_TESTS_REQUIRE_RENDER}
                -P ${PROJECT_SOURCE_DIR}/tests/cmake/McpRender.cmake)
    set_tests_properties(cli.mcp_render PROPERTIES
        PASS_REGULAR_EXPRESSION "MCP render: checked"
        SKIP_REGULAR_EXPRESSION "render skipped"
        LABELS cli)

    # A PNG without a window (ADR-0010 section 5). Skipped, by name, where there is no display.
    add_test(NAME cli.render
        COMMAND ${CMAKE_COMMAND} -DLAUNCHER=$<TARGET_FILE:oxcam-capped-run>
                -DCLI=$<TARGET_FILE:oxcam-cli> -DPNG_CHECK=$<TARGET_FILE:oxcam-png-check>
                -DPROJECT=${OCAM_FIXTURE_DIR}/sample_project.ocam -DOPERATION=Pocket
                -DWORK_DIR=${PROJECT_BINARY_DIR}/render -DREQUIRED=${OCAM_TESTS_REQUIRE_RENDER}
                -P ${PROJECT_SOURCE_DIR}/tests/cmake/Render.cmake)
    set_tests_properties(cli.render PROPERTIES
        PASS_REGULAR_EXPRESSION "render: checked"
        SKIP_REGULAR_EXPRESSION "render skipped"
        LABELS cli)
    if(NOT WIN32 AND NOT APPLE)
        # Without X, render says so by name and exits 2; it does not crash.
        add_test(NAME cli.render_no_display
            COMMAND ${CMAKE_COMMAND} -E env --unset=DISPLAY --unset=WAYLAND_DISPLAY
                    $<TARGET_FILE:oxcam-capped-run> $<TARGET_FILE:oxcam-cli> --json render
                    ${OCAM_FIXTURE_DIR}/sample_project.ocam
                    -o ${PROJECT_BINARY_DIR}/render-no-display.png)
        set_tests_properties(cli.render_no_display PROPERTIES
            PASS_REGULAR_EXPRESSION "\"code\": \"NoDisplay\".*\"exit_code\": 2"
            LABELS cli)
        add_test(NAME cli.mcp_render_no_display
            COMMAND ${CMAKE_COMMAND} -E env --unset=DISPLAY --unset=WAYLAND_DISPLAY
                    ${CMAKE_COMMAND} -DLAUNCHER=$<TARGET_FILE:oxcam-capped-run>
                    -DCLI=$<TARGET_FILE:oxcam-cli> -DPNG_CHECK=$<TARGET_FILE:oxcam-png-check>
                    -DPROJECT=${OCAM_FIXTURE_DIR}/sample_project.ocam -DOPERATION=Pocket
                    -DWORK_DIR=${PROJECT_BINARY_DIR}/mcp-render-no-display -DEXPECT=NoDisplay
                    -P ${PROJECT_SOURCE_DIR}/tests/cmake/McpRender.cmake)
        set_tests_properties(cli.mcp_render_no_display PROPERTIES
            PASS_REGULAR_EXPRESSION "MCP render: refused with NoDisplay"
            LABELS cli)
        # A display whose X server has no OpenGL (GLX): NoOpenGL, by name, not a crash.
        find_program(OCAM_XVFB_RUN xvfb-run)
        if(OCAM_XVFB_RUN)
            add_test(NAME cli.render_no_opengl
                COMMAND ${OCAM_XVFB_RUN} -a -s "-extension GLX"
                        $<TARGET_FILE:oxcam-capped-run> $<TARGET_FILE:oxcam-cli> --json render
                        ${OCAM_FIXTURE_DIR}/sample_project.ocam
                        -o ${PROJECT_BINARY_DIR}/render-no-opengl.png)
            set_tests_properties(cli.render_no_opengl PROPERTIES
                PASS_REGULAR_EXPRESSION "\"code\": \"NoOpenGL\".*\"exit_code\": 2"
                LABELS cli)
        endif()
    endif()

    # An agent's project from a STEP file to G-code, through the CLI and through MCP alone.
    add_test(NAME cli.edit_step_to_gcode
        COMMAND ${CMAKE_COMMAND} -DLAUNCHER=$<TARGET_FILE:oxcam-capped-run>
                -DCLI=$<TARGET_FILE:oxcam-cli> -DSTEP=${OCAM_FIXTURE_DIR}/hole_levels.step
                -DWORK_DIR=${PROJECT_BINARY_DIR}/edit-step-to-gcode
                -P ${PROJECT_SOURCE_DIR}/tests/cmake/EditToGcode.cmake)
    set_tests_properties(cli.edit_step_to_gcode PROPERTIES
        PASS_REGULAR_EXPRESSION "STEP to G-code through oxcam-cli: checked"
        LABELS cli)
    add_test(NAME cli.mcp_edit_step_to_gcode
        COMMAND ${CMAKE_COMMAND} -DLAUNCHER=$<TARGET_FILE:oxcam-capped-run>
                -DCLI=$<TARGET_FILE:oxcam-cli> -DSTEP=${OCAM_FIXTURE_DIR}/hole_levels.step
                -DWORK_DIR=${PROJECT_BINARY_DIR}/mcp-edit-step-to-gcode
                -P ${PROJECT_SOURCE_DIR}/tests/cmake/McpEditToGcode.cmake)
    set_tests_properties(cli.mcp_edit_step_to_gcode PROPERTIES
        PASS_REGULAR_EXPRESSION "STEP to G-code through oxcam-cli mcp: checked"
        LABELS cli)
    add_test(NAME cli.lathe_edit_step_to_gcode
        COMMAND ${CMAKE_COMMAND} -DLAUNCHER=$<TARGET_FILE:oxcam-capped-run>
                -DCLI=$<TARGET_FILE:oxcam-cli> -DSTEP=${OCAM_FIXTURE_DIR}/shaft.step
                -DCHUCK=${OCAM_FIXTURE_DIR}/chuck.ocamhold -DDATA=${PROJECT_SOURCE_DIR}/data
                -DWORK_DIR=${PROJECT_BINARY_DIR}/lathe-edit-step-to-gcode
                -P ${PROJECT_SOURCE_DIR}/tests/cmake/LatheEditToGcode.cmake)
    set_tests_properties(cli.lathe_edit_step_to_gcode PROPERTIES
        PASS_REGULAR_EXPRESSION "lathe STEP to G-code through oxcam-cli: checked"
        LABELS cli)

    # The whole of stdout: the text people read stays as it was (golden), and with --json it is
    # one JSON document and nothing else (tests/cmake/CliOutput.cmake).
    function(ocam_cli_output name exit)
        cmake_parse_arguments(arg "MASK" "GOLDEN;EXPECT" "ARGS" ${ARGN})
        set(defines -DLAUNCHER=$<TARGET_FILE:oxcam-capped-run> -DCLI=$<TARGET_FILE:oxcam-cli>
                    -DEXIT=${exit})
        list(JOIN arg_ARGS "|" args)
        list(APPEND defines "-DARGS=${args}")
        if(arg_GOLDEN)
            list(APPEND defines -DGOLDEN=${PROJECT_SOURCE_DIR}/tests/golden/cli/${arg_GOLDEN})
        endif()
        if(arg_MASK)
            list(APPEND defines -DMASK=ON)
        endif()
        if(arg_EXPECT)
            list(APPEND defines "-DEXPECT=${arg_EXPECT}")
        endif()
        add_test(NAME ${name} COMMAND ${CMAKE_COMMAND} ${defines}
                 -P ${PROJECT_SOURCE_DIR}/tests/cmake/CliOutput.cmake)
        set_tests_properties(${name} PROPERTIES PASS_REGULAR_EXPRESSION "output checked"
                             LABELS cli)
    endfunction()
    ocam_cli_output(cli.text_project_info 0 GOLDEN project_info.txt
        ARGS project info ${OCAM_FIXTURE_DIR}/sample_project.ocam)
    ocam_cli_output(cli.text_project_info_problems 1 GOLDEN project_info_problems.txt
        ARGS project info ${OCAM_FIXTURE_DIR}/problems_project.ocam)
    ocam_cli_output(cli.text_project_toolpaths 0 GOLDEN project_toolpaths.txt MASK
        ARGS project toolpaths ${OCAM_FIXTURE_DIR}/sample_project.ocam)
    ocam_cli_output(cli.text_project_simulate 0 GOLDEN project_simulate.txt MASK
        ARGS project simulate ${OCAM_FIXTURE_DIR}/sample_project.ocam --resolution 1.0)
    ocam_cli_output(cli.json_project_info_problems 1
        EXPECT "ok=OFF|exit_code=1|commands_version=1|result/problems/0=tools: tool number 1 is used more than once|result/setups/0/machine/id="
        ARGS --json project info ${OCAM_FIXTURE_DIR}/problems_project.ocam)
    ocam_cli_output(cli.json_project_post_output 0
        EXPECT "ok=ON|result/verified=ON"
        ARGS --json project post ${OCAM_FIXTURE_DIR}/sample_project.ocam
             -o ${PROJECT_BINARY_DIR}/sample_project_json.nc --verify)
    ocam_cli_output(cli.json_project_simulate 0
        EXPECT "ok=ON|exit_code=0|result/result=ok"
        ARGS --json project simulate ${OCAM_FIXTURE_DIR}/sample_project.ocam --resolution 1.0)
endif()
