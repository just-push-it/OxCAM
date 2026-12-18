# SPDX-FileCopyrightText: OxCAM contributors
# SPDX-License-Identifier: GPL-3.0-or-later

# The variables tables of the user documentation's formulas page (issue #310), written from the
# code. The file is committed: `docs_variables` writes it again, and the test fails while it is
# out of date, so the page lists every variable the code has.
add_executable(oxcam-docs-variables main.cpp)
target_link_libraries(oxcam-docs-variables PRIVATE ocam::document ocam::machine ocam::strategies
                                                   ocam::tooling)
target_compile_features(oxcam-docs-variables PRIVATE cxx_std_20)
ocam_set_warnings(oxcam-docs-variables)
ocam_enable_sanitizers(oxcam-docs-variables)

set(_ocam_formula_variables ${PROJECT_SOURCE_DIR}/docs/user/snippets/formula-variables.md)
add_custom_target(docs_variables
    COMMAND oxcam-docs-variables ${_ocam_formula_variables}
    COMMENT "Writing docs/user/snippets/formula-variables.md"
    VERBATIM)

if(OCAM_BUILD_TESTS)
    add_test(NAME docs.formula_variables_up_to_date
        COMMAND oxcam-docs-variables --check ${_ocam_formula_variables})
    set_tests_properties(docs.formula_variables_up_to_date PROPERTIES LABELS docs)
endif()
