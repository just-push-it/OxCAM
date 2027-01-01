// SPDX-FileCopyrightText: OxCAM contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#include "LevelStock.hpp"

#include <ocam/foundation/Units.hpp>
#include <ocam/geom2d/Clip.hpp>

#include <algorithm>
#include <cmath>
#include <span>

namespace ocam::strategies::detail {
namespace {

using geom2d::Regions;

/// Material no deeper than this is not chased [mm].
constexpr double kFilm = 0.01;
/// How far the depths are kept either side of an edge, in cells: the load's reading skips past as
/// much of the tool's edge as the stock's says is clear; of the level's own material only the
/// edge matters, and the traces look ahead to the walls.
constexpr double kStockBand = 10.0;
constexpr double kOwnBand = 2.5;
constexpr double kWallBand = 5.0;
/// Arcs are cut as straights this far apart in heading.
constexpr double kCutTurn = degToRad(6.0);

} // namespace

LevelScale::LevelScale(const LevelClearing& in, double chordTolerance)
    : tol(chordTolerance), coarse(std::max(chordTolerance, 0.01)), radius(in.toolRadius),
      minRadius(in.minPathRadius), box(in.area.bounds()) {
    const double width = in.maxEngagement
                             ? radius * (1.0 - std::cos(std::min(*in.maxEngagement, kPi)))
                             : in.stepover;
    cell = std::clamp(std::min(clearingCell(radius), width / 12.0), 0.03, 0.15);
    box.min -= Vec2::Constant(radius + 1.0);
    box.max += Vec2::Constant(radius + 1.0);
    step = std::max(cell, std::min(1.0, 0.1 * radius));
    inset = cell;
    gap = in.wallPass ? 0.5 * cell : 0.0;
    const double limit = in.maxEngagement.value_or(engagementAngle(in.stepover, radius));
    load = limit - std::min(degToRad(1.0), 0.25 * limit);
}

// -------------------------------------------------------------------------------- LevelStock

LevelStock::LevelStock(const LevelClearing& in, const LevelScale& scale)
    : radius_(scale.radius), cell_(scale.cell), cells_(scale.box, scale.cell),
      depth_(scale.box, scale.cell, kStockBand) {
    const geom2d::ClipOptions clip{scale.tol};
    // All a tool position can touch, up to the part's allowance (the rim the pass along the
    // walls is for included: in an acute corner the tool meets it on both sides).
    cells_.fill(geom2d::intersect(in.material, geom2d::offset({in.area}, radius_, clip), clip),
                true, scale.tol);
    const Regions standing =
        in.others.empty() ? in.material : geom2d::unite(in.material, in.others, clip);
    depth_.fill(rounded(standing, scale.tol), 0.1 * scale.tol);
    if (!in.others.empty()) {
        own_.emplace(scale.box, scale.cell, kOwnBand);
        own_->fill(rounded(in.material, scale.tol), 0.1 * scale.tol);
    }
    const int n = static_cast<int>(std::ceil(kPi * radius_ / (1.5 * cell_)));
    for (int k = 0; k <= n; ++k) {
        front_.push_back(radius_ * unit(kPi * k / n));
    }
    spacing_ = kPi * radius_ / n;
}

// The cells the tool's edge only passes through stay set: on them the stock errs toward too much.

bool LevelStock::cutAt(const Vec2& c, Log* log) {
    cells_.clearDisk(c, radius_ - 0.5 * cell_, log != nullptr ? &log->cells : nullptr);
    return depth_.cutAt(c, radius_, {kFilm, own()}, log != nullptr ? &log->depths : nullptr);
}

bool LevelStock::cutOn(const Vec2& a, const Vec2& b, Log* log) {
    cells_.clearOn(a, b, radius_ - 0.5 * cell_, log != nullptr ? &log->cells : nullptr);
    return depth_.cutOn(a, b, radius_, {kFilm, own()}, log != nullptr ? &log->depths : nullptr);
}

bool LevelStock::cutOn(const Pose& from, double turn, double length, const Vec2& to, Log* log) {
    const int parts = std::max(1, static_cast<int>(std::ceil(std::abs(turn) / kCutTurn)));
    bool cut = false;
    Vec2 a = from.p;
    for (int k = 1; k <= parts; ++k) {
        const double u = static_cast<double>(k) / parts;
        const Vec2 b = k == parts ? to : onArc(from, u * turn, u * length).p;
        cut = cutOn(a, b, log) || cut;
        a = b;
    }
    return cut;
}

void LevelStock::cutAlong(const std::vector<Vec2>& way) {
    for (std::size_t i = 0; i < way.size(); ++i) {
        if (i == 0) {
            cutAt(way[i]);
        } else {
            cutOn(way[i - 1], way[i]);
        }
    }
}

void LevelStock::undo(Log& log, const Log::Mark& from) {
    cells_.restore(std::span(log.cells).subspan(from.cells));
    log.cells.resize(from.cells);
    depth_.restore(log.depths, from.depths);
    log.depths.resize(from.depths);
}

bool LevelStock::meets(const Vec2& c) const {
    // (Touching the rim at a wall is not cutting.)
    const double reach = radius_ - 0.5 * cell_;
    return cells_.anyWithin(c, reach) || (own_ && depth_.anyWithin(c, reach, {kFilm, nullptr}));
}

LevelStock::Edge LevelStock::edgeAt(const Vec2& c, const Vec2& d, bool climb) {
    return {c, climb ? Vec2(d.y(), -d.x()) : Vec2(-d.y(), d.x()), d};
}

// Stock is read a fifth of a cell deeper than the field has it in `farthest` (the tip of a
// sliver between the nodes reads short), a tenth in `contact`.

/// Where stock starts on the edge between the samples `k0` (none, depth v0) and `k1` (stock, v1).
double LevelStock::crossing(const Edge& edge, double k0, double v0, double k1, double v1) const {
    const double n = static_cast<double>(front_.size() - 1);
    for (int it = 0; it < 2; ++it) {
        const double k = k0 + (k1 - k0) * (v0 / (v0 - v1));
        const double v = depth_.at(edge.at(radius_ * unit(kPi * k / n))) + 0.2 * cell_;
        if (v > 0.0) {
            k1 = k;
            v1 = v;
        } else {
            k0 = k;
            v0 = v;
        }
        if (!(v0 < v1)) {
            break;
        }
    }
    return v1 > v0 ? k0 + (k1 - k0) * (v0 / (v0 - v1)) : k1;
}

double LevelStock::farthest(const Vec2& c, const Vec2& d, bool climb) const {
    const Edge edge = edgeAt(c, d, climb);
    const double sliver = 0.2 * cell_;
    const auto depth = [&](int k) {
        return depth_.at(edge.at(front_[static_cast<std::size_t>(k)])) + sliver;
    };
    const double least = kFilm + sliver; // (what it must really be deep)
    const int n = static_cast<int>(front_.size()) - 1;
    // From the far side down, each time past all the field says is clear round the last place.
    int k = n;
    double before = depth(k);
    if (before > least) {
        return kPi;
    }
    while (k > 0) {
        const int skip = std::max(1, static_cast<int>((-before - 0.25 * cell_) / spacing_));
        const int j = std::max(0, k - skip);
        const double v = depth(j);
        if (v <= 0.0) {
            before = v;
            k = j;
            continue;
        }
        if (k - j > 1) {
            before = depth(j + 1);
        }
        // Stock: a piece of it deeper than a film?
        double peak = v;
        int low = j;
        while (peak <= least && low > 0) {
            const double w = depth(low - 1);
            if (w <= 0.0) {
                break;
            }
            peak = std::max(peak, w);
            --low;
        }
        if (peak > least) {
            const double at = before < 0.0 ? crossing(edge, j + 1, before, j, v) : j + 1;
            return kPi * at / n;
        }
        k = low;
        before = 0.0;
    }
    return 0.0;
}

double LevelStock::contact(const Vec2& c, const Vec2& d, bool climb) const {
    const Edge edge = edgeAt(c, d, climb);
    double sum = 0.0;
    double before = depth_.at(edge.at(front_[0])) + 0.1 * cell_;
    for (std::size_t k = 1; k < front_.size(); ++k) {
        const double v = depth_.at(edge.at(front_[k])) + 0.1 * cell_;
        if (before > 0.0 && v > 0.0) {
            sum += 1.0;
        } else if (before > 0.0 || v > 0.0) {
            sum += std::max(before, v) / (std::abs(before) + std::abs(v));
        }
        before = v;
    }
    return kPi * sum / static_cast<double>(front_.size() - 1);
}

bool LevelStock::ownWithin(const Vec2& c) const {
    return depth_.anyWithin(c, radius_, {kFilm, own()});
}

bool LevelStock::ownDeeperThan(const Vec2& p, double depth) const {
    return depth_.at(p) > depth && (!own_ || own_->at(p) > 0.0);
}

double LevelStock::area(const Log& log) const {
    return static_cast<double>(log.cells.size()) * cell_ * cell_;
}

// ---------------------------------------------------------------------------------- WallLine

WallLine::WallLine(const LevelClearing& in, const LevelScale& scale)
    : depth_(scale.box, scale.cell, kWallBand), cell_(scale.cell) {
    const geom2d::ClipOptions clip{scale.tol};
    Regions line = geom2d::offset({in.area}, -scale.inset, clip);
    depth_.fill(rounded(line, scale.tol), 0.1 * scale.tol);
    if (scale.minRadius > 0.0) {
        line = geom2d::offset(geom2d::offset(line, -scale.minRadius, clip), scale.minRadius, clip);
    }
    loops_ = wallLoops(line, scale.step, in.climb, scale.minRadius, scale.tol);
}

Vec2 WallLine::off(const Vec2& p) const {
    const Vec2 g(depth_.at(p + Vec2(cell_, 0.0)) - depth_.at(p - Vec2(cell_, 0.0)),
                 depth_.at(p + Vec2(0.0, cell_)) - depth_.at(p - Vec2(0.0, cell_)));
    const double n = g.norm();
    return n > 1e-9 ? Vec2(g / n) : Vec2(0.0, 0.0);
}

} // namespace ocam::strategies::detail
