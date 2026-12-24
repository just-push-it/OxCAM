# SPDX-FileCopyrightText: OxCAM contributors
# SPDX-License-Identifier: GPL-3.0-or-later
#
# gui.workholding_tree: a throwaway workholding library with copies of the test chuck and vise,
# which the GUI fills with chucks and jaw sets and lists (#556; WorkholdingTreeCheck).
file(REMOVE_RECURSE "${OUT}")
file(MAKE_DIRECTORY "${OUT}/library")
file(COPY "${FIXTURES}/chuck.ocamhold" "${FIXTURES}/vise.ocamhold" DESTINATION "${OUT}/library")
execute_process(
    COMMAND "${GUI}" --settings-dir "${SETTINGS}" --workholding-folder "${OUT}/library"
            --workholding-tree-test "${OUT}/workholding_tree.png"
    RESULT_VARIABLE result OUTPUT_VARIABLE out ERROR_VARIABLE err)
message("${out}${err}")
if(NOT result EQUAL 0)
    message(FATAL_ERROR "the library's list is wrong (${result})")
endif()
