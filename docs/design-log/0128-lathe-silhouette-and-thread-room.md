# DL-0128: A lathe part's whole silhouette, and a thread's room

- **Status:** implemented
- **Module:** libs/cad (`axialEnvelope`), libs/strategies (`threadOverrun`, `turnThread`),
  libs/sim (`threadBite`), libs/document (the lathe comparison and the threads' excuse)
- **Patent gate:** low (citation only): plain geometry of a solid turning about an axis.
- **Author(s):** OxCAM contributors

## Problem

**The turned profile (#386).** A part that is not the same all round its axis turned to the union
of its sections in nine planes through the axis (DL-0063): 0° and 17° + 45°·k. A feature between
two of them (a lug, a hex's corners) was missing from the profile, so roughing and finishing cut it
off. The lathe-plane comparison compares the stock with that same profile, so it read no gouge.

What turning must leave is the part's silhouette about the axis: at each Z, every radius at which
some angle meets the part. Never inside it, and close to it.

**A thread's room (#390).** A thread longer than the room for it runs into the shoulder behind it,
or past the floor of the bore, with no warning. The simulation excused all a threading pass swept
from the gouge check (#292), because the model has no thread, so the overrun read as no gouge.

## Approach

**The silhouette.** A radius at Z whose whole circle lies inside the part shows in any section,
so the 0° section is kept. Any other radius in the silhouette has a circle that meets the part's
surface, so it is where one of the faces sweeps turning about the axis. Per face:

- A face that is the same all round the axis (a plane square to it, or a cylinder, cone, torus,
  sphere or surface of revolution on it) sweeps exactly its section. A plane square to the axis
  adds no area. One that goes all round is in the 0° section; a part of one (a hex's corner
  between two flats) is taken from a section through the middle of its angles, one per half
  degree.
- Any other face is meshed (chord deflection the larger of the tolerance and 0.01 mm), and each
  triangle contributes the area it sweeps in (z, r): at each Z its slice runs from its nearest
  point to the axis out to its farthest. Both are convex along Z (the distance from the axis is a
  convex function on the triangle's plane), so straight chords between samples lie outside the
  farthest; samples are added until a chord is within a quarter of the tolerance of the midpoint,
  and the nearest is taken that much lower. A plane's triangles are the face; a curved face's are
  grown by the deflection, both ways in r, as its facets lie within that of it.

All of it is one union (each piece counter-clockwise), and then the gaps closed off from outside
(a hole across the axis) are filled, as before. A part that is round is still its one section.

**The comparison.** With the profile right, the lathe-plane comparison sees a cut feature as a
gouge again. A setup a live tool mills compares the dexels with the part's mesh, which saw the
hex's corners already.

**A thread's room.** `threadOverrun` finds the part past the diameter the thread is cut on: the
part outside the major (inside: inside the minor), tapered along the thread, by more than 1 µm,
taken over the Z it spans. The diameter is the larger of the thread's and the part's at its start
(the smaller inside), so a thread cut under a modelled diameter has none along it. Generation
warns when the cut's Z reaches into it ("the thread runs past the diameter it is cut on into the
part at Z…"), as it warns of a run-up crossing material. The simulation keeps it per operation
(cached): the area a pass sweeps is excused from the dexel comparison only outside it, and in the
lathe-plane comparison `threadBite` samples what the passes take of it (the part shrunk by the
tolerance) along the helix, which counts as a gouge.

## Sources

- None beyond the geometry above; the swept area of a triangle and its convexity are elementary.

## Deviations from sources

None.

## Correctness and tests

- `SectionFeatureTest` "a part that is not round turns to its whole silhouette (#386)": a square
  bar on the axis turned three ways and a 55 AF hex reach their corners (14.142, 31.754) and no
  more than the tolerance past them; the bar's profile is its rectangle.
- `LatheHoleTest` "a part that is not round keeps what stands out between any planes (#386)": a
  stud at 40° between the old planes is in the profile, and roughing and finishing leave it.
- `LatheHoleTest` "a turned thread longer than its room warns, and cuts a gouge (#390)": an
  outside thread into the shoulder behind it and an inside one past the bore's floor warn at the
  Z where they meet the part and read as a gouge; at a length that fits, neither.

## Known limitations

- A face's triangles cost time on a large part with many curved faces that are not round about
  the axis; a part with many partial faces of revolution takes a section for each.
- The thread's gouge in the lathe plane is sampled (a 24th of the lead along Z, 0.01 mm across,
  48 angles): its volume is close, not exact.
