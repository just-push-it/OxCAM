// SPDX-FileCopyrightText: OxCAM contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#include "ocam/toolpath/Compensation.hpp"

#include <Eigen/Geometry>
#include <algorithm>
#include <cmath>
#include <numbers>
#include <optional>
#include <vector>

namespace ocam::toolpath {
namespace {

constexpr double kPi = std::numbers::pi;
constexpr double kStill = 1e-9;        ///< A move shorter than this in plan stands still [mm].
constexpr double kSmoothCorner = 0.01; ///< Pieces that meet within this angle run on [rad].

Vec2 leftOf(const Vec2& t) {
    return {-t.y(), t.x()};
}

double angleOf(const Vec2& v) {
    return std::atan2(v.y(), v.x());
}

double wrapped(double a) {
    return std::remainder(a, 2.0 * kPi);
}

/// A programmed feed move that moves in plan.
struct Piece {
    bool arc = false;
    Vec2 from = Vec2::Zero();
    Vec2 to = Vec2::Zero();
    Vec2 startDir = Vec2::UnitX(); ///< Unit direction of travel.
    Vec2 endDir = Vec2::UnitX();
    Vec2 centre = Vec2::Zero();
    double sweep = 0.0;  ///< Arc: [rad], positive CCW.
    double offset = 0.0; ///< Arc: the tool centre's radius; negative: the arc is too tight for it.
};

Piece pieceOf(const Vec3& from, const Move& m, double side, double radius) {
    Piece p;
    p.from = from.head<2>();
    p.to = m.end.head<2>();
    if (!m.isArc()) {
        p.startDir = p.endDir = (p.to - p.from).normalized();
        return p;
    }
    p.arc = true;
    p.centre = m.center.head<2>();
    p.sweep = arcSweep(from, m);
    const double turn = p.sweep > 0.0 ? 1.0 : -1.0;
    p.startDir = turn * leftOf((p.from - p.centre).normalized());
    p.endDir = turn * leftOf((p.to - p.centre).normalized());
    p.offset = (p.from - p.centre).norm() - side * turn * radius;
    return p;
}

/// Where the offsets of `a` and `b`, run on past their ends, cross nearest to `corner`.
std::optional<Vec2> crossing(const Piece& a, const Vec2& onA, const Piece& b, const Vec2& onB,
                             const Vec2& corner) {
    if ((a.arc && a.offset <= kStill) || (b.arc && b.offset <= kStill)) {
        return std::nullopt;
    }
    std::vector<Vec2> found;
    const auto lineCircle = [&](const Vec2& p, const Vec2& dir, const Piece& circle) {
        const double along = (circle.centre - p).dot(dir);
        const Vec2 foot = p + along * dir;
        const double h2 = circle.offset * circle.offset - (circle.centre - foot).squaredNorm();
        if (h2 >= 0.0) {
            found.push_back(foot + std::sqrt(h2) * dir);
            found.push_back(foot - std::sqrt(h2) * dir);
        }
    };
    if (a.arc && b.arc) {
        const Vec2 d = b.centre - a.centre;
        const double dist = d.norm();
        if (dist > kStill) {
            // On the line through both crossings, square to the one through the centres.
            const double along =
                (dist * dist + a.offset * a.offset - b.offset * b.offset) / (2.0 * dist);
            const double h2 = a.offset * a.offset - along * along;
            if (h2 >= 0.0) {
                const Vec2 u = d / dist;
                found.push_back(a.centre + along * u + std::sqrt(h2) * leftOf(u));
                found.push_back(a.centre + along * u - std::sqrt(h2) * leftOf(u));
            }
        }
    } else if (a.arc) {
        lineCircle(onB, b.startDir, a);
    } else if (b.arc) {
        lineCircle(onA, a.endDir, b);
    } else {
        const double cross = a.endDir.x() * b.startDir.y() - a.endDir.y() * b.startDir.x();
        const Vec2 d = onB - onA;
        if (std::abs(cross) > kStill) {
            found.push_back(onA +
                            (d.x() * b.startDir.y() - d.y() * b.startDir.x()) / cross * a.endDir);
        }
    }
    if (found.empty()) {
        return std::nullopt;
    }
    return *std::ranges::min_element(found, {},
                                     [&](const Vec2& p) { return (p - corner).squaredNorm(); });
}

/// `path` with the tool along +Z, compensated. `untilRapid`: the offset stays on along a lead-out,
/// up to the rapid, or goes off along a move that ends it, `tip` on from the point it holds.
Toolpath compensatedInPlan(const Toolpath& path, double radius, bool untilRapid = false,
                           const Vec2& tip = Vec2::Zero()) {
    const double side = path.compensation == Compensation::Left ? 1.0 : -1.0;
    Toolpath out = path;
    out.compensation = Compensation::None;
    out.moves.clear();
    std::vector<std::size_t> starts;
    starts.reserve(path.moves.size() + 1);

    const auto stays = [](const Vec3& from, const Move& m) {
        return !m.isArc() && (m.end - from).head<2>().norm() <= kStill;
    };
    // The next move of the compensated run after move `i`, which ends at `from`.
    const auto next = [&](std::size_t i, Vec3 from) -> std::optional<Piece> {
        for (std::size_t k = i + 1; k < path.moves.size(); ++k) {
            const Move& m = path.moves[k];
            if (m.kind == MoveKind::Dwell) {
                continue;
            }
            if ((m.kind != MoveKind::Linear && !m.isArc()) || m.endsCompensation) {
                return std::nullopt;
            }
            if (!stays(from, m)) {
                return pieceOf(from, m, side, radius);
            }
            from = m.end;
        }
        return std::nullopt;
    };

    bool on = false;
    Vec3 programmed = path.start;
    Vec2 shift = Vec2::Zero(); ///< From the programmed point to the tool's centre.
    const auto shifted = [&](const Vec3& p) {
        return Vec3(p.x() + shift.x(), p.y() + shift.y(), p.z());
    };
    const auto lineTo = [&](Move m, const Vec3& end) {
        m.kind = MoveKind::Linear;
        m.plane = ArcPlane::XY;
        m.center = Vec3::Zero();
        m.end = end;
        out.moves.push_back(m);
    };
    // Round `centre` from `from` by `sweep` to `end`; more than most of a turn as two arcs, so
    // that rounding cannot make a full circle of nothing.
    const auto arcTo = [&](Move m, const Vec2& centre, const Vec3& from, double sweep,
                           const Vec3& end) {
        m.kind = sweep > 0.0 ? MoveKind::ArcCCW : MoveKind::ArcCW;
        m.plane = ArcPlane::XY;
        m.center = Vec3(centre.x(), centre.y(), from.z());
        if (std::abs(sweep) > 1.5 * kPi) {
            const Vec2 half = centre + Eigen::Rotation2Dd(0.5 * sweep) * (from.head<2>() - centre);
            m.end = Vec3(half.x(), half.y(), 0.5 * (from.z() + end.z()));
            out.moves.push_back(m);
            m.center.z() = m.end.z();
        }
        m.end = end;
        out.moves.push_back(m);
    };

    for (std::size_t i = 0; i < path.moves.size(); ++i) {
        const Move& m = path.moves[i];
        starts.push_back(out.moves.size());
        if (m.kind == MoveKind::Dwell) {
            out.moves.push_back(m);
            continue;
        }
        const bool feeds = m.kind == MoveKind::Linear || m.isArc();
        if (!feeds || stays(programmed, m)) {
            // G40 goes with the rapid: the offset comes off with its first move across.
            on = on && feeds;
            if (!stays(programmed, m)) {
                shift = Vec2::Zero();
            }
            Move moved = m;
            moved.end = shifted(m.end);
            out.moves.push_back(moved);
            programmed = m.end;
            continue;
        }
        const std::optional<Piece> after = next(i, m.end);
        if (!on) {
            // It cannot start on an arc, and is off again after the lead-out line: as programmed.
            if (m.isArc() || m.ofArc || !compensationStarts(programmed, m.end, m.feedClass)) {
                if (shift.norm() > kStill) {
                    shift = Vec2::Zero();
                    lineTo(m, programmed);
                }
                out.moves.push_back(m);
            } else {
                on = true;
                const Vec2 dir =
                    after ? after->startDir : pieceOf(programmed, m, side, radius).endDir;
                shift = side * radius * leftOf(dir);
                lineTo(m, shifted(m.end));
            }
            programmed = m.end;
            continue;
        }

        if (m.endsCompensation) {
            on = false;
            shift = Vec2::Zero();
            lineTo(m, Vec3(m.end.x() + tip.x(), m.end.y() + tip.y(), m.end.z()));
            programmed = m.end;
            continue;
        }
        if (!untilRapid && m.kind == MoveKind::Linear && !m.ofArc &&
            compensationEnds(programmed, m.end, m.feedClass)) {
            // G40 on the lead-out line: the offset comes off along it.
            on = false;
            shift = Vec2::Zero();
            lineTo(m, m.end);
            programmed = m.end;
            continue;
        }

        const Piece piece = pieceOf(programmed, m, side, radius);
        const Vec3 from = shifted(programmed);
        const Vec2 corner = piece.to;
        const Vec2 offA = side * radius * leftOf(piece.endDir);
        const Vec2 offB = after ? Vec2(side * radius * leftOf(after->startDir)) : offA;
        const double cross =
            after ? piece.endDir.x() * after->startDir.y() - piece.endDir.y() * after->startDir.x()
                  : 0.0;
        const double dot = after ? piece.endDir.dot(after->startDir) : 1.0;
        const double turn = std::atan2(cross, dot);
        Vec2 end = corner + offA;
        bool roll = false;
        bool step = false;
        if (std::abs(turn) < kSmoothCorner) {
            // An arc's end stays on its offset circle: across to the next piece's start, unless
            // they are one point but for rounding.
            step = after && (piece.arc || after->arc) && (offB - offA).norm() > 1e-3;
            end = step ? end : Vec2(corner + (offA + offB) / (1.0 + dot));
        } else if (side * cross > 0.0 && kPi - std::abs(turn) > kSmoothCorner) {
            // Inside corner: as far as both walls let it.
            const auto at = crossing(piece, corner + offA, *after, corner + offB, corner);
            step = !at;
            end = at.value_or(end);
        } else {
            roll = true;
        }
        const Vec3 to(end.x(), end.y(), m.end.z());
        if (piece.arc) {
            const double flip = piece.offset < 0.0 ? kPi : 0.0;
            const auto moved = [&](const Vec2& now, const Vec2& before) {
                return wrapped(angleOf(now - piece.centre) + flip - angleOf(before - piece.centre));
            };
            if (std::abs(piece.offset) <= 1e-6) {
                lineTo(m, to);
            } else {
                const double sweep =
                    piece.sweep - moved(from.head<2>(), piece.from) + moved(end, piece.to);
                if (std::abs(sweep * piece.offset) <= 1e-9) {
                    lineTo(m, to);
                } else {
                    arcTo(m, piece.centre, from, sweep, to);
                }
            }
        } else {
            lineTo(m, to);
        }
        const Vec2 on2 = corner + offB;
        if (roll) {
            // The way that keeps the tool on its side, however far round.
            const double away = side * cross > 0.0 ? 2.0 * kPi - std::abs(turn) : std::abs(turn);
            arcTo(m, corner, to, -side * away, Vec3(on2.x(), on2.y(), m.end.z()));
            end = on2;
        } else if (step) {
            lineTo(m, Vec3(on2.x(), on2.y(), m.end.z()));
            end = on2;
        }
        shift = end - corner;
        programmed = m.end;
    }
    starts.push_back(out.moves.size());
    remapHits(out.fixtureHits, starts);
    return out;
}

} // namespace

bool compensationStarts(const Vec3& from, const Vec3& to, FeedClass feedClass) {
    const bool level = std::abs(to.z() - from.z()) <= kStill;
    return (to - from).head<2>().norm() > kStill && feedClass != FeedClass::LeadOut &&
           (level || feedClass != FeedClass::LeadIn);
}

bool compensationEnds(const Vec3& from, const Vec3& to, FeedClass feedClass) {
    return (to - from).head<2>().norm() > kStill && feedClass == FeedClass::LeadOut &&
           std::abs(to.z() - from.z()) <= kStill;
}

Toolpath compensatedByControl(const Toolpath& path, double radius) {
    if (path.compensation == Compensation::None || path.isTurning() || path.moves.empty()) {
        return path;
    }
    if (radius <= 0.0 || path.wearOnly) {
        Toolpath out = path;
        out.compensation = Compensation::None;
        out.wearOnly = false;
        return out;
    }
    // The compensated plane is the one across the tool (3+2 operations tilt it).
    const Vec3 axis = axisBefore(path, 0).normalized();
    if ((axis - Vec3::UnitZ()).norm() < 1e-9) {
        return compensatedInPlan(path, radius);
    }
    Transform3 upright = Transform3::Identity();
    upright.linear() = Eigen::Quaterniond::FromTwoVectors(axis, Vec3::UnitZ()).toRotationMatrix();
    return transformed(compensatedInPlan(transformed(path, upright), radius), upright.inverse());
}

Toolpath noseByControl(const Toolpath& path, double radius) {
    if (path.compensation == Compensation::None || !path.isTurning() || path.moves.empty()) {
        return path;
    }
    // The lathe plane as the plan: Z along X, the radius along Y.
    Toolpath plan = path;
    plan.tipQuadrant = 0;
    plan.start = Vec3(path.start.z(), path.start.x(), 0.0);
    for (Move& m : plan.moves) {
        m.end = Vec3(m.end.z(), m.end.x(), 0.0);
    }
    // The compensated moves are the nose's centre: back to the tip a turning toolpath holds.
    const Vec2 tip((path.tipQuadrant == 1 || path.tipQuadrant == 4 ? -radius : radius),
                   (path.tipQuadrant == 1 || path.tipQuadrant == 2 ? -radius : radius));
    const Toolpath nose = compensatedInPlan(plan, radius, true, tip);
    Toolpath out = nose;
    out.tipQuadrant = path.tipQuadrant;
    out.start = path.start;
    out.moves.clear();
    Vec3 from = nose.start;
    for (const Move& m : nose.moves) {
        const bool feeds = m.kind == MoveKind::Linear || m.isArc();
        // A nose rolled round a corner, as chords.
        const double sweep = m.isArc() ? arcSweep(from, m) : 0.0;
        const int chords = m.isArc() ? 1 + static_cast<int>(std::abs(sweep) / 0.05) : 1;
        for (int k = 1; k <= chords; ++k) {
            Move moved = m;
            Vec2 at = m.end.head<2>();
            if (k < chords) {
                const Vec2 centre = m.center.head<2>();
                at = centre + Eigen::Rotation2Dd(sweep * k / chords) * (from.head<2>() - centre);
            }
            at -= feeds ? tip : Vec2::Zero();
            moved.end = Vec3(at.y(), 0.0, at.x());
            if (m.isArc()) {
                moved.kind = MoveKind::Linear;
                moved.center = Vec3::Zero();
            }
            out.moves.push_back(moved);
        }
        from = m.end;
    }
    return out;
}

} // namespace ocam::toolpath
