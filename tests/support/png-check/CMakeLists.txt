# SPDX-FileCopyrightText: OxCAM contributors
# SPDX-License-Identifier: GPL-3.0-or-later

# Reads the PNGs the render tests write: is anything drawn, and how far one picture is from
# another (render against the GUI's screenshot).
find_package(miniz CONFIG REQUIRED)
add_executable(oxcam-png-check main.cpp)
target_link_libraries(oxcam-png-check PRIVATE miniz::miniz)
target_compile_features(oxcam-png-check PRIVATE cxx_std_20)
ocam_set_warnings(oxcam-png-check)
ocam_enable_sanitizers(oxcam-png-check)
