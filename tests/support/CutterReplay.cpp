// SPDX-FileCopyrightText: OxCAM contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#include "CutterReplay.hpp"

#include <ocam/foundation/Units.hpp>

#include <algorithm>
#include <cmath>
#include <numbers>
#include <utility>

namespace ocam::toolpath {
namespace {

constexpr double kTwoPi = 2.0 * kPi;
/// Heights closer than this are one [mm].
constexpr double kSameHeight = 1e-4;

/// How far `move` goes in XY [mm].
double lengthAcross(const Vec3& start, const Move& move) {
    return move.isArc() ? std::abs(arcSweep(start, move)) * (start - move.center).head<2>().norm()
                        : (move.end - start).head<2>().norm();
}

/// Whether a rapid goes through stock.
bool meetsOnRapid(const CutStock& stock, const Vec3& start, const Vec3& end, double film) {
    const double across = (end - start).head<2>().norm();
    if (across < 1e-9) {
        return stock.meets(Vec3(end.x(), end.y(), std::min(start.z(), end.z())), film);
    }
    const int parts = static_cast<int>(std::ceil(across / 0.5));
    for (int k = 0; k <= parts; ++k) {
        if (stock.meets(start + (static_cast<double>(k) / parts) * (end - start), film)) {
            return true;
        }
    }
    return false;
}

} // namespace

double CutStock::Pass::distance(const Vec2& p) const {
    if (radius > 0.0) {
        const Vec2 d = p - centre;
        const double turned = std::atan2(d.y(), d.x()) - start;
        const double along = sweep > 0.0 ? turned - kTwoPi * std::floor(turned / kTwoPi)
                                         : kTwoPi * std::ceil(turned / kTwoPi) - turned;
        if (along <= std::abs(sweep)) {
            return std::abs(d.norm() - radius);
        }
        return std::min((p - a).norm(), (p - b).norm());
    }
    const Vec2 d = b - a;
    const double length2 = d.squaredNorm();
    const double u = length2 > 0.0 ? std::clamp((p - a).dot(d) / length2, 0.0, 1.0) : 0.0;
    return (p - a - u * d).norm();
}

geom2d::Aabb2 CutStock::Pass::bounds() const {
    geom2d::Aabb2 box;
    if (radius > 0.0) {
        box.extend(centre - Vec2::Constant(radius));
        box.extend(centre + Vec2::Constant(radius));
    } else {
        box.extend(a);
        box.extend(b);
    }
    return box;
}

CutStock::CutStock(const geom2d::Aabb2& outline, double top, double toolRadius)
    : outline_(outline), top_(top), radius_(toolRadius), origin_(outline.min),
      cell_(std::max(0.25, toolRadius / 8.0)),
      nx_(static_cast<int>((outline.max.x() - outline.min.x()) / cell_) + 1),
      ny_(static_cast<int>((outline.max.y() - outline.min.y()) / cell_) + 1),
      near_(static_cast<std::size_t>(nx_) * static_cast<std::size_t>(ny_)),
      clear_(near_.size(), std::numeric_limits<double>::infinity()) {}

/// The part of `move` between the shares `from` and `to` of it, at its higher end.
CutStock::Pass CutStock::passOf(const Vec3& start, const Move& move, double from, double to) {
    Pass pass;
    pass.z = start.z() + (move.end.z() - start.z()) * (move.end.z() < start.z() ? from : to);
    if (!move.isArc()) {
        const Vec2 d = (move.end - start).head<2>();
        pass.a = start.head<2>() + from * d;
        pass.b = start.head<2>() + to * d;
        return pass;
    }
    const double sweep = arcSweep(start, move);
    pass.centre = move.center.head<2>();
    const Vec2 out = start.head<2>() - pass.centre;
    pass.radius = out.norm();
    pass.start = std::atan2(out.y(), out.x()) + from * sweep;
    pass.sweep = (to - from) * sweep;
    const auto at = [&](double angle) {
        return Vec2(pass.centre + pass.radius * Vec2(std::cos(angle), std::sin(angle)));
    };
    pass.a = at(pass.start);
    pass.b = at(pass.start + pass.sweep);
    return pass;
}

void CutStock::add(const Pass& pass) {
    const auto index = static_cast<std::uint32_t>(passes_.size());
    passes_.push_back(pass);
    const double half = std::numbers::sqrt2 / 2.0 * cell_; // from a cell's middle to its corners
    const geom2d::Aabb2 box = pass.bounds();
    const Vec2 lo = (box.min - Vec2::Constant(radius_) - origin_) / cell_;
    const Vec2 hi = (box.max + Vec2::Constant(radius_) - origin_) / cell_;
    for (int j = std::max(0, static_cast<int>(lo.y()));
         j <= std::min(ny_ - 1, static_cast<int>(hi.y())); ++j) {
        for (int i = std::max(0, static_cast<int>(lo.x()));
             i <= std::min(nx_ - 1, static_cast<int>(hi.x())); ++i) {
            const auto k = static_cast<std::size_t>(j) * static_cast<std::size_t>(nx_) +
                           static_cast<std::size_t>(i);
            if (clear_[k] <= pass.z) {
                continue;
            }
            const double d = pass.distance(origin_ + cell_ * Vec2(i + 0.5, j + 0.5));
            if (d + half < radius_) {
                clear_[k] = pass.z;
                std::erase_if(near_[k],
                              [&](std::uint32_t other) { return passes_[other].z >= pass.z; });
            } else if (d - half < radius_) {
                near_[k].push_back(index);
            }
        }
    }
}

void CutStock::cut(const Vec3& start, const Move& move) {
    now_.reset();
    const double length = lengthAcross(start, move);
    const bool level = std::abs(move.end.z() - start.z()) < kSameHeight || length < 1e-9;
    const int parts = level ? 1 : std::max(1, static_cast<int>(std::ceil(length / 0.25)));
    for (int k = 0; k < parts; ++k) {
        Pass pass =
            passOf(start, move, static_cast<double>(k) / parts, static_cast<double>(k + 1) / parts);
        if (length < 1e-9) {
            pass.z = std::min(start.z(), move.end.z()); // straight down
        }
        add(pass);
    }
}

void CutStock::cutSoFar(const Vec3& start, const Move& move, double u) {
    now_ = passOf(start, move, 0.0, u);
}

bool CutStock::stands(const Vec2& p, double z) const {
    if (z >= top_ || p.x() <= outline_.min.x() || p.x() >= outline_.max.x() ||
        p.y() <= outline_.min.y() || p.y() >= outline_.max.y()) {
        return false;
    }
    const auto i = static_cast<std::size_t>((p.x() - origin_.x()) / cell_);
    const auto j = static_cast<std::size_t>((p.y() - origin_.y()) / cell_);
    const std::size_t k = j * static_cast<std::size_t>(nx_) + i;
    if (clear_[k] <= z + kSameHeight) {
        return false;
    }
    // (A point on the edge of a cut, to a hundredth of a micron, still stands.)
    const double reach = radius_ - 1e-5;
    if (now_ && now_->z <= z + kSameHeight && now_->distance(p) < reach) {
        return false;
    }
    return std::none_of(near_[k].rbegin(), near_[k].rend(), [&](std::uint32_t index) {
        const Pass& pass = passes_[index];
        return pass.z <= z + kSameHeight && pass.distance(p) < reach;
    });
}

double CutStock::contact(const Vec3& c, double heading, double film) const {
    const auto in = [&](double degrees) {
        const double a = heading + degToRad(degrees - 90.0);
        const Vec2 d(std::cos(a), std::sin(a));
        return stands(c.head<2>() + radius_ * d, c.z()) &&
               stands(c.head<2>() + (radius_ + film) * d, c.z());
    };
    // Every degree, and where it changes between two of them to a thirtieth.
    double sum = 0.0;
    bool before = in(0.0);
    for (int k = 1; k <= 180; ++k) {
        const bool now = in(k);
        if (now == before) {
            sum += now ? 1.0 : 0.0;
            continue;
        }
        double lo = k - 1;
        double hi = k;
        for (int it = 0; it < 4; ++it) {
            const double mid = 0.5 * (lo + hi);
            (in(mid) == before ? lo : hi) = mid;
        }
        const double edge = 0.5 * (lo + hi);
        sum += now ? k - edge : edge - (k - 1);
        before = now;
    }
    return degToRad(sum);
}

bool CutStock::meets(const Vec3& c, double film) const {
    constexpr double spacing = 0.25;
    const double reach = radius_ - film;
    const int n = static_cast<int>(std::ceil(reach / spacing));
    for (int j = -n; j <= n; ++j) {
        for (int i = -n; i <= n; ++i) {
            const Vec2 d(i * reach / n, j * reach / n);
            if (d.norm() <= reach && stands(c.head<2>() + d, c.z() + 1e-3)) {
                return true;
            }
        }
    }
    return false;
}

double headingOn(const Vec3& start, const Move& move, double u) {
    if (!move.isArc()) {
        const Vec3 d = move.end - start;
        return std::atan2(d.y(), d.x());
    }
    const double sweep = arcSweep(start, move);
    const Vec3 out = start - move.center;
    return std::atan2(out.y(), out.x()) + u * sweep + std::copysign(0.5 * kPi, sweep);
}

CutterReplay replayCutter(const Toolpath& path, const geom2d::Aabb2& outline, double top,
                          double toolRadius, double step, double z, double film) {
    CutterReplay out{CutStock(outline, top, toolRadius), {}, {}, {}};
    Vec3 at = path.start;
    std::optional<Vec3> helix; // the entry's centre, while the tool is on its circle
    for (std::size_t i = 0; i < path.moves.size(); ++i) {
        const Move& move = path.moves[i];
        const Vec3 start = std::exchange(at, move.end);
        // A ramp or a helix, then the turn at depth round the same centre.
        const bool entry =
            move.feedClass == FeedClass::Ramp ||
            (helix && move.isArc() && (move.center - *helix).head<2>().norm() < 1e-9);
        helix = entry && move.isArc() ? std::optional(move.center) : std::nullopt;
        if (move.kind == MoveKind::Rapid) {
            if (meetsOnRapid(out.stock, start, move.end, film)) {
                out.rapidsInStock.push_back(i);
            }
            continue;
        }
        const double length = lengthAcross(start, move);
        if (length < 1e-9 && move.end.z() < start.z() && out.stock.meets(move.end, film)) {
            out.plungesInStock.push_back(i);
        }
        if (!entry && length >= 1e-9 && std::abs(move.end.z() - start.z()) < kSameHeight &&
            (std::isnan(z) || std::abs(move.end.z() - z) < kSameHeight)) {
            const int parts = static_cast<int>(std::ceil(length / step));
            for (int k = 1; k <= parts; ++k) {
                // Cut as far as here, then read the tool's edge as it stands.
                const double u = static_cast<double>(k) / parts;
                out.stock.cutSoFar(start, move, u);
                const Vec3 c = partialMove(start, Vec3::UnitZ(), move, u)->end;
                const double heading = headingOn(start, move, u);
                out.steps.push_back({c, i, heading, length / parts, out.stock.contact(c, heading)});
            }
        }
        out.stock.cut(start, move);
    }
    return out;
}

std::vector<std::size_t> cutsDeeperThan(double stepDown, const Toolpath& path,
                                        const geom2d::Aabb2& outline, double top, double toolRadius,
                                        double film) {
    CutStock stock(outline, top, toolRadius);
    std::vector<std::size_t> out;
    Vec3 at = path.start;
    for (std::size_t i = 0; i < path.moves.size(); ++i) {
        const Move& move = path.moves[i];
        const Vec3 start = std::exchange(at, move.end);
        if (move.kind == MoveKind::Rapid) {
            continue;
        }
        const int parts = std::max(1, static_cast<int>(std::ceil(lengthAcross(start, move) / 0.5)));
        for (int k = 1; k <= parts; ++k) {
            const double u = static_cast<double>(k) / parts;
            const Vec3 c = partialMove(start, Vec3::UnitZ(), move, u)->end;
            if (stock.meets(c + stepDown * Vec3::UnitZ(), film)) {
                out.push_back(i);
                break;
            }
        }
        stock.cut(start, move);
    }
    return out;
}

} // namespace ocam::toolpath
