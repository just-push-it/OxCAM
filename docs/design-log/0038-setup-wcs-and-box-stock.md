# DL-0038: The setup's WCS from its references, and stock by shape and size

- **Status:** implemented
- **Module:** libs/document (`AxisPick`, `WcsOrientation`, `WcsOrigin`, `Setup::orientation`,
  `Setup::originFrom`, `Stock` (`StockKind`, `StockSize`, sizes, `position`: `StockSide`,
  `StockPosition`) in `Project.hpp`; `stockPositionUse`, `stockExtent`, `stockPositionFrom`,
  `stockAroundPart` in `Stock.hpp`; `Wcs.hpp`:
  `orientedAxes`, `setOrientation`, `axisOfShape`, `pointOfShape`, `originBox`, `originReference`,
  `resolveWcsOrigin`; `workholdingPoint` in `Workholding.hpp`; `Document::modify` keeping the
  origin; `resolveStock`, `Document::modelRadius`; the tube in `stockMeshInWcs` and
  `latheGeometry`), GUI (the setup page's Part orientation, WCS origin and Stock settings
  sections; picking on the part, fixture models and the workholding in the view)
- **Patent gate:** low (citation only). Defining a work coordinate system from picked faces and
  edges and a box or point of the stock, part or fixture, and stock as a block, bar or tube
  sized from the part or typed, is how every CAM program sets up a job; nothing here plans
  toolpaths or touches speeds and feeds.
- **Author(s):** OxCAM contributors

## Problem

A setup's WCS was a frame stored as numbers: preset tool axes, an X direction, origin
coordinates in the part's frame and buttons that wrote new numbers once. It forgot how it was
made, so when the stock grew, or a vise (DL-0035) moved around a larger stock, the origin stayed
where it was: a vise on a zero-point plate, whose WCS never changes, could not keep the origin
at its bottom centre. Box stock was two corners in the project frame, awkward to size around the
part.

## Approach

### Part orientation

`Setup::orientation` says how the WCS axes were chosen: the part's own axes (the project
frame's), X and Z from picks, or Y and Z from picks. A pick is a face or edge of the part, a
fixture model or the workholding: a flat face gives its outward normal, a round face or circular
edge its axis, a straight edge its direction (`axisOfShape`); each has a Flip box.
`orientedAxes` takes Z from its pick and makes X (or Y) square to it; a pick not made yet keeps
the current axis; parallel picks are refused with a message. The picks are worked out when made
and stored with their direction and label.

Flip also works on an axis with no pick (#161), which often only runs the wrong way. A flip
applied by `orientedAxes` itself would reverse the axis again every time the axes are worked out,
so `flipAxis` stores the axis once, as `orientedAxes` gives it at that moment, as a pick with no
shape marked `current` ("Current Z (flipped)") and flipped. The axis keeps its line from then on.
Unflipping turns the axes back with it (its stored axis, not flipped) and then drops it, so the
axis has no pick again; a pick made later keeps the flip. Flipping Z alone
keeps X (or Y), so the third axis reverses too; flipping X or Y alone keeps Z. The stock axes'
Flip works the same; `setStockOrientation` takes these, as it refuses a workholding pick, which
has no shape either. The workholding is placed along the WCS axes
(DL-0035: its rotation is measured from WCS X), so every edge of it already runs along a WCS
axis and turning the WCS onto one would turn the workholding with it: X never seemed to move.
A pick on the workholding therefore turns the WCS about Z by the quarter turns it asks and the
workholding back by as much (`setOrientation`), so it stays where it is around the part; a Z pick
on it is refused (it stands on WCS Z), as is an edge neither along nor across its jaws.

### Origin from

`Setup::originFrom` says where the origin is: a point of the stock's, the part's or the
fixtures' box (the fixture models and the placed workholding together), chosen by its level
(top, middle, bottom) and its position seen from above (3 x 3), or a picked point (a circle's
centre, a face's centre, a round face's axis, a vertex: `pointOfShape`; on the workholding, a
picked datum moving with its part's member: `workholdingPoint`), moved by an offset along the
WCS axes. Boxes are measured along the WCS axes (`originBox`: the stock's corners, a cylinder's
exact extent, the part's own size along them (DL-0143), the boxes of fixture models and
workholding parts placed). `Document::modify` moves `wcs.origin` there after every change
(`resolveWcsOrigin`), so the origin follows the stock, the part and the workholding. The
reference does not depend on where the origin was (the stock and the workholding are placed in
the WCS and move with it), so one pass settles it; a reference that cannot be found leaves the
origin where it was and the setup page says why. Code
that sets `wcs.origin` itself clears `originFrom`. Everything that reads the WCS (generation,
the post, the simulation, the views) is unchanged.

New setups start with the part's own axes and the origin at the stock box's top front left
corner, where they started before. Setups of earlier files have neither: their axes and origin
stay as stored ("As set" on the page) until a choice is made.

### Stock by shape and size

The maintainer asked for the setup's stock in two choices, under a Stock settings heading:

- **Shape**: a box along the WCS axes, a cylinder or a tube along a WCS axis (X, Y or Z; Z by
  default), or the stock an earlier setup left (which the simulation carries as that setup cut
  it, `carryEarlierSetups`). A hexagonal bar along a WCS axis came later (DL-0098).
- **Size** (box, cylinder and tube): **Fixed** (a box's width, length and height; a cylinder's
  or tube's diameter and length), **Offset from part** (the part's extent plus a side offset
  across the stock and top and bottom offsets, or end offsets along X or Y, rounded up to a
  multiple of "Round up to") or **No additional stock** (the part's extent, nothing added or
  rounded).

A tube's inner diameter is typed for every size: OxCAM cannot know the bore of the bar bought.
Stock sized from the part is where the offsets put it. **Fixed** stock is placed on the part's
box (without a model, on the project origin) by a **position** per WCS axis (issue #28, replacing
Base X, Y and Z): a reference, **Centre** or one of the two sides (left/right along X,
front/back along Y, bottom/top along Z), and an **offset**. From the centre, the offset moves the
stock's middle along +axis from the part's middle; from a side, it is the distance from the
part's side out to the stock's same side (0 = flush, negative = the part sticks out), which is how
a machinist says where the part sits in the stock ("2 from the left, 1 on top"). A box has a
position along X, Y and Z; a cylinder or tube only along its axis (its two ends), and is always
centred on the part across it. The setup page shows the positions with Fixed size only, and
under the stock size the stock beyond the part's box at each side along X, Y and Z
(`stockAroundPart`), so the user can check where the part ends up. Choosing another reference
keeps the stock where it is (the offset is measured again, `stockPositionFrom`). A new setup
without a model places its 100 × 100 × 20 box from the left, front and top, on the origin.

Earlier files moved any stock from centred by Base X, Y and Z (`shift`): it is read as Centre
with that offset along each axis, so the stock opens where it was, to the last bit. Where a
position takes no side (stock sized from the part, across a bar's axis) such a centre offset
still moves the stock, and the page shows it ("Moved along X") until it is set to 0, so nothing
moves the stock unseen (`stockPositionUse`). A cylinder's or tube's axis goes through the centre
of the part's box. Sized from the part, its diameter
is twice the part's largest distance from that axis, measured on the part's mesh (its vertices
lie on the surfaces, so a round part's radius is exact, `Document::modelRadius`), not the box's
diagonal, plus twice the side offset. Rounding up sizes the diameter and the length; across the
stock the extra goes equally to both sides, along WCS Z to the top, along X or Y equally to both
ends (as a box's). The page shows only the fields that the shape and size use; the offsets of
the position reset to 0 when the size becomes one from the part (the references stay), and fixed
stock chosen from another shape or size starts as the stock was, where it was, from the same
references (a cylinder around a box: the box's corners on its circle, centred across its axis).

Milling sees a tube by its outer outline (the strategies cut air over the bore); the stock mesh
of the simulation has the bore. On a lathe a tube is the profile from the inner to the outer
radius, so turning sees the hole; a cylinder or tube from the part on a lathe is the bar around
the part's profile, as before, with its rounding.

Stock of an earlier file placed in the project frame (a box's two corners, a cylinder's base and
any axis) stays as it is until the page edits it: the first edit turns it into the same box by
size and position from the centre, or the same bar on the nearest WCS axis.

### Files

The project's setup gains `orientation` (`mode`, `first`, `z`: label, direction, flip, the
model face or edge, `current` for an axis flipped with no pick) and `origin_from` (`from`, `box`, `point` or `workholding_point`, `label`,
`offset`); files without them read and write as before. The stock is `shape` (`box`, `cylinder`,
`tube`, `from_setup`) and `size` (`fixed`, `offset_from_part`, `part`) with `axis`, `box_size`,
`diameter`, `length`, `inner_diameter`, the offsets, `round_to` and `position` (three objects,
WCS X, Y and Z: `side` `centre`, `min` or `max`, and `offset`); `box_min`/`box_max` and
`cylinder_base`/`cylinder_axis` are written only for stock of earlier files kept where it was.
Version 1 files have `shift` instead; project format version 2 brought `position`, and the
version 1 to 2 migration turns `shift` into `centre` with its offsets.
Earlier files have one `kind` instead, read as the same stock: `offset_from_model` as a box
offset from the part, `box` as a fixed box (`box_size` and `box_shift`, or its corners),
`cylinder` as a fixed cylinder placed as it was (`cylinder_diameter`, `cylinder_length`),
`from_setup` as it was. Toolpaths of earlier projects do not change (no toolpath revision).
The setup workholding's `origin` (written briefly before `origin_from`) is read as a point on the
workholding.

## Sources

- The persistent references of DL-0005 and the workholding datums of DL-0035.

## Deviations from sources

None.

## Correctness and tests

- `tests/unit/document/WcsTest.cpp`: the part's own axes; X and Z, Y and Z, flips, a pick not
  made yet, parallel picks refused; X along a picked straight edge with Z from a face; X from an
  edge of the vise across X (the WCS turns, the vise stays where it is), Z on the vise refused; a new setup at the stock box's top front left, following a
  wider stock; the part box's top centre with an offset, then turned over (the box point and the
  offset along the new axes); a picked face's centre, a vertex, a circle's centre; saved and
  read back; a point origin with no point reported; no fixture to measure from leaves the origin
  in place; the bottom centre of the vise's box followed when the stock grows (its mount at WCS
  zero); a point picked on the vise's jaw; box stock by size centred on the part, nudged (the
  origin following it), read back, corners of an earlier file, a zero size reported; a
  workholding origin of the earlier format read as a point.
- `tests/unit/document/ProjectTest.cpp`: every shape and size resolved (a box from the part and
  moved by Base X/Y/Z, a fixed box centred, on the origin without a model; a fixed cylinder along
  X centred on the part and moved; a cylinder offset from the part about the line through the
  box's centre, rounded up with the extra on top along Z and at both ends along X; a tube with no
  additional stock along Y, a bore outside the stock refused); fixed stock placed from each
  reference (a box from the centre, the left, right, front, back, bottom and top; a cylinder from
  the centre and either end along X, a tube from its top and bottom along Z, centred across the
  axis, a centre offset of an earlier file across it), the stock beyond the part, a new setup's
  box without a model, only fixed stock taking a side, another reference keeping the stock where
  it is; validation of a tube's bore; every shape and size written and read back, the stock of
  earlier files too; every earlier `kind` and `shift` read as the same stock and written in the
  new keys.
- `tests/unit/document/LegacyFormatTest.cpp`: a project saved before positions (a box offset
  from the part, a fixed box, cylinder and tube, each moved by Base X/Y/Z;
  `tests/fixtures/stock-shift/`) opens with every stock where it was.
- `tests/gui` (`gui.stock_position`): no position offset from the part; a reference and offset
  per axis for a fixed box, From left keeping it where it was, 2 from the left moving it, the
  stock beyond the part shown; a cylinder along its axis only.
- `tests/unit/document/SimulateTest.cpp`: a fixed tube around the block is a closed mesh of the
  tube's volume and simulates hollow (no material on its axis, the wall its length); the shaft in
  a tube with no additional stock is sized on its mesh (its largest diameter and length), turns
  from the bore out and simulates to the tube's volume. `gui.panel_widths` sweeps the setup page
  with its Stock settings.
- GUI: `gui.smoke_test_workholding_origin` shows the setup page of `vise_origin_project.ocam`
  (the fixture box's bottom centre); `gui.wcs_pick` picks the origin on a face of the part in the
  view; `gui.wcs_axis_pick` picks X on an edge of the part in the view (X along it);
  `gui.wcs_flip_unpicked` flips the WCS's, then the stock's, Z with no pick (#161).

## Known limitations

- **Milling cuts air over a tube's bore.** The stock outline the strategies get is the tube's
  outer outline; the simulation and rest machining know the bore is empty.

- **Picks are not followed.** An axis pick keeps the direction it gave when made; re-importing
  the part does not turn the WCS with it (pick again).
- **One box.** The fixture box is the box around all the fixtures and the workholding; a point of
  one fixture is a picked point.
