// SPDX-FileCopyrightText: OxCAM contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#include "DepthField.hpp"

#include "Internal.hpp"

#include <algorithm>
#include <cmath>
#include <limits>

namespace ocam::strategies::detail {

DepthField::DepthField(const geom2d::Aabb2& box, double cell, double band)
    : origin_(box.min), cell_(cell), inverse_(1.0 / cell), band_(band * cell),
      clear_(static_cast<float>(-band_)) {
    nx_ = std::max(2, static_cast<int>(std::ceil((box.max.x() - box.min.x()) / cell)) + 2);
    ny_ = std::max(2, static_cast<int>(std::ceil((box.max.y() - box.min.y()) / cell)) + 2);
    depth_.assign(static_cast<std::size_t>(nx_) * static_cast<std::size_t>(ny_), clear_);
}

template <typename F>
void DepthField::nodesNear(const Vec2& a, const Vec2& b, double margin, F f) const {
    const Vec2 lo = (a.cwiseMin(b) - origin_ - Vec2::Constant(margin)) * inverse_;
    const Vec2 hi = (a.cwiseMax(b) - origin_ + Vec2::Constant(margin)) * inverse_;
    const int i0 = std::max(0, static_cast<int>(std::ceil(lo.x())));
    const int j0 = std::max(0, static_cast<int>(std::ceil(lo.y())));
    const int i1 = std::min(nx_ - 1, static_cast<int>(std::floor(hi.x())));
    const int j1 = std::min(ny_ - 1, static_cast<int>(std::floor(hi.y())));
    for (int j = j0; j <= j1; ++j) {
        const double y = origin_.y() + j * cell_;
        for (int i = i0; i <= i1; ++i) {
            f(Vec2(origin_.x() + i * cell_, y), index(i, j));
        }
    }
}

void DepthField::fill(const geom2d::Regions& regions, double tol) {
    const auto loops = discretizedLoops(regions, tol, [](const Vec2& p) { return p; });
    // In or out, as deep as the band goes; then the distance to each edge near it.
    for (int j = 0; j < ny_; ++j) {
        for (const auto& [x0, x1] : scanIntervals(loops, origin_.y() + j * cell_)) {
            const int i0 = std::max(0, static_cast<int>(std::ceil((x0 - origin_.x()) * inverse_)));
            const int i1 =
                std::min(nx_ - 1, static_cast<int>(std::floor((x1 - origin_.x()) * inverse_)));
            for (int i = i0; i <= i1; ++i) {
                depth_[index(i, j)] = -clear_;
            }
        }
    }
    for (const auto& loop : loops) {
        for (std::size_t k = 0; k < loop.size(); ++k) {
            const Vec2 a = loop[k];
            const Vec2 d = loop[(k + 1) % loop.size()] - a;
            const double len2 = d.squaredNorm();
            nodesNear(a, a + d, band_, [&](const Vec2& p, std::size_t node) {
                const double u = len2 > 0.0 ? std::clamp((p - a).dot(d) / len2, 0.0, 1.0) : 0.0;
                const float distance = static_cast<float>((p - a - u * d).norm());
                if (distance < std::abs(depth_[node])) {
                    depth_[node] = std::copysign(distance, depth_[node]);
                }
            });
        }
    }
}

bool DepthField::cutAt(const Vec2& c, double radius, const Counted& counted, Log* log) {
    return sweep(c, c, radius, false, counted, log);
}

bool DepthField::cutOn(const Vec2& a, const Vec2& b, double radius, const Counted& counted,
                       Log* log) {
    return sweep(a, b, radius, true, counted, log);
}

/// `on`: the disk has cut at `a` already, so only what lies ahead of it there can change.
bool DepthField::sweep(const Vec2& a, const Vec2& b, double radius, bool on, const Counted& counted,
                       Log* log) {
    const Vec2 d = b - a;
    const double len2 = d.squaredNorm();
    const double far = radius + band_;
    const double done = on ? radius - band_ : 0.0; // (nothing nearer `a` than this changes)
    const Vec2 side =
        len2 > 0.0 ? Vec2(far / std::sqrt(len2) * Vec2(-d.y(), d.x())) : Vec2(0.0, 0.0);
    bool any = false;
    const auto cutRow = [&](int j, double y, double x0, double x1) {
        const int i0 = std::max(0, static_cast<int>(std::ceil((x0 - origin_.x()) * inverse_)));
        const int i1 =
            std::min(nx_ - 1, static_cast<int>(std::floor((x1 - origin_.x()) * inverse_)));
        std::size_t node = index(i0, j);
        for (int i = i0; i <= i1; ++i, ++node) {
            const float was = depth_[node];
            if (was <= clear_) {
                continue;
            }
            const Vec2 ap(origin_.x() + i * cell_ - a.x(), y - a.y());
            const double u = len2 > 0.0 ? std::clamp(ap.dot(d) / len2, 0.0, 1.0) : 0.0;
            const float now = std::max(clear_, static_cast<float>((ap - u * d).norm() - radius));
            if (now < was) {
                if (log != nullptr) {
                    log->emplace_back(static_cast<std::uint32_t>(node), was);
                }
                any = any || (static_cast<double>(now) <= counted.film && counts(node, counted));
                depth_[node] = now;
            }
        }
    };
    const double top = std::max(a.y(), b.y()) + far;
    const double bottom = std::min(a.y(), b.y()) - far;
    const int j0 = std::max(0, static_cast<int>(std::ceil((bottom - origin_.y()) * inverse_)));
    const int j1 = std::min(ny_ - 1, static_cast<int>(std::floor((top - origin_.y()) * inverse_)));
    for (int j = j0; j <= j1; ++j) {
        const double y = origin_.y() + j * cell_;
        // The row's stretch within reach: of the disks at the ends and the straights beside.
        double x0 = std::numeric_limits<double>::infinity();
        double x1 = -x0;
        for (const Vec2& c : {a, b}) {
            const double w2 = far * far - (y - c.y()) * (y - c.y());
            if (w2 >= 0.0) {
                x0 = std::min(x0, c.x() - std::sqrt(w2));
                x1 = std::max(x1, c.x() + std::sqrt(w2));
            }
        }
        for (const double s : {1.0, -1.0}) {
            const Vec2 p = a + s * side;
            const double u = d.y() != 0.0 ? (y - p.y()) / d.y() : -1.0;
            if (u >= 0.0 && u <= 1.0) {
                x0 = std::min(x0, p.x() + u * d.x());
                x1 = std::max(x1, p.x() + u * d.x());
            }
        }
        if (on) {
            // Only ahead of `a`, and there not where the disk at `a` has cleared it all.
            const double behind = (y - a.y()) * d.y();
            if (d.x() > 0.0) {
                x0 = std::max(x0, a.x() - behind / d.x());
            } else if (d.x() < 0.0) {
                x1 = std::min(x1, a.x() - behind / d.x());
            } else if (behind <= 0.0) {
                continue;
            }
            const double w2 = done * std::abs(done) - (y - a.y()) * (y - a.y());
            if (w2 > 0.0) {
                const double w = std::sqrt(w2);
                if (x0 <= a.x() - w) {
                    cutRow(j, y, x0, std::min(x1, a.x() - w));
                }
                if (x1 >= a.x() + w) {
                    cutRow(j, y, std::max(x0, a.x() + w), x1);
                }
                continue;
            }
        }
        if (x0 <= x1) {
            cutRow(j, y, x0, x1);
        }
    }
    return any;
}

void DepthField::restore(const Log& log, std::size_t first) {
    for (std::size_t k = log.size(); k > first; --k) {
        depth_[log[k - 1].first] = log[k - 1].second;
    }
}

bool DepthField::anyWithin(const Vec2& c, double radius, const Counted& counted) const {
    bool any = false;
    nodesNear(c, c, radius, [&](const Vec2& p, std::size_t node) {
        any = any || (counts(node, counted) && (p - c).squaredNorm() <= radius * radius);
    });
    return any;
}

} // namespace ocam::strategies::detail
