// SPDX-FileCopyrightText: OxCAM contributors
// SPDX-License-Identifier: GPL-3.0-or-later
//
// Conversions between OxCAM's types and OpenCASCADE's visualisation ones.

#pragma once

#include <ocam/foundation/Math.hpp>

#include <Quantity_Color.hxx>
#include <cstdint>
#include <gp_Trsf.hxx>

namespace ocam::view {

/// A colour 0xRRGGBB as OpenCASCADE takes it (sRGB, as the user picked it).
inline Quantity_Color quantity(std::uint32_t rgb) {
    return Quantity_Color(((rgb >> 16) & 0xFF) / 255.0, ((rgb >> 8) & 0xFF) / 255.0,
                          (rgb & 0xFF) / 255.0, Quantity_TOC_sRGB);
}

inline gp_Trsf toTrsf(const Transform3& t) {
    gp_Trsf trsf;
    const auto& m = t.matrix();
    trsf.SetValues(m(0, 0), m(0, 1), m(0, 2), m(0, 3), m(1, 0), m(1, 1), m(1, 2), m(1, 3), m(2, 0),
                   m(2, 1), m(2, 2), m(2, 3));
    return trsf;
}

inline Transform3 fromTrsf(const gp_Trsf& trsf) {
    Transform3 t = Transform3::Identity();
    for (int r = 0; r < 3; ++r) {
        for (int c = 0; c < 4; ++c) {
            t.matrix()(r, c) = trsf.Value(r + 1, c + 1);
        }
    }
    return t;
}

} // namespace ocam::view
