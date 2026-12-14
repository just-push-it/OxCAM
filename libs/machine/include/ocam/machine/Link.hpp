// SPDX-FileCopyrightText: OxCAM contributors
// SPDX-License-Identifier: GPL-3.0-or-later
//
// How the machine goes from one operation to the next (DL-0099): the tool change, the Z return
// before the table turns, the index and the approach to the next toolpath's start. The post
// (post::lower) writes these steps into the NC program and the simulation plays them, both from
// operationLink(), so the two cannot differ.

#pragma once

#include "ocam/machine/Machine.hpp"
#include "ocam/machine/Model.hpp"

#include <optional>
#include <string_view>
#include <vector>

namespace ocam::machine {

/// Where the last operation left the machine. Positions are program positions: the toolpath's,
/// along the spindle's Z.
struct LinkFrom {
    int tool = -1; ///< The tool in the spindle; -1 at the program's start.
    /// Where the rotary axes stand; unset when not known (the program's start, a C axis engaged
    /// afresh).
    std::optional<IndexAngles> index;
    /// Where the last toolpath left the tool; unset when not known (the program's start).
    std::optional<Vec3> end;
    /// The machine has positioned a tool since the program's start (a Z return before the table
    /// turns needs one).
    bool positioned = false;
    /// Raw G-code ran since (an NC insert, DL-0122): nothing is known of where the machine is or
    /// what it has set. Z goes home first, before a tool change too, and the approach applies the
    /// tool length again. (The caller also forgets the tool: the next operation loads its own.)
    bool unknown = false;
};

/// The operation that comes next.
struct LinkTo {
    int tool = 0;
    std::optional<IndexAngles> index; ///< Where its rotary axes start; unset: it has none.
    Vec3 start = Vec3::Zero();        ///< Its toolpath's start.
    bool live = false;                ///< A lathe's live tool: its C axis is engaged afresh.
    /// The tool length is applied on the approach even without a tool change (tool centre point
    /// control on or just off).
    bool toolLength = false;
};

/// What the machine does that changes how it links.
struct LinkRules {
    bool indexAtHome = false;   ///< A lathe's turret goes home before it indexes (DL-0067).
    bool latheApproach = false; ///< A lathe: along Z, then in on X (approachOutFirst).
};

/// One step of a link, in the order the program runs them.
struct LinkStep {
    enum class Kind {
        /// Z to the machine's home: before a turret indexes at home, or before the table turns
        /// to a new index without a tool change.
        HomeZ,
        /// The tool change (T.. M06). On a mill it takes Z to the tool change position, the
        /// machine's Z home, first.
        ToolChange,
        WorkOffset, ///< The work offset is set (no motion).
        Index,      ///< The rotary axes turn to the next operation's index.
        /// A rapid to `target`, its NaN coordinates staying where they are.
        Rapid,
        /// The rapid to `target` that applies the tool length (G43 H.. Z..).
        ToolLength,
    };
    Kind kind = Kind::Rapid;
    Vec3 target = Vec3::Constant(std::numeric_limits<double>::quiet_NaN());

    bool operator==(const LinkStep& other) const;
};

std::string_view toString(LinkStep::Kind kind) noexcept;

/// The steps from where the last operation left the machine to the next one's start:
/// - a tool change (a lathe's turret home first, when it indexes at home), then the work offset;
/// - a new index without a tool change: Z home first, then the table turns;
/// - after raw G-code (LinkFrom::unknown): Z home first (before the tool change, if any), and the
///   approach applies the tool length;
/// - the approach, over the start and then down to it. With the same tool and index the tool
///   goes over from where the last toolpath ended; when the start is higher it goes up to the
///   start's height first, so it never crosses lower than either toolpath's rapid level. A lathe
///   goes along Z, then in on X (approachOutFirst).
/// The last step is the move to the start (ToolLength after a tool change); the spindle starts
/// just before it.
std::vector<LinkStep> operationLink(const LinkFrom& from, const LinkTo& to, const LinkRules& rules);

/// Whether the link changes the tool.
bool changesTool(const std::vector<LinkStep>& link) noexcept;

/// A mill's move between two operations, as the simulation plays it (DL-0099): the machine axes
/// where the step ends.
struct MillStep {
    LinkStep::Kind kind = LinkStep::Kind::Rapid;
    AxisPosition to;
    /// [s], from the machine's rapid rates; the tool swap itself takes none (#172).
    double duration = 0.0;
    bool operator==(const MillStep&) const = default;
};

/// How a mill gets to an operation's first position.
struct MillMotion {
    AxisPosition start;          ///< Where the machine stands before `steps`.
    std::vector<MillStep> steps; ///< Up to the toolpath's start.
    /// The steps before this one have the last operation's tool in the spindle (its gauge length
    /// `gaugeBefore`); from it on, this operation's.
    std::size_t toolFrom = 0;
    double gaugeBefore = 0.0;
    double gaugeAfter = 0.0;

    double duration() const noexcept;
    /// The axes `seconds` after the start of the steps, and the index of the step running then
    /// (steps.size() at the end).
    AxisPosition at(double seconds, std::size_t* step = nullptr) const;
    bool operator==(const MillMotion&) const = default;
};

/// The machine's home for Z: its Z axis's upper limit (machine Z0 on most mills), else 0.
double homeZ(const Machine& machine);

/// The time a rapid takes between two positions [s]: the slowest axis at its rate (Axis::maxRate,
/// else the machine's rapid rate, else toolpath::MachineLimits'), rotary axes in degrees.
double rapidDuration(const Machine& machine, const AxisPosition& from, const AxisPosition& to);

/// The tool tip and axis (WCS) for machine axes `position`: the inverse of positionFor, the work
/// carried by `carrier` with its WCS at machine zero `wcs` (WCS -> model frame).
struct ToolPose {
    Vec3 tip = Vec3::Zero();
    Vec3 axis = Vec3::UnitZ();
};
ToolPose toolPoseAt(const MachineModel& model, const AxisPosition& position,
                    std::string_view carrier, const Transform3& wcs, double gaugeLength);

/// What a mill's simulation knows of the two operations, in machine axes: where the last one
/// left the machine (unset at the program's start) and where the next one starts.
struct MillLinkInput {
    std::optional<AxisPosition> from; ///< With the last tool's gauge length.
    AxisPosition start;               ///< With the next tool's.
    int toolBefore = -1;
    int toolAfter = 0;
    double gaugeBefore = 0.0;
    double gaugeAfter = 0.0;
    bool indexed = false; ///< The machine has rotary axes: every operation has an index.
};

/// The machine motion of operationLink() for a mill, from `input`. Program positions are the
/// machine's linear axes (the same up to the work offset and tool length, which do not change
/// without a tool change). The program's start is at the tool change position over the first
/// operation's start.
MillMotion millMotion(const Machine& machine, const MillLinkInput& input);

} // namespace ocam::machine
