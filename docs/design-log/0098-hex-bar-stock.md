# DL-0098: Hex bar stock

- **Status:** implemented
- **Module:** libs/document (`StockKind::Hex`, `StockShape::hexCorners`, `hexFlatsAxis`,
  `resolveStock`, `stockMeshInWcs`, `stockInWcs`, `latheGeometry`, `rotaryStockRadius`),
  apps/opencam-gui (setup page stock, 3D view)
- **Patent gate:** low (citation only). Elementary plane geometry of the regular hexagon.
- **Author(s):** OxCAM contributors

## Problem

Stock could be a box, a round bar (cylinder), a tube, what an earlier setup left, or a model
(DL-0038, DL-0044, DL-0096). Many parts (nuts, fittings, standoffs, hydraulic adaptors) start
from hexagonal bar. Modelling it as a box or a cylinder makes the toolpaths cut air at the
corners or miss material, and drawing a hex model to use as stock is needless work
([issue #59](https://github.com/just-push-it/OxCAM/issues/59)).

## Approach

A **Hex bar** stock shape (`StockKind::Hex`, `"hex"` in project files) is a bar like a cylinder:
it runs along a WCS axis (`axis`), is placed along that axis by a side or its centre and centred
across it, and takes the same sizes (DL-0038). Its section is a regular hexagon:

- **Size across flats** (`Stock::diameter`, the field a round bar's diameter uses, so a bar keeps
  its nominal size when the shape changes between cylinder and hex). The corners are on a circle
  of radius `s / √3` (half the size across corners), `StockShape::outerRadius`.
- **Flats** (`Stock::flats`): the WCS axis across the bar that a pair of its flats faces, Y by
  default, so a bar along Z sits with flats against the jaws of a vise that closes along Y. When
  it names the bar's own axis (the axis changed), the axis after it (X, Y, Z, X) is used
  (`hexFlatsAxis`). The other flats are at ±60° about the bar's axis.
- **Offset from part / No additional stock:** the axis goes through the middle of the part's box,
  as a round bar's. Half the size across flats is the part's largest reach from the axis towards
  any of the six flats: its support function along each flat normal, measured on the part's mesh
  (`Document::modelReach`, the mesh a round bar's radius is measured on, plus the mesh's 0.01 mm
  deflection so that it is never short). The side offset is added to it on every flat; *Round up to* rounds the size
  across flats and the length, the extra length going where a round bar's goes.

`resolveStock` gives a `StockShape` of kind Hex: base, unit axis, a flat's unit normal, size
across flats and length. Its twelve corners (`hexCorners`) serve every consumer that needs the
stock's extent: its bounds, the stock beyond the part on the setup page (`stockAroundPart`), the
WCS origin on the stock box, the outline and top of the stock that facing and stock-top heights
use (`stockInWcs`). The simulation's stock mesh is the closed prism of those corners
(`stockMeshInWcs`), so the dexels, rest machining's in-process stock and the workholding closing
on the stock see the flats. The 3D view sweeps the bottom hexagon along the axis.

**Round machines.** A lathe's stock is a profile about the spindle axis (DL-0021), and a
4th-axis setup's stock is a radius about WCS X: a hex there is the round bar through its corners,
the material that can be in a tool's way. This is how such machines see bar stock, so no warning
is given.

## Sources

- Regular hexagon: across corners = across flats · 2/√3, area = (√3/2) · s². Any geometry
  textbook, e.g. H. S. M. Coxeter, *Introduction to Geometry*, 2nd ed., Wiley, 1969.
- The support function of a convex body (its extent along a direction) and the smallest
  circumscribed polygon with given edge normals: R. Schneider, *Convex Bodies: The Brunn–Minkowski
  Theory*, 2nd ed., Cambridge University Press, 2014.

## Deviations from sources

The support function is measured on the part's mesh, not on the B-rep: a chord of a round face
lies inside it by up to the mesh's deflection (0.01 mm), which is added to the reach so that the
hex always holds the part. 0.3.0 first took the extent from the part's bounding box along axes
with each normal: exact for box parts, but a Ø30 shaft got a hex 43 across flats
instead of 30, so it was replaced before release. `resolveStock` still falls back to the bounds
along each normal (`modelBounds`) when it is given no `ModelReachFn`; since DL-0143 those are the
part's own, so they give the same hex.

## Correctness and tests

- `tests/unit/document/ProjectTest.cpp`: fixed hex placement and orientation (flats facing Y,
  X, and the fallback when they face the bar's axis), corners on the circumscribed circle with
  edges one radius long, placement of the bar's end by a side; sized from the part: the size
  across flats for both orientations, every corner of the part's box inside by at least the side
  offset, rounding, a bar along Y; a round part measured by its reach (the hex just holds the
  circle); validation; project file round-trip.
- `tests/unit/document/SimulateTest.cpp`: the stock mesh is closed with the prism's volume,
  extents across flats and across corners, and the simulated initial stock has that volume.

## Known limitations

- Lathe and 4th-axis setups take the circle through the corners: turning cuts air on the flats
  and the lathe simulation shows round stock.
- No bore (hex tube) and no rounded corners of rolled bar.
