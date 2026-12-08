// SPDX-FileCopyrightText: OxCAM contributors
// SPDX-License-Identifier: GPL-3.0-or-later
//
// Stock prepared for a dovetail holding (DL-0113): the stock's box with the tenon and its
// locating slots, as a solid.

#include "ocam/document/Workholding.hpp"

#include <ocam/cad/Primitives.hpp>
#include <ocam/foundation/Error.hpp>

#include <fmt/format.h>

#include <cmath>
#include <numbers>
#include <vector>

namespace ocam::document {
namespace {

constexpr double kTol = 1e-6;

Error userError(const std::string& message) {
    return Error(ErrorCode::InvalidArgument, message);
}

} // namespace

namespace {

/// How far a flank runs outwards from the shoulder down to the tenon's bottom.
double flankRun(const DovetailTenon& t, double angle) {
    return angle >= std::numbers::pi / 2.0 - 1e-12 ? 0.0 : t.depth / std::tan(angle);
}

} // namespace

void checkDovetailBlank(const DovetailTenon& t, const Vec3& size) {
    const double halfPi = std::numbers::pi / 2.0;
    if (size.x() <= 0.0 || size.y() <= 0.0 || size.z() <= 0.0) {
        throw userError("the stock needs a size above 0 along every axis");
    }
    if (t.width <= 0.0 || t.depth <= 0.0) {
        throw userError("the dovetail's tenon needs a width and a depth above 0");
    }
    // From 0.001 degrees, the smallest the model page's fields show and take.
    const double least = 0.001 * std::numbers::pi / 180.0;
    for (const double a : {t.angleA, t.angleB}) {
        if (!(a >= least - 1e-12) || a > halfPi + 1e-9) {
            throw userError("a dovetail flank's angle is from 0.001 to 90 degrees");
        }
    }
    const double half = size.x() / 2.0;
    const double bottomA = -t.width / 2.0 - flankRun(t, t.angleA);
    const double bottomB = t.width / 2.0 + flankRun(t, t.angleB);
    if (bottomA < -half - kTol || bottomB > half + kTol) {
        throw userError(
            fmt::format("the tenon is {:.3f} mm wide at its bottom, wider than the stock across "
                        "the dovetail ({:.3f} mm)",
                        bottomB - bottomA, size.x()));
    }
    if (size.z() <= t.depth + kTol) {
        throw userError(fmt::format("the stock is {:.3f} mm tall, no taller than the tenon's "
                                    "depth ({:.3f} mm): nothing is left above the shoulder",
                                    size.z(), t.depth));
    }
    if (!t.slotAcross.empty() && t.slotAcross.size() != t.slotOffsets.size()) {
        throw userError("each locating slot needs its position across the dovetail, or none");
    }
    // Also with no slot to use them: the project's file takes no negative size.
    if (t.slotWidth < 0.0 || t.slotDepth < 0.0) {
        throw userError("the locating slots' width and depth are 0 or more");
    }
    if (!t.slotOffsets.empty()) {
        if (t.slotWidth <= 0.0 || t.slotDepth <= 0.0) {
            throw userError("the locating slots need a width and a depth above 0");
        }
        if (t.slotDepth >= size.z() - kTol) {
            throw userError(fmt::format("the locating slots are {:.3f} mm deep, as deep as the "
                                        "stock is tall ({:.3f} mm)",
                                        t.slotDepth, size.z()));
        }
        for (std::size_t i = 0; i < t.slotOffsets.size(); ++i) {
            const double at = t.slotOffsets[i];
            if (std::abs(at) + t.slotWidth / 2.0 > size.y() / 2.0 - kTol) {
                throw userError(fmt::format(
                    "the locating slot {:.3f} mm from the middle ({:.3f} mm wide) does not fit "
                    "in the stock's length along the dovetail ({:.3f} mm)",
                    at, t.slotWidth, size.y()));
            }
            // The half circle about the pin stays inside the stock: the slot is open on one
            // side only.
            const double across = t.slotAcrossAt(i);
            if (std::abs(across) > half - t.slotWidth / 2.0 - kTol) {
                throw userError(fmt::format(
                    "the locating slot {:.3f} mm across from the middle ({:.3f} mm wide) does "
                    "not fit in the stock's width across the dovetail ({:.3f} mm)",
                    across, t.slotWidth, size.x()));
            }
            // Its round end stays inside the tenon where it cuts it: narrowest at the slot's
            // top (or the shoulder), on the side the slot does not open to.
            const double top = std::min(t.slotDepth, t.depth);
            const bool towardsB = across >= 0.0;
            const double farSide =
                t.width / 2.0 + flankRun(t, towardsB ? t.angleA : t.angleB) * (1.0 - top / t.depth);
            if ((towardsB ? -across : across) + t.slotWidth / 2.0 > farSide - kTol) {
                throw userError(fmt::format(
                    "the locating slot {:.3f} mm across from the middle ({:.3f} mm wide) cuts "
                    "through the tenon, {:.3f} mm from its middle to its far side there: its "
                    "round end must stay inside the tenon",
                    across, t.slotWidth, farSide));
            }
        }
        if (const auto both = overlappingDovetailSlots(t.slotWidth, t.slotOffsets, t.slotAcross)) {
            throw userError(fmt::format("the locating slots {:.3f} mm and {:.3f} mm from the "
                                        "middle overlap",
                                        t.slotOffsets[both->first], t.slotOffsets[both->second]));
        }
    }
}

cad::Model dovetailBlank(const DovetailTenon& t, const Vec3& size) {
    checkDovetailBlank(t, size);
    const double half = size.x() / 2.0;
    const double shoulderA = -t.width / 2.0;
    const double shoulderB = t.width / 2.0;
    const double bottomA = shoulderA - flankRun(t, t.angleA);
    const double bottomB = shoulderB + flankRun(t, t.angleB);

    // The section across the dovetail (X, Z), at the stock's -Y end, in the order that puts
    // its normal along +Y, the way it is swept. Points that fall together (a tenon as wide as
    // the stock, a straight side) are given once.
    std::vector<Vec3> section;
    const auto add = [&](double x, double z) {
        const Vec3 p(x, -size.y() / 2.0, z);
        if (section.empty() || (section.back() - p).norm() > kTol) {
            section.push_back(p);
        }
    };
    add(bottomA, 0.0);
    add(shoulderA, t.depth);
    add(-half, t.depth);
    add(-half, size.z());
    add(half, size.z());
    add(half, t.depth);
    add(shoulderB, t.depth);
    add(bottomB, 0.0);
    if ((section.back() - section.front()).norm() <= kTol) {
        section.pop_back();
    }
    cad::Model blank = cad::prismSolid(section, Vec3(0.0, size.y(), 0.0));
    for (std::size_t i = 0; i < t.slotOffsets.size(); ++i) {
        // From a half circle about the pin out through the nearer side (flank B's from the
        // middle), past the stock's side and from below its bottom, so no sliver is left.
        const double over = 1.0;
        const double across = t.slotAcrossAt(i);
        const double toward = across >= 0.0 ? 1.0 : -1.0;
        blank = cad::subtracted(blank, cad::slotSolid(Vec3(across, t.slotOffsets[i], -over),
                                                      Vec3(toward, 0.0, 0.0), t.slotWidth,
                                                      half - toward * across + over,
                                                      Vec3(0.0, 0.0, t.slotDepth + over)));
    }
    return blank;
}

} // namespace ocam::document
