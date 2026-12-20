# SPDX-FileCopyrightText: OxCAM contributors
# SPDX-License-Identifier: GPL-3.0-or-later

# The toolpath performance suite (#371): generates and times the reference projects' operations
# (cases.json), and checks them in the simulation. Run by hand on the test VM (README.md), never
# by CTest: timings need a quiet machine.
add_executable(oxcam-perf main.cpp)
ocam_add_memory_cap(oxcam-perf ${OCAM_TEST_MEMORY_CAP_GB})
target_link_libraries(oxcam-perf PRIVATE ocam::document ocam::geom2d ocam::strategies ocam::sim)
ocam_set_warnings(oxcam-perf)
ocam_enable_sanitizers(oxcam-perf)
