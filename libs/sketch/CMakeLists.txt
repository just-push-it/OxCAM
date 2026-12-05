# SPDX-FileCopyrightText: OxCAM contributors
# SPDX-License-Identifier: GPL-3.0-or-later

# The 2D constraint solver of boundary sketches (ADR-0011).
ocam_add_library(sketch
    SOURCES
        src/Solver.cpp
    PUBLIC_DEPS
        ocam::foundation)
