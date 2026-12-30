# DL-0149: Stock to leave on a lathe, on the diameter and along Z

- **Status:** implemented (#605)
- **Module:** strategies (`Turning`), document (`ProjectIo`), apps/opencam-gui (`OperationDefaults`)
- **Patent gate:** low; the finishing allowances of a G71 roughing cycle [1], and a Minkowski sum [2]
- **Author(s):** OxCAM contributors

## Problem

Turning had one Stock to leave, measured square to the surface. A lathe is set and measured on the
diameter, so 0.3 left a shaft 0.6 bigger. Shops also leave different amounts on diameters and
faces, which one value cannot do.

## Approach

Rough, Finish, Groove and Bore soft jaws have `stock_to_leave_x`, on the diameter, and
`stock_to_leave_z`, along Z. Face keeps its one value, which was along Z already.

**The whole profile moves by the two values, whatever its angle.** They are what U and W are in a G71:
the stock left for finishing on the X diameter, and in Z [1]. That source does not say how the two act
on a slope; moving all of the profile by both is our reading. A surface at angle *t* to the axis moves
square to itself by `X/2 cos t + Z sin t`. Each surface moves out of the material: a wall facing the
chuck moves the other way in Z than one facing the tailstock.

`movedProfile` does it on the envelope the tool turns (the outermost radius at each Z, or the innermost
of a bore). For a positive Z value the new radius at a Z is the largest the envelope has within that value
to either side; for a negative one, the smallest. Then all of it moves by X/2. It is built as the union
of each stretch of the envelope swept along Z, of the material or, for a negative value, of the air.
That is the Minkowski sum [2] of the region and a segment along Z, twice the value long. Building it
from the swept edges is our own derivation, not the convolution of [2]: a point the sweep adds to the
region left it through its boundary, so the sweep of the boundary covers it.

- A radius keeps its size and moves. A crest that faces both ways gets a flat of twice the Z value.
- Outside corners stay sharp. Measured square, the allowance rounded them.
- A groove no wider than twice the Z value closes; its walls cannot cross. A warning names it.
- The surface never goes deeper than the two values, also over steps of a few microns, which a
  mitred offset turned into dips.
- The two may have opposite signs.
- Behind the back end, a negative value leaves the cut's end at the part's, as before.
- A finish under size runs to its end while there is stock there, also when it is done a second time.
  A pass ends where it last meets stock over what it leaves, and the second time only a scrap in an
  inside corner is over it. So for a negative value the last stretch, up to the back end or a blind
  bore's axis, counts as still to cut, as it did when the whole part was made smaller for this check.

- A finish with a negative Z value runs in from the part's own front (#619). The value moves the profile's
  front back, with metal still in front of it, and the pass used to start there: In computer the nose
  went round that front corner, up to a nose radius too deep, and In control the front could stay
  bigger. `toFront` carries the first diameter out to the part's front, so the pass and its Feed are
  what they are at 0. Where a chamfer or a radius begins at the front, the nose leaves its own radius
  in the corner between that diameter and the chamfer. Away from the chuck it is the end the pass
  starts from. A Z front the user set is where the pass starts.

The swept shapes share faces: for a negative value the air in front of the part ends where the swept
front face does. Where a taper crosses that line, the clipping can round the crossing one step of its grid
(about 0.000001 mm) to the side and keep a hair on the face, no wider than that and up to 1 mm high. The
passes read it as a bigger diameter at the front edge, and In control could then cut too deep behind it.
The Mac build does it for many more shapes than the Linux one. `withoutHairs` takes out every place where
the outline runs out and back within three steps of the grid.

Roughing, finishing with either compensation, and the simulation then work on that profile as if it
were the part's, with no allowance of their own. With both values 0 it is the part's profile itself:
those passes cut the same surface, though the stock an earlier operation left can change where they end. Grooves are found on the part, then each value is taken off the
walls or the floor.

**Earlier files.** Project version 15 has the two values. An earlier one gets twice its value on the
diameter and the value along Z, as do its formulas; a formula that reads `#stock_to_leave` reads
`#stock_to_leave_z`. Saved operation defaults are changed at the next start. Diameters and faces
cut as they did. Tapers, radii and corners do not, by the maintainer's decision.

## Alternatives considered

- **Blending the two by the surface's angle,** so that equal values stay square to it: earlier projects
  would cut the same, but a taper would get an amount that neither field shows.

## Correctness and tests

- **`TurningStockTest` "stock to leave moves the whole profile":** tapers both ways, a round corner, a
  fillet, steps of 2 microns, a crest and grooves, outside and in a bore, with eleven pairs of values: the
  simulated surface against one worked out separately.
- **`TurningStockTest` "a finish under size done twice":** outside, in a bore and in a blind one.
- **`TurningStockTest` "a finish under size along Z starts at the same diameter":** steep tapers behind a
  short straight bit, eight negative Z values, outside and in a bore.
- **`TurningStockTest` "a groove the stock to leave closes":** named by roughing, finishing and grooving.
- **`TurningStockTest` "a groove's floor and walls are left their own values":** outside and in the face.
- **`TurningStockTest` "a finish under size along Z starts":** the simulated surface at the front, four
  front shapes, both sides, compensations and directions, where the Feed is, and a Z front that is set.
- **`LatheStockTest` "follows only what the nose reaches":** both compensations with pairs of negative
  values, past the nose radius too.
- **`LatheStockTest` "formulas of earlier turning operations"** and `--check-operation-defaults`: earlier values.

## Sources

1. NPTEL, "Module 7: CNC Programming and Industrial Robotics, Lecture 4: CNC programming: Turning
   operations", page 3. The page gives no author or year; read 2026-12-26.
   <https://archive.nptel.ac.in/content/storage2/courses/112103174/module7/lec4/3.html>
2. R. Wein, A. Baram, E. Flato, E. Fogel, M. Hemmer and S. Morr, "2D Minkowski Sums", in *CGAL User and
   Reference Manual*, CGAL Editorial Board, edition 6.2.1, 2026.
   <https://doc.cgal.org/latest/Minkowski_sum_2/index.html>
