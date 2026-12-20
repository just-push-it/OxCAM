# DL-0129: Use contact point: the machining boundary at the tool's contact

- **Status:** implemented
- **Module:** libs/strategies (`DropCutter::contact`, `ToolContact`, `detail::ContactKeeper`,
  the `contactBoundary` of parallel, waterline, contour, pencil and steep and shallow
  finishing, `kBoundaryContactKey`), libs/document (`machiningBoundary`)
- **Patent gate:** low (citation only). Drop-cutter geometry already in DL-0016.
- **Author(s):** OxCAM contributors

## Problem

A machining boundary (DL-0103) holds the tool: its whole body inside, its centre, or its edge
just past. On a slope a ball or a bull nose does not cut under its axis but uphill of it, by up
to its radius. To finish a face up to a line on it, or to stop where two finishes meet on a
slope, the user has to guess an offset, and the right offset changes with the slope. Issue #373
asks for a choice that measures the boundary at the point where the tool touches the part.

## Approach

**The setting.** `boundary_contact`, labelled "Use contact point", on the Geometry tab under the
boundary, with no tooltip. While it is on the containment does not apply and is hidden. A point
is inside or outside, so Tool inside, Tool centred and Tool outside would all mean the same
thing. The boundary offset still moves the boundary.

**Where the tool touches.** `DropCutter::contact(xy, floor)` returns the tip height, as
`drop()` does, and the point of the mesh the tool rests on: the vertex, the point on the facet
(where the tool's slope equals the facet's, the same `Cutter::facetContact` that gives the
height) or the point on the edge. Several points can hold the tool at the same height: a flat
bottom on a flat touches it all over, and a ball in a crease touches both faces. Of the contacts
within 1e-9 mm of the highest, the one nearest the axis counts. A flat bottom on a flat then
touches under its axis, and over the edge of a plateau it touches the edge. On a level edge the
search also tries the edge's point nearest the axis, because the golden-section search finds a
point of the flat stretch but not that one. A tool that touches nothing (it rests on the floor)
counts its axis. `drop()` runs the same code without the bookkeeping and returns what it did
before.

**Finishing.** With the setting on, `machiningBoundary` gives two regions. `contacts` is the
boundary moved by its offset. `centres` is that grown by the tool's radius (plus the tolerance),
because a tool touches within its radius of its axis. The strategy covers `centres` as before
(the passes' area, the leads' and links' containment) and also gets `contacts` as
`contactBoundary`. `detail::ContactKeeper` checks positions against it. Along a pass it checks
every sampling step. Where a position keeps and the next one does not, it bisects to a quarter
of the tolerance, so a pass ends at the edge. It keeps the pass's own points and adds only those
ends. An offset that moves the boundary inward past itself leaves no contact region. No position
can touch inside it, so the operation machines nothing and warns that the boundary leaves
nothing to machine, as an empty boundary does (selected faces included).

- Parallel: each line's dropped samples, before simplifying. A link along the surface to the
  next pass also has to keep its contact inside, or the tool lifts.
- Waterline and contour: each level's loops, after the containment to `boundary`. A stretch
  the contact cuts shorter than two cells is left out. Contour finishing's links down to the
  next level over the surface check their contact too. At a level (`ContactKeeper::atLevel`) a
  tool that would drop lower is held there by a wall beside it, and the drop cutter's contact
  (none, or the floor) is not where it touches. Just beside the axis toward the wall it stands
  on the wall's top: the keeper tries positions round the axis, 16 directions at growing
  distances up to the radius, and takes the contact nearest the axis of those that stand at the
  level. On a vertical wall that is on the wall's line.
- Pencil: each pass's run of points per corner, before simplifying. A loop that loses part
  of itself becomes open pieces. Links along the surface check their contact. In a corner the
  tool touches both faces at once. The one nearest the axis counts, and both lie across the
  corner from the axis, not along it.
- Steep and shallow: both kinds of pass get the region.

Leads keep to `centres` (DL-0094, #373): a lead touches the part only where it meets its pass,
and that pass's contact is inside.

**Roughing and flat area finishing** cut with the tool's flat bottom, which on a flat touches all
of it. The contact there is the flat bottom's edge: the centre stays the flat's radius inside the
moved boundary (`Cutter::flatRadius`: the radius less the corner radius; a ball has none and
keeps its centre on the line; a flat end mill keeps the whole tool inside, as Tool inside).

**Off.** Nothing changes. The new code runs only with a contact region, `drop()` returns the
same heights, and `kToolpathRevision` stays.

## Sources

None beyond DL-0016's drop-cutter: the point that gives the maximum is kept as well as the
maximum.

## Deviations from sources

None.

## Correctness and tests

- `[strategies][surface][contact]`: on a 45 degree slope a ball and a bull nose (6 mm, 1 mm
  corner) touch (R - rc) + rc sin 45 uphill of the axis, at the slope's height, the tip as
  `drop()`. A flat bottom on a flat touches under the axis, over a plateau's edge at the edge,
  and off the part nothing (the axis).
- Parallel, waterline, contour, steep and shallow (each kind of steep pass) with a ball and a
  bull nose, the contact region a band of the slope: every position of the cuts and of the links
  along the surface has its contact (axis + that offset) in the region. The passes reach the
  region's edges by their contact: the axis stops that far short of the uphill edge and goes
  that far past the downhill one, outside the region. Parallel without it reaches the region's
  edge with its axis. Pencil along the corner at the slope's foot keeps to the region along the
  corner and reaches both its ends.
- `[document][boundary][containment][contact]`: every 3D strategy with the setting on and the
  containment left at Tool outside, on the part's box at offsets 5 and -5. Roughing and flat
  area finishing with a bull nose keep the centre the flat's radius inside, and roughing goes as
  far as that. Finishing keeps the centre within the radius of the moved boundary. Parallel at
  -5, on the block's top where a ball touches under its axis, stops with its centre on the moved
  boundary.
- An offset of -31 on the 60 mm wide box leaves no contact region: parallel, waterline,
  contour, pencil and steep and shallow cut nothing and warn. Waterline and contour on the
  block's silhouette at offset 0 finish its vertical sides: passes the radius out from them,
  round the block, below its top.
- GUI `gui.boundary_contact_point`: with the setting on the Geometry tab shows the boundary, Use
  contact point and the offset, and no Containment.

## Known limitations

- Where a ball touches two faces at once (pencil, any crease), only the contact nearest the
  axis is checked.
- At a level, the wall's contact is found where the tool stands on the wall's top just beside
  the axis. Under an overhang, or on a wall that leans, that point is off the wall's line at the
  level by as much as the lean.
- Positions are checked every sampling step along a pass. A boundary narrower than that between
  two checked positions is crossed.
