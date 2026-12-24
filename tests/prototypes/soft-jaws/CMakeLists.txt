# SPDX-FileCopyrightText: OxCAM contributors
# SPDX-License-Identifier: GPL-3.0-or-later

# The geometry of soft jaws cut to a part (#558), tried on made-up parts. Not shipped.
ocam_add_executable(oxcam-soft-jaws-prototype
    SOURCES main.cpp
    DEPS ocam::cad ${OCAM_OCCT_MODELING_LIBS} TKFillet TKOffset TKBool)
ocam_add_memory_cap(oxcam-soft-jaws-prototype ${OCAM_TEST_MEMORY_CAP_GB})
file(MAKE_DIRECTORY ${PROJECT_BINARY_DIR}/soft-jaws)
add_test(NAME prototype.soft_jaws
    COMMAND oxcam-soft-jaws-prototype ${PROJECT_BINARY_DIR}/soft-jaws)
