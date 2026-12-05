# DL-0105: Boundary sketches

- **Status:** implemented (the document model, the commands, the sketch mode in the GUI, and
  sketches as a machining boundary kind; issue #88)
- **Module:** libs/document (`Sketch`, `solveSketch`, `sketchProfiles`, `sketchPlane`,
  `sketchBoundary`, the `sketch.*` commands), apps/opencam-gui (`SketchEditor`, the project
  tree's Sketches, `PropertyPanel`'s sketch page and chooser)
- **Patent gate:** low (citation only). Dimension-driven 2D sketches on a plane are textbook CAD;
  the solver is DL-0104.
- **Author(s):** OxCAM contributors

## Problem

A machining boundary (DL-0103) of faces, contours, the silhouette or the bounding box follows
the model. Often the region to machine is not on the model at all: a window in the middle of a
face, a slot to keep clear of a clamp, a rectangle of so many millimetres from a corner. The
user needs to draw it, with dimensions, and change those dimensions later.

## Approach

**The model.** A project carries `sketches`. A sketch is a plane (origin, X, normal in the
project frame) and plain values on it: entities (points; lines, circles and arcs made of point
ids, so shapes that share a point are joined) and constraints (relations and dimensions on
entity ids, the solver's kinds, ADR-0011). Ids are small integers unique in the sketch.
`construction` shapes help constrain and are never part of a profile. A fix holds a point where
it was when the constraint was made (`at`). The project file has them as `sketches` (schema
`#/definitions/sketch`); an operation names its sketch in `boundary_sketch`.

**Stored solved.** Every edit (a command, the sketch mode) solves the sketch before it is
stored, so what the file holds is what the constraints make of it, and generating never solves:
the boundary is exactly the geometry the user sees. A sketch that does not solve (conflicting
constraints) is kept as it is, and the conflicts are shown.

**On a face.** A sketch made on a planar face (`face`: model, index and signature, like any
pick) follows it: `sketchPlane` takes the face's normal and moves the stored origin along it on
to the face's plane, so a model whose face moves up or tilts keeps the sketch on it. A face that
is gone or no longer planar is refused, naming the sketch.

**Profiles.** `sketchProfiles` chains the non-construction lines and arcs end to end (by shared
point ids, or ends within the tolerance), in either direction, into loops; circles, and arcs
whose ends meet, are loops by themselves; nested loops make islands (`buildRegions`). Chains
that do not close are reported by their ends.

**The boundary kind.** The `boundary` parameter's new choice "Sketch" takes the operation's
`boundary_sketch`. Its profiles are discretized within the chord tolerance, mapped from the
sketch plane to the setup's WCS (the operation's frame, with its tool orientation) and seen
along the tool axis; then the side, tool containment and offset apply as for every other kind
(DL-0103). Refused, with a message: no sketch chosen, the sketch gone, a profile that does not
close (naming where, on the sketch), no closed profile, a plane along the tool axis. The
toolpath's cache key includes the sketch.

**Commands** (ADR-0010). `sketch.add` (on a face id, or the plane in `fields`, or the project's
XY plane), `sketch.set` (fields merged in, lists replaced whole; `face` places it again),
`sketch.remove` (refused while an operation uses it), `sketch.get` (the sketch, with its
freedom, redundant and conflicting constraints, free entities, profiles and open ends), and
`boundary_sketch` on `operation.add`/`operation.set`. A fix without `at` holds the point where
it is drawn.

**The sketch mode.** Setup > New Sketch (or the project tree's menu) makes a sketch on the flat
face picked in the view, else on the current setup's XY plane, and opens it; a double-click on
a sketch, or Edit Sketch on its page, opens one. The mode takes the 3D view's place (the tree
and the edit commands wait), like placing a setup:

- Tools: Select (S), Line (L, from click to click; Esc or a right click ends the chain; closing
  on its first point ends it), Rectangle (R, two corners: four lines, level and upright), Circle
  (C, centre and a point on it), Arc (A, centre, start and end counter-clockwise; the end is put
  on the start's radius), Point (P).
- Snapping: to the sketch's points (the new shape shares the point), to the vertices of the
  reference (the models' planar faces parallel to the plane, outlined on it in grey dashes), and
  to the plane's origin; lines drawn within 2 degrees of level or upright get the relation.
- Relations on the selection, in the order picked: coincident, horizontal and vertical (a line
  or two points), parallel, perpendicular, equal, tangent, concentric, midpoint, on (a line, a
  circle or an arc), symmetric, fix. The status line says what to select when the selection
  does not fit.
- Dimensions (D): the one that fits the selection (a line's length, a circle's diameter, an
  arc's radius, two points' distance, a point's distance to a line, two lines' angle, or their
  distance when parallel), or a horizontal or vertical distance, radius or diameter from the
  button's menu; the value is asked for, measured now as its default, in the project's unit. A
  double-click on a dimension changes it.
- Every change solves at once. Points drag, the rest following (the dragged point held,
  DL-0104). Entities that can still move are blue, held ones in the text colour, those of
  conflicting constraints and the constraints themselves red; the closed profiles are shaded
  green; the status line gives the degrees of freedom (or what is over-constrained) and the
  profiles. Delete takes the selection away (a point takes its shapes; a shape its points no
  other shape uses; constraints on what went). G makes shapes construction geometry and back.
- Its own undo steps (Edit > Undo while sketching); Finish Sketch stores the sketch as one undo
  step of the project ("Edit sketch ..."), Cancel leaves it as it was.

The Geometry tab of a 3D operation whose boundary is "Sketch" chooses the sketch.

## Sources

None beyond DL-0104 and textbook geometry.

## Deviations from sources

None.

## Correctness and tests

- `[document][sketch]`: profiles (a rectangle with a circle island; construction left out; ends
  within the tolerance, drawn either way; a slot of lines and arcs; an open chain's ends);
  solving (fully constrained rectangle, a new value moves it, a conflict named by id, broken
  references); the file round trip and validation; the commands (add with fields solved, a fix
  where it is drawn, get's freedom and profiles, set with dimensions, an operation's
  boundary_sketch by name, remove refused while used, add on a face, a bad reference refused).
- `[document][generate][boundary][sketch]`: roughing inside a sketch drawn mirrored on a plane
  above the block (X reversed, normal down) keeps to the pocket and roughs it; the sketch is in
  the cache key; no sketch, and an open profile, are refused; a sketch on the top face follows
  it.
- GUI (`gui.sketch_mode`, `gui.boundary_rough_sketch`, on the Debian VM): a rectangle drawn, a
  corner fixed, two sides dimensioned (fully constrained), a circle in it (an island), a drag,
  undo and redo, a conflicting length named; Finish Sketch stores it as one undo step; the
  Geometry tab shows the sketch chooser for a Sketch boundary.

## Known limitations

- Sketches and boundaries are not drawn in the 3D view.
- Splines, ellipses, offsets, trimming and patterns are not there; a boundary sketch needs few.
- A sketch follows its face's plane, not the face's position across it.
- No box selection in the sketch mode.
