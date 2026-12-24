// SPDX-FileCopyrightText: OxCAM contributors
// SPDX-License-Identifier: GPL-3.0-or-later
//
// 3D finishing on drop-cutter: parallel (raster) lines and waterline contours. Stock to leave
// uses an offset tool (radius and corner radius grown by the allowance, tip lowered by it), so
// the real tool stays the allowance away from the part. See docs/design-log/0017; the leads on
// to and off the passes, docs/design-log/0094.

#include "ocam/strategies/Surface.hpp"

#include "Internal.hpp"
#include "Leads.hpp"

#include <ocam/geom2d/Clip.hpp>
#include <ocam/geom2d/PathOps.hpp>

#include <tbb/blocked_range.h>
#include <tbb/parallel_for.h>

#include <algorithm>
#include <cmath>
#include <optional>
#include <string_view>

namespace ocam::strategies {
namespace {

using toolpath::FeedClass;

/// The air side of a constant-Z loop travelling along `t`: the part is on the right of a climb
/// pass, on the left of a conventional one.
Vec2 airSide(const Vec2& t, CutDirection direction) {
    const Vec2 left(-t.y(), t.x());
    return direction == CutDirection::Climb ? left : Vec2(-left);
}

/// A constant-Z loop's lead ends at height z: where it starts, and where it ends (closed: back at
/// the start, along its last segment).
detail::LeadEnd loopStart(const geom2d::Polyline& path, double z, CutDirection direction) {
    const Vec2 s = path.vertices().front().p;
    const Vec2 t = detail::startTangentOf(path);
    return {Vec3(s.x(), s.y(), z), t, airSide(t, direction)};
}
detail::LeadEnd loopEnd(const geom2d::Polyline& path, double z, CutDirection direction) {
    const Vec2 e = path.isClosed() ? path.vertices().front().p : path.vertices().back().p;
    const Vec2 t = detail::endTangent(path);
    return {Vec3(e.x(), e.y(), z), t, airSide(t, direction)};
}

std::vector<Vec3> simplify(const std::vector<Vec3>& pts, double tol) {
    return detail::simplify3d(pts, tol);
}

double scallopStepover(const Cutter& c, double h) {
    const double R = c.radius();
    double s = 1.8 * R;
    if (c.kind() == Cutter::Kind::Torus && c.cornerRadius() > 0.0 && h > 0.0) {
        const double rc = c.cornerRadius();
        const double hh = std::min(h, rc);
        s = std::min(s, 2.0 * (R - rc) + 2.0 * std::sqrt(2.0 * rc * hh - hh * hh));
    }
    return std::max(s, 1e-3);
}

/// Passes that go on while the rounded end of the tool touches the part, and end where only its
/// straight side would: at a vertical wall (DL-0138). Thread-safe.
class RoundedEndPasses {
public:
    using Run = std::vector<Vec3>;

    RoundedEndPasses(const DropCutter& cutter, const detail::ContactKeeper& contact,
                     const detail::BoundaryKeeper& boundary, const ParallelParams& params,
                     const Context& ctx, double floorZ, double stepover, double step,
                     double tolerance, double retract)
        : dc_(cutter), contact_(contact), boundary_(boundary), p_(params), ctx_(ctx),
          floorZ_(floorZ), stepover_(stepover), step_(step), tol_(tolerance), retract_(retract) {}

    /// The tip height as the part, the shank and the holder allow it; off the part, below its
    /// lowest point.
    double height(const Vec2& xy) const {
        const double z = surface(xy);
        return p_.lowest ? std::max(z, p_.lowest(Vec3(xy.x(), xy.y(), z))) : z;
    }

    /// The runs of a line whose stretches inside the boundary are `inside`, one after the other,
    /// going on over what is finished already between two of them where that is quick enough.
    std::vector<Run> line(const std::vector<std::pair<Vec2, Vec2>>& inside) const {
        std::vector<Run> out;
        for (const auto& [from, to] : inside) {
            for (const Run& piece : follow(from, to).pieces) {
                for (Run& run : finished(piece)) {
                    if ((run.back() - run.front()).norm() < kShortestRun) {
                        continue;
                    }
                    if (out.empty() || !join(out.back(), run)) {
                        out.push_back(std::move(run));
                    }
                }
            }
        }
        return out;
    }

    /// The way from the end of a run to the start of the next one, whose direction is `along`:
    /// over the surface, or where that would climb a wall the two end beside, at their own
    /// height with the side of the tool following the wall. Without `from`; empty: neither.
    Run stepAcross(const Vec3& from, const Vec3& to, const Vec2& along) const {
        const Followed direct = follow(from.head<2>(), to.head<2>());
        Run plain;
        if (direct.whole && direct.pieces.size() == 1) {
            const Run& over = direct.pieces.front();
            plain.assign(over.begin() + 1, over.end());
            double top = from.z();
            for (const Vec3& q : over) {
                top = std::max(top, q.z());
            }
            if (top <= std::max(from.z(), to.z()) + kLinkClear) {
                return plain;
            }
        }
        const double gap = (to - from).norm();
        const bool downWall =
            std::abs(to.z() - from.z()) > 3.0 * (to - from).head<2>().norm() + 0.05;
        if (along.norm() < 0.5 || downWall || gap > 20.0 * stepover_) {
            return plain;
        }
        const int n = std::max(2, static_cast<int>(std::ceil(gap / std::min(0.05, step_))));
        Run beside{from};
        for (int t = 1; t < n; ++t) {
            const std::optional<Vec3> q = pushedOff(from + (to - from) * (double(t) / n), along);
            if (!q) {
                return plain;
            }
            beside.push_back(*q);
        }
        beside.push_back(to);
        for (std::size_t i = 1; i < beside.size(); ++i) {
            const Vec3 m = 0.5 * (beside[i - 1] + beside[i]);
            if (height(m.head<2>()) > m.z() + kLinkClear) {
                return plain;
            }
        }
        beside.erase(beside.begin());
        return beside;
    }

    /// Whether staying down along `link` from `a` to `c` takes no more than twice as long as
    /// going up, over and down.
    bool quickEnough(const Vec3& a, const Run& link, const Vec3& c) const {
        double length = 0.0;
        Vec3 at = a;
        for (const Vec3& q : link) {
            length += (q - at).norm();
            at = q;
        }
        const double over = (retract_ - a.z() + (c - a).head<2>().norm()) / ctx_.rapidRate +
                            (retract_ - c.z()) / ctx_.feeds.plunge;
        return length / ctx_.feeds.cut <= 2.0 * over;
    }

private:
    /// The surface along a segment, in the pieces the rounded end touches; whole: all of it.
    struct Followed {
        std::vector<Run> pieces;
        bool whole = true;
    };

    static constexpr double kWallSlope = 572.96; ///< 1 / tan(0.1 degree): a vertical wall.
    static constexpr double kWallHeight = 0.06;  ///< A lower step does not end a pass [mm].
    static constexpr double kFinest = 1e-4;      ///< Closest samples along a pass [mm].
    static constexpr double kShortestRun = 0.02; ///< [mm]
    static constexpr double kLinkClear = 0.02;   ///< How far a link may rise unnoticed [mm].

    double surface(const Vec2& xy) const {
        // From below the part's lowest point, so that a surface at that height still counts.
        const double under = std::max(0.0, -p_.stockToLeave);
        const double z = dc_.drop(xy, floorZ_ - 1.0 - under - p_.stockToLeave) + p_.stockToLeave;
        // Cutting below the surface (a negative allowance) stops at the part's lowest point.
        return under > 0.0 && z > floorZ_ - under - 1e-6 ? std::max(z, floorZ_) : z;
    }

    Vec3 at(const Vec2& xy) const { return {xy.x(), xy.y(), height(xy)}; }

    Followed follow(const Vec2& from, const Vec2& to) const {
        Followed out;
        Run run;
        const auto end = [&] {
            out.whole = false;
            if (run.size() > 1) {
                out.pieces.push_back(run);
            }
            run.clear();
        };
        const auto add = [&](const Vec3& q) {
            if (q.z() > floorZ_ - 1e-6) {
                run.push_back(q);
            } else {
                end(); // off the part
            }
        };
        // Halved until the chord follows the surface, or is a vertical wall.
        const auto between = [&](const auto& self, const Vec3& a, const Vec3& c) -> void {
            const double width = (c - a).head<2>().norm();
            const double rise = std::abs(c.z() - a.z());
            const bool wall = rise > kWallSlope * width && rise > kWallHeight;
            if (width > kFinest) {
                const Vec3 m = at(0.5 * (a + c).head<2>());
                const Vec3 dir = (c - a).normalized();
                const Vec3 off = (m - a) - dir * (m - a).dot(dir);
                if (wall || off.norm() > 0.5 * tol_) {
                    self(self, a, m);
                    self(self, m, c);
                    return;
                }
            } else if (wall) {
                end();
            }
            add(c);
        };
        const int n = std::max(1, static_cast<int>(std::ceil((to - from).norm() / step_)));
        Vec3 prev = at(from);
        add(prev);
        for (int s = 1; s <= n; ++s) {
            const Vec3 next = at(from + (to - from) * (static_cast<double>(s) / n));
            between(between, prev, next);
            prev = next;
        }
        if (run.size() > 1) {
            out.pieces.push_back(std::move(run));
        }
        return out;
    }

    /// `piece` without the places the shank or the holder keeps the tool off the surface, and
    /// within the contact boundary.
    std::vector<Run> finished(const Run& piece) const {
        std::vector<Run> out;
        Run run;
        const auto end = [&] {
            if (run.size() > 1) {
                for (Run& kept : contact_.pieces(run, false)) {
                    if (kept.size() > 1) {
                        out.push_back(std::move(kept));
                    }
                }
            }
            run.clear();
        };
        for (const Vec3& q : piece) {
            if (p_.lowest && q.z() > surface(q.head<2>()) + 0.01) {
                end();
            } else {
                run.push_back(q);
            }
        }
        end();
        return out;
    }

    /// Goes on from `before` to `next` along the surface, when that is quick and stays inside.
    bool join(Run& before, const Run& next) const {
        const Vec3 a = before.back();
        const Vec3 c = next.front();
        if (!boundary_.keeps(a.head<2>(), c.head<2>()) ||
            !contact_.keeps(a.head<2>(), c.head<2>())) {
            return false;
        }
        const Followed gap = follow(a.head<2>(), c.head<2>());
        if (!gap.whole || gap.pieces.size() != 1 || !quickEnough(a, gap.pieces.front(), c)) {
            return false;
        }
        before.insert(before.end(), gap.pieces.front().begin() + 1, gap.pieces.front().end());
        before.insert(before.end(), next.begin() + 1, next.end());
        return true;
    }

    /// `q` moved along `along`, either way, just clear of a wall it is in; nothing: none near.
    std::optional<Vec3> pushedOff(const Vec3& q, const Vec2& along) const {
        const Vec2 xy = q.head<2>();
        const auto placed = [&](double s) {
            const Vec2 to = xy + s * along;
            return Vec3(to.x(), to.y(), std::max(q.z(), height(to)));
        };
        // On a slope along the wall the surface rises a little between the two ends.
        for (const double rise : {0.005, 0.2}) {
            const auto clear = [&](double s) {
                return height(xy + s * along) <= q.z() + rise;
            };
            if (clear(0.0)) {
                return placed(0.0);
            }
            double best = 0.0;
            for (double s = 0.002; s < 4.0 * dc_.cutter().radius() && best == 0.0; s *= 1.4) {
                best = clear(s) ? s : clear(-s) ? -s : 0.0;
            }
            if (best == 0.0) {
                continue;
            }
            double in = 0.0;
            while (std::abs(best - in) > 2e-4) {
                const double m = 0.5 * (in + best);
                (clear(m) ? best : in) = m;
            }
            // A hair further, so that the chords between these points stay clear.
            const double further = best + (best > 0.0 ? 0.004 : -0.004);
            return placed(clear(further) ? further : best);
        }
        return std::nullopt;
    }

    const DropCutter& dc_;
    const detail::ContactKeeper& contact_;
    const detail::BoundaryKeeper& boundary_;
    const ParallelParams& p_;
    const Context& ctx_;
    double floorZ_;
    double stepover_;
    double step_;
    double tol_;
    double retract_;
};

} // namespace

bool endsPassesAtWalls(const tooling::Tool& tool) {
    try {
        return Cutter(tool).kind() == Cutter::Kind::Torus;
    } catch (const Error&) {
        return false; // no tool for 3D: generating says so
    }
}

toolpath::Toolpath parallelFinish(const geom3d::Mesh& part, double floorZ, const ParallelParams& p,
                                  const Context& ctx) {
    const double r = detail::requireMillingTool(ctx.tool);
    if (part.isEmpty()) {
        throw Error(ErrorCode::InvalidArgument, "parallel finishing needs the part's surface");
    }
    const Cutter real(ctx.tool);
    const double allowance = p.stockToLeave;
    const DropCutter dc(part, real.offset(allowance));
    const double stepover = p.stepover > 0.0 ? p.stepover : scallopStepover(real, p.scallopHeight);
    const double step = p.sampleStep > 0.0 ? p.sampleStep : std::clamp(r / 8.0, 0.02, 0.5);
    const double tol = std::max(ctx.chordTolerance, 1e-4);
    const geom3d::Aabb3 bounds = part.bounds();

    geom2d::Regions boundary = p.boundary;
    if (boundary.empty()) {
        boundary = {{geom2d::Polyline::rectangle(bounds.min.head<2>(), bounds.max.head<2>()), {}}};
    }
    // Work in raster coordinates (u along the lines, v across them).
    auto toRaster = [&](const Vec2& q) {
        return detail::rotate(q, -p.angle);
    };
    auto fromRaster = [&](const Vec2& q) {
        return detail::rotate(q, p.angle);
    };
    const auto loops = detail::discretizedLoops(boundary, tol, toRaster);
    double vmin = std::numeric_limits<double>::infinity(), vmax = -vmin;
    for (const auto& loop : loops) {
        for (const Vec2& q : loop) {
            vmin = std::min(vmin, q.y());
            vmax = std::max(vmax, q.y());
        }
    }
    toolpath::Toolpath tp = beginToolpath(ctx, "parallel3d", fromRaster(Vec2(0.0, vmin)));
    if (!(vmax >= vmin)) {
        tp.warnings.push_back("the boundary is empty");
        return tp;
    }
    const int lines = std::max(1, static_cast<int>(std::ceil((vmax - vmin) / stepover - 1e-9)) + 1);

    // Use contact point (DL-0129): the stretches of a line where the tool touches inside.
    const detail::ContactKeeper contact(dc, p.contactBoundary, floorZ - allowance,
                                        std::max(tol, 1e-3), step);
    // Links that stay inside the machining boundary (within the tolerance of its edge): the
    // whole segment, clipped to it, comes back as one piece from end to end.
    const detail::BoundaryKeeper keeper(p.machiningBoundary, std::max(tol, 1e-3));
    const double retract =
        std::max(ctx.heights.retract, bounds.max.z() + allowance + ctx.heights.feedClearance);
    const RoundedEndPasses rounded(dc, contact, keeper, p, ctx, floorZ, stepover, step, tol,
                                   retract);
    const bool endAtWalls = p.endAtWalls && endsPassesAtWalls(ctx.tool);
    // Runs per line, computed in parallel.
    std::vector<std::vector<std::vector<Vec3>>> runs(static_cast<std::size_t>(lines));
    tbb::parallel_for(tbb::blocked_range<int>(0, lines), [&](const tbb::blocked_range<int>& range) {
        for (int k = range.begin(); k != range.end(); ++k) {
            if (ctx.cancel.isCancelled()) {
                return;
            }
            double v = std::min(vmin + k * stepover, vmax);
            if (endAtWalls) {
                // Never exactly beside a wall that runs along the line, where the tool is on the
                // wall's top and at its foot by turns.
                if (vmax - vmin > 1e-3) {
                    v += v < 0.5 * (vmin + vmax) ? 1.37e-4 : -1.37e-4;
                }
                std::vector<std::pair<Vec2, Vec2>> inside;
                for (const auto& [ua, ub] : detail::scanIntervals(loops, v)) {
                    inside.emplace_back(fromRaster(Vec2(ua, v)), fromRaster(Vec2(ub, v)));
                }
                for (const auto& run : rounded.line(inside)) {
                    runs[static_cast<std::size_t>(k)].push_back(simplify(run, tol));
                }
                continue;
            }
            for (const auto& [ua, ub] : detail::scanIntervals(loops, v)) {
                std::vector<Vec3> pts;
                const int n = std::max(1, static_cast<int>(std::ceil((ub - ua) / step)));
                for (int s = 0; s <= n; ++s) {
                    const Vec2 xy = fromRaster(Vec2(ua + (ub - ua) * s / n, v));
                    const double z = dc.drop(xy, floorZ - allowance) + allowance;
                    pts.emplace_back(xy.x(), xy.y(), z);
                }
                for (const auto& kept : contact.pieces(pts, false)) {
                    runs[static_cast<std::size_t>(k)].push_back(simplify(kept, tol));
                }
            }
        }
    });
    ctx.cancel.throwIfCancelled();

    toolpath::PathBuilder b(tp);
    bool first = true;
    // Leads (DL-0094): down on to each run entered from above, off the run before a retract,
    // fitted to the surface. The lead-out turns towards the lines cut before it (the way the
    // lines advance, back), or the other way where that fits a larger arc.
    detail::FinishLeadFitter leads(
        detail::finishLeadSizes(p.leads, 2.0 * r, false),
        [&](const Vec2& xy) {
            return endAtWalls ? std::max(rounded.height(xy), floorZ)
                              : dc.drop(xy, floorZ - allowance) + allowance;
        },
        1e-6, step);
    leads.containTo(p.machiningBoundary, std::max(tol, 1e-3));
    const Vec2 cutSide = fromRaster(Vec2(0.0, -1.0));
    std::optional<detail::LeadEnd> exitAt; // the run just cut, until its next move is known
    const auto leave = [&] {
        if (exitAt) {
            const detail::LeadShape shape = leads.out(*exitAt, true);
            detail::leaveByLead(b, *exitAt, shape, ctx.feeds.lead, tol);
            exitAt.reset();
        }
    };
    // A link from `from` to `to` that stays inside the boundary.
    const auto linkInside = [&](const Vec2& from, const Vec2& to) {
        if (p.boundary.empty()) {
            return true;
        }
        const double len = (to - from).norm();
        const int n = std::max(1, static_cast<int>(std::ceil(len / step)));
        for (int t = 1; t < n; ++t) {
            if (!detail::anyContains(p.boundary, from + (to - from) * (double(t) / n), tol)) {
                return false;
            }
        }
        return true;
    };
    // And one that stays inside the machining boundary.
    const auto linkContained = [&](const Vec2& from, const Vec2& to) {
        return keeper.keeps(from, to) && contact.keeps(from, to);
    };
    // `sameArea`: the next line of the same area (byArea), which may be linked further along the
    // surface while the link stays inside the boundary.
    const auto cutRun = [&](const std::vector<Vec3>& run, bool sameArea) {
        const Vec3& s = run.front();
        const double gap = (b.position().head<2>() - s.head<2>()).norm();
        const bool near =
            (gap <= 2.5 * stepover || (sameArea && gap <= 20.0 * stepover &&
                                       linkInside(b.position().head<2>(), s.head<2>()))) &&
            linkContained(b.position().head<2>(), s.head<2>());
        std::vector<Vec3> across; // the link of passes that end at walls
        if (endAtWalls && !first && p.zigzag &&
            linkContained(b.position().head<2>(), s.head<2>())) {
            const Vec2 d = run.size() > 1 ? Vec2((run[1] - s).head<2>()) : Vec2(Vec2::Zero());
            across = rounded.stepAcross(
                b.position(), s, d.norm() > 1e-9 ? Vec2(d.normalized()) : Vec2(Vec2::Zero()));
            if (!(sameArea && near) && !rounded.quickEnough(b.position(), across, s)) {
                across.clear();
            }
            // Beside a wall it leaves the straight line checked above.
            across = simplify(across, tol);
            Vec2 at = b.position().head<2>();
            for (const Vec3& q : across) {
                if (!linkContained(at, q.head<2>())) {
                    across.clear();
                    break;
                }
                at = q.head<2>();
            }
        }
        if (!across.empty()) {
            for (const Vec3& q : across) {
                b.feed(q, FeedClass::Cut, ctx.feeds.cut);
            }
        } else if (!first && p.zigzag && near && !endAtWalls) {
            // Step over along the surface: the dropped connecting line cannot gouge.
            const Vec2 from = b.position().head<2>();
            const int n = std::max(1, static_cast<int>(std::ceil(gap / step)));
            std::vector<Vec3> link;
            for (int t = 1; t <= n; ++t) {
                const Vec2 xy = from + (s.head<2>() - from) * (static_cast<double>(t) / n);
                link.emplace_back(xy.x(), xy.y(), dc.drop(xy, floorZ - allowance) + allowance);
            }
            for (const Vec3& q : simplify(link, tol)) {
                b.feed(q, FeedClass::Cut, ctx.feeds.cut);
            }
        } else {
            // Down at feed from the retract height (roughing may have left steps above the
            // surface), on to the run by its vertical lead-in.
            leave();
            b.retractTo(retract);
            const auto [dir, slope] = detail::passDirection(run, false);
            const detail::LeadEnd e{s, dir, cutSide, slope};
            detail::enterByLead(b, e, leads.in(e), retract, retract, ctx.feeds, tol);
        }
        for (std::size_t q = 1; q < run.size(); ++q) {
            b.feed(run[q], FeedClass::Cut, ctx.feeds.cut);
        }
        const auto [dir, slope] = detail::passDirection(run, true);
        exitAt = detail::LeadEnd{run.back(), dir, cutSide, slope};
        first = false;
    };
    if (!p.byArea && !endAtWalls) {
        for (int k = 0; k < lines; ++k) {
            auto& lineRuns = runs[static_cast<std::size_t>(k)];
            const bool reverse = p.zigzag && (k % 2 == 1);
            if (reverse) {
                std::reverse(lineRuns.begin(), lineRuns.end());
            }
            for (auto& run : lineRuns) {
                if (run.empty()) {
                    continue;
                }
                if (reverse) {
                    std::reverse(run.begin(), run.end());
                }
                cutRun(run, false);
            }
            ctx.progress.report(static_cast<double>(k + 1) / lines, "Parallel finishing");
        }
        leave();
        leads.warn(tp.warnings);
        b.retractTo(ctx.heights.clearance);
        return tp;
    }

    // By area: the runs split into areas a line meets once each (a run continues the area of
    // the run on the line before that it overlaps, when each overlaps only the other), and each
    // area cut through all its lines before the next, the nearest first.
    struct Area {
        std::vector<std::pair<std::size_t, std::size_t>> runs; ///< (line, run), line by line.
    };
    std::vector<Area> areas;
    {
        const auto span = [&](const std::vector<Vec3>& run) {
            const double a = toRaster(run.front().head<2>()).x();
            const double c = toRaster(run.back().head<2>()).x();
            return std::pair{std::min(a, c), std::max(a, c)};
        };
        const auto overlaps = [](const std::pair<double, double>& x,
                                 const std::pair<double, double>& y) {
            return x.first <= y.second + 1e-9 && y.first <= x.second + 1e-9;
        };
        std::vector<std::pair<double, double>> before;
        std::vector<std::size_t> beforeArea;
        for (std::size_t k = 0; k < runs.size(); ++k) {
            std::vector<std::pair<double, double>> now;
            std::vector<std::size_t> nowRun;
            for (std::size_t j = 0; j < runs[k].size(); ++j) {
                if (!runs[k][j].empty()) {
                    now.push_back(span(runs[k][j]));
                    nowRun.push_back(j);
                }
            }
            std::vector<std::size_t> nowArea(now.size());
            for (std::size_t j = 0; j < now.size(); ++j) {
                std::size_t match = before.size();
                if (endAtWalls) {
                    // It goes on with the run it shares most with, when that shares most with it.
                    const auto common = [&](std::size_t x, std::size_t y) {
                        return std::min(now[x].second, before[y].second) -
                               std::max(now[x].first, before[y].first);
                    };
                    double most = 0.0;
                    for (std::size_t i = 0; i < before.size(); ++i) {
                        if (common(j, i) > most) {
                            most = common(j, i);
                            match = i;
                        }
                    }
                    bool mutual = match < before.size();
                    for (std::size_t x = 0; mutual && x < now.size(); ++x) {
                        mutual = x == j || common(x, match) < most;
                    }
                    nowArea[j] = mutual ? beforeArea[match] : areas.size();
                    if (!mutual) {
                        areas.emplace_back();
                    }
                    areas[nowArea[j]].runs.emplace_back(k, nowRun[j]);
                    continue;
                }
                int count = 0;
                for (std::size_t i = 0; i < before.size(); ++i) {
                    if (overlaps(now[j], before[i])) {
                        match = i;
                        ++count;
                    }
                }
                bool continues = count == 1;
                if (continues) {
                    int back = 0;
                    for (const auto& other : now) {
                        back += overlaps(other, before[match]) ? 1 : 0;
                    }
                    continues = back == 1;
                }
                if (continues) {
                    nowArea[j] = beforeArea[match];
                } else {
                    nowArea[j] = areas.size();
                    areas.emplace_back();
                }
                areas[nowArea[j]].runs.emplace_back(k, nowRun[j]);
            }
            before = std::move(now);
            beforeArea = std::move(nowArea);
        }
    }
    std::vector<char> areaDone(areas.size(), 0);
    for (std::size_t count = 0; count < areas.size(); ++count) {
        ctx.cancel.throwIfCancelled();
        // The nearest area, entered at an end of its first or last line.
        const Vec2 here = b.position().head<2>();
        std::size_t best = areas.size();
        bool fromLast = false;
        bool backwards = false;
        double bestD = std::numeric_limits<double>::infinity();
        for (std::size_t a = 0; a < areas.size(); ++a) {
            if (areaDone[a]) {
                continue;
            }
            for (const bool last : {false, true}) {
                const auto [k, j] = last ? areas[a].runs.back() : areas[a].runs.front();
                const auto& run = runs[k][j];
                for (const bool rev : {false, true}) {
                    const double d = ((rev ? run.back() : run.front()).head<2>() - here).norm();
                    if (d < bestD) {
                        bestD = d;
                        best = a;
                        fromLast = last;
                        backwards = rev;
                    }
                }
            }
        }
        areaDone[best] = 1;
        auto order = areas[best].runs;
        if (fromLast) {
            std::reverse(order.begin(), order.end());
        }
        for (std::size_t m = 0; m < order.size(); ++m) {
            auto run = runs[order[m].first][order[m].second];
            const bool rev = p.zigzag ? (backwards != (m % 2 == 1)) : false;
            if (rev) {
                std::reverse(run.begin(), run.end());
            }
            cutRun(run, m > 0);
        }
        ctx.progress.report(std::min(1.0, static_cast<double>(count + 1) / areas.size()),
                            "Parallel finishing");
    }
    leave();
    leads.warn(tp.warnings);
    b.retractTo(ctx.heights.clearance);
    return tp;
}

toolpath::Toolpath waterline(const geom3d::Mesh& part, const WaterlineParams& p,
                             const Context& ctx) {
    const double r = detail::requireMillingTool(ctx.tool);
    if (part.isEmpty()) {
        throw Error(ErrorCode::InvalidArgument, "waterline finishing needs the part's surface");
    }
    if (p.stepDown <= 0.0) {
        throw Error(ErrorCode::InvalidArgument, "the waterline step down must be positive");
    }
    const double allowance = p.stockToLeave;
    const DropCutter dc(part, Cutter(ctx.tool).offset(allowance));
    const geom3d::Aabb3 bounds = part.bounds();
    const double res = p.resolution > 0.0 ? p.resolution : std::clamp(r / 6.0, 0.05, 1.0);
    const double floor = bounds.min.z() - 10.0;
    geom2d::Aabb2 area;
    area.extend(bounds.min.head<2>() - Vec2::Constant(r + allowance + 3.0 * res));
    area.extend(bounds.max.head<2>() + Vec2::Constant(r + allowance + 3.0 * res));
    area = detail::containedArea(area, p.boundary, 3.0 * res);
    const HeightField field = computeHeightField(dc, area, res, floor, ctx.cancel);

    toolpath::Toolpath tp = beginToolpath(ctx, "waterline3d", area.center());
    const auto levels = depthLevels(p.topZ, p.bottomZ, p.stepDown);
    if (levels.empty()) {
        tp.warnings.push_back("nothing to cut: the top is at or below the bottom");
        return tp;
    }
    toolpath::PathBuilder b(tp);
    const double retract =
        std::max(ctx.heights.retract, bounds.max.z() + allowance + ctx.heights.feedClearance);
    const double tol = std::max(ctx.chordTolerance, 1e-3);
    // Leads (DL-0094) on to and off each loop from its air side, fitted to the surface.
    detail::FinishLeadFitter leads(
        detail::finishLeadSizes(p.leads, 2.0 * r, true),
        [&](const Vec2& xy) { return dc.drop(xy, floor) + allowance; }, 1e-6, res);
    leads.containTo(p.machiningBoundary, std::max(tol, 1e-3));
    // Use contact point (DL-0129): the stretches of a loop where the tool touches inside.
    const detail::ContactKeeper contact(dc, p.contactBoundary, floor, tol, 0.5 * res);
    bool any = false;
    for (std::size_t li = 0; li < levels.size(); ++li) {
        ctx.cancel.throwIfCancelled();
        const double z = levels[li];
        // The offset tool's tip sits `allowance` below the real one.
        const geom2d::Regions forbidden = forbiddenRegions(dc, field, z - allowance, floor, tol);
        const detail::ContactKeeper contactHere = contact.atLevel(z - allowance);
        std::vector<geom2d::Polyline> loops;
        for (const auto& region : forbidden) {
            loops.push_back(region.outer);
            for (const auto& hole : region.holes) {
                loops.push_back(hole);
            }
        }
        for (geom2d::Polyline& loop : loops) {
            if (loop.length() < 4.0 * res) {
                continue;
            }
            // Regions keep the forbidden area (the part) on the left; climb milling (M03)
            // needs it on the right.
            if (p.direction == CutDirection::Climb) {
                loop.reverse();
            }
            std::vector<geom2d::Polyline> kept;
            for (const geom2d::Polyline& piece : detail::containedPieces(loop, p.boundary, tol)) {
                for (geom2d::Polyline& c : contactHere.pieces(piece)) {
                    // A stretch the contact cut off shorter than two cells: left out.
                    if (!contact.active() || c.isClosed() || c.length() >= 2.0 * res) {
                        kept.push_back(std::move(c));
                    }
                }
            }
            for (geom2d::Polyline& piece : kept) {
                const geom2d::Polyline path =
                    piece.isClosed() ? geom2d::restartAtNearest(piece, b.position().head<2>())
                                     : piece;
                b.retractTo(retract);
                const detail::LeadEnd in = loopStart(path, z, p.direction);
                detail::enterByLead(b, in, leads.in(in), retract, retract, ctx.feeds, tol);
                b.follow(path, z, FeedClass::Cut, ctx.feeds.cut);
                detail::LeadEnd out = loopEnd(path, z, p.direction);
                const detail::LeadShape shape = leads.out(out, false);
                detail::leaveByLead(b, out, shape, ctx.feeds.lead, tol);
                any = true;
            }
        }
        ctx.progress.report(static_cast<double>(li + 1) / levels.size(), "Waterline");
    }
    if (!any) {
        tp.warnings.push_back("no part surface between the top and bottom heights");
    }
    leads.warn(tp.warnings);
    b.retractTo(ctx.heights.clearance);
    return tp;
}

toolpath::Toolpath contourFinish(const geom3d::Mesh& part, const ContourFinishParams& p,
                                 const Context& ctx) {
    const double r = detail::requireMillingTool(ctx.tool);
    if (part.isEmpty()) {
        throw Error(ErrorCode::InvalidArgument, "contour finishing needs the part's surface");
    }
    if (p.scallopHeight <= 0.0) {
        throw Error(ErrorCode::InvalidArgument, "the cusp height must be positive");
    }
    const double allowance = p.stockToLeave;
    const Cutter real(ctx.tool);
    const DropCutter dc(part, real.offset(allowance));
    const geom3d::Aabb3 bounds = part.bounds();
    const double res = p.resolution > 0.0 ? p.resolution : std::clamp(r / 6.0, 0.05, 1.0);
    const double floor = bounds.min.z() - 10.0;
    geom2d::Aabb2 area;
    area.extend(bounds.min.head<2>() - Vec2::Constant(r + allowance + 3.0 * res));
    area.extend(bounds.max.head<2>() + Vec2::Constant(r + allowance + 3.0 * res));
    area = detail::containedArea(area, p.boundary, 3.0 * res);
    const HeightField field = computeHeightField(dc, area, res, floor, ctx.cancel);
    toolpath::Toolpath tp = beginToolpath(ctx, "contour3d", area.center());
    const double tol = std::max(ctx.chordTolerance, 1e-3);

    // The spacing of the levels along the surface that leaves the cusp height: across the
    // cutting radius in contact on a wall (a ball's radius, a bull nose's corner), the passes
    // s apart leave h = rho - sqrt(rho^2 - s^2 / 4). A flat end mill leaves stairs instead: a
    // level dz below the last one leaves dz cos(slope) of material normal to the surface.
    const double h = p.scallopHeight;
    const double rho = real.kind() == Cutter::Kind::Torus ? real.cornerRadius() : 0.0;
    const double sMax = rho > h ? 2.0 * std::sqrt(2.0 * rho * h - h * h) : 0.0;
    const double dzMax = p.maxStepDown > 0.0 ? p.maxStepDown
                         : sMax > 0.0        ? sMax
                                             : std::max(10.0 * h, 0.5 * r);
    const double dzMin = std::clamp(0.25 * h, 0.002, dzMax);
    const double minSlope = std::clamp(p.minSlope, 0.0, degToRad(89.0));

    const auto loopsAt = [&](double z, double tolerance, bool reversed = false) {
        // The offset tool's tip sits `allowance` below the real one.
        std::vector<geom2d::Polyline> loops;
        for (const auto& region : forbiddenRegions(dc, field, z - allowance, floor, tolerance)) {
            loops.push_back(region.outer);
            for (const auto& hole : region.holes) {
                loops.push_back(hole);
            }
        }
        std::erase_if(loops, [&](const geom2d::Polyline& l) { return l.length() < 4.0 * res; });
        if (reversed) {
            for (auto& loop : loops) {
                loop.reverse();
            }
        }
        if (p.boundary.empty()) {
            return loops;
        }
        // Contained: the pieces inside the boundary only.
        std::vector<geom2d::Polyline> pieces;
        for (const auto& loop : loops) {
            for (auto& piece : detail::containedPieces(loop, p.boundary, tol, 2.0 * res)) {
                pieces.push_back(std::move(piece));
            }
        }
        return pieces;
    };
    // The step down the loops of a level allow: at points along them (about every surface
    // resolution) the slope of the tool's contact surface, read with the drop cutter a little to
    // either side across the loop; walls shallower than the minimum slope are left out (the
    // flats' and the parallel finishing's). None steep enough: the largest step.
    const auto stepFor = [&](const std::vector<geom2d::Polyline>& loops) {
        double step = dzMax;
        const double eps = 0.5 * res;
        for (const auto& loop : loops) {
            const std::vector<Vec2> pts = loop.discretize(tol);
            const std::size_t n = pts.size();
            if (n < 3) {
                continue;
            }
            // Open pieces (contained passes) end where they end.
            const bool closed = loop.isClosed();
            const auto next = [&](std::size_t k) {
                return closed ? (k + 1) % n : std::min(k + 1, n - 1);
            };
            const auto prev = [&](std::size_t k) {
                return closed ? (k + n - 1) % n : (k == 0 ? 0 : k - 1);
            };
            double since = res;
            for (std::size_t k = 0; k < n; ++k) {
                const Vec2& a = pts[k];
                const Vec2& b = pts[next(k)];
                since += (b - a).norm();
                if (since < res) {
                    continue;
                }
                since = 0.0;
                const Vec2 t = (pts[next(k)] - pts[prev(k)]);
                if (t.norm() < 1e-12) {
                    continue;
                }
                const Vec2 normal = Vec2(-t.y(), t.x()).normalized();
                const double rise =
                    std::abs(dc.drop(a + eps * normal, floor) - dc.drop(a - eps * normal, floor));
                const double slope = std::atan2(rise, 2.0 * eps);
                if (slope < minSlope) {
                    continue;
                }
                const double allowed =
                    sMax > 0.0 ? sMax * std::sin(slope) : h / std::max(std::cos(slope), 1e-6);
                step = std::min(step, allowed);
            }
        }
        return std::clamp(step, dzMin, dzMax);
    };

    // The levels, from the top down: each the step its own loops and the next level's allow (a
    // concave fillet flattens on the way down), the first where the part begins below the top,
    // the last at the bottom.
    const double coarse = std::max(tol, 0.02);
    std::vector<double> levels;
    {
        double z = p.topZ - dzMin;
        double lastEmpty = std::numeric_limits<double>::quiet_NaN();
        // The trial level's loops, kept for when the next level lands on it.
        double cachedZ = std::numeric_limits<double>::quiet_NaN();
        std::vector<geom2d::Polyline> cached;
        for (int guard = 0; guard < 200000 && z >= p.bottomZ - 1e-9; ++guard) {
            ctx.cancel.throwIfCancelled();
            std::vector<geom2d::Polyline> loops =
                z == cachedZ ? std::move(cached) : loopsAt(z, coarse);
            cachedZ = std::numeric_limits<double>::quiet_NaN();
            if (loops.empty()) {
                lastEmpty = z;
                z -= std::min(dzMax, 1.0);
                continue;
            }
            if (!std::isnan(lastEmpty)) {
                // The part begins between the last empty level and this one: its top edge.
                double lo = z;
                double hi = lastEmpty;
                while (hi - lo > dzMin) {
                    const double mid = 0.5 * (lo + hi);
                    if (loopsAt(mid, coarse).empty()) {
                        hi = mid;
                    } else {
                        lo = mid;
                    }
                }
                z = lo;
                loops = loopsAt(z, coarse);
                lastEmpty = std::numeric_limits<double>::quiet_NaN();
            }
            levels.push_back(z);
            if (z <= p.bottomZ + 1e-9) {
                break;
            }
            double step = stepFor(loops);
            const double next = z - step;
            if (next > p.bottomZ) {
                auto below = loopsAt(next, coarse);
                if (!below.empty()) {
                    const double belowStep = stepFor(below);
                    if (belowStep >= step) {
                        cached = std::move(below);
                        cachedZ = next;
                    }
                    step = std::min(step, belowStep);
                }
            }
            z = std::max(z - step, p.bottomZ);
        }
    }
    if (levels.empty()) {
        tp.warnings.push_back("no part surface between the top and bottom heights");
        return tp;
    }

    // Cutting: each level's loops in the cutting direction, the nearest first; down to the next
    // level by a short link at depth (kept on the surface) when it starts close by, else lifted.
    toolpath::PathBuilder b(tp);
    const double retract =
        std::max(ctx.heights.retract, bounds.max.z() + allowance + ctx.heights.feedClearance);
    const double linkMax = std::max({2.0 * dzMax, 4.0 * sMax, r});
    // Links at depth stay inside the machining boundary, between two of its regions as well.
    const detail::BoundaryKeeper keeper(p.machiningBoundary, std::max(tol, 1e-3));
    // Use contact point (DL-0129): the stretches of a loop, and the links at depth, where the
    // tool touches inside.
    const detail::ContactKeeper contact(dc, p.contactBoundary, floor, tol, 0.5 * res);
    bool atDepth = false;
    // Leads (DL-0094) on to the loops entered from above and off them before a retract, from
    // their air side, fitted to the surface.
    detail::FinishLeadFitter leads(
        detail::finishLeadSizes(p.leads, 2.0 * r, true),
        [&](const Vec2& xy) { return dc.drop(xy, floor) + allowance; }, 1e-6, res);
    leads.containTo(p.machiningBoundary, std::max(tol, 1e-3));
    std::optional<detail::LeadEnd> exitAt; // the loop just cut, until its next move is known
    const auto leave = [&] {
        if (exitAt) {
            const detail::LeadShape shape = leads.out(*exitAt, false);
            detail::leaveByLead(b, *exitAt, shape, ctx.feeds.lead, tol);
            exitAt.reset();
        }
    };
    for (std::size_t li = 0; li < levels.size(); ++li) {
        ctx.cancel.throwIfCancelled();
        const double z = levels[li];
        // Regions keep the part on the left; climb milling (M03) needs it on the right.
        std::vector<geom2d::Polyline> loops = loopsAt(z, tol, p.direction == CutDirection::Climb);
        // The offset tool's tip sits `allowance` below the real one.
        const detail::ContactKeeper contactHere = contact.atLevel(z - allowance);
        if (contact.active()) {
            std::vector<geom2d::Polyline> kept;
            for (const auto& loop : loops) {
                for (auto& c : contactHere.pieces(loop)) {
                    if (c.isClosed() || c.length() >= 2.0 * res) {
                        kept.push_back(std::move(c));
                    }
                }
            }
            loops = std::move(kept);
        }
        std::vector<bool> done(loops.size(), false);
        for (std::size_t count = 0; count < loops.size(); ++count) {
            const Vec2 here = b.position().head<2>();
            std::size_t best = loops.size();
            double bestDistance = std::numeric_limits<double>::infinity();
            geom2d::Polyline bestPath;
            for (std::size_t k = 0; k < loops.size(); ++k) {
                if (done[k]) {
                    continue;
                }
                geom2d::Polyline path =
                    loops[k].isClosed() ? geom2d::restartAtNearest(loops[k], here) : loops[k];
                const double d = (path.vertices().front().p - here).norm();
                if (d < bestDistance) {
                    bestDistance = d;
                    best = k;
                    bestPath = std::move(path);
                }
            }
            if (best == loops.size()) {
                break;
            }
            done[best] = true;
            const Vec2 s = bestPath.vertices().front().p;
            if (atDepth && bestDistance <= linkMax && keeper.keeps(here, s) &&
                contactHere.keeps(here, s)) {
                // Down to the next pass over the surface: never below the tool's contact height.
                const Vec3 from = b.position();
                const int n = std::max(1, static_cast<int>(std::ceil(bestDistance / res)));
                for (int t = 1; t <= n; ++t) {
                    const double u = static_cast<double>(t) / n;
                    const Vec2 xy = from.head<2>() + (s - from.head<2>()) * u;
                    const double zl = from.z() + (z - from.z()) * u;
                    const double surface = t == n ? z : dc.drop(xy, floor) + allowance;
                    b.feed(Vec3(xy.x(), xy.y(), std::max(zl, surface)), FeedClass::Link,
                           ctx.feeds.cut);
                }
            } else {
                // By rapid to just above where the lead-in starts (over the surface there, as
                // its fit checked), down at feed and on along it.
                leave();
                b.retractTo(retract);
                const detail::LeadEnd in = loopStart(bestPath, z, p.direction);
                const detail::LeadShape shape = leads.in(in);
                const double top = detail::leadInStart(in, shape).z();
                detail::enterByLead(b, in, shape, retract,
                                    std::min(retract, top + ctx.heights.feedClearance), ctx.feeds,
                                    tol);
            }
            b.follow(bestPath, z, FeedClass::Cut, ctx.feeds.cut);
            exitAt = loopEnd(bestPath, z, p.direction);
            atDepth = true;
        }
        ctx.progress.report(static_cast<double>(li + 1) / levels.size(), "Contour finishing");
    }
    leave();
    leads.warn(tp.warnings);
    b.retractTo(ctx.heights.clearance);
    return tp;
}

// -- Parameter objects ------------------------------------------------------------------------

ParallelParams parallelParams(const Json& values, const tooling::Tool& /*tool*/,
                              const tooling::CuttingPreset* preset) {
    const ParamReader r(*findStrategy("parallel3d"), values);
    ParallelParams p;
    // The stepover is the preset's radial depth unless a scallop height sets it.
    p.scallopHeight = r.number("scallop_height");
    p.stepover = p.scallopHeight > 0.0 ? 0.0 : presetStepover(preset);
    p.angle = r.number("angle");
    p.sampleStep = r.number("sample_step");
    p.stockToLeave = r.number("stock_to_leave");
    p.zigzag = r.choice("pattern") != "one_way";
    p.leads = finishLeads(r, false);
    return p;
}

WaterlineParams waterlineParams(const Json& values, const tooling::CuttingPreset* preset) {
    const ParamReader r(*findStrategy("waterline3d"), values);
    WaterlineParams p;
    p.stepDown = presetStepDown(preset);
    p.stockToLeave = r.number("stock_to_leave");
    p.resolution = r.number("resolution");
    p.direction =
        r.choice("direction") == "conventional" ? CutDirection::Conventional : CutDirection::Climb;
    p.leads = finishLeads(r, true);
    return p;
}

ContourFinishParams contourFinishParams(const Json& values) {
    const ParamReader r(*findStrategy("contour3d"), values);
    ContourFinishParams p;
    p.scallopHeight = r.number("scallop_height");
    p.maxStepDown = r.number("max_step_down");
    p.minSlope = r.number("min_slope");
    p.stockToLeave = r.number("stock_to_leave");
    p.resolution = r.number("resolution");
    p.direction =
        r.choice("direction") == "conventional" ? CutDirection::Conventional : CutDirection::Climb;
    p.leads = finishLeads(r, true);
    return p;
}

namespace {

ZLevelRoughParams zLevelParams(const char* strategy, const Json& values, const tooling::Tool& tool,
                               const tooling::CuttingPreset* preset) {
    const ParamReader r(*findStrategy(strategy), values);
    ZLevelRoughParams p;
    p.leadRadius = r.number("lead_radius");
    p.minPathRadius = r.number("min_path_radius", tool);
    p.fineStepDown = r.number("fine_step_down");
    p.maxStayDown = r.number("max_stay_down");
    p.fullRetract = r.choice("retract_type") == "full";
    p.stepDown = presetStepDown(preset);
    // The engagement limit is the width of a straight cut (#440): the Load limit, or the preset's
    // radial depth while it is not set. A Largest engagement angle set without it (an edit that
    // gives only the angle) is that angle's width on this tool.
    if (const double width = r.isSet("load_limit") ? r.number("load_limit", tool) : 0.0;
        width > 0.0) {
        p.stepoverRatio = width / tool.mill.diameter;
    } else if (const double angle = r.number("max_engagement"); angle > 0.0) {
        p.stepoverRatio = loadLimitOf(angle, tool) / tool.mill.diameter;
    } else {
        p.stepoverRatio = presetStepoverRatio(preset, tool);
    }
    p.stockToLeaveXY = r.number("stock_to_leave_xy");
    p.stockToLeaveZ = r.number("stock_to_leave_z");
    p.resolution = r.number("resolution");
    const std::string entry = r.choice("entry");
    p.entry = entry == "ramp"     ? EntryKind::Ramp
              : entry == "plunge" ? EntryKind::Plunge
                                  : EntryKind::Helix;
    p.rampAngle = numberOrPreset(r, "ramp_angle", preset);
    if (r.isSet("helix_radius")) {
        p.helixRadius = r.number("helix_radius");
    }
    p.minHelixRadius = r.isSet("min_helix_radius")
                           ? r.number("min_helix_radius")
                           : r.info().find("min_helix_radius")->toolDefault(tool);
    const std::string direction = r.choice("direction");
    p.direction = direction == "conventional" ? CutDirection::Conventional
                  : direction == "both"       ? CutDirection::Both
                                              : CutDirection::Climb;
    p.wallPass = r.flag("wall_pass");
    p.minPieceArea = r.number("min_piece_area");
    p.flatAreaLevels = r.flag("flat_levels");
    p.byArea = r.choice("order") == "areas";
    return p;
}

} // namespace

ZLevelRoughParams zLevelRoughParams(const Json& values, const tooling::Tool& tool,
                                    const tooling::CuttingPreset* preset) {
    return zLevelParams("zlevel_rough", values, tool, preset);
}

FlatFinishParams flatFinishParams(const Json& values, const tooling::Tool& /*tool*/,
                                  const tooling::CuttingPreset* preset) {
    const ParamReader r(*findStrategy("flat3d"), values);
    FlatFinishParams p;
    p.stepover = presetStepover(preset);
    p.stockToLeaveXY = r.number("stock_to_leave_xy");
    p.stockToLeaveZ = r.number("stock_to_leave_z");
    p.maxSlope = r.number("max_slope");
    p.resolution = r.number("resolution");
    const std::string entry = r.choice("entry");
    p.entry = entry == "helix"    ? EntryKind::Helix
              : entry == "plunge" ? EntryKind::Plunge
                                  : EntryKind::Ramp;
    p.rampAngle = numberOrPreset(r, "ramp_angle", preset);
    p.direction =
        r.choice("direction") == "conventional" ? CutDirection::Conventional : CutDirection::Climb;
    p.bridgeOpenings = r.flag("bridge_openings") ? r.number("bridge_max") : 0.0;
    return p;
}

} // namespace ocam::strategies
