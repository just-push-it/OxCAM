// SPDX-FileCopyrightText: OxCAM contributors
// SPDX-License-Identifier: GPL-3.0-or-later
//
// Leads on to and off a cut, shared by the strategies that use them: a horizontal quarter arc
// (with an optional straight line beyond it) and a vertical quarter arc that sweeps the tool
// down on to the lead from above, or up off it. See docs/design-log/0094.

#pragma once

#include "ocam/strategies/Common.hpp"
#include "ocam/strategies/Strategies.hpp"

#include <ocam/geom2d/Region.hpp>
#include <ocam/toolpath/PathBuilder.hpp>

#include <functional>
#include <optional>
#include <vector>

namespace ocam::strategies {
class DropCutter;
}

namespace ocam::strategies::detail {

/// One end of a cut, for its leads.
struct LeadEnd {
    Vec3 at = Vec3::Zero();       ///< Where the cut starts (lead-in) or ends (lead-out).
    Vec2 tangent = Vec2::UnitX(); ///< Unit plan direction of travel there.
    /// Unit plan direction across `tangent` the horizontal arc turns towards (the air side).
    Vec2 side = Vec2::UnitY();
    /// Angle of the cut's direction at `at` above the horizontal [rad] (3D passes): a lead that
    /// meets the cut comes down along it where it descends (lead-in) and leaves along it where
    /// it rises (lead-out), so it does not dig into the slope.
    double slope = 0.0;
};

/// The sizes of one lead [mm]; 0 leaves that piece out.
struct LeadShape {
    /// Quarter arc turning towards `side` in the plane of the cut's direction and the side:
    /// horizontal, at the cut's height, unless the cut slopes there.
    double arc = 0.0;
    double line = 0.0; ///< Straight line along `side` beyond the arc; without one, from the cut.
    /// Arc in the vertical plane of the lead's direction where it meets the rest: from where
    /// the tool goes straight down, on to it (lead-in); off it to where the tool goes straight
    /// up (lead-out).
    double vertical = 0.0;
    /// The vertical arc runs exactly along X or Y where it is within a micron of it, so that it is
    /// output as one arc in the XZ or YZ plane (a cut fitted from chords is a hair off square).
    bool squareVertical = false;
    /// Lead-out: In control's compensation stays on along the line (DL-0142).
    bool keepsCompensation = false;
};

/// A piece of a lead: a line, or an arc of `sweep` [rad] about `axis` (right-handed) through
/// `centre`: a horizontal arc about +Z or -Z, a vertical one about a horizontal axis.
struct LeadPiece {
    Vec3 from = Vec3::Zero();
    Vec3 to = Vec3::Zero();
    Vec3 centre = Vec3::Zero();
    Vec3 axis = Vec3::UnitZ();
    double sweep = 0.0;  ///< 0: a line.
    bool chords = false; ///< Not in the XY plane: output as lines within the tolerance.

    Vec3 at(double u) const; ///< The point a share u in [0, 1] along it.
};

/// The pieces of a lead-in, from where it starts to e.at, and of a lead-out, from e.at to where
/// it ends. Empty for a shape with no pieces.
std::vector<LeadPiece> leadInPieces(const LeadEnd& e, const LeadShape& s);
std::vector<LeadPiece> leadOutPieces(const LeadEnd& e, const LeadShape& s);

/// Where the tool may be: true when the tool at this point (its tip on a 3D pass, its centre's
/// plan position on a 2D contour) cuts nothing it must not.
using LeadClear = std::function<bool(const Vec3&)>;

/// True when `clear` holds at points along a lead-in's (`in`) or a lead-out's pieces: at least 12
/// on each arc and 4 on each line, at most `step` apart, leaving out e.at itself (on the cut,
/// where the lead meets it).
bool leadFits(const std::vector<LeadPiece>& pieces, bool in, const LeadClear& clear, double step);

/// The largest of `wanted` and its halves (halved at most four times, not below `min`) for
/// which `fits` holds; 0 when none does, or when `wanted` is 0.
double fitLead(double wanted, double min, const std::function<bool(double)>& fits);

/// Where a lead-in starts: the top of its vertical arc, else the start of its line or its
/// horizontal arc, else e.at.
Vec3 leadInStart(const LeadEnd& e, const LeadShape& s);

/// Down to a lead-in and along it to e.at: by rapid to above where it starts (across at
/// `safeZ`, down to `rapidZ` but never below the lead's start), straight down to its start at
/// the plunge feed where that is lower, then the lead at the lead feed (ADR-0004: both the
/// user's own feeds). Horizontal arcs are arcs; vertical ones lines within `tolerance` (the
/// smoothing makes the ones in the XZ and YZ planes arcs again, DL-0032).
void enterByLead(toolpath::PathBuilder& b, const LeadEnd& e, const LeadShape& s, double safeZ,
                 double rapidZ, const Feeds& feeds, double tolerance);

/// From e.at, where the tool is, along the lead-out at the lead feed.
void leaveByLead(toolpath::PathBuilder& b, const LeadEnd& e, const LeadShape& s, double leadFeed,
                 double tolerance);

/// The unit plan direction and the slope (above the horizontal) of a 3D pass where it starts
/// (or ends, `atEnd`): along its first (last) stretch that moves in plan.
std::pair<Vec2, double> passDirection(const std::vector<Vec3>& pass, bool atEnd);

/// Inside the regions, or within `tol` of their edge.
bool withinRegions(const geom2d::Regions& regions, const Vec2& p, double tol);

/// Whether paths in plan keep inside a machining boundary, within `tolerance` of its edge: the
/// whole path, clipped to the boundary grown by the tolerance, comes back as one piece from end
/// to end, so it crosses no gap between two regions however narrow. An empty boundary keeps
/// every path.
class BoundaryKeeper {
public:
    BoundaryKeeper() = default;
    BoundaryKeeper(const geom2d::Regions& boundary, double tolerance);

    bool keeps(const std::vector<Vec2>& path) const;
    bool keeps(const Vec2& from, const Vec2& to) const {
        return keeps(std::vector<Vec2>{from, to});
    }
    bool empty() const noexcept { return grown_.empty(); }

private:
    geom2d::Regions grown_;
    double tolerance_ = 0.0;
};

/// Use contact point (DL-0129): whether the point where the tool touches the part, at a tool
/// position, lies in a region (the machining boundary moved by its offset, within `tolerance`
/// of its edge), and the stretches of a pass where it does. Where the tool touches nothing, its
/// axis stands for the contact. Default-constructed: every position keeps.
class ContactKeeper {
public:
    ContactKeeper() = default;
    /// `region` empty: every position keeps. `step`: the spacing of the positions checked
    /// along a pass or a link.
    ContactKeeper(const DropCutter& dc, const geom2d::Regions& region, double floor,
                  double tolerance, double step);

    bool active() const noexcept { return dc_ != nullptr; }
    /// The same keeper for passes at one level (waterline, 3D contour): with the tip at
    /// `level`, a tool that would drop lower is held there by the part beside it (a wall), and
    /// touches that.
    ContactKeeper atLevel(double level) const {
        ContactKeeper k = *this;
        k.level_ = level;
        return k;
    }
    /// Where the tool touches the part at `xy`, in plan (no contact: the axis).
    Vec2 contactAt(const Vec2& xy) const;
    /// The tool's contact at `xy`.
    bool keeps(const Vec2& xy) const;
    /// Every position along the straight line, `step` apart.
    bool keeps(const Vec2& from, const Vec2& to) const;
    /// The stretches of `path` (closed: a loop, its last point joined to its first) whose
    /// positions keep, in its direction, each end where its contact meets the region's edge
    /// (to the tolerance). Keeps the path's own points and adds only those ends. `whole` (if
    /// given) is set when all of it keeps: the result is then the path itself.
    std::vector<std::vector<Vec3>> pieces(const std::vector<Vec3>& path, bool closed,
                                          bool* whole = nullptr) const;
    /// The same for a path in plan: open pieces, or the path itself when all of it keeps.
    std::vector<geom2d::Polyline> pieces(const geom2d::Polyline& path) const;

private:
    const DropCutter* dc_ = nullptr;
    const geom2d::Regions* region_ = nullptr;
    double floor_ = 0.0;
    double tolerance_ = 0.0;
    double step_ = 0.0;
    std::optional<double> level_;
};

/// Unit tangents where a polyline starts and ends (closed: along the segment back to the start),
/// on its first and last segments that have a length.
Vec2 startTangentOf(const geom2d::Polyline& path);
Vec2 endTangent(const geom2d::Polyline& path);

/// A 3D finishing operation's lead sizes for its tool: the ones set, the others from the tool
/// (kVerticalLeadShare, kContourLeadShare of its diameter).
struct FinishLeadSizes {
    double horizontalIn = 0.0;
    double verticalIn = 0.0;
    double horizontalOut = 0.0;
    double verticalOut = 0.0;
};
/// `horizontalIn`: the passes are constant-Z loops with an air side (else none).
FinishLeadSizes finishLeadSizes(const FinishLeads& leads, double toolDiameter, bool horizontalIn);

/// The leads of a 3D finishing pass on a drop-cutter surface: each fitted (DL-0094) so it stays
/// above the surface (`tipAt`, the tool tip's height with the allowance) less `slack`, shrunk
/// where it does not fit and left out where it still does not, with a warning (once each).
class FinishLeadFitter {
public:
    FinishLeadFitter(const FinishLeadSizes& sizes, std::function<double(const Vec2&)> tipAt,
                     double slack, double step);

    /// Keeps every lead, in plan, within the machining boundary (the tool centre's regions,
    /// within `tolerance`); none (empty): anywhere. The regions must outlive the fitter.
    void containTo(const geom2d::Regions& boundary, double tolerance);

    /// The lead-in on to `e`: its horizontal arc (from e.side), then its vertical arc.
    LeadShape in(const LeadEnd& e);
    /// The lead-out off `e`: its horizontal arc (turning towards e.side, else the other way when
    /// `eitherSide`, whichever fits larger), then its vertical arc. The side it turns to goes
    /// into e.side.
    LeadShape out(LeadEnd& e, bool eitherSide);
    /// Warnings for the leads left out, for the toolpath.
    void warn(std::vector<std::string>& warnings) const;

private:
    /// Clear of the surface and, with `contained`, within the machining boundary.
    bool clearAt(const Vec3& q, bool contained) const;
    /// Within the machining boundary as a whole, every piece of the lead in plan.
    bool inBoundary(const std::vector<LeadPiece>& pieces) const;
    /// The largest size up to `wanted` whose lead (`pieces` of that size; a lead-in with `in`)
    /// fits; -1 for a lead left out for the machining boundary alone (the surface has room).
    double fit(double wanted, bool in, const std::function<std::vector<LeadPiece>(double)>& pieces);
    FinishLeadSizes sizes_;
    const geom2d::Regions* boundary_ = nullptr;
    double boundaryTolerance_ = 0.0;
    BoundaryKeeper keeper_;
    bool removedForBoundary_ = false;
    std::function<double(const Vec2&)> tipAt_;
    double slack_;
    double step_;
    bool removedHorizontalIn_ = false;
    bool removedIn_ = false;
    bool removedHorizontalOut_ = false;
    bool removedOut_ = false;
};

} // namespace ocam::strategies::detail
