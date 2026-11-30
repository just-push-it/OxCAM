// SPDX-FileCopyrightText: OxCAM contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#include "ViseTemplate.hpp"

#include <algorithm>
#include <cmath>
#include <limits>

namespace ocam::document {
namespace {

/// The span of `box` along `dir`.
std::pair<double, double> extent(const geom3d::Aabb3& box, const Vec3& dir) {
    double lo = std::numeric_limits<double>::infinity();
    double hi = -lo;
    for (int i = 0; i < 8; ++i) {
        const Vec3 corner((i & 1) ? box.max.x() : box.min.x(), (i & 2) ? box.max.y() : box.min.y(),
                          (i & 4) ? box.max.z() : box.min.z());
        lo = std::min(lo, corner.dot(dir));
        hi = std::max(hi, corner.dot(dir));
    }
    return {lo, hi};
}

} // namespace

std::optional<WorkholdingTemplate> viseTemplate(const std::string& name, const ViseParts& vise,
                                                const Vec3& axis, const Vec3& up, double maxOpening,
                                                std::string* why) {
    auto fail = [&](const char* reason) -> std::optional<WorkholdingTemplate> {
        if (why) {
            *why = reason;
        }
        return std::nullopt;
    };
    if (axis.norm() < 1e-12 || up.norm() < 1e-12 ||
        std::abs(axis.normalized().dot(up.normalized())) > 1e-6) {
        return fail("the jaw axis and the up direction must be perpendicular");
    }
    const Vec3 a = axis.normalized();
    const Vec3 z = up.normalized();
    const Vec3 b = z.cross(a);
    const geom3d::Aabb3* low = nullptr;
    const geom3d::Aabb3* high = nullptr;
    geom3d::Aabb3 all;
    for (const auto& [part, box] : vise.parts) {
        all.extend(box);
        low = part.id == vise.fixedJaw ? &box : low;
        high = part.id == vise.movingJaw ? &box : high;
    }
    if (!low) {
        return fail(vise.selfCentring ? "mark the opposite jaw" : "mark the fixed jaw");
    }
    if (!high) {
        return fail("mark the moving jaw");
    }
    const auto [l0, l1] = extent(*low, a);
    const auto [h0, h1] = extent(*high, a);
    if (h0 < l1 - 1e-9) {
        return fail("the moving jaw is not on the side the jaw axis points to");
    }
    const double modelled = h0 - l1;
    const double lowTop = extent(*low, z).second;
    const double top = vise.selfCentring ? std::min(lowTop, extent(*high, z).second) : lowTop;
    geom3d::Aabb3 jaws = *low;
    if (vise.selfCentring) {
        jaws.extend(*high);
    }
    const auto [c0, c1] = extent(jaws, b);
    const double middle = 0.5 * (c0 + c1);
    const double share = vise.selfCentring ? 0.5 : 1.0;

    WorkholdingTemplate w;
    w.name = name;
    w.up = z;
    w.members.push_back(
        {"Moving jaw", a, -share * modelled, share * (maxOpening - modelled), {}, 1.0});
    if (vise.selfCentring) {
        w.members.push_back({"Opposite jaw", Vec3(-a), -share * modelled,
                             share * (maxOpening - modelled), "Moving jaw", 1.0});
    }
    for (auto [part, box] : vise.parts) {
        part.member = part.id == vise.movingJaw                       ? "Moving jaw"
                      : vise.selfCentring && part.id == vise.fixedJaw ? "Opposite jaw"
                                                                      : "";
        w.parts.push_back(part);
    }
    auto typed = [](const char* datumName, const Vec3& point, const Vec3& direction,
                    const std::string& member) {
        WorkholdingDatum d;
        d.name = datumName;
        d.kind = DatumKind::Typed;
        d.shape = DatumShape::Plane;
        d.point = point;
        d.direction = direction;
        d.member = member;
        return d;
    };
    const char* lowFace = vise.selfCentring ? "Opposite jaw face" : "Fixed jaw face";
    w.datums.push_back(
        typed(lowFace, l1 * a + middle * b + top * z, a, vise.selfCentring ? "Opposite jaw" : ""));
    w.datums.push_back(typed("Moving jaw face", h0 * a + middle * b + top * z, -a, "Moving jaw"));
    w.datums.push_back(typed("Jaw tops", l1 * a + middle * b + top * z, z, ""));
    const Vec3 c = all.center();
    w.datums.push_back(typed("Bottom centre", c - (c.dot(z) - extent(all, z).first) * z, -z, ""));
    w.mount = "Bottom centre";
    StockHolding h;
    h.name = "Jaws";
    h.kind = HoldingKind::Jaws;
    h.faceA = lowFace;
    h.faceB = "Moving jaw face";
    h.seat = "Jaw tops";
    w.holdings.push_back(h);
    return w;
}

} // namespace ocam::document
