# SPDX-FileCopyrightText: OxCAM contributors
# SPDX-License-Identifier: GPL-3.0-or-later
#
# An agent's lathe project from a STEP file to G-code through oxcam-cli alone (ADR-0010 phase
# 5): a tool library made and filled with `toollib edit`, then a new project with the shaft, the
# lathe from its machine file, a setup on it with a chuck from its workholding file and a live
# centre from the examples, a turning tool from the library, facing, roughing and finishing, a
# post copied into the project and chosen for the setup, toolpaths and G-code. What a setup uses
# is not removed, and the G-code comes from the project's post.
#   cmake -DLAUNCHER=<oxcam-capped-run> -DCLI=<oxcam-cli> -DSTEP=<shaft.step>
#         -DCHUCK=<chuck.ocamhold> -DDATA=<data dir> -DWORK_DIR=<dir> -P LatheEditToGcode.cmake

cmake_minimum_required(VERSION 3.25)

file(REMOVE_RECURSE "${WORK_DIR}")
file(MAKE_DIRECTORY "${WORK_DIR}")
set(project "${WORK_DIR}/shaft.ocam")
set(library "${WORK_DIR}/lathe.ocamtools")

# Runs oxcam-cli --json <args...>, expecting exit code `exit`; the JSON goes to `out`.
function(cli exit out)
    execute_process(COMMAND "${LAUNCHER}" "${CLI}" --json ${ARGN}
        OUTPUT_VARIABLE output
        ERROR_VARIABLE errors
        RESULT_VARIABLE result)
    if(NOT result EQUAL exit)
        message(FATAL_ERROR "oxcam-cli ${ARGN} exited with ${result}, not ${exit}:\n${output}\n"
                            "${errors}")
    endif()
    set(${out} "${output}" PARENT_SCOPE)
endfunction()

function(expect json path expected)
    string(REPLACE "/" ";" keys "${path}")
    string(JSON value ERROR_VARIABLE error GET "${json}" ${keys})
    if(error OR NOT value STREQUAL "${expected}")
        message(FATAL_ERROR "${path} is '${value}', not '${expected}' (${error}):\n${json}")
    endif()
endfunction()

function(expect_match json path pattern)
    string(REPLACE "/" ";" keys "${path}")
    string(JSON value ERROR_VARIABLE error GET "${json}" ${keys})
    if(error OR NOT value MATCHES "${pattern}")
        message(FATAL_ERROR "${path} is '${value}', not like '${pattern}' (${error}):\n${json}")
    endif()
endfunction()

# A tool library of the agent's: a turning tool in it.
cli(0 out toollib edit "${library}" toollib.new [=[{"name": "Lathe tools"}]=])
expect("${out}" "result/name" "Lathe tools")
cli(0 out toollib edit "${library}" toollib.add
    [=[{"type": "turning_insert", "name": "CNMG 120404", "number": 4, "fields": {"insert": {"nose_radius": 0.4}}}]=])
expect("${out}" "result/number" "4")
# A refusal leaves the file as it was. (A library's tools may share a number, DL-0110; a negative
# one is refused.)
file(SHA256 "${library}" before)
cli(2 out toollib edit "${library}" toollib.add [=[{"type": "drill", "number": -1}]=])
expect_match("${out}" "error/message" "1 or more, or 0 for none yet")
file(SHA256 "${library}" after)
if(NOT before STREQUAL after)
    message(FATAL_ERROR "a refused toollib.add changed ${library}")
endif()

# The project: the shaft, the lathe from its machine file.
cli(0 out project new "${project}" --name Shaft --model "${STEP}")
expect("${out}" "result/name" "Shaft")
cli(0 out edit "${project}" machine.add
    "{\"library\": \"${DATA}/machines/generic-lathe-turret.json\"}")
expect("${out}" "result/id" "generic-lathe-turret")

# A setup on it: the part's front face (z 80) is Z0, stock around it and 40 mm in the chuck.
cli(0 out edit "${project}" setup.add [=[{
    "name": "On the spindle", "machine": "generic-lathe-turret",
    "stock": {"shape": "box", "size": "offset_from_part", "offset_side": 1, "offset_top": 1,
              "offset_bottom": 40},
    "fields": {"wcs": {"origin": [0, 0, 80], "z_axis": [0, 0, 1], "x_axis": [1, 0, 0]},
               "origin_from": null}}]=])
expect("${out}" "result/machine/id" "generic-lathe-turret")
expect("${out}" "result/wcs/origin/2" "80.0")

# The chuck from its workholding file, and a live centre from the examples.
cli(0 out edit "${project}" setup.workholding
    "{\"setup\": \"On the spindle\", \"library\": \"${CHUCK}\"}")
cli(0 out query "${project}" setup.get [=[{"setup": "On the spindle"}]=])
string(JSON chuck GET "${out}" result workholding)
cli(0 out edit "${project}" fitting.add [=[{"source": "Live centre (generic)"}]=])
expect("${out}" "result/name" "Live centre (generic)")
string(JSON centre GET "${out}" result id)
cli(0 out edit "${project}" fitting.add
    [=[{"source": "Block for a 25 mm shank across (generic)"}]=])
string(JSON block GET "${out}" result id)
# The chuck's template is the setup's: not removed.
cli(2 out edit "${project}" workholding.remove "{\"workholding\": \"${chuck}\"}")
expect_match("${out}" "error/message" "setup On the spindle")

# The turning tool from the library, then facing, roughing and finishing with it.
cli(0 out edit "${project}" tool.from_library "{\"library\": \"${library}\", \"tool\": \"T4\"}")
expect("${out}" "result/name" "CNMG 120404")
string(JSON tool GET "${out}" result id)
foreach(op "turn_face;Face" "turn_rough;Rough" "turn_finish;Finish")
    list(GET op 0 type)
    list(GET op 1 name)
    cli(0 out edit "${project}" operation.add
        "{\"setup\": \"On the spindle\", \"type\": \"${type}\", \"name\": \"${name}\"}")
    expect("${out}" "result/tool/name" "CNMG 120404")
    expect("${out}" "result/preset/name" "Default")
endforeach()

# The live centre on the tailstock, the tool in a block on station 4 of the turret.
cli(0 out edit "${project}" setup.set "{\"setup\": \"On the spindle\", \"fields\": {
    \"tailstock\": {\"tip_z\": 120, \"centre\": \"${centre}\"},
    \"turret\": [{\"tool\": \"${tool}\"}],
    \"turret_blocks\": [{\"station\": 4, \"block\": \"${block}\"}]}}")
# What the setup holds stays: the centre on its tailstock, the block on its turret.
cli(2 out edit "${project}" fitting.remove "{\"fitting\": \"${centre}\"}")
expect_match("${out}" "error/message" "setup On the spindle")
cli(2 out edit "${project}" fitting.remove "{\"fitting\": \"${block}\"}")
expect_match("${out}" "error/message" "setup On the spindle")

# A post copied into the project and chosen for the setup; while the setup uses it, it stays.
cli(0 out edit "${project}" post.add "{\"path\": \"${DATA}/posts/fanuc-generic-lathe.js\"}")
expect("${out}" "result/file" "fanuc-generic-lathe.js")
cli(0 out edit "${project}" setup.set [=[{"setup": "On the spindle",
    "fields": {"post": {"id": "fanuc-generic-lathe", "source": "project"}}}]=])
cli(2 out edit "${project}" post.remove [=[{"post": "fanuc-generic-lathe.js"}]=])
expect_match("${out}" "error/message" "setup On the spindle")

# Toolpaths, then G-code.
cli(0 out project toolpaths "${project}")
expect("${out}" "result/generated" "3")
cli(0 out project post "${project}" -o "${WORK_DIR}/shaft.nc")
expect("${out}" "ok" "ON")
file(READ "${WORK_DIR}/shaft.nc" gcode)
foreach(expected "(FACE)" "(ROUGH)" "(FINISH)" "T0404" "G96 S200" "M30")
    string(FIND "${gcode}" "${expected}" at)
    if(at EQUAL -1)
        message(FATAL_ERROR "the G-code has no '${expected}':\n${gcode}")
    endif()
endforeach()

# The project's own copy posts it: a copy that ends with M99 posts M99, and the file's source
# back gives the same program. A copy that does not load, or that names another post while the
# setup uses it, is refused.
file(READ "${DATA}/posts/fanuc-generic-lathe.js" source)
function(post_source name text)
    string(REPLACE "\\" "\\\\" escaped "${text}")
    string(REPLACE "\"" "\\\"" escaped "${escaped}")
    string(REPLACE "\r" "\\r" escaped "${escaped}")
    string(REPLACE "\n" "\\n" escaped "${escaped}")
    string(REPLACE "\t" "\\t" escaped "${escaped}")
    file(WRITE "${WORK_DIR}/${name}.json" "[{\"command\": \"post.set\", \"args\": {\"post\": "
         "\"fanuc-generic-lathe.js\", \"fields\": {\"source\": \"${escaped}\"}}}]")
endfunction()
string(REPLACE [=[default: "end", choices]=] [=[default: "repeat", choices]=] repeat "${source}")
post_source(repeat "${repeat}")
cli(0 out edit "${project}" --batch "${WORK_DIR}/repeat.json")
cli(0 out project post "${project}" -o "${WORK_DIR}/repeat.nc")
file(READ "${WORK_DIR}/repeat.nc" repeated)
string(FIND "${repeated}" "M99" at)
if(at EQUAL -1)
    message(FATAL_ERROR "the project's copy of the post was not used:\n${repeated}")
endif()
post_source(restore "${source}")
cli(0 out edit "${project}" --batch "${WORK_DIR}/restore.json")
cli(0 out project post "${project}" -o "${WORK_DIR}/again.nc")
file(READ "${WORK_DIR}/again.nc" again)
if(NOT again STREQUAL gcode)
    message(FATAL_ERROR "the restored post gives other G-code")
endif()
cli(2 out edit "${project}" post.set
    [=[{"post": "fanuc-generic-lathe.js", "fields": {"source": "no_such_name\n"}}]=])
expect("${out}" "error/path" "/fields")
string(REPLACE [=[id: "fanuc-generic-lathe"]=] [=[id: "my-lathe"]=] renamed "${source}")
post_source(renamed "${renamed}")
cli(2 out edit "${project}" --batch "${WORK_DIR}/renamed.json")
expect_match("${out}" "error/message" "setup On the spindle")

message(STATUS "lathe STEP to G-code through oxcam-cli: checked")
