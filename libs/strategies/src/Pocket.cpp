// SPDX-FileCopyrightText: OxCAM contributors
// SPDX-License-Identifier: GPL-3.0-or-later
//
// 2D pocket: contour-parallel offset loops, innermost first, with helix / ramp / plunge entry
// and residual clean-up. See docs/design-log/0007 (method after Held, 1991), and 0132 for floors
// at different heights, 0152 for open sides and rounded feet.

#include "Clearing.hpp"
#include "Internal.hpp"
#include "PocketRoom.hpp"
#include "ocam/strategies/Strategies.hpp"
#include "ocam/strategies/Surface.hpp"

#include <ocam/geom2d/Clip.hpp>
#include <ocam/geom2d/PathOps.hpp>

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <functional>
#include <iterator>
#include <limits>
#include <map>
#include <numeric>
#include <optional>
#include <utility>

namespace ocam::strategies {
namespace {

/// Areas with fewer points (#371): their loops thinned to within `eps`, then grown by `eps`
/// (`grow`, which takes in all of each area again: for an area the tool must keep out of) or
/// shrunk by `eps` (which leaves only what was in it: for an area the tool may go). Traced on the
/// drop cutter's grid, a level's outline of the part has a point every grid spacing, along
/// straight walls too, and the offsets that build on it (a level's material, the pieces of tool
/// centres, the clearing's fronts) add more at each corner: about 11,000 points to a piece on a
/// pocket with two posts, where every offset of it took about a second.
geom2d::Regions thinned(const geom2d::Regions& regions, double eps, bool grow,
                        const geom2d::ClipOptions& clip) {
    geom2d::Regions thin;
    for (const geom2d::Region& region : regions) {
        geom2d::Region t{
            geom2d::Polyline::fromPoints(
                geom2d::thinLoop(region.outer.discretize(clip.chordTolerance), eps), true),
            {}};
        for (const geom2d::Polyline& hole : region.holes) {
            t.holes.push_back(geom2d::Polyline::fromPoints(
                geom2d::thinLoop(hole.discretize(clip.chordTolerance), eps), true));
        }
        thin.push_back(std::move(t));
    }
    if (!grow) {
        return geom2d::offset(thin, -eps, clip);
    }
    // Mitred corners stand outside the round ones: still all of the area, with no arcs to add
    // points.
    geom2d::ClipOptions mitred = clip;
    mitred.join = geom2d::JoinStyle::Miter;
    return geom2d::offset(thin, eps, mitred);
}

using geom2d::Polyline;
using geom2d::Region;
using geom2d::Regions;
using toolpath::FeedClass;

/// Looks at the moves of `tp` from `checked` on for the first feed move at a feed of 0, as
/// generating does once the toolpath is done (ADR-0004): a link, at a link feed of 0, throws
/// ZeroLinkFeed now, before the rest of the roughing is computed (#412). Any other is left for
/// that check to name, and nothing more is looked at.
void refuseZeroLinkFeed(const toolpath::Toolpath& tp, std::size_t& checked, const Context& ctx) {
    if (ctx.feeds.link > 0.0) {
        return;
    }
    for (; checked < tp.moves.size(); ++checked) {
        const toolpath::Move& m = tp.moves[checked];
        if ((m.kind == toolpath::MoveKind::Linear || m.isArc()) && m.feedRate <= 0.0) {
            if (m.feedClass == FeedClass::Link) {
                throw ZeroLinkFeed();
            }
            checked = std::numeric_limits<std::size_t>::max();
            return;
        }
    }
}

struct Node {
    Region region; ///< Area enclosed by this node's loops (tool-centre space).
    int parent = -1;
    std::vector<int> children;
    std::vector<Polyline> loops; ///< Cutting loops: holes first, outer last.
};

/// Offset loops of a tool-centre area and the order to cut them: a node's children (its
/// inside) before the node itself, so every loop cuts at most one stepover of new material.
struct LoopTree {
    std::vector<Node> nodes;
    std::vector<int> order;
};

/// With `coverRadius` > 0 (the radius a pass covers to each side: a flat bottom's), bands are
/// closed: offsets a whole stepover apart leave the last loops from either side of a band up to
/// two stepovers apart, and where a node's region holds points farther than that from its own
/// loop and from its children's, a loop half a stepover in is added between them. (With the
/// stepover at most twice the cover radius that covers everything.)
LoopTree buildLoopTree(const Regions& centreArea, double stepover, bool climb, double tol,
                       CancelToken& cancel, double coverRadius = 0.0) {
    const geom2d::ClipOptions clip{tol};
    LoopTree tree;
    std::vector<int> previousLevel;
    // Level k is the area shrunk by k stepovers. A ragged area (a 3D flat's, from the drop cutter)
    // shrunk far in one go takes Clipper minutes: its notches each put a round corner on every
    // level. Shrunk by one stepover the notches are gone, so the first level is thinned to half
    // the tolerance once and the others are shrunk from it, each in one go: thinning each level
    // from the one before moved the loops a little more every level (#491).
    Regions level;
    Regions first;
    for (int k = 0; k < 100000; ++k) {
        cancel.throwIfCancelled();
        if (k == 0) {
            level = centreArea;
        } else if (k == 1) {
            first = geom2d::simplify(geom2d::offset(centreArea, -stepover, clip), 0.5 * tol, clip);
            level = first;
        } else {
            level = geom2d::offset(first, -(k - 1) * stepover, clip);
        }
        if (level.empty()) {
            break;
        }
        std::vector<int> current;
        for (const Region& region : level) {
            Node node;
            node.region = region;
            const Vec2 inside = geom2d::interiorPoint(region, tol);
            for (int parent : previousLevel) {
                if (tree.nodes[static_cast<std::size_t>(parent)].region.contains(inside, tol)) {
                    node.parent = parent;
                    break;
                }
            }
            auto prepare = [&](const Polyline& loop) {
                Polyline fitted = geom2d::fitArcs(loop.discretize(tol), true, 2.0 * tol);
                // Region orientation (outer CCW, holes CW) keeps the wall on the right: climb.
                if (!climb) {
                    fitted.reverse();
                }
                return fitted;
            };
            for (const Polyline& hole : region.holes) {
                node.loops.push_back(prepare(hole));
            }
            node.loops.push_back(prepare(region.outer));
            const int id = static_cast<int>(tree.nodes.size());
            if (node.parent >= 0) {
                tree.nodes[static_cast<std::size_t>(node.parent)].children.push_back(id);
            }
            tree.nodes.push_back(std::move(node));
            current.push_back(id);
        }
        previousLevel = std::move(current);
    }
    if (coverRadius > 0.0) {
        const auto prepare = [&](const Polyline& loop) {
            Polyline fitted = geom2d::fitArcs(loop.discretize(tol), true, 2.0 * tol);
            if (!climb) {
                fitted.reverse();
            }
            return fitted;
        };
        const std::size_t original = tree.nodes.size();
        for (std::size_t id = 0; id < original; ++id) {
            cancel.throwIfCancelled();
            const Region region = tree.nodes[id].region;
            const std::vector<int> children = tree.nodes[id].children;
            // Points of the region out of the node's own loop's reach and of its children's.
            Regions out = geom2d::offset(Regions{region}, -coverRadius, clip);
            if (out.empty()) {
                continue;
            }
            Regions inner;
            for (int child : children) {
                inner.push_back(tree.nodes[static_cast<std::size_t>(child)].region);
            }
            if (!inner.empty()) {
                out = geom2d::subtract(out, geom2d::offset(inner, coverRadius, clip), clip);
            }
            out = geom2d::offset(geom2d::offset(out, -tol, clip), tol, clip);
            if (geom2d::totalArea(out) < 1e-3) {
                continue;
            }
            const Regions half = geom2d::offset(Regions{region}, -0.5 * stepover, clip);
            if (half.empty()) {
                continue;
            }
            // The half-step pieces become the node's children, its children theirs (each child,
            // a whole stepover in, lies in one of them).
            std::vector<int> pieces;
            for (const Region& piece : half) {
                Node node;
                node.region = piece;
                node.parent = static_cast<int>(id);
                for (const Polyline& hole : piece.holes) {
                    node.loops.push_back(prepare(hole));
                }
                node.loops.push_back(prepare(piece.outer));
                pieces.push_back(static_cast<int>(tree.nodes.size()));
                tree.nodes.push_back(std::move(node));
            }
            for (int child : children) {
                Node& c = tree.nodes[static_cast<std::size_t>(child)];
                const Vec2 inside = geom2d::interiorPoint(c.region, tol);
                int into = pieces.front();
                for (int piece : pieces) {
                    if (tree.nodes[static_cast<std::size_t>(piece)].region.contains(inside, tol)) {
                        into = piece;
                        break;
                    }
                }
                c.parent = into;
                tree.nodes[static_cast<std::size_t>(into)].children.push_back(child);
            }
            tree.nodes[id].children = pieces;
        }
    }
    std::function<void(int)> visit = [&](int id) {
        for (int child : tree.nodes[static_cast<std::size_t>(id)].children) {
            visit(child);
        }
        tree.order.push_back(id);
    };
    for (int id = 0; id < static_cast<int>(tree.nodes.size()); ++id) {
        if (tree.nodes[static_cast<std::size_t>(id)].parent < 0) {
            visit(id);
        }
    }
    return tree;
}

class PocketCutter {
public:
    PocketCutter(toolpath::PathBuilder& b, const PocketParams& p, const Context& ctx,
                 const Regions& allowed, double retract)
        : b_(b), p_(p), ctx_(ctx), allowed_(&allowed), retract_(retract),
          r_(ctx.tool.mill.diameter / 2.0) {}

    /// Opt-in behaviour for flat area finishing; the defaults keep pocketing and roughing as
    /// they are.
    struct Options {
        /// Links at depth longer than this lift and enter again.
        double maxLink = std::numeric_limits<double>::infinity();
        /// Moves to a loop of the same connected area hop at the approach height instead of the
        /// retract height.
        bool lowHops = false;
        /// For a region's outer loop: a point outside the stock to plunge at and the point of
        /// the loop to feed to from there. Regions with one are cut from the outside in.
        std::function<std::optional<std::pair<Vec2, Vec2>>(const Polyline& loop)> sideEntry;
        /// Clean-up loops (`uncut` false) enter by a plunge: the floor around them is cut.
        bool plungeCleanup = false;
        /// Material that may stand above the level: the height an entry from above (helix, ramp
        /// or plunge) with the tool centre at a point starts from, clear of it. Entries start
        /// at the highest such height over their path (and at least the approach height), and
        /// ramp down from there; low hops pass above it. Unset: entries start at the approach
        /// height. Entries from the side, in air or into a slot already cut, do not use it.
        std::function<double(const Vec2& centre)> entryHeight;
        /// Flat area finishing: the connected areas one at a time, the nearest first, and in an
        /// area cut from the inside out the nearest loop whose way in is cut (the loops inside
        /// it that it borders on), not only once the whole area inside it is: around a post the
        /// loops follow one another out, instead of each alternating with one along the outer
        /// wall (#435).
        bool nearestFirst = false;
        /// Where the helix does not fit it shrinks as little as it has to, down to this; unset: it
        /// does not shrink.
        std::optional<double> minHelixRadius;
    };
    void setOptions(Options options) { opt_ = std::move(options); }

    /// Tool centres the clean-up (`uncut` false) does not cross on its links at depth: the area
    /// an earlier cut() of the level left uncut.
    void setKeepOut(Regions keepOut) { keepOut_ = std::move(keepOut); }

    /// The tool-centre area of the level to come (its passes, entries and links), when it is
    /// not the whole pocket's (the places obstacles forbid at its height, DL-0034). It must
    /// outlive the cuts.
    void setAllowed(const Regions& allowed) { allowed_ = &allowed; }

    /// The ways in through the open sides of the level to come (DL-0152), which go before the
    /// entry the parameters choose; null: none. It must outlive the cuts.
    void setRoom(const detail::LevelRoom* room) { room_ = room; }

    /// Tool centres over what the level before has cleared: where the way to the next level's first
    /// entry stays in it the tool crosses at the level's approach height, not the retract height.
    void setClearWay(Regions clear) { clearWay_ = std::move(clear); }

    /// Cuts all loops of `tree` at height z. With `uncut` the innermost loops enter fresh
    /// material by the entry the parameters choose (helix, ramp or plunge) and by no other: a
    /// loop it cannot enter is left uncut, and so is what can only be reached through it. A loop
    /// next to one already cut at this depth may also go down into that slot. Otherwise
    /// (`uncut` false) the area is assumed mostly cleared (clean-up) and entries ramp along the
    /// loop, or plunge where it is too short.
    ///
    /// Returns the tool-centre area of the loops left uncut, which a clean-up must not enter.
    ///
    /// Z-level roughing and rest machining pass `plungeForbidden` (tool centres that would
    /// touch material at or above this level). A region whose outer loop reaches outside that
    /// zone (open to the side) is then cut from the outside in and entered by a plunge in air; a
    /// closed region (a pocket) is cut from the inside out and entered like a pocket, by the
    /// chosen entry.
    ///
    /// With `material` (the material of this level), loops of open regions that do not reach it
    /// are not followed: the tool plunges at their air point and steps on to the next loop.
    Regions cut(const LoopTree& tree, double z, double approachZ, bool uncut,
                const Regions* plungeForbidden = nullptr, const Regions* material = nullptr) {
        const double tol = ctx_.chordTolerance;
        const double d = 2.0 * r_;
        const bool climb = p_.direction == CutDirection::Climb;
        const double rampTan = std::tan(std::clamp(p_.rampAngle, degToRad(0.1), degToRad(45.0)));
        int lastNode = -1;
        // Per node and loop: the tool has gone round it at this depth (or it lies all in air).
        std::vector<std::vector<char>> clear(tree.nodes.size());
        for (std::size_t k = 0; k < tree.nodes.size(); ++k) {
            clear[k].assign(tree.nodes[k].loops.size(), 0);
        }
        const auto anyClear = [&](int n) {
            const auto& loops = clear[static_cast<std::size_t>(n)];
            return std::any_of(loops.begin(), loops.end(), [](char c) { return c != 0; });
        };
        std::vector<int> left; // Nodes with a loop left uncut.
        const Regions cleanupLinkArea =
            uncut || keepOut_.empty() ? *allowed_ : geom2d::subtract(*allowed_, keepOut_, {tol});
        for (const Step& step : cuttingOrder(tree, plungeForbidden)) {
            ctx_.cancel.throwIfCancelled();
            const int id = step.node;
            const std::size_t loopIndex = step.loop;
            const bool outsideIn = step.outsideIn;
            const Node& node = tree.nodes[static_cast<std::size_t>(id)];
            const auto done = [&] {
                clear[static_cast<std::size_t>(id)][loopIndex] = 1;
                lastNode = id;
            };
            // Above an entry point, at `entryZ` (the approach height unless the entry starts above
            // material): within the same connected area a low hop just above this level and the
            // material on the way (with lowHops), otherwise over the retract height.
            const auto approach = [&](const Vec2& xy, double entryZ) {
                const Vec3 here = b_.position();
                if (!clearWay_.empty() && here.z() < retract_ - 1e-9) {
                    const Regions way = std::exchange(clearWay_, {});
                    const double across = std::max(approachZ, here.z());
                    if (entryZ <= across + 1e-9 && across < retract_ - 1e-9 &&
                        geom2d::segmentInside(way, here.head<2>(), xy, tol)) {
                        b_.retractTo(across);
                        b_.rapid(Vec3(xy.x(), xy.y(), across));
                        b_.rapid(Vec3(xy.x(), xy.y(), entryZ));
                        return;
                    }
                }
                if (opt_.lowHops && here.z() <= approachZ + 1e-9) {
                    int top = id;
                    while (tree.nodes[static_cast<std::size_t>(top)].parent >= 0) {
                        top = tree.nodes[static_cast<std::size_t>(top)].parent;
                    }
                    const Regions hopArea =
                        geom2d::offset(Regions{tree.nodes[static_cast<std::size_t>(top)].region},
                                       4.0 * tol, {tol});
                    if (geom2d::segmentInside(hopArea, here.head<2>(), xy, tol)) {
                        const double hopZ =
                            std::max(entryZ, entryHeightOver(densify({here.head<2>(), xy}, false),
                                                             approachZ));
                        b_.retractTo(hopZ);
                        b_.rapid(Vec3(xy.x(), xy.y(), hopZ));
                        b_.rapid(Vec3(xy.x(), xy.y(), entryZ));
                        return;
                    }
                }
                b_.rapidAbove(xy, retract_, entryZ);
            };
            {
                const Polyline loop =
                    geom2d::restartAtNearest(node.loops[loopIndex], b_.position().head<2>());
                const Vec2 start = loop.vertices().front().p;
                const int lastParent =
                    lastNode >= 0 ? tree.nodes[static_cast<std::size_t>(lastNode)].parent : -1;
                // From the outside in, the parent's loop has cleared the band its children and
                // their siblings start from.
                const bool continuing =
                    lastNode >= 0 &&
                    (lastNode == id || lastParent == id ||
                     (outsideIn && (node.parent == lastNode ||
                                    (node.parent >= 0 && lastParent == node.parent))));
                // Links start and end on arc-fitted loops, which may lie a hair outside their
                // regions: test against the region grown by a few tolerances.
                const Regions linkArea =
                    outsideIn ? geom2d::offset(
                                    Regions{tree.nodes[static_cast<std::size_t>(
                                                           node.parent >= 0 ? node.parent : id)]
                                                .region},
                                    4.0 * tol, {tol})
                              : (uncut ? geom2d::offset(Regions{node.region}, 4.0 * tol, {tol})
                                       : cleanupLinkArea);
                // From the outside in the inside is still uncut: only short links stay down
                // (about a stepover; more at corners), longer ones enter again.
                const double stepover = p_.stepoverRatio * d;
                const double linkLength = (b_.position().head<2>() - start).norm();
                const bool shortLink = (!outsideIn || linkLength <= 2.0 * stepover + tol) &&
                                       linkLength <= opt_.maxLink;
                if ((continuing || !uncut) && shortLink && std::abs(b_.position().z() - z) < 1e-9 &&
                    geom2d::segmentInside(linkArea, b_.position().head<2>(), start, tol)) {
                    // Step across to the next loop through at most one stepover of material.
                    b_.feed(Vec3(start.x(), start.y(), z), FeedClass::Cut, ctx_.feeds.cut);
                    b_.follow(loop, z, FeedClass::Cut, ctx_.feeds.cut);
                    done();
                    continue;
                }
                if (outsideIn) {
                    // An open flat: plunge outside the stock and feed in to the outer loop.
                    const bool rootOuter = node.parent < 0 && loopIndex + 1 == node.loops.size();
                    if (const auto side = !plungeForbidden && opt_.sideEntry && rootOuter
                                              ? opt_.sideEntry(node.loops[loopIndex])
                                              : std::nullopt) {
                        approach(side->first, approachZ);
                        b_.feed(Vec3(side->first.x(), side->first.y(), z), FeedClass::Plunge,
                                ctx_.feeds.plunge);
                        const Polyline fromSide =
                            geom2d::restartAtNearest(node.loops[loopIndex], side->second);
                        const Vec2 s = fromSide.vertices().front().p;
                        b_.feed(Vec3(s.x(), s.y(), z), FeedClass::LeadIn, ctx_.feeds.lead);
                        b_.follow(fromSide, z, FeedClass::Cut, ctx_.feeds.cut);
                        done();
                        continue;
                    }
                    if (const auto entry = plungeForbidden
                                               ? airEntry(node.loops[loopIndex], *plungeForbidden)
                                               : std::nullopt) {
                        const Polyline fromAir =
                            geom2d::restartAtNearest(node.loops[loopIndex], *entry);
                        const Vec2 s = fromAir.vertices().front().p;
                        if (material && !reaches(node.loops[loopIndex], *material)) {
                            // All air: skip it. The next loop enters at its own air point, or
                            // by a plunge onto this loop (outside the stock) next to its start.
                            clear[static_cast<std::size_t>(id)][loopIndex] = 1;
                            continue;
                        }
                        approach(s, approachZ);
                        b_.feed(Vec3(s.x(), s.y(), z), FeedClass::Plunge, ctx_.feeds.plunge);
                        b_.follow(fromAir, z, FeedClass::Cut, ctx_.feeds.cut);
                        done();
                        continue;
                    }
                    // Otherwise plunge into the slot the enclosing loop (the parent's outer loop,
                    // or this node's own for its island loops) has cut at this depth, and step
                    // over from there.
                    const bool hole = loopIndex + 1 < node.loops.size();
                    const int enclosing = hole ? id : node.parent;
                    if (enclosing >= 0 &&
                        clear[static_cast<std::size_t>(enclosing)]
                             [tree.nodes[static_cast<std::size_t>(enclosing)].loops.size() - 1]) {
                        const Polyline& cutLoop =
                            tree.nodes[static_cast<std::size_t>(enclosing)].loops.back();
                        const Vec2 q =
                            geom2d::restartAtNearest(cutLoop, start).vertices().front().p;
                        if (geom2d::segmentInside(linkArea, q, start, tol)) {
                            approach(q, approachZ);
                            b_.feed(Vec3(q.x(), q.y(), z), FeedClass::Plunge, ctx_.feeds.plunge);
                            b_.feed(Vec3(start.x(), start.y(), z), FeedClass::Cut, ctx_.feeds.cut);
                            b_.follow(loop, z, FeedClass::Cut, ctx_.feeds.cut);
                            done();
                            continue;
                        }
                    }
                }

                if (!uncut && opt_.plungeCleanup) {
                    approach(start, entryHeightOver({start}, approachZ));
                    b_.feed(Vec3(start.x(), start.y(), z), FeedClass::Plunge, ctx_.feeds.plunge);
                    b_.follow(loop, z, FeedClass::Cut, ctx_.feeds.cut);
                    done();
                    continue;
                }
                const auto rampIn = [&] {
                    // From above the material over the loop, around it as many times as the ramp
                    // angle takes.
                    approach(start,
                             entryHeightOver(densify(loop.discretize(tol), true), approachZ));
                    b_.rampAlong(loop, z, p_.rampAngle, ctx_.feeds.ramp);
                    b_.follow(loop, z, FeedClass::Cut, ctx_.feeds.cut);
                    done();
                };
                const auto plungeIn = [&] {
                    approach(start, entryHeightOver({start}, approachZ));
                    b_.feed(Vec3(start.x(), start.y(), z), FeedClass::Plunge, ctx_.feeds.plunge);
                    b_.follow(loop, z, FeedClass::Cut, ctx_.feeds.cut);
                    done();
                };
                bool insideCut = anyClear(id);
                for (int child : node.children) {
                    insideCut = insideCut || anyClear(child);
                }
                // A loop next to one already cut at this depth goes down into that slot, in air,
                // and feeds across to its start.
                const auto fromSlot = [&] {
                    const auto q =
                        insideCut ? slotPoint(tree, id, start, linkArea, clear, tol) : std::nullopt;
                    if (!q) {
                        return false;
                    }
                    approach(*q, approachZ);
                    b_.feed(Vec3(q->x(), q->y(), z), FeedClass::Plunge, ctx_.feeds.plunge);
                    b_.feed(Vec3(start.x(), start.y(), z), FeedClass::Cut, ctx_.feeds.cut);
                    b_.follow(loop, z, FeedClass::Cut, ctx_.feeds.cut);
                    done();
                    return true;
                };
                if (uncut && room_ && !plungeForbidden && !room_->air.empty()) {
                    // An open side: down beside the stock, and in through it.
                    if (fromSlot()) {
                        continue;
                    }
                    if (const auto way = detail::wayIn(*room_, node.loops[loopIndex], r_, tol)) {
                        approach(way->front(), approachZ);
                        b_.feed(Vec3(way->front().x(), way->front().y(), z), FeedClass::Plunge,
                                ctx_.feeds.plunge);
                        for (std::size_t k = 1; k < way->size(); ++k) {
                            b_.feed(Vec3((*way)[k].x(), (*way)[k].y(), z), FeedClass::Cut,
                                    ctx_.feeds.cut);
                        }
                        const Polyline fromSide =
                            geom2d::restartAtNearest(node.loops[loopIndex], way->back());
                        b_.follow(fromSide, z, FeedClass::Cut, ctx_.feeds.cut);
                        done();
                        continue;
                    }
                }
                if (!uncut || p_.entry == EntryKind::Plunge) {
                    // Clean-up over a level already cut, or the plunge the user chose.
                    if (!uncut && p_.entry != EntryKind::Plunge && loop.length() >= 0.5 * d) {
                        rampIn();
                    } else {
                        plungeIn();
                    }
                    continue;
                }
                // Into uncut material only the entry the user chose goes. Where it does not fit
                // the loop is left uncut, with what can only be reached through it.
                double rh = p_.helixRadius.value_or(kHelixRadiusShare * r_);
                if (p_.entry == EntryKind::Helix) {
                    auto c = !insideCut && rh > 0.05 * r_ ? helixCentre(tree, id, loopIndex, rh)
                                                          : std::nullopt;
                    const double least = opt_.minHelixRadius.value_or(rh);
                    if (!c && !insideCut && least < rh) {
                        c = helixCentre(tree, id, loopIndex, least);
                        if (c) {
                            // As large as fits, to within a fiftieth of the tool's radius.
                            double tooBig = rh;
                            rh = least;
                            while (tooBig - rh > 0.02 * r_) {
                                const double middle = 0.5 * (rh + tooBig);
                                if (const auto at = helixCentre(tree, id, loopIndex, middle)) {
                                    c = at;
                                    rh = middle;
                                } else {
                                    tooBig = middle;
                                }
                            }
                        }
                    }
                    if (c) {
                        approach(
                            *c + Vec2(rh, 0.0),
                            entryHeightOver(densify(Polyline::circle(*c, rh).discretize(tol), true),
                                            approachZ));
                        b_.helix(*c, rh, z, 2.0 * kPi * rh * rampTan, !climb, ctx_.feeds.ramp);
                        const Polyline fromHelix = geom2d::restartAtNearest(
                            node.loops[loopIndex], b_.position().head<2>());
                        const Vec2 s = fromHelix.vertices().front().p;
                        b_.feed(Vec3(s.x(), s.y(), z), FeedClass::Cut, ctx_.feeds.cut);
                        b_.follow(fromHelix, z, FeedClass::Cut, ctx_.feeds.cut);
                        done();
                        continue;
                    }
                } else if (loop.length() >= 0.5 * d) {
                    rampIn();
                    continue;
                }
                if (fromSlot()) {
                    continue;
                }
                left.push_back(id);
            }
        }
        // The areas of the nodes with a loop left, less those of the nodes inside them that were
        // cut after all.
        const geom2d::ClipOptions clip{tol};
        Regions skipped;
        for (const int id : left) {
            ctx_.cancel.throwIfCancelled();
            Regions area{tree.nodes[static_cast<std::size_t>(id)].region};
            for (std::size_t n = 0; n < tree.nodes.size(); ++n) {
                if (!anyClear(static_cast<int>(n))) {
                    continue;
                }
                bool inside = false;
                for (int up = tree.nodes[n].parent; up >= 0 && !inside;
                     up = tree.nodes[static_cast<std::size_t>(up)].parent) {
                    inside = up == id;
                }
                if (inside) {
                    area = geom2d::subtract(area, Regions{tree.nodes[n].region}, clip);
                }
            }
            skipped = geom2d::unite(skipped, area, clip);
        }
        return skipped;
    }

private:
    /// The highest entry height over the tool positions `pts`, at least `floorZ`.
    double entryHeightOver(const std::vector<Vec2>& pts, double floorZ) const {
        double h = floorZ;
        if (opt_.entryHeight) {
            for (const Vec2& p : pts) {
                h = std::max(h, opt_.entryHeight(p));
            }
        }
        return h;
    }

    /// `pts` with points added so that none is more than a quarter of the tool radius from the
    /// next (`closed`: the last back to the first too); unchanged without `entryHeight`.
    std::vector<Vec2> densify(const std::vector<Vec2>& pts, bool closed) const {
        if (!opt_.entryHeight || pts.size() < 2) {
            return pts;
        }
        const double step = std::max(0.25 * r_, ctx_.chordTolerance);
        std::vector<Vec2> out;
        const std::size_t n = closed ? pts.size() : pts.size() - 1;
        for (std::size_t k = 0; k < n; ++k) {
            const Vec2& a = pts[k];
            const Vec2& c = pts[(k + 1) % pts.size()];
            const int steps = std::max(1, static_cast<int>(std::ceil((c - a).norm() / step)));
            for (int t = 0; t < steps; ++t) {
                out.push_back(a + (c - a) * (static_cast<double>(t) / steps));
            }
        }
        if (!closed) {
            out.push_back(pts.back());
        }
        return out;
    }

    struct Step {
        int node = -1;
        std::size_t loop = 0;   ///< Index into the node's loops.
        bool outsideIn = false; ///< Part of an open region cut from the outside in.
    };

    /// The loops in cutting order. Without `plungeForbidden`, from the inside out (a node's
    /// children before the node). With it, each open region from the outside in: a node's outer
    /// loop, its children, then its island loops (which lie next to the islands); and each closed
    /// region from the inside out.
    std::vector<Step> cuttingOrder(const LoopTree& tree, const Regions* plungeForbidden) const {
        std::vector<Step> steps;
        const auto nodeAt = [&](int id) -> const Node& {
            return tree.nodes[static_cast<std::size_t>(id)];
        };
        std::function<void(int)> insideOut = [&](int id) {
            for (int child : nodeAt(id).children) {
                insideOut(child);
            }
            for (std::size_t k = 0; k < nodeAt(id).loops.size(); ++k) {
                steps.push_back({id, k, false});
            }
        };
        std::function<void(int)> outsideIn = [&](int id) {
            const std::size_t outer = nodeAt(id).loops.size() - 1;
            steps.push_back({id, outer, true});
            for (int child : nodeAt(id).children) {
                outsideIn(child);
            }
            for (std::size_t k = 0; k < outer; ++k) {
                steps.push_back({id, k, true});
            }
        };
        if (!plungeForbidden && !opt_.sideEntry) {
            for (int id : tree.order) {
                for (std::size_t k = 0; k < nodeAt(id).loops.size(); ++k) {
                    steps.push_back({id, k, false});
                }
            }
            return steps;
        }
        struct Root {
            int id;
            bool open;
        };
        std::vector<Root> roots;
        for (auto it = tree.order.rbegin(); it != tree.order.rend(); ++it) {
            if (nodeAt(*it).parent >= 0 || nodeAt(*it).loops.empty()) {
                continue;
            }
            const bool open = plungeForbidden
                                  ? airEntry(nodeAt(*it).loops.back(), *plungeForbidden).has_value()
                                  : opt_.sideEntry(nodeAt(*it).loops.back()).has_value();
            roots.push_back({*it, open});
        }
        if (!opt_.nearestFirst) {
            for (const Root& root : roots) {
                if (root.open) {
                    outsideIn(root.id);
                } else {
                    insideOut(root.id);
                }
            }
            return steps;
        }
        // The areas one at a time, the one nearest to where the tool is first. A loop is left
        // where it was entered: the tool stands at its nearest point to where it came from.
        Vec2 at = b_.position().head<2>();
        const auto nearestOn = [&](const Step& step) {
            return geom2d::closestPoint(nodeAt(step.node).loops[step.loop], at);
        };
        std::vector<char> done(roots.size(), 0);
        for (std::size_t n = 0; n < roots.size(); ++n) {
            std::size_t best = roots.size();
            double bestDistance = std::numeric_limits<double>::infinity();
            for (std::size_t k = 0; k < roots.size(); ++k) {
                if (done[k]) {
                    continue;
                }
                // An open area is entered at its outer loop, a closed one at its innermost.
                std::vector<Step> starts;
                if (roots[k].open) {
                    starts.push_back({roots[k].id, nodeAt(roots[k].id).loops.size() - 1, true});
                } else {
                    std::function<void(int)> leaves = [&](int id) {
                        for (int child : nodeAt(id).children) {
                            leaves(child);
                        }
                        if (nodeAt(id).children.empty()) {
                            for (std::size_t j = 0; j < nodeAt(id).loops.size(); ++j) {
                                starts.push_back({id, j, false});
                            }
                        }
                    };
                    leaves(roots[k].id);
                }
                for (const Step& step : starts) {
                    const double distance = nearestOn(step).distance;
                    if (distance < bestDistance) {
                        bestDistance = distance;
                        best = k;
                    }
                }
            }
            if (best == roots.size()) {
                break;
            }
            done[best] = 1;
            const std::size_t first = steps.size();
            if (roots[best].open) {
                outsideIn(roots[best].id);
            } else {
                const std::vector<Step> area = areaInsideOut(tree, roots[best].id, at);
                steps.insert(steps.end(), area.begin(), area.end());
            }
            for (std::size_t k = first; k < steps.size(); ++k) {
                at = nearestOn(steps[k]).point;
            }
        }
        return steps;
    }

    /// The loops of the area under `root`, cut from the inside out, from `from`: each time the
    /// nearest loop whose way in is cut. That is a loop of a node without children, entered on
    /// its own, or one all of whose bordering loops of the node's children (those about a
    /// stepover from it, between it and the rest of the node's area) are cut; a loop that borders
    /// on none waits for all of them, as when the whole tree below a node came first.
    std::vector<Step> areaInsideOut(const LoopTree& tree, int root, Vec2 from) const {
        const double tol = ctx_.chordTolerance;
        const auto nodeAt = [&](int id) -> const Node& {
            return tree.nodes[static_cast<std::size_t>(id)];
        };
        struct Loop {
            Step step;
            geom2d::Aabb2 box;
            std::vector<Vec2> points;
            std::vector<std::size_t> after;
        };
        std::vector<Loop> loops;
        std::vector<std::vector<std::size_t>> ofNode(tree.nodes.size());
        // A stepover between loops, more where the loops are arcs fitted to within a tolerance.
        const double stepover = p_.stepoverRatio * 2.0 * r_;
        const double borders = 1.25 * stepover + 4.0 * tol;
        const double sample = std::max(tol, 0.05 * stepover);
        std::function<void(int)> collect = [&](int id) {
            for (std::size_t k = 0; k < nodeAt(id).loops.size(); ++k) {
                Loop loop;
                loop.step = {id, k, false};
                loop.points = nodeAt(id).loops[k].discretize(sample);
                for (const Vec2& q : loop.points) {
                    loop.box.extend(q);
                }
                ofNode[static_cast<std::size_t>(id)].push_back(loops.size());
                loops.push_back(std::move(loop));
            }
            for (int child : nodeAt(id).children) {
                collect(child);
            }
        };
        collect(root);
        const auto near = [&](const Loop& a, const Loop& b) {
            const Vec2 gap = (a.box.min - b.box.max).cwiseMax(b.box.min - a.box.max).cwiseMax(0.0);
            if (gap.norm() > borders) {
                return false;
            }
            const Polyline& outer = nodeAt(a.step.node).loops[a.step.loop];
            return std::any_of(b.points.begin(), b.points.end(), [&](const Vec2& q) {
                return geom2d::closestPoint(outer, q).distance <= borders;
            });
        };
        for (Loop& loop : loops) {
            const Node& node = nodeAt(loop.step.node);
            std::vector<std::size_t> all;
            for (int child : node.children) {
                for (const std::size_t c : ofNode[static_cast<std::size_t>(child)]) {
                    all.push_back(c);
                    if (near(loop, loops[c])) {
                        loop.after.push_back(c);
                    }
                }
            }
            if (loop.after.empty()) {
                loop.after = std::move(all);
            }
        }
        std::vector<Step> out;
        std::vector<char> cut(loops.size(), 0);
        for (std::size_t n = 0; n < loops.size(); ++n) {
            std::size_t best = loops.size();
            geom2d::ClosestPoint bestPoint;
            bestPoint.distance = std::numeric_limits<double>::infinity();
            for (std::size_t k = 0; k < loops.size(); ++k) {
                if (cut[k] || std::any_of(loops[k].after.begin(), loops[k].after.end(),
                                          [&](std::size_t c) { return !cut[c]; })) {
                    continue;
                }
                const geom2d::ClosestPoint q = geom2d::closestPoint(
                    nodeAt(loops[k].step.node).loops[loops[k].step.loop], from);
                if (q.distance < bestPoint.distance) {
                    bestPoint = q;
                    best = k;
                }
            }
            if (best == loops.size()) {
                break; // cannot happen: a node's loops wait only for its children's
            }
            cut[best] = 1;
            out.push_back(loops[best].step);
            from = bestPoint.point;
        }
        return out;
    }

    /// Where a circular helix of radius `rh` (tool centre path) enters for loop `loopIndex` of
    /// node `id`, nothing inside which is cut yet: inside the node's own area when the circle
    /// fits there and the straight move from the helix to the loop stays in that area; otherwise
    /// the point nearest to it where the circle fits inside the whole connected area being
    /// cleared (the tree's root above the node), when the straight move from the helix to the
    /// loop stays in that area. None when the helix fits nowhere.
    std::optional<Vec2> helixCentre(const LoopTree& tree, int id, std::size_t loopIndex,
                                    double rh) const {
        const double tol = ctx_.chordTolerance;
        const geom2d::ClipOptions clip{tol};
        const Node& node = tree.nodes[static_cast<std::size_t>(id)];
        // The feed from the helix's end to the loop's nearest point, inside `inside`.
        const auto feedsIn = [&](const Vec2& centre, const Regions& inside) {
            const Vec2 helixEnd = centre + Vec2(rh, 0.0);
            const Vec2 loopStart =
                geom2d::restartAtNearest(node.loops[loopIndex], helixEnd).vertices().front().p;
            return geom2d::segmentInside(geom2d::offset(inside, 4.0 * tol, clip), helixEnd,
                                         loopStart, tol);
        };
        for (const Region& piece : geom2d::offset(Regions{node.region}, -rh, clip)) {
            const Vec2 centre = geom2d::interiorPoint(piece, tol);
            if (feedsIn(centre, Regions{node.region})) {
                return centre;
            }
        }
        int top = id;
        while (tree.nodes[static_cast<std::size_t>(top)].parent >= 0) {
            top = tree.nodes[static_cast<std::size_t>(top)].parent;
        }
        const Regions area{tree.nodes[static_cast<std::size_t>(top)].region};
        // A little more than rh, so the circle stays clear of the area's boundary.
        const Regions fits = geom2d::offset(area, -(rh + 2.0 * tol), clip);
        if (fits.empty()) {
            return std::nullopt;
        }
        const Vec2 target = geom2d::interiorPoint(node.region, tol);
        std::optional<Vec2> best;
        double bestDistance = std::numeric_limits<double>::infinity();
        for (const Region& region : fits) {
            if (region.contains(target, tol)) {
                best = target;
                break;
            }
            std::vector<const Polyline*> loops{&region.outer};
            for (const Polyline& hole : region.holes) {
                loops.push_back(&hole);
            }
            for (const Polyline* loop : loops) {
                const geom2d::ClosestPoint q = geom2d::closestPoint(*loop, target);
                if (q.distance < bestDistance) {
                    bestDistance = q.distance;
                    best = q.point;
                }
            }
        }
        if (!best) {
            return std::nullopt;
        }
        if (!feedsIn(*best, area)) {
            return std::nullopt;
        }
        return best;
    }

    /// The point nearest to `start` of a loop of node `id`, its children or its parent that is
    /// clear at this depth (`clear`), from which a straight feed to `start` stays in `linkArea`.
    std::optional<Vec2> slotPoint(const LoopTree& tree, int id, const Vec2& start,
                                  const Regions& linkArea,
                                  const std::vector<std::vector<char>>& clear, double tol) const {
        const Node& node = tree.nodes[static_cast<std::size_t>(id)];
        std::vector<int> near{id};
        near.insert(near.end(), node.children.begin(), node.children.end());
        if (node.parent >= 0) {
            near.push_back(node.parent);
        }
        std::optional<Vec2> best;
        double bestDistance = std::numeric_limits<double>::infinity();
        for (int n : near) {
            const auto& loops = tree.nodes[static_cast<std::size_t>(n)].loops;
            for (std::size_t k = 0; k < loops.size(); ++k) {
                if (!clear[static_cast<std::size_t>(n)][k]) {
                    continue;
                }
                const geom2d::ClosestPoint q = geom2d::closestPoint(loops[k], start);
                if (q.distance < bestDistance &&
                    geom2d::segmentInside(linkArea, q.point, start, tol)) {
                    bestDistance = q.distance;
                    best = q.point;
                }
            }
        }
        return best;
    }

    /// True when the tool following `loop` touches `material` (more than a sliver).
    bool reaches(const Polyline& loop, const Regions& material) const {
        std::vector<Vec2> pts = loop.discretize(ctx_.chordTolerance);
        if (pts.empty()) {
            return false;
        }
        pts.push_back(pts.front());
        const Regions swept = geom2d::sweep({pts}, r_, {ctx_.chordTolerance});
        return geom2d::totalArea(geom2d::intersect(swept, material, {ctx_.chordTolerance})) >
               0.01 * r_ * r_;
    }

    /// The point of `loop` outside `forbidden` nearest to the tool, if any.
    std::optional<Vec2> airEntry(const Polyline& loop, const Regions& forbidden) const {
        const double tol = ctx_.chordTolerance;
        const std::vector<Vec2> pts = loop.discretize(tol);
        std::optional<Vec2> best;
        double bestDistance = std::numeric_limits<double>::infinity();
        const Vec2 here = b_.position().head<2>();
        for (std::size_t k = 0; k < pts.size(); ++k) {
            const Vec2& a = pts[k];
            const Vec2& b = pts[(k + 1) % pts.size()];
            const int steps = std::max(1, static_cast<int>(std::ceil((b - a).norm() / 0.5)));
            for (int t = 0; t < steps; ++t) {
                const Vec2 q = a + (b - a) * (static_cast<double>(t) / steps);
                const double dist = (q - here).norm();
                if (dist < bestDistance &&
                    std::none_of(forbidden.begin(), forbidden.end(),
                                 [&](const Region& f) { return f.contains(q, tol); })) {
                    best = q;
                    bestDistance = dist;
                }
            }
        }
        return best;
    }

    toolpath::PathBuilder& b_;
    const PocketParams& p_;
    const Context& ctx_;
    const Regions* allowed_;
    double retract_;
    double r_;
    Options opt_;
    Regions keepOut_;
    const detail::LevelRoom* room_ = nullptr;
    Regions clearWay_;
};

} // namespace

namespace {

/// What clearing the levels of a pocket left behind for what goes deeper.
struct LevelsCut {
    bool any = false;              ///< Some level cut something.
    std::size_t lastFirstMove = 0; ///< The last level's moves start here,
    Vec3 lastStart = Vec3::Zero(); ///< with the tool there.
    /// A connected piece of the area has room for the tool but not for the entry chosen, and
    /// was not cut at any level.
    bool entryTooBig = false;
};

/// Where a pocket's levels are cut, and from what.
struct LevelsPlan {
    Regions allowed; ///< Tool centres, where the walls are upright and closed.
    LoopTree tree;   ///< Its loops.
    std::vector<double> levels;
    double topZ = 0.0; ///< The material stands to here.
    /// Up to where rest machining looks for the first level's material (infinity from the stock;
    /// `topZ` below a floor this toolpath cut).
    double aboveTop = 0.0;
    /// With open sides, or a radius or chamfer at the foot of the walls: each level has its own
    /// room, `allowed` and `tree` are the lowest level's.
    const detail::PocketRoom* room = nullptr;
    Regions deeper; ///< Floors below the lowest level, cleared later.
};

/// The room at every level, from the lowest up (PocketRoom::at).
void workOutRooms(const LevelsPlan& plan) {
    if (plan.room) {
        for (auto z = plan.levels.rbegin(); z != plan.levels.rend(); ++z) {
            (void)plan.room->at(*z);
        }
    }
}

/// Where the tool has been at a height: what stood over there is gone.
struct ClearedAt {
    double z = 0.0;
    Regions centres;
};

/// Clears the levels of `plan`, one at each cutNext().
class LevelsCutter {
public:
    LevelsCutter(toolpath::Toolpath& tp, toolpath::PathBuilder& b, const LevelsPlan& plan,
                 double retract, const PocketParams& p, const Context& ctx,
                 std::vector<ClearedAt>* cleared = nullptr)
        : tp_(tp), b_(b), plan_(plan), retract_(retract), p_(p), ctx_(ctx),
          cleared_(cleared ? cleared : &ownCleared_), r_(ctx.tool.mill.diameter / 2.0),
          clip_{ctx.chordTolerance}, stepover_(p.stepoverRatio * 2.0 * r_),
          noise_(std::max(10.0 * ctx.chordTolerance, 0.01)),
          // what a round tool can clear
          reachable_(geom2d::offset(plan.allowed, r_, clip_)),
          cutter_(b, p, ctx, plan.allowed, retract), firstMove_(tp.moves.size()) {
        PocketCutter::Options options;
        options.minHelixRadius = p.minHelixRadius;
        cutter_.setOptions(std::move(options));
    }

    bool finished() const { return next_ >= plan_.levels.size(); }

    /// `another` pocket's levels were cut since this one's last: the tool is not over it.
    void cutNext(bool another = false) {
        cutLevel(another);
        if (finished() && fineSteps()) {
            cutFineSteps();
            b_.retractTo(retract_);
        }
    }

    /// Once all the levels are cut.
    LevelsCut finish() {
        if (!notEntered_.empty()) {
            // The loops cut lie on the piece's edge or inside it: at the floor, where the walls'
            // feet make it narrower there than above.
            const double floor = plan_.levels.back();
            const auto cutIn = [&](const Region& piece) {
                return std::any_of(tp_.moves.begin() + static_cast<std::ptrdiff_t>(firstMove_),
                                   tp_.moves.end(), [&](const toolpath::Move& m) {
                                       return m.feedClass == FeedClass::Cut &&
                                              (!plan_.room || std::abs(m.end.z() - floor) < 1e-6) &&
                                              piece.contains(m.end.head<2>(),
                                                             4.0 * ctx_.chordTolerance);
                                   });
            };
            done_.entryTooBig =
                std::any_of(plan_.allowed.begin(), plan_.allowed.end(), [&](const Region& piece) {
                    return !cutIn(piece) &&
                           !geom2d::intersect(notEntered_, Regions{piece}, clip_).empty();
                });
        }
        return done_;
    }

private:
    bool fineSteps() const {
        return p_.fineStepDown > 0.0 && plan_.room && std::isfinite(plan_.room->footTop());
    }

    void cutLevel(bool another) {
        using namespace detail;
        const double tol = ctx_.chordTolerance;
        const bool climb = p_.direction == CutDirection::Climb;
        const std::vector<double>& levels = plan_.levels;
        const std::size_t li = next_++;
        const double z = levels[li];
        const double approachZ = (li == 0 ? plan_.topZ : levels[li - 1]) + ctx_.heights.entry();
        const std::size_t levelFirstMove = tp_.moves.size();
        const Vec3 levelStart = b_.position();
        done_.lastFirstMove = levelFirstMove;
        done_.lastStart = levelStart;
        cutter_.setClearWay(another ? Regions{} : std::exchange(clearWay_, {}));

        // Rest machining: clear only tool-centre positions within reach of remaining material.
        // Every reachable remaining point x has a centre c in `allowed` with |x - c| <= R, and c
        // lies in allowed ∩ (remaining ⊕ R), so loops of that area plus the residual clean-up
        // below (targeting the remaining material) sweep all of it.
        const LoopTree* levelTree = &plan_.tree;
        Regions levelTarget = reachable_;
        // Where obstacles forbid the tool at this height (DL-0034), the level is cleared around
        // them: its own area, loops and what it can reach.
        const Regions* levelAllowed = &plan_.allowed;
        Regions keptAllowed;
        LoopTree keptTree;
        LevelRoom room;
        if (plan_.room) {
            room = plan_.room->at(z); // around the obstacles too
            keptAllowed = room.centres;
        } else if (!p_.keepOut.empty()) {
            Regions all;
            for (const KeepOut& k : p_.keepOut) {
                if (k.at) {
                    all = geom2d::unite(all, k.at(z), clip_);
                }
            }
            if (!all.empty()) {
                keptAllowed = geom2d::subtract(plan_.allowed, all, clip_);
                keptAllowed =
                    geom2d::offset(geom2d::offset(keptAllowed, -noise_, clip_), noise_, clip_);
                levelAllowed = nullptr;
            }
        }
        if (plan_.room || !levelAllowed) {
            std::erase_if(keptAllowed, [](const Region& piece) { return piece.area() < 1e-3; });
            if (keptAllowed.empty()) {
                return;
            }
            keptTree = buildLoopTree(keptAllowed, stepover_, climb, tol, ctx_.cancel);
            if (keptTree.order.empty()) {
                return;
            }
            levelAllowed = &keptAllowed;
            levelTree = &keptTree;
            levelTarget = geom2d::offset(keptAllowed, r_, clip_);
        }
        if (fineSteps()) {
            cleared_->push_back({z, *levelAllowed});
        }
        cutter_.setAllowed(*levelAllowed);
        cutter_.setRoom(plan_.room ? &room : nullptr);
        LoopTree restTree;
        Regions plungeForbidden;
        if (p_.restMaterial) {
            const double zAbove = li == 0 ? plan_.aboveTop : levels[li - 1];
            Regions remaining = geom2d::intersect(p_.restMaterial(z, zAbove), levelTarget, clip_);
            const double opening = std::max(noise_, p_.restOpening);
            remaining = geom2d::offset(geom2d::offset(remaining, -opening, clip_), opening, clip_);
            std::erase_if(remaining, [](const Region& piece) { return piece.area() < 1e-3; });
            if (remaining.empty()) {
                return;
            }
            // Centres reach a little past the material so each region has a rim in air to
            // plunge into; plunges stay clear of all material above this level.
            const double rim = std::max(noise_, 0.2 * r_);
            const Regions centres =
                geom2d::intersect(*levelAllowed, geom2d::offset(remaining, r_ + rim, clip_), clip_);
            if (centres.empty()) {
                return;
            }
            restTree = buildLoopTree(centres, stepover_, climb, tol, ctx_.cancel);
            if (restTree.order.empty()) {
                return;
            }
            Regions above = p_.restMaterial(z, std::numeric_limits<double>::infinity());
            above = geom2d::offset(geom2d::offset(above, -opening, clip_), opening, clip_);
            plungeForbidden = geom2d::offset(above, r_ + 0.5 * rim, clip_);
            levelTree = &restTree;
            levelTarget = remaining;
        }
        done_.any = true;
        const Regions left = cutter_.cut(*levelTree, z, approachZ, true,
                                         p_.restMaterial ? &plungeForbidden : nullptr);
        if (!left.empty()) {
            notEntered_ = geom2d::unite(notEntered_, left, clip_);
            if (fineSteps()) {
                Regions& centres = cleared_->back().centres;
                centres = geom2d::subtract(centres, geom2d::offset(left, r_, clip_), clip_);
            }
        }

        // Residual clean-up. Loops of S = allowed ∩ (residual ⊕ R) with a stepover of at most R
        // sweep every reachable point of the residual (see the design log), so a mini-pocket of S
        // removes what wide stepovers leave near corners and the medial axis.
        for (int pass = 0; pass < 2; ++pass) {
            const auto paths = pathsAtDepth(tp_, levelFirstMove, levelStart, z, tol);
            Regions residual =
                geom2d::subtract(levelTarget, geom2d::sweep(paths, r_, clip_), clip_);
            residual = geom2d::offset(geom2d::offset(residual, -noise_, clip_), noise_, clip_);
            std::erase_if(residual, [](const Region& piece) { return piece.area() < 1e-3; });
            if (residual.empty()) {
                break;
            }
            // Not where the entry chosen could not go: the clean-up enters as over a cut floor.
            const Regions cleanupArea = geom2d::subtract(
                geom2d::intersect(*levelAllowed, geom2d::offset(residual, r_ + noise_, clip_),
                                  clip_),
                left, clip_);
            if (cleanupArea.empty()) {
                break;
            }
            const LoopTree cleanup =
                buildLoopTree(cleanupArea, std::min(stepover_, 0.9 * r_), climb, tol, ctx_.cancel);
            cutter_.setKeepOut(left);
            cutter_.cut(cleanup, z, approachZ, false);
        }
        if (p_.clearRidges && finished()) {
            clearRidges(*levelAllowed, p_.restMaterial ? &levelTarget : nullptr, left,
                        levelFirstMove, levelStart, z, approachZ);
        }
        if (finished() && fineSteps()) {
            return; // on from here
        }
        if (p_.stayDown && !finished()) {
            // Over what this level cleared, and where the way in goes down beside the stock.
            Regions beside;
            if (!room.air.empty()) {
                beside = geom2d::unite(
                    geom2d::offset(room.air, r_, clip_),
                    geom2d::subtract(geom2d::offset(room.wide, r_, clip_), p_.stockOutline, clip_),
                    clip_);
            }
            const auto paths = pathsAtDepth(tp_, levelFirstMove, levelStart, z, tol);
            bool first = true;
            for (const double radius : travelRadii()) {
                const Regions cleared =
                    geom2d::unite(geom2d::sweep(paths, radius, clip_), beside, clip_);
                const Regions over = geom2d::offset(cleared, -(radius - 4.0 * tol), clip_);
                clearWay_ = first ? over : geom2d::intersect(clearWay_, over, clip_);
                first = false;
            }
            if (!clearWay_.empty()) {
                return;
            }
        }
        b_.retractTo(retract_);
    }

    /// The passes two others are too far apart for (DL-0152): offsets a stepover apart leave the
    /// last ones in the middle up to two apart, wider than the flat under a tool with a corner
    /// radius. A gap no wider than the stepover is the user's. Nothing for a flat end mill, which
    /// leaves no ridge, nor for a ball end mill, which leaves one beside every pass. `rest`: only
    /// over this.
    void clearRidges(const Regions& allowed, const Regions* rest, const Regions& left,
                     std::size_t firstMove, const Vec3& start, double z, double approachZ) {
        double flat = 0.0;
        try {
            flat = Cutter(ctx_.tool).flatRadius();
        } catch (const Error&) {
            return; // not known
        }
        const double covered = std::max(flat, 0.5 * stepover_);
        if (flat < noise_ || covered >= r_ - 1e-9) {
            return;
        }
        Regions target = geom2d::offset(allowed, covered, clip_);
        if (rest) {
            target = geom2d::intersect(target, *rest, clip_);
        }
        if (plan_.room && !p_.stockOutline.empty()) {
            target = geom2d::intersect(target, p_.stockOutline, clip_);
        }
        target = geom2d::subtract(target, plan_.deeper, clip_);
        for (int pass = 0; pass < 2; ++pass) {
            const auto paths = detail::pathsAtDepth(tp_, firstMove, start, z, ctx_.chordTolerance);
            Regions ridges = geom2d::subtract(target, geom2d::sweep(paths, covered, clip_), clip_);
            ridges = geom2d::offset(geom2d::offset(ridges, -noise_, clip_), noise_, clip_);
            std::erase_if(ridges, [](const Region& piece) { return piece.area() < 1e-3; });
            if (ridges.empty()) {
                return;
            }
            // Along the ridge; then all round what that did not reach.
            const double reach = pass == 0 ? std::max(noise_, 0.1 * covered) : covered + noise_;
            const Regions area = geom2d::subtract(
                geom2d::intersect(allowed, geom2d::offset(ridges, reach, clip_), clip_), left,
                clip_);
            if (area.empty()) {
                continue;
            }
            const LoopTree tree = buildLoopTree(area, std::min(stepover_, 0.9 * covered),
                                                p_.direction == CutDirection::Climb,
                                                ctx_.chordTolerance, ctx_.cancel);
            cutter_.setKeepOut(left);
            cutter_.cut(tree, z, approachZ, false);
        }
    }

    /// Back up over the radius or chamfer at the foot of the walls (DL-0152).
    void cutFineSteps() {
        const double last = plan_.levels.back();
        const double top = std::min(plan_.room->footTop() + p_.stockToLeaveZ, plan_.topZ);
        const Regions nearFoot =
            geom2d::offset(plan_.room->footPlan(), r_ + p_.stockToLeaveXY + 2.0 * noise_, clip_);
        for (int k = 1;; ++k) {
            ctx_.cancel.throwIfCancelled();
            const double z = last + k * p_.fineStepDown;
            if (z < top - 1e-6) {
                cutFineStep(z, nearFoot);
                continue;
            }
            if (top > last + 1e-6 && top < plan_.topZ - 1e-6) {
                cutFineStep(top, nearFoot);
            }
            return;
        }
    }

    /// One step: from where the tool has been at this height or lower out to where it reaches, no
    /// more than a stepover at a time. It goes down where it has been, in air.
    void cutFineStep(double z, const Regions& nearFoot) {
        const double tol = ctx_.chordTolerance;
        const Regions allowed = plan_.room->at(z).centres;
        if (allowed.empty()) {
            return;
        }
        geom2d::Aabb2 box;
        for (const Region& piece : allowed) {
            box.extend(piece.bounds());
        }
        const auto overlap = [](const geom2d::Aabb2& a, const geom2d::Aabb2& b) {
            return (a.min.array() <= b.max.array()).all() && (b.min.array() <= a.max.array()).all();
        };
        Regions cleared;
        for (const ClearedAt& c : *cleared_) {
            for (const Region& piece : c.centres) {
                if (c.z <= z + 1e-9 && overlap(box, piece.bounds())) {
                    cleared = geom2d::unite(cleared, {piece}, clip_);
                }
            }
        }
        cleared = geom2d::intersect(cleared, allowed, clip_);
        // What is new, beside a foot and next to what is cut.
        Regions wider;
        for (const Region& piece :
             geom2d::offset(geom2d::subtract(allowed, cleared, clip_), -noise_, clip_)) {
            const Regions grown =
                geom2d::intersect(geom2d::offset({piece}, 3.0 * noise_, clip_), allowed, clip_);
            if (!geom2d::intersect(grown, nearFoot, clip_).empty() &&
                !geom2d::intersect(grown, cleared, clip_).empty()) {
                wider = geom2d::unite(wider, grown, clip_);
            }
        }
        if (wider.empty()) {
            return;
        }
        wider = geom2d::unite(wider, cleared, clip_);
        Regions material;
        if (p_.restMaterial) {
            const double opening = std::max(noise_, p_.restOpening);
            material = p_.restMaterial(z, std::numeric_limits<double>::infinity());
            material = geom2d::offset(geom2d::offset(material, -opening, clip_), opening, clip_);
            material = geom2d::offset(material, r_ + std::max(noise_, 0.2 * r_), clip_);
        }
        struct Ring {
            Regions area;
            std::vector<std::vector<Vec2>> passes;
        };
        std::vector<Ring> rings; // from the wall inwards
        const Regions been = geom2d::offset(cleared, noise_, clip_);
        for (int k = 0;; ++k) {
            Ring ring;
            ring.area =
                k == 0 ? wider : geom2d::offset(wider, -k * std::min(stepover_, 0.9 * r_), clip_);
            const auto add = [&](const Polyline& loop) {
                std::vector<Vec2> points = loop.discretize(tol);
                points.push_back(points.front());
                ring.passes.push_back(std::move(points));
            };
            for (const Region& piece : ring.area) {
                add(piece.outer);
                std::for_each(piece.holes.begin(), piece.holes.end(), add);
            }
            ring.passes = geom2d::clipPaths(ring.passes, been, false, clip_);
            if (p_.restMaterial) {
                ring.passes = geom2d::clipPaths(ring.passes, material, true, clip_);
            }
            std::erase_if(ring.passes, [](const auto& pass) { return pass.size() < 2; });
            if (!ring.passes.empty()) {
                rings.push_back(std::move(ring));
            } else if (geom2d::subtract(ring.area, been, clip_).empty()) {
                break; // further in everything is cut; else there can be stock further in
            }
        }
        while (!rings.empty()) {
            Ring ring = std::move(rings.back());
            rings.pop_back();
            while (!ring.passes.empty()) {
                ctx_.cancel.throwIfCancelled();
                cutPass(takeNearest(ring.passes), z, cleared);
            }
            cleared = geom2d::unite(cleared, ring.area, clip_);
            done_.any = true;
        }
        cleared_->push_back({z, std::move(cleared)});
    }

    /// The pass that starts nearest to the tool, turned to the cutting direction; a closed one
    /// from its nearest point.
    Polyline takeNearest(std::vector<std::vector<Vec2>>& passes) const {
        const double tol = ctx_.chordTolerance;
        const bool climb = p_.direction == CutDirection::Climb;
        const Vec2 here = b_.position().head<2>();
        const auto closed = [&](const std::vector<Vec2>& pass) {
            return pass.size() > 3 && (pass.front() - pass.back()).norm() < 1e-9;
        };
        const auto distance = [&](const std::vector<Vec2>& pass) {
            return closed(pass)
                       ? geom2d::closestPoint(Polyline::fromPoints(pass, false), here).distance
                       : ((climb ? pass.front() : pass.back()) - here).norm();
        };
        const auto next =
            std::min_element(passes.begin(), passes.end(), [&](const auto& a, const auto& b) {
                return distance(a) < distance(b);
            });
        std::vector<Vec2> points = std::move(*next);
        passes.erase(next);
        const bool loop = closed(points);
        if (loop) {
            points.pop_back();
        }
        Polyline out = geom2d::fitArcs(points, loop, 2.0 * tol);
        if (!climb) {
            out.reverse();
        }
        return loop ? geom2d::restartAtNearest(out, here) : out;
    }

    /// Follows `pass` at `z`, in to its start from the nearest place in `cleared`: across it from
    /// where the tool is when that is near, else down into it from above.
    void cutPass(const Polyline& pass, double z, const Regions& cleared) {
        const double tol = ctx_.chordTolerance;
        const Vec2 start = pass.vertices().front().p;
        Vec2 from = start;
        if (std::none_of(cleared.begin(), cleared.end(),
                         [&](const Region& piece) { return piece.contains(start, tol); })) {
            double best = std::numeric_limits<double>::infinity();
            const auto look = [&](const Polyline& edge) {
                const geom2d::ClosestPoint c = geom2d::closestPoint(edge, start);
                if (c.distance < best) {
                    best = c.distance;
                    from = c.point;
                }
            };
            for (const Region& piece : cleared) {
                look(piece.outer);
                std::for_each(piece.holes.begin(), piece.holes.end(), look);
            }
        }
        const Vec3 here = b_.position();
        if (here.z() <= z + 1e-9 && (here.head<2>() - from).norm() <= 4.0 * r_ &&
            geom2d::segmentInside(geom2d::offset(cleared, 4.0 * tol, clip_), here.head<2>(), from,
                                  tol)) {
            b_.retractTo(z);
            if ((here.head<2>() - from).norm() > tol) {
                b_.feed(Vec3(from.x(), from.y(), z), FeedClass::Cut, ctx_.feeds.cut);
            }
        } else {
            b_.rapidAbove(from, retract_, std::min(retract_, z + ctx_.heights.entry()));
            b_.feed(Vec3(from.x(), from.y(), z), FeedClass::Plunge, ctx_.feeds.plunge);
        }
        if ((start - from).norm() > 1e-9) {
            b_.feed(Vec3(start.x(), start.y(), z), FeedClass::Cut, ctx_.feeds.cut);
        }
        b_.follow(pass, z, FeedClass::Cut, ctx_.feeds.cut);
    }

    /// How far round the tool's centre the level has to be cut for the tool to go over it at the
    /// entry gap. A tool with a corner radius leaves ridges between its passes: out to where its
    /// bottom is k gaps above the tip, what stands may be as high as it leaves it that far from a
    /// pass. None where the gap is too small to tell.
    std::vector<double> travelRadii() const {
        double flat = 0.0;
        std::optional<Cutter> cutter;
        try {
            cutter.emplace(ctx_.tool);
            flat = cutter->flatRadius();
        } catch (const Error&) {
            return {};
        }
        if (flat >= r_ - 1e-9) {
            return {r_};
        }
        constexpr int kMost = 32;
        const double gap = ctx_.heights.entry();
        const double corner = cutter->lo(r_);
        if (gap <= 0.0 || corner / gap > kMost) {
            return {};
        }
        std::vector<double> out;
        for (double height = gap; height < corner; height += gap) {
            double low = flat;
            double high = r_;
            for (int k = 0; k < 40; ++k) {
                const double mid = 0.5 * (low + high);
                (cutter->lo(mid) <= height ? low : high) = mid;
            }
            out.push_back(low);
        }
        out.push_back(r_);
        return out;
    }

    toolpath::Toolpath& tp_;
    toolpath::PathBuilder& b_;
    const LevelsPlan& plan_;
    double retract_;
    const PocketParams& p_;
    const Context& ctx_;
    std::vector<ClearedAt> ownCleared_;
    std::vector<ClearedAt>* cleared_; ///< With fine steps: of the pockets above this one too.
    double r_;
    geom2d::ClipOptions clip_;
    double stepover_;
    double noise_;
    Regions reachable_;
    PocketCutter cutter_;
    std::size_t firstMove_;
    std::size_t next_ = 0;
    Regions notEntered_;
    Regions clearWay_;
    LevelsCut done_;
};

/// Where the tool starts for the first level of `plan`.
Vec2 startOf(const LevelsPlan& plan, const PocketParams& p, const Context& ctx) {
    const LoopTree* tree = &plan.tree;
    detail::LevelRoom room;
    LoopTree first;
    if (plan.room) {
        room = plan.room->at(plan.levels.front());
        first = buildLoopTree(room.centres, p.stepoverRatio * ctx.tool.mill.diameter,
                              p.direction == CutDirection::Climb, ctx.chordTolerance, ctx.cancel);
        if (!first.order.empty()) {
            tree = &first;
            if (!p.restMaterial) {
                const Node& node = first.nodes[static_cast<std::size_t>(first.order.front())];
                if (const auto way =
                        detail::wayIn(room, node.loops.front(), 0.5 * ctx.tool.mill.diameter,
                                      ctx.chordTolerance)) {
                    return way->front();
                }
            }
        }
    }
    return tree->nodes[static_cast<std::size_t>(tree->order.front())]
        .loops.back()
        .vertices()
        .front()
        .p;
}

/// The radius of the tool, once it and the stepover will do for a pocket.
double checkPocket(bool empty, const PocketParams& p, const Context& ctx) {
    const double r = detail::requireMillingTool(ctx.tool);
    if (empty) {
        throw Error(ErrorCode::InvalidArgument, "pocket needs a boundary");
    }
    if (p.stepoverRatio <= 0.0 || p.stepoverRatio > 1.0) {
        throw Error(ErrorCode::InvalidArgument, "pocket stepover must be between 0 and 1 × D");
    }
    return r;
}

std::string entryWarning(const std::string& floorHeights) {
    return fmt::format("the entry does not fit in the pocket at Z {}", floorHeights);
}

std::string tooNarrowWarning(std::size_t narrow, std::size_t all, const std::string& height) {
    return fmt::format("the tool does not fit in {} of the {} pockets at Z {}", narrow, all,
                       height);
}

/// Floors nearer in height than this lie at the same height [mm].
constexpr double kSameFloor = 1e-6;

using detail::uniteAcrossSharedEdges;

/// One connected face area of a floor.
struct FloorPiece {
    Region area;
    double z = 0.0;
    std::size_t floor = 0; ///< Index into the floors.
};

std::vector<FloorPiece> piecesOf(const std::vector<PocketFloor>& floors) {
    std::vector<FloorPiece> pieces;
    for (std::size_t k = 0; k < floors.size(); ++k) {
        for (const Region& area : floors[k].area) {
            pieces.push_back({area, floors[k].z, k});
        }
    }
    return pieces;
}

double highestOf(const std::vector<FloorPiece>& pieces, const std::vector<std::size_t>& set) {
    double z = -std::numeric_limits<double>::infinity();
    for (const std::size_t k : set) {
        z = std::max(z, pieces[k].z);
    }
    return z;
}

/// What is open above the highest floor of the pieces `set`: the floors' areas and, between
/// floors at different heights, the sloped faces (a draft, a fillet) that end no higher.
Regions openingOver(const std::vector<PocketFloor>& floors, const std::vector<FloorPiece>& pieces,
                    const std::vector<std::size_t>& set, double tol) {
    const geom2d::ClipOptions clip{tol};
    const double slack = std::max(5.0 * tol, 0.01); // two tracings of one edge lie closer
    const double top = highestOf(pieces, set);
    Regions out;
    for (const std::size_t k : set) {
        const Regions piece{pieces[k].area};
        out = out.empty() ? piece : uniteAcrossSharedEdges(out, piece, slack, clip);
    }
    Regions sides;
    std::vector<char> seen(floors.size(), 0);
    for (const std::size_t k : set) {
        const std::size_t f = pieces[k].floor;
        if (seen[f]) {
            continue;
        }
        seen[f] = 1;
        for (const PocketFloor::Side& side : floors[f].sides) {
            if (side.top <= top + kSameFloor) {
                sides = geom2d::unite(sides, side.plan, clip);
            }
        }
    }
    // Each connected run of them that joins floors at two heights: one round a single floor is
    // the foot of that pocket's walls, no part of the area picked.
    sides = geom2d::offset(geom2d::offset(sides, slack, clip), -slack, clip);
    for (const Region& run : sides) {
        const Regions grown = geom2d::offset(Regions{run}, 2.0 * slack, clip);
        std::optional<double> touched;
        bool joins = false;
        for (const std::size_t k : set) {
            if (geom2d::intersect(grown, Regions{pieces[k].area}, clip).empty()) {
                continue;
            }
            joins = joins || (touched && std::abs(*touched - pieces[k].z) > kSameFloor);
            touched = pieces[k].z;
        }
        if (joins) {
            out = uniteAcrossSharedEdges(out, Regions{run}, slack, clip);
        }
    }
    return out;
}

/// Clears pockets with floors at different heights (DL-0132): see the pocket() that takes
/// floors.
class FloorsCutter {
public:
    FloorsCutter(toolpath::Toolpath& tp, const std::vector<PocketFloor>& floors, double topZ,
                 const PocketParams& p, const Context& ctx)
        : tp_(tp), floors_(floors), p_(p), ctx_(ctx),
          retract_(std::max(ctx.heights.retract, topZ + ctx.heights.feedClearance)),
          clip_{ctx.chordTolerance}, pieces_(piecesOf(floors)) {}

    void run(double topZ) {
        std::vector<std::size_t> all(pieces_.size());
        std::iota(all.begin(), all.end(), std::size_t{0});
        total_ = all.size();
        const Top top{topZ, std::numeric_limits<double>::infinity()};
        if (p_.order == PocketOrder::ByLevel) {
            clearByLevel(pocketsOf(all, top, nullptr));
        } else {
            clear(pocketsOf(all, top, nullptr));
        }
        if (b_) {
            b_->retractTo(ctx_.heights.clearance);
        }
        if (!uncutFloors_.empty()) {
            tp_.warnings.push_back(
                fmt::format("nothing to cut at Z {}: the pocket top is at or below its floor",
                            heightsText(uncutFloors_)));
        }
        warnTooNarrow();
        if (!notEntered_.empty()) {
            tp_.warnings.push_back(entryWarning(heightsText(notEntered_)));
        }
        if (!cutAnything_ && uncutFloors_.empty() && tooNarrow_.empty()) {
            tp_.warnings.push_back("no remaining material to cut");
        }
    }

private:
    /// Where the material an area is cleared from stands.
    struct Top {
        double z = 0.0;
        double restAbove = 0.0; ///< Rest machining looks for material up to here.
    };

    /// The heights of floors, the highest first, once each.
    std::string heightsText(std::vector<double> z) const {
        std::sort(z.begin(), z.end(), std::greater<>());
        std::string out;
        for (std::size_t k = 0; k < z.size(); ++k) {
            if (k == 0 || z[k - 1] - z[k] > kSameFloor) {
                out += (out.empty() ? "" : ", ") + lengthText(z[k], ctx_.unit);
            }
        }
        return out;
    }

    /// The heights of the pockets the tool does not fit in; where it fits in another one at that
    /// height, how many they are.
    void warnTooNarrow() {
        std::vector<double> none;
        std::vector<double> some;
        for (const double z : tooNarrow_) {
            const auto here = [&](double other) {
                return std::abs(other - z) <= kSameFloor;
            };
            const auto narrow = std::count_if(tooNarrow_.begin(), tooNarrow_.end(), here);
            const auto all = std::count_if(mouths_.begin(), mouths_.end(), here);
            if (all <= narrow) {
                none.push_back(z);
            } else if (std::none_of(some.begin(), some.end(), here)) {
                some.push_back(z);
                tp_.warnings.push_back(tooNarrowWarning(static_cast<std::size_t>(narrow),
                                                        static_cast<std::size_t>(all),
                                                        lengthText(z, ctx_.unit)));
            }
        }
        if (!none.empty()) {
            tp_.warnings.push_back(
                fmt::format("the tool does not fit in the pocket at Z {}", heightsText(none)));
        }
    }

    Regions opening(const std::vector<std::size_t>& set) const {
        return openingOver(floors_, pieces_, set, ctx_.chordTolerance);
    }

    /// A floor just cut over the opening above what goes deeper.
    struct CutFloor {
        double z = 0.0;
        Regions swept; ///< What the tool went over at that height.
    };

    /// The pockets to cut next to one another: one connected opening each.
    struct Pocket {
        std::vector<std::size_t> set;
        Region mouth;
        Top top;
    };

    /// Whether `floor` left none of the material over `pocket`, which goes down from it. Some stays
    /// where the entry did not fit or an obstacle was in the way.
    bool clearedOver(const CutFloor& floor, const Pocket& pocket) const {
        const double r = ctx_.tool.mill.diameter / 2.0;
        const Regions mouth{pocket.mouth};
        Regions reach;
        if (const auto room = roomFor(pocket.set, mouth)) {
            const double bottom = highestOf(pieces_, pocket.set) + p_.stockToLeaveZ;
            reach = geom2d::offset(room->centresWithoutObstacles(bottom), r, clip_);
            if (!p_.stockOutline.empty()) {
                reach = geom2d::intersect(reach, p_.stockOutline, clip_);
            }
        } else {
            reach =
                geom2d::offset(geom2d::offset(mouth, -(r + p_.stockToLeaveXY), clip_), r, clip_);
        }
        Regions standing = geom2d::subtract(reach, floor.swept, clip_);
        double noise = std::max(10.0 * ctx_.chordTolerance, 0.01);
        if (p_.restMaterial) {
            standing = geom2d::intersect(
                standing, p_.restMaterial(floor.z, std::numeric_limits<double>::infinity()), clip_);
            noise = std::max(noise, p_.restOpening);
        }
        return geom2d::offset(standing, -noise, clip_).empty();
    }

    /// The pockets that the floors of `set` make, each from `cut`, the floor above it, where that
    /// is clear over it, else from `top`.
    std::vector<Pocket> pocketsOf(const std::vector<std::size_t>& set, const Top& top,
                                  const CutFloor* cut) const {
        std::vector<Pocket> pockets;
        for (Region& mouth : opening(set)) {
            pockets.push_back({{}, std::move(mouth), top});
        }
        for (const std::size_t k : set) {
            const Vec2 inside = geom2d::interiorPoint(pieces_[k].area, ctx_.chordTolerance);
            for (Pocket& pocket : pockets) {
                if (pocket.mouth.contains(inside, ctx_.chordTolerance)) {
                    pocket.set.push_back(k);
                    break;
                }
            }
        }
        std::erase_if(pockets, [](const Pocket& pocket) { return pocket.set.empty(); });
        for (Pocket& pocket : pockets) {
            if (cut && clearedOver(*cut, pocket)) {
                pocket.top = {cut->z, cut->z};
            }
        }
        return pockets;
    }

    /// How far the tool is from a pocket.
    double distanceTo(const Region& mouth) const {
        const Vec2 here = b_->position().head<2>();
        return mouth.contains(here, ctx_.chordTolerance)
                   ? 0.0
                   : geom2d::closestPoint(mouth.outer, here).distance;
    }

    /// Clears `pockets` one after another, the nearest next, each down to its highest floor over
    /// its whole opening, then what goes deeper from there.
    void clear(std::vector<Pocket> pockets) {
        while (!pockets.empty()) {
            // The first pocket of all is the first floor's.
            auto next = pockets.begin();
            if (!b_) {
                next = std::min_element(
                    pockets.begin(), pockets.end(),
                    [](const Pocket& a, const Pocket& b) { return a.set.front() < b.set.front(); });
            } else {
                double best = std::numeric_limits<double>::infinity();
                for (auto it = pockets.begin(); it != pockets.end(); ++it) {
                    const double d = distanceTo(it->mouth);
                    if (d < best) {
                        best = d;
                        next = it;
                    }
                }
            }
            const Pocket one = std::move(*next);
            pockets.erase(next);
            Job job = jobFor(one);
            while (!job.finished()) {
                cutLevel(job, false);
            }
            const std::optional<CutFloor> floor = finish(job);
            if (!job.deeper.empty()) {
                // What is not cleared over goes from where the whole pocket did.
                clear(pocketsOf(job.deeper, one.top, floor ? &*floor : nullptr));
            }
        }
    }

    /// Clears `pockets` level by level: of all there are the highest level next, the nearest
    /// pocket's first. What goes deeper in one joins them once its highest floor is cut.
    void clearByLevel(std::vector<Pocket> pockets) {
        std::vector<std::unique_ptr<Job>> jobs;
        const auto add = [&](const std::vector<Pocket>& more, const auto& self) -> void {
            for (const Pocket& pocket : more) {
                auto job = std::make_unique<Job>(jobFor(pocket));
                if (!job->finished()) {
                    jobs.push_back(std::move(job));
                } else if (!job->deeper.empty()) {
                    self(pocketsOf(job->deeper, pocket.top, nullptr), self);
                }
            }
        };
        std::sort(pockets.begin(), pockets.end(),
                  [](const Pocket& a, const Pocket& b) { return a.set.front() < b.set.front(); });
        add(pockets, add);
        const Job* last = nullptr;
        while (!jobs.empty()) {
            double highest = -std::numeric_limits<double>::infinity();
            for (const auto& job : jobs) {
                highest = std::max(highest, job->nextZ());
            }
            auto next = jobs.end();
            double best = std::numeric_limits<double>::infinity();
            for (auto it = jobs.begin(); it != jobs.end(); ++it) {
                if ((*it)->nextZ() < highest - kSameFloor) {
                    continue;
                }
                const double d = b_ ? distanceTo((*it)->mouth) : 0.0;
                if (next == jobs.end() || d < best) {
                    best = d;
                    next = it;
                }
            }
            Job& job = **next;
            cutLevel(job, last != &job);
            last = &job;
            if (job.finished()) {
                const std::optional<CutFloor> floor = finish(job);
                const std::unique_ptr<Job> cut = std::move(*next);
                jobs.erase(next);
                last = nullptr;
                if (!cut->deeper.empty()) {
                    add(pocketsOf(cut->deeper, cut->top, floor ? &*floor : nullptr), add);
                }
            }
        }
    }

    /// One pocket on its way down to its highest floor.
    struct Job {
        Region mouth;
        Top top;
        double floorZ = 0.0;
        std::vector<std::size_t> deeper; ///< What goes on from there.
        std::unique_ptr<detail::PocketRoom> room;
        std::unique_ptr<LevelsPlan> plan;     ///< Null: nothing to cut.
        std::unique_ptr<LevelsCutter> cutter; ///< From the first level on.
        std::size_t cut = 0;                  ///< Levels.
        double from = 0.0;                    ///< Progress.
        double to = 0.0;

        bool finished() const { return !plan || cut == plan->levels.size(); }
        double nextZ() const { return plan->levels[cut]; }
    };

    Job jobFor(const Pocket& pocket) {
        ctx_.cancel.throwIfCancelled();
        const std::vector<std::size_t>& set = pocket.set;
        Job job;
        job.mouth = pocket.mouth;
        job.top = pocket.top;
        job.floorZ = highestOf(pieces_, set);
        for (const std::size_t k : set) {
            if (pieces_[k].z < job.floorZ - kSameFloor) {
                job.deeper.push_back(k);
            }
        }
        job.from = static_cast<double>(donePieces_) / static_cast<double>(total_);
        donePieces_ += set.size() - job.deeper.size();
        job.to = static_cast<double>(donePieces_) / static_cast<double>(total_);

        const double r = ctx_.tool.mill.diameter / 2.0;
        const double bottom = job.floorZ + p_.stockToLeaveZ;
        auto plan = std::make_unique<LevelsPlan>();
        const Regions area = opening(set);
        job.room = roomFor(set, area);
        plan->room = job.room.get();
        plan->allowed = job.room ? job.room->centresWithoutObstacles(bottom)
                                 : geom2d::offset(area, -(r + p_.stockToLeaveXY), clip_);
        mouths_.push_back(job.floorZ);
        if (plan->allowed.empty()) {
            // Nor in what goes deeper: it is narrower still.
            for (const std::size_t k : set) {
                tooNarrow_.push_back(pieces_[k].z);
            }
            donePieces_ += job.deeper.size();
            job.deeper.clear();
            return job;
        }
        plan->levels = depthLevels(pocket.top.z, bottom, p_.stepDown);
        if (plan->levels.empty()) {
            uncutFloors_.push_back(job.floorZ);
            return job;
        }
        plan->tree =
            buildLoopTree(plan->allowed, p_.stepoverRatio * 2.0 * r,
                          p_.direction == CutDirection::Climb, ctx_.chordTolerance, ctx_.cancel);
        workOutRooms(*plan);
        plan->topZ = pocket.top.z;
        plan->aboveTop = pocket.top.restAbove;
        for (const std::size_t k : job.deeper) {
            plan->deeper.push_back(pieces_[k].area);
        }
        job.plan = std::move(plan);
        return job;
    }

    /// The room in the pocket over the pieces `set`, when its walls are not upright and closed.
    std::unique_ptr<detail::PocketRoom> roomFor(const std::vector<std::size_t>& set,
                                                const Regions& area) const {
        std::vector<const PocketFloor*> floors;
        for (const std::size_t k : set) {
            const PocketFloor* floor = &floors_[pieces_[k].floor];
            if (std::find(floors.begin(), floors.end(), floor) == floors.end()) {
                floors.push_back(floor);
            }
        }
        auto room = std::make_unique<detail::PocketRoom>(floors, area, p_, ctx_);
        return room->plain() ? nullptr : std::move(room);
    }

    /// The next level of a pocket; `another`: the tool was last in another one.
    void cutLevel(Job& job, bool another) {
        if (!b_) {
            tp_.start.head<2>() = startOf(*job.plan, p_, ctx_);
            b_.emplace(tp_);
        }
        if (!job.cutter) {
            job.cutter =
                std::make_unique<LevelsCutter>(tp_, *b_, *job.plan, retract_, p_, ctx_, &cleared_);
        }
        if (another) {
            b_->retractTo(retract_);
        }
        job.cutter->cutNext(another);
        ++job.cut;
        ctx_.progress.report(job.from + (job.to - job.from) * static_cast<double>(job.cut) /
                                            static_cast<double>(job.plan->levels.size()),
                             "Pocket");
    }

    /// What the tool went over on a pocket's floor, for what goes deeper.
    std::optional<CutFloor> finish(Job& job) {
        if (!job.plan) {
            return std::nullopt;
        }
        const LevelsCut cut = job.cutter->finish();
        cutAnything_ = cutAnything_ || cut.any;
        if (cut.entryTooBig) {
            notEntered_.push_back(job.floorZ);
        }
        if (job.deeper.empty()) {
            return std::nullopt;
        }
        const double bottom = job.floorZ + p_.stockToLeaveZ;
        return CutFloor{bottom,
                        geom2d::sweep(detail::pathsAtDepth(tp_, cut.lastFirstMove, cut.lastStart,
                                                           bottom, ctx_.chordTolerance),
                                      ctx_.tool.mill.diameter / 2.0, clip_)};
    }

    toolpath::Toolpath& tp_;
    std::optional<toolpath::PathBuilder> b_; ///< From the first cut on, where it starts.
    const std::vector<PocketFloor>& floors_;
    const PocketParams& p_;
    const Context& ctx_;
    double retract_;
    geom2d::ClipOptions clip_;
    std::vector<FloorPiece> pieces_;
    std::size_t total_ = 0;
    std::size_t donePieces_ = 0;
    bool cutAnything_ = false;
    std::vector<ClearedAt> cleared_;
    std::vector<double> mouths_; ///< The floor of every pocket looked at.
    std::vector<double> uncutFloors_;
    std::vector<double> tooNarrow_;
    std::vector<double> notEntered_;
};

/// What the pocket() on an area found.
struct AreaCut {
    bool entryTooBig = false;  ///< As LevelsCut's.
    std::size_t tooNarrow = 0; ///< Pockets the tool does not fit in, with others it does.
};

/// The pocket() on an area; `room`: when its walls are not upright and closed.
toolpath::Toolpath pocketOn(const Regions& pocketArea, double topZ, double bottomZ,
                            const PocketParams& p, const Context& ctx,
                            const detail::PocketRoom* room, AreaCut& found) {
    using namespace detail;
    const double r = checkPocket(pocketArea.empty(), p, ctx);
    const double tol = ctx.chordTolerance;

    LevelsPlan plan;
    plan.room = room;
    plan.allowed = room ? room->centresWithoutObstacles(bottomZ + p.stockToLeaveZ)
                        : geom2d::offset(pocketArea, -(r + p.stockToLeaveXY), {tol});
    toolpath::Toolpath tp = beginToolpath(ctx, "pocket2d", pocketArea.front().bounds().center());
    if (plan.allowed.empty()) {
        tp.warnings.push_back("the tool does not fit in the pocket");
        return tp;
    }
    for (const Region& mouth : pocketArea) {
        if (geom2d::intersect(geom2d::offset(plan.allowed, r, {tol}), Regions{mouth}, {tol})
                .empty()) {
            ++found.tooNarrow;
        }
    }
    plan.tree = buildLoopTree(plan.allowed, p.stepoverRatio * 2.0 * r,
                              p.direction == CutDirection::Climb, tol, ctx.cancel);
    plan.levels = depthLevels(topZ, bottomZ + p.stockToLeaveZ, p.stepDown);
    if (plan.levels.empty()) {
        tp.warnings.push_back("nothing to cut: the pocket top is at or below its floor");
        return tp;
    }
    workOutRooms(plan);
    plan.topZ = topZ;
    plan.aboveTop = std::numeric_limits<double>::infinity();
    tp.start.head<2>() = startOf(plan, p, ctx);

    toolpath::PathBuilder b(tp);
    const double retract = std::max(ctx.heights.retract, topZ + ctx.heights.feedClearance);
    LevelsCutter cutter(tp, b, plan, retract, p, ctx);
    for (std::size_t k = 0; !cutter.finished(); ++k) {
        cutter.cutNext();
        ctx.progress.report(static_cast<double>(k + 1) / static_cast<double>(plan.levels.size()),
                            "Pocket");
    }
    const LevelsCut cut = cutter.finish();
    if (!cut.any) {
        tp.warnings.push_back("no remaining material to cut");
    }
    found.entryTooBig = cut.entryTooBig;
    b.retractTo(ctx.heights.clearance);
    return tp;
}

} // namespace

toolpath::Toolpath pocket(const Regions& pocketArea, double topZ, double bottomZ,
                          const PocketParams& p, const Context& ctx) {
    AreaCut found;
    return pocketOn(pocketArea, topZ, bottomZ, p, ctx, nullptr, found);
}

Regions pocketOpening(const std::vector<PocketFloor>& floors, double chordTolerance) {
    const std::vector<FloorPiece> pieces = piecesOf(floors);
    std::vector<std::size_t> all(pieces.size());
    std::iota(all.begin(), all.end(), std::size_t{0});
    return openingOver(floors, pieces, all, chordTolerance);
}

toolpath::Toolpath pocket(const std::vector<PocketFloor>& floors, double topZ,
                          const PocketParams& p, const Context& ctx) {
    const auto noArea = [](const PocketFloor& floor) {
        return floor.area.empty();
    };
    (void)checkPocket(floors.empty() || std::ranges::all_of(floors, noArea), p, ctx);
    const auto [low, high] = std::ranges::minmax_element(floors, {}, &PocketFloor::z);
    if (high->z - low->z <= kSameFloor) {
        Regions area;
        std::vector<const PocketFloor*> all;
        for (const PocketFloor& floor : floors) {
            area =
                area.empty() ? floor.area : geom2d::unite(area, floor.area, {ctx.chordTolerance});
            all.push_back(&floor);
        }
        if (area.size() == 1 || p.order == PocketOrder::ByLevel) {
            const detail::PocketRoom room(all, area, p, ctx);
            AreaCut found;
            toolpath::Toolpath tp = pocketOn(area, topZ, floors.front().z, p, ctx,
                                             room.plain() ? nullptr : &room, found);
            const std::string z = lengthText(floors.front().z, ctx.unit);
            if (found.tooNarrow > 0) {
                tp.warnings.push_back(tooNarrowWarning(found.tooNarrow, area.size(), z));
            }
            if (found.entryTooBig) {
                tp.warnings.push_back(entryWarning(z));
            }
            return tp;
        }
    }
    const auto first = std::ranges::find_if_not(floors, noArea);
    toolpath::Toolpath tp = beginToolpath(ctx, "pocket2d", first->area.front().bounds().center());
    FloorsCutter(tp, floors, topZ, p, ctx).run(topZ);
    return tp;
}

toolpath::Toolpath zLevelRough(const geom3d::Mesh& part, const Regions& stockOutline, double topZ,
                               double bottomZ, const ZLevelRoughParams& zp, const Context& ctx) {
    using namespace detail;
    const double r = requireMillingTool(ctx.tool);
    if (part.isEmpty()) {
        throw Error(ErrorCode::InvalidArgument, "Z-level roughing needs the part's surface");
    }
    if (stockOutline.empty()) {
        throw Error(ErrorCode::InvalidArgument, "Z-level roughing needs the stock outline");
    }
    if (zp.stepDown <= 0.0 || zp.stepoverRatio <= 0.0 || zp.stepoverRatio > 1.0) {
        throw Error(ErrorCode::InvalidArgument, "invalid step down or stepover");
    }
    const double tol = ctx.chordTolerance;
    const geom2d::ClipOptions clip{tol};
    const double stepover = zp.stepoverRatio * 2.0 * r;
    const bool climb = zp.direction != CutDirection::Conventional; // Both: climbing (DL-0127)
    const double noise = std::max(10.0 * tol, 0.01);
    const double rim = std::max(noise, 0.2 * r);

    // Forbidden tool-centre areas come from the real tool's drop-cutter surface: the tip must
    // stay stock-to-leave (Z) above it, and the area grows by stock-to-leave (XY).
    const DropCutter dc(part, Cutter(ctx.tool));
    const geom3d::Aabb3 bounds = part.bounds();
    const double res = zp.resolution > 0.0 ? zp.resolution : std::clamp(r / 4.0, 0.1, 2.0);
    geom2d::Aabb2 area;
    for (const auto& region : stockOutline) {
        area.extend(region.bounds());
    }
    area.extend(bounds.min.head<2>());
    area.extend(bounds.max.head<2>());
    area.min -= Vec2::Constant(r + rim + 3.0 * res);
    area.max += Vec2::Constant(r + rim + 3.0 * res);
    const double floor = std::min(bounds.min.z(), bottomZ) - 10.0;
    const HeightField field = computeHeightField(dc, area, res, floor, ctx.cancel);
    // Outside the machining boundary tool centres are forbidden as over the part: the material
    // past the tool's reach from the boundary is left standing, and the clearing keeps its
    // engagement, entries and links in the boundary.
    Regions outsideBoundary;
    if (!zp.boundary.empty()) {
        const Vec2 margin = Vec2::Constant(4.0 * r + 10.0);
        outsideBoundary = geom2d::subtract(
            Regions{{Polyline::rectangle(area.min - margin, area.max + margin), {}}}, zp.boundary,
            clip);
    }

    toolpath::Toolpath tp = beginToolpath(ctx, "zlevel_rough", area.min);
    // Step-down levels: evenly spaced from the top, at most the step down apart, wherever the
    // flats are. Between them come partial levels (`fine`): the fine step down's, and with flat
    // area levels one at every flat (its height plus the Z allowance) that no step-down level
    // lands on. A partial level takes only what the level under it cannot reach (the stock over
    // a flat, the stair on a sloped wall), from the step-down level above in one go.
    struct Level {
        double z = 0.0;
        bool onFlat = false;
        /// A partial level (between the step-down levels): it takes only the material the level
        /// below cannot reach (the stock over a flat, the stair on sloped and rounded walls).
        bool fine = false;
        std::size_t coarseBelow = 0; ///< For a partial level: the step-down level under it.
    };
    // Levels a hair apart are one (a flat a hair under a level keeps a hair more).
    const double merge = std::max(0.01, 0.02 * zp.stepDown);
    std::vector<double> flatHeights; // highest first
    if (zp.flatAreaLevels) {
        for (const FlatLevel& flat : flatLevels(part, degToRad(0.5), std::max(tol, 0.001), tol)) {
            const double z = flat.z + zp.stockToLeaveZ;
            if (z < topZ - 1e-6 && z > bottomZ + 1e-6 &&
                (flatHeights.empty() || flatHeights.back() - z > merge)) {
                flatHeights.push_back(z); // flatLevels() lists the highest first
            }
        }
    }
    std::vector<Level> coarseLevels;
    for (const double z : depthLevels(topZ, bottomZ, zp.stepDown)) {
        Level coarse{z};
        // A step-down level on a flat, or a hair above it: the flat needs no level of its own.
        // (Below it, the flat is out of the level's reach.)
        std::erase_if(flatHeights, [&](double flat) {
            if (z >= flat - 1e-6 && z - flat <= merge) {
                coarse.onFlat = coarse.onFlat || std::abs(z - flat) < 1e-6;
                return true;
            }
            return false;
        });
        coarseLevels.push_back(coarse);
    }
    if (coarseLevels.empty()) {
        tp.warnings.push_back("nothing to cut: the top is at or below the bottom");
        return tp;
    }
    std::vector<Level> levels;
    const bool useFine = zp.fineStepDown > 0.0 && zp.fineStepDown < zp.stepDown - 1e-9;
    double segmentTop = topZ;
    for (const Level& coarse : coarseLevels) {
        // The partial levels above this step-down level, highest first: the flats', and the fine
        // ones evenly spaced at most the fine step down apart between the step-down levels and
        // the flats (so none comes a hair from a flat, and none further than the fine step from
        // the next).
        std::vector<Level> partial;
        std::vector<double> breaks{segmentTop};
        for (const double z : flatHeights) { // highest first
            if (z < segmentTop - 1e-6 && z > coarse.z + 1e-6) {
                partial.push_back({z, true, true});
                breaks.push_back(z);
            }
        }
        breaks.push_back(coarse.z);
        if (useFine) {
            for (std::size_t m = 0; m + 1 < breaks.size(); ++m) {
                const std::vector<double> zs =
                    depthLevels(breaks[m], breaks[m + 1], zp.fineStepDown);
                for (std::size_t k = 0; k + 1 < zs.size(); ++k) {
                    partial.push_back({zs[k], false, true});
                }
            }
        }
        std::sort(partial.begin(), partial.end(),
                  [](const Level& x, const Level& y) { return x.z > y.z; });
        const std::size_t coarseAt = levels.size() + partial.size();
        for (Level& level : partial) {
            level.coarseBelow = coarseAt;
            levels.push_back(level);
        }
        levels.push_back(coarse);
        segmentTop = coarse.z;
    }
    // On a flat's level the tip is exactly the allowance above the flat, which must not count
    // as forbidden.
    const double flatSlack = std::max(10.0 * tol, 0.002);

    toolpath::PathBuilder b(tp);
    const double retract = std::max(ctx.heights.retract, topZ + ctx.heights.feedClearance);
    std::size_t linksChecked = 0; // refuseZeroLinkFeed
    bool cutAnything = false;
    std::vector<Vec2> noEntry; // closed areas left: no helix or ramp fits, or Entry is Plunge
    // The levels are planned before any is cut. Without in-process material, material is cut
    // at the deepest level the step down allows: a level's own material is what the tool can
    // reach there but not at the deepest level within a step down of the top of its column
    // (over the part's top faces, for instance); the rest is left to that deeper level, which
    // then takes a column from the same top in one go (the stock around a part lower than a
    // step down, in one pass instead of one per level). Levels run in the order of their
    // column tops, the deeper first among equals, so what a deeper column cleared is air to
    // the levels above it (the top of a boss is then entered from the cleared outside).
    // Fine levels take, after all the step-down levels, the band next to a sloped or rounded
    // wall that the step-down level under them cannot reach (the part is wider there). Like the
    // step-down levels, material is taken at the deepest fine level that reaches it, from the
    // top of the column (the step-down level above) in one go: the stock over a face between
    // the step-down levels by the fine level just above the face, the band along a sloped wall
    // ring by ring, each ring by the deepest level that reaches it. Deepest first, so each is
    // entered from the air cleared beside it.
    struct Plan {
        double z = 0.0;
        double zAbove = 0.0;    ///< The level above (for in-process material).
        double columnTop = 0.0; ///< The level's material stands from here.
        Regions forbidden;
        Regions partZone; ///< Material under the part and its allowance at this level.
        Regions material;
    };
    std::vector<std::size_t> coarseIndex; // positions of the step-down levels in `levels`
    for (std::size_t li = 0; li < levels.size(); ++li) {
        if (!levels[li].fine) {
            coarseIndex.push_back(li);
        }
    }
    std::vector<Plan> plans(levels.size());
    for (std::size_t li = 0; li < levels.size(); ++li) {
        Plan& plan = plans[li];
        plan.z = levels[li].z;
        if (levels[li].fine) {
            // The column stands from the step-down level above.
            const auto below =
                std::find(coarseIndex.begin(), coarseIndex.end(), levels[li].coarseBelow);
            const bool first = below == coarseIndex.begin();
            plan.zAbove = first ? std::numeric_limits<double>::infinity() : levels[*(below - 1)].z;
            plan.columnTop = first ? topZ : levels[*(below - 1)].z;
        } else {
            // The step-down levels see one another only (fine ones between change nothing).
            const auto it = std::find(coarseIndex.begin(), coarseIndex.end(), li);
            const bool first = it == coarseIndex.begin();
            plan.zAbove = first ? std::numeric_limits<double>::infinity() : levels[*(it - 1)].z;
            plan.columnTop = first ? topZ : levels[*(it - 1)].z;
        }
        const double slack = levels[li].onFlat ? flatSlack : 0.0;
        plan.forbidden = thinned(forbiddenRegions(dc, field, plan.z - zp.stockToLeaveZ + slack,
                                                  floor, std::max(tol, 1e-3)),
                                 tol, true, clip);
        if (zp.stockToLeaveXY > 0.0) {
            plan.forbidden = geom2d::offset(plan.forbidden, zp.stockToLeaveXY, clip);
        }
        if (!outsideBoundary.empty()) {
            plan.forbidden = geom2d::unite(plan.forbidden, outsideBoundary, clip);
        }
        // The in-process stock still holds the part: only material outside the part and its
        // allowance (the forbidden area shrunk back by the tool radius) is rest. Without this
        // every wall would be traced again.
        const double zoneInset = -r + (zp.material ? zp.materialSlack : 0.0);
        plan.partZone = geom2d::offset(plan.forbidden, zoneInset, clip);
        // Where the tool, its shank or its holder would come too near an obstacle at this
        // level (DL-0034) tool centres are forbidden as over the part: the level is cleared
        // around it, and the material only that reaches stays.
        if (!zp.keepOut.empty()) {
            Regions all;
            for (const KeepOut& k : zp.keepOut) {
                if (k.at) {
                    all = geom2d::unite(all, k.at(plan.z), clip);
                }
            }
            if (!all.empty()) {
                plan.forbidden = geom2d::unite(plan.forbidden, all, clip);
                plan.partZone = geom2d::offset(plan.forbidden, zoneInset, clip);
            }
        }
    }
    auto tidy = [&](Regions regions) {
        regions = geom2d::offset(geom2d::offset(regions, -noise, clip), noise, clip);
        std::erase_if(regions, [](const Region& piece) { return piece.area() < 1e-3; });
        return regions;
    };
    // In rest roughing, the in-process material a level's tool can take: outside the part zone,
    // and near the level, where the tool is narrower than its radius (its corner radius, a
    // ball, a cone), outside the zone of its width there. The foot of each wall an earlier
    // tool's corner radius left on a floor counted as rest wherever the stock's cells stood
    // past the part zone's slack, and a tool with as large a corner ran the whole wall again
    // to leave it as it was (#427).
    const Cutter shape(ctx.tool);
    const double cornerHeight = shape.lo(r);
    const auto widthAt = [&](double h) { // the tool's radius h above its tip
        double lo = 0.0;
        double hi = r;
        for (int k = 0; k < 40; ++k) {
            const double mid = 0.5 * (lo + hi);
            (shape.lo(mid) <= h ? lo : hi) = mid;
        }
        return lo;
    };
    // The band feet, from the tip to the top of the corner, so close that the tool's height and
    // width change by at most half the part zone's slack from one foot to the next.
    std::vector<double> feet;
    if (cornerHeight > 1e-9) {
        for (double step = std::max(0.5 * zp.materialSlack, 0.02);; step *= 2.0) {
            feet.assign(1, 0.0);
            while (feet.back() < cornerHeight && feet.size() <= 32) {
                const double h = feet.back();
                feet.push_back(
                    std::min({h + step, shape.lo(std::min(widthAt(h) + step, r)), cornerHeight}));
            }
            if (feet.back() >= cornerHeight) {
                break;
            }
        }
    }
    const auto restMaterial = [&](const Plan& plan) {
        // From the height where the tool has its whole radius (within a slab thinner than
        // twice that, from half the slab), outside the part zone.
        const double full =
            std::min(feet.empty() ? 0.0 : cornerHeight, 0.5 * (plan.zAbove - plan.z));
        Regions out =
            geom2d::subtract(zp.material(plan.z + full, plan.zAbove), plan.partZone, clip);
        // Below it, band by band: material standing above the band's foot, outside the zone of
        // the tool's width at the band's top. Stock the tool reaches anywhere in the band is
        // kept; the fillet a corner as large leaves stays out, its foot within a step of the
        // zone.
        for (std::size_t k = 0; k + 1 < feet.size() && feet[k] < full; ++k) {
            const Regions zone =
                geom2d::offset(plan.forbidden, -widthAt(feet[k + 1]) + zp.materialSlack, clip);
            out = geom2d::unite(
                out, geom2d::subtract(zp.material(plan.z + feet[k], plan.zAbove), zone, clip),
                clip);
        }
        return out;
    };
    std::vector<std::size_t> order = coarseIndex;
    if (zp.material) {
        for (const std::size_t li : coarseIndex) {
            Plan& plan = plans[li];
            plan.material = tidy(restMaterial(plan));
        }
    } else {
        std::vector<Regions> reach(levels.size()); // material the tool can reach at the level
        for (std::size_t li = 0; li < levels.size(); ++li) {
            reach[li] = tidy(geom2d::subtract(stockOutline, plans[li].partZone, clip));
        }
        for (std::size_t ci = 0; ci < coarseIndex.size(); ++ci) {
            const std::size_t li = coarseIndex[ci];
            // The column's top: the top of the shallowest slab within a step down above.
            for (std::size_t above = 0; above < ci; ++above) {
                const double top = above == 0 ? topZ : levels[coarseIndex[above - 1]].z;
                if (top - plans[li].z <= zp.stepDown + 1e-6) {
                    plans[li].columnTop = std::max(plans[li].columnTop, top);
                }
            }
        }
        for (std::size_t ci = 0; ci < coarseIndex.size(); ++ci) {
            const std::size_t li = coarseIndex[ci];
            // What the deepest level within a step down of this column's top can reach is
            // left to that level.
            std::size_t deepest = li;
            for (std::size_t m = ci + 1; m < coarseIndex.size(); ++m) {
                if (plans[li].columnTop - plans[coarseIndex[m]].z <= zp.stepDown + 1e-6) {
                    deepest = coarseIndex[m];
                }
            }
            plans[li].material =
                deepest == li ? reach[li] : tidy(geom2d::subtract(reach[li], reach[deepest], clip));
        }
        std::stable_sort(order.begin(), order.end(), [&](std::size_t x, std::size_t y) {
            if (std::abs(plans[x].columnTop - plans[y].columnTop) > 1e-9) {
                return plans[x].columnTop > plans[y].columnTop;
            }
            return plans[x].z < plans[y].z;
        });
    }
    std::vector<std::size_t> fineOrder;
    for (std::size_t li = 0; li < levels.size(); ++li) {
        if (!levels[li].fine) {
            continue;
        }
        // The band: material the tool reaches at this level (anywhere up the column) that the
        // level under it (the next fine one, or the step-down one) cannot reach, being in its
        // part zone: each point goes to the deepest level that reaches it.
        Plan& plan = plans[li];
        const Regions here =
            zp.material ? restMaterial(plan) : geom2d::subtract(stockOutline, plan.partZone, clip);
        // (Its part zone grown by the cell the clearing's pass along a wall leaves past the
        // allowance: that film over a wall the level under ends at, the edge of a pocket under a
        // flat, is this level's to cut. Left to the level under, which cuts to the film, it stood
        // over the flat to the top of the column and the flat's rapids ran through it.)
        plan.material = tidy(geom2d::intersect(
            here, geom2d::offset(plans[li + 1].partZone, clearingCell(r) + tol, clip), clip));
        fineOrder.push_back(li);
    }
    // Column by column from the top, the deepest first in each.
    std::stable_sort(fineOrder.begin(), fineOrder.end(), [&](std::size_t x, std::size_t y) {
        if (std::abs(plans[x].columnTop - plans[y].columnTop) > 1e-9) {
            return plans[x].columnTop > plans[y].columnTop;
        }
        return plans[x].z < plans[y].z;
    });
    order.insert(order.end(), fineOrder.begin(), fineOrder.end());

    // What is cut: at each level, the pieces of allowed tool centres (which may leave the
    // stock by r + rim at open sides, never enter the forbidden area, and only go where they
    // reach material of the level), in the levels' order.
    const auto centresFor = [&](const Plan& plan, const Regions& material) {
        Regions centres =
            geom2d::subtract(geom2d::offset(material, r + rim, clip), plan.forbidden, clip);
        centres = geom2d::offset(geom2d::offset(centres, -noise, clip), noise, clip);
        centres = thinned(centres, tol, false, clip);
        std::erase_if(centres, [](const Region& piece) { return piece.area() < 1e-3; });
        return centres;
    };
    struct Item {
        std::size_t plan = 0;
        Region piece;
        std::size_t area = 0; ///< Area by area: the area it belongs to (else all the same).
    };
    std::vector<Item> items;
    std::vector<int> itemsLeft(plans.size(), 0); // per plan, not cut yet
    // Per plan, the material its clearings left standing (ClearingReport::uncut): not cut.
    std::vector<Regions> uncut(plans.size());
    for (const std::size_t pi : order) {
        const Plan& plan = plans[pi];
        if (plan.material.empty()) {
            continue;
        }
        for (Region& piece : centresFor(plan, plan.material)) {
            items.push_back({pi, std::move(piece)});
            ++itemsLeft[pi];
        }
    }
    if (zp.byArea && items.size() > 1) {
        // Area by area: pieces standing over one another (overlapping in XY) across the levels
        // form an area; each area goes through all its levels, in the order above, before the
        // next (the areas in the order their first pieces come).
        std::vector<std::size_t> group(items.size());
        for (std::size_t i = 0; i < items.size(); ++i) {
            group[i] = i;
        }
        const auto find = [&](std::size_t i) {
            while (group[i] != i) {
                group[i] = group[group[i]];
                i = group[i];
            }
            return i;
        };
        for (std::size_t i = 0; i < items.size(); ++i) {
            const geom2d::Aabb2 bi = items[i].piece.bounds();
            for (std::size_t j = i + 1; j < items.size(); ++j) {
                const geom2d::Aabb2 bj = items[j].piece.bounds();
                if (find(i) == find(j) || bi.min.x() > bj.max.x() || bj.min.x() > bi.max.x() ||
                    bi.min.y() > bj.max.y() || bj.min.y() > bi.max.y()) {
                    continue;
                }
                if (!geom2d::intersect({items[i].piece}, {items[j].piece}, clip).empty()) {
                    group[find(j)] = find(i);
                }
            }
        }
        std::vector<std::size_t> rank(items.size(), items.size()); // a group's first item
        for (std::size_t i = 0; i < items.size(); ++i) {
            rank[find(i)] = std::min(rank[find(i)], i);
        }
        std::vector<std::size_t> byGroup(items.size());
        for (std::size_t i = 0; i < items.size(); ++i) {
            byGroup[i] = i;
        }
        std::stable_sort(byGroup.begin(), byGroup.end(), [&](std::size_t left, std::size_t right) {
            return rank[find(left)] < rank[find(right)];
        });
        std::vector<Item> ordered;
        ordered.reserve(items.size());
        for (const std::size_t i : byGroup) {
            items[i].area = rank[find(i)];
            ordered.push_back(std::move(items[i]));
        }
        items = std::move(ordered);
    }

    // Columns cut so far (stock space; without in-process material), with the level that cut
    // them: air to a level only when cut down to it or further (an upper level's cut leaves
    // the slab below it standing; counted as air, a closed pocket's lower levels found no
    // entry anywhere and were skipped without a word).
    std::vector<std::pair<double, Regions>> cleared;
    // In rest roughing, the material this operation has cut (the in-process stock is the one
    // before it): each piece's reach, with the slab of its level. Without it a later level (a
    // fine one over a face the step-down level had cleared around) saw no air anywhere and was
    // cut as a closed pocket, entered by a helix.
    struct RestCut {
        double lo = 0.0;
        double hi = 0.0;
        Regions regions;
    };
    std::vector<RestCut> restCuts;
    // In rest roughing, the material at or above z still standing: the in-process stock less
    // what the levels cut so far took, slab by slab (between every slab boundary above z, less
    // the regions of the cuts whose slab spans it).
    const auto restAbove = [&](double z, const Regions& partZone) {
        std::vector<double> slabs{z, std::numeric_limits<double>::infinity()};
        for (const RestCut& c : restCuts) {
            for (const double edge : {c.lo, c.hi}) {
                if (edge > z + 1e-9 && std::isfinite(edge)) {
                    slabs.push_back(edge);
                }
            }
        }
        std::sort(slabs.begin(), slabs.end());
        slabs.erase(
            std::unique(slabs.begin(), slabs.end(),
                        [](double left, double right) { return std::abs(left - right) < 1e-9; }),
            slabs.end());
        Regions standing;
        for (std::size_t k = 0; k + 1 < slabs.size(); ++k) {
            const double lo = slabs[k];
            const double hi = slabs[k + 1];
            Regions slab = geom2d::subtract(zp.material(lo, hi), partZone, clip);
            for (const RestCut& c : restCuts) {
                if (c.lo <= lo + 1e-9 && c.hi >= hi - 1e-9) {
                    slab = geom2d::subtract(slab, c.regions, clip);
                }
            }
            standing = geom2d::unite(standing, slab, clip);
        }
        return tidy(standing);
    };
    // Those cut down to a height or further, kept for each height asked for and added to since.
    struct ClearedTo {
        std::size_t seen = 0; ///< How many of `cleared` are in, or not as deep.
        Regions regions;
    };
    std::map<double, ClearedTo> clearedTo;
    const auto clearedDownTo = [&](double z) -> const Regions& {
        ClearedTo& all = clearedTo[z];
        for (; all.seen < cleared.size(); ++all.seen) {
            const auto& [zc, regions] = cleared[all.seen];
            if (zc <= z + 1e-9) {
                all.regions = geom2d::unite(all.regions, regions, clip);
            }
        }
        return all.regions;
    };
    // Material over the top of the column a level is cut in. On plain stock, what the levels above
    // could not take there: it stands to the top, and hops at the approach height went through it.
    // (Not the film they leave along the walls: hops keep a cell off those.) In rest roughing, the
    // in-process stock less what this operation's levels above have cut. (The in-process stock
    // alone put the levels this operation had just cleared over every lower one, so no link at
    // depth was clear there and the circles went round through the air.)
    const auto standingOver = [&](const Plan& plan) {
        if (!std::isfinite(plan.zAbove)) {
            return Regions{};
        }
        if (zp.material) {
            return restAbove(plan.zAbove, plan.partZone);
        }
        return tidy(geom2d::subtract(
            geom2d::subtract(stockOutline, clearedDownTo(plan.columnTop), clip),
            geom2d::offset(plan.partZone, 2.0 * clearingCell(r) + tol, clip), clip));
    };
    // The material standing at a level or above it, simplified to a tenth of the chord tolerance
    // before it is grown by the tool's radius (here and below): the levels under this one cleared
    // nearly the same outlines, and where they left the films along the walls (the pass along the
    // walls off, #334), what stands of them came out with points micrometres apart, zigzagging.
    // Grown with each of those points, each a corner, those outlines took most of the operation's
    // time (a pocket with two posts: 2 minutes, against 9 s with the pass along the walls, #489).
    const auto standingAt = [&](const Plan& plan) {
        return detail::simplified(zp.material
                                      ? restAbove(plan.z, plan.partZone)
                                      : geom2d::subtract(stockOutline, clearedDownTo(plan.z), clip),
                                  0.1 * tol, tol);
    };
    // How a level's material is cleared from a piece of its tool centres, but for what stands round
    // it (next).
    const auto clearingOf = [&](const Plan& plan, const Region& piece) {
        LevelClearing in;
        in.area = piece;
        in.material = plan.material;
        in.forbidden = plan.forbidden;
        in.tallTop = topZ + ctx.heights.entry();
        in.toolRadius = r;
        in.stepover = stepover;
        in.z = plan.z;
        in.approachZ = plan.columnTop + ctx.heights.entry();
        in.retract = retract;
        // In rest roughing the in-process stock over the part's allowance (and the slack the
        // part zone keeps) is nobody's material, of any height: entries beside the part come
        // down from the retract height (a rapid to the approach height beside the dome grazed
        // the stair the rough left, 0.09 mm deep).
        if (zp.material) {
            in.nearPartZ = retract;
        }
        in.climb = climb;
        in.both = zp.direction == CutDirection::Both;
        in.entry = zp.entry;
        in.rampAngle = zp.rampAngle;
        in.helixRadius = zp.helixRadius;
        in.minHelixRadius = zp.minHelixRadius;
        in.leadRadius = zp.leadRadius;
        in.minPathRadius = zp.minPathRadius;
        in.maxEngagement = zp.maxEngagement;
        in.wallPass = zp.wallPass;
        in.minPieceArea = zp.minPieceArea;
        in.maxStayDown = zp.maxStayDown;
        in.fullRetract = zp.fullRetract;
        return in;
    };
    // Adds to it what stands round it: `above` at the level or above it, `over` above its column.
    const auto surround = [&](LevelClearing& in, const Plan& plan, const Regions& above,
                              const Regions& over) {
        // Where the tool is clear of every material at or above this level it may plunge and
        // start from; in rest roughing hops must also miss material above the level.
        const Regions aboveReach = geom2d::offset(above, r + 0.5 * rim, clip);
        in.air = geom2d::subtract(Regions{in.area}, aboveReach, clip);
        // Around the piece, where nothing at or above the level and not the part is within the
        // tool's reach: links may leave the piece there (around a part reaching the stock's
        // edge, in the air beside the stock).
        geom2d::Aabb2 around = in.area.bounds();
        around.min -= Vec2::Constant(3.0 * r + 1.0);
        around.max += Vec2::Constant(3.0 * r + 1.0);
        in.travel = geom2d::subtract(
            geom2d::subtract(Regions{{Polyline::rectangle(around.min, around.max), {}}},
                             plan.forbidden, clip),
            aboveReach, clip);
        // Material at or above the level that is not this level's (left to a deeper level that
        // runs later, standing over the slab): not on the clearing's grid, so links keep clear.
        in.others =
            tidy(geom2d::subtract(geom2d::subtract(above, in.material, clip), plan.partZone, clip));
        in.standing =
            geom2d::offset(detail::simplified(in.others, 0.1 * tol, tol), r + 0.5 * rim, clip);
        if (zp.material) {
            in.overhead = geom2d::offset(over, r + 0.5 * rim, clip);
        } else if (!over.empty()) {
            in.tall = geom2d::offset(detail::simplified(over, 0.1 * tol, tol), r + 0.5 * rim, clip);
        }
#if OCAM_DEV_TRACES
        if (std::getenv("OCAM_CLEARING_DEBUG") != nullptr) {
            std::fprintf(
                stderr, "DBG item z %.3f top %.3f material %.1f piece %.1f air %.1f cleared %.1f\n",
                plan.z, plan.columnTop, geom2d::totalArea(in.material), in.area.area(),
                geom2d::totalArea(in.air), geom2d::totalArea(above));
        }
#endif
    };
    const auto clear = [&](const LevelClearing& in) {
        ClearingReport report = clearLevelEngagement(b, in, ctx);
        // A link at depth at a link feed of 0: refused now, not once every level is cut (#412).
        refuseZeroLinkFeed(tp, linksChecked, ctx);
        cutAnything = cutAnything || report.cutAnything;
        if (report.noEntry && std::none_of(noEntry.begin(), noEntry.end(), [&](const Vec2& q) {
                return (q - *report.noEntry).norm() < r; // the same area at another level
            })) {
            noEntry.push_back(*report.noEntry);
        }
        return report;
    };
    // Cut at a level, from it up to `top`.
    const auto record = [&](const Plan& plan, double top, Regions cut) {
        if (cut.empty()) {
            return;
        }
        if (zp.material) {
            restCuts.push_back({plan.z, top, std::move(cut)});
        } else {
            cleared.emplace_back(plan.z, std::move(cut));
        }
    };
    // What the levels under one left standing in its column (too thin to chase, or with no room
    // there for a cut within the limit) against material of its own that is worth a cut. Not what
    // stands over the column too: that is deeper than a step down.
    const auto leftAgainst = [&](const Plan& plan, const Regions& above, const Regions& over,
                                 const LevelClearing& own) {
        const double cell = clearingCell(r);
        Regions under;
        for (std::size_t li = 0; li < plans.size(); ++li) {
            if (plans[li].z < plan.z - 1e-9) {
                under.insert(under.end(), uncut[li].begin(), uncut[li].end());
            }
        }
        // What of it still stands: as recorded and a cell further, for the film a level's pass
        // along a wall leaves there. (Not told of the film, the tool met 41° where the limit was
        // 37° in the corners of a pocket, and ended its cuts on it between two bosses, with a lift
        // for each.)
        under = geom2d::intersect(under, geom2d::offset(above, cell + tol, clip), clip);
        if (under.empty()) {
            return under;
        }
        under = tidy(geom2d::subtract(under, geom2d::unite(plan.partZone, over, clip), clip));
        const Regions beside = geom2d::offset(detail::worthEntering(own, ctx), 2.0 * cell, clip);
        std::erase_if(under, [&](const Region& stock) {
            return geom2d::intersect({stock}, beside, clip).empty();
        });
        return under;
    };
    for (std::size_t n = 0; n < items.size(); ++n) {
        ctx.cancel.throwIfCancelled();
        if (n > 0) {
            // Among the pieces of this level still to cut, the nearest to the tool next: in the
            // order the pieces happened to come, the rapids between a level's pieces crossed
            // the part again and again (seven of 50 to 125 mm on the titanium part).
            const Vec2 here = b.position().head<2>();
            const auto distance = [&](const Item& candidate) {
                return candidate.piece.contains(here, tol)
                           ? 0.0
                           : geom2d::closestPoint(candidate.piece.outer, here).distance;
            };
            std::size_t nearest = n;
            double nearestDistance = distance(items[n]);
            // (Within its area too: area by area, the next area waits for this one's levels.)
            for (std::size_t k = n + 1; k < items.size() && items[k].plan == items[n].plan &&
                                        items[k].area == items[n].area;
                 ++k) {
                const double d = distance(items[k]);
                if (d < nearestDistance) {
                    nearestDistance = d;
                    nearest = k;
                }
            }
            std::swap(items[n], items[nearest]);
        }
        const Item& item = items[n];
        const Plan& plan = plans[item.plan];
        const Regions above = standingAt(plan);
        const Regions over = standingOver(plan);
        LevelClearing in = clearingOf(plan, item.piece);
        // What the levels under this one left against its own material is cut with it, from where
        // the tool is clear of both: with material of its own there it has more room than they had.
        // (Beside what they left, its own alone left the tool no place to start: whole fine steps
        // of a dome were skipped, and the plug in a gap stood to the top of the stock with every
        // step's material behind it.)
        if (const Regions under = leftAgainst(plan, above, over, in); !under.empty()) {
            in.material = geom2d::unite(in.material, under, clip);
            in.material = geom2d::offset(geom2d::offset(in.material, noise, clip), -noise, clip);
            // The tool's centres reach out to it, and may take in others of the level's pieces.
            const auto meets = [&](const Region& other) {
                return !geom2d::intersect({in.area}, {other}, clip).empty();
            };
            Regions wider = centresFor(plan, in.material);
            if (const auto it = std::ranges::find_if(wider, meets); it != wider.end()) {
                in.area = std::move(*it);
            }
            for (std::size_t k = items.size(); k-- > n + 1;) {
                if (items[k].plan == item.plan && items[k].area == item.area &&
                    meets(items[k].piece)) {
                    items.erase(items.begin() + static_cast<std::ptrdiff_t>(k));
                    --itemsLeft[item.plan];
                }
            }
        }
        surround(in, plan, above, over);
        const ClearingReport report = clear(in);
        // What this piece reached is cleared; the level's whole material once all of its
        // pieces are done.
        // Less what it left standing (wedges too small to chase, say): a later level's rapid
        // at the feed clearance, under the level above when the step is the smaller, ran into
        // one beside the dome's rest roughing.
        Regions& left = uncut[item.plan];
        left = geom2d::unite(left, report.uncut, clip);
        record(plan, plan.zAbove,
               geom2d::subtract(
                   geom2d::intersect(in.material, geom2d::offset({in.area}, r + rim, clip), clip),
                   left, clip));
        // And what it took of other levels' stock. (Left on record, it kept the steps over it from
        // starting beside stock that was gone.)
        record(plan, std::numeric_limits<double>::infinity(),
               tidy(geom2d::subtract(in.others, report.others, clip)));
        if (--itemsLeft[item.plan] == 0) {
            record(plan, plan.zAbove, geom2d::subtract(plan.material, left, clip));
        }
        b.retractTo(retract);
        ctx.progress.report(static_cast<double>(n + 1) / items.size(), "Z-level roughing");
    }
    if (!cutAnything && noEntry.empty()) {
        tp.warnings.push_back("no stock to remove around the part");
    }
    b.retractTo(ctx.heights.clearance);
    return tp;
}

std::vector<FlatLevel> flatLevels(const geom3d::Mesh& part, double maxSlope, double zTolerance,
                                  double chordTolerance) {
    const double minNz = std::cos(std::clamp(maxSlope, 0.0, kPi / 4.0)) - 1e-12;
    struct Facet {
        double z;
        std::size_t t;
    };
    std::vector<Facet> facets;
    for (std::size_t t = 0; t < part.triangles.size(); ++t) {
        const Vec3 n = part.triangleNormal(t);
        if (n.z() < minNz) {
            continue;
        }
        const auto& tri = part.triangles[t];
        const double z =
            (part.vertices[tri[0]].z() + part.vertices[tri[1]].z() + part.vertices[tri[2]].z()) /
            3.0;
        facets.push_back({z, t});
    }
    std::sort(facets.begin(), facets.end(), [](const Facet& a, const Facet& b) {
        return a.z > b.z || (a.z == b.z && a.t < b.t);
    });
    const geom2d::ClipOptions clip{chordTolerance};
    const double close = std::max(10.0 * chordTolerance, 0.005);
    std::vector<FlatLevel> levels;
    for (std::size_t i = 0; i < facets.size();) {
        // Facets within zTolerance below the group's first (highest) one share a level.
        std::size_t j = i;
        Regions pieces;
        double weighted = 0.0;
        double total = 0.0;
        for (; j < facets.size() && facets[i].z - facets[j].z <= zTolerance; ++j) {
            const auto& tri = part.triangles[facets[j].t];
            std::vector<Vec2> pts{part.vertices[tri[0]].head<2>(), part.vertices[tri[1]].head<2>(),
                                  part.vertices[tri[2]].head<2>()};
            Polyline outline = Polyline::fromPoints(pts, true);
            const double area = outline.signedArea();
            if (std::abs(area) < 1e-12) {
                continue;
            }
            if (area < 0.0) {
                outline.reverse(); // regions are counter-clockwise
            }
            pieces.push_back({std::move(outline), {}});
            weighted += facets[j].z * std::abs(area);
            total += std::abs(area);
        }
        if (total > 0.0) {
            Regions area = geom2d::unite(pieces, {}, clip);
            // Close the hairline gaps between facets that do not quite meet.
            area = geom2d::offset(geom2d::offset(area, close, clip), -close, clip);
            std::erase_if(area, [](const Region& piece) { return piece.area() < 1e-4; });
            if (!area.empty()) {
                levels.push_back({weighted / total, std::move(area)});
            }
        }
        i = j;
    }
    return levels;
}

namespace {

/// The regions less their pieces and holes smaller than `minArea`. Clipping and offsetting leave
/// specks of either along curved edges: an opening (in by a hair, then out again) left holes a
/// few microns across beside a post, and each was cut as a loop of its own, with an entry and no
/// cutting (#435). The pieces of `keepOut` as small as that (a tiny island in a machining
/// boundary) stay out of the result: a hole that is one of them is no speck.
Regions withoutSpecks(Regions regions, double minArea, const geom2d::ClipOptions& clip,
                      const Regions& keepOut = {}) {
    std::erase_if(regions, [&](const Region& piece) { return piece.area() < minArea; });
    for (Region& piece : regions) {
        std::erase_if(piece.holes,
                      [&](const Polyline& hole) { return std::abs(hole.signedArea()) < minArea; });
    }
    Regions tiny;
    std::copy_if(keepOut.begin(), keepOut.end(), std::back_inserter(tiny),
                 [&](const Region& piece) { return piece.area() < minArea; });
    return tiny.empty() || regions.empty() ? regions : geom2d::subtract(regions, tiny, clip);
}

/// The regions with their holes no wider than `maxWidth` filled: a hole is that narrow when no
/// circle of that diameter fits in it (its inward offset by half the width is empty).
Regions fillNarrowHoles(const Regions& regions, double maxWidth, const geom2d::ClipOptions& clip) {
    Regions out;
    bool filled = false;
    for (Region piece : regions) {
        std::vector<Polyline> kept;
        for (const Polyline& hole : piece.holes) {
            Polyline outline = hole;
            if (outline.signedArea() < 0.0) {
                outline.reverse();
            }
            if (geom2d::offset(Regions{{std::move(outline), {}}}, -0.5 * maxWidth, clip).empty()) {
                filled = true;
            } else {
                kept.push_back(hole);
            }
        }
        piece.holes = std::move(kept);
        out.push_back(std::move(piece));
    }
    // A filled hole may hold another piece (a post's top at the same height): one region.
    return filled ? geom2d::unite(out, {}, clip) : out;
}

} // namespace

toolpath::Toolpath flatFinish(const geom3d::Mesh& part, double topZ, double bottomZ,
                              const FlatFinishParams& fp, const Context& ctx) {
    using namespace detail;
    const double r = requireMillingTool(ctx.tool);
    if (part.isEmpty()) {
        throw Error(ErrorCode::InvalidArgument, "flat area finishing needs the part's surface");
    }
    if (fp.stepover < 0.0) {
        throw Error(ErrorCode::InvalidArgument, "invalid stepover");
    }
    const double tol = ctx.chordTolerance;
    const geom2d::ClipOptions clip{tol};
    const geom3d::Aabb3 bounds = part.bounds();
    toolpath::Toolpath tp = beginToolpath(ctx, "flat3d", bounds.center().head<2>());
    const Cutter cutter(ctx.tool);
    // The flat bottom finishes the floor; a bull-nose corner only blends into it.
    const double flatR = cutter.flatRadius();
    if (flatR < 0.05 * r) {
        throw Error(ErrorCode::InvalidArgument,
                    "flat areas need a tool with a flat bottom (flat or bull-nose end mill)");
    }
    const double zTolerance = std::max(tol, 0.001);
    std::vector<FlatLevel> levels = flatLevels(part, fp.maxSlope, zTolerance, tol);
    // Every flat's height, those out of range included: the air beside a flat is only sure down
    // to the next one below it (what stands above that was roughed only where it is flat).
    std::vector<double> flatHeights;
    for (const FlatLevel& l : levels) {
        flatHeights.push_back(l.z);
    }
    std::erase_if(levels, [&](const FlatLevel& l) {
        return l.z > topZ + zTolerance || l.z < bottomZ - zTolerance;
    });
    if (!fp.only.empty()) {
        // The selected faces only.
        for (FlatLevel& l : levels) {
            l.area = geom2d::intersect(l.area, fp.only, geom2d::ClipOptions{tol});
            std::erase_if(l.area, [](const Region& piece) { return piece.area() < 1e-4; });
        }
        std::erase_if(levels, [](const FlatLevel& l) { return l.area.empty(); });
    }
    if (!fp.boundary.empty()) {
        // The flats the tool reaches from inside the machining boundary.
        const Regions reach = geom2d::offset(fp.boundary, flatR, geom2d::ClipOptions{tol});
        for (FlatLevel& l : levels) {
            l.area = geom2d::intersect(l.area, reach, geom2d::ClipOptions{tol});
            std::erase_if(l.area, [](const Region& piece) { return piece.area() < 1e-4; });
        }
        std::erase_if(levels, [](const FlatLevel& l) { return l.area.empty(); });
    }
    if (levels.empty()) {
        tp.warnings.push_back("no flat areas between the top and bottom heights");
        return tp;
    }
    const double stepover = fp.stepover > 0.0 ? std::min(fp.stepover, 2.0 * flatR) : 1.2 * flatR;
    const bool climb = fp.direction == CutDirection::Climb;
    const double noise = std::max(10.0 * tol, 0.01);
    // Tool centres may pass the edge of a flat by a quarter of the flat radius, so its outer
    // edge is finished cleanly where nothing stands next to it.
    const double rim = std::max(noise, 0.25 * flatR);

    const DropCutter dc(part, cutter);
    const double res = fp.resolution > 0.0 ? fp.resolution : std::clamp(r / 4.0, 0.1, 2.0);
    geom2d::Aabb2 area;
    area.extend(bounds.min.head<2>());
    area.extend(bounds.max.head<2>());
    area.min -= Vec2::Constant(r + rim + 3.0 * res);
    area.max += Vec2::Constant(r + rim + 3.0 * res);
    const double floor = std::min(bounds.min.z(), bottomZ) - 10.0;
    const HeightField field = computeHeightField(dc, area, res, floor, ctx.cancel);
    // Outside the machining boundary tool centres are forbidden: no pass, nor entry from the
    // side, goes there.
    Regions outsideBoundary;
    if (!fp.boundary.empty()) {
        const Vec2 margin = Vec2::Constant(4.0 * r + 10.0);
        outsideBoundary = geom2d::subtract(
            Regions{{Polyline::rectangle(area.min - margin, area.max + margin), {}}}, fp.boundary,
            clip);
    }

    PocketParams pp;
    pp.stepoverRatio = stepover / (2.0 * r); // the cutter measures stepovers in tool diameters
    pp.entry = fp.entry;
    pp.rampAngle = fp.rampAngle;
    pp.direction = fp.direction;

    // Outside the stock: tool centres at least the radius plus a gap from it.
    const Regions clearOfStock =
        fp.stockOutline.empty()
            ? Regions{}
            : geom2d::offset(fp.stockOutline, r + std::max(noise, 0.1 * r), clip);
    // For an outer loop, the nearest pair (point outside the stock, point of the loop) whose
    // straight feed stays out of `forbidden` (the part at this level), if any.
    // `beside`: tool centres too near the flat (its allowance) or the part at its height; the
    // air around it (where the part drops away: the outside of a top face, a bore) is a way in
    // as well as the outside of the stock.
    const auto sideEntry = [&](const Polyline& loop, const Regions& forbidden,
                               const Regions& beside) -> std::optional<std::pair<Vec2, Vec2>> {
        struct Candidate {
            double distance;
            Vec2 outside;
            Vec2 onLoop;
        };
        std::vector<Candidate> candidates;
        const std::vector<Vec2> pts = loop.discretize(tol);
        for (std::size_t k = 0; k < pts.size(); ++k) {
            const Vec2& a = pts[k];
            const Vec2& c = pts[(k + 1) % pts.size()];
            const int steps = std::max(1, static_cast<int>(std::ceil((c - a).norm() / 1.0)));
            for (int t = 0; t < steps; ++t) {
                const Vec2 q = a + (c - a) * (static_cast<double>(t) / steps);
                for (const Region& region : clearOfStock) {
                    const geom2d::ClosestPoint out = geom2d::closestPoint(region.outer, q);
                    candidates.push_back({out.distance, out.point, q});
                }
                for (const Region& region : beside) {
                    if (!region.contains(q, tol)) {
                        continue;
                    }
                    geom2d::ClosestPoint out = geom2d::closestPoint(region.outer, q);
                    for (const Polyline& hole : region.holes) {
                        const geom2d::ClosestPoint inHole = geom2d::closestPoint(hole, q);
                        if (inHole.distance < out.distance) {
                            out = inHole;
                        }
                    }
                    candidates.push_back({out.distance, out.point, q});
                }
            }
        }
        std::sort(candidates.begin(), candidates.end(),
                  [](const Candidate& x, const Candidate& y) { return x.distance < y.distance; });
        const auto blocked = [&](const Vec2& q) {
            return std::any_of(forbidden.begin(), forbidden.end(),
                               [&](const Region& f) { return f.contains(q, tol); });
        };
        // A longer feed in (an island's top far from the stock's edge) takes longer than an
        // entry from above.
        const double longest = 4.0 * r;
        for (const Candidate& c : candidates) {
            if (c.distance > longest) {
                break;
            }
            const int samples = std::max(2, static_cast<int>(std::ceil(c.distance / 0.25)));
            bool clear = true;
            for (int t = 0; t <= samples && clear; ++t) {
                clear = !blocked(c.outside + (c.onLoop - c.outside) * (double(t) / samples));
            }
            if (clear) {
                return std::pair{c.outside, c.onLoop};
            }
        }
        return std::nullopt;
    };

    toolpath::PathBuilder b(tp);
    const double retract =
        std::max(ctx.heights.retract, std::max(topZ, bounds.max.z()) + ctx.heights.feedClearance);
    // Entries start over the flat (with its Z allowance), over the in-process stock with rest
    // machining, or over the top height; the first two can stand above the top height, where
    // document generation's limit does not reach. Over each, the entry gap is lowered to the
    // retract height with a warning, but never below feedClearance (so never at the default),
    // and the warning says so where that still starts the entry above the retract height.
    bool entryLowered = false;
    bool entryStillAbove = false;
    const auto entryOver = [&](double base) {
        const double gap = ctx.heights.entry();
        const double toRetract = retract - base;
        const double room = std::max(toRetract, ctx.heights.feedClearance);
        if (gap <= room + 1e-9) {
            return base + gap;
        }
        if (toRetract >= ctx.heights.feedClearance - 1e-9 && !entryLowered) {
            entryLowered = true;
            tp.warnings.push_back(
                fmt::format("entry gap {} is above the retract height over material above the "
                            "top height; lowered to {}",
                            lengthText(gap, ctx.unit), lengthText(room, ctx.unit)));
        } else if (toRetract < ctx.heights.feedClearance - 1e-9 && !entryStillAbove) {
            entryStillAbove = true;
            tp.warnings.push_back(fmt::format(
                "entry gap {} is above the retract height over material within {} of it; lowered "
                "to {}, which still starts the entry above the retract height: raise the retract "
                "height",
                lengthText(gap, ctx.unit), lengthText(ctx.heights.feedClearance, ctx.unit),
                lengthText(room, ctx.unit)));
        }
        return base + room;
    };
    int unreachable = 0;
    bool cutAnything = false;
    // Rest machining: whether any flat had stock left on it, and how far tool centres go from
    // that stock (as 3D rest finishing reaches it), the outer part of which is a rim in air to
    // plunge into.
    bool restFound = false;
    const double restRim = std::max(0.1, 0.25 * r);
    const double restOpening = std::max(noise, fp.restOpening);
    const auto opened = [&](Regions regions) {
        return withoutSpecks(
            geom2d::offset(geom2d::offset(regions, -restOpening, clip), restOpening, clip), 1e-3,
            clip);
    };
    for (std::size_t li = 0; li < levels.size(); ++li) {
        ctx.cancel.throwIfCancelled();
        const FlatLevel& level = levels[li];
        const double z = level.z + fp.stockToLeaveZ;
        // Positions where the tool at the flat's height would cut into the part (with a little
        // slack for the facets of the flat itself), grown by the wall allowance.
        Regions forbidden = forbiddenRegions(dc, field, level.z + std::max(10.0 * tol, 0.002),
                                             floor, std::max(tol, 1e-3));
        if (fp.stockToLeaveXY > 0.0) {
            forbidden = geom2d::offset(forbidden, fp.stockToLeaveXY, clip);
        }
        if (!outsideBoundary.empty()) {
            forbidden = geom2d::unite(forbidden, outsideBoundary, clip);
        }
        // Openings narrow enough are machined over: the passes are planned on the flat with
        // them filled (the tool over a hole stands in air, so nothing there is forbidden); the
        // flat itself (`target`) is what has to be covered.
        const Regions surface = fp.bridgeOpenings > 0.0
                                    ? fillNarrowHoles(level.area, fp.bridgeOpenings, clip)
                                    : level.area;
        const auto centresOutside = [&](const Regions& out) {
            Regions c = geom2d::subtract(geom2d::offset(surface, rim, clip), out, clip);
            return withoutSpecks(geom2d::offset(geom2d::offset(c, -noise, clip), noise, clip), 1e-3,
                                 clip, out);
        };
        const auto targetOf = [&](const Regions& c) {
            return c.empty() ? Regions{}
                             : geom2d::intersect(level.area, geom2d::offset(c, flatR, clip), clip);
        };
        Regions centres = centresOutside(forbidden);
        Regions target = targetOf(centres);
        // Where the tool, its shank or its holder would come too near an obstacle at this
        // height (DL-0034), tool centres are forbidden as over the part: no pass, entry or link
        // goes there, and what only they reach is left (a flat it all takes is not "too small").
        Regions reachable = target;
        if (!fp.keepOut.empty()) {
            Regions all;
            for (const KeepOut& k : fp.keepOut) {
                if (k.at) {
                    all = geom2d::unite(all, k.at(z), clip);
                }
            }
            if (!all.empty()) {
                forbidden = geom2d::unite(forbidden, all, clip);
                centres = centresOutside(forbidden);
                target = targetOf(centres);
            }
        }
        // Rest machining: the stock left standing over this flat (on the floor, not the wall
        // allowance beside it, which `target` stops short of), and every material above it, which
        // no plunge enters.
        Regions rest;
        Regions plungeForbidden;
        if (fp.restMaterial) {
            const Regions above = fp.restMaterial(z);
            rest = opened(geom2d::intersect(above, level.area, clip));
            if (rest.empty()) {
                continue;
            }
            restFound = true;
            plungeForbidden = geom2d::offset(opened(above), r + 0.5 * restRim, clip);
        }
        for (const Region& piece : level.area) {
            if (piece.area() > 0.01 &&
                (rest.empty() ||
                 geom2d::totalArea(geom2d::intersect({piece}, rest, clip)) >= 1e-3) &&
                geom2d::totalArea(geom2d::intersect({piece}, reachable, clip)) < 1e-3) {
                ++unreachable;
            }
        }
        if (fp.restMaterial && !centres.empty()) {
            // Only the tool centres within reach of the rest, and only the rest they reach; a
            // rest too small for the tool is left quietly.
            rest = opened(geom2d::intersect(rest, target, clip));
            centres =
                rest.empty()
                    ? Regions{}
                    : geom2d::intersect(centres, geom2d::offset(rest, r + restRim, clip), clip);
            centres =
                withoutSpecks(geom2d::offset(geom2d::offset(centres, -noise, clip), noise, clip),
                              1e-3, clip, forbidden);
            target = centres.empty()
                         ? Regions{}
                         : geom2d::intersect(rest, geom2d::offset(centres, flatR, clip), clip);
        }
        if (centres.empty() || geom2d::totalArea(target) < 1e-3) {
            continue;
        }
        // Bands closed: the flat bottom covers the floor between the loops, with no strip left
        // for the clean-up where a band is not a whole number of stepovers wide.
        const LoopTree tree =
            buildLoopTree(centres, stepover, climb, tol, ctx.cancel, std::max(flatR - noise, tol));
        if (tree.order.empty()) {
            continue;
        }
        const double approachZ = entryOver(z);
        // Material may stand above the flat: entries from above start over it, at the top of the
        // in-process stock with rest machining, otherwise at the top height (nothing is known of
        // what earlier operations removed), and ramp down the whole depth.
        std::function<double(const Vec2&)> entryHeight;
        if (fp.restMaterial && fp.restTop) {
            entryHeight = [&, z](const Vec2& c) {
                return entryOver(fp.restTop(c, r, z));
            };
        } else if (topZ > z + zTolerance) {
            entryHeight = [&](const Vec2&) {
                return entryOver(topZ);
            };
        }
        const std::size_t levelFirstMove = tp.moves.size();
        const Vec3 levelStart = b.position();
        // Long links lift; hops within a flat stay just above it (and the material over it).
        PocketCutter::Options options;
        options.maxLink = 2.0 * stepover + tol;
        options.lowHops = true;
        options.entryHeight = entryHeight;
        options.nearestFirst = true;
        PocketCutter cleanupCutter(b, pp, ctx, centres, retract);
        options.plungeCleanup = true;
        cleanupCutter.setOptions(options);
        const PocketCutter::Options cleanupBase = options;
        // Open flats start outside the stock: a plunge in air, then a feed in to the outer
        // loop that crosses no part of the part (none of the forbidden area).
        // Flats with air beside them start there and are cut from the outside in, each loop
        // taking at most a stepover (from the inside out the first loop takes the full width):
        // outside the stock, or where the part drops away next to the flat (the material above
        // the lower surfaces is roughed, as the operation expects of every flat).
        // A plunge beside the flat clears all of the part standing above the next flat down
        // (or the part's bottom), not only what stands at the flat's own height: a rounded or
        // chamfered edge is not a flat, roughing leaves stock above it, and a plunge just past
        // the flat's edge landed on that. The gap clears the walls' roughing allowance.
        double below = floor;
        for (const double h : flatHeights) {
            if (h < level.z - zTolerance) {
                below = std::max(below, h);
            }
        }
        const Regions footprint = forbiddenRegions(dc, field, below + std::max(10.0 * tol, 0.002),
                                                   floor, std::max(tol, 1e-3));
        const double besideGap = std::max({noise, 0.25 * r, 1.0});
        const Regions beside = geom2d::unite(geom2d::offset(level.area, r + besideGap, clip),
                                             geom2d::offset(footprint, besideGap, clip), clip);
        if (!fp.restMaterial) {
            options.sideEntry = [&](const Polyline& loop) {
                return sideEntry(loop, forbidden, beside);
            };
        }
        PocketCutter pocketCutter(b, pp, ctx, centres, retract);
        pocketCutter.setOptions(options);
        // In rest machining an area open to air (a corner's rest, its rim beside the floor
        // already finished) is entered by a plunge there and cut from the outside in.
        const Regions left = pocketCutter.cut(tree, z, approachZ, true,
                                              fp.restMaterial ? &plungeForbidden : nullptr);
        cutAnything = true;
        // Clean-up of what the loops' flat bottoms missed. A first pass hugs the missed spots
        // (usually small cusps), which the flat bottom covers from close by; whatever is left
        // (next to walls, where the tool centre cannot come close) gets the pass of pocket()
        // that is sure to reach every reachable point, with the flat radius.
        for (int pass = 0; pass < 2; ++pass) {
            const auto paths = pathsAtDepth(tp, levelFirstMove, levelStart, z, tol);
            Regions residual = geom2d::subtract(target, geom2d::sweep(paths, flatR, clip), clip);
            residual = withoutSpecks(
                geom2d::offset(geom2d::offset(residual, -noise, clip), noise, clip), 1e-3, clip);
            if (residual.empty()) {
                break;
            }
            const double reach = pass == 0 ? std::max(noise, 0.1 * flatR) : flatR + noise;
            // Not where the entry chosen could not go: the clean-up enters as over a cut floor.
            const Regions cleanupArea = geom2d::subtract(
                geom2d::intersect(centres, geom2d::offset(residual, reach, clip), clip), left,
                clip);
            if (cleanupArea.empty()) {
                continue;
            }
            const LoopTree cleanup =
                buildLoopTree(cleanupArea, std::min(stepover, 0.9 * flatR), climb, tol, ctx.cancel);
            if (entryHeight) {
                // The passes so far cleared everything above the flat within the tool's radius
                // of them: a clean-up entry with the whole tool over that starts just above it.
                const Regions cleared =
                    geom2d::offset(geom2d::sweep(paths, r, clip), -(r + tol), clip);
                PocketCutter::Options cleanupOptions = cleanupBase;
                cleanupOptions.entryHeight = [&, cleared](const Vec2& c) {
                    const bool clear =
                        std::any_of(cleared.begin(), cleared.end(),
                                    [&](const Region& f) { return f.contains(c, tol); });
                    return clear ? -std::numeric_limits<double>::infinity() : entryHeight(c);
                };
                cleanupCutter.setOptions(std::move(cleanupOptions));
            }
            cleanupCutter.setKeepOut(left);
            cleanupCutter.cut(cleanup, z, approachZ, false);
        }
        b.retractTo(retract);
        ctx.progress.report(static_cast<double>(li + 1) / levels.size(), "Flat areas");
    }
    if (unreachable > 0) {
        tp.warnings.push_back(std::to_string(unreachable) +
                              " flat area(s) too small for the tool were left");
    }
    if (fp.restMaterial && !restFound) {
        tp.warnings.push_back("no rest material on the flats");
    } else if (!cutAnything) {
        tp.warnings.push_back("no flat area the tool can reach");
    }
    b.retractTo(ctx.heights.clearance);
    return tp;
}

} // namespace ocam::strategies
