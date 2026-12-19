// SPDX-FileCopyrightText: OxCAM contributors
// SPDX-License-Identifier: GPL-3.0-or-later
//
// Obstacle avoidance (DL-0034). The safe tip height over an XY position is the drop-cutter
// height of each solid of the tool assembly on the obstacle mesh, less the height of that
// solid's bottom above the tip; the highest of them wins. A toolpath is walked move by move,
// sampled finely enough that no obstacle (widened by the tool's radius and the clearance) fits
// between two samples, and cut where a sample lies below the safe height.

#include "ocam/strategies/Avoidance.hpp"
#include "ocam/strategies/Surface.hpp"

#include <ocam/foundation/Error.hpp>
#include <ocam/foundation/Math.hpp>
#include <ocam/geom2d/Clip.hpp>
#include <ocam/geom2d/Contour.hpp>
#include <ocam/tooling/Profile.hpp>

#include <fmt/format.h>
#include <tbb/blocked_range.h>
#include <tbb/parallel_for.h>

#include <algorithm>
#include <cmath>
#include <limits>
#include <optional>
#include <string>
#include <vector>

namespace ocam::strategies {
namespace {

constexpr double kInf = std::numeric_limits<double>::infinity();

/// A slice of the solid above the cutting part: heights [h0, h1] above the tip, radius r.
struct Band {
    double h0 = 0.0;
    double h1 = 0.0;
    double r = 0.0;
    bool holder = false; ///< Of the holder, else of the tool body (the shank).
};

/// Bands of a (radius, height) outline's segments within heights [lo, hi], shifted up by
/// `shift`; each at the larger radius of its ends (the segments are short: the outline is
/// discretized).
void addBands(const std::vector<Vec2>& pts, double shift, double lo, double hi, bool holder,
              std::vector<Band>& out) {
    for (std::size_t k = 0; k + 1 < pts.size(); ++k) {
        Vec2 a = pts[k] + Vec2(0.0, shift);
        Vec2 b = pts[k + 1] + Vec2(0.0, shift);
        if (a.y() > b.y()) {
            std::swap(a, b);
        }
        if (b.y() - a.y() < 1e-9 || b.y() <= lo || a.y() >= hi) {
            continue;
        }
        auto radiusAt = [&](double h) {
            return a.x() + (b.x() - a.x()) * (h - a.y()) / (b.y() - a.y());
        };
        const double h0 = std::max(a.y(), lo);
        const double h1 = std::min(b.y(), hi);
        out.push_back({h0, h1, std::max(radiusAt(h0), radiusAt(h1)), holder});
    }
}

} // namespace

struct ObstacleField::Impl {
    std::vector<DropCutter> pieces;
    std::vector<double> bases;      ///< Height of each piece's bottom above the tip.
    std::vector<std::string> names; ///< What each piece is.
    geom3d::Aabb3 bounds;
    double ceiling = -kInf;
    double reach = 0.0;
    double cutterReach = 0.0;
};

ObstacleField::ObstacleField(const geom3d::Mesh& obstacles, const tooling::Tool& tool,
                             const tooling::Holder* holder, double clearance, ToolReach reach,
                             double touch)
    : impl_(std::make_unique<Impl>()) {
    if (tooling::isTurningTool(tool.type)) {
        throw Error(ErrorCode::InvalidArgument, "obstacle avoidance needs a rotating tool");
    }
    if (clearance < 0.0) {
        throw Error(ErrorCode::InvalidArgument, "the clearance must not be negative");
    }
    const tooling::ToolProfile profile = tooling::toolProfile(tool);
    Impl& m = *impl_;
    m.bounds = obstacles.bounds();
    if (obstacles.triangles.empty()) {
        return;
    }
    const double c = clearance;

    // The cutting part: exact for torus tools, else a cylinder of the largest cutting radius.
    std::optional<Cutter> cutter;
    try {
        const Cutter exact(tool);
        if (exact.kind() == Cutter::Kind::Torus && exact.radius() >= profile.maxRadius - 1e-9) {
            cutter = exact.offset(c);
        }
    } catch (const Error&) {
        // other shapes: the cylinder below
    }
    if (!cutter) {
        cutter = Cutter::torus(profile.maxRadius + c, 0.0);
    }
    if (reach == ToolReach::Whole) {
        m.cutterReach = cutter->radius();
        m.pieces.emplace_back(obstacles, *cutter);
        m.bases.push_back(-c);
        m.names.emplace_back("tool");
    }

    // Above it: the tool body up to the holder face, then the holder. Every piece reaches up
    // without end, so a slice only matters where the assembly grows wider than everything
    // below it; slices close above a piece widen that piece instead (fewer drop-cutters, a
    // little more room).
    const double visible = tooling::visibleLength(tool);
    std::vector<Band> bands;
    addBands(profile.outline.discretize(0.01), 0.0, profile.cuttingLength,
             std::min(visible, profile.length), false, bands);
    double top = std::min(visible, profile.length);
    if (holder && holder->validate().empty()) {
        // A taper above the gauge line is inside the spindle: it cannot hit anything.
        addBands(holder->outsideSpindle(0.01), visible, -kInf, kInf, true, bands);
        top = visible + holder->gaugeHeight();
    }
    std::sort(bands.begin(), bands.end(), [](const Band& a, const Band& b) { return a.h0 < b.h0; });
    const double window = std::max(2.0, top / 16.0);
    // Each band's clearance: a neck or shank no wider than the cutting part (AboveFlutes only)
    // must not rub, the rest keeps the clearance.
    const auto narrow = [&](const Band& b) {
        return !b.holder && b.r <= profile.maxRadius + 1e-6;
    };
    const auto touching = [&](const Band& b) {
        return reach == ToolReach::AboveFlutes && narrow(b);
    };
    struct Step {
        double h0 = 0.0;
        double r = 0.0; ///< With its clearance.
        double c = 0.0;
        bool holder = false;
        bool touch = false; ///< Kept `touch` clear.
    };
    std::vector<Step> steps;
    double widest = reach == ToolReach::AboveFlutes ? -kInf : profile.maxRadius + c;
    for (const Band& b : bands) {
        const bool kept = touching(b);
        const double cb = kept ? touch : c;
        const double r = b.r + cb;
        if (r <= widest + 1e-6) {
            continue;
        }
        // A neck is never widened: it is there to keep the narrow part narrow.
        if (!steps.empty() && b.h0 - steps.back().h0 <= window && !steps.back().touch && !kept) {
            steps.back().r = r;
        } else {
            steps.push_back({b.h0, r, cb, b.holder, kept});
        }
        widest = r;
    }
    m.reach = m.cutterReach;
    for (const Step& s : steps) {
        m.pieces.emplace_back(obstacles, Cutter::torus(s.r, 0.0));
        m.bases.push_back(s.h0 - s.c);
        m.names.emplace_back(s.holder ? "tool holder" : "tool shank");
        m.reach = std::max(m.reach, s.r);
        if (m.cutterReach <= 0.0) {
            m.cutterReach = s.r; // the narrowest, without the cutting part
        }
    }
    // No piece reaches below its bottom: above the obstacles by the lowest bottom, nothing
    // comes near them (the cutter's bottom is the clearance below the tip).
    if (!m.bases.empty()) {
        m.ceiling = m.bounds.max.z() - *std::min_element(m.bases.begin(), m.bases.end());
    }
}

ObstacleField::~ObstacleField() = default;
ObstacleField::ObstacleField(ObstacleField&&) noexcept = default;
ObstacleField& ObstacleField::operator=(ObstacleField&&) noexcept = default;

double ObstacleField::safeHeight(const Vec2& xy, std::size_t* piece) const {
    const Impl& m = *impl_;
    double best = -kInf;
    for (std::size_t i = 0; i < m.pieces.size(); ++i) {
        const double h = m.pieces[i].drop(xy, -kInf);
        if (h > -kInf && h - m.bases[i] > best) {
            best = h - m.bases[i];
            if (piece) {
                *piece = i;
            }
        }
    }
    return best;
}

double ObstacleField::ceiling() const noexcept {
    return impl_->ceiling;
}

double ObstacleField::reach() const noexcept {
    return impl_->reach;
}

const geom3d::Aabb3& ObstacleField::bounds() const noexcept {
    return impl_->bounds;
}

double ObstacleField::cutterReach() const noexcept {
    return impl_->cutterReach;
}

std::size_t ObstacleField::pieceCount() const noexcept {
    return impl_->pieces.size();
}

const std::string& ObstacleField::pieceName(std::size_t piece) const {
    return impl_->names.at(piece);
}

bool ObstacleField::isEmpty() const noexcept {
    return impl_->pieces.empty();
}

struct KeepOutMap::Impl {
    const ObstacleField* field = nullptr;
    geom2d::ScalarGrid grid; ///< The safe height; empty: nothing in reach.
    double tolerance = 0.0;  ///< How exactly the edges are located [mm].
    double margin = 0.0;
};

KeepOutMap::KeepOutMap(const ObstacleField& field, const geom2d::Aabb2& area, double margin,
                       CancelToken& cancel)
    : impl_(std::make_unique<Impl>()) {
    Impl& m = *impl_;
    m.field = &field;
    if (field.isEmpty() || area.isEmpty()) {
        return;
    }
    const geom3d::Aabb3& ob = field.bounds();
    const Vec2 reach = Vec2::Constant(field.reach());
    const Vec2 lo = (ob.min.head<2>() - reach).cwiseMax(area.min);
    const Vec2 hi = (ob.max.head<2>() + reach).cwiseMin(area.max);
    if (lo.x() >= hi.x() || lo.y() >= hi.y()) {
        return;
    }
    // Samples half the narrowest solid's reach apart at most, as avoidObstacles samples a path
    // (no obstacle fits between two), and no more than a few million of them.
    const double narrowest = std::max(field.cutterReach(), 0.05);
    double spacing = std::clamp(0.5 * narrowest, 0.1, 0.5);
    const Vec2 size = hi - lo;
    if (const double cells = size.x() * size.y() / (spacing * spacing); cells > 4e6) {
        spacing *= std::sqrt(cells / 4e6);
    }
    // A sample beyond each side, so the regions close inside the grid.
    geom2d::ScalarGrid& g = m.grid;
    g.origin = lo - Vec2::Constant(spacing);
    g.spacing = Vec2::Constant(spacing);
    g.nx = static_cast<int>(std::ceil(size.x() / spacing)) + 3;
    g.ny = static_cast<int>(std::ceil(size.y() / spacing)) + 3;
    g.values.assign(static_cast<std::size_t>(g.nx) * static_cast<std::size_t>(g.ny), 0.0);
    const double none = ob.min.z() - 1e6; // nothing in reach
    tbb::parallel_for(tbb::blocked_range<int>(0, g.ny), [&](const tbb::blocked_range<int>& rows) {
        for (int j = rows.begin(); j != rows.end(); ++j) {
            if (cancel.isCancelled()) {
                return;
            }
            for (int i = 0; i < g.nx; ++i) {
                const double h = field.safeHeight(g.point(i, j));
                g.values[static_cast<std::size_t>(j) * static_cast<std::size_t>(g.nx) +
                         static_cast<std::size_t>(i)] = h > -kInf ? h : none;
            }
        }
    });
    cancel.throwIfCancelled();
    // The grid finds the edges; each edge point is then located on the field to the tolerance,
    // on the outside, and where the region bulges past a chord between two by more, the point
    // across it is added (#317), tested along the chord so that corners are held too (#340).
    // A corner of angle a then lies no more than tolerance (1 + 1 / tan(a / 2)) outside the
    // edges (geom2d::isoRegions): they grow by that for a corner of 30 degrees, so obstacles'
    // corners down to 30 degrees are held (4.7 times the tolerance), and by the margin asked.
    m.tolerance = std::clamp(spacing / 32.0, 0.002, 0.01);
    m.margin = std::max(margin, 0.0) + (1.0 + 1.0 / std::tan(15.0 * kPi / 180.0)) * m.tolerance;
}

KeepOutMap::~KeepOutMap() = default;
KeepOutMap::KeepOutMap(KeepOutMap&&) noexcept = default;
KeepOutMap& KeepOutMap::operator=(KeepOutMap&&) noexcept = default;

geom2d::Regions KeepOutMap::at(double z) const {
    const Impl& m = *impl_;
    if (m.grid.values.empty() || z >= m.field->ceiling() ||
        *std::max_element(m.grid.values.begin(), m.grid.values.end()) <= z) {
        return {};
    }
    // Only the edge points are located on the field (bisection along the grid's edges where the
    // safe height crosses z, a test at each chord): interpolating instead put every edge on a
    // grid point where nothing is in reach on one side, a staircase along round obstacles.
    const ObstacleField& field = *m.field;
    const auto above = [&field, z](const Vec2& p) {
        return field.safeHeight(p) > z;
    };
    return geom2d::offset(geom2d::isoRegions(m.grid, z, above, m.tolerance, true), m.margin,
                          geom2d::ClipOptions{1e-3});
}

AvoidanceResult avoidObstacles(toolpath::Toolpath& path, const ObstacleField& field,
                               const AvoidanceParams& params, CancelToken& cancel) {
    using toolpath::FeedClass;
    using toolpath::Move;
    using toolpath::MoveKind;

    AvoidanceResult result;
    if (field.isEmpty() || path.moves.empty()) {
        return result;
    }
    if (toolpath::isMultiAxis(path)) {
        throw Error(ErrorCode::InvalidArgument, "obstacle avoidance needs a 3-axis toolpath");
    }
    // Obstacles are widened by at least the cutter's reach, so plateaus of the safe height are
    // at least twice that wide: samples half of it apart cannot step over one.
    const double step = std::clamp(0.5 * field.cutterReach(), 0.02, 1.0);
    const geom3d::Aabb3& ob = field.bounds();
    const double reach = field.reach();
    const double ceiling = field.ceiling();
    constexpr double kTol = 1e-4;

    auto safe = [&](const Vec2& xy) {
        return field.safeHeight(xy);
    };
    auto isFree = [&](const Vec3& p) {
        return p.z() >= safe(p.head<2>()) - kTol;
    };
    // What is left out: how high, and which solid of the tool is in the way there.
    auto leftOut = [&](const Vec3& p) {
        result.topLeftOut = std::max(result.topLeftOut, p.z());
        std::size_t piece = 0;
        if (field.safeHeight(p.head<2>(), &piece) > -kInf) {
            const std::string& name = field.pieceName(piece);
            if (std::find(result.parts.begin(), result.parts.end(), name) == result.parts.end()) {
                result.parts.push_back(name);
            }
        }
    };
    auto outOfReach = [&](const Vec2& a, const Vec2& b) {
        return std::max(a.x(), b.x()) < ob.min.x() - reach ||
               std::min(a.x(), b.x()) > ob.max.x() + reach ||
               std::max(a.y(), b.y()) < ob.min.y() - reach ||
               std::min(a.y(), b.y()) > ob.max.y() + reach;
    };
    auto farAway = [&](const Vec3& a, const Vec3& b) {
        return std::min(a.z(), b.z()) >= ceiling || outOfReach(a.head<2>(), b.head<2>());
    };
    auto samples = [&](double length) {
        return std::max(1, static_cast<int>(std::ceil(length / step)));
    };
    auto segmentFree = [&](const Vec3& a, const Vec3& b) {
        if (farAway(a, b)) {
            return true;
        }
        const int n = samples((b - a).norm());
        for (int i = 0; i <= n; ++i) {
            if (!isFree(a + (b - a) * (static_cast<double>(i) / n))) {
                return false;
            }
        }
        return true;
    };
    // The highest safe height along the straight XY line from a to b.
    auto neededAlong = [&](const Vec2& a, const Vec2& b) {
        if (outOfReach(a, b)) {
            return -kInf;
        }
        double need = -kInf;
        const int n = samples((b - a).norm());
        for (int i = 0; i <= n; ++i) {
            need = std::max(need, safe(a + (b - a) * (static_cast<double>(i) / n)));
        }
        return need;
    };

    toolpath::Toolpath out = path;
    out.moves.clear();
    Vec3 cur = path.start; // where the tool is
    if (!isFree(cur)) {
        cur.z() = safe(cur.head<2>()) + 1e-3;
        out.start = cur;
    }
    Vec3 pos = cur;      // where the original path is
    bool lifted = false; // the tool is not at `pos` (it stopped short of an obstacle)
    bool counted = true; // the current lift has been counted as a trimmed section
    // Lifted, the entry did not fit where the path came free: the rest of that free stretch is
    // left out too.
    bool noEntry = false;

    auto push = [&](const Move& m) {
        out.moves.push_back(m);
        cur = m.end;
    };
    auto rapid = [&](const Vec3& to) {
        if ((to - cur).norm() > 1e-9) {
            Move m;
            m.kind = MoveKind::Rapid;
            m.feedClass = FeedClass::Rapid;
            m.end = to;
            push(m);
        }
    };
    auto feedTo = [&](const Vec3& to, FeedClass feedClass, double rate) {
        Move m;
        m.kind = MoveKind::Linear;
        m.feedClass = feedClass;
        m.feedRate = rate;
        m.end = to;
        push(m);
    };
    // Over the obstacles from the tool's position to above the free point `to`, at least as
    // high as `to`: straight up (free above a free point), across, and down to it.
    auto over = [&](const Vec3& to) {
        const double level = std::max(
            {neededAlong(cur.head<2>(), to.head<2>()) + 1e-3, params.retract, cur.z(), to.z()});
        rapid({cur.x(), cur.y(), level});
        rapid({to.x(), to.y(), level});
        rapid(to);
    };

    // Where the original path is: the move being walked, and for an arc, its points after the
    // chord being walked (a re-entry ramps along what comes next).
    std::size_t moveAt = 0;
    const std::vector<Vec3>* arcPoints = nullptr;
    std::size_t arcNext = 0;
    // The original path on from `from` on the segment to `segmentEnd`, as far as it stays free
    // and at most `length` in XY: the rest of the segment, of its arc, and the feed moves after
    // it up to a rapid or a plunge.
    auto freeAhead = [&](const Vec3& from, const Vec3& segmentEnd, double length) {
        std::vector<Vec3> pts{from};
        double run = 0.0;
        // Adds the free part of the segment to `p`; false when the stretch ends there.
        auto add = [&](const Vec3& p) {
            const Vec3 a = pts.back();
            const int n = samples((p - a).norm());
            Vec3 last = a;
            for (int i = 1; i <= n; ++i) {
                const Vec3 q = a + (p - a) * (static_cast<double>(i) / n);
                if (!isFree(q)) {
                    if ((last - a).norm() > 1e-9) {
                        run += (last - a).head<2>().norm();
                        pts.push_back(last);
                    }
                    return false;
                }
                last = q;
            }
            run += (p - a).head<2>().norm();
            pts.push_back(p);
            return run < length;
        };
        if (!add(segmentEnd)) {
            return pts;
        }
        if (arcPoints) {
            for (std::size_t k = arcNext; k < arcPoints->size(); ++k) {
                if (!add((*arcPoints)[k])) {
                    return pts;
                }
            }
        }
        Vec3 prev = path.moves[moveAt].end;
        for (std::size_t j = moveAt + 1; j < path.moves.size(); ++j) {
            const Move& m = path.moves[j];
            if (m.kind == MoveKind::Linear && m.feedClass != FeedClass::Plunge) {
                if (!add(m.end)) {
                    return pts;
                }
            } else if (m.isArc()) {
                const std::vector<Vec3> arc =
                    toolpath::sampleArc(prev, m, std::max(params.chordTolerance, 1e-4));
                for (std::size_t k = 1; k < arc.size(); ++k) {
                    if (!add(arc[k])) {
                        return pts;
                    }
                }
            } else {
                break;
            }
            prev = m.end;
        }
        return pts;
    };
    // The ramp down to `to` along the free path `ahead` (from `to` on), from the feed height:
    // back and forth over it as many times as the angle takes. In the order it is cut, its
    // first point at the feed height; empty when it does not fit.
    auto rampDown = [&](const Vec3& to, const std::vector<Vec3>& ahead, const ReEntry& re) {
        std::vector<Vec3> ramp;
        std::vector<double> at{0.0}; // XY distance along `ahead` of each point
        for (std::size_t k = 1; k < ahead.size(); ++k) {
            at.push_back(at.back() + (ahead[k] - ahead[k - 1]).head<2>().norm());
        }
        const double total = at.back();
        if (re.rampAngle <= 0.0 || total < std::max(re.minRampLength, 1e-3)) {
            return ramp;
        }
        const double slope = std::tan(std::clamp(re.rampAngle, degToRad(0.1), degToRad(89.0)));
        const double run = (re.feedHeight - to.z()) / slope;
        // The point `ahead` at distance s, at the ramp's height there after `u` of the ramp.
        auto point = [&](double s, double u) {
            const auto it = std::upper_bound(at.begin(), at.end(), s);
            const std::size_t k = std::clamp<std::size_t>(it - at.begin(), 1, at.size() - 1);
            const double len = at[k] - at[k - 1];
            const double t = len > 1e-12 ? std::clamp((s - at[k - 1]) / len, 0.0, 1.0) : 1.0;
            Vec3 p = ahead[k - 1] + (ahead[k] - ahead[k - 1]) * t;
            p.z() = std::max(p.z(), std::min(to.z() + u * slope, re.feedHeight));
            return p;
        };
        // From `to` back up the ramp (u: ramp length from `to`), then reversed.
        ramp.push_back(to);
        for (int leg = 0; ramp.size() < 200000; ++leg) {
            const bool forward = leg % 2 == 0;
            const double legStart = leg * total;
            bool done = false;
            for (std::size_t i = 1; i < at.size() && !done; ++i) {
                const std::size_t k = forward ? i : at.size() - 1 - i;
                const double s = at[k];
                const double u = legStart + (forward ? s : total - s);
                if (u >= run) {
                    const double sEnd = forward ? run - legStart : total - (run - legStart);
                    ramp.push_back(point(sEnd, run));
                    done = true;
                } else {
                    ramp.push_back(point(s, u));
                }
            }
            if (done) {
                std::reverse(ramp.begin(), ramp.end());
                return ramp;
            }
        }
        return std::vector<Vec3>{};
    };
    // Back into the cut at the free point `to` of the segment to `segmentEnd`, as the operation
    // enters material: over the obstacles, down to the feed height and in by its entry. False
    // when the entry does not fit there (the tool stays where it is).
    auto reEnter = [&](const Vec3& to, const Vec3& segmentEnd) {
        if (!params.reEntry) {
            // Down from the retract height at the plunge feed.
            if (to.z() >= params.retract) {
                over(to);
            } else {
                over({to.x(), to.y(), params.retract});
                feedTo(to, FeedClass::Plunge, params.plungeFeed);
            }
            return true;
        }
        const ReEntry& re = *params.reEntry;
        constexpr double kEps = 1e-6;
        if (to.z() >= re.feedHeight - kEps) {
            over(to); // above the material
            return true;
        }
        if (re.entry == EntryKind::Plunge || to.z() >= re.materialTop - kEps) {
            over({to.x(), to.y(), re.feedHeight});
            feedTo(to, FeedClass::Plunge, params.plungeFeed);
            return true;
        }
        if (re.entry != EntryKind::Ramp) {
            return false; // a helix is not tried
        }
        const double slope = std::tan(std::clamp(re.rampAngle, degToRad(0.1), degToRad(89.0)));
        const double run = (re.feedHeight - to.z()) / slope;
        const std::vector<Vec3> ramp = rampDown(to, freeAhead(to, segmentEnd, run), re);
        if (ramp.empty()) {
            return false;
        }
        over(ramp.front());
        for (std::size_t k = 1; k < ramp.size(); ++k) {
            if ((ramp[k] - cur).norm() > 1e-9) {
                feedTo(ramp[k], FeedClass::Ramp, params.rampFeed);
            }
        }
        return true;
    };
    // Over the obstacles to the free point `to` of a rapid.
    auto linkTo = [&](const Vec3& to) {
        over(to);
    };
    // Stops short of an obstacle. A lift in a feed move counts as a trimmed section at once;
    // one in a rapid counts when a feed move is left out under it.
    auto lift = [&](bool inFeed) {
        lifted = true;
        noEntry = false;
        counted = inFeed;
        if (inFeed) {
            ++result.trimmedSections;
        }
    };

    // A straight feed move from `pos` to `b` with the feed class and rate of `proto`.
    auto feedSegment = [&](const Vec3& b, const Move& proto) {
        const Vec3 a = pos;
        Move line = proto;
        line.kind = MoveKind::Linear;
        if (!lifted && farAway(a, b)) {
            line.end = b;
            push(line);
            pos = b;
            return;
        }
        const double length = (b - a).norm();
        auto at = [&](double t) {
            return Vec3(a + (b - a) * t);
        };
        // The boundary between a free (tf) and a blocked (tb) parameter, on the free side.
        auto boundary = [&](double tf, double tb) {
            for (int it = 0; it < 50 && std::abs(tb - tf) * length > 1e-4; ++it) {
                const double tm = 0.5 * (tf + tb);
                (isFree(at(tm)) ? tf : tb) = tm;
            }
            return tf;
        };
        double blockedFrom = 0.0;
        const bool startFree = isFree(a);
        // Lifted on a lead-out, the cut it leads off was left out: it is not entered again
        // just to lead off it (a ramp down beside a wall the tool cannot reach, back and forth
        // over the lead's few millimetres, #403).
        const bool leadOut = proto.feedClass == FeedClass::LeadOut;
        if (lifted && startFree && !noEntry && !leadOut) {
            if (reEnter(a, b)) {
                lifted = false;
            } else {
                noEntry = true;
            }
        } else if (!lifted && !startFree) {
            lift(true); // cannot happen after a free end; stay on the safe side
        }
        if (lifted && !counted) {
            ++result.trimmedSections;
            counted = true;
        }
        const int n = samples(length);
        double prevT = 0.0;
        for (int i = 1; i <= n; ++i) {
            const double t = static_cast<double>(i) / n;
            const bool f = isFree(at(t));
            if (!lifted && !f) {
                const double tb = boundary(prevT, t);
                if ((at(tb) - cur).norm() > 1e-9) {
                    line.end = at(tb);
                    push(line);
                }
                lift(true);
                blockedFrom = tb;
                leftOut(at(t));
            } else if (lifted && !f) {
                noEntry = false; // blocked again: the next free point is tried
            } else if (lifted && f && !noEntry && !leadOut) {
                const double tf = boundary(t, prevT);
                if (reEnter(at(tf), b)) {
                    result.trimmedLength += (tf - blockedFrom) * length;
                    result.topLeftOut =
                        std::max({result.topLeftOut, at(blockedFrom).z(), at(tf).z()});
                    lifted = false;
                } else {
                    noEntry = true;
                }
            }
            prevT = t;
        }
        if (lifted) {
            result.trimmedLength += (1.0 - blockedFrom) * length;
            result.topLeftOut = std::max({result.topLeftOut, at(blockedFrom).z(), b.z()});
        } else if ((b - cur).norm() > 1e-9) {
            line.end = b;
            push(line);
        }
        pos = b;
    };

    for (moveAt = 0; moveAt < path.moves.size(); ++moveAt) {
        const Move& m = path.moves[moveAt];
        cancel.throwIfCancelled();
        arcPoints = nullptr;
        switch (m.kind) {
        case MoveKind::Rapid: {
            const Vec3 b = m.end;
            if (!lifted) {
                if (segmentFree(pos, b)) {
                    push(m);
                } else if (isFree(b)) {
                    linkTo(b);
                    ++result.raisedRapids;
                } else {
                    lift(false);
                }
            } else if (isFree(b)) {
                linkTo(b);
                lifted = false;
            }
            pos = b;
            break;
        }
        case MoveKind::Linear:
            feedSegment(m.end, m);
            break;
        case MoveKind::ArcCW:
        case MoveKind::ArcCCW: {
            const std::vector<Vec3> pts =
                toolpath::sampleArc(pos, m, std::max(params.chordTolerance, 1e-4));
            bool whole = !lifted;
            for (std::size_t k = 0; whole && k + 1 < pts.size(); ++k) {
                whole = segmentFree(pts[k], pts[k + 1]);
            }
            if (whole) {
                push(m);
                pos = m.end;
            } else {
                arcPoints = &pts;
                for (std::size_t k = 1; k < pts.size(); ++k) {
                    arcNext = k + 1;
                    feedSegment(pts[k], m);
                }
                arcPoints = nullptr;
            }
            break;
        }
        case MoveKind::Dwell:
            if (!lifted) {
                push(m);
            }
            break;
        case MoveKind::Probe:
            // Probing is not rerouted: a probe that meets the workholding stops (DL-0090).
            throw Error(ErrorCode::Unsupported, "probing moves are not rerouted around obstacles");
        case MoveKind::Cycle: {
            const toolpath::DrillCycle& cycle = path.cycles.at(static_cast<std::size_t>(m.cycle));
            if (const double reached = safe(m.end.head<2>()); cycle.bottomZ < reached - kTol) {
                ++result.skippedHoles;
                result.skippedHolesAt.push_back(m.end);
                std::size_t piece = 0;
                field.safeHeight(m.end.head<2>(), &piece);
                result.skippedHolePieces.push_back(field.pieceName(piece));
                leftOut(Vec3(m.end.x(), m.end.y(), reached));
                if (!lifted) {
                    lift(false);
                }
                pos = m.end;
                break;
            }
            // The cycle starts with a move across at the current height.
            const Vec3 above(m.end.x(), m.end.y(), cur.z());
            if (lifted || !segmentFree(cur, above)) {
                linkTo(m.end);
                lifted = false;
            }
            push(m);
            pos = m.end;
            break;
        }
        }
    }
    if (lifted) {
        rapid({cur.x(), cur.y(), std::max(cur.z(), pos.z())});
    }

    path = std::move(out);
    return result;
}

bool cutsMaterial(const toolpath::Toolpath& path) {
    constexpr double kLength = 1e-3; // [mm]
    Vec3 from = path.start;
    for (const toolpath::Move& m : path.moves) {
        if (m.kind == toolpath::MoveKind::Cycle) {
            return true;
        }
        if ((m.kind == toolpath::MoveKind::Linear || m.isArc()) &&
            m.feedClass == toolpath::FeedClass::Cut &&
            ((m.end - from).norm() > kLength || m.isArc())) {
            return true;
        }
        from = m.end;
    }
    return false;
}

std::string trimRefusal(const AvoidanceResult& result, bool emptied, bool holes,
                        std::string_view obstacle, const Transform3& toSetup) {
    // "tool shank" -> "shank": the tool part as the Fail message names it.
    const auto part = [](const std::string& piece) {
        return piece.rfind("tool ", 0) == 0 ? piece.substr(5) : piece;
    };
    if (holes && !result.skippedHolesAt.empty()) {
        // A canned cycle cannot be cut partway: a hole left out would be a hole the program
        // claims and does not make (#402).
        const Vec3 at = toSetup * result.skippedHolesAt.front();
        const std::size_t n = result.skippedHolesAt.size();
        return fmt::format("{} at X{:.3f} Y{:.3f} {} deeper than the tool reaches: the {} would "
                           "touch {}",
                           n == 1 ? std::string("The hole") : fmt::format("{} holes, the first", n),
                           at.x(), at.y(), n == 1 ? "is" : "are",
                           part(result.skippedHolePieces.front()), obstacle);
    }
    if (emptied) {
        // Nothing the operation is for is left: it must not pass as done (#402, #403).
        const std::string piece =
            result.parts.empty() ? std::string("tool") : part(result.parts.front());
        return fmt::format("Avoid / trim left nothing to cut: the {} would touch {}", piece,
                           obstacle);
    }
    return {};
}

} // namespace ocam::strategies
