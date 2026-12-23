# SPDX-FileCopyrightText: OxCAM contributors
# SPDX-License-Identifier: GPL-3.0-or-later
#
# An agent's milling project from a STEP file to G-code through oxcam-cli alone (ADR-0010 phase
# 2): a new project, the STEP imported, a setup with stock, a drill, a drilling operation on the
# holes a query names, toolpaths, then the post. Then what must be refused: a stale geometry id,
# a batch with a bad command (nothing written), and a project a running OxCAM has open.
#   cmake -DLAUNCHER=<oxcam-capped-run> -DCLI=<oxcam-cli> -DSTEP=<hole_levels.step>
#         -DWORK_DIR=<dir> -P EditToGcode.cmake

cmake_minimum_required(VERSION 3.25)

file(REMOVE_RECURSE "${WORK_DIR}")
file(MAKE_DIRECTORY "${WORK_DIR}")
set(project "${WORK_DIR}/plate.ocam")

# Runs oxcam-cli --json <args...>, expecting exit code `exit`; the JSON goes to `out`.
function(cli exit out)
    execute_process(COMMAND "${LAUNCHER}" "${CLI}" --json ${ARGN}
        OUTPUT_VARIABLE output
        ERROR_VARIABLE errors
        RESULT_VARIABLE result
        ${input})
    if(NOT result EQUAL exit)
        message(FATAL_ERROR "oxcam-cli ${ARGN} exited with ${result}, not ${exit}:\n${output}\n"
                            "${errors}")
    endif()
    set(${out} "${output}" PARENT_SCOPE)
    set(stderr "${errors}" PARENT_SCOPE)
endfunction()

function(expect json path expected)
    string(REPLACE "/" ";" keys "${path}")
    string(JSON value ERROR_VARIABLE error GET "${json}" ${keys})
    if(error OR NOT value STREQUAL "${expected}")
        message(FATAL_ERROR "${path} is '${value}', not '${expected}' (${error}):\n${json}")
    endif()
endfunction()

# A new project with the STEP file in it.
cli(0 out project new "${project}" --name Plate --model "${STEP}")
expect("${out}" "ok" "ON")
expect("${out}" "result/name" "Plate")
string(JSON ref GET "${out}" result models 0 ref)
string(JSON revision GET "${out}" result models 0 revision)

# A setup on it with stock around the part, and a drill.
cli(0 out edit "${project}" setup.add
    [=[{"name": "Op 1", "stock": {"shape": "box", "size": "offset_from_part", "offset_side": 2, "offset_top": 1}}]=])
expect("${out}" "result/name" "Op 1")
expect("${out}" "result/part" "${ref}")
expect("${out}" "result/stock/kind" "box")
cli(0 out edit "${project}" tool.add [=[{"type": "drill", "diameter": 6, "name": "6 mm drill"}]=])
expect("${out}" "result/number" "1")
# ADR-0004: the Default preset it gets is in the result.
expect("${out}" "result/presets/0/name" "Default")

# The holes, by query; one of 6 mm picks them all.
cli(0 out query "${project}" model.holes [=[{"setup": "Op 1"}]=])
string(JSON holes LENGTH "${out}" result holes)
set(hole "")
math(EXPR last "${holes} - 1")
foreach(i RANGE ${last})
    string(JSON diameter GET "${out}" result holes ${i} diameter)
    if(diameter MATCHES "^6(\\.0+)?$" AND hole STREQUAL "")
        string(JSON hole GET "${out}" result holes ${i} id)
    endif()
endforeach()
if(NOT hole MATCHES "^${ref}@${revision}:h[0-9]+$")
    message(FATAL_ERROR "no 6 mm hole id among the holes:\n${out}")
endif()
cli(0 out edit "${project}" operation.add
    "{\"setup\": \"Op 1\", \"type\": \"drill\", \"parameters\": {\"cycle\": \"peck\"}, \"name\": \"Drill 6\", \"geometry\": {\"same_size_as\": \"${hole}\"}}")
expect("${out}" "result/tool/name" "6 mm drill")
expect("${out}" "result/preset/name" "Default")
string(JSON picked LENGTH "${out}" result geometry)
if(NOT picked EQUAL 6)
    message(FATAL_ERROR "expected the 6 holes of the size, got ${picked}:\n${out}")
endif()

# Toolpaths, then G-code.
cli(0 out project toolpaths "${project}")
expect("${out}" "result/generated" "1")
cli(0 out project post "${project}" -o "${WORK_DIR}/plate.nc")
expect("${out}" "ok" "ON")
file(READ "${WORK_DIR}/plate.nc" gcode)
foreach(expected "(DRILL 6)" "T1 M06" "G83" "M30")
    string(FIND "${gcode}" "${expected}" at)
    if(at EQUAL -1)
        message(FATAL_ERROR "the G-code has no '${expected}':\n${gcode}")
    endif()
endforeach()

# Only some operations (#140): a complete program of just those, in program order; one turned off
# is not posted, and when all are, nothing is.
cli(0 out edit "${project}" operation.duplicate [=[{"operation": "Drill 6", "name": "Again"}]=])
cli(0 out project post "${project}" --operation Again -o "${WORK_DIR}/again.nc")
expect("${out}" "result/operations/0" "Again")
file(READ "${WORK_DIR}/again.nc" gcode)
foreach(expected "(AGAIN)" "T1 M06" "G83" "M30")
    string(FIND "${gcode}" "${expected}" at)
    if(at EQUAL -1)
        message(FATAL_ERROR "the partial program has no '${expected}':\n${gcode}")
    endif()
endforeach()
string(FIND "${gcode}" "(DRILL 6)" at)
if(NOT at EQUAL -1)
    message(FATAL_ERROR "the partial program posts an operation not asked for:\n${gcode}")
endif()
cli(0 out edit "${project}" operation.set [=[{"operation": "Again", "enabled": false}]=])
cli(1 out project post "${project}" --operation Again)
string(JSON message GET "${out}" result errors 0)
if(NOT message MATCHES "turned off")
    message(FATAL_ERROR "posting only operations turned off was not refused as such: ${message}")
endif()
cli(2 out project post "${project}" --operation "No such")
cli(0 out edit "${project}" operation.remove [=[{"operation": "Again"}]=])

# A stale id: refused, naming the argument.
cli(2 out edit "${project}" operation.geometry
    "{\"operation\": \"Drill 6\", \"add\": [\"${ref}@000000:f1\"]}")
expect("${out}" "error/path" "/add/0")
expect("${out}" "error/command" "operation.geometry")

# A batch with a bad second command: refused at index 1, and the file is as it was.
file(SHA256 "${project}" before)
file(WRITE "${WORK_DIR}/bad.json" [=[[
  {"command": "project.set", "args": {"name": "Renamed"}},
  {"command": "operation.set", "args": {"operation": "Drill 6", "parameters": {"no_such": 1}}}
]]=])
cli(2 out edit "${project}" --batch "${WORK_DIR}/bad.json")
expect("${out}" "error/index" "1")
expect("${out}" "error/path" "/parameters/no_such")
file(SHA256 "${project}" after)
if(NOT before STREQUAL after)
    message(FATAL_ERROR "a refused batch changed ${project}")
endif()
# A batch from stdin, written to another file.
file(WRITE "${WORK_DIR}/good.json"
    [=[[{"command": "operation.set", "args": {"operation": "Drill 6", "comment": "through"}},
        {"command": "project.set", "args": {"notes": "by an agent"}}]]=])
set(input INPUT_FILE "${WORK_DIR}/good.json")
cli(0 out edit "${project}" --batch - -o "${WORK_DIR}/plate2.ocam")
unset(input)
expect("${out}" "result/results/0/comment" "through")
if(NOT EXISTS "${WORK_DIR}/plate2.ocam")
    message(FATAL_ERROR "edit -o wrote no file")
endif()

# A project open in OxCAM (here: on another computer) is not edited behind its back.
file(WRITE "${project}.lock" [=[{"pid": 1, "computer": "another computer"}]=])
cli(2 out edit "${project}" project.set [=[{"notes": "x"}]=])
string(JSON message GET "${out}" error message)
if(NOT message MATCHES "plate.ocam is open in OxCAM.*--attach")
    message(FATAL_ERROR "unexpected refusal: ${message}")
endif()
# The user's override, for a computer that crashed.
cli(0 out edit "${project}" project.set [=[{"notes": "x"}]=] --ignore-lock)
# A lock left by a program that is gone (unreadable): a warning, then the edit.
file(WRITE "${project}.lock" "garbage")
cli(0 out edit "${project}" project.set [=[{"notes": "x"}]=])
if(NOT stderr MATCHES "no longer running")
    message(FATAL_ERROR "no warning about the stale lock:\n${stderr}")
endif()
# Reading ignores locks.
file(WRITE "${project}.lock" [=[{"pid": 1, "computer": "another computer"}]=])
cli(0 out project info "${project}")
file(REMOVE "${project}.lock")

message(STATUS "STEP to G-code through oxcam-cli: checked")
