# SPDX-FileCopyrightText: OxCAM contributors
# SPDX-License-Identifier: GPL-3.0-or-later
#
# Reads an MCP session's output for the tests (include() it). Answers do not come in the order
# of the requests: generate, simulate and post run on threads of their own while later requests
# are answered (ADR-0010 section 5). mcp_answers() puts them back in the order of the requests
# by id, so that a test can name each by its request's position.

# mcp_answers(<output variable> <requests variable>): answer_<n> is the answer to the n-th of the
# requests (a list of the lines sent) that gets one: a line that is not JSON gets the answer with
# a null id, a notification none. Notifications from the server (progress) become notification_<k>, and
# answer_count and notification_count count them. Fails when an answer is missing or one is
# left over. Ids in the list mcp_no_answer (as NUMBER:3, STRING:two) get none: cancelled.
macro(mcp_answers output_var requests_var)
    set(_mcp_rest "${${output_var}}")
    set(_mcp_lines 0)
    set(notification_count 0)
    # One message per line. (Split by hand: the JSON may hold semicolons, which a CMake list
    # would split.)
    while(NOT _mcp_rest STREQUAL "")
        string(FIND "${_mcp_rest}" "\n" _mcp_newline)
        if(_mcp_newline EQUAL -1)
            message(FATAL_ERROR "the last message has no line end: ${_mcp_rest}")
        endif()
        string(SUBSTRING "${_mcp_rest}" 0 ${_mcp_newline} _mcp_line)
        math(EXPR _mcp_next "${_mcp_newline} + 1")
        string(SUBSTRING "${_mcp_rest}" ${_mcp_next} -1 _mcp_rest)
        string(JSON _mcp_method ERROR_VARIABLE _mcp_none GET "${_mcp_line}" method)
        if(NOT _mcp_none)
            set(notification_${notification_count} "${_mcp_line}")
            math(EXPR notification_count "${notification_count} + 1")
            continue()
        endif()
        _mcp_id_key("${_mcp_line}" _mcp_key)
        set(_mcp_line_${_mcp_lines} "${_mcp_line}")
        set(_mcp_key_${_mcp_lines} "${_mcp_key}")
        set(_mcp_used_${_mcp_lines} OFF)
        math(EXPR _mcp_lines "${_mcp_lines} + 1")
    endwhile()
    set(answer_count 0)
    foreach(_mcp_request IN LISTS ${requests_var})
        string(JSON _mcp_length ERROR_VARIABLE _mcp_bad LENGTH "${_mcp_request}")
        if(_mcp_bad)
            set(_mcp_key "NULL")
        else()
            string(JSON _mcp_type ERROR_VARIABLE _mcp_none TYPE "${_mcp_request}" id)
            if(_mcp_none)
                continue() # a notification
            endif()
            _mcp_id_key("${_mcp_request}" _mcp_key)
            if(_mcp_key IN_LIST mcp_no_answer)
                continue() # cancelled: no answer
            endif()
        endif()
        set(_mcp_found OFF)
        if(_mcp_lines GREATER 0)
            math(EXPR _mcp_last "${_mcp_lines} - 1")
            foreach(_mcp_i RANGE ${_mcp_last})
                if(NOT _mcp_used_${_mcp_i} AND _mcp_key_${_mcp_i} STREQUAL _mcp_key)
                    set(answer_${answer_count} "${_mcp_line_${_mcp_i}}")
                    set(_mcp_used_${_mcp_i} ON)
                    set(_mcp_found ON)
                    break()
                endif()
            endforeach()
        endif()
        if(NOT _mcp_found)
            message(FATAL_ERROR "no answer to request ${answer_count} (id ${_mcp_key}):\n"
                                "${_mcp_request}\nOutput:\n${${output_var}}")
        endif()
        math(EXPR answer_count "${answer_count} + 1")
    endforeach()
    if(NOT answer_count EQUAL _mcp_lines)
        message(FATAL_ERROR
                "${_mcp_lines} answers for ${answer_count} requests:\n${${output_var}}")
    endif()
endmacro()

# The id of a message as a key: NUMBER:3, STRING:two or NULL.
function(_mcp_id_key message out)
    string(JSON type ERROR_VARIABLE none TYPE "${message}" id)
    if(none OR type STREQUAL "NULL")
        set(${out} "NULL" PARENT_SCOPE)
    else()
        string(JSON value GET "${message}" id)
        set(${out} "${type}:${value}" PARENT_SCOPE)
    endif()
endfunction()
