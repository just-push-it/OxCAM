// SPDX-FileCopyrightText: OxCAM contributors
// SPDX-License-Identifier: GPL-3.0-or-later
//
// Constant-engagement clearing (DL-0093): a set of scenarios, each roughed and replayed on an
// independent 0.05 mm grid of the level's material. The replay measures the engagement of every
// feed move at the level, the material left that some tool position could have reached, and the
// time the tool spends not cutting. `[.benchmark]` prints the table for every scenario.

#include "Clearing.hpp"
#include "StrategyTestUtil.hpp"

#include <ocam/geom3d/Mesh.hpp>
#include <ocam/strategies/Surface.hpp>

#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_string.hpp>

#include <algorithm>
#include <cctype>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <functional>
#include <limits>
#include <numbers>
#include <optional>
#include <string>
#include <string_view>

using namespace ocam;
using namespace ocam::strategies;
using namespace ocam::strategies::detail;
using namespace ocam::strategies::testing;
using Catch::Matchers::ContainsSubstring;
using toolpath::FeedClass;
using toolpath::MoveKind;

namespace {

constexpr double kPi = std::numbers::pi;

geom2d::Regions box(double x0, double y0, double x1, double y1) {
    return {{geom2d::Polyline::rectangle({x0, y0}, {x1, y1}), {}}};
}

/// Closed mesh of the solid under z = f(x, y) over a rectangle, down to zBottom.
geom3d::Mesh heightMesh(const std::function<double(double, double)>& f, double x0, double x1,
                        double y0, double y1, int n, double zBottom) {
    geom3d::Mesh m;
    auto idx = [&](int i, int j) {
        return static_cast<std::uint32_t>(j * (n + 1) + i);
    };
    for (int j = 0; j <= n; ++j) {
        for (int i = 0; i <= n; ++i) {
            const double x = x0 + (x1 - x0) * i / n, y = y0 + (y1 - y0) * j / n;
            m.vertices.emplace_back(x, y, f(x, y));
        }
    }
    for (int j = 0; j < n; ++j) {
        for (int i = 0; i < n; ++i) {
            m.triangles.push_back({idx(i, j), idx(i + 1, j), idx(i + 1, j + 1)});
            m.triangles.push_back({idx(i, j), idx(i + 1, j + 1), idx(i, j + 1)});
        }
    }
    std::vector<std::uint32_t> top, bottom;
    for (int i = 0; i < n; ++i) {
        top.push_back(idx(i, 0));
    }
    for (int j = 0; j < n; ++j) {
        top.push_back(idx(n, j));
    }
    for (int i = n; i > 0; --i) {
        top.push_back(idx(i, n));
    }
    for (int j = n; j > 0; --j) {
        top.push_back(idx(0, j));
    }
    for (const auto t : top) {
        const Vec3 v = m.vertices[t];
        bottom.push_back(static_cast<std::uint32_t>(m.vertices.size()));
        m.vertices.emplace_back(v.x(), v.y(), zBottom);
    }
    const auto c = static_cast<std::uint32_t>(m.vertices.size());
    m.vertices.emplace_back(0.5 * (x0 + x1), 0.5 * (y0 + y1), zBottom);
    const std::size_t k = top.size();
    for (std::size_t s = 0; s < k; ++s) {
        const auto a = top[s], b = top[(s + 1) % k], ab = bottom[s], bb = bottom[(s + 1) % k];
        m.triangles.push_back({a, ab, bb});
        m.triangles.push_back({a, bb, b});
        m.triangles.push_back({c, bb, ab});
    }
    return m;
}

/// A part standing on a floor at z = 0: the part's footprint (`inside`) rises to z = 10.
struct Scenario {
    std::string name;
    std::function<bool(double, double)> inside; ///< The part's footprint (a boss).
    geom2d::Regions stock;
    double x0, x1, y0, y1; ///< Mesh extent (beyond the stock).
    double toolDiameter = 6.0;
    double stepoverRatio = 0.25;
    /// The part's footprint as polygons, for the replay (material = stock less this).
    geom2d::Regions footprint;
};

struct Metrics {
    double largest = 0.0;    ///< Largest engagement of a feed move at the level [rad].
    Vec2 at = Vec2::Zero();  ///< Where.
    std::string what;        ///< The move it is on, and the two before it.
    double overLength = 0.0; ///< Feed length over the limit plus 2° [mm].
    double cutLength = 0.0;  ///< Feed length at the level removing material [mm].
    double nearTarget = 0.0; ///< Of that, within 10° below the limit [mm].
    double idle = 0.0;       ///< Feed moves at the level removing nothing [mm].
    double links = 0.0;      ///< Of those, `Link` moves [mm].
    double reachLeft = 0.0;  ///< Material left that some allowed position reaches [mm²].
    int lifts = 0;           ///< Rapids that rise above the level.
    double time = 0.0;       ///< Estimate: feeds as set, rapids at 10 m/min [s].
    double seconds = 0.0;    ///< Generation time.
    // For the picture (OCAM_BENCH_SVG=<dir>).
    std::vector<std::pair<FeedClass, std::vector<Vec2>>> paths;
    std::vector<Vec2> overAt;
    std::vector<Vec2> leftAt;
};

/// The engagement on `grid` at `c` facing `d`: the part of the front half of the circle `ring`
/// outside the tool that lies on material (0.5° samples).
double engagementOn(const CellGrid& grid, const Vec2& c, double radius, double ring,
                    const Vec2& d) {
    const double heading = std::atan2(d.y(), d.x());
    constexpr int n = 360;
    int on = 0;
    for (int k = 0; k <= n; ++k) {
        const double a = heading - 0.5 * kPi + kPi * k / n;
        if (grid.at(c + (radius + ring) * Vec2(std::cos(a), std::sin(a)))) {
            ++on;
        }
    }
    return kPi * on / n;
}

Metrics replay(const toolpath::Toolpath& tp, double z, const geom2d::Regions& material,
               const geom2d::Regions& reach, const geom2d::Aabb2& extent, double radius,
               double limit) {
    const char* cellEnv = std::getenv("OCAM_REPLAY_CELL"); // debugging aid
    const double h = cellEnv ? std::atof(cellEnv) : 0.05;
    const char* ringEnv = std::getenv("OCAM_REPLAY_RING"); // debugging aid
    // The engagement is read 0.1 mm outside the tool: films thinner than that (the walls'
    // allowance zone as the replay's part and the strategy's differ, scallops) touch the tool
    // but are not a radial depth of cut; read 0.025 mm out they added up to 10° at a narrow gap.
    const double ring = ringEnv ? std::atof(ringEnv) : 0.1;
    geom2d::Aabb2 grown = extent;
    grown.min -= Vec2::Constant(3.0 * radius + 5.0);
    grown.max += Vec2::Constant(3.0 * radius + 5.0);
    CellGrid grid(grown, h);
    grid.fill(material, true, 0.001);
    Metrics out;
    Vec3 from = tp.start;
    double sinceEntry = std::numeric_limits<double>::infinity();
    for (std::size_t index = 0; index < tp.moves.size(); ++index) {
        const auto& m = tp.moves[index];
        // The move's length: an arc's (or a helix turn's) along it, not its chord.
        double len3 = (m.end - from).norm();
        if (m.isArc()) {
            const Vec2 c = m.center.head<2>();
            const double a0 = std::atan2(from.y() - c.y(), from.x() - c.x());
            double a1 = std::atan2(m.end.y() - c.y(), m.end.x() - c.x());
            if (m.kind == MoveKind::ArcCCW) {
                while (a1 <= a0 + 1e-12) {
                    a1 += 2.0 * kPi;
                }
            } else {
                while (a1 >= a0 - 1e-12) {
                    a1 -= 2.0 * kPi;
                }
            }
            len3 =
                std::hypot(std::abs(a1 - a0) * (from.head<2>() - c).norm(), m.end.z() - from.z());
        }
        if (m.kind == MoveKind::Rapid) {
            out.time += len3 / (10000.0 / 60.0);
            if (m.end.z() > from.z() + 1e-6) {
                ++out.lifts;
                if (std::getenv("OCAM_BENCH_LIFTS") != nullptr) { // debugging aid
                    std::printf("    lift at (%.2f, %.2f, %.2f) to z %.2f\n", from.x(), from.y(),
                                from.z(), m.end.z());
                }
            }
        } else if (m.feedRate > 0.0) {
            out.time += len3 / m.feedRate;
        }
        // Only the helix or ramp into a closed area is not held to the limit (DL-0093): the
        // moves after a link's feed down are read like any other.
        if (m.feedClass == FeedClass::Ramp) {
            sinceEntry = 0.0;
        }
        const bool atZ = std::abs(from.z() - z) < 1e-6 && std::abs(m.end.z() - z) < 1e-6;
        const bool inSlab = m.end.z() > z - 1e-6 && m.end.z() <= z + 10.0 + 1e-6;
        if (inSlab && m.kind != MoveKind::Rapid) {
            std::vector<Vec2> pts;
            if (m.isArc()) {
                const Vec2 c = m.center.head<2>();
                const double rr = (from.head<2>() - c).norm();
                const double a0 = std::atan2(from.y() - c.y(), from.x() - c.x());
                double a1 = std::atan2(m.end.y() - c.y(), m.end.x() - c.x());
                if (m.kind == MoveKind::ArcCCW) {
                    while (a1 <= a0 + 1e-12) {
                        a1 += 2.0 * kPi;
                    }
                } else {
                    while (a1 >= a0 - 1e-12) {
                        a1 -= 2.0 * kPi;
                    }
                }
                const int n = std::max(2, static_cast<int>(std::abs(a1 - a0) * rr / 0.05));
                for (int s = 1; s <= n; ++s) {
                    const double a = a0 + (a1 - a0) * s / n;
                    pts.push_back(c + rr * Vec2(std::cos(a), std::sin(a)));
                }
            } else {
                const double len = (m.end - from).head<2>().norm();
                const int n = std::max(1, static_cast<int>(len / 0.05));
                for (int s = 1; s <= n; ++s) {
                    pts.push_back(from.head<2>() + (m.end - from).head<2>() * (double(s) / n));
                }
            }
            Vec2 prev = from.head<2>();
            if (atZ) {
                std::vector<Vec2> drawn{prev};
                drawn.insert(drawn.end(), pts.begin(), pts.end());
                out.paths.emplace_back(m.feedClass, std::move(drawn));
            }
            for (const Vec2& q : pts) {
                const double step = (q - prev).norm();
                sinceEntry += step;
                if (atZ && step > 1e-9) {
                    const bool cuts = grid.anyWithin(q, radius);
                    if (cuts) {
                        out.cutLength += step;
                        if (sinceEntry > 2.0 * radius) {
                            const double angle =
                                engagementOn(grid, q, radius, ring, (q - prev).normalized());
                            if (angle > out.largest) {
                                out.largest = angle;
                                out.at = q;
                                const auto name = [](const toolpath::Move& mv) {
                                    return std::string(toolpath::toString(mv.feedClass)) +
                                           (mv.isArc() ? " arc" : " line");
                                };
                                char span[96];
                                std::snprintf(span, sizeof span, " (%.2f, %.2f) to (%.2f, %.2f)",
                                              from.x(), from.y(), m.end.x(), m.end.y());
                                out.what =
                                    "move " + std::to_string(index) + " " + name(m) + span +
                                    (index > 0 ? ", after " + name(tp.moves[index - 1]) : "") +
                                    (index > 1 ? ", " + name(tp.moves[index - 2]) : "");
                            }
                            if (angle > limit + degToRad(2.0)) {
                                out.overLength += step;
                                out.overAt.push_back(q);
                            }
                            if (angle >= limit - degToRad(10.0)) {
                                out.nearTarget += step;
                            }
                        }
                    } else {
                        out.idle += step;
                        if (m.feedClass == FeedClass::Link) {
                            out.links += step;
                        }
                    }
                }
                grid.clearDisk(q, radius);
                prev = q;
            }
        }
        from = m.end;
    }
    // What is left that a tool position could have reached.
    for (double x = extent.min.x(); x <= extent.max.x(); x += h) {
        for (double y = extent.min.y(); y <= extent.max.y(); y += h) {
            const Vec2 q(x, y);
            if (grid.at(q) && std::any_of(reach.begin(), reach.end(), [&](const auto& region) {
                    return region.contains(q, 1e-6);
                })) {
                out.reachLeft += h * h;
                out.leftAt.push_back(q);
            }
        }
    }
    return out;
}

std::vector<Scenario> scenarios() {
    std::vector<Scenario> all;
    const auto poly = [](std::vector<Vec2> pts) {
        return geom2d::Regions{{geom2d::Polyline::fromPoints(std::move(pts), true), {}}};
    };
    // An L-shaped boss in square stock: an open area with a 90° inside corner.
    all.push_back({"L boss (open, inside corner)",
                   [](double x, double y) {
                       return (x >= -10 && x <= 10 && y >= -10 && y <= 0) ||
                              (x >= -10 && x <= 0 && y >= -10 && y <= 10);
                   },
                   box(-18, -18, 18, 18), -20, 20, -20, 20, 6.0, 0.25,
                   poly({{-10, -10}, {10, -10}, {10, 0}, {0, 0}, {0, 10}, {-10, 10}})});
    // A round boss half a millimetre from the stock's side.
    all.push_back({"round boss near the side",
                   [](double x, double y) { return x * x + (y - 12.0) * (y - 12.0) <= 56.25; },
                   box(-30, -20, 30, 20),
                   -36,
                   36,
                   -26,
                   26,
                   6.0,
                   0.25,
                   {{geom2d::Polyline::circle({0.0, 12.0}, 7.5), {}}}});
    // A square pocket: a closed area, entered by a helix.
    {
        Scenario s{"square pocket (closed)",
                   [](double x, double y) { return !(std::abs(x) <= 12.0 && std::abs(y) <= 12.0); },
                   box(-20, -20, 20, 20),
                   -20,
                   20,
                   -20,
                   20,
                   6.0,
                   0.25,
                   {}};
        s.footprint = geom2d::subtract(box(-30, -30, 30, 30), box(-12, -12, 12, 12), {0.001});
        all.push_back(std::move(s));
    }
    // A closed slot 2.1 D wide: the fronts meet the walls early.
    {
        Scenario s{"closed slot 2.1 D wide",
                   [](double x, double y) { return !(std::abs(x) <= 20.0 && std::abs(y) <= 6.3); },
                   box(-26, -14, 26, 14),
                   -26,
                   26,
                   -14,
                   14,
                   6.0,
                   0.3,
                   {}};
        s.footprint = geom2d::subtract(box(-40, -40, 40, 40), box(-20, -6.3, 20, 6.3), {0.001});
        all.push_back(std::move(s));
    }
    // A pocket with an island: a ring.
    {
        geom2d::Polyline hole = geom2d::Polyline::circle({0, 0}, 5.0);
        hole.reverse();
        Scenario s{"pocket round an island",
                   [](double x, double y) {
                       const double d = std::hypot(x, y);
                       return d >= 16.0 || d <= 5.0;
                   },
                   box(-20, -20, 20, 20),
                   -20,
                   20,
                   -20,
                   20,
                   6.0,
                   0.25,
                   {}};
        s.footprint = geom2d::subtract(box(-30, -30, 30, 30),
                                       {{geom2d::Polyline::circle({0, 0}, 16.0), {hole}}}, {0.001});
        all.push_back(std::move(s));
    }
    // A five-pointed star boss: sharp convex tips and sharp inside corners.
    {
        std::vector<Vec2> star;
        for (int k = 0; k < 10; ++k) {
            const double a = kPi / 2 + k * kPi / 5;
            const double rr = k % 2 == 0 ? 14.0 : 6.0;
            star.emplace_back(rr * std::cos(a), rr * std::sin(a));
        }
        const geom2d::Regions fp = poly(star);
        all.push_back({"star boss (sharp corners)",
                       [fp](double x, double y) {
                           return std::any_of(fp.begin(), fp.end(), [&](const auto& r) {
                               return r.contains(Vec2(x, y), 1e-9);
                           });
                       },
                       box(-22, -22, 22, 22), -24, 24, -24, 24, 6.0, 0.25, fp});
    }
    // A boss that nearly fills the stock: narrow channels between it and the stock's sides.
    all.push_back({"boss filling the stock (thin bands)",
                   [](double x, double y) { return std::abs(x) <= 16.5 && std::abs(y) <= 10.0; },
                   box(-20, -14, 20, 14), -24, 24, -18, 18, 6.0, 0.4, box(-16.5, -10, 16.5, 10)});
    // A triangular pocket: acute inside corners.
    {
        const geom2d::Regions tri = poly({{-16, -12}, {16, -12}, {0, 16}});
        Scenario s{"triangular pocket (acute corners)",
                   [tri](double x, double y) {
                       return !std::any_of(tri.begin(), tri.end(), [&](const auto& r) {
                           return r.contains(Vec2(x, y), 1e-9);
                       });
                   },
                   box(-22, -18, 22, 22),
                   -22,
                   22,
                   -18,
                   22,
                   6.0,
                   0.25,
                   {}};
        s.footprint = geom2d::subtract(box(-40, -40, 40, 40), tri, {0.001});
        all.push_back(std::move(s));
    }
    // Two bosses with a narrow gap between them.
    // Two bosses with a channel 1.6 D wide between them (the tool's centre has a little over
    // half its radius to move across it).
    all.push_back({"two bosses, a 1.6 D gap",
                   [](double x, double y) {
                       return (std::abs(x + 10.8) <= 6.0 && std::abs(y) <= 9.0) ||
                              (std::abs(x - 10.8) <= 6.0 && std::abs(y) <= 9.0);
                   },
                   box(-24, -16, 24, 16), -26, 26, -18, 18, 6.0, 0.3,
                   geom2d::unite(box(-16.8, -9, -4.8, 9), box(4.8, -9, 16.8, 9), {0.001})});
    // The same at 1.3 D: the tool's centre has a millimetre to move across the channel; it is
    // taken in slices across it, within the limit.
    {
        Scenario s{"two bosses, a 1.3 D gap",
                   [](double x, double y) {
                       return (std::abs(x + 9.9) <= 6.0 && std::abs(y) <= 9.0) ||
                              (std::abs(x - 9.9) <= 6.0 && std::abs(y) <= 9.0);
                   },
                   box(-24, -16, 24, 16),
                   -26,
                   26,
                   -18,
                   18,
                   6.0,
                   0.3,
                   geom2d::unite(box(-15.9, -9, -3.9, 9), box(3.9, -9, 15.9, 9), {0.001})};
        all.push_back(std::move(s));
    }
    return all;
}

struct Run {
    toolpath::Toolpath tp;
    Metrics m;
};

void draw(const Scenario& s, const char* engine, const Run& r, const geom2d::Regions& material);

/// How a scenario is roughed: the operation's settings (its parameters' defaults unless given),
/// the limit the replay holds the cuts to (the stepover's unless given) and the name of its
/// picture.
struct Options {
    double maxStayDown = 20.0;
    bool fullRetract = false;
    std::function<void(ZLevelRoughParams&)> tweak;
    std::optional<double> limit;
    const char* tag = "constant";
};

Run runWith(const Scenario& s, const Options& o);

/// `maxStayDown`, `fullRetract`: the operation's (its parameters' defaults unless given).
Run run(const Scenario& s, double maxStayDown = 20.0, bool fullRetract = false) {
    Options o;
    o.maxStayDown = maxStayDown;
    o.fullRetract = fullRetract;
    return runWith(s, o);
}

Run runWith(const Scenario& s, const Options& o) {
    Harness h(tooling::makeFlatEndMill(1, s.toolDiameter, 25.0, 60.0));
    const double r = 0.5 * s.toolDiameter;
    ZLevelRoughParams p;
    p.stepDown = 5.0;
    p.stockToLeaveXY = 0.0;
    p.stockToLeaveZ = 0.0;
    p.flatAreaLevels = false;
    p.fineStepDown = 0.0;
    p.stepoverRatio = s.stepoverRatio;
    p.leadRadius = 1.27; // the parameter's default
    p.maxStayDown = o.maxStayDown;
    p.fullRetract = o.fullRetract;
    if (o.tweak) {
        o.tweak(p);
    }
    const int n = static_cast<int>(std::ceil(std::max(s.x1 - s.x0, s.y1 - s.y0) / 0.2));
    const auto part = heightMesh([&](double x, double y) { return s.inside(x, y) ? 10.0 : 0.0; },
                                 s.x0, s.x1, s.y0, s.y1, n, -1);
    const auto t0 = std::chrono::steady_clock::now();
    Run out;
    out.tp = zLevelRough(part, s.stock, 10.0, 0.0, p, h.context());
    const double seconds =
        std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count();
    // The material at the level (z = 5): the stock less the footprint grown by the mesh's
    // facet (0.2 mm cells: the drop cutter sees the footprint up to a cell wider).
    const geom2d::ClipOptions clip{0.001};
    const geom2d::Regions grownPart = geom2d::offset(s.footprint, 0.35, clip);
    const geom2d::Regions material = geom2d::subtract(s.stock, grownPart, clip);
    // Reachable: within the tool's radius (less the replay's cell) of a position clear of the
    // part.
    geom2d::Aabb2 ext;
    for (const auto& region : s.stock) {
        ext.extend(region.bounds());
    }
    const geom2d::Regions everywhere =
        box(ext.min.x() - 3 * r, ext.min.y() - 3 * r, ext.max.x() + 3 * r, ext.max.y() + 3 * r);
    const geom2d::Regions centres =
        geom2d::subtract(everywhere, geom2d::offset(grownPart, r + 0.25, clip), clip);
    const geom2d::Regions reach =
        geom2d::intersect(material, geom2d::offset(centres, r - 0.3, clip), clip);
    // The engagement is replayed on the material a tool can touch at all (centred clear of the
    // part as drawn): read on a ring outside the tool, material it can never touch (behind the
    // walls of an acute corner, the strategy's allowance zone) added up to 15° along walls.
    const geom2d::Regions touchable = geom2d::intersect(
        material,
        geom2d::offset(geom2d::subtract(everywhere, geom2d::offset(s.footprint, r, clip), clip), r,
                       clip),
        clip);
    const double ae = s.stepoverRatio * s.toolDiameter;
    out.m = replay(out.tp, 5.0, touchable, reach, ext, r, o.limit.value_or(engagementAngle(ae, r)));
    out.m.seconds = seconds;
    draw(s, o.tag, out, material);
    return out;
}

void draw(const Scenario& s, const char* engine, const Run& r, const geom2d::Regions& material) {
    const char* dir = std::getenv("OCAM_BENCH_SVG");
    if (dir == nullptr) {
        return;
    }
    std::string name = s.name + "_" + engine;
    for (char& c : name) {
        if (!std::isalnum(static_cast<unsigned char>(c))) {
            c = '_';
        }
    }
    std::ofstream f(std::string(dir) + "/" + name + ".svg");
    const double k = 20.0; // px per mm
    const double x0 = s.x0, y1 = s.y1;
    const auto X = [&](const Vec2& p) {
        return (p.x() - x0) * k;
    };
    const auto Y = [&](const Vec2& p) {
        return (y1 - p.y()) * k;
    };
    f << "<svg xmlns='http://www.w3.org/2000/svg' width='" << (s.x1 - s.x0) * k << "' height='"
      << (s.y1 - s.y0) * k << "'><rect width='100%' height='100%' fill='white'/>\n";
    for (const auto& region : material) {
        f << "<path fill='#e8e2d0' fill-rule='evenodd' stroke='#b0a890' stroke-width='1' d='";
        std::vector<const geom2d::Polyline*> loops{&region.outer};
        for (const auto& hole : region.holes) {
            loops.push_back(&hole);
        }
        for (const auto* loop : loops) {
            const auto pts = loop->discretize(0.01);
            for (std::size_t i = 0; i < pts.size(); ++i) {
                f << (i ? "L" : "M") << X(pts[i]) << ' ' << Y(pts[i]);
            }
            f << 'Z';
        }
        f << "'/>\n";
    }
    for (const Vec2& q : r.m.leftAt) {
        f << "<rect x='" << X(q) - 1 << "' y='" << Y(q) - 1
          << "' width='2' height='2' fill='black'/>";
    }
    for (const auto& [cls, pts] : r.m.paths) {
        const char* colour = cls == FeedClass::Cut      ? "#c0392b"
                             : cls == FeedClass::LeadIn ? "#27ae60"
                             : cls == FeedClass::Link   ? "#2980b9"
                                                        : "#8e44ad";
        f << "<polyline fill='none' stroke='" << colour << "' stroke-width='1' points='";
        for (const Vec2& q : pts) {
            f << X(q) << ',' << Y(q) << ' ';
        }
        f << "'/>\n";
    }
    for (const Vec2& q : r.m.overAt) {
        f << "<circle cx='" << X(q) << "' cy='" << Y(q) << "' r='3' fill='magenta'/>";
    }
    f << "</svg>\n";
}

void print(const Scenario& s, const char* engine, const Run& r, double limit) {
    std::printf("    worst at (%.2f, %.2f) %s\n", r.m.at.x(), r.m.at.y(), r.m.what.c_str());
    std::printf("%-36s %-9s max %5.1f° (limit %4.1f°) over %5.1f mm  near %3.0f%%  idle %6.1f mm "
                "(links %5.1f)  lifts %3d  left %6.2f mm²  est %6.1f s  gen %5.1f s\n",
                s.name.c_str(), engine, radToDeg(r.m.largest), radToDeg(limit), r.m.overLength,
                r.m.cutLength > 0 ? 100.0 * r.m.nearTarget / r.m.cutLength : 0.0, r.m.idle,
                r.m.links, r.m.lifts, r.m.reachLeft, r.m.time, r.m.seconds);
    std::fflush(stdout);
}

} // namespace

TEST_CASE("constant-engagement clearing: never over the limit, nothing left within reach",
          "[strategies][clearing][engagement]") {
    for (const Scenario& s : scenarios()) {
        DYNAMIC_SECTION(s.name) {
            const Run r = run(s);
            const double limit =
                engagementAngle(s.stepoverRatio * s.toolDiameter, 0.5 * s.toolDiameter);
            print(s, "constant", r, limit);
            INFO("warnings: " << (r.tp.warnings.empty() ? "" : r.tp.warnings.front()));
            INFO("largest at " << r.m.at.transpose());
            // The replay's grid (0.05 mm) and the strategy's differ: a sample can read a degree
            // or two more than the strategy measured.
            CHECK(r.m.largest <= limit + degToRad(3.0));
            CHECK(r.m.overLength < 1.0);
            CHECK(r.m.reachLeft < 2.0);
        }
    }
}

TEST_CASE("constant-engagement clearing: the user's stay-down distance and retract type",
          "[strategies][clearing][engagement][links]") {
    // A way at depth to the next cut is taken up to the operation's maximum stay-down distance;
    // a longer one lifts. With a full retract every lift goes over the retract height. The cuts
    // are held to the limit either way.
    const std::vector<Scenario> all = scenarios();
    const auto it = std::find_if(all.begin(), all.end(), [](const Scenario& s) {
        return s.name.find("star") != std::string::npos;
    });
    REQUIRE(it != all.end());
    const Scenario& s = *it;
    const double limit = engagementAngle(s.stepoverRatio * s.toolDiameter, 0.5 * s.toolDiameter);
    const Run shortLinks = run(s, 3.0);
    const Run longLinks = run(s, 60.0);
    const Run full = run(s, 3.0, true);
    print(s, "short", shortLinks, limit);
    print(s, "long", longLinks, limit);
    print(s, "full", full, limit);
    CHECK(shortLinks.m.lifts > longLinks.m.lifts);
    CHECK(shortLinks.m.links < longLinks.m.links);
    for (const Run* r : {&shortLinks, &longLinks, &full}) {
        CHECK(r->m.largest <= limit + degToRad(3.0));
        CHECK(r->m.overLength < 1.0);
        CHECK(r->m.reachLeft < 2.0);
    }
    // Every way at depth from one cut to the next (links after a cut, not the feed over from
    // where a lifted tool came down beside an entry) is at most the limit long. A link of a step
    // or two from where a cut ended (0.6 mm with this tool) continues it.
    const auto longestStayDown = [](const toolpath::Toolpath& tp) {
        // In XY (the links are at depth), arcs along their sweep.
        const auto length = [](const Vec3& from, const toolpath::Move& m) {
            const Vec2 a = from.head<2>();
            const Vec2 b = m.end.head<2>();
            if (!m.isArc()) {
                return (b - a).norm();
            }
            const Vec2 c = m.center.head<2>();
            double sweep =
                std::atan2((b - c).y(), (b - c).x()) - std::atan2((a - c).y(), (a - c).x());
            if (m.kind == MoveKind::ArcCCW && sweep < 0.0) {
                sweep += 2.0 * std::numbers::pi;
            } else if (m.kind == MoveKind::ArcCW && sweep > 0.0) {
                sweep -= 2.0 * std::numbers::pi;
            }
            return std::abs(sweep) * (a - c).norm();
        };
        double longest = 0.0;
        double run = 0.0;
        bool afterCut = false;
        Vec3 from = tp.start;
        for (const toolpath::Move& m : tp.moves) {
            if (m.kind != MoveKind::Rapid && m.feedClass == FeedClass::Link) {
                run += afterCut ? length(from, m) : 0.0;
            } else {
                longest = std::max(longest, run);
                run = 0.0;
                afterCut = m.kind != MoveKind::Rapid && m.feedClass != FeedClass::Plunge;
            }
            from = m.end;
        }
        return std::max(longest, run);
    };
    CHECK(longestStayDown(shortLinks.tp) <= 3.0 + 1e-6);
    CHECK(longestStayDown(longLinks.tp) > 3.0);
    CHECK(longestStayDown(longLinks.tp) <= 60.0 + 1e-6);
    // The lowest a lift goes: over each run of rapids that leaves a feed and moves across, the
    // highest point. With a full retract, over the operation's retract height (the top at 10
    // plus the feed clearance: over the harness's retract height); with the minimum, some lifts
    // go lower (the bottom level's hops at the approach height, or just off the floor).
    const auto lowestLift = [](const toolpath::Toolpath& tp) {
        double lowest = std::numeric_limits<double>::infinity();
        Vec3 from = tp.start;
        std::optional<Vec3> runFrom;
        double top = 0.0;
        for (const toolpath::Move& m : tp.moves) {
            if (m.kind == MoveKind::Rapid) {
                if (!runFrom) {
                    runFrom = from;
                    top = from.z();
                }
                top = std::max(top, m.end.z());
            } else {
                if (runFrom && (m.end - *runFrom).head<2>().norm() > 1e-6) {
                    lowest = std::min(lowest, top);
                }
                runFrom.reset();
            }
            from = m.end;
        }
        return lowest;
    };
    const double retract =
        10.0 + Harness(tooling::makeFlatEndMill(1, 6.0, 25.0, 60.0)).heights.feedClearance;
    CHECK(lowestLift(full.tp) >= retract - 1e-6);
    CHECK(lowestLift(shortLinks.tp) < retract - 1e-6);
}

const Scenario& scenario(const std::vector<Scenario>& all, std::string_view name) {
    const auto it = std::find_if(all.begin(), all.end(), [&](const Scenario& s) {
        return s.name.find(name) != std::string::npos;
    });
    REQUIRE(it != all.end());
    return *it;
}

/// The tightest turn the tool's centre takes at the level (z = 5) where it feeds: on each arc
/// its radius, at each corner between two moves (lines or arcs) of lengths a and b turning by
/// an angle t, (a + b) / 2t (a step of a trace turning by its step over R reads R). `where`:
/// the corner's or the arc's end.
double tightestTurn(const toolpath::Toolpath& tp, Vec2& where) {
    double tightest = std::numeric_limits<double>::infinity();
    struct Piece {
        Vec2 start;
        Vec2 end;
        Vec2 startDir; ///< Tangent at the start.
        Vec2 endDir;   ///< Tangent at the end.
        double length;
    };
    std::optional<Piece> last;
    std::optional<std::pair<Vec2, double>> helix; // centre, radius
    Vec3 from = tp.start;
    for (const toolpath::Move& m : tp.moves) {
        const bool atLevel = std::abs(from.z() - 5.0) < 1e-9 && std::abs(m.end.z() - 5.0) < 1e-9;
        const Vec2 a = from.head<2>();
        const Vec2 b = m.end.head<2>();
        from = m.end;
        // (Not the helix and its last lap at the depth: they have their own radius.)
        if (m.feedClass == toolpath::FeedClass::Ramp && m.isArc()) {
            helix = {m.center.head<2>(), (a - m.center.head<2>()).norm()};
        }
        const bool lap = m.isArc() && helix && (m.center.head<2>() - helix->first).norm() < 1e-9 &&
                         std::abs((a - helix->first).norm() - helix->second) < 1e-9;
        if (!atLevel || m.kind == MoveKind::Rapid || m.feedClass == toolpath::FeedClass::Ramp ||
            lap || (b - a).norm() < 1e-9) {
            last.reset();
            continue;
        }
        Piece p{a, b, (b - a).normalized(), (b - a).normalized(), (b - a).norm()};
        if (m.isArc()) {
            const Vec2 c = m.center.head<2>();
            const double rho = (a - c).norm();
            const double s = m.kind == MoveKind::ArcCCW ? 1.0 : -1.0;
            const Vec2 ra = (a - c) / rho;
            const Vec2 rb = (b - c) / rho;
            p.startDir = s * Vec2(-ra.y(), ra.x());
            p.endDir = s * Vec2(-rb.y(), rb.x());
            if (rho < tightest) {
                tightest = rho;
                where = b;
            }
        }
        if (last && (last->end - p.start).norm() < 1e-6) {
            const double turn = std::acos(std::clamp(last->endDir.dot(p.startDir), -1.0, 1.0));
            if (turn > 1e-6) {
                const double radius =
                    0.5 * (std::min(last->length, 1.0) + std::min(p.length, 1.0)) / turn;
                if (radius < tightest) {
                    tightest = radius;
                    where = p.start;
                }
            }
        }
        last = p;
    }
    return tightest;
}

TEST_CASE("constant-engagement clearing: the user's smallest path radius",
          "[strategies][clearing][engagement]") {
    // Under a smallest path radius (#332) the tool's centre turns no tighter anywhere at depth:
    // the cuts, the pass along the walls, the leads and the links. The cuts stay within the
    // limit; what the wider turns leave in the corners is left. Up to the largest it may be, half
    // the tool radius, closed areas clear too.
    const std::vector<Scenario> all = scenarios();
    for (const char* name : {"L boss", "star boss", "square pocket", "pocket round an island"}) {
        const Scenario& s = scenario(all, name);
        const double limit =
            engagementAngle(s.stepoverRatio * s.toolDiameter, 0.5 * s.toolDiameter);
        DYNAMIC_SECTION(name) {
            Vec2 where = Vec2::Zero();
            const double today = tightestTurn(run(s).tp, where);
            for (const double radius : {1.0, 0.25 * s.toolDiameter}) {
                Options o;
                o.tweak = [&](ZLevelRoughParams& p) {
                    p.minPathRadius = radius;
                };
                o.tag = radius < 1.2 ? "radius1" : "radius_half";
                const Run r = runWith(s, o);
                print(s, o.tag, r, limit);
                const double tightest = tightestTurn(r.tp, where);
                INFO("today " << today << ", under " << radius << ": " << tightest << " at "
                              << where.transpose());
                // (The arcs are fitted to points: a few hundredths under.)
                CHECK(tightest >= 0.97 * radius);
                CHECK(r.m.largest <= limit + degToRad(3.0));
                CHECK(r.m.overLength < 1.0);
                // The area is cleared: only the corners the radius rounds are left.
                CHECK(r.m.reachLeft < 50.0);
            }
        }
    }
}

/// The cutting moves at the level (z = 5), as the toolpath has them.
std::size_t cutsAtLevel(const toolpath::Toolpath& tp) {
    return static_cast<std::size_t>(
        std::count_if(tp.moves.begin(), tp.moves.end(), [](const toolpath::Move& m) {
            return m.kind != MoveKind::Rapid && m.feedClass == FeedClass::Cut &&
                   std::abs(m.end.z() - 5.0) < 1e-9;
        }));
}

bool sameMoves(const toolpath::Toolpath& a, const toolpath::Toolpath& b) {
    if (a.moves.size() != b.moves.size()) {
        return false;
    }
    for (std::size_t i = 0; i < a.moves.size(); ++i) {
        if (a.moves[i].kind != b.moves[i].kind || a.moves[i].end != b.moves[i].end ||
            a.moves[i].feedClass != b.moves[i].feedClass) {
            return false;
        }
    }
    return true;
}

TEST_CASE("3D roughing refuses a smallest path radius over half the tool radius",
          "[strategies][clearing][engagement]") {
    // Above it a trace cannot spiral out of the helix into a closed area (#332). Refused, naming
    // the value and the limit, never cut down to it (ADR-0004).
    const tooling::Tool mill = tooling::makeFlatEndMill(1, 6.0, 25.0, 60.0);
    tooling::CuttingPreset preset = tooling::defaultPreset(mill);
    preset.axialDepth = 2.0;
    CHECK(zLevelRoughParams(Json{{"min_path_radius", 1.5}}, mill, &preset).minPathRadius == 1.5);
    CHECK_THROWS_WITH(zLevelRoughParams(Json{{"min_path_radius", 1.6}}, mill, &preset),
                      ContainsSubstring("Smallest path radius is 1.6 mm") &&
                          ContainsSubstring("1.5 mm or less"));
}

TEST_CASE("constant-engagement clearing: the operation's defaults are today's limits",
          "[strategies][clearing][engagement]") {
    // Set to the values they had before they were settings (#333, #335, #336, #334), the
    // operation's settings cut exactly as when they are left unset.
    const std::vector<Scenario> all = scenarios();
    for (const char* name : {"L boss", "square pocket"}) {
        const Scenario& s = scenario(all, name);
        const double r = 0.5 * s.toolDiameter;
        Options o;
        o.tweak = [&](ZLevelRoughParams& p) {
            p.minHelixRadius = 0.3 * r;
            p.minPieceArea = 0.3;
            p.wallPass = true;
            p.maxEngagement = engagementAngle(s.stepoverRatio * s.toolDiameter, r);
        };
        CHECK(sameMoves(run(s).tp, runWith(s, o).tp));
    }
    // And the operation's parameters left unset read as those values.
    const tooling::Tool mill = tooling::makeFlatEndMill(1, 6.0, 25.0, 60.0);
    tooling::CuttingPreset preset = tooling::defaultPreset(mill);
    preset.axialDepth = 2.0;
    const ZLevelRoughParams unset = zLevelRoughParams(Json::object(), mill, &preset);
    REQUIRE(unset.minHelixRadius.has_value());
    CHECK(*unset.minHelixRadius == 0.3 * 3.0);
    CHECK(unset.minPieceArea == 0.3);
    CHECK(unset.wallPass);
    CHECK_FALSE(unset.maxEngagement.has_value());
    const ZLevelRoughParams set = zLevelRoughParams(Json{{"min_helix_radius", 2.0},
                                                         {"min_piece_area", 5.0},
                                                         {"wall_pass", false},
                                                         {"max_engagement", 40.0}},
                                                    mill, &preset);
    CHECK(*set.minHelixRadius == 2.0);
    CHECK(set.minPieceArea == 5.0);
    CHECK_FALSE(set.wallPass);
    // The engagement limit is a width (#440): an angle given alone is its width on the tool.
    CHECK_FALSE(set.maxEngagement.has_value());
    CHECK(std::abs(set.stepoverRatio * 6.0 - 3.0 * (1.0 - std::cos(degToRad(40.0)))) < 1e-12);
    // The Load limit is the stepover; unset, the preset's radial depth is.
    const ZLevelRoughParams load = zLevelRoughParams(Json{{"load_limit", 1.5}}, mill, &preset);
    CHECK(std::abs(load.stepoverRatio * 6.0 - 1.5) < 1e-12);
    CHECK(std::abs(unset.stepoverRatio * 6.0 - preset.radialDepth) < 1e-12);
    CHECK(std::abs(engagementAngle(loadLimitOf(degToRad(40.0), mill), 3.0) - degToRad(40.0)) <
          1e-12);
    CHECK_THROWS(zLevelRoughParams(Json{{"load_limit", 6.5}}, mill, &preset)); // over D
}

TEST_CASE("constant-engagement clearing: the user's largest engagement angle",
          "[strategies][clearing][engagement]") {
    // A set angle replaces the one the stepover gives (#336): the cuts are held to it, under the
    // stepover's (60° at a quarter of the diameter), and all the material within reach is taken.
    const std::vector<Scenario> all = scenarios();
    for (const char* name : {"L boss", "star boss", "square pocket"}) {
        const Scenario& s = scenario(all, name);
        const double limit = degToRad(40.0);
        Options o;
        o.tweak = [&](ZLevelRoughParams& p) {
            p.maxEngagement = limit;
        };
        o.limit = limit;
        o.tag = "engagement40";
        const Run r = runWith(s, o);
        print(s, "40 deg", r, limit);
        CHECK(r.m.largest <= limit + degToRad(3.0));
        CHECK(r.m.overLength < 1.0);
        CHECK(r.m.reachLeft < 2.0);
    }
}

TEST_CASE("constant-engagement clearing: the pass along the walls off",
          "[strategies][clearing][engagement]") {
    // Off (#334): no last pass along the walls; what the traces left on them is reported as
    // left material.
    const std::vector<Scenario> all = scenarios();
    const Scenario& s = scenario(all, "square pocket");
    const Run on = run(s);
    Options o;
    o.tweak = [](ZLevelRoughParams& p) {
        p.wallPass = false;
    };
    o.tag = "nowallpass";
    const Run off = runWith(s, o);
    const double limit = engagementAngle(s.stepoverRatio * s.toolDiameter, 0.5 * s.toolDiameter);
    print(s, "no walls", off, limit);
    CHECK(off.m.largest <= limit + degToRad(3.0));
    CHECK(cutsAtLevel(off.tp) < cutsAtLevel(on.tp));
    const auto leftWarning = [](const toolpath::Toolpath& tp) {
        return std::any_of(tp.warnings.begin(), tp.warnings.end(), [](const std::string& w) {
            return w.find("was left") != std::string::npos;
        });
    };
    CHECK_FALSE(leftWarning(on.tp));
    CHECK(leftWarning(off.tp));
}

TEST_CASE("constant-engagement clearing: the smallest piece and the smallest helix",
          "[strategies][clearing][engagement]") {
    const std::vector<Scenario> all = scenarios();
    const Scenario& s = scenario(all, "square pocket");
    REQUIRE(cutsAtLevel(run(s).tp) > 0);
    // Pieces smaller than the user's smallest are not entered (#335): with it over the
    // pocket's area, nothing is.
    Options large;
    large.tweak = [](ZLevelRoughParams& p) {
        p.minPieceArea = 1000.0;
    };
    CHECK(cutsAtLevel(runWith(s, large).tp) == 0);
    // A helix that would have to shrink under the user's smallest helix radius is not made
    // (#333): the 2.4 mm helix fits the pocket, under a smallest of 2.5 mm the area is left.
    Options helix;
    helix.tweak = [](ZLevelRoughParams& p) {
        p.minHelixRadius = 2.5;
    };
    CHECK(cutsAtLevel(runWith(s, helix).tp) == 0);
    helix.tweak = [](ZLevelRoughParams& p) {
        p.minHelixRadius = 2.3;
    };
    CHECK(cutsAtLevel(runWith(s, helix).tp) > 0);
}

TEST_CASE("constant-engagement clearing: a set engagement angle keeps off the posts",
          "[strategies][clearing][engagement]") {
    // A pocket with two round posts (#370): at 40° the passes cut most of one post away. Whatever
    // the angle, no feed move below the posts' tops comes closer to a post's axis than its radius
    // plus the tool's plus the stock to leave (less the mesh's facets).
    const double toolDiameter = 12.7;
    const double r = 0.5 * toolDiameter;
    const double stock = 0.5;
    const double post = 6.0;
    const std::vector<Vec2> posts{{-16.0, 0.0}, {16.0, 0.0}};
    const auto inside = [&](double x, double y) {
        if (std::abs(x) > 35.0 || std::abs(y) > 22.0) {
            return true; // the pocket's walls
        }
        return std::any_of(posts.begin(), posts.end(),
                           [&](const Vec2& c) { return (Vec2(x, y) - c).norm() <= post; });
    };
    const auto part = heightMesh([&](double x, double y) { return inside(x, y) ? 10.0 : 0.0; },
                                 -45.0, 45.0, -45.0, 45.0, 450, -1.0);
    const geom2d::Regions stockArea = box(-40, -27, 40, 27);
    const auto closest = [&](const toolpath::Toolpath& tp) {
        double nearest = std::numeric_limits<double>::infinity();
        for (const auto& run : toolpath::sampleRuns(tp, 0.01)) {
            if (run.feedClass == FeedClass::Rapid) {
                continue;
            }
            for (std::size_t i = 1; i < run.points.size(); ++i) {
                const Vec3& a = run.points[i - 1];
                const Vec3& b = run.points[i];
                if (std::min(a.z(), b.z()) >= 10.0 - 1e-6) {
                    continue;
                }
                const Vec2 p = a.head<2>();
                const Vec2 d = b.head<2>() - p;
                for (const Vec2& c : posts) {
                    const double t = d.squaredNorm() > 1e-18
                                         ? std::clamp((c - p).dot(d) / d.squaredNorm(), 0.0, 1.0)
                                         : 0.0;
                    nearest = std::min(nearest, (p + t * d - c).norm());
                }
            }
        }
        return nearest;
    };
    for (const double degrees : {0.0, 20.0, 40.0, 90.0}) {
        Harness h(tooling::makeFlatEndMill(1, toolDiameter, 25.0, 60.0));
        ZLevelRoughParams p;
        p.stepDown = 5.0;
        p.stockToLeaveXY = stock;
        p.stockToLeaveZ = 0.0;
        p.flatAreaLevels = false;
        p.fineStepDown = 0.0;
        p.stepoverRatio = 0.5;
        p.leadRadius = 1.27;
        p.maxStayDown = 20.0;
        if (degrees > 0.0) {
            p.maxEngagement = degToRad(degrees);
        }
        const toolpath::Toolpath tp = zLevelRough(part, stockArea, 10.0, 0.0, p, h.context());
        INFO("largest engagement angle " << degrees << "°");
        CHECK(cutsAtLevel(tp) > 0);
        CHECK(closest(tp) >= post + r + stock - 0.2);
    }
}

TEST_CASE("constant-engagement clearing: the direction Both",
          "[strategies][clearing][engagement]") {
    // Each trace on its side, changing side to save a lift (DL-0127): held to the limit as one
    // side is, nothing left within reach, and over the scenarios less time and fewer lifts than
    // climbing alone. (One scenario can come out a little either way: a trace taken on the other
    // side changes the material the next ones meet.)
    double climbTime = 0.0;
    double bothTime = 0.0;
    int climbLifts = 0;
    int bothLifts = 0;
    for (const Scenario& s : scenarios()) {
        INFO(s.name);
        const double limit =
            engagementAngle(s.stepoverRatio * s.toolDiameter, 0.5 * s.toolDiameter);
        const Run climb = run(s);
        Options o;
        o.tweak = [](ZLevelRoughParams& p) {
            p.direction = CutDirection::Both;
        };
        o.tag = "both";
        const Run both = runWith(s, o);
        print(s, "climb", climb, limit);
        print(s, "both", both, limit);
        INFO("warnings: " << (both.tp.warnings.empty() ? "" : both.tp.warnings.front()));
        INFO("largest at " << both.m.at.transpose());
        CHECK(both.m.largest <= limit + degToRad(3.0));
        CHECK(both.m.overLength < 1.0);
        CHECK(both.m.reachLeft < 2.0);
        climbTime += climb.m.time;
        bothTime += both.m.time;
        climbLifts += climb.m.lifts;
        bothLifts += both.m.lifts;
        // Beside the side of the stock, the traces end in the air: turning there instead of
        // lifting back to the start of the next took 28 lifts to 4.
        if (s.name.find("near the side") != std::string::npos) {
            CHECK(both.m.lifts < climb.m.lifts / 2);
        }
    }
    std::printf("over the scenarios: climb %.1f s, %d lifts; both %.1f s, %d lifts\n", climbTime,
                climbLifts, bothTime, bothLifts);
    // Over the scenarios the two take about the same time (within 0.3% either way, by platform:
    // the cuts are the same, Both turns where Climb lifts), with far fewer lifts.
    CHECK(bothTime < climbTime * 1.01);
    CHECK(bothLifts < climbLifts);
}

TEST_CASE("constant-engagement clearing: the direction Both under a smallest path radius",
          "[strategies][clearing][engagement]") {
    // Both changes a trace's side; under a smallest path radius (#332) the start it takes is
    // checked and reached on that side's own entry, and nothing turns tighter than R (#337).
    const std::vector<Scenario> all = scenarios();
    for (const char* name : {"L boss", "star boss", "square pocket", "pocket round an island"}) {
        const Scenario& s = scenario(all, name);
        const double limit =
            engagementAngle(s.stepoverRatio * s.toolDiameter, 0.5 * s.toolDiameter);
        DYNAMIC_SECTION(name) {
            const double radius = 1.0;
            Options o;
            o.tweak = [&](ZLevelRoughParams& p) {
                p.direction = CutDirection::Both;
                p.minPathRadius = radius;
            };
            o.tag = "both_radius1";
            const Run r = runWith(s, o);
            print(s, o.tag, r, limit);
            Vec2 where = Vec2::Zero();
            const double tightest = tightestTurn(r.tp, where);
            INFO("tightest " << tightest << " at " << where.transpose());
            // (The arcs are fitted to points: a few hundredths under.)
            CHECK(tightest >= 0.97 * radius);
            CHECK(r.m.largest <= limit + degToRad(3.0));
            CHECK(r.m.overLength < 1.0);
            CHECK(r.m.reachLeft < 50.0);
        }
    }
}

TEST_CASE("constant-engagement clearing: a failed start is tried again once a cut changes the "
          "material near it",
          "[strategies][clearing][retry]") {
    // A start whose trace took nothing (#381): blocked on its side, freed once a later cut takes
    // some of the material within two tool radii of it.
    const double r = 3.0;
    const double cell = 0.1;
    CellGrid grid(geom2d::Aabb2{Vec2(-5.0, -5.0), Vec2(45.0, 25.0)}, cell);
    grid.fill(box(0.0, 0.0, 40.0, 20.0), true, 0.001);
    FailedStarts failed(2.0 * r, r);
    const Vec2 start(10.0, 10.0);
    failed.add(start, true, grid);
    CHECK(failed.blocked(start, true, 0.75));
    CHECK(failed.blocked(start + Vec2(0.5, 0.0), true, 0.75));
    // Under Both, the other side's start there is not.
    CHECK_FALSE(failed.blocked(start, false, 0.75));
    // A neighbouring trace cuts within the tool's radius of the start's material.
    const std::vector<Vec2> trace{{2.0, 15.5}, {6.0, 15.5}, {10.0, 15.5}, {14.0, 15.5}};
    for (const Vec2& q : trace) {
        for (double u = 0.0; u <= 1.0; u += 0.05) {
            grid.clearDisk(q + Vec2(4.0 * u, 0.0), r);
        }
    }
    CHECK(failed.update({trace}, grid) == 1);
    CHECK_FALSE(failed.blocked(start, true, 0.75));
    CHECK(failed.size() == 0);
}

TEST_CASE("constant-engagement clearing: a failed start is not tried again while the material "
          "near it stands",
          "[strategies][clearing][retry]") {
    const double r = 3.0;
    const double cell = 0.1;
    CellGrid grid(geom2d::Aabb2{Vec2(-5.0, -5.0), Vec2(65.0, 25.0)}, cell);
    grid.fill(box(0.0, 0.0, 60.0, 20.0), true, 0.001);
    FailedStarts failed(2.0 * r, r);
    const Vec2 start(10.0, 10.0);
    failed.add(start, true, grid);
    // A cut far from it: the material near it is as it was.
    const std::vector<Vec2> far{{40.0, 10.0}, {55.0, 10.0}};
    for (double x = 40.0; x <= 55.0; x += 0.1) {
        grid.clearDisk(Vec2(x, 10.0), r);
    }
    // A path past it that took nothing there, round after round: never freed, so never tried
    // again.
    const std::vector<Vec2> through{{4.0, 10.0}, {16.0, 10.0}};
    for (int round = 0; round < 1000; ++round) {
        REQUIRE(failed.update({far, through}, grid) == 0);
    }
    CHECK(failed.blocked(start, true, 0.75));
    // Freed after a change, it fails again on what is left there: blocked again until the next.
    const std::vector<Vec2> near{{5.0, 6.0}, {5.0, 7.0}};
    grid.clearDisk(Vec2(5.0, 6.0), r);
    CHECK(failed.update({near}, grid) == 1);
    failed.add(start, true, grid);
    CHECK(failed.update({near}, grid) == 0);
    CHECK(failed.blocked(start, true, 0.75));
}

TEST_CASE("constant-engagement clearing: conventional",
          "[strategies][clearing][engagement][retry]") {
    // Conventional milling, held to the limit as climbing is, with nothing left within reach.
    const std::vector<Scenario> all = scenarios();
    for (const char* name : {"L boss", "star boss", "square pocket", "pocket round an island"}) {
        const Scenario& s = scenario(all, name);
        const double limit =
            engagementAngle(s.stepoverRatio * s.toolDiameter, 0.5 * s.toolDiameter);
        DYNAMIC_SECTION(name) {
            Options o;
            o.tweak = [](ZLevelRoughParams& p) {
                p.direction = CutDirection::Conventional;
            };
            o.tag = "conventional";
            const Run r = runWith(s, o);
            print(s, o.tag, r, limit);
            INFO("largest at " << r.m.at.transpose());
            CHECK(r.m.largest <= limit + degToRad(3.0));
            CHECK(r.m.overLength < 1.0);
            CHECK(r.m.reachLeft < 2.0);
        }
    }
}

TEST_CASE("clearing benchmark", "[.benchmark]") {
    for (const Scenario& s : scenarios()) {
        const double limit =
            engagementAngle(s.stepoverRatio * s.toolDiameter, 0.5 * s.toolDiameter);
        print(s, "constant", run(s), limit);
    }
}
