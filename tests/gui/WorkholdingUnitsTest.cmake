# SPDX-FileCopyrightText: OxCAM contributors
# SPDX-License-Identifier: GPL-3.0-or-later
#
# gui.workholding_units: a throwaway workholding library with copies of the test vise and dovetail
# fixture, shown in inches and in mm, and the wizard on two makers' files (#571;
# WorkholdingUnitsCheck).
file(REMOVE_RECURSE "${OUT}")
file(MAKE_DIRECTORY "${OUT}/library")
file(COPY "${FIXTURES}/dovetail.ocamhold" "${FIXTURES}/vise.ocamhold" DESTINATION "${OUT}/library")
file(COPY "${FIXTURES}/selfcentring_assembly.step" "${FIXTURES}/dovetail_pins_assembly.step"
    DESTINATION "${OUT}")
execute_process(
    COMMAND "${GUI}" --settings-dir "${SETTINGS}" --workholding-folder "${OUT}/library"
            --quiet-windows --workholding-units-test
    RESULT_VARIABLE result OUTPUT_VARIABLE out ERROR_VARIABLE err)
message("${out}${err}")
if(NOT result EQUAL 0)
    message(FATAL_ERROR "the library's lengths are wrong (${result})")
endif()
