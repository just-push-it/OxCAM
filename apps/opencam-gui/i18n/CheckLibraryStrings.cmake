# SPDX-FileCopyrightText: OxCAM contributors
# SPDX-License-Identifier: GPL-3.0-or-later
#
# Test gui.library_strings: writes the libraries' texts with oxcam-i18n-strings (EXE) to OUT and
# fails when they differ from the committed REF. To update REF:
#   oxcam-i18n-strings apps/opencam-gui/i18n/LibraryStrings.cpp

execute_process(COMMAND ${EXE} ${OUT} RESULT_VARIABLE result)
if(NOT result EQUAL 0)
    message(FATAL_ERROR "oxcam-i18n-strings failed (${result})")
endif()
execute_process(COMMAND ${CMAKE_COMMAND} -E compare_files --ignore-eol ${OUT} ${REF}
                RESULT_VARIABLE differ)
if(NOT differ EQUAL 0)
    message(FATAL_ERROR "${REF} is out of date: the libraries' texts changed. Regenerate it with "
                        "`oxcam-i18n-strings ${REF}`, then run the "
                        "update_translations target.")
endif()
