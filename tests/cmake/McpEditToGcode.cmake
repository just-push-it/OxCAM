# SPDX-FileCopyrightText: OxCAM contributors
# SPDX-License-Identifier: GPL-3.0-or-later
#
# An agent's milling project from a STEP file to G-code through `oxcam-cli mcp` alone (ADR-0010
# phase 2). Two sessions, as an agent works: the first makes the project (new, a batch adding a
# setup with stock and a drill, undo and redo of it), lists the holes and saves; the second
# opens it, adds a drilling operation on a hole id the first session's query gave, is refused a
# stale id, generates, posts and saves.
#   cmake -DLAUNCHER=<oxcam-capped-run> -DCLI=<oxcam-cli> -DSTEP=<hole_levels.step>
#         -DWORK_DIR=<dir> -P McpEditToGcode.cmake

cmake_minimum_required(VERSION 3.25)

file(REMOVE_RECURSE "${WORK_DIR}")
file(MAKE_DIRECTORY "${WORK_DIR}")
file(TO_CMAKE_PATH "${STEP}" step)
set(project "${WORK_DIR}/plate.ocam")
set(nc "${WORK_DIR}/plate.nc")

# Runs one session of `requests` (a list of JSON lines); its answers become answer_<n>.
macro(session name)
    string(JOIN "\n" input ${requests})
    file(WRITE "${WORK_DIR}/${name}.in" "${input}\n")
    execute_process(COMMAND "${LAUNCHER}" "${CLI}" mcp
        INPUT_FILE "${WORK_DIR}/${name}.in"
        OUTPUT_VARIABLE output
        ERROR_VARIABLE errors
        RESULT_VARIABLE result)
    file(WRITE "${WORK_DIR}/${name}.out" "${output}")
    if(NOT result EQUAL 0)
        message(FATAL_ERROR "oxcam-cli mcp exited with ${result}:\n${errors}")
    endif()
    set(count 0)
    set(rest "${output}")
    while(NOT rest STREQUAL "")
        string(FIND "${rest}" "\n" newline)
        string(SUBSTRING "${rest}" 0 ${newline} line)
        math(EXPR next "${newline} + 1")
        string(SUBSTRING "${rest}" ${next} -1 rest)
        set(answer_${count} "${line}")
        math(EXPR count "${count} + 1")
    endwhile()
    list(LENGTH requests expected)
    if(NOT count EQUAL expected)
        message(FATAL_ERROR "${name}: expected ${expected} answers, got ${count}:\n${output}")
    endif()
endmacro()

function(expect index path expected)
    string(REPLACE "/" ";" keys "${path}")
    string(JSON value ERROR_VARIABLE error GET "${answer_${index}}" result structuredContent
           ${keys})
    if(error OR NOT value STREQUAL "${expected}")
        message(FATAL_ERROR "answer ${index}: ${path} is '${value}', not '${expected}' "
                            "(${error}):\n${answer_${index}}")
    endif()
endfunction()

function(call id tool arguments out)
    set(${out} "{\"jsonrpc\":\"2.0\",\"id\":${id},\"method\":\"tools/call\",\"params\":{\"name\":\"${tool}\",\"arguments\":${arguments}}}" PARENT_SCOPE)
endfunction()

set(init [=[{"jsonrpc":"2.0","id":0,"method":"initialize","params":{"protocolVersion":"2025-06-18","capabilities":{},"clientInfo":{"name":"ctest","version":"1"}}}]=])

# Session 1: make it.
call(1 new "{\"path\":\"${project}\",\"name\":\"Plate\",\"model\":\"${step}\"}" new)
call(2 edit [=[{"commands":[
    {"command":"setup.add","args":{"name":"Op 1","stock":{"shape":"box","size":"offset_from_part","offset_side":2,"offset_top":1}}},
    {"command":"tool.add","args":{"type":"drill","diameter":6,"name":"6 mm drill"}}],
  "label":"Agent: setup and drill"}]=] batch)
string(REPLACE "\n" "" batch "${batch}")
call(3 undo "{}" undo)
call(4 query [=[{"command":"project.get"}]=] after_undo)
call(5 redo "{}" redo)
call(6 query [=[{"command":"model.holes","args":{"setup":"Op 1"}}]=] holes)
call(7 save "{}" save)
set(requests "${init}" "${new}" "${batch}" "${undo}" "${after_undo}" "${redo}" "${holes}"
    "${save}")
session(make)
expect(1 "ok" "ON")
expect(1 "result/models/0/name" "hole_levels")
expect(2 "ok" "ON")
expect(2 "result/results/0/name" "Op 1")
expect(2 "result/results/1/presets/0/name" "Default")
expect(3 "result/undone" "Agent: setup and drill") # the batch was one step
string(JSON setups LENGTH "${answer_4}" result structuredContent result setups)
if(NOT setups EQUAL 0)
    message(FATAL_ERROR "undo left ${setups} setups:
${answer_4}")
endif()
expect(5 "result/redone" "Agent: setup and drill")
expect(7 "result/modified" "OFF")
if(NOT EXISTS "${project}")
    message(FATAL_ERROR "save wrote no ${project}")
endif()
# The query's answer names the holes: take one of 6 mm.
string(JSON n LENGTH "${answer_6}" result structuredContent result holes)
math(EXPR last "${n} - 1")
set(hole "")
foreach(i RANGE ${last})
    string(JSON d GET "${answer_6}" result structuredContent result holes ${i} diameter)
    if(d MATCHES "^6(\\.0+)?$" AND hole STREQUAL "")
        string(JSON hole GET "${answer_6}" result structuredContent result holes ${i} id)
    endif()
endforeach()
string(REGEX REPLACE "@.*" "" ref "${hole}")
if(hole STREQUAL "")
    message(FATAL_ERROR "no 6 mm hole:\n${answer_6}")
endif()

# Session 2: open it, operate, post.
call(1 open "{\"path\":\"${project}\"}" open)
call(2 edit "{\"command\":\"operation.add\",\"args\":{\"setup\":\"Op 1\",\"type\":\"drill\",\"name\":\"Drill 6\",\"parameters\":{\"peck_depth\":3},\"geometry\":{\"same_size_as\":\"${hole}\"}}}" add)
call(3 edit "{\"command\":\"operation.geometry\",\"args\":{\"operation\":\"Drill 6\",\"add\":[\"${ref}@000000:f1\"]}}" stale)
call(4 edit [=[{"command":"operation.set","args":{"operation":"Drill 6","parameters":{"peck_depth":-1}}}]=] bad)
call(5 edit [=[{"command":"project.get"}]=] notedit)
call(6 generate "{}" generate)
call(7 post "{\"output\":\"${nc}\"}" post)
call(8 save "{}" save)
set(requests "${init}" "${open}" "${add}" "${stale}" "${bad}" "${notedit}" "${generate}"
    "${post}" "${save}")
session(operate)
expect(1 "ok" "ON")
expect(2 "ok" "ON")
expect(2 "result/tool/name" "6 mm drill")
string(JSON picked LENGTH "${answer_2}" result structuredContent result geometry)
if(NOT picked EQUAL 6)
    message(FATAL_ERROR "expected the 6 holes of the size, got ${picked}:\n${answer_2}")
endif()
expect(3 "ok" "OFF")
expect(3 "error/path" "/add/0")
expect(4 "ok" "OFF")
expect(4 "error/path" "/parameters/peck_depth")
expect(5 "ok" "OFF")
expect(6 "ok" "ON")
expect(6 "result/generated" "1")
expect(7 "ok" "ON")
expect(8 "ok" "ON")
file(READ "${nc}" gcode)
foreach(expected "(DRILL 6)" "T1 M06" "G83" "M30")
    string(FIND "${gcode}" "${expected}" at)
    if(at EQUAL -1)
        message(FATAL_ERROR "the G-code has no '${expected}':\n${gcode}")
    endif()
endforeach()

# Session 3: what must be refused. Opening a project again over unsaved changes; args with a
# batch; saving a project another OxCAM (here: on another computer) has open, unless told to.
call(1 open "{\"path\":\"${project}\"}" open)
call(2 edit [=[{"command":"project.set","args":{"notes":"unsaved"}}]=] change)
call(3 open "{\"path\":\"${project}\"}" reopen)
call(4 edit [=[{"commands":[{"command":"project.set","args":{"notes":"x"}}],"args":{}}]=] both)
call(5 save "{}" held)
call(6 save [=[{"ignore_lock":true}]=] forced)
call(7 open "{\"path\":\"${project}\"}" again)
set(requests "${init}" "${open}" "${change}" "${reopen}" "${both}" "${held}" "${forced}"
    "${again}")
file(WRITE "${project}.lock" [=[{"pid": 1, "computer": "another computer"}]=])
session(refuse)
file(REMOVE "${project}.lock")
expect(2 "ok" "ON")
expect(3 "ok" "OFF")
expect(3 "error/path" "/path")
expect(4 "ok" "OFF")
expect(4 "error/path" "/args")
expect(5 "ok" "OFF")
string(JSON message GET "${answer_5}" result structuredContent error message)
if(NOT message MATCHES "plate.ocam is open in OxCAM")
    message(FATAL_ERROR "unexpected refusal: ${message}")
endif()
expect(6 "ok" "ON")
expect(7 "ok" "ON") # saved, so it opens again
expect(7 "result/notes" "unsaved")

message(STATUS "STEP to G-code through oxcam-cli mcp: checked")
