// SPDX-FileCopyrightText: OxCAM contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

// A small 2D geometric constraint solver for boundary sketches (ADR-0011): points, lines, circles
// and arcs, held by relations and dimensions, solved by a damped least-norm Gauss-Newton
// (Levenberg-Marquardt) iteration from the current geometry.

#include <ocam/foundation/Math.hpp>

#include <cstddef>
#include <string_view>
#include <vector>

namespace ocam::sketch {

/// An entity or constraint of a System: its index in the order it was added.
using Id = int;

enum class EntityKind {
    Point,  ///< Two unknowns: x, y.
    Line,   ///< Two points.
    Circle, ///< A centre point and a radius (an unknown).
    Arc,    ///< A centre and two end points, counter-clockwise from the start to the end.
};

enum class ConstraintKind {
    // Relations.
    Coincident,    ///< Points a and b.
    Midpoint,      ///< Point a at the middle of line b.
    PointOnLine,   ///< Point a on (the infinite) line b.
    PointOnCircle, ///< Point a on circle or arc b (the arc's circle).
    Horizontal,    ///< Line a, or points a and b.
    Vertical,      ///< Line a, or points a and b.
    Parallel,      ///< Lines a and b.
    Perpendicular, ///< Lines a and b.
    Equal,         ///< Lines a and b (length), or circles or arcs a and b (radius).
    Tangent,       ///< Line a and circle or arc b, or circles or arcs a and b.
    Concentric,    ///< Circles or arcs a and b.
    Symmetric,     ///< Points a and b about line c.
    Fix,           ///< Point a where it is when the constraint is made.
    // Dimensions (value in mm, an angle in radians).
    Distance,           ///< Points a and b; point a and line b; parallel lines a and b.
    HorizontalDistance, ///< Points a and b, along X.
    VerticalDistance,   ///< Points a and b, along Y.
    Length,             ///< Line a.
    Radius,             ///< Circle or arc a.
    Diameter,           ///< Circle or arc a.
    Angle,              ///< Lines a and b, from a to b.
};

/// What a constraint is called, for messages ("coincident", "distance").
std::string_view constraintName(ConstraintKind kind);

/// How fully a sketch is held.
enum class Freedom {
    Under, ///< Something can still move.
    Fully, ///< Nothing can move.
    Over,  ///< Some constraints are redundant or conflicting.
};

struct SolveOptions {
    int maxIterations = 100;
    double tolerance = 1e-10; ///< Largest residual of a solved system [mm or rad].
    /// Entities to keep where they are as far as the constraints allow (the point being
    /// dragged): their unknowns weigh this much more in the least-norm step.
    std::vector<Id> hold;
    double holdWeight = 1000.0;
};

struct SolveResult {
    bool solved = false; ///< Every equation holds (redundant ones included).
    int iterations = 0;
    double residual = 0.0; ///< Largest residual left.
    int dof = 0;           ///< Degrees of freedom left: unknowns less the Jacobian's rank.
    Freedom freedom = Freedom::Under;
    /// Constraints implied by the others that hold (they add nothing).
    std::vector<Id> redundant;
    /// Constraints that cannot hold with the others (the solve failed because of them).
    std::vector<Id> conflicting;
};

/// A system of entities and constraints. Ids are positions in the order of adding; nothing is
/// removed (a sketch builds a system for each solve).
class System {
public:
    Id addPoint(const Vec2& p);
    Id addLine(Id start, Id end);
    Id addCircle(Id centre, double radius);
    /// An arc from `start` to `end`, counter-clockwise about `centre`. The ends are held at one
    /// radius from the centre.
    Id addArc(Id centre, Id start, Id end);

    /// A relation or dimension on entities a, b (and c for Symmetric); -1 where unused. Signs
    /// (which side, which sense) are taken from the geometry as it is now. Throws
    /// Error(InvalidArgument) for entities of the wrong kinds.
    Id addConstraint(ConstraintKind kind, Id a, Id b = -1, Id c = -1, double value = 0.0);
    /// Changes a dimension's value (a driving dimension typed in).
    void setValue(Id constraint, double value);

    std::size_t entityCount() const noexcept { return entities_.size(); }
    std::size_t constraintCount() const noexcept { return constraints_.size(); }
    EntityKind kind(Id entity) const;
    ConstraintKind constraintKind(Id constraint) const;
    /// The points of a line (start, end), an arc (centre, start, end) or a circle (centre).
    std::vector<Id> points(Id entity) const;

    Vec2 point(Id point) const;
    void setPoint(Id point, const Vec2& p);
    /// A circle's radius, or an arc's (from its centre to its start).
    double radius(Id entity) const;
    void setRadius(Id circle, double radius);

    /// Moves the geometry to satisfy the constraints, as little as it can, and reports its
    /// freedom. On failure the geometry is where the solve stopped.
    SolveResult solve(const SolveOptions& options = {});

    /// Whether each entity can still move (after a solve: Under for the free ones, Fully for
    /// held ones). Points, lines, circles and arcs by their points and radius.
    const std::vector<bool>& entityFree() const noexcept { return entityFree_; }

    /// The largest residual of a constraint as the geometry is now.
    double residual(Id constraint) const;

private:
    struct Entity {
        EntityKind kind;
        int p0 = -1, p1 = -1, p2 = -1; ///< Point entities.
        int param = -1;                ///< A point's x (y after it), a circle's radius.
    };
    struct Constraint {
        ConstraintKind kind;
        Id a = -1, b = -1, c = -1;
        double value = 0.0;
        double sign = 1.0;     ///< Taken from the geometry when made.
        int variant = 0;       ///< Which form of the equations (see Solver.cpp).
        Vec2 fixed{0, 0};      ///< Fix: where.
        bool internal = false; ///< An arc's equal radii.
    };
    struct Rows;

    int addParam(double v);
    const Entity& entity(Id id, std::string_view what) const;
    void prepare(Constraint& c) const;
    Rows rows(const Constraint& c, const Eigen::VectorXd& x) const;
    void evaluate(const Eigen::VectorXd& x, Eigen::VectorXd* f, Eigen::MatrixXd* jacobian,
                  std::vector<int>* rowOwner) const;

    std::vector<double> params_;
    std::vector<Entity> entities_;
    std::vector<Constraint> constraints_; ///< The user's, then the arcs' internal ones.
    std::vector<bool> entityFree_;
};

} // namespace ocam::sketch
