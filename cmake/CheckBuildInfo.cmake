# SPDX-FileCopyrightText: OxCAM contributors
# SPDX-License-Identifier: GPL-3.0-or-later
#
# Checks WriteBuildInfo.cmake in WORK_DIR: what counts as a release build.

find_program(GIT git REQUIRED)
file(REMOVE_RECURSE "${WORK_DIR}")
file(MAKE_DIRECTORY "${WORK_DIR}/repo/inside" )

function(run_git)
    execute_process(COMMAND "${GIT}" -C "${WORK_DIR}/repo" -c user.name=check
            -c user.email=check@example.invalid -c commit.gpgsign=false -c tag.gpgsign=false ${ARGN}
        COMMAND_ERROR_IS_FATAL ANY OUTPUT_QUIET)
endfunction()

# Fails unless the build info of `folder`, with the environment settings in ARGN, matches.
function(expect what folder pattern)
    execute_process(
        COMMAND "${CMAKE_COMMAND}" -E env --unset=GITHUB_ACTIONS --unset=GITHUB_REF ${ARGN}
                "${CMAKE_COMMAND}" "-DSOURCE_DIR=${WORK_DIR}/${folder}" -DVERSION=9.8.7
                "-DOUTPUT=${WORK_DIR}/BuildInfo.cpp" -P "${CMAKE_CURRENT_LIST_DIR}/WriteBuildInfo.cmake"
        COMMAND_ERROR_IS_FATAL ANY)
    file(READ "${WORK_DIR}/BuildInfo.cpp" text)
    if(NOT text MATCHES "info{${pattern}};")
        message(FATAL_ERROR "${what}: expected ${pattern} in\n${text}")
    endif()
    message(STATUS "${what}: ok")
endfunction()

run_git(init -q)
file(WRITE "${WORK_DIR}/repo/file.txt" "one\n")
run_git(add file.txt)
run_git(commit -q -m one)
set(sha "\"[0-9a-f]+\"")
expect("a commit without a tag is a development build" repo "${sha}, false, false")
run_git(tag v9.8.6)
expect("another version's tag is no release" repo "${sha}, false, false")
run_git(tag v9.8.7)
expect("the version's tag is a release" repo "${sha}, false, true")
expect("sources inside another repository are not its" repo/inside "\"\", false, false")
file(WRITE "${WORK_DIR}/repo/file.txt" "two\n")
expect("local changes make a development build" repo "${sha}, true, false")

# Without git's data, as in the release workflow's Linux job.
file(MAKE_DIRECTORY "${WORK_DIR}/repo/inside/plain")
set(actions GITHUB_ACTIONS=true GITHUB_SHA=0123456789abcdef)
expect("the release workflow's tag is a release" repo/inside/plain "\"01234567\", false, true"
    ${actions} GITHUB_REF=refs/tags/v9.8.7)
expect("a branch in a workflow is not" repo/inside/plain "\"01234567\", false, false"
    ${actions} GITHUB_REF=refs/heads/main)
