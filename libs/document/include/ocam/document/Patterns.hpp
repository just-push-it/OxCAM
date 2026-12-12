// SPDX-FileCopyrightText: OxCAM contributors
// SPDX-License-Identifier: GPL-3.0-or-later
//
// Toolpath patterns (#220, DL-0121): a pattern folder machines its operations at every instance
// of a linear or circular pattern. Each operation is generated once, at instance 1; the other
// instances are copies of its toolpath moved by the instance's rigid transform in the setup's
// WCS. This is where the instances, their transforms and the order they are machined in come
// from: generation, simulation, posting and the view all take them from here.

#pragma once

#include "ocam/document/Document.hpp"
#include "ocam/document/Project.hpp"

#include <ocam/foundation/Units.hpp>
#include <ocam/toolpath/Toolpath.hpp>

#include <optional>
#include <string>
#include <vector>

namespace ocam::document {

/// The directions and axis of a pattern in the setup's WCS, with what was picked resolved.
struct PatternAxes {
    Vec3 first = Vec3::UnitX();  ///< Linear: direction 1 (unit, flip applied).
    Vec3 second = Vec3::UnitY(); ///< Linear: direction 2 (unit, flip applied).
    Vec3 point = Vec3::Zero();   ///< Circular: a point of the axis.
    Vec3 axis = Vec3::UnitZ();   ///< Circular: the axis (unit), its positive end.
};

/// The pattern's directions or axis in the setup's WCS: WCS axes as they are, picked edges,
/// faces and circles from the model they are on. Throws Error(InvalidArgument) with a
/// user-facing message when a picked shape is no longer on its model or is not the kind the
/// pattern takes (a straight edge or a planar face for a direction, a cylindrical face or a
/// circular edge for an axis).
PatternAxes patternAxes(const Document& doc, const Setup& setup, const OperationPattern& pattern);

/// Why the pattern's values cannot make a pattern (a count below 1, a zero spacing or angle, an
/// instance to skip that it does not have, instance 1 skipped), in a sentence naming the value;
/// empty when they can.
std::string patternProblem(const OperationPattern& pattern);

/// How many instances the pattern has, the skipped ones included.
int instanceCount(const OperationPattern& pattern) noexcept;

/// The angle between neighbouring instances of a circular pattern [deg], unsigned: `angle` as
/// it is, or with equal spacing the total shared out (all round: count steps; less: count - 1).
double circularStep(const OperationPattern& pattern) noexcept;
/// The distance between neighbouring instances along a linear direction [mm].
double linearStep(const PatternDirection& direction) noexcept;

/// One instance of a pattern: its number (1, 2, ...) and the rigid transform that takes
/// instance 1 to it, in the setup's WCS.
struct PatternInstance {
    int number = 1;
    Transform3 transform = Transform3::Identity();
};

/// The pattern's instances that are machined (the skipped ones left out), in their numbers'
/// order: instance 1 (the identity) first.
std::vector<PatternInstance> patternInstances(const OperationPattern& pattern,
                                              const PatternAxes& axes);

/// The pattern in a few words for the tree: "Linear 4 × 3, 12 mm × 20 mm", "Linear 5, 10 mm",
/// "Circular 6 × 60°", with "(2 skipped)" when it skips some.
std::string patternSummary(const OperationPattern& pattern, LengthUnit unit);

/// The pattern folders an operation is in, the outermost first; empty outside any.
std::vector<const OperationFolder*> enclosingPatterns(const Setup& setup, const Operation& op);

/// The instance of one pattern folder a step is at.
struct InstanceAt {
    Uuid folder;
    int number = 1;
    bool operator==(const InstanceAt&) const = default;
};

/// One operation at one instance of the patterns it is in (DL-0121).
struct MachiningStep {
    std::size_t operation = 0; ///< Its index in Setup::operations.
    /// From instance 1 to this instance, in the setup's WCS (the identity for instance 1 and
    /// outside any pattern).
    Transform3 transform = Transform3::Identity();
    /// The instance of each pattern folder it is in, the outermost first; empty outside any.
    std::vector<InstanceAt> at;
    /// Its place among the operation's instances as patternCopies gives them (0: instance 1),
    /// and how many there are.
    std::size_t copy = 0;
    std::size_t copies = 1;

    /// Instance 1 of every pattern it is in (the toolpath as generated).
    bool original() const noexcept;
};

/// A setup's operations as they are machined: every operation once, those in pattern folders
/// at every instance that is not skipped, in the folders' orders (DL-0121). Operations turned off
/// are there too (callers leave them out). A pattern whose picked shapes cannot be resolved or
/// whose values make no pattern gives its operations at instance 1 only; generating them refuses
/// (patternCopies).
std::vector<MachiningStep> machiningSteps(const Document& doc, const Setup& setup);

/// How many times `op` is machined: once outside any pattern, at every instance that is not
/// skipped in pattern folders (as machiningSteps has it). For time estimates.
std::size_t timesMachined(const Document& doc, const Setup& setup, const Operation& op);

/// The instances of `op` (its pattern folders' instances combined, the outermost applied last),
/// instance 1 first: just instance 1 outside any pattern. Throws Error(InvalidArgument) with a
/// user-facing message, naming the folder, when one of its patterns cannot be resolved
/// (patternAxes) or makes no pattern (patternProblem).
std::vector<MachiningStep> patternCopies(const Document& doc, const Setup& setup,
                                         const Operation& op);

/// How messages name the instance of a step: "instance 3", or within nested patterns
/// "instance 2 of 'Grid', 3 of 'Bolt circle'"; empty for instance 1 of everything and outside
/// any pattern.
std::string instanceLabel(const Setup& setup, const MachiningStep& step);

/// A step's toolpath: the operation's toolpath (setup WCS) as generated, moved to the step's
/// instance, with only the fixture hits found at that instance (FixtureHit::copy; the
/// toolpath's own for instance 1).
toolpath::Toolpath stepToolpath(const toolpath::Toolpath& path, const MachiningStep& step);

/// The key of what an operation's toolpath depends on in its patterns (DL-0121): the patterns
/// of the folders it is in, outermost first. Empty outside any pattern.
std::string patternKey(const Setup& setup, const Operation& op);

} // namespace ocam::document
