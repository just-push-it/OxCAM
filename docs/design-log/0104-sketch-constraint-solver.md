# DL-0104: The boundary sketches' 2D constraint solver

- **Status:** implemented (the boundary sketches use it, DL-0105; issue #88)
- **Module:** libs/sketch (`System`, `SolveResult`)
- **Patent gate:** low (citation only). Nonlinear least squares by Levenberg–Marquardt, and rank
  and null space by Gram–Schmidt and the SVD, are textbook.
- **Author(s):** OxCAM contributors

## Problem

Solve a small 2D sketch (ADR-0011): points, lines, circles and arcs held by relations and
dimensions. Find geometry where every equation holds, moving the drawn geometry as little as
possible, and tell how free the sketch is: degrees of freedom left, which entities can still
move, and which constraints are redundant or conflicting.

## Approach

**Unknowns** are a flat vector: two per point, one per circle radius. A line is two points; an
arc is a centre and two end points plus one internal equation, `|end − centre| = |start −
centre|`, kept after the user's constraints so their ids are the order they were added in.

**Equations.** Each constraint gives one or two residuals (see `ConstraintKind` and
`System::rows`). Ratios are used where a raw product would scale with the sketch: parallel is
the sine of the angle between the lines (cross product over the lengths), perpendicular its
cosine, point-to-line distances divide the cross product by the line's length. An angle is the
wrapped difference `atan2(sin(θ − t), cos(θ − t))`, written with the lines' cross and dot
products, so it is smooth through zero. Lengths add 1e-24 under the square root, so a line
shrunk to a point keeps finite derivatives.

**Derivatives** are exact: each constraint's equations are evaluated once on dual numbers seeded
on the (at most eight) unknowns it reads, and the derivatives scattered into a dense Jacobian.

**Signs from the drawing.** When a constraint is added, its sign or form is taken from the
geometry as it is: the side of a line a point (or a parallel line, or a tangent circle's centre)
keeps its distance on; the sense of an angle; external or internal tangency of two circles
(whichever the centres' distance is nearer to) and which is the larger; the direction of a
horizontal or vertical distance. The equations then have one solution near the drawing, not
its mirror images.

**Solve.** First the Jacobian's rows independent of the rows before them are found
(Gram–Schmidt, relative tolerance 1e-9, in the metric of the unknowns' weights); the others are
left out. Then Levenberg–Marquardt on the kept rows: the step is the least-norm one,
`dx = W⁻¹Jᵀ(JW⁻¹Jᵀ + λ·max(diag)·I)⁻¹(−F)`, accepted when it lowers `‖F‖²` (λ divided by 4),
else retried with λ eight times larger. `W` weighs the unknowns of held entities (`hold`, 1000
by default), so a dragged point stays near the cursor and the rest follows. It stops when the
largest residual is under the tolerance (1e-10), when no step lowers the cost, or after 100
iterations.

**Judging.** At the end: a left-out row whose residual is under 1e-7 belongs to a redundant
constraint; one above it to a conflicting one. When the kept rows themselves could not be met
(independent equations with no common solution: a triangle with sides 1, 1 and 5), the
constraints with residuals left are conflicting. `solved` is every residual within tolerance.

**Freedom.** The rank of the Jacobian at the solution (the same row test) gives the degrees of
freedom, unknowns less rank. An SVD gives the null space; an unknown with a component in it
(norm above 1e-6) can still move, and an entity is free when any of its unknowns is. Over when
anything is redundant or conflicting, else under when degrees of freedom are left, else fully
constrained.

## Sources

- K. Levenberg, *A method for the solution of certain non-linear problems in least squares*,
  Quarterly of Applied Mathematics 2(2), 1944.
- D. W. Marquardt, *An algorithm for least-squares estimation of nonlinear parameters*, SIAM
  Journal on Applied Mathematics 11(2), 1963.
- J. Nocedal, S. J. Wright, *Numerical Optimization*, 2nd ed., Springer, 2006 (chapter 10,
  nonlinear least squares; the least-norm solution of underdetermined linear systems).
- G. H. Golub, C. F. Van Loan, *Matrix Computations*, 4th ed., Johns Hopkins, 2013 (Gram–Schmidt,
  the SVD, numerical rank).

## Deviations from sources

The damping is scaled by the largest diagonal entry of `JW⁻¹Jᵀ` rather than by each entry, and
applied in the space of the equations (the least-norm form) rather than of the unknowns, since
sketches are usually underdetermined.

## Correctness and tests

`tests/unit/sketch` (`[sketch][solver]`): every relation and dimension holds once solved;
coincident, equal and distance edits move the geometry the least-norm way (both points halfway,
a point straight out); tangency, point-to-line distance, horizontal and vertical distances and
angles keep the side and sense drawn; a rectangle has four degrees of freedom, two once a corner
is fixed and none with its width and height; a redundant parallel is flagged and changes
nothing; a conflicting distance is named while the rest still holds; changing the height moves
only the top; held points move least (dragging); an impossible triangle names its three sides;
an arc keeps its ends at one radius; constraints on entities of the wrong kind are refused.

## Known limitations

- Rows are judged dependent at the starting geometry; a drawing that happens to be degenerate
  where the solution is not (two lines drawn exactly on one another) may leave out a row that
  is not redundant there.
- Dense matrices: fine for the tens of entities of a boundary sketch, not for thousands.
- Dragging an under-constrained sketch is least-norm, not yet tuned for feel.
