# SPDX-FileCopyrightText: OxCAM contributors
# SPDX-License-Identifier: GPL-3.0-or-later

# The toolpath performance suite (#371): generates and times the reference projects' operations
# (cases.json), and checks them in the simulation. Run by hand on the test VM (README.md), never
# by CTest: timings need a quiet machine.
find_package(Clipper2 CONFIG REQUIRED)
add_executable(oxcam-perf main.cpp)
ocam_add_memory_cap(oxcam-perf ${OCAM_TEST_MEMORY_CAP_GB})
target_link_libraries(oxcam-perf PRIVATE ocam::document ocam::strategies ocam::sim
                                         Clipper2::Clipper2)
ocam_set_warnings(oxcam-perf)
ocam_enable_sanitizers(oxcam-perf)
