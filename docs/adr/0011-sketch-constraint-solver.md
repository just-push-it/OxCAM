# ADR-0011: Our own 2D constraint solver for boundary sketches

- **Status:** accepted
- **Date:** 2026-12-05

## Context

Issue #88 adds machining boundaries to the 3D strategies. One kind of boundary is a sketch: closed
profiles drawn on a plane picked on the part, with dimensions and a few relations (coincident,
horizontal, parallel, equal, a length, a radius, ...). A dimension typed in drives the geometry,
and the sketch shows whether it is under-, fully or over-constrained. That needs a 2D geometric
constraint solver.

OxCAM is not a CAD program, and the maintainer decided against importing a CAD kernel for this.
The candidates that are not kernels:

- **PlaneGCS**, FreeCAD's sketch solver: a few thousand lines of C++ on Eigen (already our
  dependency), LGPL-2.1-or-later. CONTRIBUTING.md allows it in `third_party/` with attribution.
  It carries FreeCAD-specific code that would have to be removed, and its own conventions.
- **SolveSpace's `slvs`**: a standalone C library, GPL-3.0 (our licence). Its C API is awkward to
  wrap and to keep in step with our model.
- **Our own**, on Eigen.

The sketches are small: a boundary is a rectangle, a slot, a few lines and arcs, tens of entities
at most. The clean-room rules (CONTRIBUTING.md) require that we write it from the mathematics and
not from another solver's code.

## Decision

We write our own solver, in a library of its own, `libs/sketch` (namespace `ocam::sketch`). It
depends on `foundation` (and so on Eigen) only. PlaneGCS stays the fallback if ours falls short
in robustness in practice; that would be a new ADR.

The solver, written from the textbook mathematics of nonlinear least squares:

- **Unknowns.** Points are two unknowns (x, y); a circle is a centre point and a radius; an arc
  is a centre and two end points, with the equation that keeps the ends at one radius; a line
  joins two points.
- **Equations.** Each relation or dimension is one or two residual equations that are zero when
  it holds: coincident is two, midpoint two, parallel one (the sine of the angle between the
  lines), equal length one, a distance one, and so on. Derivatives are exact, by forward-mode
  automatic differentiation of each equation over the few unknowns it reads.
- **Solve.** A damped Gauss–Newton (Levenberg–Marquardt) iteration on a dense Eigen Jacobian,
  started from the current geometry. Each step is the least-norm one,
  `dx = W⁻¹Jᵀ (J W⁻¹ Jᵀ + λI)⁻¹ (−F)`, so an edit moves the sketch as little as it can. The weights
  `W` let the caller hold some points harder (the one being dragged).
- **Freedom and conflicts.** The rank of the Jacobian gives the degrees of freedom left; the
  null space says which unknowns can still move, and so which entities are fully constrained.
  Rows that are linear combinations of earlier ones are dropped before the solve; afterwards a
  dropped constraint that holds is **redundant**, one that does not is **conflicting**. A system
  with independent equations that has no solution (a triangle with sides 1, 1 and 5) ends at
  its least-squares minimum, and the constraints left unsatisfied are named as conflicting.
- **Keeping the solution's shape.** Signs are taken from the geometry when a constraint is made:
  which side of a line a point keeps its distance on, the sense of an angle, the side of a
  tangency, internal or external tangency of two circles, the direction of a horizontal or
  vertical distance. The least-norm step from the current geometry does the rest: the solver
  does not flip the sketch to another solution of the same equations.

**First version:** coincident, midpoint, point on line, point on circle or arc, horizontal,
vertical, parallel, perpendicular, equal (lengths, radii), tangent, concentric, symmetric about
a line, fix; dimensions distance (point to point, point to line, between parallel lines),
horizontal and vertical distance, length, radius, diameter and angle.

## Consequences

- No new dependency, no third-party code to track. The solver is ours to test: every relation
  and dimension, under-, fully and over-constrained sketches, conflicts, and the least-norm
  behaviour have unit tests (`tests/unit/sketch`).
- Robustness is ours to get right: solutions that flip, dragging an under-constrained sketch,
  near-degenerate geometry (zero-length lines, coincident centres). This is where most of the
  time goes. If it falls short in practice, PlaneGCS is the fallback.
- Dense Jacobians are fine for tens of entities; a sketch of thousands would need sparse ones,
  which boundaries do not.
- The solver knows nothing of documents, undo or units: the sketch model in `libs/document`
  (issue #88, part 4) builds a system from a sketch, solves it and writes the result back.
