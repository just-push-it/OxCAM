// SPDX-FileCopyrightText: OxCAM contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#include "TangentPath.hpp"

#include <ocam/foundation/Units.hpp>
#include <ocam/geom2d/PathOps.hpp>

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <limits>
#include <numbers>
#include <utility>

namespace ocam::strategies::detail {
namespace {

using geom2d::Polyline;
using geom2d::Region;
using geom2d::Regions;

constexpr double kTwoPi = 2.0 * std::numbers::pi;

/// The arc from `a`, along its heading, to `b`. (Not a number where `b` is none.)
PathArc arcTo(const Pose& a, const Vec2& b) {
    const Vec2 d = b - a.p;
    const double chord = d.norm();
    const double half = std::remainder(std::atan2(d.y(), d.x()) - a.h, kTwoPi);
    const double k = chord == 0.0 ? 0.0 : 2.0 * std::sin(half) / chord;
    const double length = std::abs(half) < 1e-7 ? chord : chord * half / std::sin(half);
    return {a, k * length, length, k};
}

/// Whether the pose `q` lies on `arc`, within `tol` of it and `angle` of its heading there.
bool liesOn(const PathArc& arc, const Pose& q, double tol, double angle) {
    const double k = arc.curvature;
    const Vec2 w = q.p - arc.start.p;
    const double along = w.x() * std::cos(arc.start.h) + w.y() * std::sin(arc.start.h);
    const double across = -w.x() * std::sin(arc.start.h) + w.y() * std::cos(arc.start.h);
    // Its distance from the circle, and the heading there.
    const double e = k * w.squaredNorm() - 2.0 * across;
    const double distance = e / (1.0 + std::sqrt(std::max(0.0, 1.0 + k * e)));
    const double turned = std::atan2(k * along, 1.0 - k * across);
    const double at = std::abs(k) > 1e-9 ? turned / k : along;
    return at >= -1e-6 && at <= arc.length + 1e-6 && std::abs(distance) <= tol &&
           std::abs(std::remainder(q.h - arc.start.h - turned, kTwoPi)) <= angle;
}

/// The arcs and straights of a closed loop, in its direction or `reversed`.
std::vector<PathArc> arcsOf(const Polyline& loop, bool reversed) {
    Polyline way = loop;
    if (reversed) {
        way.reverse();
    }
    const auto& v = way.vertices();
    std::vector<PathArc> arcs;
    for (std::size_t i = 0; i < v.size(); ++i) {
        const Vec2 d = v[(i + 1) % v.size()].p - v[i].p;
        const double chord = d.norm();
        if (chord < 1e-9) {
            continue;
        }
        const double turn = 4.0 * std::atan(v[i].bulge);
        const double half = 0.5 * turn;
        const double length = std::abs(half) < 1e-7 ? chord : chord * half / std::sin(half);
        arcs.push_back({{v[i].p, std::atan2(d.y(), d.x()) - half}, turn, length, turn / length});
    }
    return arcs;
}

/// Each heading made the nearest turn from the last.
void unwrap(std::vector<Pose>& way) {
    for (std::size_t i = 1; i < way.size(); ++i) {
        way[i].h = way[i - 1].h + std::remainder(way[i].h - way[i - 1].h, kTwoPi);
    }
}

/// A closed loop as poses at most `step` apart; a corner of it (of more than a few degrees) is
/// two, facing in and out of it.
std::vector<Pose> alongLoop(const std::vector<PathArc>& arcs, double step) {
    std::vector<Pose> out;
    if (arcs.empty()) {
        return out;
    }
    double facing = arcs.back().start.h + arcs.back().turn;
    for (const PathArc& q : arcs) {
        // (Small steps of the heading at the joints of the fitted arcs are not corners.)
        const double in = q.start.h + std::remainder(facing - q.start.h, kTwoPi);
        if (std::abs(in - q.start.h) > degToRad(4.0)) {
            out.push_back({q.start.p, in});
            out.push_back({q.start.p, q.start.h});
        } else {
            out.push_back({q.start.p, 0.5 * (in + q.start.h)});
        }
        const int k = std::max(1, static_cast<int>(std::ceil(q.length / step)));
        for (int i = 1; i < k; ++i) {
            out.push_back(onArc(q.start, q.turn * i / k, q.length * i / k));
        }
        facing = q.start.h + q.turn;
    }
    unwrap(out);
    out.push_back(
        {out.front().p, out.back().h + std::remainder(out.front().h - out.back().h, kTwoPi)});
    return out;
}

/// The poses of a closed way, `step` apart at most, between which it turns tighter than `radius`;
/// on the spot, by more than it may over a step.
std::vector<char> tighterThan(const std::vector<Pose>& way, double step, double radius) {
    std::vector<char> tight(way.size(), 0);
    for (std::size_t i = 0; i + 1 < way.size(); ++i) {
        const bool corner = (way[i + 1].p - way[i].p).norm() < 1e-9;
        if (!(corner ? std::abs(way[i + 1].h - way[i].h) <= step / radius
                     : tightest(arcPair(way[i], way[i + 1])) <= 1.001 / radius)) {
            tight[i] = tight[i + 1] = 1;
        }
    }
    tight.front() = tight.back() = std::max(tight.front(), tight.back());
    return tight;
}

/// A closed loop as poses evenly spaced, each facing as the loop does there, or where the way to
/// its neighbours would turn tighter than `radius` so, as the circle through the three does: for
/// a loop along a wall made of facets, whose own directions jump from one to the next.
std::vector<Pose> alongLoopEvenly(const std::vector<PathArc>& arcs, double step, double radius) {
    double length = 0.0;
    for (const PathArc& q : arcs) {
        length += q.length;
    }
    const auto n = static_cast<std::size_t>(std::ceil(length / step));
    std::vector<Pose> out;
    if (n < 4) {
        return out;
    }
    std::size_t k = 0;
    double before = 0.0;
    for (std::size_t i = 0; i < n; ++i) {
        const double at = length * static_cast<double>(i) / static_cast<double>(n);
        while (k + 1 < arcs.size() && at > before + arcs[k].length) {
            before += arcs[k].length;
            ++k;
        }
        out.push_back(arcs[k].at(std::clamp((at - before) / arcs[k].length, 0.0, 1.0)));
    }
    out.push_back(out.front());
    const std::vector<char> off = tighterThan(out, step, radius);
    for (std::size_t i = 0; i < n; ++i) {
        if (off[i]) {
            const Vec2 a = out[i].p - out[(i + n - 1) % n].p;
            const Vec2 b = out[(i + 1) % n].p - out[i].p;
            const double in = std::atan2(a.y(), a.x());
            const double turn = std::remainder(std::atan2(b.y(), b.x()) - in, kTwoPi);
            out[i].h = in + turn * a.norm() / (a.norm() + b.norm());
        }
    }
    out.back() = out.front();
    unwrap(out);
    return out;
}

} // namespace

Pose onArc(const Pose& s, double turn, double length) {
    const double half = 0.5 * turn;
    const double chord = std::abs(half) < 1e-7 ? length : length * std::sin(half) / half;
    return {s.p + chord * unit(s.h + half), s.h + turn};
}

std::array<PathArc, 2> arcPair(const Pose& a, const Pose& b) {
    const Vec2 t0 = unit(a.h);
    const Vec2 t1 = unit(b.h);
    const Vec2 v = b.p - a.p;
    // Both tangent lengths d alike: qa d² + qb d - qc = 0, the positive root.
    const double qa = 2.0 * (1.0 - t0.dot(t1));
    const double qb = 2.0 * v.dot(t0 + t1);
    const double qc = v.squaredNorm();
    const double d = 2.0 * qc / (qb + std::sqrt(std::max(0.0, qb * qb + 4.0 * qa * qc)));
    const Vec2 mid = 0.5 * (a.p + b.p + d * (t0 - t1));
    const PathArc first = arcTo(a, mid);
    return {first, arcTo({mid, a.h + first.turn}, b.p)};
}

Polyline tangentArcs(std::span<const Pose> way, double tol, double angle, double radius) {
    const double most = radius > 0.0 ? 1.001 / radius : std::numeric_limits<double>::infinity();
    // Whether the pair from pose i to pose j goes by all the poses between them.
    const auto fits = [&](std::size_t i, std::size_t j, const std::array<PathArc, 2>& arcs) {
        if (std::abs(way[j].h - way[i].h) > 2.0 || tightest(arcs) > most) {
            return false;
        }
        for (const PathArc& q : arcs) {
            if (!std::isfinite(q.length) || std::abs(q.turn) > 2.5) {
                return false;
            }
        }
        for (std::size_t m = i + 1; m < j; ++m) {
            if (!liesOn(arcs[0], way[m], tol, angle) && !liesOn(arcs[1], way[m], tol, angle)) {
                return false;
            }
        }
        return true;
    };
    std::vector<geom2d::Vertex> out;
    const auto add = [&](const PathArc& q) {
        // (An arc of a radius of metres, as good as straight, is written as a straight.)
        const double bow = std::abs(q.turn) * q.length / 8.0;
        const bool straight = bow < 1e-4 || (bow < 0.25 * tol && std::abs(q.turn) < 0.5 * angle);
        out.push_back({q.start.p, straight ? 0.0 : std::tan(0.25 * q.turn)});
    };
    const std::size_t last = way.size() - 1;
    for (std::size_t i = 0; i < last;) {
        // The furthest pose a pair reaches so: steps twice as long until one does not, then
        // halved between the last that did and that one.
        std::size_t good = i + 1;
        std::size_t bad = last + 1;
        std::array<PathArc, 2> arcs = arcPair(way[i], way[good]);
        for (std::size_t step = 2; good < last; step *= 2) {
            const std::size_t j = std::min(i + step, last);
            const auto next = arcPair(way[i], way[j]);
            if (!fits(i, j, next)) {
                bad = j;
                break;
            }
            good = j;
            arcs = next;
        }
        while (good + 1 < bad && bad <= last) {
            const std::size_t j = (good + bad) / 2;
            const auto next = arcPair(way[i], way[j]);
            if (fits(i, j, next)) {
                good = j;
                arcs = next;
            } else {
                bad = j;
            }
        }
        // One arc where the two are one, or where the pair would turn too tightly.
        const PathArc whole = arcTo(way[i], way[good].p);
        if (std::abs(way[i].h + whole.turn - way[good].h) < 5e-4 ||
            (good == i + 1 && tightest(arcs) > most &&
             std::abs(whole.curvature) < tightest(arcs))) {
            add(whole);
        } else {
            add(arcs[0]);
            add(arcs[1]);
        }
        i = good;
    }
    out.push_back({way[last].p, 0.0});
    return {std::move(out), false};
}

Regions rounded(const Regions& regions, double tol) {
    // (Each loop from the end of its longest straight: one that started on an arc had it in two,
    // and the short end of it came out as another arc.)
    const auto loop = [&](const Polyline& l) {
        std::vector<Vec2> pts = l.discretize(tol);
        std::size_t start = 0;
        double longest = 0.0;
        for (std::size_t i = 0; i < pts.size(); ++i) {
            const std::size_t j = (i + 1) % pts.size();
            const double length = (pts[j] - pts[i]).norm();
            if (length > longest) {
                longest = length;
                start = j;
            }
        }
        std::rotate(pts.begin(), pts.begin() + static_cast<std::ptrdiff_t>(start), pts.end());
        return geom2d::fitArcs(pts, true, 2.0 * tol);
    };
    Regions out;
    for (const Region& region : regions) {
        Region r{loop(region.outer), {}};
        for (const Polyline& hole : region.holes) {
            r.holes.push_back(loop(hole));
        }
        out.push_back(std::move(r));
    }
    return out;
}

std::vector<WallLoop> wallLoops(const Regions& line, double step, bool climb, double radius,
                                double tol) {
    const auto share = [](const std::vector<char>& marks) {
        return static_cast<double>(std::ranges::count(marks, 1)) /
               static_cast<double>(marks.size());
    };
    std::vector<WallLoop> out;
    const auto add = [&](const Polyline& loop) {
        const std::vector<PathArc> arcs = arcsOf(loop, !climb);
        WallLoop wall{alongLoop(arcs, step), {}};
        if (wall.way.size() < 4) {
            return;
        }
        wall.tight.assign(wall.way.size(), 0);
        if (radius > 0.0) {
            wall.tight = tighterThan(wall.way, step, radius);
            if (share(wall.tight) > 0.0) {
                WallLoop even{alongLoopEvenly(arcs, step, radius), {}};
                if (even.way.size() >= 4) {
                    even.tight = tighterThan(even.way, step, radius);
                    if (share(even.tight) < share(wall.tight)) {
                        wall = std::move(even);
                    }
                }
            }
        }
        out.push_back(std::move(wall));
    };
    for (const Region& region : rounded(line, tol)) {
        add(region.outer);
        for (const Polyline& hole : region.holes) {
            add(hole);
        }
    }
    return out;
}

} // namespace ocam::strategies::detail
