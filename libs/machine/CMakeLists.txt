# SPDX-FileCopyrightText: OxCAM contributors
# SPDX-License-Identifier: GPL-3.0-or-later

ocam_add_library(machine
    SOURCES
        src/Kinematics.cpp
        src/Link.cpp
        src/Machine.cpp
        src/Model.cpp
        src/Turret.cpp
    PUBLIC_DEPS
        ocam::foundation
        ocam::geom3d
        ocam::toolpath)

ocam_embed_text(ocam_machine machineSchemaV19 ${PROJECT_SOURCE_DIR}/schemas/machine.v19.schema.json)
