// SPDX-FileCopyrightText: OxCAM contributors
// SPDX-License-Identifier: GPL-3.0-or-later
//
// What the clearing of one Z level shares (DL-0093, IP-0004): the material grid and the links
// between cuts. See Clearing.hpp.

#include "Clearing.hpp"

#include "Internal.hpp"

#include <ocam/geom2d/Clip.hpp>
#include <ocam/geom2d/PathOps.hpp>

#include <algorithm>
#include <cmath>
#include <numbers>
#include <optional>
#include <queue>
#include <unordered_map>

namespace ocam::strategies::detail {
namespace {

using geom2d::Polyline;
using geom2d::Regions;
using toolpath::FeedClass;

constexpr int kCircleSamples = 360;
constexpr double kTwoPi = 2.0 * std::numbers::pi;

Vec2 leftOf(const Vec2& t) {
    return {-t.y(), t.x()};
}

double pathLength(const std::vector<Vec2>& pts) {
    double length = 0.0;
    for (std::size_t i = 1; i < pts.size(); ++i) {
        length += (pts[i] - pts[i - 1]).norm();
    }
    return length;
}

/// The four ways from `p0` heading `h0` to `p1` heading `h1` made of an arc of radius `rho`, a
/// straight and another arc (left or right turn at each end), each as points at most `spacing`
/// apart, shortest first.
std::vector<std::vector<Vec2>> turnStraightTurn(const Vec2& p0, const Vec2& h0, const Vec2& p1,
                                                const Vec2& h1, double rho, double spacing) {
    struct Way {
        double length;
        std::vector<Vec2> pts;
    };
    std::vector<Way> ways;
    // The angle turned from `from` to `to` going round in direction `side` (+1 left), in
    // [0, 2π).
    const auto turned = [](const Vec2& from, const Vec2& to, double side) {
        const double a = std::atan2(from.x() * to.y() - from.y() * to.x(), from.dot(to));
        double t = side * a;
        if (t < 0.0) {
            t += kTwoPi;
        }
        return t < 1e-9 || t > kTwoPi - 1e-9 ? 0.0 : t;
    };
    const auto arc = [&](std::vector<Vec2>& out, const Vec2& c, const Vec2& start, double side,
                         double angle) {
        const int n = std::max(1, static_cast<int>(std::ceil(angle * rho / spacing)));
        for (int k = 1; k <= n; ++k) {
            out.push_back(c + rotate(start - c, side * angle * k / n));
        }
    };
    for (const double s0 : {1.0, -1.0}) {
        for (const double s1 : {1.0, -1.0}) {
            const Vec2 c0 = p0 + s0 * rho * leftOf(h0);
            const Vec2 c1 = p1 + s1 * rho * leftOf(h1);
            const Vec2 d = c1 - c0;
            const double dist = d.norm();
            Vec2 u;
            if (s0 == s1) {
                if (dist < 1e-9) {
                    continue;
                }
                u = d / dist;
            } else {
                if (dist < 2.0 * rho + 1e-9) {
                    continue;
                }
                const double run = std::sqrt(dist * dist - 4.0 * rho * rho);
                u = (run * d + 2.0 * s0 * rho * leftOf(d)) / (dist * dist);
            }
            const Vec2 t0 = c0 - s0 * rho * leftOf(u);
            const Vec2 t1 = c1 - s1 * rho * leftOf(u);
            const double a0 = turned(h0, u, s0);
            const double a1 = turned(u, h1, s1);
            if (a0 > std::numbers::pi + 1e-6 || a1 > std::numbers::pi + 1e-6) {
                continue; // a loop round: never the way a link should go
            }
            Way way{rho * (a0 + a1) + (t1 - t0).norm(), {p0}};
            arc(way.pts, c0, p0, s0, a0);
            way.pts.back() = t0;
            way.pts.push_back(t1); // the straight
            arc(way.pts, c1, t1, s1, a1);
            way.pts.back() = p1;
            ways.push_back(std::move(way));
        }
    }
    std::sort(ways.begin(), ways.end(),
              [](const Way& a, const Way& b) { return a.length < b.length; });
    std::vector<std::vector<Vec2>> out;
    for (Way& way : ways) {
        out.push_back(std::move(way.pts));
    }
    return out;
}

} // namespace

// ---------------------------------------------------------------------------------- CellGrid

CellGrid::CellGrid(const geom2d::Aabb2& box, double cell) : origin_(box.min), cell_(cell) {
    nx_ = std::max(1, static_cast<int>(std::ceil((box.max.x() - box.min.x()) / cell)) + 1);
    ny_ = std::max(1, static_cast<int>(std::ceil((box.max.y() - box.min.y()) / cell)) + 1);
    bits_.assign(static_cast<std::size_t>(nx_) * static_cast<std::size_t>(ny_), 0);
}

void CellGrid::fill(const geom2d::Regions& regions, bool value, double chordTolerance) {
    const auto loops = discretizedLoops(regions, chordTolerance, [](const Vec2& p) { return p; });
    for (int j = 0; j < ny_; ++j) {
        const double y = origin_.y() + (j + 0.5) * cell_;
        for (const auto& [x0, x1] : scanIntervals(loops, y)) {
            const int i0 =
                std::max(0, static_cast<int>(std::ceil((x0 - origin_.x()) / cell_ - 0.5)));
            const int i1 =
                std::min(nx_ - 1, static_cast<int>(std::floor((x1 - origin_.x()) / cell_ - 0.5)));
            for (int i = i0; i <= i1; ++i) {
                bits_[static_cast<std::size_t>(j) * nx_ + i] = value ? 1 : 0;
            }
        }
    }
}

double CellGrid::contactAngle(const Vec2& centre, double radius, const Vec2& direction) const {
    const double rr = radius + 0.5 * cell_;
    const double heading = std::atan2(direction.y(), direction.x());
    int on = 0;
    for (int k = 0; k <= kCircleSamples / 2; ++k) {
        const double a = heading - 0.5 * std::numbers::pi + kTwoPi * k / kCircleSamples;
        if (at(centre + rr * Vec2(std::cos(a), std::sin(a)))) {
            ++on;
        }
    }
    return kTwoPi * on / kCircleSamples;
}

bool CellGrid::touches(const Vec2& centre, double radius) const {
    if (at(centre)) {
        return true;
    }
    const double rr = radius + 0.5 * cell_;
    for (int k = 0; k < kCircleSamples; ++k) {
        const double a = kTwoPi * k / kCircleSamples;
        if (at(centre + rr * Vec2(std::cos(a), std::sin(a)))) {
            return true;
        }
    }
    return false;
}

int CellGrid::countWithin(const Vec2& centre, double radius) const {
    const auto index = [&](double v, double o) {
        return (v - o) / cell_;
    };
    const int i0 =
        std::max(0, static_cast<int>(std::floor(index(centre.x() - radius, origin_.x()))));
    const int i1 =
        std::min(nx_ - 1, static_cast<int>(std::ceil(index(centre.x() + radius, origin_.x()))));
    const int j0 =
        std::max(0, static_cast<int>(std::floor(index(centre.y() - radius, origin_.y()))));
    const int j1 =
        std::min(ny_ - 1, static_cast<int>(std::ceil(index(centre.y() + radius, origin_.y()))));
    const double r2 = radius * radius;
    int count = 0;
    for (int j = j0; j <= j1; ++j) {
        const double dy = origin_.y() + (j + 0.5) * cell_ - centre.y();
        for (int i = i0; i <= i1; ++i) {
            const double dx = origin_.x() + (i + 0.5) * cell_ - centre.x();
            if (bits_[static_cast<std::size_t>(j) * nx_ + i] && dx * dx + dy * dy <= r2) {
                ++count;
            }
        }
    }
    return count;
}

bool CellGrid::anyWithin(const Vec2& centre, double radius) const {
    const auto index = [&](double v, double o) {
        return (v - o) / cell_;
    };
    const int i0 =
        std::max(0, static_cast<int>(std::floor(index(centre.x() - radius, origin_.x()))));
    const int i1 =
        std::min(nx_ - 1, static_cast<int>(std::ceil(index(centre.x() + radius, origin_.x()))));
    const int j0 =
        std::max(0, static_cast<int>(std::floor(index(centre.y() - radius, origin_.y()))));
    const int j1 =
        std::min(ny_ - 1, static_cast<int>(std::ceil(index(centre.y() + radius, origin_.y()))));
    const double r2 = radius * radius;
    for (int j = j0; j <= j1; ++j) {
        const double dy = origin_.y() + (j + 0.5) * cell_ - centre.y();
        for (int i = i0; i <= i1; ++i) {
            const double dx = origin_.x() + (i + 0.5) * cell_ - centre.x();
            if (bits_[static_cast<std::size_t>(j) * nx_ + i] && dx * dx + dy * dy <= r2) {
                return true;
            }
        }
    }
    return false;
}

void CellGrid::clearDisk(const Vec2& centre, double radius, std::vector<std::uint32_t>* cleared) {
    const auto index = [&](double v, double o) {
        return (v - o) / cell_;
    };
    const int i0 =
        std::max(0, static_cast<int>(std::floor(index(centre.x() - radius, origin_.x()))));
    const int i1 =
        std::min(nx_ - 1, static_cast<int>(std::ceil(index(centre.x() + radius, origin_.x()))));
    const int j0 =
        std::max(0, static_cast<int>(std::floor(index(centre.y() - radius, origin_.y()))));
    const int j1 =
        std::min(ny_ - 1, static_cast<int>(std::ceil(index(centre.y() + radius, origin_.y()))));
    const double r2 = radius * radius;
    for (int j = j0; j <= j1; ++j) {
        const double dy = origin_.y() + (j + 0.5) * cell_ - centre.y();
        for (int i = i0; i <= i1; ++i) {
            const double dx = origin_.x() + (i + 0.5) * cell_ - centre.x();
            const std::size_t k = static_cast<std::size_t>(j) * nx_ + i;
            if (bits_[k] && dx * dx + dy * dy <= r2) {
                bits_[k] = 0;
                if (cleared) {
                    cleared->push_back(static_cast<std::uint32_t>(k));
                }
            }
        }
    }
}

void CellGrid::clearOn(const Vec2& from, const Vec2& centre, double radius,
                       std::vector<std::uint32_t>* cleared) {
    const double r2 = radius * radius;
    const int j0 =
        std::max(0, static_cast<int>(std::floor((centre.y() - radius - origin_.y()) / cell_)));
    const int j1 =
        std::min(ny_ - 1, static_cast<int>(std::ceil((centre.y() + radius - origin_.y()) / cell_)));
    for (int j = j0; j <= j1; ++j) {
        const double y = origin_.y() + (j + 0.5) * cell_;
        const double w2 = r2 - (y - centre.y()) * (y - centre.y());
        if (w2 < 0.0) {
            continue;
        }
        const auto clear = [&](double x0, double x1) {
            const int i0 = std::max(0, static_cast<int>(std::floor((x0 - origin_.x()) / cell_)));
            const int i1 =
                std::min(nx_ - 1, static_cast<int>(std::ceil((x1 - origin_.x()) / cell_)));
            for (int i = i0; i <= i1; ++i) {
                const double dx = origin_.x() + (i + 0.5) * cell_ - centre.x();
                const std::size_t k = static_cast<std::size_t>(j) * nx_ + i;
                if (bits_[k] && dx * dx <= w2) {
                    bits_[k] = 0;
                    if (cleared) {
                        cleared->push_back(static_cast<std::uint32_t>(k));
                    }
                }
            }
        };
        // The row's stretch in the disk, but for the one `from`'s disk has cleared (two cells
        // short of its ends).
        const double x0 = centre.x() - std::sqrt(w2);
        const double x1 = centre.x() + std::sqrt(w2);
        const double f2 = r2 - (y - from.y()) * (y - from.y());
        const double done = f2 > 0.0 ? std::sqrt(f2) - 2.0 * cell_ : 0.0;
        if (done <= 0.0) {
            clear(x0, x1);
            continue;
        }
        if (x0 < from.x() - done) {
            clear(x0, std::min(x1, from.x() - done));
        }
        if (x1 > from.x() + done) {
            clear(std::max(x0, from.x() + done), x1);
        }
    }
}

void CellGrid::restore(std::span<const std::uint32_t> cells) {
    for (const std::uint32_t k : cells) {
        bits_[k] = 1;
    }
}

void FailedStarts::add(const Vec2& p, bool climb, const CellGrid& grid) {
    starts_.push_back(Start{p, climb, grid.countWithin(p, near_)});
}

bool FailedStarts::blocked(const Vec2& q, bool climb, double within) const {
    return std::any_of(starts_.begin(), starts_.end(), [&](const Start& s) {
        return s.climb == climb && (s.p - q).norm() < within;
    });
}

std::size_t FailedStarts::update(const std::vector<std::vector<Vec2>>& paths,
                                 const CellGrid& grid) {
    if (starts_.empty() || paths.empty()) {
        return 0;
    }
    // A cut changes the material near a start only where its tool reaches within `near_` of it.
    const double reach = near_ + toolRadius_;
    const auto passes = [&](const std::vector<Vec2>& path, const Vec2& p) {
        for (std::size_t i = 0; i < path.size(); ++i) {
            if (i == 0 || path.size() == 1) {
                if ((path[i] - p).norm() <= reach) {
                    return true;
                }
                continue;
            }
            const Vec2 a = path[i - 1];
            const Vec2 d = path[i] - a;
            const double len2 = d.squaredNorm();
            const double u = len2 > 0.0 ? std::clamp((p - a).dot(d) / len2, 0.0, 1.0) : 0.0;
            if ((a + u * d - p).norm() <= reach) {
                return true;
            }
        }
        return false;
    };
    const std::size_t before = starts_.size();
    std::erase_if(starts_, [&](const Start& s) {
        return std::any_of(paths.begin(), paths.end(),
                           [&](const std::vector<Vec2>& path) { return passes(path, s.p); }) &&
               grid.countWithin(s.p, near_) < s.material;
    });
    return before - starts_.size();
}

double engagementAngle(double width, double radius) {
    return std::acos(std::clamp(1.0 - width / radius, -1.0, 1.0));
}

double clearingCell(double toolRadius) {
    // Capped: the tool's centre keeps a cell inside the area's edge, where the wall passes run,
    // so a wall keeps the allowance plus a cell; a 1/2" tool on a 0.2 mm grid left 0.3 mm more
    // than asked.
    return std::clamp(toolRadius / 32.0, 0.03, 0.15);
}

// -------------------------------------------------------------------------------- LevelLinks

LevelLinks::LevelLinks(const LevelClearing& in, const CellGrid& material, const geom2d::Aabb2& box,
                       double cell, double edge, double maxLink, const Context& ctx,
                       const CellGrid* films)
    : in_(in), material_(material), films_(films),
      // Whole cells wider than the material's grid, so the two grids' cells coincide.
      linkable_({box.min - Vec2::Constant(std::ceil(2.0 * in.toolRadius / cell) * cell),
                 box.max + Vec2::Constant(std::ceil(2.0 * in.toolRadius / cell) * cell)},
                cell),
      rapidable_({box.min - Vec2::Constant(std::ceil(2.0 * in.toolRadius / cell) * cell),
                  box.max + Vec2::Constant(std::ceil(2.0 * in.toolRadius / cell) * cell)},
                 cell),
      cell_(cell), step_(std::max(cell, std::min(0.5, 0.1 * in.toolRadius))), maxLink_(maxLink),
      ctx_(ctx) {
    const geom2d::ClipOptions clip{ctx.chordTolerance};
    const Regions whole{in.area};
    const Regions reach = geom2d::offset(geom2d::unite(whole, in.travel, clip), edge, clip);
    const Regions keepOut = geom2d::unite(in.overhead, in.standing, clip);
    linkable_.fill(geom2d::subtract(reach, keepOut, clip), true, ctx.chordTolerance);
    rapidable_.fill(geom2d::subtract(geom2d::subtract(reach, keepOut, clip),
                                     geom2d::offset(in.forbidden, ctx.heights.feedClearance, clip),
                                     clip),
                    true, ctx.chordTolerance);
    // Hops keep a cell off the forbidden area as well: the walls the levels above left stand a
    // cell past the allowance (the line the pass along the walls runs on), and a hop straight
    // past a corner of the part came within it and rapided through the film there (#72).
    hopArea_ = geom2d::subtract(
        geom2d::unite(geom2d::offset(whole, 4.0 * ctx.chordTolerance, clip), in.travel, clip),
        geom2d::unite(in.overhead, geom2d::offset(in.forbidden, cell, clip), clip), clip);
    if (!in.tall.empty()) {
        hopArea_ = geom2d::subtract(hopArea_, in.tall, clip);
    }
}

bool LevelLinks::standingWithin(const Vec2& p, double d) const {
    return material_.anyWithin(p, d) || (films_ != nullptr && films_->anyWithin(p, d));
}

bool LevelLinks::clearAt(const Vec2& p) const {
    // A cell short of the radius: the tool's own cut leaves the material's edge within a cell
    // of it (the grid's resolution), and next to that edge it cuts nothing.
    return linkable_.at(p) && !material_.anyWithin(p, in_.toolRadius - cell_);
}

bool LevelLinks::clearLine(const Vec2& a, const Vec2& c, bool rapid) const {
    const double len = (c - a).norm();
    const CellGrid& area = rapid ? rapidable_ : linkable_;
    const double reach =
        rapid ? in_.toolRadius + ctx_.heights.feedClearance : in_.toolRadius - cell_;
    // The area at every cell (a corner of the part is not cut across), the material at every
    // step (between two the tool's sweep reaches past their disks by step² / 8r, a few µm).
    const int n = std::max(1, static_cast<int>(std::ceil(len / cell_)));
    const int every = std::max(1, static_cast<int>(std::floor(step_ / cell_)));
    for (int k = 1; k <= n; ++k) { // the tool is at `a` already
        const Vec2 p = a + (c - a) * (static_cast<double>(k) / n);
        if (!area.at(p)) {
            return false;
        }
        // A rapid keeps clear of the films left standing too; a feed at depth cuts one.
        if ((k % every == 0 || k == n) &&
            (rapid ? standingWithin(p, reach) : material_.anyWithin(p, reach))) {
            return false;
        }
    }
    return true;
}

std::vector<Vec2> LevelLinks::clearWay(const Vec2& a, const Vec2& c, double budget) const {
    if ((c - a).norm() > budget) {
        return {};
    }
    // A* over a lattice a step apart, from the tool's position, within the length allowed.
    const double h = step_;
    const auto key = [](int i, int j) {
        return (static_cast<std::int64_t>(i) << 32) ^ static_cast<std::uint32_t>(j);
    };
    const auto point = [&](int i, int j) {
        return Vec2(a + h * Vec2(i, j));
    };
    const int gi = static_cast<int>(std::lround((c - a).x() / h));
    const int gj = static_cast<int>(std::lround((c - a).y() / h));
    std::unordered_map<std::int64_t, char> free;
    const auto isFree = [&](int i, int j) {
        const auto [it, inserted] = free.try_emplace(key(i, j), char{0});
        if (inserted) {
            it->second = clearAt(point(i, j)) ? 1 : 0;
        }
        return it->second != 0;
    };
    struct Node {
        double f;
        double g;
        int i;
        int j;
        bool operator<(const Node& o) const { return f > o.f; }
    };
    std::unordered_map<std::int64_t, double> best;
    std::unordered_map<std::int64_t, std::int64_t> parent;
    std::priority_queue<Node> open;
    const auto remainingTo = [&](int i, int j) {
        return (point(i, j) - c).norm();
    };
    open.push({remainingTo(0, 0), 0.0, 0, 0});
    best[key(0, 0)] = 0.0;
    bool found = false;
    for (int expanded = 0; !open.empty() && expanded < 200000; ++expanded) {
        const Node n = open.top();
        open.pop();
        if (n.g > best[key(n.i, n.j)] + 1e-12) {
            continue;
        }
        if (n.i == gi && n.j == gj) {
            found = true;
            break;
        }
        for (int di = -1; di <= 1; ++di) {
            for (int dj = -1; dj <= 1; ++dj) {
                if (di == 0 && dj == 0) {
                    continue;
                }
                const int i = n.i + di;
                const int j = n.j + dj;
                const double g = n.g + h * std::hypot(di, dj);
                if (g + remainingTo(i, j) > budget || ((i != gi || j != gj) && !isFree(i, j))) {
                    continue;
                }
                const auto it = best.find(key(i, j));
                if (it != best.end() && it->second <= g) {
                    continue;
                }
                // The step itself as the straightening below checks it.
                if (!clearLine(point(n.i, n.j), (i == gi && j == gj) ? c : point(i, j))) {
                    continue;
                }
                best[key(i, j)] = g;
                parent[key(i, j)] = key(n.i, n.j);
                open.push({g + remainingTo(i, j), g, i, j});
            }
        }
    }
    if (!found) {
        return {};
    }
    std::vector<Vec2> lattice{c};
    for (std::int64_t k = parent[key(gi, gj)];; k = parent[k]) {
        const int i = static_cast<int>(k >> 32);
        const int j = static_cast<int>(static_cast<std::int32_t>(k & 0xffffffff));
        lattice.push_back(point(i, j));
        if (i == 0 && j == 0) {
            break;
        }
    }
    std::reverse(lattice.begin(), lattice.end());
    lattice.front() = a;
    // Straightened: from each corner on to the furthest point it sees clear.
    std::vector<Vec2> way{a};
    for (std::size_t at = 0; at + 1 < lattice.size();) {
        std::size_t next = at + 1;
        for (std::size_t k = lattice.size() - 1; k > at + 1; --k) {
            if (clearLine(lattice[at], lattice[k])) {
                next = k;
                break;
            }
        }
        if (!clearLine(lattice[at], lattice[next])) {
            return {};
        }
        way.push_back(lattice[next]);
        at = next;
    }
    return pathLength(way) <= budget + 1e-9 ? way : std::vector<Vec2>{};
}

std::vector<Vec2> LevelLinks::turningWay(const Vec2& a, const Vec2& from, const Vec2& c,
                                         const Vec2& into) const {
    if ((c - a).norm() > maxLink_) {
        return {};
    }
    // Turn, straight, turn: the tool leaves the cut on its heading and arrives on the lead-in's,
    // as wide a turn as is clear (a corner in the link stopped the tool twice, and a link
    // straight back along the cut turned on the spot). Longer than the straight way by the turns
    // at most. Under a smallest path radius, of the radii no tighter than it, or of it.
    std::vector<double> radii;
    for (const double rho : {0.5 * in_.toolRadius, 0.25 * in_.toolRadius}) {
        if (rho >= in_.minPathRadius) {
            radii.push_back(rho);
        }
    }
    if (radii.empty()) {
        radii.push_back(in_.minPathRadius);
    }
    const Regions area{in_.area};
    for (const double rho : radii) {
        for (const std::vector<Vec2>& way : turnStraightTurn(a, from, c, into, rho, cell_)) {
            if (pathLength(way) > (c - a).norm() + std::numbers::pi * rho) {
                break;
            }
            if (pathLength(way) > maxLink_ + 1e-9) { // no way at depth is longer
                continue;
            }
            // Clear as any link is, and in the area itself: a turn swings wider than the
            // straight way, and `travel` holds centres over the allowance a fine level's stair
            // keeps (a turn there cut into it on a rounded edge).
            bool clear = true;
            for (std::size_t k = 1; k < way.size() && clear; ++k) {
                clear = clearLine(way[k - 1], way[k]) &&
                        geom2d::segmentInside(area, way[k - 1], way[k], ctx_.chordTolerance);
            }
            if (clear) {
                return way;
            }
        }
    }
    return {};
}

std::vector<Vec2> LevelLinks::moveTo(toolpath::PathBuilder& b, const Vec2& e,
                                     const std::optional<Vec2>& from,
                                     const std::optional<Vec2>& into) const {
    const Vec3 here3 = b.position();
    const Vec2 here = here3.head<2>();
    const double z = in_.z;
    const bool atDepth = std::abs(here3.z() - z) < 1e-9;
    if (atDepth && from && into) {
        const std::vector<Vec2> way = turningWay(here, *from, e, *into);
        if (!way.empty()) {
            b.follow(geom2d::fitArcs(way, false, 2.0 * ctx_.chordTolerance), z, FeedClass::Link,
                     ctx_.feeds.link);
            return way;
        }
    }
    const bool straight = atDepth && clearLine(here, e);
    // (A straight way, or one with corners, turns on the spot at its ends and corners: not
    // under a smallest path radius.)
    std::vector<Vec2> way;
    if (in_.minPathRadius > 0.0) {
        // none at depth
    } else if (straight) {
        way = {here, e};
    } else if (atDepth) {
        way = clearWay(here, e, maxLink_);
    }
    if (!way.empty() && pathLength(way) <= maxLink_ + 1e-9) {
        b.follow(Polyline::fromPoints(way, false), z, FeedClass::Link, ctx_.feeds.link);
        return way;
    }
    const double feedFrom = z + ctx_.heights.feedClearance;
    // Within the feed clearance of the part's allowance (off `rapidable_`) material over the
    // part may stand above the approach height (rest roughing): there the tool comes down from
    // `nearPartZ` and hops over it, never at the approach height.
    const auto nearPart = [&](const Vec2& a, const Vec2& c) {
        if (in_.nearPartZ <= in_.approachZ + 1e-9) {
            return false;
        }
        const int n = std::max(1, static_cast<int>(std::ceil((c - a).norm() / cell_)));
        for (int k = 0; k <= n; ++k) {
            if (!rapidable_.at(a + (c - a) * (static_cast<double>(k) / n))) {
                return true;
            }
        }
        return false;
    };
    if (!in_.fullRetract && straight && clearLine(here, e, true)) {
        // Nothing of the level stands in the way (and nothing over it: material above the
        // level stands over material of the level), just too far to feed: just off the floor,
        // straight (a rapid is not held to a way around things).
        b.retractTo(feedFrom);
        b.rapid(Vec3(e.x(), e.y(), feedFrom));
    } else if (!in_.fullRetract && here3.z() <= in_.approachZ + 1e-9 && !nearPart(here, e) &&
               geom2d::segmentInside(hopArea_, here, e, ctx_.chordTolerance)) {
        b.retractTo(in_.approachZ);
        b.rapid(Vec3(e.x(), e.y(), in_.approachZ));
    } else {
        const double down =
            anyContains(in_.tall, e, ctx_.chordTolerance) ? in_.tallTop : in_.approachZ;
        b.rapidAbove(e, in_.retract, nearPart(e, e) ? in_.nearPartZ : down);
    }
    // The level's material stands from the top of its column down to the level, so the column
    // over a point the tool there keeps the feed clearance from holds none of it: rapid down to
    // the feed clearance, feed only the last bit. An entry just off the material (clear of the
    // grid by half a cell) is fed down from the approach height: a rapid straight down there
    // grazed the material's edge over the column's whole height (the stair a fine level takes
    // on the dome, 0.97 mm deep in the simulation). So is one under material above the level
    // (`overhead`, `standing`), and one near the part from `nearPartZ`.
    if (b.position().z() > feedFrom + 1e-9 && linkable_.at(e) && !nearPart(e, e) &&
        !standingWithin(e, in_.toolRadius + ctx_.heights.feedClearance)) {
        b.rapid(Vec3(e.x(), e.y(), feedFrom));
    }
    b.feed(Vec3(e.x(), e.y(), z), FeedClass::Plunge, ctx_.feeds.plunge);
    return {};
}

} // namespace ocam::strategies::detail
