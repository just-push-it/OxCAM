# DL-0128: A lathe part's whole silhouette, and a thread's room

- **Status:** implemented
- **Module:** libs/cad (`axialEnvelope`), libs/strategies (`threadOverrun`, `turnThread`, `LoopSet`),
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
- Any other face is meshed within the tolerance, and each triangle contributes the area it
  sweeps in (z, r): at each Z its slice runs from its nearest point to the axis out to its
  farthest. Both are convex along Z (the distance from the axis is a convex function on the
  triangle's plane), so samples are added until a chord is within a quarter of the tolerance of
  the midpoint, and the nearest is taken that much lower, so that neighbouring triangles overlap
  with no crack between them (a crack from the axis to the outside would keep a cross hole's gap
  from being filled). A plane's triangles are the face. A curved face's lie within about the
  deflection of it, so they are grown by twice the tolerance in Z and towards the axis: a cross
  hole wall's lowest facets stop short of the hole's bottom by their sag. Away from the axis a
  triangle reaches as far as its corners, which are on the face. The union is cut to the part's
  extent along Z (its sections and its mesh's corners), so the growth never moves the part's
  ends.
- A triangle's edge whose ends are at one radius and that comes no nearer the axis than that
  growth is a chord of a circle about the axis: where a cross hole's wall meets a bore or the
  outside diameter. It is taken at that radius, not lowered or grown. Its sag would otherwise
  reach inside the bore, and the bore would be bored short of its size there.
- A cross hole's wall that opens into a straight bore ends at the bore's radius (#626). The curve where they
  meet runs across Z, so most of its triangles have no edge at one radius, and the lowering and growth above
  put them 0.00225 mm inside the bore, in hundreds of steps that the passes followed. A face counts as
  opening into a bore when its nearest corner is on a cylinder about the axis that is hollow. Its triangles
  are held to that radius only where they pass it by no more than their errors (the lowering, the growth and
  an edge's sag, 0.00425 mm in all): a flat in a D-shaped bore has its corners on the bore as well, and its
  middle has to stay.

All of it is one union (each piece counter-clockwise), and then the gaps closed off from outside
(a hole across the axis) are filled, as before. A part that is round is still its one section.

**Its time.** The wall of a cross hole is thousands of triangles over the same radii, and the union's time
grows with about the square of their number: 0.7 s for a bore with one 8 mm cross hole, 3.5 s for a bar with
six holes, 10 s for the heaviest demo part. Every turning operation asks for the outline several times, so
the model keeps the ones it made, by frame and tolerance (`TurnedOutlines`).

The outline comes out with thousands of points, most of them in the middle of straight lines. They stay,
because turning samples the part beside each of them, so leaving them out can move a pass by up to its
tolerance. Turning sorts the edges into strips along Z and along the radius (`LoopSet`), and a line across
the outline looks only at the edges in its strip.

**The comparison.** With the profile right, the lathe-plane comparison sees a cut feature as a
gouge again. A setup a live tool mills compares the dexels with the part's mesh, which saw the
hex's corners already.

**A thread's room.** `threadOverrun` finds the part past the diameter the thread is cut on: the
part outside the major (inside: inside the minor), tapered along the thread, by more than 1 µm,
taken over the Z it spans. The diameter is the larger of the thread's and the part's at its start
(the smaller inside), so a thread cut under a modelled diameter has none along it. Generation
warns when the cut's Z reaches into it ("the thread runs past the diameter it is cut on into the
part at Z…"), as it warns of a run-up crossing material. Where the nose path stops short of it but
the insert does not (#497), it warns "the threading insert's flank runs into the part at Z…": the
insert's outline (`turningShape`, the one the simulation sweeps) moved over the cut, from the crest
to the full depth along the whole length, and over the retract at the end out to the safe radius,
is the convex hull of the outline at those corners; where that meets the overrun (shrunk by 1 µm,
so running up to a face is not meeting it) it warns at the Z of the overrun nearest the cut's
start. A 60° insert's flank reaches past its nose by its distance from the nose times tan 30°, so
an inside thread a millimetre short of a bore's floor still cuts into it. The simulation keeps it per operation
(cached): the area a pass sweeps is excused from the dexel comparison only outside it, and in the
lathe-plane comparison `threadBite` samples what the passes take of it (the part shrunk by the
tolerance) along the helix, which counts as a gouge. All threading operations are sampled on one
grid, so what two of them take past the same shoulder counts once.

## Sources

- None beyond the geometry above; the swept area of a triangle and its convexity are elementary.

## Deviations from sources

None.

## Correctness and tests

- `SectionFeatureTest` "a part that is not round turns to its whole silhouette (#386)": a square
  bar on the axis turned three ways and a 55 AF hex reach their corners (14.142, 31.754) and no
  more than the tolerance past them; the bar's profile is its rectangle; a bar with cross holes
  keeps its diameter and its bolt circle's holes leave it exact (no point past it).
- `SectionFeatureTest` "a cross hole into a bore leaves the bore's outline as it is without it (#626)": 3, 8 and
  12 mm holes into a straight bore, the outside diameter, a tapered bore, and a flat in the bore.
- `SectionFeatureTest` "a part keeps its turned outline for each frame it is asked in": in six frames and
  tolerances, from three threads, the same points as a part that was asked nothing before.
- The performance suite's `cross_holes_lathe.ocam`: roughing it took 13 s before the outline was kept.
- `LatheStockTest` "a bore with a cross hole is turned as it is without the hole (#626)": roughing and
  finishing, in the computer and in the control, move for move.
- `LatheHoleTest` "a part that is not round keeps what stands out between any planes (#386)": a
  stud at 40° between the old planes is in the profile, and roughing and finishing leave it.
- `LatheHoleTest` "a turned thread longer than its room warns, and cuts a gouge (#390)": an
  outside thread into the shoulder behind it and an inside one past the bore's floor warn at the
  Z where they meet the part and read as a gouge; at a length that fits, neither. A second thread
  into the same shoulder, in fewer passes, adds nothing to the gouge. An inside thread whose nose
  stops 1 mm short of the floor, and an outside one 0.5 mm short of the shoulder, warn that the
  insert's flank runs into the part there and read as a gouge (#497).

## Known limitations

- A cross hole into a tapered or curved bore still leaves steps of up to about 0.002 mm in the bore's outline.
- The first outline of a part in a frame still takes its time: a large part with many curved faces that are
  not round about the axis has many triangles, and one with many partial faces of revolution takes a section
  for each. Uniting the triangles in groups would take a tenth of the time or less and finds the same
  corners, but it loses some of the points between them, and one demo part's bore then finished in 154 moves
  instead of 211. It is not done, as it changes toolpaths.
- A curved face that is not round about the axis is taken from its facets: away from the axis its
  silhouette can be inside the face's by their sag between corners (up to the tolerance, 0.001
  mm); towards the axis and along Z (inside the part's ends) it is up to twice the tolerance
  larger.
- The thread's gouge in the lathe plane is sampled (a 24th of the lead along Z, 0.01 mm across,
  48 angles): its volume is close, not exact.
