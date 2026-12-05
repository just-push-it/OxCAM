// SPDX-FileCopyrightText: OxCAM contributors
// SPDX-License-Identifier: GPL-3.0-or-later
//
// Boundary sketches (DL-0105): small dimension-driven 2D sketches on a plane, whose closed
// profiles are machining boundaries (DL-0103). Not CAD: points, lines, circles and arcs with a
// few relations and dimensions, solved by libs/sketch (ADR-0011). Plain values, like the rest of
// the project.

#pragma once

#include <ocam/cad/SubShape.hpp>
#include <ocam/foundation/Math.hpp>
#include <ocam/foundation/Uuid.hpp>
#include <ocam/geom2d/Region.hpp>
#include <ocam/sketch/Solver.hpp>

#include <array>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace ocam::document {

enum class SketchShape { Point, Line, Circle, Arc };

/// One entity of a sketch, in the sketch plane's coordinates [mm].
struct SketchEntity {
    int id = 0; ///< Unique in its sketch, from 1.
    SketchShape shape = SketchShape::Point;
    Vec2 at = Vec2::Zero(); ///< A point: where it is.
    /// The points a shape is made of (point ids): a line's start and end, a circle's centre, an
    /// arc's centre, start and end (counter-clockwise from the start); 0 where unused.
    std::array<int, 3> points{0, 0, 0};
    double radius = 0.0;       ///< A circle's.
    bool construction = false; ///< Helps constrain; never part of a profile.

    bool operator==(const SketchEntity&) const = default;
};

/// A relation or dimension between entities of a sketch (sketch::ConstraintKind says what the
/// refs are), a dimension's value in mm or radians.
struct SketchConstraint {
    int id = 0; ///< Unique in its sketch, from 1.
    sketch::ConstraintKind kind = sketch::ConstraintKind::Coincident;
    std::array<int, 3> refs{0, 0, 0}; ///< Entity ids; 0 where unused.
    double value = 0.0;
    /// Fix: where the point is held (taken when the constraint is made).
    Vec2 at = Vec2::Zero();

    bool operator==(const SketchConstraint&) const = default;
};

/// Whether a constraint kind has a value (a dimension).
bool isDimension(sketch::ConstraintKind kind) noexcept;
/// The name a constraint kind has in project files and commands ("coincident",
/// "horizontal_distance"), and back.
std::string_view constraintKey(sketch::ConstraintKind kind) noexcept;
std::optional<sketch::ConstraintKind> constraintFromKey(std::string_view key) noexcept;
std::string_view shapeKey(SketchShape shape) noexcept;
std::optional<SketchShape> shapeFromKey(std::string_view key) noexcept;

struct Sketch {
    Uuid id = Uuid::generate();
    std::string name;
    /// Origin, X and normal (Z) of the sketch plane, in the project frame.
    Vec3 origin = Vec3::Zero();
    Vec3 xAxis = Vec3::UnitX();
    Vec3 normal = Vec3::UnitZ();
    /// The planar face it was made on: the plane follows it when the model changes (its origin
    /// and X projected on to the face's plane). Unset: the plane stays where it is.
    std::optional<Uuid> faceModel;
    int faceIndex = 0; ///< 1-based hint, with faceSignature.
    cad::ShapeSignature faceSignature;
    std::vector<SketchEntity> entities;
    std::vector<SketchConstraint> constraints;

    const SketchEntity* find(int wanted) const;
    SketchEntity* find(int wanted);
    const SketchConstraint* findConstraint(int wanted) const;
    /// The next free entity or constraint id.
    int nextId() const;
    /// Where a point entity is (throws Error(InvalidArgument) for anything else).
    Vec2 point(int pointId) const;
    /// The plane's frame: sketch coordinates (x, y, 0) to the project frame.
    Transform3 toProject() const;

    bool operator==(const Sketch&) const = default;
};

/// What solving a sketch found (sketch::SolveResult in the sketch's ids).
struct SketchStatus {
    bool solved = true;
    int dof = 0;
    sketch::Freedom freedom = sketch::Freedom::Under;
    std::vector<int> redundant;   ///< Constraint ids.
    std::vector<int> conflicting; ///< Constraint ids.
    std::vector<int> freeEntities;
};

/// Solves a sketch in place: its points and radii move as little as the constraints let them.
/// `hold`: entity ids to keep where they are as far as they can (a point being dragged).
/// Throws Error(InvalidArgument) for a sketch whose references are broken.
SketchStatus solveSketch(Sketch& sketch, const std::vector<int>& hold = {});

/// Consistency problems of a sketch as sentences (empty = consistent): ids that repeat, shapes
/// or constraints that refer to entities that are not there or of the wrong kind.
std::vector<std::string> validateSketch(const Sketch& sketch);

/// The closed profiles of a sketch's non-construction lines, arcs and circles (shapes that share
/// end points, or whose ends meet within `tol`, chain into loops), in its plane's coordinates,
/// arcs within `tol`; nested loops make islands.
struct SketchProfiles {
    geom2d::Regions regions;
    /// Ends of chains that do not close, in the plane's coordinates (empty when every chain
    /// closes).
    std::vector<Vec2> openEnds;
};
SketchProfiles sketchProfiles(const Sketch& sketch, double tol);

/// The usual names of sketch kinds and freedom, for messages.
std::string_view freedomName(sketch::Freedom freedom) noexcept;

} // namespace ocam::document
